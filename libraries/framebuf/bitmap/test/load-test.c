/* framebuf/bitmap/test/load-test.c -- PNG loader tests */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "io/filetype.h"
#include "io/path.h"

#include "framebuf/bitmap.h"
#include "framebuf/bitmap-anim.h"
#include "framebuf/colour.h"
#include "framebuf/pixelfmt.h"
#include "utils/rng.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

/* Fixtures are tiny PNGs in resources/test/bitmap/, one per colour type and
 * depth the loader accepts. */

static void load_free(bitmap_t *bm)
{
  free(bm->palette);
  free(bm->base);
}

/* Load "leaf" from the fixture directory, expecting a bitmap of the given
 * size and format. Returns 1 on success, leaving bm loaded. */
static int load_expect(const char *resources,
                       const char *leaf,
                       int         w,
                       int         h,
                       pixelfmt_t  fmt,
                       bitmap_t   *bm)
{
  result_t rc;

  rc = bitmap_load_png(NULL, bm, pathf("%s/resources/test/bitmap/%s",
                                 resources, leaf));
  if (rc != result_OK)
  {
    printf("load: %s: rc=&%x\n", leaf, rc);
    return 0;
  }

  if (bm->size.w != w || bm->size.h != h || bm->format != fmt)
  {
    printf("load: %s: got %dx%d format %d, want %dx%d format %d\n", leaf,
           bm->size.w, bm->size.h, (int) bm->format, w, h, (int) fmt);
    load_free(bm);
    return 0;
  }

  return 1;
}

static int row_is(const bitmap_t      *bm,
                  const char          *leaf,
                  int                  row,
                  const unsigned char *want,
                  int                  n)
{
  const unsigned char *got;
  int                  i;

  got = (const unsigned char *) bm->base + (size_t) row * bm->rowbytes;
  for (i = 0; i < n; i++)
  {
    if (got[i] != want[i])
    {
      printf("load: %s: row %d byte %d is 0x%02X, want 0x%02X\n",
             leaf, row, i, got[i], want[i]);
      return 0;
    }
  }

  return 1;
}

static int palette_is_grey(const bitmap_t *bm,
                           const char     *leaf,
                           int             index,
                           unsigned int    grey)
{
  unsigned int r, g, b;

  colour_get_rgb(&bm->palette[index], &r, &g, &b);
  if (r != grey || g != grey || b != grey ||
      colour_get_alpha(&bm->palette[index]) != 0xFF)
  {
    printf("load: %s: palette[%d] is %u,%u,%u, want grey %u\n",
           leaf, index, r, g, b, grey);
    return 0;
  }

  return 1;
}

/* A 1, 2, 4 or 8-bit greyscale PNG keeps its depth and gets a grey ramp for a
 * palette. 1, 2 and 4-bit pixels are swapped from PNG's leftmost-in-high-bits
 * order to the leftmost-in-low-bits order of the p1, p2 and p4 screens. */
static int test_grey(const char *resources)
{
  static const unsigned char g1_0[] = { 0x4D }, g1_1[] = { 0xB2 };
  static const unsigned char g2_0[] = { 0xE4 }, g2_1[] = { 0x1B };
  static const unsigned char g4_0[] = { 0x50, 0xFA };
  static const unsigned char g4_1[] = { 0xAF, 0x05 };
  static const unsigned char g8_0[] = { 0, 64, 128, 255 };
  static const unsigned char g8_1[] = { 255, 128, 64, 0 };

  bitmap_t bm;
  int      ok;

  ok = 1;

  if (load_expect(resources, "grey1.png", 8, 2, pixelfmt_p1, &bm))
  {
    ok &= row_is(&bm, "grey1", 0, g1_0, 1);
    ok &= row_is(&bm, "grey1", 1, g1_1, 1);
    ok &= palette_is_grey(&bm, "grey1", 0, 0);
    ok &= palette_is_grey(&bm, "grey1", 1, 255);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "grey2.png", 4, 2, pixelfmt_p2, &bm))
  {
    ok &= row_is(&bm, "grey2", 0, g2_0, 1);
    ok &= row_is(&bm, "grey2", 1, g2_1, 1);
    ok &= palette_is_grey(&bm, "grey2", 1, 85);
    ok &= palette_is_grey(&bm, "grey2", 2, 170);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "grey4.png", 4, 2, pixelfmt_p4, &bm))
  {
    ok &= row_is(&bm, "grey4", 0, g4_0, 2);
    ok &= row_is(&bm, "grey4", 1, g4_1, 2);
    ok &= palette_is_grey(&bm, "grey4", 5, 85);
    ok &= palette_is_grey(&bm, "grey4", 15, 255);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "grey8.png", 4, 2, pixelfmt_p8, &bm))
  {
    ok &= row_is(&bm, "grey8", 0, g8_0, 4);
    ok &= row_is(&bm, "grey8", 1, g8_1, 4);
    ok &= palette_is_grey(&bm, "grey8", 64, 64);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  return ok;
}

