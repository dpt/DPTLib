/* framebuf/synth/test/synth-test.c */

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/synth.h"

#include "test/all-tests.h"

#define SRC_W  40
#define SRC_H  32
#define DST_W  50 /* no power of two, nor a multiple of the bricks */
#define DST_H  37
#define STRIDE (DST_W + 3) /* pixels per row, including padding */

#define PADDING 0xDEADBEEFu

#define FAIL(...) do { printf("synth: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

static uint32_t source[SRC_W * SRC_H];
static uint32_t first[STRIDE * DST_H], second[STRIDE * DST_H];

static const synth_params_t defaults = { 2, 25, 4, 1 };

/* diagonal bands of red, green and blue, each its own alpha */
static uint32_t band(int x, int y)
{
  static const uint32_t colours[3] = { 0x400000FF, 0x8000FF00, 0xC0FF0000 };

  return colours[(x + y) / 4 % 3];
}

static result_t run(const synth_params_t *params,
                    uint32_t             *pixels,
                    int                   npixels)
{
  result_t rc;
  bitmap_t src, dst;
  synth_t *synth;
  box_t    changed;
  int      i;
  int      more;

  for (i = 0; i < SRC_W * SRC_H; i++)
    source[i] = band(i % SRC_W, i / SRC_W);
  for (i = 0; i < STRIDE * DST_H; i++)
    pixels[i] = PADDING;

  rc = bitmap_init(NULL, &src, SIZE2D(SRC_W, SRC_H), pixelfmt_rgba8888,
                   SRC_W * 4, NULL, source);
  if (rc != result_OK)
    return rc;
  rc = bitmap_init(NULL, &dst, SIZE2D(DST_W, DST_H), pixelfmt_rgba8888,
                   STRIDE * 4, NULL, pixels);
  if (rc != result_OK)
    return rc;

  rc = synth_create(NULL, &src, &dst, params, &synth);
  if (rc != result_OK)
    return rc;

  do
  {
    more = synth_step(synth, npixels, &changed);
    if (changed.x0 != 0 || changed.x1 != DST_W || changed.y0 < 0 ||
        changed.y0 >= changed.y1 || changed.y1 > DST_H)
    {
      synth_destroy(synth);
      FAIL("changed box out of range");
    }
  }
  while (more);

  if (synth_step(synth, npixels, &changed) || changed.y0 != changed.y1)
  {
    synth_destroy(synth);
    FAIL("finished synthesis went on");
  }

  synth_destroy(synth);
  return result_OK;
}

static result_t test_bad_args(void)
{
  synth_params_t params;

  params        = defaults;
  params.radius = synth_MAX_RADIUS + 1;
  if (run(&params, first, INT_MAX) != result_BAD_ARG)
    FAIL("accepted too large a radius");

  params           = defaults;
  params.coherence = -1;
  if (run(&params, first, INT_MAX) != result_BAD_ARG)
    FAIL("accepted a negative coherence");

  params        = defaults;
  params.passes = 0;
  if (run(&params, first, INT_MAX) != result_BAD_ARG)
    FAIL("accepted no passes");

  return result_TEST_PASSED;
}

/* a sample or result too small for the neighbourhood, or that just fits */
static result_t test_small(void)
{
  int side;

  for (side = 8; side <= 9; side++)
  {
    synth_params_t params;
    bitmap_t       src, dst;
    result_t       rc;
    synth_t       *synth;

    params        = defaults;
    params.radius = 4;
    (void) bitmap_init(NULL, &src, SIZE2D(side, side), pixelfmt_rgba8888,
                       side * 4, NULL, source);
    (void) bitmap_init(NULL, &dst, SIZE2D(side, side), pixelfmt_rgba8888,
                       side * 4, NULL, first);
    rc = synth_create(NULL, &src, &dst, &params, &synth);
    if (rc != (side == 9 ? result_OK : result_BAD_ARG))
      FAIL("%d pixels a side gave 0x%X", side, rc);
    while (synth != NULL && synth_step(synth, INT_MAX, NULL))
      ;
    synth_destroy(synth);
  }

  return result_TEST_PASSED;
}

/* the same whatever the size of the steps, and different for another seed */
static result_t test_steps(void)
{
  synth_params_t params;

  if (run(&defaults, first, INT_MAX) != result_OK ||
      run(&defaults, second, 1) != result_OK)
    FAIL("synthesis failed");
  if (memcmp(first, second, sizeof(first)) != 0)
    FAIL("result depends on the size of the steps");

  params      = defaults;
  params.seed = 2;
  if (run(&params, second, INT_MAX) != result_OK)
    FAIL("synthesis failed");
  if (memcmp(first, second, sizeof(first)) == 0)
    FAIL("result does not depend on the seed");

  return result_TEST_PASSED;
}

/* In the sample, red is right of blue or itself but never right of green, and
 * so on round. Count the pairs in the result that break this, across its edges
 * too. Chance gives a third of them. */
static result_t test_looks_alike(void)
{
  int x, y;
  int bad, seam;

  if (run(&defaults, first, 1000) != result_OK)
    FAIL("synthesis failed");

  bad  = 0;
  seam = 0;
  for (y = 0; y < DST_H; y++)
  {
    for (x = 0; x < DST_W; x++)
    {
      uint32_t a, b, c;
      int      n;

      a = first[y * STRIDE + x];
      b = first[y * STRIDE + (x + 1) % DST_W];
      c = first[(y + 1) % DST_H * STRIDE + x];
      if (a != band(0, 0) && a != band(4, 0) && a != band(8, 0))
        FAIL("(%d,%d) is no colour of the sample's: %08X", x, y, a);

      /* the bands' alphas count 1, 2, 3 in their top two bits */
      n    = ((b >> 30) + 3 - (a >> 30)) % 3 == 2;
      n   += ((c >> 30) + 3 - (a >> 30)) % 3 == 2;
      bad += n;
      if (x == DST_W - 1 || y == DST_H - 1)
        seam += n;
    }
    for (; x < STRIDE; x++)
      if (first[y * STRIDE + x] != PADDING)
        FAIL("wrote past the end of row %d", y);
  }

  /* the bands cannot tile this size without some faults */
  if (bad > DST_W * DST_H * 2 / 20)
    FAIL("%d pairs of pixels are unlike the sample", bad);
  if (seam > (DST_W + DST_H) * 2 / 10)
    FAIL("%d pairs across the edges are unlike the sample", seam);

  return result_TEST_PASSED;
}

result_t synth_test(const char *resources)
{
  result_t rc;

  NOT_USED(resources);

  rc = test_bad_args();
  if (rc == result_TEST_PASSED)
    rc = test_small();
  if (rc == result_TEST_PASSED)
    rc = test_steps();
  if (rc == result_TEST_PASSED)
    rc = test_looks_alike();

  return rc;
}
