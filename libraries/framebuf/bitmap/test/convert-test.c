/* framebuf/bitmap/test/convert-test.c -- bitmap palette, clear, convert and fill tests */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"

#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/pattern.h"
#include "framebuf/pixelfmt.h"
#include "io/filetype.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

#define FAIL(what) \
  do { printf("  failed: %s\n", what); goto Failure; } while (0)

/* source bitmaps carry this much padding at the end of every row, which the
 * converters must skip */
#define PAD 3

#define RGB_MASK 0x00FFFFFFu

/* A palette whose every entry differs, so a wrong index shows. */
static void mk_palette(colour_t *pal)
{
  int i;

  for (i = 0; i < 256; i++)
    pal[i] = colour_rgb(i, 255 - i, i ^ 0x5A);
}

static unsigned int expect_bgrx(int i)
{
  return ((unsigned int) i << 16) | ((unsigned int) (255 - i) << 8) |
         (unsigned int) (i ^ 0x5A);
}

static unsigned int expect_rgbx(int i)
{
  return (unsigned int) i | ((unsigned int) (255 - i) << 8) |
         ((unsigned int) (i ^ 0x5A) << 16);
}

/* Store index "v" at (x,y) of paletted "bm": p1, p2 and p4 pack the leftmost
 * pixel in the low bits. */
static void put_index(bitmap_t *bm, int x, int y, int v)
{
  unsigned char *row;

  row = (unsigned char *) bm->base + y * bm->rowbytes;
  switch (bm->format)
  {
  case pixelfmt_p1:
    row[x >> 3] |= (unsigned char) (v << (x & 7));
    break;
  case pixelfmt_p2:
    row[x >> 2] |= (unsigned char) (v << (2 * (x & 3)));
    break;
  case pixelfmt_p4:
    row[x >> 1] |= (unsigned char) (v << ((x & 1) * 4));
    break;
  default:
    row[x] = (unsigned char) v;
    break;
  }
}

/* The index stored at (x,y): varies along and down, wrapping at "n". */
static int index_at(int x, int y, int n)
{
  return (x * 3 + y * 5 + 1) % n;
}

/* Does "out", a 32bpp conversion of "src", hold the expected colours? */
static int check_converted(const bitmap_t *src,
                           const bitmap_t *out,
                           int             n,
                           int             rgbx)
{
  const unsigned int *row;
  unsigned int        want;
  int                 x, y;

  if (out->size.w != src->size.w || out->size.h != src->size.h)
    return 0;

  for (y = 0; y < src->size.h; y++)
  {
    row = (const unsigned int *) ((const char *) out->base + y * out->rowbytes);
    for (x = 0; x < src->size.w; x++)
    {
      want = rgbx ? expect_rgbx(index_at(x, y, n))
                  : expect_bgrx(index_at(x, y, n));
      if ((row[x] & RGB_MASK) != want)
        return 0;
    }
  }

  return 1;
}

static void free_converted(bitmap_t *bm)
{
  if (bm == NULL)
    return;

  free(bm->base);
  free(bm->palette);
  free(bm);
}

/* ----------------------------------------------------------------------- */

static int test_set_palette(void)
{
  colour_t  pal[256];
  bitmap_t  bm;
  colour_t *first;

  printf("test: set_palette copies, reuses, drops and ignores deep formats\n");

  mk_palette(pal);

  if (bitmap_init(NULL, &bm, SIZE2D(1, 1), pixelfmt_p4, 1, pal, NULL) !=
      result_OK)
    return 0;
  first = bm.palette;
  if (first == NULL || first == pal || memcmp(first, pal, 16 * sizeof(*pal)))
    return 0;

  /* a second palette goes into the same buffer */
  if (bitmap_set_palette(NULL, &bm, pal + 16) != result_OK ||
      bm.palette != first ||
      memcmp(bm.palette, pal + 16, 16 * sizeof(*pal)))
    return 0;

  if (bitmap_set_palette(NULL, &bm, NULL) != result_OK || bm.palette != NULL)
    return 0;

  /* deep formats have no palette to set */
  if (bitmap_init(NULL, &bm, SIZE2D(1, 1), pixelfmt_bgrx8888, 4, pal, NULL) !=
      result_OK || bm.palette != NULL)
    return 0;

  return 1;
}

/* ----------------------------------------------------------------------- */

