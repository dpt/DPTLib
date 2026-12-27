/* io/filetype/test/filetype-test.c */

#include <string.h>

#include "base/utils.h"
#include "io/filetype.h"

#include "test/all-tests.h"

static result_t test_from_ext_known(void)
{
  filetype_t t;

  t = filetype_from_ext(".png");
  if (t.riscos != 0xB60 || strcmp(t.ext, "png") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_from_ext_case_insensitive(void)
{
  filetype_t t;

  t = filetype_from_ext("PNG");
  if (t.riscos != 0xB60)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_from_ext_unknown(void)
{
  filetype_t t;

  t = filetype_from_ext(".xyz");
  if (t.riscos != filetype_DATA.riscos ||
      strcmp(t.ext, filetype_DATA.ext) != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_from_ext_null(void)
{
  filetype_t t;

  t = filetype_from_ext(NULL);
  if (t.riscos != filetype_DATA.riscos)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

/* only the leaf's extension counts: a dot in a directory name does not */
static result_t test_from_path(void)
{
#ifndef __riscos
  if (filetype_from_path("dir/a.b/pic.PNG").riscos != 0xB60 ||
      filetype_from_path("pic.png").riscos != 0xB60 ||
      filetype_from_path("dir.png/noext").riscos != filetype_DATA.riscos ||
      filetype_from_path("trailing.").riscos != filetype_DATA.riscos)
    return result_TEST_FAILED;
#endif

  return result_TEST_PASSED;
}

static result_t test_from_riscos_known(void)
{
  filetype_t t;

  t = filetype_from_riscos(0xFFF);
  if (strcmp(t.ext, "txt") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

/* the table's first and last numbers, so the binary search reaches both
 * ends */
static result_t test_from_riscos_ends(void)
{
  filetype_t t;

  t = filetype_from_riscos(0xFFF);
  if (t.riscos != 0xFFF || strcmp(t.name, "Text") != 0)
    return result_TEST_FAILED;

  t = filetype_from_riscos(0x000);
  if (t.riscos != 0x000 || t.name[0] == '\0')
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

/* a secondary extension finds its type, which keeps its canonical one */
static result_t test_from_ext_alias(void)
{
  filetype_t t;

  t = filetype_from_ext(".JPEG");
  if (t.riscos != 0xC85 || strcmp(t.ext, "jpg") != 0 ||
      strcmp(t.name, "JPEG") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_markdown_round_trip(void)
{
  filetype_t t;

  t = filetype_from_ext(".md");
  if (t.riscos != filetype_RISCOS_MARKDOWN)
    return result_TEST_FAILED;

  t = filetype_from_riscos(filetype_RISCOS_MARKDOWN);
  if (strcmp(t.ext, "md") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_zxscreen_round_trip(void)
{
  filetype_t t;

  t = filetype_from_path("Manic.SCR");
  if (t.riscos != filetype_RISCOS_ZXSCREEN)
    return result_TEST_FAILED;

  t = filetype_from_riscos(filetype_RISCOS_ZXSCREEN);
  if (strcmp(t.ext, "scr") != 0 || strcmp(t.name, "ZXScreen") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_texture_round_trip(void)
{
  filetype_t t;

  t = filetype_from_path("Clouds.texture");
  if (t.riscos != filetype_RISCOS_TEXTURE)
    return result_TEST_FAILED;

  t = filetype_from_riscos(filetype_RISCOS_TEXTURE);
  if (strcmp(t.ext, "texture") != 0 || strcmp(t.name, "Texture") != 0)
    return result_TEST_FAILED;

  /* the types either side in the table keep their own names */
  t = filetype_from_ext("ics");
  if (t.riscos != 0x1D5 || strcmp(t.name, "vCalendr") != 0)
    return result_TEST_FAILED;

  t = filetype_from_ext("tex");
  if (t.riscos != 0xCE5 || strcmp(t.name, "TeX") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

/* An unrecognised RISC OS number is carried through unchanged rather than
 * being silently rewritten to filetype_DATA's own number -- round-tripping
 * a number the table doesn't know must not lose it. */
static result_t test_from_riscos_unknown(void)
{
  filetype_t t;

  t = filetype_from_riscos(0x1234);
  if (t.riscos != 0x1234 || strcmp(t.ext, "") != 0)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

static result_t test_set_off_riscos(void)
{
  result_t rc;

  /* Off RISC OS, filetype_set is a no-op: it must not fail just because
   * the path doesn't exist. */
  rc = filetype_set("/no/such/path", filetype_from_ext(".png"));
#ifndef __riscos
  if (rc != result_OK)
    return result_TEST_FAILED;
#else
  NOT_USED(rc);
#endif

  return result_TEST_PASSED;
}

static result_t test_set_null_path(void)
{
  result_t rc;

  rc = filetype_set(NULL, filetype_DATA);
  if (rc != result_NULL_ARG)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

result_t filetype_test(const char *resources)
{
  static result_t (*const tests[])(void) =
  {
    test_from_ext_known,
    test_from_ext_case_insensitive,
    test_from_ext_unknown,
    test_from_ext_null,
    test_from_path,
    test_from_riscos_known,
    test_from_riscos_ends,
    test_from_ext_alias,
    test_markdown_round_trip,
    test_zxscreen_round_trip,
    test_texture_round_trip,
    test_from_riscos_unknown,
    test_set_off_riscos,
    test_set_null_path
  };

  result_t rc;
  size_t   i;
  int      nfailures;

  NOT_USED(resources);

  nfailures = 0;
  for (i = 0; i < NELEMS(tests); i++)
  {
    rc = tests[i]();
    if (rc != result_TEST_PASSED)
      nfailures++;
  }

  return (nfailures == 0) ? result_TEST_PASSED : result_TEST_FAILED;
}
