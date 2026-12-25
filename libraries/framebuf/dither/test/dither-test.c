/* framebuf/dither/test/dither-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"

#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/dither.h"
#include "framebuf/pixelfmt.h"

#include "test/all-tests.h"

#define W 64
#define H 64

static unsigned int get_index(const bitmap_t *bm, int x, int y)
{
  const unsigned char *row;
  int                  log2bpp;

  row     = (const unsigned char *) bm->base + y * bm->rowbytes;
  log2bpp = pixelfmt_log2bpp(bm->format);

  switch (log2bpp)
  {
  case 0:  return (row[x >> 3] >> (x & 7)) & 1;
  case 1:  return (row[x >> 2] >> ((x & 3) << 1)) & 3;
  case 2:  return (row[x >> 1] >> ((x & 1) << 2)) & 15;
  default: return row[x];
  }
}

static void free_bitmap(bitmap_t *bm)
{
  if (bm == NULL)
    return;

  free(bm->base);
  free(bm->palette);
  free(bm);
}

static int same_pixels(const bitmap_t *a, const bitmap_t *b)
{
  int x, y;

  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      if (get_index(a, x, y) != get_index(b, x, y))
        return 0;

  return 1;
}

/* Does dithering over a spoiled bitmap match dithering to a new one? */
static int into_matches(const bitmap_t         *src,
                        const dither_options_t *opts,
                        dither_scratch_t       *scratch)
{
  bitmap_t *ref;
  bitmap_t *out;
  size_t    palette_size;
  int       same;

  ref = NULL;
  out = NULL;
  same = 0;
  if (dither_bitmap(NULL, src, opts, &ref) == result_OK &&
      dither_bitmap(NULL, src, opts, &out) == result_OK)
  {
    palette_size = pixelfmt_paletted_nentries(out->format) *
                   sizeof(*out->palette);
    memset(out->base, 0xFF, (size_t) out->rowbytes * H);
    memset(out->palette, 0x55, palette_size);
    same = dither_bitmap_into(NULL, src, opts, scratch, out) == result_OK &&
           same_pixels(ref, out) &&
           memcmp(ref->palette, out->palette, palette_size) == 0;
  }
  free_bitmap(out);
  free_bitmap(ref);

  return same;
}