/* 16-bit greyscale is stripped to 8-bit. */
static int test_grey16(const char *resources)
{
  static const unsigned char want[] = { 0x00, 0xFF };

  bitmap_t bm;
  int      ok;

  if (!load_expect(resources, "grey16.png", 2, 1, pixelfmt_p8, &bm))
    return 0;

  ok = row_is(&bm, "grey16", 0, want, 2);
  load_free(&bm);

  return ok;
}

/* Grey+alpha is expanded to rgba8888: grey in all three channels, alpha
 * kept. */
static int test_grey_alpha(const char *resources)
{
  static const unsigned int grey[2][4]  = { { 0, 100, 200, 255 },
                                            { 255, 200, 100, 0 } };
  static const unsigned int alpha[2][4] = { { 255, 128, 0, 255 },
                                            { 255, 0, 128, 255 } };

  bitmap_t             bm;
  const unsigned char *row;
  int                  x, y;
  int                  ok;

  if (!load_expect(resources, "greyalpha8.png", 4, 2, pixelfmt_rgba8888, &bm))
    return 0;

  ok = 1;
  for (y = 0; y < 2; y++)
  {
    row = (const unsigned char *) bm.base + (size_t) y * bm.rowbytes;
    for (x = 0; x < 4; x++)
    {
      /* libpng byte order: R, G, B, A */
      if (row[x * 4 + 0] != grey[y][x] || row[x * 4 + 1] != grey[y][x] ||
          row[x * 4 + 2] != grey[y][x] || row[x * 4 + 3] != alpha[y][x])
      {
        printf("load: greyalpha8: (%d,%d) is %u,%u,%u,%u, want grey %u "
               "alpha %u\n", x, y, row[x * 4], row[x * 4 + 1],
               row[x * 4 + 2], row[x * 4 + 3], grey[y][x], alpha[y][x]);
        ok = 0;
      }
    }
  }

  load_free(&bm);

  return ok;
}

/* A paletted PNG stays paletted at its own depth, carrying PLTE across and
 * turning tRNS into palette alpha (entries past tRNS are opaque). */
static int test_palette(const char *resources)
{
  static const unsigned char want0[] = { 0xE4 }, want1[] = { 0x1B };
  static const unsigned int  rgb[4][3] =
  {
    { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 10, 20, 30 }
  };
  static const unsigned int  alpha[4] = { 0x40, 0x80, 0xFF, 0xFF };

  bitmap_t     bm;
  unsigned int r, g, b;
  int          i;
  int          ok;

  if (!load_expect(resources, "pal2.png", 4, 2, pixelfmt_p2, &bm))
    return 0;

  ok  = row_is(&bm, "pal2", 0, want0, 1);
  ok &= row_is(&bm, "pal2", 1, want1, 1);

  for (i = 0; i < 4; i++)
  {
    colour_get_rgb(&bm.palette[i], &r, &g, &b);
    if (r != rgb[i][0] || g != rgb[i][1] || b != rgb[i][2] ||
        colour_get_alpha(&bm.palette[i]) != alpha[i])
    {
      printf("load: pal2: palette[%d] is %u,%u,%u alpha %u\n", i, r, g, b,
             colour_get_alpha(&bm.palette[i]));
      ok = 0;
    }
  }

  load_free(&bm);

  return ok;
}

/* Paletted PNGs at the other depths: 1 and 4-bit are swapped to the
 * leftmost-in-low-bits order of p1 and p4, and 8-bit is read as is. tRNS
 * becomes palette alpha, and entries past the PLTE are opaque black. */
static int test_palette_depths(const char *resources)
{
  static const unsigned char p1_0[] = { 0x4D }, p1_1[] = { 0xB2 };
  static const unsigned char p4_0[] = { 0x50, 0xFA };
  static const unsigned char p4_1[] = { 0xAF, 0x05 };
  static const unsigned char p8_0[] = { 0, 1, 2, 3 };
  static const unsigned char p8_1[] = { 3, 2, 1, 0 };

  bitmap_t     bm;
  unsigned int r, g, b;
  int          ok;

  ok = 1;

  if (load_expect(resources, "pal1.png", 8, 2, pixelfmt_p1, &bm))
  {
    ok &= row_is(&bm, "pal1", 0, p1_0, 1);
    ok &= row_is(&bm, "pal1", 1, p1_1, 1);
    colour_get_rgb(&bm.palette[1], &r, &g, &b);
    if (r != 0 || g != 0 || b != 255 ||
        colour_get_alpha(&bm.palette[1]) != 255 ||
        colour_get_alpha(&bm.palette[0]) != 0x10)
    {
      printf("load: pal1: palette wrong\n");
      ok = 0;
    }
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "pal4.png", 4, 2, pixelfmt_p4, &bm))
  {
    ok &= row_is(&bm, "pal4", 0, p4_0, 2);
    ok &= row_is(&bm, "pal4", 1, p4_1, 2);
    colour_get_rgb(&bm.palette[5], &r, &g, &b);
    if (r != 80 || g != 175 || b != 40 ||
        colour_get_alpha(&bm.palette[5]) != 255 ||
        colour_get_alpha(&bm.palette[15]) != 0)
    {
      printf("load: pal4: palette wrong\n");
      ok = 0;
    }
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "pal8.png", 4, 2, pixelfmt_p8, &bm))
  {
    ok &= row_is(&bm, "pal8", 0, p8_0, 4);
    ok &= row_is(&bm, "pal8", 1, p8_1, 4);
    colour_get_rgb(&bm.palette[3], &r, &g, &b);
    if (r != 10 || g != 11 || b != 12)
    {
      printf("load: pal8: palette[3] wrong\n");
      ok = 0;
    }
    colour_get_rgb(&bm.palette[200], &r, &g, &b);
    if (r != 0 || g != 0 || b != 0 ||
        colour_get_alpha(&bm.palette[200]) != 255)
    {
      printf("load: pal8: unlisted entry is not opaque black\n");
      ok = 0;
    }
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  return ok;
}

