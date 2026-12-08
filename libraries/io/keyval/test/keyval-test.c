/* io/keyval/test/keyval-test.c */

#include <stdio.h>
#include <string.h>

#include "base/utils.h"
#include "io/path.h"

#include "io/keyval.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

typedef struct keyval_test_state
{
  char got[512]; /* "key=value;" for each pair */
  int  bad[8];   /* bad line numbers */
  int  nbad;
}
keyval_test_state_t;

static result_t keyval_test_pair(const char *key,
                                 const char *value,
                                 int         line,
                                 void       *opaque)
{
  keyval_test_state_t *state = opaque;
  size_t               used;

  NOT_USED(line);

  used = strlen(state->got);
  snprintf(state->got + used, sizeof(state->got) - used, "%s=%s;", key,
           value);

  return strcmp(key, "stop") == 0 ? result_STOP_WALK : result_OK;
}

static void keyval_test_bad(int line, void *opaque)
{
  keyval_test_state_t *state = opaque;

  if (state->nbad < (int) NELEMS(state->bad))
    state->bad[state->nbad++] = line;
}

/* ----------------------------------------------------------------------- */

result_t keyval_test(const char *resources)
{
  static const char  path[] = DPTLIB_TMPPREFIX "dptlib-keyval-test";
  static const char  text[] =
    "# header\n"
    "\n"
    "  a = 1  \n"
    "colour=#FF8000\r\n"
    "no equals here\n"
    "= novalue\n"
    "   # indented comment\n"
    "empty =\n"
    "spaced key = two words\n";
  static const keyval_pair_t pairs[] =
  {
    { "x", "1", "the default is 0" },
    { "y", "#00FF00", NULL }
  };

  result_t            rc;
  FILE               *f;
  keyval_test_state_t state;
  int                 i;

  NOT_USED(resources);

  /* a missing file */
  (void) remove(path);
  memset(&state, 0, sizeof(state));
  if (keyval_read(path, keyval_test_pair, keyval_test_bad, &state) !=
      result_FILE_NOT_FOUND)
    return result_TEST_FAILED;

  /* parsing */
  f = fopen(path, "w");
  if (f == NULL)
    return result_TEST_FAILED;
  fputs(text, f);
  /* a line longer than keyval_MAXLINE */
  for (i = 0; i < keyval_MAXLINE + 10; i++)
    fputc('z', f);
  fputs("\nlast=x", f); /* no final newline */
  fclose(f);

  rc = keyval_read(path, keyval_test_pair, keyval_test_bad, &state);
  if (rc != result_OK ||
      strcmp(state.got,
             "a=1;colour=#FF8000;empty=;spaced key=two words;last=x;") != 0 ||
      state.nbad != 3 ||
      state.bad[0] != 5 || state.bad[1] != 6 || state.bad[2] != 10)
  {
    printf("keyval: got \"%s\", %d bad\n", state.got, state.nbad);
    return result_TEST_FAILED;
  }

  /* a callback stops the read */
  f = fopen(path, "w");
  if (f == NULL)
    return result_TEST_FAILED;
  fputs("a=1\nstop=1\nb=2\n", f);
  fclose(f);
  memset(&state, 0, sizeof(state));
  rc = keyval_read(path, keyval_test_pair, NULL, &state);
  if (rc != result_STOP_WALK || strcmp(state.got, "a=1;stop=1;") != 0)
    return result_TEST_FAILED;

  /* round trip */
  rc = keyval_write(path, "Test choices", pairs, (int) NELEMS(pairs));
  if (rc != result_OK)
    return result_TEST_FAILED;
  memset(&state, 0, sizeof(state));
  rc = keyval_read(path, keyval_test_pair, keyval_test_bad, &state);
  if (rc != result_OK || strcmp(state.got, "x=1;y=#00FF00;") != 0 ||
      state.nbad != 0)
  {
    printf("keyval: round trip got \"%s\"\n", state.got);
    return result_TEST_FAILED;
  }

  /* an empty write replaces the file */
  rc = keyval_write(path, NULL, NULL, 0);
  memset(&state, 0, sizeof(state));
  if (rc != result_OK ||
      keyval_read(path, keyval_test_pair, NULL, &state) != result_OK ||
      state.got[0] != '\0')
    return result_TEST_FAILED;

  (void) remove(path);

  return result_TEST_PASSED;
}