result_t dither_test(const char *resources)
{
  static const struct
  {
    int        ncolours;
    pixelfmt_t fmt;
  }
  formats[] =
  {
    { 1,   pixelfmt_p1 },
    { 2,   pixelfmt_p1 },
    { 3,   pixelfmt_p2 },
    { 16,  pixelfmt_p4 },
    { 17,  pixelfmt_p8 },
    { 256, pixelfmt_p8 }
  };
  static const dither_method_t linear_methods[] =
  {
    dither_FLOYD_STEINBERG,
    dither_RIEMERSMA,
    dither_BAYER_8,
    dither_KNOLL,
    dither_YLILUOMA
  };

  result_t            rc;
  pixelfmt_rgbx8888_t pixels[W * H];
  bitmap_t            src;
  size2d_t            size = { W, H };
  colour_t            palette[256];
  dither_options_t    opts;
  bitmap_t           *out;
  bitmap_t           *ref;
  int                 method;
  unsigned long       sum;
  unsigned int        r, g, b;
  int                 mean;
  int                 x, y;
  int                 i;
  dither_scratch_t    scratch;
  int                *kept;
  bitmap_t            narrow;
  unsigned char       levels[W * H];
  bitmap_t            mask;
  bitmap_t           *plain;
  int                 differs;

  (void) resources;

  /* horizontal grey ramp */
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      pixels[y * W + x] = PIXELFMT_MAKE_RGBA8888(x * 4, x * 4, x * 4, 255);

  rc = bitmap_init(NULL, &src, size, pixelfmt_rgbx8888, W * 4, NULL, pixels);
  if (rc != result_OK)
    return result_TEST_FAILED;

  for (i = 0; i < 256; i++)
    palette[i] = colour_rgb(i, 255 - i, (i * 7) & 255);

  memset(&opts, 0, sizeof(opts));
  opts.method     = dither_FLOYD_STEINBERG;
  opts.palette    = palette;
  opts.strength   = 100;
  opts.serpentine = 1;

  /* 1. output format follows the palette size; indices stay in range */
  for (i = 0; i < (int) (sizeof(formats) / sizeof(formats[0])); i++)
  {
    opts.ncolours = formats[i].ncolours;
    rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc != result_OK || out->format != formats[i].fmt)
    {
      printf("dither: %d colours gave format %d (rc %d)\n",
             opts.ncolours, out ? (int) out->format : -1, rc);
      free_bitmap(out);
      return result_TEST_FAILED;
    }
    for (y = 0; y < H; y++)
    {
      for (x = 0; x < W; x++)
      {
        if (get_index(out, x, y) >= (unsigned int) opts.ncolours)
        {
          printf("dither: index out of range for %d colours\n",
                 opts.ncolours);
          free_bitmap(out);
          return result_TEST_FAILED;
        }
      }
    }
    free_bitmap(out);
  }

  /* 2. each method but Nearest preserves the ramp's mean against a two-colour
   * palette, scanning raster and serpentine (Atkinson drops a quarter of the
   * error, so it is excluded) */
  palette[0] = colour_rgb(0, 0, 0);
  palette[1] = colour_rgb(255, 255, 255);
  opts.ncolours = 2;

  for (i = 0; i < 2 * dither__LIMIT; i++)
  {
    method = i / 2;
    if (method == dither_NONE || method == dither_ATKINSON)
      continue;

    opts.method     = (dither_method_t) method;
    opts.serpentine = i & 1;
    rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc != result_OK)
      return result_TEST_FAILED;

    sum = 0;
    for (y = 0; y < H; y++)
    {
      for (x = 0; x < W; x++)
      {
        colour_get_rgb(&out->palette[get_index(out, x, y)], &r, &g, &b);
        sum += r;
      }
    }
    free_bitmap(out);

    /* the ramp's mean is 126 */
    mean = (int) (sum / (W * H));
    if (mean < 122 || mean > 130)
    {
      printf("dither: method %d mean %d, expected ~126\n", method, mean);
      return result_TEST_FAILED;
    }
  }

  /* 3. serpentine differs from raster order */
  opts.method     = dither_FLOYD_STEINBERG;
  opts.serpentine = 1;
  rc = dither_bitmap(NULL, &src, &opts, &ref);
  if (rc != result_OK)
    return result_TEST_FAILED;

  opts.serpentine = 0;
  rc = dither_bitmap(NULL, &src, &opts, &out);
  if (rc != result_OK || same_pixels(ref, out))
  {
    printf("dither: serpentine made no difference\n");
    free_bitmap(ref);
    free_bitmap(out);
    return result_TEST_FAILED;
  }
  free_bitmap(ref);
  free_bitmap(out);

  /* 4. strength 0 matches no dithering */
  opts.method   = dither_NONE;
  opts.strength = 100;
  rc = dither_bitmap(NULL, &src, &opts, &ref);
  if (rc != result_OK)
    return result_TEST_FAILED;

  opts.method   = dither_STUCKI;
  opts.strength = 0;
  rc = dither_bitmap(NULL, &src, &opts, &out);
  if (rc != result_OK || !same_pixels(ref, out))
  {
    printf("dither: strength 0 differs from none\n");
    free_bitmap(ref);
    free_bitmap(out);
    return result_TEST_FAILED;
  }
  free_bitmap(ref);
  free_bitmap(out);

  /* 5. flat sRGB grey 128 against black and white, diffused and ordered: in
   * sRGB about half the pixels light, in linear light about 22% (128
   * decodes to 0.216) */
  for (i = 0; i < W * H; i++)
    pixels[i] = PIXELFMT_MAKE_RGBA8888(128, 128, 128, 255);

  opts.strength   = 100;
  opts.serpentine = 1;

  for (i = 0; i < 2 * (int) NELEMS(linear_methods); i++)
  {
    opts.method = linear_methods[i / 2];
    opts.linear = i & 1;
    rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc != result_OK)
      return result_TEST_FAILED;

    sum = 0;
    for (y = 0; y < H; y++)
      for (x = 0; x < W; x++)
        sum += get_index(out, x, y);
    free_bitmap(out);

    mean = (int) (sum * 100 / (W * H));
    if (mean < (opts.linear ? 19 : 47) || mean > (opts.linear ? 25 : 53))
    {
      printf("dither: method %d linear %d lit %d%% of pixels\n",
             opts.method, opts.linear, mean);
      return result_TEST_FAILED;
    }
  }
  opts.linear = 0;

  /* 6. a flat skin tone against 256 greys keeps the grey Nearest picks: the
   * chroma error, which no grey can express, must not build up until the
   * channels clip */
  for (i = 0; i < W * H; i++)
    pixels[i] = PIXELFMT_MAKE_RGBA8888(230, 150, 120, 255);
  for (i = 0; i < 256; i++)
    palette[i] = colour_rgb(i, i, i);
  opts.ncolours = 256;

  opts.method = dither_NONE;
  rc = dither_bitmap(NULL, &src, &opts, &ref);
  if (rc != result_OK)
    return result_TEST_FAILED;
  colour_get_rgb(&ref->palette[get_index(ref, 0, 0)], &r, &g, &b);
  free_bitmap(ref);

  for (i = 0; i < 2; i++)
  {
    opts.method = i ? dither_RIEMERSMA : dither_FLOYD_STEINBERG;
    rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc != result_OK)
      return result_TEST_FAILED;

    sum = 0;
    for (y = 0; y < H; y++)
      for (x = 0; x < W; x++)
        sum += get_index(out, x, y);
    free_bitmap(out);

    mean = (int) (sum / (W * H));
    if (mean < (int) r - 3 || mean > (int) r + 3)
    {
      printf("dither: method %d took skin tone to grey %d, expected ~%u\n",
             opts.method, mean, r);
      return result_TEST_FAILED;
    }
  }
  opts.ncolours = 2;

  /* 7. dithering into an existing bitmap matches, whatever it held and
   * whichever dithers shared the scratch before */
  memset(&scratch, 0, sizeof(scratch));
  for (method = 0; method < dither__LIMIT; method++)
  {
    for (i = 0; i < (int) (sizeof(formats) / sizeof(formats[0])); i++)
    {
      opts.method   = (dither_method_t) method;
      opts.ncolours = formats[i].ncolours;
      if (!into_matches(&src, &opts, &scratch))
      {
        printf("dither: into differs for method %d, %d colours\n",
               method, opts.ncolours);
        dither_scratch_free(NULL, &scratch);
        return result_TEST_FAILED;
      }
    }
  }

  /* a scratch big enough is kept */
  kept = scratch.err;
  if (!into_matches(&src, &opts, &scratch) || scratch.err != kept)
  {
    printf("dither: into did not keep its scratch\n");
    dither_scratch_free(NULL, &scratch);
    return result_TEST_FAILED;
  }

  /* an unsuitable bitmap is refused and left alone */
  opts.method   = dither_FLOYD_STEINBERG;
  opts.ncolours = 2;
  rc = dither_bitmap(NULL, &src, &opts, &out);
  if (rc != result_OK)
  {
    dither_scratch_free(NULL, &scratch);
    return result_TEST_FAILED;
  }
  memset(out->base, 0xAA, (size_t) out->rowbytes * H);
  narrow = src;
  narrow.size.w = W - 8; /* needs the same rowbytes at 1bpp */
  rc = dither_bitmap_into(NULL, &narrow, &opts, &scratch, out);
  if (rc == result_BAD_ARG)
  {
    opts.ncolours = 256;
    rc = dither_bitmap_into(NULL, &src, &opts, &scratch, out);
    opts.ncolours = 2;
  }
  x = ((unsigned char *) out->base)[0];
  free_bitmap(out);
  dither_scratch_free(NULL, &scratch);
  if (rc != result_BAD_ARG || x != 0xAA)
  {
    printf("dither: into accepted an unsuitable bitmap\n");
    return result_TEST_FAILED;
  }
  if (scratch.err != NULL || scratch.allocated != 0)
  {
    printf("dither: scratch not left zeroed\n");
    return result_TEST_FAILED;
  }

  /* 8. a mask scales the strength per pixel: all 255 changes nothing, a
   * pixel at 0 comes out as at strength 0 whatever its neighbours do, and
   * half way differs from both */
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      pixels[y * W + x] = PIXELFMT_MAKE_RGBA8888(x * 4, x * 4, x * 4, 255);
  for (i = 0; i < 4; i++)
    palette[i] = colour_rgb(i * 85, i * 85, i * 85);
  opts.ncolours = 4;

  rc = bitmap_init(NULL, &mask, size, pixelfmt_y8, W, NULL, levels);
  if (rc != result_OK)
    return result_TEST_FAILED;

  for (i = 0; i < 2 * dither__LIMIT; i++)
  {
    opts.method = (dither_method_t) (i / 2);
    opts.linear = i & 1;

    ref   = NULL;
    plain = NULL;
    out   = NULL;

    opts.mask = NULL;
    rc = dither_bitmap(NULL, &src, &opts, &ref);
    opts.strength = 0;
    if (rc == result_OK)
      rc = dither_bitmap(NULL, &src, &opts, &plain);
    opts.strength = 100;

    opts.mask = &mask;
    memset(levels, 255, sizeof(levels));
    if (rc == result_OK)
      rc = dither_bitmap(NULL, &src, &opts, &out);
    differs = rc != result_OK || !same_pixels(ref, out);
    free_bitmap(out);
    out = NULL;

    /* a checkerboard, so that every pixel at 0 has dithered neighbours */
    for (y = 0; y < H; y++)
      for (x = 0; x < W; x++)
        levels[y * W + x] = ((x ^ y) & 1) ? 255 : 0;
    if (rc == result_OK)
      rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc == result_OK)
      for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
          if (levels[y * W + x] == 0 &&
              get_index(out, x, y) != get_index(plain, x, y))
            differs = 1;
    free_bitmap(out);
    out = NULL;

    memset(levels, 128, sizeof(levels));
    if (rc == result_OK)
      rc = dither_bitmap(NULL, &src, &opts, &out);
    if (rc == result_OK && opts.method != dither_NONE &&
        (same_pixels(out, ref) || same_pixels(out, plain)))
      differs = 1;

    free_bitmap(out);
    free_bitmap(plain);
    free_bitmap(ref);
    if (rc != result_OK || differs)
    {
      printf("dither: mask wrong for method %d linear %d (rc %d)\n",
             opts.method, opts.linear, rc);
      return result_TEST_FAILED;
    }
  }
  opts.linear = 0;

  /* a mask of another size is refused */
  mask.size.w = W - 1;
  if (dither_bitmap(NULL, &src, &opts, &out) != result_BAD_ARG)
  {
    printf("dither: bad mask size accepted\n");
    return result_TEST_FAILED;
  }
  opts.mask = NULL;

  /* 9. bad arguments */
  opts.strength = 101;
  if (dither_bitmap(NULL, &src, &opts, &out) != result_BAD_ARG)
  {
    printf("dither: bad strength accepted\n");
    return result_TEST_FAILED;
  }
  opts.strength = 100;
  opts.ncolours = 0;
  if (dither_bitmap(NULL, &src, &opts, &out) != result_BAD_ARG)
  {
    printf("dither: bad palette size accepted\n");
    return result_TEST_FAILED;
  }
  opts.ncolours = 2;
  src.format = pixelfmt_bgrx8888;
  if (dither_bitmap(NULL, &src, &opts, &out) != result_BAD_ARG)
  {
    printf("dither: bad format accepted\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}
