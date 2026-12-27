/* framebuf/effects/test/effects-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"

#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/effects.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/tonemap.h"

#include "test/all-tests.h"

#define W      13
#define H      9
#define STRIDE (W + 3) /* pixels per row, including padding */

#define FAIL(...) do { printf("effects: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

static int channel(unsigned int px, int shift)
{
  return (px >> shift) & 0xFF;
}

static result_t make(bitmap_t    *bm,
                     unsigned int *pixels,
                     pixelfmt_t    fmt)
{
  size2d_t size = { W, H };

  memset(pixels, 0, STRIDE * H * sizeof(*pixels));

  return bitmap_init(NULL, bm, size, fmt, STRIDE * 4, NULL, pixels);
}

static void fill(unsigned int *pixels, unsigned int px)
{
  int i;

  for (i = 0; i < STRIDE * H; i++)
    pixels[i] = px;
}

static result_t test_blur(void)
{
  static const int amounts[] = { 2, 6, 9, 20, 48 }; /* 1, 2, 3, 7+ stages */

  bitmap_t     src, dst, inplace;
  unsigned int a[STRIDE * H], b[STRIDE * H], c[STRIDE * H];
  int          i;
  int          x, y;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  /* flat colour stays flat, alpha is untouched. The kernel is fixed point
   * so the error grows with its width. */
  for (i = 0; i < 5; i++)
  {
    int tol;

    tol = 0;

    fill(a, PIXELFMT_MAKE_RGBA8888(200, 100, 50, 77));

    if (effects_blur_apply(NULL, &src, &dst, effects_blur_BOX, amounts[i]) !=
        result_OK)
      FAIL("blur failed");

    for (y = 0; y < H; y++)
    {
      for (x = 0; x < W; x++)
      {
        unsigned int px = b[y * STRIDE + x];

        if (abs(channel(px, 0) - 200) > tol || abs(channel(px, 8) - 100) > tol ||
            abs(channel(px, 16) - 50) > tol || channel(px, 24) != 77)
          FAIL("amount %d: flat colour changed at %d,%d: %08x",
               amounts[i], x, y, px);
      }
    }
  }

  /* an impulse spreads out symmetrically */
  fill(a, PIXELFMT_MAKE_RGBA8888(0, 0, 0, 255));
  a[4 * STRIDE + 6] = PIXELFMT_MAKE_RGBA8888(255, 255, 255, 255);

  if (effects_blur_apply(NULL, &src, &dst, effects_blur_GAUSSIAN, 3) !=
      result_OK)
    FAIL("blur failed");

  if (channel(b[4 * STRIDE + 6], 0) >= 255 ||
      channel(b[4 * STRIDE + 7], 0) == 0 ||
      channel(b[4 * STRIDE + 5], 0) != channel(b[4 * STRIDE + 7], 0) ||
      channel(b[3 * STRIDE + 6], 0) != channel(b[5 * STRIDE + 6], 0))
    FAIL("impulse did not spread symmetrically");

  /* in place gives the same answer */
  if (make(&inplace, c, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");
  memcpy(c, a, sizeof(a));

  if (effects_blur_apply(NULL, &inplace, &inplace, effects_blur_GAUSSIAN,
                         3) != result_OK)
    FAIL("in-place blur failed");

  for (y = 0; y < H; y++)
  {
    if (memcmp(&b[y * STRIDE], &c[y * STRIDE], W * sizeof(*b)) != 0)
      FAIL("in-place blur differs on row %d", y);
  }

  return result_TEST_PASSED;
}

/* A y8 blur gives exactly the per-channel result of a 32bpp blur. */
static result_t test_blur_y8(void)
{
  static const int amounts[] = { 2, 6, 9, 20, 48 }; /* 1, 2, 3, 7+ stages */

  size2d_t         size = { W, H };
  bitmap_t         src, dst, ysrc, ydst;
  unsigned int     a[STRIDE * H], b[STRIDE * H];
  unsigned char    ya[STRIDE * H], yb[STRIDE * H];
  int              i;
  int              x, y;
  unsigned int     v;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK ||
      bitmap_init(NULL, &ysrc, size, pixelfmt_y8, STRIDE, NULL, ya) !=
      result_OK ||
      bitmap_init(NULL, &ydst, size, pixelfmt_y8, STRIDE, NULL, yb) !=
      result_OK)
    FAIL("bad bitmap");

  for (i = 0; i < STRIDE * H; i++)
  {
    v     = (unsigned int) (i * 97 + (i % 5) * 31) & 0xFF;
    ya[i] = (unsigned char) v;
    a[i]  = PIXELFMT_MAKE_RGBA8888(v, v, v, 255);
  }

  for (i = 0; i < 5; i++)
  {
    if (effects_blur_apply(NULL, &src, &dst, effects_blur_GAUSSIAN,
                           amounts[i]) != result_OK ||
        effects_blur_apply(NULL, &ysrc, &ydst, effects_blur_GAUSSIAN,
                           amounts[i]) != result_OK)
      FAIL("y8 blur failed");

    for (y = 0; y < H; y++)
    {
      for (x = 0; x < W; x++)
      {
        if (yb[y * STRIDE + x] != channel(b[y * STRIDE + x], 0))
          FAIL("amount %d: y8 blur differs at %d,%d: %d vs %d", amounts[i],
               x, y, yb[y * STRIDE + x], channel(b[y * STRIDE + x], 0));
      }
    }
  }

  /* mixed formats are refused */
  if (effects_blur_apply(NULL, &ysrc, &dst, effects_blur_BOX, 3) !=
      result_BAD_ARG)
    FAIL("y8 to rgba blur accepted");

  return result_TEST_PASSED;
}

static result_t test_sharpen(void)
{
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  int          x, y;

  if (make(&src, a, pixelfmt_bgra8888) != result_OK ||
      make(&dst, b, pixelfmt_bgra8888) != result_OK)
    FAIL("bad bitmap");

  fill(a, PIXELFMT_MAKE_BGRA8888(90, 120, 150, 31));

  if (effects_sharpen_apply(NULL, &src, &dst) != result_OK)
    FAIL("sharpen failed");

  for (y = 0; y < H; y++)
  {
    for (x = 0; x < W; x++)
    {
      unsigned int px = b[y * STRIDE + x];

      if (abs(channel(px, 16) - 90) > 2 || abs(channel(px, 8) - 120) > 2 ||
          abs(channel(px, 0) - 150) > 2 || channel(px, 24) != 31)
        FAIL("sharpen changed flat colour at %d,%d: %08x", x, y, px);
    }
  }

  return result_TEST_PASSED;
}

static int compare_ints(const void *a, const void *b)
{
  return *(const int *) a - *(const int *) b;
}

/* The rank effect agrees with sorting each square, in place too. */
static result_t test_rank(void)
{
  static const int radii[] = { 1, 2, 5, effects_rank_MAX_RADIUS };

  static int   sorted[(effects_rank_MAX_RADIUS * 2 + 1) *
                      (effects_rank_MAX_RADIUS * 2 + 1)];
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  int          i;
  int          rank;
  int          r, n;
  int          x, y, shift;
  int          dx, dy;
  int          sx, sy;
  int          want;

  if (make(&src, a, pixelfmt_argb8888) != result_OK ||
      make(&dst, b, pixelfmt_argb8888) != result_OK)
    FAIL("bad bitmap");

  for (i = 0; i < STRIDE * H; i++)
    a[i] = (unsigned int) (i + 1) * 2654435761u;

  for (i = 0; i < 4; i++)
    for (rank = effects_rank_MEDIAN; rank <= effects_rank_MAXIMUM; rank++)
    {
      r = radii[i];
      memcpy(b, a, sizeof(b));
      if (effects_rank_apply(NULL, &dst, &dst, (effects_rank_t) rank, r) !=
          result_OK)
        FAIL("rank failed");

      for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
        {
          if (channel(b[y * STRIDE + x], 0) != channel(a[y * STRIDE + x], 0))
            FAIL("rank %d changed alpha at %d,%d", rank, x, y);

          for (shift = 8; shift <= 24; shift += 8)
          {
            n = 0;
            for (dy = -r; dy <= r; dy++)
              for (dx = -r; dx <= r; dx++)
              {
                sx = x + dx < 0 ? 0 : x + dx >= W ? W - 1 : x + dx;
                sy = y + dy < 0 ? 0 : y + dy >= H ? H - 1 : y + dy;
                sorted[n++] = channel(a[sy * STRIDE + sx], shift);
              }
            qsort(sorted, n, sizeof(sorted[0]), compare_ints);

            want = sorted[rank == effects_rank_MEDIAN  ? n / 2 :
                          rank == effects_rank_MINIMUM ? 0 : n - 1];
            if (channel(b[y * STRIDE + x], shift) != want)
              FAIL("rank %d radius %d gave %d at %d,%d, want %d", rank, r,
                   channel(b[y * STRIDE + x], shift), x, y, want);
          }
        }

      /* the padding is left alone */
      if (b[W] != a[W])
        FAIL("rank %d wrote beyond the row", rank);
    }

  if (effects_rank_apply(NULL, &src, &dst, (effects_rank_t) 99, 1) !=
      result_BAD_ARG)
    FAIL("unknown rank accepted");

  return result_TEST_PASSED;
}

static result_t test_edges(void)
{
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  int          x, y;
  unsigned int want;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  /* red steps by 100 at x = 6, green by 40 at y = 4 and blue is flat */
  for (y = 0; y < H; y++)
    for (x = 0; x < STRIDE; x++)
      a[y * STRIDE + x] = PIXELFMT_MAKE_RGBA8888(x < 6 ? 150 : 50,
                                                 y < 4 ? 10 : 50, 99, 77);

  if (effects_edges_apply(NULL, &src, &dst, 50) != result_OK)
    FAIL("edges failed");

  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
    {
      want = PIXELFMT_MAKE_RGBA8888(x == 5 || x == 6 ? 50 : 0,
                                    y == 3 || y == 4 ? 20 : 0, 0, 77);
      if (b[y * STRIDE + x] != want)
        FAIL("edges gave %08x at %d,%d, want %08x", b[y * STRIDE + x], x, y,
             want);
    }

  /* clamped, in place */
  if (effects_edges_apply(NULL, &src, &src, 9999) != result_OK)
    FAIL("edges in place failed");
  want = PIXELFMT_MAKE_RGBA8888(255, 160, 0, 77);
  if (a[3 * STRIDE + 5] != want)
    FAIL("strong edges gave %08x, want %08x", a[3 * STRIDE + 5], want);

  return result_TEST_PASSED;
}

static result_t test_blend(void)
{
  bitmap_t      a, b, dst;
  unsigned int  pa[STRIDE * H], pb[STRIDE * H], pd[STRIDE * H];
  unsigned char pm[STRIDE * H];
  bitmap_t      m;

  if (make(&a, pa, pixelfmt_rgba8888) != result_OK ||
      make(&b, pb, pixelfmt_rgba8888) != result_OK ||
      make(&dst, pd, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  fill(pa, PIXELFMT_MAKE_RGBA8888(0, 100, 255, 0));
  fill(pb, PIXELFMT_MAKE_RGBA8888(200, 0, 255, 255));

  effects_blend(&a, &b, &dst, 0);
  if (pd[0] != pa[0])
    FAIL("blend 0 gave %08x", pd[0]);

  effects_blend(&a, &b, &dst, 256);
  if (pd[0] != pb[0])
    FAIL("blend 256 gave %08x", pd[0]);

  effects_blend(&a, &b, &dst, 128);
  if (channel(pd[0], 0) != 100 || channel(pd[0], 8) != 50 ||
      channel(pd[0], 16) != 255 || channel(pd[0], 24) != 127)
    FAIL("blend 128 gave %08x", pd[0]);

  effects_blend_extrapolate(&a, &b, &dst, -128);
  if (channel(pd[0], 0) != 0 || channel(pd[0], 8) != 150 ||
      channel(pd[0], 16) != 255 || channel(pd[0], 24) != 0)
    FAIL("extrapolate -128 gave %08x", pd[0]);

  effects_blend_extrapolate(&a, &b, &dst, 384);
  if (channel(pd[0], 0) != 255 || channel(pd[0], 8) != 0 ||
      channel(pd[0], 16) != 255 || channel(pd[0], 24) != 255)
    FAIL("extrapolate 384 gave %08x", pd[0]);

  /* a mask of 0, 255 and 128 across the first row */
  memset(pm, 0, sizeof(pm));
  pm[1] = 255;
  pm[2] = 128;
  if (bitmap_init(NULL, &m, SIZE2D(W, H), pixelfmt_y8, STRIDE, NULL, pm) !=
      result_OK)
    FAIL("bad mask");
  if (effects_blend_mask(&a, &b, &m, &dst) != result_OK)
    FAIL("blend_mask failed");
  if (pd[0] != pa[0] || pd[1] != pb[1])
    FAIL("blend_mask ends gave %08x %08x", pd[0], pd[1]);
  if (channel(pd[2], 0) != 100 || channel(pd[2], 8) != 50 ||
      channel(pd[2], 16) != 255 || channel(pd[2], 24) != 128)
    FAIL("blend_mask 128 gave %08x", pd[2]);

  return result_TEST_PASSED;
}

static result_t test_grey_clear(void)
{
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  colour_t     c;

  if (make(&src, a, pixelfmt_bgra8888) != result_OK ||
      make(&dst, b, pixelfmt_bgra8888) != result_OK)
    FAIL("bad bitmap");

  /* pure red in BGRA8888 is 0xAARR0000 */
  fill(a, 0x40FF0000u);

  if (effects_grey_apply(&src, &dst) != result_OK)
    FAIL("grey failed");

  if (b[0] != 0x404C4C4Cu) /* (255 * 19595) >> 16 = 76 */
    FAIL("grey of red gave %08x", b[0]);

  fill(a, 0x40808080u);
  effects_grey_apply(&src, &dst);
  if (b[0] != a[0])
    FAIL("grey changed a grey pixel: %08x", b[0]);

  /* clear respects the format's channel order and keeps alpha */
  c = colour_rgb(0x11, 0x22, 0x33);
  fill(a, 0x40000000u);

  if (effects_clear_apply(&src, &dst, c) != result_OK)
    FAIL("clear failed");

  if (b[0] != 0x40112233u) /* A R G B */
    FAIL("clear gave %08x", b[0]);

  return result_TEST_PASSED;
}

static result_t test_invert(void)
{
  bitmap_t      src, dst;
  unsigned int  a[STRIDE * H], b[STRIDE * H];
  unsigned char m[3 * 2];

  if (make(&src, a, pixelfmt_bgra8888) != result_OK ||
      make(&dst, b, pixelfmt_bgra8888) != result_OK)
    FAIL("bad bitmap");

  /* the colour inverts; alpha stays */
  fill(a, 0x40FF8000u);
  if (effects_invert_apply(&src, &dst) != result_OK)
    FAIL("invert failed");
  if (b[0] != 0x40007FFFu)
    FAIL("invert gave %08x", b[0]);

  /* a y8 mask in place: one row of three, then padding left alone */
  m[0] = 0;
  m[1] = 200;
  m[2] = 255;
  m[3] = 7;
  bitmap_init(NULL, &src, SIZE2D(3, 1), pixelfmt_y8, 4, NULL, m);
  if (effects_invert_apply(&src, &src) != result_OK)
    FAIL("invert y8 failed");
  if (m[0] != 255 || m[1] != 55 || m[2] != 0 || m[3] != 7)
    FAIL("invert y8 gave %d %d %d %d", m[0], m[1], m[2], m[3]);

  /* the formats must match */
  if (effects_invert_apply(&src, &dst) != result_BAD_ARG)
    FAIL("invert y8 into bgra8888 accepted");

  return result_TEST_PASSED;
}

static result_t test_hue(void)
{
  static const struct
  {
    unsigned int px;
    int          hue, saturation, lightness;
    unsigned int want;
  }
  cases[] =
  {
    { 0x4D3264C8u,   0, 100,    0, 0x4D3264C8u }, /* neutral */
    { 0x4D3264C8u, 360, 100,    0, 0x4D3264C8u },
    { 0x4D3264C8u, 120, 100,    0, 0x4D64C832u }, /* r to g, g to b, b to r */
    { 0x4D3264C8u, -120, 100,   0, 0x4DC83264u },
    { 0x4D808080u,  77, 200,    0, 0x4D808080u }, /* greys stay */
    { 0x4DFFFFFFu, -33, 200,    0, 0x4DFFFFFFu },
    { 0x4D0000FFu,   0, 200,    0, 0x4D0000FFu }, /* clamped */
    { 0x4D0000FFu,   0, 999,    0, 0x4D0000FFu },
    { 0x4D3264C8u,  50, 150,  100, 0x4DFFFFFFu },
    { 0x4D3264C8u,  50, 150, -100, 0x4D000000u },
    { 0x4D000000u,   0, 100,   50, 0x4D7F7F7Fu },
  };

  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  size_t       i;
  int          grey;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
  {
    fill(a, cases[i].px);
    if (effects_hue_apply(&src, &dst, cases[i].hue, cases[i].saturation,
                          cases[i].lightness) != result_OK)
      FAIL("hue failed");
    if (b[0] != cases[i].want ||
        b[(H - 1) * STRIDE + W - 1] != cases[i].want)
      FAIL("hue case %d gave %08x, want %08x", (int) i, b[0], cases[i].want);
  }

  /* no saturation is the grey effect, give or take rounding */
  fill(a, 0x4D3264C8u);
  if (effects_grey_apply(&src, &dst) != result_OK)
    FAIL("grey failed");
  grey = channel(b[0], 0);
  if (effects_hue_apply(&src, &src, 0, 0, 0) != result_OK)
    FAIL("hue in place failed");
  if (abs(channel(a[0], 0) - grey) > 1 ||
      channel(a[0], 0) != channel(a[0], 8) ||
      channel(a[0], 0) != channel(a[0], 16) || channel(a[0], 24) != 0x4D)
    FAIL("no saturation gave %08x, want grey %02x", a[0], grey);

  return result_TEST_PASSED;
}

static result_t test_levels(void)
{
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  int          i;

  if (make(&src, a, pixelfmt_rgbx8888) != result_OK ||
      make(&dst, b, pixelfmt_rgbx8888) != result_OK)
    FAIL("bad bitmap");

  /* a half-range ramp: expand stretches it to the full range */
  fill(a, 0);
  for (i = 0; i < W; i++)
    a[i] = PIXELFMT_MAKE_RGBA8888(64 + i * 10, 64 + i * 10, 64 + i * 10, 0);

  if (effects_expand_apply(&src, &dst, 0) != result_OK)
    FAIL("expand failed");

  /* row 0 has the full ramp, but rows 1.. are black, so range is 0..184 */
  if (channel(b[W - 1], 0) != 255)
    FAIL("expand did not reach white: %08x", b[W - 1]);

  /* equalise: the brightest used level maps to 255 */
  if (effects_equalise_apply(&src, &dst) != result_OK)
    FAIL("equalise failed");

  if (channel(b[W - 1], 0) != 255 || channel(b[STRIDE], 0) >
      channel(b[W - 1], 0))
    FAIL("equalise result wrong: %08x", b[W - 1]);

  return result_TEST_PASSED;
}

static result_t test_histogram(void)
{
  bitmap_t            src;
  unsigned int        a[STRIDE * H];
  effects_histogram_t hist;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  /* every pixel (10,20,30), then one grey 200; padding is not counted */
  fill(a, PIXELFMT_MAKE_RGBA8888(10, 20, 30, 255));
  a[0] = PIXELFMT_MAKE_RGBA8888(200, 200, 200, 255);

  if (effects_histogram(&src, hist) != result_OK)
    FAIL("histogram failed");

  if (hist[effects_histogram_RED][10] != W * H - 1 ||
      hist[effects_histogram_RED][200] != 1 ||
      hist[effects_histogram_GREEN][20] != W * H - 1 ||
      hist[effects_histogram_BLUE][30] != W * H - 1 ||
      hist[effects_histogram_RED][0] != 0)
    FAIL("histogram counts wrong: %u %u %u %u",
         hist[effects_histogram_RED][10], hist[effects_histogram_RED][200],
         hist[effects_histogram_GREEN][20], hist[effects_histogram_BLUE][30]);

  /* luma of (10,20,30) is 18; a grey keeps its level */
  if (hist[effects_histogram_LUMA][18] != W * H - 1 ||
      hist[effects_histogram_LUMA][200] != 1)
    FAIL("histogram luma wrong: %u %u", hist[effects_histogram_LUMA][18],
         hist[effects_histogram_LUMA][200]);

  return result_TEST_PASSED;
}

static result_t test_tonemap(void)
{
  bitmap_t               src, dst;
  unsigned int           a[STRIDE * H], b[STRIDE * H];
  tonemap_t             *map;
  tonemap_spec_t         spec;
  const tonemap_table_t *red;

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  map = tonemap_create(NULL);
  if (map == NULL)
    FAIL("no tonemap");

  fill(a, PIXELFMT_MAKE_RGBA8888(10, 20, 30, 40));

  /* neutral map leaves the lower half alone */
  if (effects_tonemap_apply(&src, &dst, map) != result_OK ||
      b[0] != a[0])
  {
    tonemap_destroy(map);
    FAIL("neutral tonemap changed %08x to %08x", a[0], b[0]);
  }

  /* inverting red swaps the table ends */
  tonemap_get_values(map, tonemap_CHANNEL_RED, &spec);
  spec.flags = tonemap_FLAG_INVERT;
  tonemap_set(map, tonemap_CHANNEL_RED, &spec);

  tonemap_get_tables(map, &red, NULL, NULL, NULL);
  effects_tonemap_apply(&src, &dst, map);
  if (channel(b[0], 0) != red->level[10] || channel(b[0], 8) != 20)
  {
    tonemap_destroy(map);
    FAIL("inverted tonemap gave %08x", b[0]);
  }

  tonemap_destroy(map);

  return result_TEST_PASSED;
}

static result_t test_bad_args(void)
{
  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  dst.format = pixelfmt_bgra8888;
  if (effects_grey_apply(&src, &dst) != result_BAD_ARG)
    FAIL("format mismatch accepted");

  dst.format = pixelfmt_rgba8888;
  dst.size.w--;
  if (effects_grey_apply(&src, &dst) != result_BAD_ARG)
    FAIL("size mismatch accepted");

  src.format = pixelfmt_p8;
  dst.size.w++;
  dst.format = pixelfmt_p8;
  if (effects_blur_apply(NULL, &src, &dst, effects_blur_BOX, 3) !=
      result_BAD_ARG)
    FAIL("paletted bitmap accepted");

  return result_TEST_PASSED;
}

static result_t test_layouts(void)
{
  static const struct
  {
    pixelfmt_t   fmt;
    unsigned int alpha; /* 0x40 alpha in this format */
    unsigned int want;  /* the alpha plus rgb 11,22,33 */
  }
  formats[] =
  {
    { pixelfmt_rgbx8888, 0x40000000u, 0x40332211u },
    { pixelfmt_rgba8888, 0x40000000u, 0x40332211u },
    { pixelfmt_bgrx8888, 0x40000000u, 0x40112233u },
    { pixelfmt_bgra8888, 0x40000000u, 0x40112233u },
    { pixelfmt_xbgr8888, 0x00000040u, 0x11223340u },
    { pixelfmt_abgr8888, 0x00000040u, 0x11223340u },
    { pixelfmt_xrgb8888, 0x00000040u, 0x33221140u },
    { pixelfmt_argb8888, 0x00000040u, 0x33221140u },
  };

  bitmap_t     src, dst;
  unsigned int a[STRIDE * H], b[STRIDE * H];
  int          i;

  /* clear writes each channel where the format keeps it */
  for (i = 0; i < (int) (sizeof(formats) / sizeof(formats[0])); i++)
  {
    if (make(&src, a, formats[i].fmt) != result_OK ||
        make(&dst, b, formats[i].fmt) != result_OK)
      FAIL("bad bitmap");

    fill(a, formats[i].alpha);

    if (effects_clear_apply(&src, &dst, colour_rgb(0x11, 0x22, 0x33)) !=
        result_OK)
      FAIL("clear failed for format %d", formats[i].fmt);

    if (b[0] != formats[i].want)
      FAIL("format %d cleared to %08x, want %08x",
           formats[i].fmt, b[0], formats[i].want);
  }

  /* a bitmap already using the full range is copied as is, in place too */
  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  fill(a, 0x40FF0000u);

  if (effects_expand_apply(&src, &dst, 0) != result_OK || b[0] != a[0])
    FAIL("expand of a full range bitmap changed it: %08x", b[0]);

  if (effects_expand_apply(&src, &src, 0) != result_OK || a[0] != 0x40FF0000u)
    FAIL("expand in place changed it: %08x", a[0]);

  return result_TEST_PASSED;
}

static result_t test_bad_bitmaps(void)
{
  bitmap_t     src, dst;
  bitmap_t     bad;
  unsigned int a[STRIDE * H], b[STRIDE * H];

  if (make(&src, a, pixelfmt_rgba8888) != result_OK ||
      make(&dst, b, pixelfmt_rgba8888) != result_OK)
    FAIL("bad bitmap");

  if (effects_grey_apply(NULL, &dst) != result_BAD_ARG ||
      effects_grey_apply(&src, NULL) != result_BAD_ARG)
    FAIL("NULL bitmap accepted");

  bad = src;
  bad.base = NULL;
  if (effects_grey_apply(&bad, &dst) != result_BAD_ARG ||
      effects_grey_apply(&src, &bad) != result_BAD_ARG)
    FAIL("NULL base accepted");

  bad = src;
  bad.rowbytes = STRIDE * 4 - 2;
  if (effects_grey_apply(&bad, &dst) != result_BAD_ARG ||
      effects_grey_apply(&src, &bad) != result_BAD_ARG)
    FAIL("unaligned rows accepted");

  bad = src;
  bad.rowbytes = (W - 1) * 4;
  if (effects_grey_apply(&bad, &dst) != result_BAD_ARG ||
      effects_grey_apply(&src, &bad) != result_BAD_ARG)
    FAIL("short rows accepted");

  bad = src;
  bad.size.w = -1;
  if (effects_grey_apply(&bad, &dst) != result_BAD_ARG)
    FAIL("negative width accepted");

  bad = dst;
  bad.size.h--;
  if (effects_grey_apply(&src, &bad) != result_BAD_ARG)
    FAIL("height mismatch accepted");

  return result_TEST_PASSED;
}

result_t effects_test(const char *resources)
{
  (void) resources;

  if (test_blur() != result_TEST_PASSED ||
      test_blur_y8() != result_TEST_PASSED ||
      test_sharpen() != result_TEST_PASSED ||
      test_rank() != result_TEST_PASSED ||
      test_edges() != result_TEST_PASSED ||
      test_blend() != result_TEST_PASSED ||
      test_grey_clear() != result_TEST_PASSED ||
      test_invert() != result_TEST_PASSED ||
      test_hue() != result_TEST_PASSED ||
      test_levels() != result_TEST_PASSED ||
      test_histogram() != result_TEST_PASSED ||
      test_tonemap() != result_TEST_PASSED ||
      test_bad_args() != result_TEST_PASSED ||
      test_layouts() != result_TEST_PASSED ||
      test_bad_bitmaps() != result_TEST_PASSED)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}
