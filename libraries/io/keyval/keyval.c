/* io/keyval/keyval.c -- read and write flat "key = value" text files */

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "io/path.h"

#include "io/keyval.h"

/* ----------------------------------------------------------------------- */

/* Trim the space at both ends of the 'n' bytes at 's' in place. Returns the
 * trimmed start. */
static char *keyval_trim(char *s, size_t n)
{
  while (n > 0 && isspace((unsigned char) s[n - 1]))
    n--;
  s[n] = '\0';
  while (isspace((unsigned char) *s))
    s++;
  return s;
}

result_t keyval_read(const char    *path,
                     keyval_fn     *fn,
                     keyval_bad_fn *bad,
                     void          *opaque)
{
  result_t rc;
  FILE    *f;
  char     buf[keyval_MAXLINE];
  int      line;
  size_t   len;
  int      c;
  char    *eq;
  char    *key;
  char    *value;

  assert(path);
  assert(fn);

  f = fopen(path, "r");
  if (f == NULL)
    return result_FILE_NOT_FOUND;

  rc   = result_OK;
  line = 0;
  while (rc == result_OK && fgets(buf, sizeof(buf), f) != NULL)
  {
    line++;

    len = strlen(buf);
    if (len > 0 && buf[len - 1] != '\n' && !feof(f))
    {
      /* too long: drop the rest of the line */
      do
        c = getc(f);
      while (c != '\n' && c != EOF);
      if (bad)
        bad(line, opaque);
      continue;
    }

    key = keyval_trim(buf, len);
    if (key[0] == '\0' || key[0] == '#')
      continue;

    eq = strchr(key, '=');
    if (eq == NULL || eq == key)
    {
      if (bad)
        bad(line, opaque);
      continue;
    }

    value = keyval_trim(eq + 1, strlen(eq + 1));
    key   = keyval_trim(key, (size_t)(eq - key));

    rc = fn(key, value, line, opaque);
  }

  fclose(f);

  return rc;
}

/* ----------------------------------------------------------------------- */

result_t keyval_write(const char          *path,
                      const char          *header,
                      const keyval_pair_t *pairs,
                      int                  npairs)
{
  char  tmp[DPTLIB_MAXPATH];
  int   n;
  FILE *f;
  int   ok;
  int   i;

  assert(path);
  assert(pairs || npairs == 0);

  n = snprintf(tmp, sizeof(tmp), "%s~", path);
  if (n < 0 || (size_t) n >= sizeof(tmp))
    return result_FOPEN_FAILED;

  f = fopen(tmp, "w");
  if (f == NULL)
    return result_FOPEN_FAILED;

  ok = 1;
  if (header)
    ok = fprintf(f, "# %s\n", header) >= 0;
  for (i = 0; ok && i < npairs; i++)
  {
    if (pairs[i].comment)
      ok = fprintf(f, "# %s\n", pairs[i].comment) >= 0;
    if (ok)
      ok = fprintf(f, "%s = %s\n", pairs[i].key, pairs[i].value) >= 0;
  }
  if (fclose(f) != 0)
    ok = 0;

  /* rename will not replace an existing file on Windows */
  if (ok)
  {
    (void) remove(path);
    ok = rename(tmp, path) == 0;
  }
  if (!ok)
  {
    (void) remove(tmp);
    return result_FOPEN_FAILED;
  }

  return result_OK;
}
