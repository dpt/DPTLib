/* framebuf/kmeans/test/kmeans-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"

#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/kmeans.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/wu.h"

#include "test/all-tests.h"

#define W 64
#define H 64

static int palette_has(const colour_t     *palette,
                       int                 n,
                       pixelfmt_rgbx8888_t px)
{
  int i;

  for (i = 0; i < n; i++)
    if ((palette[i].primary & 0x00FFFFFFu) == (px & 0x00FFFFFFu))
      return 1;

  return 0;
}

/* total squared error of the pixels mapped to their nearest palette entries */
static double palette_error(const pixelfmt_rgbx8888_t *pixels,
                            const colour_t            *palette,
                            int                        n)
{
  double       total;
  int          i, j;
  int          best;
  unsigned int r, g, b;
  int          dr, dg, db;
  int          d;

  total = 0.0;
  for (i = 0; i < W * H; i++)
  {
    best = 3 * 255 * 255 + 1;
    for (j = 0; j < n; j++)
    {
      colour_get_rgb(&palette[j], &r, &g, &b);
      dr = (int) PIXELFMT_Rxxx8888(pixels[i]) - (int) r;
      dg = (int) PIXELFMT_xGxx8888(pixels[i]) - (int) g;
      db = (int) PIXELFMT_xxBx8888(pixels[i]) - (int) b;
      d  = dr * dr + dg * dg + db * db;
      if (d < best)
        best = d;
    }
    total += best;
  }

  return total;
}

/* a gradient, or skewed noise */
static void fill(pixelfmt_rgbx8888_t *pixels, int noise)
{
  uint32_t     seed;
  int          x, y;
  unsigned int r, g, b;

  seed = 1;
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
    {
      if (noise)
      {
        seed = seed * 1664525u + 1013904223u;
        r    = seed >> 24;
        g    = (((seed >> 16) & 255) * r) >> 8;
        b    = (((seed >> 8) & 255) * g) >> 8;
      }
      else
      {
        r = x * 4;
        g = y * 4;
        b = (x + y) * 2;
      }
      pixels[y * W + x] = PIXELFMT_MAKE_RGBA8888(r, g, b, 255);
    }
}

result_t kmeans_test(const char *resources)
{
  static const pixelfmt_rgbx8888_t few[5] =
  {
    0x000000u, 0xFFFFFFu, 0x0000FFu, 0x123456u, 0x00FF00u
  };
  static const int sizes[] = { 5, 16 };

  result_t                   rc;
  static pixelfmt_rgbx8888_t pixels[W * H];
  bitmap_t                   bm;
  size2d_t                   size = { W, H };
  colour_t                   palette[kmeans_MAX_COLOURS];
  colour_t                   again[kmeans_MAX_COLOURS];
  int                        nfound;
  int                        i, j;
  int                        noise;
  double                     wu_error, kmeans_error;

  (void) resources;

  rc = bitmap_init(NULL, &bm, size, pixelfmt_rgbx8888, W * 4, NULL, pixels);
  if (rc != result_OK)
    return result_TEST_FAILED;

  /* 1. colours in separate bins come back exactly, whether or not the palette
   * is filled */
  for (i = 0; i < W * H; i++)
    pixels[i] = few[i % 5] | 0xFF000000u;

  for (j = 0; j < (int) NELEMS(sizes); j++)
  {
    rc = kmeans_make_palette(NULL, &bm, sizes[j], palette, &nfound);
    if (rc != result_OK || nfound != 5)
    {
      printf("kmeans: expected 5 colours, got %d (rc %d)\n", nfound, rc);
      return result_TEST_FAILED;
    }
    for (i = 0; i < 5; i++)
    {
      if (!palette_has(palette, nfound, few[i]))
      {
        printf("kmeans: colour %06x missing\n", few[i]);
        return result_TEST_FAILED;
      }
    }
  }

  /* 2. the point of it all: a full palette with less error than Wu's */
  for (noise = 0; noise < 2; noise++)
  {
    fill(pixels, noise);

    for (i = kmeans_MIN_COLOURS; i <= kmeans_MAX_COLOURS; i *= 2)
    {
      rc = wu_make_palette(NULL, &bm, i, palette, &nfound);
      if (rc != result_OK)
        return result_TEST_FAILED;
      wu_error = palette_error(pixels, palette, nfound);

      rc = kmeans_make_palette(NULL, &bm, i, palette, &nfound);
      if (rc != result_OK || nfound != i)
      {
        printf("kmeans: N=%d gave %d colours (rc %d)\n", i, nfound, rc);
        return result_TEST_FAILED;
      }
      kmeans_error = palette_error(pixels, palette, nfound);

      if (kmeans_error > wu_error)
      {
        printf("kmeans: N=%d error %f above Wu's %f\n", i, kmeans_error,
               wu_error);
        return result_TEST_FAILED;
      }
    }
  }

  /* 3. the same image gives the same palette */
  rc = kmeans_make_palette(NULL, &bm, 16, palette, &nfound);
  if (rc == result_OK)
    rc = kmeans_make_palette(NULL, &bm, 16, again, &nfound);
  if (rc != result_OK || memcmp(palette, again, 16 * sizeof(*palette)) != 0)
  {
    printf("kmeans: palette not repeatable (rc %d)\n", rc);
    return result_TEST_FAILED;
  }

  /* 4. bad arguments */
  if (kmeans_make_palette(NULL, &bm, 1, palette, &nfound) != result_BAD_ARG ||
      kmeans_make_palette(NULL, &bm, 257, palette, &nfound) != result_BAD_ARG)
  {
    printf("kmeans: bad palette size accepted\n");
    return result_TEST_FAILED;
  }

  bm.format = pixelfmt_bgrx8888;
  if (kmeans_make_palette(NULL, &bm, 16, palette, &nfound) != result_BAD_ARG)
  {
    printf("kmeans: bad format accepted\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}