/* RGB gains an opaque filler byte; RGBA is read as is. */
static int test_deep(const char *resources)
{
  static const unsigned char rgb[]  = { 1, 2, 3, 0xFF, 250, 251, 252, 0xFF };
  static const unsigned char rgba[] = { 1, 2, 3, 4, 250, 251, 252, 253 };

  bitmap_t bm;
  int      ok;

  ok = 1;

  if (load_expect(resources, "rgb.png", 2, 1, pixelfmt_rgbx8888, &bm))
  {
    ok &= row_is(&bm, "rgb", 0, rgb, 8);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  if (load_expect(resources, "rgba.png", 2, 1, pixelfmt_rgba8888, &bm))
  {
    ok &= row_is(&bm, "rgba", 0, rgba, 8);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  return ok;
}

/* Loading to y8 takes the luma of a paletted and an RGB PNG. A y8 bitmap
 * saves as greyscale and loads back to the same bytes. */
static int test_load_y8(const char *resources)
{
  static const unsigned char red[] = { 76 };      /* luma of 255, 0, 0 */
  static const unsigned char rgb[] = { 1, 250 };  /* of 1, 2, 3; 250-252 */

  result_t      rc;
  bitmap_t      bm;
  unsigned char pix[7 * 3];
  const char   *fn;
  int           ok;
  int           i;

  ok = 1;

  rc = bitmap_load_png_deep(NULL, &bm,
                            pathf("%s/resources/test/bitmap/pal2.png",
                                  resources), pixelfmt_y8);
  if (rc == result_OK && bm.format == pixelfmt_y8 && bm.palette == NULL)
  {
    ok &= row_is(&bm, "y8 pal2", 0, red, 1);
    load_free(&bm);
  }
  else
  {
    printf("load: y8 pal2: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_png_deep(NULL, &bm,
                            pathf("%s/resources/test/bitmap/rgb.png",
                                  resources), pixelfmt_y8);
  if (rc == result_OK && bm.format == pixelfmt_y8)
  {
    ok &= row_is(&bm, "y8 rgb", 0, rgb, 2);
    load_free(&bm);
  }
  else
  {
    printf("load: y8 rgb: rc=&%x\n", rc);
    ok = 0;
  }

#ifndef DPTLIB_IMAGES_READ_ONLY
  for (i = 0; i < 7 * 3; i++)
    pix[i] = (unsigned char) (i * 12);
  bitmap_init(NULL, &bm, SIZE2D(7, 3), pixelfmt_y8, 7, NULL, pix);

  fn = pathf("%sload-test-y8.png", DPTLIB_TMPPREFIX);
  rc = bitmap_save_png(NULL, &bm, fn);
  if (rc == result_OK)
    rc = bitmap_load_png_deep(NULL, &bm, fn, pixelfmt_y8);
  remove(fn);
  if (rc == result_OK && bm.format == pixelfmt_y8)
  {
    for (i = 0; i < 3; i++)
      ok &= row_is(&bm, "y8 round trip", i, pix + i * 7, 7);
    load_free(&bm);
  }
  else
  {
    printf("load: y8 round trip: rc=&%x\n", rc);
    ok = 0;
  }
#else
  NOT_USED(pix);
  NOT_USED(fn);
  NOT_USED(i);
#endif

  return ok;
}

/* bitmap_load_png_deep expands a paletted PNG to the requested format and
 * leaves an RGB one as loaded. */
static int test_load_deep(const char *resources)
{
  static const unsigned char red[]      = { 255, 0, 0 };
  static const unsigned char redalpha[] = { 255, 0, 0, 0x40 };
  static const unsigned char rgb[] = { 1, 2, 3 };

  result_t rc;
  bitmap_t bm;
  int      ok;

  ok = 1;

  rc = bitmap_load_png_deep(NULL, &bm,
                            pathf("%s/resources/test/bitmap/pal2.png",
                                  resources), pixelfmt_rgbx8888);
  if (rc == result_OK)
  {
    if (bm.format != pixelfmt_rgbx8888 || bm.palette != NULL)
    {
      printf("load: deep pal2: format %d, palette %p\n", (int) bm.format,
             (void *) bm.palette);
      ok = 0;
    }
    ok &= row_is(&bm, "deep pal2", 0, red, 3);
    load_free(&bm);
  }
  else
  {
    printf("load: deep pal2: rc=&%x\n", rc);
    ok = 0;
  }

  /* to an alpha format, the palette's tRNS alpha is kept */
  rc = bitmap_load_png_deep(NULL, &bm,
                            pathf("%s/resources/test/bitmap/pal2.png",
                                  resources), pixelfmt_rgba8888);
  if (rc == result_OK)
  {
    if (bm.format != pixelfmt_rgba8888)
    {
      printf("load: deep pal2 rgba: format %d\n", (int) bm.format);
      ok = 0;
    }
    ok &= row_is(&bm, "deep pal2 rgba", 0, redalpha, 4);
    load_free(&bm);
  }
  else
  {
    printf("load: deep pal2 rgba: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_png_deep(NULL, &bm, pathf("%s/resources/test/bitmap/rgb.png",
                                       resources), pixelfmt_rgbx8888);
  if (rc == result_OK)
  {
    if (bm.format != pixelfmt_rgbx8888)
    {
      printf("load: deep rgb: format %d\n", (int) bm.format);
      ok = 0;
    }
    ok &= row_is(&bm, "deep rgb", 0, rgb, 3);
    load_free(&bm);
  }
  else
  {
    printf("load: deep rgb: rc=&%x\n", rc);
    ok = 0;
  }

  return ok;
}

/* An Adam7 PNG comes out with every pass's pixels in place. */
static int test_interlaced(const char *resources)
{
  bitmap_t      bm;
  int           ok;
  int           x, y;
  unsigned char want[5 * 4];

  if (!load_expect(resources, "interlaced.png", 5, 5, pixelfmt_rgbx8888, &bm))
    return 0;

  ok = 1;
  for (y = 0; y < 5; y++)
  {
    for (x = 0; x < 5; x++)
    {
      want[x * 4 + 0] = (unsigned char) (x * 10);
      want[x * 4 + 1] = (unsigned char) (y * 10);
      want[x * 4 + 2] = (unsigned char) (200 + x + y);
      want[x * 4 + 3] = 0xFF;
    }
    ok &= row_is(&bm, "interlaced", y, want, 5 * 4);
  }

  load_free(&bm);

  return ok;
}

/* A colour-key tRNS on a truecolour or greyscale PNG makes the keyed colour
 * transparent. */
static int test_colour_key(const char *resources)
{
  static const unsigned char rgbkey[] = { 1, 2, 3, 0xFF, 250, 251, 252, 0 };

  bitmap_t bm;
  int      ok;

  ok = 1;

  if (load_expect(resources, "rgbkey.png", 2, 1, pixelfmt_rgba8888, &bm))
  {
    ok &= row_is(&bm, "rgbkey", 0, rgbkey, 8);
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  /* the key is grey level 64: only that palette entry loses its alpha */
  if (load_expect(resources, "greykey.png", 4, 2, pixelfmt_p8, &bm))
  {
    if (colour_get_alpha(&bm.palette[64]) != 0 ||
        colour_get_alpha(&bm.palette[128]) != 0xFF)
    {
      printf("load: greykey: palette alpha wrong\n");
      ok = 0;
    }
    load_free(&bm);
  }
  else
  {
    ok = 0;
  }

  return ok;
}

/* Missing, non-PNG and unsupported-depth files are reported, not loaded. */
static int test_errors(const char *resources)
{
  static const struct
  {
    const char *leaf;
    result_t    want;
  }
  cases[] =
  {
    { "nonesuch.png", result_FILE_NOT_FOUND },
    { "notpng.png",   result_BAD_ARG },
    { "rgb16.png",    result_INCOMPATIBLE } /* only grey may be 16-bit */
  };

  bitmap_t bm;
  result_t rc;
  size_t   i;
  int      ok;

  ok = 1;
  for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
  {
    rc = bitmap_load_png(NULL, &bm, pathf("%s/resources/test/bitmap/%s",
                                    resources, cases[i].leaf));
    if (rc != cases[i].want)
    {
      printf("load: %s: rc=&%x, want &%x\n", cases[i].leaf, rc,
             cases[i].want);
      ok = 0;
    }
  }

  return ok;
}

/* JPEG is lossy: allow a little drift from the encoded colour. */
static int near(int got, int want)
{
  return got >= want - 6 && got <= want + 6;
}

/* The fixtures are 16x8, solid (200,40,80) for rgb.jpg and progressive.jpg,
 * solid grey 128 for grey.jpg. bitmap_load picks the loader by signature;
 * bitmap_load_deep expands the greyscale one. */
static int test_jpeg(const char *resources)
{
  static const char *colour[] = { "rgb.jpg", "progressive.jpg" };

  bitmap_t             bm;
  result_t             rc;
  size_t               i;
  const unsigned char *p;
  int                  ok;

  ok = 1;

  for (i = 0; i < NELEMS(colour); i++)
  {
    rc = bitmap_load(NULL, &bm, pathf("%s/resources/test/bitmap/%s",
                                resources, colour[i]));
    if (rc != result_OK)
    {
      printf("load: %s: rc=&%x\n", colour[i], rc);
      ok = 0;
      continue;
    }
    p = (const unsigned char *) bm.base + bm.rowbytes * 7 + 15 * 4;
    if (bm.size.w != 16 || bm.size.h != 8 ||
        bm.format != pixelfmt_rgbx8888 || bm.palette != NULL ||
        !near(p[0], 200) || !near(p[1], 40) || !near(p[2], 80) ||
        p[3] != 0xFF)
    {
      printf("load: %s: got %dx%d format %d, pixel %d,%d,%d,%d\n", colour[i],
             bm.size.w, bm.size.h, (int) bm.format, p[0], p[1], p[2], p[3]);
      ok = 0;
    }
    load_free(&bm);
  }

  if (load_expect(resources, "rgb.png", 2, 1, pixelfmt_rgbx8888, &bm))
    load_free(&bm);
  else
    ok = 0;

  rc = bitmap_load_jpeg(NULL, &bm, pathf("%s/resources/test/bitmap/grey.jpg",
                                   resources));
  if (rc == result_OK)
  {
    p = bm.base;
    if (bm.format != pixelfmt_p8 || !near(p[0], 128))
    {
      printf("load: grey.jpg: format %d, pixel %d\n", (int) bm.format, p[0]);
      ok = 0;
    }
    ok &= palette_is_grey(&bm, "grey.jpg", 128, 128);
    load_free(&bm);
  }
  else
  {
    printf("load: grey.jpg: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_deep(NULL, &bm, pathf("%s/resources/test/bitmap/grey.jpg",
                                   resources), pixelfmt_rgbx8888);
  if (rc == result_OK)
  {
    p = bm.base;
    if (bm.format != pixelfmt_rgbx8888 || bm.palette != NULL ||
        !near(p[0], 128) || p[0] != p[1] || p[1] != p[2])
    {
      printf("load: deep grey.jpg: format %d, pixel %d,%d,%d\n",
             (int) bm.format, p[0], p[1], p[2]);
      ok = 0;
    }
    load_free(&bm);
  }
  else
  {
    printf("load: deep grey.jpg: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_jpeg(NULL, &bm, pathf("%s/resources/test/bitmap/notpng.png",
                                   resources));
  if (rc != result_BAD_ARG)
  {
    printf("load: notpng.png as JPEG: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_jpeg(NULL, &bm,
                        pathf("%s/resources/test/bitmap/nonesuch.jpg",
                              resources));
  if (rc != result_FILE_NOT_FOUND)
  {
    printf("load: nonesuch.jpg: rc=&%x\n", rc);
    ok = 0;
  }

  return ok;
}

/* pal.gif is 4x2 with a four-entry global palette and index 2 transparent;
 * interlaced.gif is 1x10, row y holding index y; noise.gif is 128x128 of
 * 16-colour LCG noise with a local palette, enough to fill the LZW table. */
static int test_gif(const char *resources)
{
  static const unsigned char pal0[] = { 0, 1, 2, 3 };
  static const unsigned char pal1[] = { 3, 2, 1, 0 };

  bitmap_t             bm;
  result_t             rc;
  const unsigned char *p;
  colour_t             want;
  unsigned long        s;
  int                  ok;
  int                  x, y;

  ok = 1;

  rc = bitmap_load(NULL, &bm, pathf("%s/resources/test/bitmap/pal.gif",
                              resources));
  if (rc == result_OK)
  {
    if (bm.size.w != 4 || bm.size.h != 2 || bm.format != pixelfmt_p8)
    {
      printf("load: pal.gif: got %dx%d format %d\n", bm.size.w, bm.size.h,
             (int) bm.format);
      ok = 0;
    }
    else
    {
      ok &= row_is(&bm, "pal.gif", 0, pal0, 4);
      ok &= row_is(&bm, "pal.gif", 1, pal1, 4);
      want = colour_rgba(10, 20, 30, 0xFF);
      if (memcmp(&bm.palette[3], &want, sizeof(want)) != 0)
      {
        printf("load: pal.gif: palette entry 3 is wrong\n");
        ok = 0;
      }
      want = colour_rgba(0, 0, 255, 0x00);
      if (memcmp(&bm.palette[2], &want, sizeof(want)) != 0)
      {
        printf("load: pal.gif: entry 2 is not transparent blue\n");
        ok = 0;
      }
    }
    load_free(&bm);
  }
  else
  {
    printf("load: pal.gif: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_gif(NULL, &bm,
                       pathf("%s/resources/test/bitmap/interlaced.gif",
                             resources));
  if (rc == result_OK)
  {
    for (y = 0; y < 10 && y < bm.size.h; y++)
    {
      p = (const unsigned char *) bm.base + (size_t) y * bm.rowbytes;
      if (p[0] != y)
      {
        printf("load: interlaced.gif: row %d is %d\n", y, p[0]);
        ok = 0;
      }
    }
    load_free(&bm);
  }
  else
  {
    printf("load: interlaced.gif: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_gif(NULL, &bm, pathf("%s/resources/test/bitmap/noise.gif",
                                  resources));
  if (rc == result_OK)
  {
    s = 1;
    for (y = 0; y < 128 && ok; y++)
    {
      p = (const unsigned char *) bm.base + (size_t) y * bm.rowbytes;
      for (x = 0; x < 128; x++)
      {
        s = (s * 1103515245ul + 12345ul) & 0xFFFFFFFFul;
        if (p[x] != ((s >> 16) & 15))
        {
          printf("load: noise.gif: pixel %d,%d is %d\n", x, y, p[x]);
          ok = 0;
          break;
        }
      }
    }
    load_free(&bm);
  }
  else
  {
    printf("load: noise.gif: rc=&%x\n", rc);
    ok = 0;
  }

  rc = bitmap_load_gif(NULL, &bm, pathf("%s/resources/test/bitmap/notpng.png",
                                  resources));
  if (rc != result_BAD_ARG)
  {
    printf("load: notpng.png as GIF: rc=&%x\n", rc);
    ok = 0;
  }

  if (!bitmap_loads_filetype(filetype_RISCOS_GIF))
  {
    printf("load: GIF filetype not claimed\n");
    ok = 0;
  }

  return ok;
}

/* Does the canvas match want, a string of eight R(ed), G(reen) or .
 * (transparent) pixels, row by row? */
static int anim_is(const bitmap_anim_t *anim, int frame, const char *want)
{
  const unsigned int *p;
  unsigned int        c;
  int                 i;

  p = anim->canvas.base;
  for (i = 0; i < 8; i++)
  {
    c = want[i] == 'R' ? colour_rgb(255, 0, 0).primary :
        want[i] == 'G' ? colour_rgb(0, 255, 0).primary : 0;
    if (p[i] != c)
    {
      printf("load: anim.gif: frame %d pixel %d is &%08x\n", frame, i, p[i]);
      return 0;
    }
  }

  return 1;
}

/* anim.gif is a 4x2 screen of three frames: all red (50ms); green and a
 * transparent pixel at (1,0), put back after (100ms, from a delay of 0);
 * then green at (2,1), cleared after. */
static int test_gif_anim(const char *resources)
{
  result_t      rc;
  bitmap_anim_t anim;
  int           ok;
  double        fps;
  int           i;

  ok = 1;

  rc = bitmap_anim_load_gif(NULL, &anim,
                            pathf("%s/resources/test/bitmap/anim.gif",
                                  resources));
  if (rc != result_OK)
  {
    printf("load: anim.gif: rc=&%x\n", rc);
    return 0;
  }

  if (anim.nframes != 3 || anim.canvas.size.w != 4 ||
      anim.canvas.size.h != 2 || anim.frames[0].delay_ms != 50 ||
      anim.frames[1].delay_ms != 100 ||
      anim.frames[1].dispose != bitmap_anim_dispose_PREVIOUS ||
      anim.frames[2].dispose != bitmap_anim_dispose_BACKGROUND)
  {
    printf("load: anim.gif: %d frames, %dx%d\n", anim.nframes,
           anim.canvas.size.w, anim.canvas.size.h);
    ok = 0;
  }
  else
  {
    ok &= anim_is(&anim, 0, "RRRRRRRR");
    bitmap_anim_seek(&anim, 1);
    ok &= anim_is(&anim, 1, "RGRRRRRR");
    bitmap_anim_seek(&anim, 2);
    ok &= anim_is(&anim, 2, "RRRRRRGG");
    bitmap_anim_seek(&anim, 1); /* back: rebuilt from the first frame */
    ok &= anim_is(&anim, 1, "RGRRRRRR");

    /* play frames 1-2 once from t=1000: 1 for 100ms, then 2 for 100ms */
    bitmap_anim_play(&anim, 1, 2, 0, 1000);
    if (bitmap_anim_tick(&anim, 1099) || anim.current != 1 ||
        !bitmap_anim_tick(&anim, 1100) || anim.current != 2 ||
        bitmap_anim_tick(&anim, 1199) || !anim.playing ||
        bitmap_anim_tick(&anim, 1200) || anim.playing || anim.current != 2)
    {
      printf("load: anim.gif: play once went wrong at frame %d\n",
             anim.current);
      ok = 0;
    }

    /* loop frames 0-1 from near the clock's wrap: 0 for 50ms, then 1 */
    bitmap_anim_play(&anim, 0, 1, 1, 0xFFFFFFF0u);
    if (!bitmap_anim_tick(&anim, 0x22u) || anim.current != 1 ||
        !bitmap_anim_tick(&anim, 0x22u + 100) || anim.current != 0)
    {
      printf("load: anim.gif: loop went wrong at frame %d\n", anim.current);
      ok = 0;
    }

    /* three frames in 50 + 100 + 100ms; none with a delay gives 0 */
    fps = bitmap_anim_frame_rate(&anim);
    for (i = 0; i < anim.nframes; i++)
      anim.frames[i].delay_ms = 0;
    if (fps != 12.0 || bitmap_anim_frame_rate(&anim) != 0.0)
    {
      printf("load: anim.gif: frame rate is %g\n", fps);
      ok = 0;
    }
  }

  bitmap_anim_destroy(NULL, &anim);

  return ok;
}

#ifndef DPTLIB_IMAGES_READ_ONLY

/* Three frames survive a save and a load: noise, which fills the table of
 * codes many times over; one colour, which makes the longest strings; and a
 * small one with its own palette and clear pixels. An unwritable path and a
 * frame with no palette are refused. */
static int test_save_gif(void)
{
  static unsigned char pixels[2][300 * 200];
  static colour_t      palettes[2][256];
  static unsigned char small[] = { 7, 3, 9, 7, 7, 3 };

  bitmap_anim_frame_t  frames[3];
  bitmap_anim_t        anim;
  int                  i;
  rng_t                rng;
  int                  ok;
  const char          *fn;
  result_t             rc;
  bitmap_anim_t        back;
  const unsigned char *p;

  for (i = 0; i < 256; i++)
  {
    palettes[0][i] = colour_rgb(i, 255 - i, i / 2);
    palettes[1][i] = colour_rgba(i, i, 0, i == 3 || i == 9 ? 0 : 255);
  }

  rng_seed(&rng, 1);
  for (i = 0; i < NELEMS(pixels[0]); i++)
    pixels[0][i] = (unsigned char) rng_bits(&rng, 8);
  memset(pixels[1], 42, sizeof(pixels[1]));

  memset(&anim, 0, sizeof(anim));
  memset(frames, 0, sizeof(frames));
  anim.canvas.size = SIZE2D(300, 200);
  anim.frames      = frames;
  anim.nframes     = NELEMS(frames);
  anim.loop        = 1;
  for (i = 0; i < 2; i++)
  {
    bitmap_init(NULL, &frames[i].delta, SIZE2D(300, 200), pixelfmt_p8, 300,
                NULL, pixels[i]);
    frames[i].delta.palette = palettes[0];
    frames[i].delay_ms      = 40;
  }
  bitmap_init(NULL, &frames[2].delta, SIZE2D(2, 2), pixelfmt_p8, 3, NULL,
              small);
  frames[2].delta.palette = palettes[1];
  frames[2].pos           = POINT(290, 3);
  frames[2].delay_ms      = 1000;
  frames[2].dispose       = bitmap_anim_dispose_PREVIOUS;

  ok = 1;

  fn = pathf("%sload-test-save.gif", DPTLIB_TMPPREFIX);
  rc = bitmap_anim_save_gif(NULL, &anim, fn);
  if (rc == result_OK)
    rc = bitmap_anim_load_gif(NULL, &back, fn);
  remove(fn);
  if (rc != result_OK)
  {
    printf("save: gif: rc=&%x\n", rc);
    return 0;
  }

  if (back.nframes != 3 || back.canvas.size.w != 300 ||
      back.canvas.size.h != 200 || back.frames[1].delay_ms != 40 ||
      back.frames[2].delay_ms != 1000 || back.frames[2].pos.x != 290 ||
      back.frames[2].pos.y != 3 ||
      back.frames[2].dispose != bitmap_anim_dispose_PREVIOUS)
  {
    printf("save: gif: the frames differ\n");
    ok = 0;
  }
  else
  {
    for (i = 0; i < 2; i++)
      if (memcmp(back.frames[i].delta.base, pixels[i], sizeof(pixels[i])) ||
          memcmp(back.frames[i].delta.palette, palettes[0],
                 sizeof(palettes[0])))
      {
        printf("save: gif: frame %d differs\n", i);
        ok = 0;
      }

    /* 7 and clear; 7 and 7. The padding after each row is not saved */
    p = back.frames[2].delta.base;
    if (p[0] != 7 || p[1] != 3 || p[2] != 7 || p[3] != 7 ||
        colour_get_alpha(&back.frames[2].delta.palette[3]) != 0 ||
        colour_get_alpha(&back.frames[2].delta.palette[7]) != 255)
    {
      printf("save: gif: the small frame differs\n");
      ok = 0;
    }
  }
  bitmap_anim_destroy(NULL, &back);

  if (bitmap_anim_save_gif(NULL, &anim, "/nonexistent-dptlib/x.gif") !=
      result_FOPEN_FAILED)
  {
    printf("save: gif: unwritable path was not refused\n");
    ok = 0;
  }

  frames[1].delta.palette = NULL;
  if (bitmap_anim_save_gif(NULL, &anim, fn) != result_BAD_ARG)
  {
    printf("save: gif: a frame with no palette was not refused\n");
    ok = 0;
  }

  return ok;
}

/* Saving each deep channel order writes R, G, B (and A) in PNG order, so each
 * reloads as the same rgbx8888 or rgba8888 bytes. A paletted bitmap with no
 * palette and an unwritable path are refused. */
static int test_save(void)
{
  static const struct
  {
    pixelfmt_t   fmt;
    unsigned int px; /* R=0x11, G=0x22, B=0x33, A=0x44 */
    int          alpha;
  }
  cases[] =
  {
    { pixelfmt_rgbx8888, 0xFF332211u, 0 },
    { pixelfmt_rgba8888, 0x44332211u, 1 },
    { pixelfmt_bgrx8888, 0xFF112233u, 0 },
    { pixelfmt_bgra8888, 0x44112233u, 1 },
    { pixelfmt_xbgr8888, 0x112233FFu, 0 },
    { pixelfmt_abgr8888, 0x11223344u, 1 },
    { pixelfmt_xrgb8888, 0x332211FFu, 0 },
    { pixelfmt_argb8888, 0x33221144u, 1 }
  };
  static const unsigned char rgb[]  = { 0x11, 0x22, 0x33, 0xFF };
  static const unsigned char rgba[] = { 0x11, 0x22, 0x33, 0x44 };

  const char   *fn;
  unsigned int  px;
  unsigned char p8;
  bitmap_t      bm;
  bitmap_t      rt;
  result_t      rc;
  size_t        i;
  int           ok;

  fn = pathf("%sload-test-save.png", DPTLIB_TMPPREFIX);
  ok = 1;
  for (i = 0; i < NELEMS(cases); i++)
  {
    px = cases[i].px;
    bitmap_init(NULL, &bm, SIZE2D(1, 1), cases[i].fmt, 4, NULL, &px);
    rc = bitmap_save_png(NULL, &bm, fn);
    if (rc == result_OK)
      rc = bitmap_load_png(NULL, &rt, fn);
    remove(fn);
    if (rc != result_OK)
    {
      printf("save: format %d: rc=&%x\n", (int) cases[i].fmt, rc);
      ok = 0;
      continue;
    }

    if (rt.format != (cases[i].alpha ? pixelfmt_rgba8888 : pixelfmt_rgbx8888))
    {
      printf("save: format %d: reloaded as format %d\n", (int) cases[i].fmt,
             (int) rt.format);
      ok = 0;
    }
    else
    {
      ok &= row_is(&rt, "save", 0, cases[i].alpha ? rgba : rgb, 4);
    }
    load_free(&rt);
  }

  p8 = 0;
  bitmap_init(NULL, &bm, SIZE2D(1, 1), pixelfmt_p8, 1, NULL, &p8);
  if (bitmap_save_png(NULL, &bm, fn) != result_NOT_SUPPORTED)
  {
    printf("save: p8 with no palette was not refused\n");
    ok = 0;
  }

  px = 0;
  bitmap_init(NULL, &bm, SIZE2D(1, 1), pixelfmt_rgbx8888, 4, NULL, &px);
  if (bitmap_save_png(NULL, &bm, "/nonexistent-dptlib/x.png") !=
      result_FOPEN_FAILED)
  {
    printf("save: unwritable path was not refused\n");
    ok = 0;
  }

  return ok;
}

#endif /* DPTLIB_IMAGES_READ_ONLY */

/* ----------------------------------------------------------------------- */

result_t bitmap_load_test(const char *resources)
{
  int ok;

  ok  = test_grey(resources);
  ok &= test_grey16(resources);
  ok &= test_grey_alpha(resources);
  ok &= test_palette(resources);
  ok &= test_palette_depths(resources);
  ok &= test_deep(resources);
  ok &= test_load_deep(resources);
  ok &= test_load_y8(resources);
  ok &= test_interlaced(resources);
  ok &= test_colour_key(resources);
  ok &= test_errors(resources);
  ok &= test_jpeg(resources);
  ok &= test_gif(resources);
  ok &= test_gif_anim(resources);
#ifndef DPTLIB_IMAGES_READ_ONLY
  ok &= test_save_gif();
  ok &= test_save();
#endif

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}
