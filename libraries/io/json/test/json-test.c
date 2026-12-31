/* io/json/test/json-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/utils.h"

#include "io/json.h"

#include "test/all-tests.h"

/* Parse the len bytes at text from a block of just that size and a NUL, so
 * that ASan sees any step past the end. The caller frees *copy. */
static result_t parse(json_t *j, const char *text, size_t len, char **copy)
{
  memset(j, 0, sizeof(*j));

  *copy = malloc(len + 1);
  if (*copy == NULL)
    return result_OOM;
  memcpy(*copy, text, len);
  (*copy)[len] = '\0';

  return json_parse(j, *copy, len);
}

static result_t test_accept(void)
{
  static const struct
  {
    int         good;
    const char *text;
  }
  cases[] =
  {
    { 1, "null" },
    { 1, " \t\r\n[ ] " },
    { 1, "{}" },
    { 1, "[1,-0,0.5,1e3,1E-3,-2.5e+1]" },
    { 1, "[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]" },   /* 16 deep */
    { 0, "[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]" }, /* 17 deep */
    { 0, "" },
    { 0, " " },
    { 0, "nul" },
    { 0, "null x" },
    { 0, "[1,]" },
    { 0, "[,1]" },
    { 0, "[1 2]" },
    { 0, "[1" },
    { 0, "[1}" },
    { 0, "{\"a\"}" },
    { 0, "{\"a\":}" },
    { 0, "{\"a\":1,}" },
    { 0, "{a:1}" },
    { 0, "01" },
    { 0, "+1" },
    { 0, ".5" },
    { 0, "1." },
    { 0, "1e" },
    { 0, "-" },
    { 0, "\"" },
    { 0, "\"\\" },
    { 0, "\"\\x\"" },
    { 0, "\"\\u12\"" },
    { 0, "\"\\u0000\"" },
    { 0, "\"\\uD83D\\u12\"" },
    { 0, "\"\n\"" }
  };

  result_t rc;
  json_t   j;
  char    *copy;
  size_t   i;

  for (i = 0; i < NELEMS(cases); i++)
  {
    rc = parse(&j, cases[i].text, strlen(cases[i].text), &copy);
    if ((rc == result_OK) != cases[i].good || (j.values != NULL) !=
        cases[i].good)
    {
      printf("json: case %d gives %s\n", (int) i, result_string(rc));
      return result_TEST_FAILED;
    }
    json_free(&j);
    free(copy);
  }

  /* a NUL within the text */
  rc = parse(&j, "1\0 ", 3, &copy);
  free(copy);
  if (rc != result_PARSE_ERROR)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_strings(void)
{
  static const struct
  {
    const char *text;
    const char *want;
  }
  cases[] =
  {
    { "\"\"", "" },
    { "\"\\\"\\\\\\/\\b\\f\\n\\r\\t\"", "\"\\/\b\f\n\r\t" },
    { "\"a\\u0041\\u00e9\\u20AC!\"", "aA\xC3\xA9\xE2\x82\xAC!" },
    { "\"\\uD83D\\uDE00\"", "\xF0\x9F\x98\x80" },
    { "\"\\uDBFF\\uDFFF\"", "\xF4\x8F\xBF\xBF" },
    { "\"\\uD83D\"", "\xEF\xBF\xBD" },             /* high alone */
    { "\"\\uD83Dx\"", "\xEF\xBF\xBDx" },
    { "\"\\uD83D\\n\"", "\xEF\xBF\xBD\n" },
    { "\"\\uD83D\\u0041\"", "\xEF\xBF\xBD" "A" },
    { "\"\\uDE00\\uD83D\"", "\xEF\xBF\xBD\xEF\xBF\xBD" }, /* wrong order */
    { "\"\\uD83D\\uD83D\\uDE00\"", "\xEF\xBF\xBD\xF0\x9F\x98\x80" }
  };

  result_t    rc;
  json_t      j;
  char       *copy;
  const char *got;
  size_t      i;

  for (i = 0; i < NELEMS(cases); i++)
  {
    rc  = parse(&j, cases[i].text, strlen(cases[i].text), &copy);
    got = rc == result_OK ? json_text(&j, 0) : NULL;
    if (got == NULL || strcmp(got, cases[i].want) != 0)
    {
      printf("json: string %d is wrong\n", (int) i);
      return result_TEST_FAILED;
    }
    json_free(&j);
    free(copy);
  }

  return result_TEST_PASSED;
}

static result_t test_readers(void)
{
  static const char        text[] =
    "{ \"n\": 7, \"n\": 8, \"half\": 0.5, \"big\": 4294967295, \"yes\": true,"
    " \"no\": false, \"pick\": \"two\", \"list\": [3, null, {\"x\": 1}],"
    " \"empty\": [] }";
  static const char *const names[] = { "one", "two" };

  result_t rc;
  json_t   j;
  char    *copy;
  int      v;
  double   d;
  int      i;

  rc = result_TEST_FAILED;
  if (parse(&j, text, strlen(text), &copy) != result_OK)
    goto exit;

  /* the first of a repeated name; the ends of the range; a default */
  v = 0;
  if (json_int(&j, 0, "n", 7, 7, &v) != result_OK || v != 7)
    goto exit;
  if (json_int(&j, 0, "absent", 0, 1, &v) != result_OK || v != 7)
    goto exit;
  if (json_int(&j, 0, "n", 8, 9, &v) != result_PARSE_ERROR ||
      json_int(&j, 0, "n", 0, 6, &v) != result_PARSE_ERROR ||
      json_int(&j, 0, "half", 0, 1, &v) != result_PARSE_ERROR ||
      json_int(&j, 0, "yes", 0, 1, &v) != result_PARSE_ERROR || v != 7)
    goto exit;
  if (json_whole(&j, 0, "big", 0.0, 4294967295.0, &d) != result_OK ||
      d != 4294967295.0)
    goto exit;

  if (json_bool(&j, 0, "yes", &v) != result_OK || v != 1 ||
      json_bool(&j, 0, "no", &v) != result_OK || v != 0 ||
      json_bool(&j, 0, "n", &v) != result_PARSE_ERROR)
    goto exit;

  if (json_choice(&j, 0, "pick", names, 2, &v) != result_OK || v != 1 ||
      json_choice(&j, 0, "pick", names, 1, &v) != result_PARSE_ERROR ||
      json_choice(&j, 0, "n", names, 2, &v) != result_PARSE_ERROR)
    goto exit;

  if (json_array(&j, 0, "empty", &i) != result_OK || i != json_NONE ||
      json_array(&j, 0, "absent", &i) != result_OK || i != json_NONE ||
      json_array(&j, 0, "n", &i) != result_PARSE_ERROR)
    goto exit;
  if (json_array(&j, 0, "list", &i) != result_OK || i == json_NONE ||
      j.values[i].number != 3.0)
    goto exit;
  if (json_member(&j, i, "x") != json_NONE) /* not an object */
    goto exit;
  i = j.values[i].next;
  if (i == json_NONE || j.values[i].type != json_NULL)
    goto exit;
  i = j.values[i].next;
  if (i == json_NONE || j.values[i].next != json_NONE ||
      json_int(&j, i, "x", 0, 1, &v) != result_OK || v != 1)
    goto exit;

  if (json_member(&j, json_NONE, "x") != json_NONE ||
      json_text(&j, json_NONE) != NULL || json_text(&j, 0) != NULL)
    goto exit;

  rc = result_TEST_PASSED;

exit:
  json_free(&j);
  free(copy);

  return rc;
}

result_t json_test(const char *resources)
{
  static result_t (*const tests[])(void) =
  {
    test_accept,
    test_strings,
    test_readers
  };

  size_t i;
  int    nfailures;

  NOT_USED(resources);

  nfailures = 0;
  for (i = 0; i < NELEMS(tests); i++)
    if (tests[i]() != result_TEST_PASSED)
      nfailures++;

  return (nfailures == 0) ? result_TEST_PASSED : result_TEST_FAILED;
}