static int test_clear(void)
{
  colour_t       pal[256];
  unsigned char  buf[64];
  unsigned short px16[2 * 4];
  unsigned int   px32[2 * 4];
  bitmap_t       bm;
  int            i;

  static const struct
  {
    pixelfmt_t    fmt;
    int           index;
    unsigned char byte;
  }
  packed[] =
  {
    { pixelfmt_p1, 1, 0xFF },
    { pixelfmt_p2, 2, 0xAA },
    { pixelfmt_p4, 5, 0x55 },
    { pixelfmt_p8, 7, 0x07 },
  };

  printf("test: clear fills every depth with the colour's pixel\n");

  mk_palette(pal);

  for (i = 0; i < (int) NELEMS(packed); i++)
  {
    if (bitmap_init(NULL, &bm, SIZE2D(8, 4), packed[i].fmt, 8, pal, buf) !=
        result_OK)
      return 0;
    memset(buf, 0, sizeof(buf));
    bitmap_clear(&bm, pal[packed[i].index]);
    bitmap_set_palette(NULL, &bm, NULL);
    if (buf[0] != packed[i].byte || buf[31] != packed[i].byte || buf[32] != 0)
    {
      printf("  failed: packed format %d\n", packed[i].fmt);
      return 0;
    }
  }

  /* 16bpp, with a padding pixel per row left alone */
  bitmap_init(NULL, &bm, SIZE2D(3, 2), pixelfmt_rgb565, 8, NULL, px16);
  memset(px16, 0, sizeof(px16));
  bitmap_clear(&bm, colour_rgb(255, 0, 0));
  if (px16[0] != 0x1F || px16[2] != 0x1F || px16[3] != 0 ||
      px16[4] != 0x1F || px16[6] != 0x1F || px16[7] != 0)
    FAIL("rgb565");

  /* 32bpp: opaque white is all 0xFF bytes, so takes a memset... */
  bitmap_init(NULL, &bm, SIZE2D(3, 2), pixelfmt_rgbx8888, 16, NULL, px32);
  memset(px32, 0, sizeof(px32));
  bitmap_clear(&bm, colour_rgb(255, 255, 255));
  if (px32[0] != 0xFFFFFFFFu || px32[6] != 0xFFFFFFFFu)
    FAIL("32bpp white");

  /* ...otherwise a pixel loop that leaves the padding alone */
  memset(px32, 0, sizeof(px32));
  bitmap_clear(&bm, colour_rgb(255, 0, 0));
  if ((px32[0] & RGB_MASK) != 0xFF || (px32[2] & RGB_MASK) != 0xFF ||
      px32[3] != 0 || (px32[4] & RGB_MASK) != 0xFF ||
      (px32[6] & RGB_MASK) != 0xFF || px32[7] != 0)
    FAIL("32bpp red");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

static int test_convert_paletted(void)
{
  static const struct
  {
    pixelfmt_t fmt;
    int        log2bpp;
  }
  fmts[] =
  {
    { pixelfmt_p1, 0 },
    { pixelfmt_p2, 1 },
    { pixelfmt_p4, 2 },
    { pixelfmt_p8, 3 },
  };

  colour_t      pal[256];
  unsigned char buf[16 * 8];
  unsigned int  into[13 * 3];
  bitmap_t      src;
  bitmap_t      dst;
  bitmap_t     *out;
  int           i;
  int           n;
  int           rowbytes;
  int           x, y;

  printf("test: convert and convert_into expand paletted bitmaps to 32bpp\n");

  mk_palette(pal);

  for (i = 0; i < (int) NELEMS(fmts); i++)
  {
    /* an odd width, so p4 has a lone last pixel and p1/p2 a part byte */
    n        = 1 << (1 << fmts[i].log2bpp);
    rowbytes = ((13 << fmts[i].log2bpp) + 7) / 8 + PAD;

    memset(buf, 0, sizeof(buf));
    if (bitmap_init(NULL, &src, SIZE2D(13, 3), fmts[i].fmt, rowbytes, pal,
                    buf) != result_OK)
      return 0;
    for (y = 0; y < 3; y++)
      for (x = 0; x < 13; x++)
        put_index(&src, x, y, index_at(x, y, n));

    if (bitmap_convert(NULL, &src, pixelfmt_bgrx8888, &out) != result_OK ||
        out->format != pixelfmt_bgrx8888 || !check_converted(&src, out, n, 0))
    {
      printf("  failed: format %d to bgrx8888\n", fmts[i].fmt);
      free_converted(out);
      goto Failure;
    }
    free_converted(out);

    if (bitmap_convert(NULL, &src, pixelfmt_rgbx8888, &out) != result_OK ||
        out->format != pixelfmt_rgbx8888 || !check_converted(&src, out, n, 1))
    {
      printf("  failed: format %d to rgbx8888\n", fmts[i].fmt);
      free_converted(out);
      goto Failure;
    }
    free_converted(out);

    if (bitmap_convert(NULL, &src, pixelfmt_rgb565, &out) !=
        result_NOT_SUPPORTED || out != NULL)
    {
      printf("  failed: format %d to rgb565 accepted\n", fmts[i].fmt);
      goto Failure;
    }

    bitmap_init(NULL, &dst, SIZE2D(13, 3), pixelfmt_bgrx8888, 13 * 4, NULL,
                into);
    if (bitmap_convert_into(&src, pixelfmt_bgrx8888, &dst) != result_OK ||
        !check_converted(&src, &dst, n, 0))
    {
      printf("  failed: format %d into bgrx8888\n", fmts[i].fmt);
      goto Failure;
    }

    /* only p8 converts into rgbx8888 */
    if (fmts[i].fmt == pixelfmt_p8)
    {
      bitmap_init(NULL, &dst, SIZE2D(13, 3), pixelfmt_rgbx8888, 13 * 4, NULL,
                  into);
      if (bitmap_convert_into(&src, pixelfmt_rgbx8888, &dst) != result_OK ||
          !check_converted(&src, &dst, n, 1))
        FAIL("p8 into rgbx8888");
    }
    else if (bitmap_convert_into(&src, pixelfmt_rgbx8888, &dst) !=
             result_NOT_SUPPORTED)
    {
      printf("  failed: format %d into rgbx8888 accepted\n", fmts[i].fmt);
      goto Failure;
    }

    if (bitmap_convert_into(&src, pixelfmt_rgb565, &dst) !=
        result_NOT_SUPPORTED)
    {
      printf("  failed: format %d into rgb565 accepted\n", fmts[i].fmt);
      goto Failure;
    }

    bitmap_set_palette(NULL, &src, NULL);
  }

  return 1;

Failure:
  bitmap_set_palette(NULL, &src, NULL);
  return 0;
}

/* ----------------------------------------------------------------------- */

static int test_convert_16bpp(void)
{
  unsigned short px[2 * 3];
  unsigned int   out[2 * 2];
  bitmap_t       src;
  bitmap_t       dst;

  printf("test: convert_into widens 16bpp so full scale reaches 255\n");

  /* rgb565: red, green, blue, mid grey; one padding pixel per row */
  px[0] = (unsigned short) PIXELFMT_MAKE_RGB565(31, 0, 0);
  px[1] = (unsigned short) PIXELFMT_MAKE_RGB565(0, 63, 0);
  px[2] = 0xDEAD;
  px[3] = (unsigned short) PIXELFMT_MAKE_RGB565(0, 0, 31);
  px[4] = (unsigned short) PIXELFMT_MAKE_RGB565(16, 32, 16);
  px[5] = 0xDEAD;

  bitmap_init(NULL, &src, SIZE2D(2, 2), pixelfmt_rgb565, 6, NULL, px);
  bitmap_init(NULL, &dst, SIZE2D(2, 2), pixelfmt_bgrx8888, 8, NULL, out);
  if (bitmap_convert_into(&src, pixelfmt_bgrx8888, &dst) != result_OK)
    FAIL("rgb565");
  if ((out[0] & RGB_MASK) != 0xFF0000 || (out[1] & RGB_MASK) != 0x00FF00 ||
      (out[2] & RGB_MASK) != 0x0000FF || (out[3] & RGB_MASK) != 0x848284)
    FAIL("rgb565 pixels");

  /* rgbx5551: white, and five-bit 16 in every channel */
  px[0] = (unsigned short) PIXELFMT_MAKE_RGBX5551(31, 31, 31);
  px[1] = (unsigned short) PIXELFMT_MAKE_RGBX5551(16, 16, 16);
  bitmap_init(NULL, &src, SIZE2D(2, 1), pixelfmt_rgbx5551, 6, NULL, px);
  bitmap_init(NULL, &dst, SIZE2D(2, 1), pixelfmt_bgrx8888, 8, NULL, out);
  if (bitmap_convert_into(&src, pixelfmt_bgrx8888, &dst) != result_OK)
    FAIL("rgbx5551");
  if ((out[0] & RGB_MASK) != 0xFFFFFF || (out[1] & RGB_MASK) != 0x848484)
    FAIL("rgbx5551 pixels");

  if (bitmap_convert_into(&src, pixelfmt_rgbx8888, &dst) !=
      result_NOT_SUPPORTED)
    FAIL("rgbx5551 into rgbx8888 accepted");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

static int test_convert_unsupported(void)
{
  unsigned int px[1];
  bitmap_t     src;
  bitmap_t     dst;
  bitmap_t    *out;

  printf("test: compressed and deep sources are refused, but 32bpp to "
         "32bpp copies\n");

  bitmap_init(NULL, &dst, SIZE2D(1, 1), pixelfmt_bgrx8888, 4, NULL, px);

  px[0] = 0x00112233u;
  bitmap_init(NULL, &src, SIZE2D(1, 1), pixelfmt_rgbx8888, 4, NULL, px);
  if (bitmap_convert(NULL, &src, pixelfmt_bgra8888, &out) != result_OK ||
      out == NULL || out->base == px || out->format != pixelfmt_bgra8888 ||
      *(const unsigned int *) out->base != 0xFF332211u)
    FAIL("convert 32bpp");
  bitmap_destroy(NULL, out);
  if (bitmap_convert(NULL, &src, pixelfmt_rgb565, &out) !=
      result_NOT_SUPPORTED || out != NULL)
    FAIL("convert deep");
  if (bitmap_convert_into(&src, pixelfmt_bgrx8888, &dst) !=
      result_NOT_SUPPORTED)
    FAIL("convert_into deep");

  /* only the format is looked at, so no real RLE data is needed */
  src.format = (pixelfmt_t) (pixelfmt_p8 | pixelfmt_RLE_FLAG);
  if (bitmap_convert(NULL, &src, pixelfmt_bgrx8888, &out) !=
      result_NOT_SUPPORTED || out != NULL)
    FAIL("convert compressed");
  if (bitmap_convert_into(&src, pixelfmt_bgrx8888, &dst) !=
      result_NOT_SUPPORTED)
    FAIL("convert_into compressed");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

static int test_convert_y8(void)
{
  /* a padding byte per row, left alone by convert_into */
  unsigned char       greys[2 * 4] = { 0, 128, 255, 0xEE, 7, 200, 99, 0xEE };
  unsigned int        deep[3 * 2];
  unsigned char       back[2 * 4];
  bitmap_t            src;
  bitmap_t            dst;
  bitmap_t           *out;
  const unsigned int *px;

  printf("test: y8 converts to opaque grey and 32bpp converts to luma\n");

  bitmap_init(NULL, &src, SIZE2D(3, 2), pixelfmt_y8, 4, NULL, greys);
  if (bitmap_convert(NULL, &src, pixelfmt_bgra8888, &out) != result_OK ||
      out->format != pixelfmt_bgra8888)
    FAIL("y8 to bgra8888");
  px = out->base;
  if (px[0] != 0xFF000000u || px[1] != 0xFF808080u || px[2] != 0xFFFFFFFFu ||
      px[3] != 0xFF070707u)
    FAIL("y8 to bgra8888 pixels");
  bitmap_destroy(NULL, out);

  /* pure red, green and blue in rgbx and bgrx order */
  deep[0] = 0x000000FFu;
  deep[1] = 0x0000FF00u;
  deep[2] = 0x00FF0000u;
  deep[3] = 0x00808080u;
  deep[4] = 0xFF000000u;
  deep[5] = 0x00FFFFFFu;
  bitmap_init(NULL, &src, SIZE2D(3, 2), pixelfmt_rgbx8888, 12, NULL, deep);
  bitmap_init(NULL, &dst, SIZE2D(3, 2), pixelfmt_y8, 4, NULL, back);
  memset(back, 0xEE, sizeof(back));
  if (bitmap_convert_into(&src, pixelfmt_y8, &dst) != result_OK ||
      back[0] != 76 || back[1] != 149 || back[2] != 28 || back[3] != 0xEE ||
      back[4] != 128 || back[5] != 0 || back[6] != 255 || back[7] != 0xEE)
    FAIL("rgbx8888 to y8");

  src.format = pixelfmt_bgrx8888;
  if (bitmap_convert(NULL, &src, pixelfmt_y8, &out) != result_OK ||
      out->format != pixelfmt_y8 ||
      ((const unsigned char *) out->base)[0] != 28 ||
      ((const unsigned char *) out->base)[2] != 76)
    FAIL("bgrx8888 to y8");
  bitmap_destroy(NULL, out);

  bitmap_init(NULL, &src, SIZE2D(3, 2), pixelfmt_y8, 4, NULL, greys);
  if (bitmap_convert(NULL, &src, pixelfmt_rgb565, &out) !=
      result_NOT_SUPPORTED || out != NULL)
    FAIL("y8 to rgb565");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

static int test_convert_in_place(void)
{
  /* two pixels per row, then a padding word that must be left alone */
  static const unsigned int rgba[6] =
  {
    0x40302010, 0x80706050, 0xDEADBEEF,
    0x00CCBBAA, 0xFF332211, 0xDEADBEEF
  };
  static const unsigned int bgra[6] =
  {
    0x40102030, 0x80506070, 0xDEADBEEF,
    0x00AABBCC, 0xFF112233, 0xDEADBEEF
  };

  unsigned int px[6];
  bitmap_t     bm;
  int          i;

  printf("test: convert_in_place swaps between rgb/bgr x/a 8888\n");

  memcpy(px, rgba, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_rgba8888, 3 * 4, NULL, px);
  if (bitmap_convert_in_place(&bm, pixelfmt_bgra8888) != result_OK ||
      bm.format != pixelfmt_bgra8888)
    FAIL("convert_in_place rgba");
  for (i = 0; i < 6; i++)
    if (px[i] != bgra[i])
      FAIL("convert_in_place rgba pixels");

  /* rgbx gains opaque alpha whatever its x byte held */
  memcpy(px, rgba, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_rgbx8888, 3 * 4, NULL, px);
  if (bitmap_convert_in_place(&bm, pixelfmt_bgra8888) != result_OK)
    FAIL("convert_in_place rgbx");
  for (i = 0; i < 6; i++)
    if (px[i] != (i % 3 == 2 ? bgra[i] : (bgra[i] | 0xFF000000u)))
      FAIL("convert_in_place rgbx pixels");

  if (bitmap_convert_in_place(&bm, pixelfmt_bgra8888) != result_OK)
    FAIL("convert_in_place same format");
  if (bitmap_convert_in_place(&bm, pixelfmt_rgb565) != result_NOT_SUPPORTED)
    FAIL("convert_in_place unsupported");

  /* bgra back to rgbx swaps again and keeps the alpha byte */
  memcpy(px, bgra, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_bgra8888, 3 * 4, NULL, px);
  if (bitmap_convert_in_place(&bm, pixelfmt_rgbx8888) != result_OK ||
      bm.format != pixelfmt_rgbx8888)
    FAIL("convert_in_place bgra to rgbx");
  for (i = 0; i < 6; i++)
    if (px[i] != rgba[i])
      FAIL("convert_in_place bgra to rgbx pixels");

  /* same order, x to alpha: only the top byte changes */
  memcpy(px, rgba, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_rgbx8888, 3 * 4, NULL, px);
  if (bitmap_convert_in_place(&bm, pixelfmt_rgba8888) != result_OK)
    FAIL("convert_in_place rgbx to rgba");
  for (i = 0; i < 6; i++)
    if (px[i] != (i % 3 == 2 ? rgba[i] : (rgba[i] | 0xFF000000u)))
      FAIL("convert_in_place rgbx to rgba pixels");

  return 1;

Failure:
  return 0;
}

static int test_convert_p8_alpha(void)
{
  colour_t      pal[256];
  unsigned char px[4] = { 0, 1, 1, 0 };
  bitmap_t      src;
  bitmap_t     *out;
  unsigned int *pixels;

  printf("test: convert p8 to bgra8888 keeps the palette's alpha\n");

  memset(pal, 0, sizeof(pal));
  pal[0] = colour_rgba(0x10, 0x20, 0x30, 0x00);
  pal[1] = colour_rgba(0xFF, 0x80, 0x00, 0xFF);
  bitmap_init(NULL, &src, SIZE2D(4, 1), pixelfmt_p8, 4, pal, px);

  if (bitmap_convert(NULL, &src, pixelfmt_bgra8888, &out) != result_OK)
    FAIL("p8 to bgra8888");
  pixels = out->base;
  if (out->format != pixelfmt_bgra8888 ||
      PIXELFMT_xxxA8888(pixels[0]) != 0x00 ||
      PIXELFMT_xxxA8888(pixels[1]) != 0xFF ||
      pixels[1] != PIXELFMT_MAKE_BGRA8888(0xFF, 0x80, 0x00, 0xFF))
  {
    free_converted(out);
    FAIL("p8 to bgra8888 pixels");
  }
  free_converted(out);

  bitmap_set_palette(NULL, &src, NULL);
  return 1;

Failure:
  bitmap_set_palette(NULL, &src, NULL);
  return 0;
}

static int test_create(void)
{
  colour_t             pal[256];
  bitmap_t             bm;
  const unsigned char *p;
  int                  i;

  printf("test: create\n");

  if (bitmap_create(NULL, &bm, SIZE2D(0, 4), pixelfmt_y8, NULL) !=
      result_BAD_ARG)
    FAIL("create empty");

  /* sub-byte rows round up to a whole byte */
  mk_palette(pal);
  if (bitmap_create(NULL, &bm, SIZE2D(5, 3), pixelfmt_p4, pal) != result_OK)
    FAIL("create p4");
  p = bm.base;
  for (i = 0; i < 9 && p[i] == 0; i++)
    ;
  if (bm.rowbytes != 3 || i != 9 || bm.format != pixelfmt_p4 ||
      bm.palette == NULL || memcmp(bm.palette, pal, 16 * sizeof(*pal)) != 0)
  {
    free(bm.base);
    free(bm.palette);
    FAIL("create p4 contents");
  }
  free(bm.base);
  free(bm.palette);

  if (bitmap_create(NULL, &bm, SIZE2D(3, 2), pixelfmt_bgra8888, NULL) !=
      result_OK)
    FAIL("create bgra8888");
  if (bm.rowbytes != 12 || bm.palette != NULL || bm.size.w != 3 ||
      bm.size.h != 2)
  {
    free(bm.base);
    FAIL("create bgra8888 contents");
  }
  free(bm.base);

  return 1;

Failure:
  return 0;
}

static int test_clone(void)
{
  colour_t     pal[256];
  unsigned int px[4] = { 1, 2, 3, 4 };
  bitmap_t     src;
  bitmap_t     dst;
  bitmap_t     other;

  printf("test: clone and copy_pixels\n");

  mk_palette(pal);
  bitmap_init(NULL, &src, SIZE2D(4, 1), pixelfmt_p8, 16, pal, px);

  if (bitmap_clone(NULL, &src, &dst) != result_OK)
    FAIL("clone");
  if (dst.base == src.base || dst.palette == src.palette ||
      dst.format != src.format || dst.rowbytes != src.rowbytes ||
      memcmp(dst.base, px, sizeof(px)) != 0 ||
      memcmp(dst.palette, pal, sizeof(pal)) != 0)
  {
    free(dst.base);
    free(dst.palette);
    FAIL("clone contents");
  }

  memset(dst.base, 0, sizeof(px));
  if (bitmap_copy_pixels(&src, &dst) != result_OK ||
      memcmp(dst.base, px, sizeof(px)) != 0)
  {
    free(dst.base);
    free(dst.palette);
    FAIL("copy_pixels");
  }

  other        = dst;
  other.size.w = 3;
  if (bitmap_copy_pixels(&src, &other) != result_INCOMPATIBLE)
  {
    free(dst.base);
    free(dst.palette);
    FAIL("copy_pixels mismatch");
  }

  free(dst.base);
  free(dst.palette);
  free(src.palette);

  return 1;

Failure:
  free(src.palette);
  return 0;
}

static int test_extract(void)
{
  colour_t      pal[256];
  unsigned int  px[3][5];
  unsigned char p4[2][3] = { { 0x21, 0x43, 0x65 }, { 0x87, 0xA9, 0xCB } };
  bitmap_t      src;
  bitmap_t      dst;
  int           x, y;

  printf("test: extract\n");

  /* a 3x2 area from the middle of a 5x3 bitmap with a padded stride */
  for (y = 0; y < 3; y++)
    for (x = 0; x < 5; x++)
      px[y][x] = (unsigned int) (y * 10 + x);
  bitmap_init(NULL, &src, SIZE2D(4, 3), pixelfmt_bgra8888, 5 * 4, NULL, px);
  if (bitmap_extract(NULL, &src, &(box_t) { 1, 1, 4, 3 }, &dst) != result_OK)
    FAIL("extract");
  for (y = 0; y < 2; y++)
    for (x = 0; x < 3; x++)
      if (((unsigned int *) dst.base)[y * 3 + x] !=
          (unsigned int) ((y + 1) * 10 + x + 1))
      {
        free(dst.base);
        FAIL("extract pixels");
      }
  if (dst.size.w != 3 || dst.size.h != 2 || dst.rowbytes != 3 * 4 ||
      dst.format != pixelfmt_bgra8888)
  {
    free(dst.base);
    FAIL("extract geometry");
  }
  free(dst.base);

  /* outside and empty boxes are refused */
  if (bitmap_extract(NULL, &src, &(box_t) { 1, 1, 5, 3 }, &dst) !=
      result_BAD_ARG)
    FAIL("extract outside");
  if (bitmap_extract(NULL, &src, &(box_t) { 2, 1, 2, 3 }, &dst) !=
      result_BAD_ARG)
    FAIL("extract empty");

  /* p4: whole bytes copy with the palette, an odd start is refused */
  mk_palette(pal);
  bitmap_init(NULL, &src, SIZE2D(6, 2), pixelfmt_p4, 3, pal, p4);
  if (bitmap_extract(NULL, &src, &(box_t) { 2, 1, 5, 2 }, &dst) != result_OK)
    FAIL("extract p4");
  if (dst.rowbytes != 2 || ((unsigned char *) dst.base)[0] != 0xA9 ||
      ((unsigned char *) dst.base)[1] != 0xCB ||
      dst.palette == src.palette ||
      memcmp(dst.palette, pal, 16 * sizeof(*pal)) != 0)
  {
    free(dst.base);
    free(dst.palette);
    FAIL("extract p4 pixels");
  }
  free(dst.base);
  free(dst.palette);
  if (bitmap_extract(NULL, &src, &(box_t) { 1, 0, 3, 1 }, &dst) !=
      result_NOT_SUPPORTED)
    FAIL("extract p4 odd start");

  src.format = (pixelfmt_t) (pixelfmt_p8 | pixelfmt_RLE_FLAG);
  if (bitmap_extract(NULL, &src, &(box_t) { 0, 0, 1, 1 }, &dst) !=
      result_NOT_SUPPORTED)
    FAIL("extract compressed");

  free(src.palette);
  return 1;

Failure:
  free(src.palette);
  return 0;
}

static int test_view(void)
{
  unsigned int  px[3][5];
  unsigned char p4[2][3] = { { 0x21, 0x43, 0x65 }, { 0x87, 0xA9, 0xCB } };
  bitmap_t      src;
  bitmap_t      view;
  int           x, y;

  printf("test: view\n");

  /* a 3x2 view of a 5x3 bitmap shares its pixels and stride */
  for (y = 0; y < 3; y++)
    for (x = 0; x < 5; x++)
      px[y][x] = (unsigned int) (y * 10 + x);
  bitmap_init(NULL, &src, SIZE2D(4, 3), pixelfmt_bgra8888, 5 * 4, NULL, px);
  if (bitmap_view(&src, &(box_t) { 1, 1, 4, 3 }, &view) != result_OK)
    FAIL("view");
  if (view.base != &px[1][1] || view.size.w != 3 || view.size.h != 2 ||
      view.rowbytes != 5 * 4 || view.format != pixelfmt_bgra8888)
    FAIL("view geometry");

  /* outside and empty boxes are refused */
  if (bitmap_view(&src, &(box_t) { 1, 1, 5, 3 }, &view) != result_BAD_ARG)
    FAIL("view outside");
  if (bitmap_view(&src, &(box_t) { 2, 1, 2, 3 }, &view) != result_BAD_ARG)
    FAIL("view empty");

  /* p4: a byte start is a byte offset, an odd start is refused */
  bitmap_init(NULL, &src, SIZE2D(6, 2), pixelfmt_p4, 3, NULL, p4);
  if (bitmap_view(&src, &(box_t) { 2, 1, 5, 2 }, &view) != result_OK ||
      view.base != &p4[1][1])
    FAIL("view p4");
  if (bitmap_view(&src, &(box_t) { 1, 0, 3, 1 }, &view) !=
      result_NOT_SUPPORTED)
    FAIL("view p4 odd start");

  return 1;

Failure:
  return 0;
}

static int test_orient(void)
{
  static const unsigned int want[orient__LIMIT][6] =
  {
    {  2,  1,  0, 12, 11, 10 }, /* flip h */
    { 10, 11, 12,  0,  1,  2 }, /* flip v */
    { 10,  0, 11,  1, 12,  2 }, /* rotate cw */
    {  2, 12,  1, 11,  0, 10 }, /* rotate ccw */
    { 12, 11, 10,  2,  1,  0 }  /* rotate 180 */
  };

  unsigned int  px[2][3] = { { 0, 1, 2 }, { 10, 11, 12 } };
  unsigned char p4[2]    = { 0x21, 0x43 };
  bitmap_t      src;
  bitmap_t      dst;
  int           o;
  size2d_t      size;

  printf("test: orient\n");

  bitmap_init(NULL, &src, SIZE2D(3, 2), pixelfmt_bgra8888, 3 * 4, NULL, px);
  for (o = 0; o < orient__LIMIT; o++)
  {
    if (bitmap_orient(NULL, &src, (orient_t) o, &dst) != result_OK)
      FAIL("orient");
    size = orient_size((orient_t) o, src.size);
    if (dst.size.w != size.w || dst.size.h != size.h ||
        dst.rowbytes != size.w * 4 ||
        memcmp(dst.base, want[o], sizeof(want[o])) != 0)
    {
      free(dst.base);
      FAIL("orient pixels");
    }
    free(dst.base);
  }

  if (bitmap_orient(NULL, &src, orient__LIMIT, &dst) != result_BAD_ARG)
    FAIL("orient unknown");

  bitmap_init(NULL, &src, SIZE2D(2, 2), pixelfmt_p4, 1, NULL, p4);
  if (bitmap_orient(NULL, &src, orient_FLIP_H, &dst) != result_NOT_SUPPORTED)
    FAIL("orient p4");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

/* Reads pixel (x,y) of an 8, 16 or 32bpp bitmap. */
static unsigned int read_pixel(const bitmap_t *bm, int x, int y)
{
  const unsigned char *row;

  row = (const unsigned char *) bm->base + (size_t) y * bm->rowbytes;
  switch (pixelfmt_log2bpp(bm->format))
  {
  case 3:
    return row[x];
  case 4:
    return ((const unsigned short *) row)[x];
  default:
    return ((const unsigned int *) row)[x];
  }
}

/* Fills a cleared bitmap through a box with a phased pattern, plain then as
 * a stencil, and checks every pixel against the tile. */
static int fill_pattern_one(pixelfmt_t fmt, const colour_t *palette)
{
  static const box_t area = { 2, 1, 9, 4 };

  unsigned int px[10 * 5];
  bitmap_t     bm;
  pattern_t    pat;
  int          n;
  unsigned int fg;
  unsigned int bg;
  unsigned int old;
  int          pass;
  int          x, y;
  int          inside;
  int          set;
  unsigned int want;

  bitmap_init(NULL, &bm, SIZE2D(10, 5), fmt, 10 * 4, palette, px);
  memset(px, 0x11, sizeof(px));

  pat.bits[0] = 0xF0; pat.bits[1] = 0x81; pat.bits[2] = 0x3C;
  pat.bits[3] = 0xAA; pat.bits[4] = 0x55; pat.bits[5] = 0x00;
  pat.bits[6] = 0xFF; pat.bits[7] = 0x18;
  pat.fg     = palette ? palette[3] : colour_rgb(255, 0, 0);
  pat.bg     = palette ? palette[200] : colour_rgb(0, 0, 255);
  pat.origin = POINT(1, 2);

  n   = palette ? 256 : 0;
  fg  = (unsigned int) colour_to_pixel(palette, n, pat.fg, fmt);
  bg  = (unsigned int) colour_to_pixel(palette, n, pat.bg, fmt);
  old = read_pixel(&bm, 0, 0);

  if (palette && (fg != 3 || bg != 200))
    FAIL("palette indices");

  /* plain fill of the box, then a stencil over the whole bitmap in the
   * opposite colours: the clear bits outside the box keep the old value */
  for (pass = 0; pass < 2; pass++)
  {
    pat.flags = pass ? pattern_FLAG_STENCIL : 0;
    if (bitmap_fill_pattern(&bm, pass ? NULL : &area, &pat) != result_OK)
      FAIL("fill_pattern");

    for (y = 0; y < 5; y++)
      for (x = 0; x < 10; x++)
      {
        inside = x >= area.x0 && x < area.x1 && y >= area.y0 && y < area.y1;
        set    = (pat.bits[(y - pat.origin.y) & 7] >>
                  (7 - ((x - pat.origin.x) & 7))) & 1;
        if (set && (pass || inside))
          want = fg;
        else if (inside)
          want = bg;
        else
          want = old;
        if (read_pixel(&bm, x, y) != want)
        {
          printf("  fmt %d pass %d pixel (%d,%d) is %x, want %x\n",
                 fmt, pass, x, y, read_pixel(&bm, x, y), want);
          goto Failure;
        }
      }
  }

  /* a box wholly off the bitmap fills nothing */
  memset(px, 0x11, sizeof(px));
  pat.flags = 0;
  if (bitmap_fill_pattern(&bm, &(box_t) { 20, 20, 30, 30 }, &pat) !=
      result_OK || read_pixel(&bm, 9, 4) != old)
    FAIL("fill_pattern off the bitmap");

  return 1;

Failure:
  return 0;
}

static int test_fill_pattern(void)
{
  colour_t     pal[256];
  unsigned int px[1];
  bitmap_t     bm;
  pattern_t    pat;

  printf("test: fill_pattern at 8, 16 and 32bpp\n");

  mk_palette(pal);
  if (!fill_pattern_one(pixelfmt_p8, pal) ||
      !fill_pattern_one(pixelfmt_rgb565, NULL) ||
      !fill_pattern_one(pixelfmt_bgr565, NULL) ||
      !fill_pattern_one(pixelfmt_bgrx8888, NULL))
    return 0;

  memset(&pat, 0, sizeof(pat));
  bitmap_init(NULL, &bm, SIZE2D(1, 1), pixelfmt_p4, 4, pal, px);
  if (bitmap_fill_pattern(&bm, NULL, &pat) != result_NOT_SUPPORTED)
    FAIL("fill_pattern p4");
  bm.format = (pixelfmt_t) (pixelfmt_p8 | pixelfmt_RLE_FLAG);
  if (bitmap_fill_pattern(&bm, NULL, &pat) != result_NOT_SUPPORTED)
    FAIL("fill_pattern compressed");

  return 1;

Failure:
  return 0;
}

/* A ring of 1s with a gap at the top, around a hole of 0s, in a field of 0s:
 * a fill from inside leaks out through the gap, but not into the 2s.
 *
 *   0 0 0 0 0 0
 *   0 1 0 1 1 0
 *   0 1 0 0 1 0
 *   0 1 1 1 1 0
 *   2 2 2 2 2 2 */
static int test_flood_fill(void)
{
  static const unsigned int start[5][6] =
  {
    { 0, 0, 0, 0, 0, 0 },
    { 0, 1, 0, 1, 1, 0 },
    { 0, 1, 0, 0, 1, 0 },
    { 0, 1, 1, 1, 1, 0 },
    { 2, 2, 2, 2, 2, 2 }
  };
  unsigned int px[5][6];
  unsigned int fill;
  bitmap_t     bm;
  box_t        dirty;
  int          x, y;

  printf("test: flood_fill\n");

  memcpy(px, start, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(6, 5), pixelfmt_bgrx8888, 6 * 4, NULL, px);
  fill = colour_to_pixel(NULL, 0, colour_rgb(255, 0, 0), pixelfmt_bgrx8888);

  if (bitmap_flood_fill(NULL, &bm, POINT(3, 2), colour_rgb(255, 0, 0),
                        &dirty) != result_OK)
    FAIL("flood_fill rc");
  for (y = 0; y < 5; y++)
    for (x = 0; x < 6; x++)
      if (px[y][x] != (start[y][x] == 0 ? fill : start[y][x]))
        FAIL("flood_fill pixel");
  if (dirty.x0 != 0 || dirty.y0 != 0 || dirty.x1 != 6 || dirty.y1 != 4)
    FAIL("flood_fill dirty");

  /* already the fill colour, and off the bitmap: nothing to do */
  if (bitmap_flood_fill(NULL, &bm, POINT(0, 0), colour_rgb(255, 0, 0),
                        &dirty) != result_OK || !box_is_empty(&dirty))
    FAIL("flood_fill same colour");
  if (bitmap_flood_fill(NULL, &bm, POINT(-1, 0), colour_rgb(0, 0, 0), &dirty) !=
      result_OK || !box_is_empty(&dirty))
    FAIL("flood_fill off bitmap");

  bm.format = pixelfmt_rgb565;
  if (bitmap_flood_fill(NULL, &bm, POINT(0, 0), colour_rgb(0, 0, 0), NULL) !=
      result_NOT_SUPPORTED)
    FAIL("flood_fill 16bpp");

  return 1;

Failure:
  return 0;
}

/* Restore box (1,0)-(5,4) around region (2,1)-(4,3) from a source with a
 * wider stride: only the ring between them takes the source's 0s. */
static int test_restore_outside_region(void)
{
  static const box_t keep = { 2, 1, 4, 3 };
  static const box_t area = { 1, 0, 5, 4 };
  unsigned int       dpx[4][6];
  unsigned int       spx[4][8];
  bitmap_t           dst, src;
  region_t          *region;
  int                x, y;
  int                inside_area, inside_keep;

  printf("test: restore_outside_region\n");

  for (y = 0; y < 4; y++)
    for (x = 0; x < 6; x++)
      dpx[y][x] = 1;
  memset(spx, 0, sizeof(spx));
  bitmap_init(NULL, &dst, SIZE2D(6, 4), pixelfmt_bgrx8888, 6 * 4, NULL, dpx);
  bitmap_init(NULL, &src, SIZE2D(6, 4), pixelfmt_bgrx8888, 8 * 4, NULL, spx);

  if (region_from_box(NULL, &keep, &region) != result_OK)
    FAIL("restore_outside_region region");

  if (bitmap_restore_outside_region(&dst, &src, region, &area) != result_OK)
    FAIL("restore_outside_region rc");
  for (y = 0; y < 4; y++)
    for (x = 0; x < 6; x++)
    {
      inside_area = box_contains_point(&area, x, y);
      inside_keep = box_contains_point(&keep, x, y);
      if (dpx[y][x] != (unsigned int) (inside_area && !inside_keep ? 0 : 1))
        FAIL("restore_outside_region pixel");
    }

  src.format = pixelfmt_rgb565;
  if (bitmap_restore_outside_region(&dst, &src, region, NULL) !=
      result_INCOMPATIBLE)
    FAIL("restore_outside_region format");

  region_destroy(region);
  return 1;

Failure:
  return 0;
}

static int test_has_transparency(void)
{
  unsigned int px[2][3];
  colour_t     pal[2];
  bitmap_t     bm;

  printf("test: has_transparency\n");

  /* opaque, then one translucent pixel at the end, in both alpha layouts */
  memset(px, 0xFF, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_bgra8888, 3 * 4, NULL, px);
  px[0][2] = 0; /* in the row padding: must be ignored */
  if (bitmap_has_transparency(&bm))
    FAIL("has_transparency opaque");
  px[1][1] = 0x80FFFFFFu;
  if (!bitmap_has_transparency(&bm))
    FAIL("has_transparency bgra");
  bm.format = pixelfmt_abgr8888;
  if (bitmap_has_transparency(&bm))
    FAIL("has_transparency abgr opaque");
  px[1][1] = 0xFFFFFF80u;
  if (!bitmap_has_transparency(&bm))
    FAIL("has_transparency abgr");
  bm.format = pixelfmt_bgrx8888;
  if (bitmap_has_transparency(&bm))
    FAIL("has_transparency no alpha");

  /* paletted: judged by the palette */
  pal[0] = colour_rgb(0, 0, 0);
  pal[1] = colour_rgb(255, 255, 255);
  bitmap_init(NULL, &bm, SIZE2D(2, 2), pixelfmt_p1, 4, pal, px);
  if (bitmap_has_transparency(&bm))
    FAIL("has_transparency opaque palette");
  pal[1] = colour_rgba(255, 255, 255, 0);
  bitmap_set_palette(NULL, &bm, pal);
  if (!bitmap_has_transparency(&bm))
    FAIL("has_transparency palette");

  free(bm.palette);
  return 1;

Failure:
  free(bm.palette);
  return 0;
}

static int test_content_bounds(void)
{
  unsigned int  px[3][5];
  unsigned char p8[2][4] = { { 7, 7, 7, 7 }, { 7, 7, 7, 7 } };
  bitmap_t      bm;
  box_t         b;

  printf("test: content_bounds\n");

  /* all blank, with junk in the row padding */
  memset(px, 0, sizeof(px));
  bitmap_init(NULL, &bm, SIZE2D(4, 3), pixelfmt_bgra8888, 5 * 4, NULL, px);
  px[1][4] = 0xFF000000u;
  b = bitmap_content_bounds(&bm, 0, 0xFF000000u);
  if (!box_is_empty(&b))
    FAIL("content_bounds blank");

  /* by alpha: colour in transparent pixels does not count */
  px[0][0] = 0x00FFFFFFu;
  px[1][1] = 0x01000000u;
  px[2][2] = 0x80000000u;
  b = bitmap_content_bounds(&bm, 0, 0xFF000000u);
  if (b.x0 != 1 || b.y0 != 1 || b.x1 != 3 || b.y1 != 3)
    FAIL("content_bounds alpha");

  /* by whole pixel, against the corner */
  b = bitmap_content_bounds(&bm, px[0][0], 0xFFFFFFFFu);
  if (b.x0 != 0 || b.y0 != 0 || b.x1 != 4 || b.y1 != 3)
    FAIL("content_bounds corner");

  /* 8bpp */
  p8[1][2] = 3;
  bitmap_init(NULL, &bm, SIZE2D(4, 2), pixelfmt_p8, 4, NULL, p8);
  b = bitmap_content_bounds(&bm, 7, 0xFF);
  if (b.x0 != 2 || b.y0 != 1 || b.x1 != 3 || b.y1 != 2)
    FAIL("content_bounds p8");

  return 1;

Failure:
  return 0;
}

static int test_loads_filetype(void)
{
  printf("test: loads_filetype\n");

  if (!bitmap_loads_filetype(filetype_from_ext("PNG").riscos) ||
      !bitmap_loads_filetype(filetype_from_ext("jpeg").riscos) ||
      bitmap_loads_filetype(filetype_RISCOS_TEXT) ||
      bitmap_loads_filetype(filetype_DATA.riscos))
    FAIL("loads_filetype");

  return 1;

Failure:
  return 0;
}

static int test_clear_transparent(void)
{
  unsigned int px[3];
  bitmap_t     bm;

  printf("test: clear_transparent\n");

  /* only the alpha-0 pixel is zeroed, in both alpha layouts */
  px[0] = 0x00FF00FFu;
  px[1] = 0x01FF00FFu;
  px[2] = 0xFFFF00FFu;
  bitmap_init(NULL, &bm, SIZE2D(3, 1), pixelfmt_bgra8888, 3 * 4, NULL, px);
  bitmap_clear_transparent(&bm);
  if (px[0] != 0 || px[1] != 0x01FF00FFu || px[2] != 0xFFFF00FFu)
    FAIL("clear_transparent bgra");

  px[0] = 0xFF00FF00u;
  bm.format = pixelfmt_abgr8888;
  bitmap_clear_transparent(&bm);
  if (px[0] != 0 || px[2] != 0xFFFF00FFu)
    FAIL("clear_transparent abgr");

  /* no alpha: left alone */
  px[0] = 0x00FF00FFu;
  bm.format = pixelfmt_bgrx8888;
  bitmap_clear_transparent(&bm);
  if (px[0] != 0x00FF00FFu)
    FAIL("clear_transparent no alpha");

  return 1;

Failure:
  return 0;
}

/* ----------------------------------------------------------------------- */

result_t bitmap_convert_test(const char *resources)
{
  NOT_USED(resources);

  if (!test_set_palette())
  {
    printf("  failed: set_palette\n");
    return result_TEST_FAILED;
  }
  if (!test_clear() ||
      !test_convert_paletted() ||
      !test_convert_16bpp() ||
      !test_convert_unsupported() ||
      !test_convert_y8() ||
      !test_convert_in_place() ||
      !test_convert_p8_alpha() ||
      !test_create() ||
      !test_clone() ||
      !test_extract() ||
      !test_view() ||
      !test_orient() ||
      !test_fill_pattern() ||
      !test_flood_fill() ||
      !test_restore_outside_region() ||
      !test_has_transparency() ||
      !test_content_bounds() ||
      !test_loads_filetype() ||
      !test_clear_transparent())
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}
