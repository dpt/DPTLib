/* framebuf/palettes/test/palettes-test.c */

#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/colour.h"
#include "framebuf/palettes.h"
#include "test/tmpdir.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

/* Write "text" to a scratch file and load it into a 4-entry palette. */
static result_t palettes_test_load(const char *text,
                                   colour_t    palette[4],
                                   int        *n)
{
  result_t rc;
  char     path[256];
  FILE    *fp;

  if (!test_tmppath(path, sizeof(path), "palettes-test.hex"))
    return result_TEST_FAILED;

  fp = fopen(path, "wb");
  if (fp == NULL)
    return result_TEST_FAILED;
  fputs(text, fp);
  fclose(fp);

  rc = palettes_load_hex(path, palette, 4, n);
  remove(path);

  return rc;
}

/* Save "palette" to a scratch file and load it back into "back". */
static result_t palettes_test_round_trip(const colour_t palette[3],
                                         colour_t       back[4],
                                         int           *n)
{
  result_t rc;
  char     path[256];

  if (!test_tmppath(path, sizeof(path), "palettes-test-save.hex"))
    return result_TEST_FAILED;

  rc = palettes_save_hex(path, palette, 3);
  if (rc == result_OK)
    rc = palettes_load_hex(path, back, 4, n);
  remove(path);

  return rc;
}

result_t palettes_test(const char *resources)
{
  static const unsigned int sorted[8] =
  {
    0x000000, 0x828080, 0xFFFFFF, /* greys */
    0x800000, 0xFF002A,           /* reds */
    0x008000, 0x00FF00,           /* greens */
    0x0000FF                      /* blue */
  };

  colour_t palette[4];
  int      n;
  colour_t saved[3];
  int      i;
  colour_t shuffled[8];

  NOT_USED(resources);

  /* a saved palette loads back the same, alpha dropped */
  saved[0] = colour_rgb(0x12, 0x34, 0x56);
  saved[1] = colour_rgba(0xAB, 0xCD, 0xEF, 0x80);
  saved[2] = colour_rgb(0x00, 0x00, 0x00);
  if (palettes_test_round_trip(saved, palette, &n) != result_OK || n != 3)
    return result_TEST_FAILED;
  for (i = 0; i < 3; i++)
    if (palette[i].primary !=
        colour_rgb(PIXELFMT_Rxxx8888(saved[i].primary),
                   PIXELFMT_xGxx8888(saved[i].primary),
                   PIXELFMT_xxBx8888(saved[i].primary)).primary)
      return result_TEST_FAILED;

  /* CRLF endings, a blank line and short and '#' forms all load */
  n = 0;
  if (palettes_test_load("ff0000\r\n\r\n#00FF00\r\n00f\r\n", palette, &n) !=
        result_OK ||
      n != 3 ||
      palette[0].primary != colour_rgb(0xFF, 0x00, 0x00).primary ||
      palette[1].primary != colour_rgb(0x00, 0xFF, 0x00).primary ||
      palette[2].primary != colour_rgb(0x00, 0x00, 0xFF).primary)
    return result_TEST_FAILED;

  /* bad lines, too many entries and empty files are rejected, n untouched */
  n = -1;
  if (palettes_test_load("ff0000\nnot hex\n", palette, &n) != result_BAD_ARG ||
      palettes_test_load("000000\n111111\n222222\n333333\n444444\n", palette,
                         &n) != result_BAD_ARG ||
      palettes_test_load("\n", palette, &n) != result_BAD_ARG ||
      n != -1)
    return result_TEST_FAILED;

  if (palettes_load_hex("no/such/palette.hex", palette, 4, &n) !=
      result_FILE_NOT_FOUND)
    return result_TEST_FAILED;

  /* sorted: greys, faint tints among them, then hues, each dark to light. A
   * pinkish red of hue 350 bands with the reds, not after the blues */
  for (i = 0; i < (int) NELEMS(sorted); i++)
    shuffled[i] = colour_hex(sorted[(i * 3 + 5) % NELEMS(sorted)]);
  palettes_sort(shuffled, NELEMS(shuffled));
  for (i = 0; i < (int) NELEMS(sorted); i++)
    if (shuffled[i].primary != colour_hex(sorted[i]).primary)
      return result_TEST_FAILED;
  palettes_sort(shuffled, 0);

  return result_TEST_PASSED;
}
