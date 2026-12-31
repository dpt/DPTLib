/* io/json/json.c -- JSON reader */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "text/utf8.h"
#include "utils/array.h"

#include "io/json.h"

/* ----------------------------------------------------------------------- */

typedef struct json_parser
{
  json_t *j;
  char   *p; /* the next character; the text ends in a NUL */
}
json_parser_t;

static void json_space(json_parser_t *s)
{
  while (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r')
    s->p++;
}

/* Step over c, after any space, if it is next. */
static int json_skip(json_parser_t *s, char c)
{
  json_space(s);
  if (*s->p != c)
    return 0;
  s->p++;
  return 1;
}

/* Decode the "uXXXX" at p into code. */
static int json_unicode(const char *p, unsigned long *code)
{
  char digits[5];

  if (*p != 'u' || strspn(p + 1, "0123456789ABCDEFabcdef") < 4)
    return 0;
  memcpy(digits, p + 1, 4);
  digits[4] = '\0';
  *code = strtoul(digits, NULL, 16);
  return 1;
}

/* Read a string, past its opening quote. It only shrinks as it is decoded,
 * so that its NUL falls at the closing quote or before. */
static result_t json_string(json_parser_t *s, const char **string)
{
  static const char escapes[]  = "\"\\/bfnrt";
  static const char meanings[] = "\"\\/\b\f\n\r\t";

  char         *out;
  unsigned long code;
  unsigned long low;
  const char   *esc;

  *string = out = s->p;
  while (*s->p != '"')
  {
    if ((unsigned char) *s->p < ' ')
      return result_PARSE_ERROR; /* the end of the text too */
    if (*s->p != '\\')
    {
      *out++ = *s->p++;
      continue;
    }

    s->p++;
    if (*s->p == 'u')
    {
      if (!json_unicode(s->p, &code) || code == 0)
        return result_PARSE_ERROR;
      s->p += 5;
      if (code >= 0xD800 && code < 0xE000)
      {
        /* a high surrogate and then a low one make a character; one alone
         * stands for nothing */
        if (code < 0xDC00 && s->p[0] == '\\' && json_unicode(s->p + 1, &low) &&
            low >= 0xDC00 && low < 0xE000)
        {
          code  = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
          s->p += 6;
        }
        else
        {
          code = utf8_REPLACEMENT;
        }
      }
      out += utf8_encode(code, out);
      continue;
    }

    esc = *s->p != '\0' ? strchr(escapes, *s->p) : NULL;
    if (esc == NULL)
      return result_PARSE_ERROR;
    *out++ = meanings[esc - escapes];
    s->p++;
  }

  s->p++;
  *out = '\0';
  return result_OK;
}

/* Step over at least one digit. */
static int json_digits(json_parser_t *s)
{
  size_t n;

  n     = strspn(s->p, "0123456789");
  s->p += n;
  return n > 0;
}

static result_t json_number(json_parser_t *s, double *number)
{
  const char *start;

  start = s->p;
  if (*s->p == '-')
    s->p++;
  if (*s->p == '0')
    s->p++; /* a digit after it is caught as stray */
  else if (!json_digits(s))
    return result_PARSE_ERROR;
  if (*s->p == '.')
  {
    s->p++;
    if (!json_digits(s))
      return result_PARSE_ERROR;
  }
  if (*s->p == 'e' || *s->p == 'E')
  {
    s->p++;
    if (*s->p == '+' || *s->p == '-')
      s->p++;
    if (!json_digits(s))
      return result_PARSE_ERROR;
  }

  *number = strtod(start, NULL);
  return result_OK;
}

/* Read the value at s->p, with name, and those in it. Set *index to it. */
static result_t json_value(json_parser_t *s,
                           const char    *name,
                           int            depth,
                           int           *index)
{
  static const struct
  {
    const char *word;
    json_type_t type;
  }
  words[] =
  {
    { "null", json_NULL }, { "false", json_FALSE }, { "true", json_TRUE }
  };

  result_t     rc;
  json_t      *j;
  json_value_t value;
  char         close;
  size_t       i;
  int          last;
  const char  *child_name;
  int          child;

  if (depth > json_MAX_DEPTH)
    return result_PARSE_ERROR;

  j            = s->j;
  value.type   = json_NULL;
  value.name   = name;
  value.string = NULL;
  value.number = 0.0;
  value.child  = json_NONE;
  value.next   = json_NONE;

  json_space(s);
  close = '\0';
  rc    = result_OK;
  if (*s->p == '{' || *s->p == '[')
  {
    value.type = *s->p == '{' ? json_OBJECT : json_ARRAY;
    close      = *s->p == '{' ? '}' : ']';
    s->p++;
  }
  else if (*s->p == '"')
  {
    value.type = json_STRING;
    s->p++;
    rc = json_string(s, &value.string);
  }
  else if (*s->p == '-' || (*s->p >= '0' && *s->p <= '9'))
  {
    value.type = json_NUMBER;
    rc = json_number(s, &value.number);
  }
  else
  {
    for (i = 0; i < NELEMS(words); i++)
      if (strncmp(s->p, words[i].word, strlen(words[i].word)) == 0)
        break;
    if (i == NELEMS(words))
      return result_PARSE_ERROR;
    value.type = words[i].type;
    s->p      += strlen(words[i].word);
  }
  if (rc != result_OK)
    return rc;

  if (array_grow((void **) &j->values, sizeof(j->values[0]), j->nvalues,
                 &j->allocated, 1, 64))
    return result_OOM;
  *index            = j->nvalues++;
  j->values[*index] = value;

  if (close == '\0' || json_skip(s, close))
    return result_OK;

  /* the values move as they grow, so go by index */
  last = json_NONE;
  do
  {
    child_name = NULL;
    if (value.type == json_OBJECT)
    {
      if (!json_skip(s, '"'))
        return result_PARSE_ERROR;
      rc = json_string(s, &child_name);
      if (rc != result_OK)
        return rc;
      if (!json_skip(s, ':'))
        return result_PARSE_ERROR;
    }

    rc = json_value(s, child_name, depth + 1, &child);
    if (rc != result_OK)
      return rc;

    if (last == json_NONE)
      j->values[*index].child = child;
    else
      j->values[last].next = child;
    last = child;
  }
  while (json_skip(s, ','));

  return json_skip(s, close) ? result_OK : result_PARSE_ERROR;
}

/* ----------------------------------------------------------------------- */

result_t json_parse(json_t *j, char *text, size_t len)
{
  result_t      rc;
  json_parser_t s;
  int           root;

  assert(j);
  assert(text);
  assert(text[len] == '\0');

  memset(j, 0, sizeof(*j));
  s.j = j;
  s.p = text;

  rc = json_value(&s, NULL, 0, &root);
  if (rc == result_OK)
  {
    /* this finds a NUL within the text too */
    json_space(&s);
    if (s.p != text + len)
      rc = result_PARSE_ERROR;
  }
  if (rc != result_OK)
    json_free(j);

  return rc;
}

void json_free(json_t *j)
{
  free(j->values);
  memset(j, 0, sizeof(*j));
}

/* ----------------------------------------------------------------------- */

int json_member(const json_t *j, int object, const char *name)
{
  int i;

  if (object == json_NONE || j->values[object].type != json_OBJECT)
    return json_NONE;
  for (i = j->values[object].child; i != json_NONE; i = j->values[i].next)
    if (strcmp(j->values[i].name, name) == 0)
      return i;
  return json_NONE;
}

const char *json_text(const json_t *j, int i)
{
  return i != json_NONE ? j->values[i].string : NULL;
}

result_t json_array(const json_t *j,
                    int           object,
                    const char   *name,
                    int          *first)
{
  int i;

  *first = json_NONE;
  i      = json_member(j, object, name);
  if (i == json_NONE)
    return result_OK;
  if (j->values[i].type != json_ARRAY)
    return result_PARSE_ERROR;
  *first = j->values[i].child;
  return result_OK;
}

result_t json_whole(const json_t *j,
                    int           object,
                    const char   *name,
                    double        min,
                    double        max,
                    double       *out)
{
  int    i;
  double d;

  i = json_member(j, object, name);
  if (i == json_NONE)
    return result_OK;
  if (j->values[i].type != json_NUMBER)
    return result_PARSE_ERROR;
  d = j->values[i].number;
  if (!(d >= min && d <= max) || d != (double) (long long) d)
    return result_PARSE_ERROR;
  *out = d;
  return result_OK;
}

result_t json_int(const json_t *j,
                  int           object,
                  const char   *name,
                  int           min,
                  int           max,
                  int          *out)
{
  result_t rc;
  double   d;

  d  = *out;
  rc = json_whole(j, object, name, min, max, &d);
  if (rc == result_OK)
    *out = (int) d;
  return rc;
}

result_t json_bool(const json_t *j, int object, const char *name, int *out)
{
  int i;

  i = json_member(j, object, name);
  if (i == json_NONE)
    return result_OK;
  if (j->values[i].type != json_TRUE && j->values[i].type != json_FALSE)
    return result_PARSE_ERROR;
  *out = j->values[i].type == json_TRUE;
  return result_OK;
}

result_t json_choice(const json_t      *j,
                     int                object,
                     const char        *name,
                     const char *const *names,
                     int                nnames,
                     int               *out)
{
  int         i;
  const char *s;
  int         k;

  i = json_member(j, object, name);
  if (i == json_NONE)
    return result_OK;
  s = json_text(j, i);
  if (s == NULL)
    return result_PARSE_ERROR;
  for (k = 0; k < nnames; k++)
    if (strcmp(names[k], s) == 0)
    {
      *out = k;
      return result_OK;
    }
  return result_PARSE_ERROR;
}
