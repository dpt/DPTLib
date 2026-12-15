/* framebuf/bmfont/test/bmfontfamily-test.c */

#include <stdio.h>
#include <string.h>

#include "base/utils.h"
#include "framebuf/bmfontfamily.h"
#include "io/path.h"

#include "test/all-tests.h"

/* Fixture/ holds empty PNGs: only the names matter, nothing is loaded. */

static int style_is(const bmfontface_t *face, const char *style)
{
  return face != NULL && strcmp(face->style, style) == 0;
}

static result_t test_scan_order(const char *resources)
{
  result_t            rc;
  bmfontfamily_t     *family;
  const bmfontface_t *face;
  int                 i;
  static const char         *const expected[] =
  {
    "Light", "Regular", "Italic", "Bold", "Bold-Italic", "Black"
  };

  rc = bmfontfamily_scan(NULL,
                         pathf("%s/resources/test/bmfonts/Fixture",
                               resources), &family);
  if (rc != result_OK)
  {
    printf("bmfontfamily_scan: rc=%d\n", rc);
    return result_TEST_FAILED;
  }

  if (strcmp(bmfontfamily_name(family), "Fixture") != 0 ||
      bmfontfamily_count(family) != (int) NELEMS(expected))
  {
    printf("bmfontfamily_scan: name \"%s\" count %d\n",
           bmfontfamily_name(family), bmfontfamily_count(family));
    bmfontfamily_destroy(family);
    return result_TEST_FAILED;
  }

  for (i = 0; i < (int) NELEMS(expected); i++)
  {
    face = bmfontfamily_face(family, i);
    if (!style_is(face, expected[i]) || strstr(face->path, ".png") == NULL)
    {
      printf("bmfontfamily_face(%d): expected %s\n", i, expected[i]);
      bmfontfamily_destroy(family);
      return result_TEST_FAILED;
    }
  }

  if (bmfontfamily_face(family, -1) != NULL ||
      bmfontfamily_face(family, (int) NELEMS(expected)) != NULL)
  {
    printf("bmfontfamily_face: out-of-range index not rejected\n");
    bmfontfamily_destroy(family);
    return result_TEST_FAILED;
  }

  bmfontfamily_destroy(family);

  return result_TEST_PASSED;
}

static result_t test_selection(const char *resources)
{
  result_t            rc;
  bmfontfamily_t     *family;
  const bmfontface_t *regular;
  const bmfontface_t *bold;
  const bmfontface_t *black;
  const bmfontface_t *light;
  const bmfontface_t *italic;
  const bmfontface_t *bold_italic;
  int                 ok;

  rc = bmfontfamily_scan(NULL,
                         pathf("%s/resources/test/bmfonts/Fixture",
                               resources), &family);
  if (rc != result_OK)
  {
    printf("bmfontfamily_scan: rc=%d\n", rc);
    return result_TEST_FAILED;
  }

  regular    = bmfontfamily_find(family, bmfontfamily_WEIGHT_REGULAR,
                                  bmfontfamily_SLANT_UPRIGHT);
  bold        = bmfontfamily_find(family, bmfontfamily_WEIGHT_BOLD,
                                  bmfontfamily_SLANT_UPRIGHT);
  black       = bmfontfamily_find(family, bmfontfamily_WEIGHT_BLACK,
                                  bmfontfamily_SLANT_UPRIGHT);
  light       = bmfontfamily_find(family, bmfontfamily_WEIGHT_LIGHT,
                                  bmfontfamily_SLANT_UPRIGHT);
  italic      = bmfontfamily_find(family, bmfontfamily_WEIGHT_REGULAR,
                                  bmfontfamily_SLANT_ITALIC);
  bold_italic = bmfontfamily_find(family, bmfontfamily_WEIGHT_BOLD,
                                  bmfontfamily_SLANT_ITALIC);

  ok = regular && bold && black && light && italic && bold_italic &&
       bmfontfamily_find(family, bmfontfamily_WEIGHT_THIN,
                         bmfontfamily_SLANT_UPRIGHT) == NULL;

  /* heavier steps up the same slant and stops at the end */
  ok = ok && bmfontfamily_heavier(family, regular) == bold;
  ok = ok && bmfontfamily_heavier(family, bold) == black;
  ok = ok && bmfontfamily_heavier(family, black) == black;
  ok = ok && bmfontfamily_heavier(family, italic) == bold_italic;
  ok = ok && bmfontfamily_heavier(family, bold_italic) == bold_italic;

  /* lighter likewise */
  ok = ok && bmfontfamily_lighter(family, bold) == regular;
  ok = ok && bmfontfamily_lighter(family, regular) == light;
  ok = ok && bmfontfamily_lighter(family, light) == light;
  ok = ok && bmfontfamily_lighter(family, bold_italic) == italic;

  /* with_slant keeps weight when it can, else takes the nearest */
  ok = ok && bmfontfamily_with_slant(family, bold,
                                     bmfontfamily_SLANT_ITALIC) == bold_italic;
  ok = ok && bmfontfamily_with_slant(family, black,
                                     bmfontfamily_SLANT_ITALIC) == bold_italic;
  ok = ok && bmfontfamily_with_slant(family, light,
                                     bmfontfamily_SLANT_ITALIC) == italic;
  ok = ok && bmfontfamily_with_slant(family, bold_italic,
                                     bmfontfamily_SLANT_UPRIGHT) == bold;
  ok = ok && bmfontfamily_with_slant(family, bold,
                                     bmfontfamily_SLANT_UPRIGHT) == bold;

  bmfontfamily_destroy(family);

  if (!ok)
  {
    printf("bmfontfamily: selection primitives gave a wrong face\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

static result_t test_real_family(const char *resources)
{
  result_t            rc;
  bmfontfamily_t     *family;
  const bmfontface_t *regular;
  const bmfontface_t *bold;

  rc = bmfontfamily_scan(NULL,
                         pathf("%s/resources/bmfonts/GrongyUI", resources),
                         &family);
  if (rc != result_OK)
  {
    printf("bmfontfamily_scan(GrongyUI): rc=%d\n", rc);
    return result_TEST_FAILED;
  }

  regular = bmfontfamily_find(family, bmfontfamily_WEIGHT_REGULAR,
                              bmfontfamily_SLANT_UPRIGHT);
  bold    = bmfontfamily_heavier(family, regular);

  if (bmfontfamily_count(family) != 2 || !style_is(bold, "Bold") ||
      bmfontfamily_with_slant(family, bold,
                              bmfontfamily_SLANT_ITALIC) != bold)
  {
    printf("bmfontfamily: GrongyUI is not Regular + Bold\n");
    bmfontfamily_destroy(family);
    return result_TEST_FAILED;
  }

  bmfontfamily_destroy(family);

  return result_TEST_PASSED;
}

/* Sized/ holds 8/Regular, 8/Bold, 16/Regular and 16/Italic, plus a loose
 * Stray.png (ignored beside size folders) and sources/Regular.png (not a
 * size folder). */
static result_t test_sizes(const char *resources)
{
  result_t            rc;
  bmfontfamily_t     *family;
  const bmfontface_t *regular8;
  const bmfontface_t *bold8;
  const bmfontface_t *regular16;
  const bmfontface_t *italic16;
  char                label_path[512];
  int                 ok;

  rc = bmfontfamily_scan(NULL,
                         pathf("%s/resources/test/bmfonts/Sized", resources),
                         &family);
  if (rc != result_OK)
  {
    printf("bmfontfamily_scan(Sized): rc=%d\n", rc);
    return result_TEST_FAILED;
  }

  regular8  = bmfontfamily_find_sized(family, 8, bmfontfamily_WEIGHT_REGULAR,
                                      bmfontfamily_SLANT_UPRIGHT);
  bold8     = bmfontfamily_find_sized(family, 8, bmfontfamily_WEIGHT_BOLD,
                                      bmfontfamily_SLANT_UPRIGHT);
  regular16 = bmfontfamily_find_sized(family, 16,
                                      bmfontfamily_WEIGHT_REGULAR,
                                      bmfontfamily_SLANT_UPRIGHT);
  italic16  = bmfontfamily_find_sized(family, 16,
                                      bmfontfamily_WEIGHT_REGULAR,
                                      bmfontfamily_SLANT_ITALIC);

  ok = bmfontfamily_count(family) == 4;
  ok = ok && regular8 && bold8 && regular16 && italic16;
  ok = ok && bmfontfamily_face(family, 0) == regular8;
  ok = ok && bmfontfamily_face(family, 3) == italic16;
  ok = ok && strstr(regular16->path, "16") != NULL;

  /* the unsized find takes the smallest size */
  ok = ok && bmfontfamily_find(family, bmfontfamily_WEIGHT_REGULAR,
                               bmfontfamily_SLANT_UPRIGHT) == regular8;

  /* selection stays within a size */
  ok = ok && bmfontfamily_heavier(family, regular8) == bold8;
  ok = ok && bmfontfamily_heavier(family, regular16) == regular16;
  ok = ok && bmfontfamily_lighter(family, bold8) == regular8;
  ok = ok && bmfontfamily_with_slant(family, regular16,
                                     bmfontfamily_SLANT_ITALIC) == italic16;
  ok = ok && bmfontfamily_with_slant(family, bold8,
                                     bmfontfamily_SLANT_ITALIC) == bold8;

  ok = ok && bmfontfamily_size_count(family) == 2;
  ok = ok && bmfontfamily_size(family, 0) == 8;
  ok = ok && bmfontfamily_size(family, 1) == 16;
  ok = ok && bmfontfamily_size(family, 2) == -1;
  ok = ok && bmfontfamily_nearest_size(family, 1) == 8;
  ok = ok && bmfontfamily_nearest_size(family, 12) == 8;
  ok = ok && bmfontfamily_nearest_size(family, 13) == 16;
  ok = ok && bmfontfamily_nearest_size(family, 99) == 16;

  /* a sized label resolves to the face's path */
  ok = ok && bmfontfamily_label_path(pathf("%s/resources/test/bmfonts",
                                           resources), "Sized/16 Italic",
                                     label_path,
                                     sizeof(label_path)) == result_OK &&
       strcmp(label_path, italic16->path) == 0;

  /* and a face's label is built the same way */
  ok = ok && bmfontfamily_face_label("Sized", italic16, label_path,
                                     sizeof(label_path)) == result_OK &&
       strcmp(label_path, "Sized/16 Italic") == 0;
  ok = ok && bmfontfamily_face_label("Sized", italic16, label_path, 8) ==
       result_BUFFER_OVERFLOW;

  bmfontfamily_destroy(family);

  if (!ok)
  {
    printf("bmfontfamily: sized family gave a wrong face or size\n");
    return result_TEST_FAILED;
  }

  /* an unsized family has the one size 0 */
  rc = bmfontfamily_scan(NULL,
                         pathf("%s/resources/test/bmfonts/Fixture",
                               resources), &family);
  if (rc != result_OK)
    return result_TEST_FAILED;

  ok = bmfontfamily_size_count(family) == 1 &&
       bmfontfamily_size(family, 0) == 0 &&
       bmfontfamily_nearest_size(family, 16) == 0;

  bmfontfamily_destroy(family);

  if (!ok)
  {
    printf("bmfontfamily: unsized family does not have size 0\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

static result_t test_errors(const char *resources)
{
  result_t        rc;
  bmfontfamily_t *family;

  (void) resources;

  rc = bmfontfamily_scan(NULL, "no/such/dir/here", &family);
  if (rc != result_FILE_NOT_FOUND)
  {
    printf("bmfontfamily_scan bad dir: rc %x, expected %x\n", rc,
           result_FILE_NOT_FOUND);
    return result_TEST_FAILED;
  }

  if (bmfontfamily_scan(NULL, NULL, &family) != result_NULL_ARG ||
      bmfontfamily_scan(NULL, "x", NULL) != result_NULL_ARG)
  {
    printf("bmfontfamily_scan: NULL arg not rejected\n");
    return result_TEST_FAILED;
  }

  bmfontfamily_destroy(NULL); /* must not crash */

  return result_TEST_PASSED;
}

static result_t test_split_label(const char *resources)
{
  char        family[8];
  const char *style;

  (void) resources;

  if (bmfontfamily_split_label("MS Sans Bold", family, sizeof(family),
                               &style) != result_OK ||
      strcmp(family, "MS Sans") != 0 || strcmp(style, "Bold") != 0)
  {
    printf("bmfontfamily_split_label: bad split\n");
    return result_TEST_FAILED;
  }

  if (bmfontfamily_split_label("Tiny", family, sizeof(family), &style) !=
      result_BAD_ARG ||
      bmfontfamily_split_label("GrongyUI Bold", family, sizeof(family),
                               &style) != result_BUFFER_OVERFLOW)
  {
    printf("bmfontfamily_split_label: bad label not rejected\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

static result_t test_style_order(const char *resources)
{
  static const char *const sorted[] =
  {
    "Thin", "Hairline-Italic", "ExtraLight", "Light", "Light-Italic",
    "Regular", "Italic", "Medium", "Semi-Bold", "Bold", "Bold-Italic",
    "BoldItalic", "ExtraBold", "Heavy", "Heavy-Italic", "UltraBlack"
  };

  bmfontfamily_weight_t weight;
  bmfontfamily_slant_t  slant;
  int                   i;

  (void) resources;

  for (i = 1; i < (int) NELEMS(sorted); i++)
  {
    if (bmfontfamily_style_cmp(sorted[i - 1], sorted[i]) >= 0 ||
        bmfontfamily_style_cmp(sorted[i], sorted[i - 1]) <= 0)
    {
      printf("bmfontfamily_style_cmp: \"%s\" not before \"%s\"\n",
             sorted[i - 1], sorted[i]);
      return result_TEST_FAILED;
    }
  }

  bmfontfamily_parse_style("Demi-Bold-Italic", &weight, &slant);
  if (weight != bmfontfamily_WEIGHT_SEMI_BOLD ||
      slant != bmfontfamily_SLANT_ITALIC)
  {
    printf("bmfontfamily_parse_style: Demi-Bold-Italic misread\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

result_t bmfontfamily_test(const char *resources)
{
  static result_t (*const tests[])(const char *) =
  {
    test_scan_order,
    test_selection,
    test_real_family,
    test_sizes,
    test_errors,
    test_split_label,
    test_style_order
  };

  result_t rc;
  size_t   i;
  int      nfailures;

  nfailures = 0;
  for (i = 0; i < NELEMS(tests); i++)
  {
    rc = tests[i](resources);
    if (rc != result_TEST_PASSED)
      nfailures++;
  }

  return (nfailures == 0) ? result_TEST_PASSED : result_TEST_FAILED;
}
