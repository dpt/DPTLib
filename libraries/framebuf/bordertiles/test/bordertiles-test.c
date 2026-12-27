/* framebuf/bordertiles/test/bordertiles-test.c */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/bordertiles.h"
#include "framebuf/pixelfmt.h"

#include "test/all-tests.h"

#define SIDE    128
#define SHEET_W (SIDE * bordertiles_COLUMNS)
#define SHEET_H (SIDE * bordertiles_ROWS)
#define STRIDE  (SHEET_W + 3) /* pixels per row, including padding */
#define PADDING 0x12345678u

#define FAIL(...) do { printf("bordertiles: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

static uint32_t white[SIDE * SIDE], black[SIDE * SIDE];
static uint32_t pixels[STRIDE * SHEET_H];

static bitmap_t inner, outer, sheet;

/* the share of white at x,y in the tile at column,row */
static int at(int column, int row, int x, int y)
{
  return pixels[(row * SIDE + y) * STRIDE + column * SIDE + x] & 255;
}

/* how much two tiles differ along the side where they meet: the first is to
 * the left of the second or, if down, above it */
static int seam(int ca, int ra, int cb, int rb, int down)
{
  int worst;
  int i, diff;

  worst = 0;
  for (i = 0; i < SIDE; i++)
  {
    diff  = down ? at(ca, ra, i, SIDE - 1) - at(cb, rb, i, 0)
                 : at(ca, ra, SIDE - 1, i) - at(cb, rb, 0, i);
    worst = MAX(worst, abs(diff));
  }

  return worst;
}

/* the most that two neighbouring pixels inside any tile differ */
static int steepest(void)
{
  int worst;
  int column, row, x, y;

  worst = 0;
  for (row = 0; row < bordertiles_ROWS; row++)
    for (column = 0; column < bordertiles_COLUMNS; column++)
      for (y = 1; y < SIDE; y++)
        for (x = 1; x < SIDE; x++)
        {
          worst = MAX(worst, abs(at(column, row, x, y) -
                                 at(column, row, x - 1, y)));
          worst = MAX(worst, abs(at(column, row, x, y) -
                                 at(column, row, x, y - 1)));
        }

  return worst;
}

static result_t setup(void)
{
  result_t rc;
  int      i;

  for (i = 0; i < SIDE * SIDE; i++)
  {
    white[i] = 0xFFFFFFFF;
    black[i] = 0xFF000000;
  }
  for (i = 0; i < STRIDE * SHEET_H; i++)
    pixels[i] = PADDING;

  rc = bitmap_init(NULL, &inner, SIZE2D(SIDE, SIDE), pixelfmt_rgba8888,
                   SIDE * 4, NULL, white);
  if (rc == result_OK)
    rc = bitmap_init(NULL, &outer, SIZE2D(SIDE, SIDE), pixelfmt_rgba8888,
                     SIDE * 4, NULL, black);
  if (rc == result_OK)
    rc = bitmap_init(NULL, &sheet, SIZE2D(SHEET_W, SHEET_H),
                     pixelfmt_rgba8888, STRIDE * 4, NULL, pixels);

  return rc;
}

static result_t test_bad_args(void)
{
  static const bordertiles_params_t bad[] =
  {
    { bordertiles_CORNER__LIMIT,   0,   0, 0 },
    { bordertiles_CORNER_ROUND,  101,   0, 0 },
    { bordertiles_CORNER_ROUND,    0,  -1, 0 }
  };
  static const bordertiles_params_t good = { 0, 0, 0, 0 };

  size_t   i;
  bitmap_t odd;

  for (i = 0; i < NELEMS(bad); i++)
    if (bordertiles_make(&inner, &outer, &bad[i], &sheet) != result_BAD_ARG)
      FAIL("bad parameters %d accepted", (int) i);

  odd      = inner;
  odd.size = SIZE2D(SIDE - 1, SIDE - 1);
  if (bordertiles_make(&odd, NULL, &good, &sheet) != result_BAD_ARG)
    FAIL("a side that is no power of two accepted");
  if (bordertiles_make(&inner, &odd, &good, &sheet) != result_BAD_ARG)
    FAIL("textures of two sizes accepted");
  if (bordertiles_make(&inner, &outer, &good, &inner) != result_BAD_ARG)
    FAIL("a sheet of the wrong size accepted");

  return result_TEST_PASSED;
}

/* Pairs of tiles that can meet do so with no more of a step than there is
 * inside a tile. */
static result_t test_seams(void)
{
  /* column and row of the first tile, of the second, whether it is below */
  static const signed char pairs[][5] =
  {
    { 0, 0, 1, 0, 0 }, { 1, 0, 2, 0, 0 }, { 0, 1, 1, 1, 0 }, /* the island */
    { 1, 1, 2, 1, 0 }, { 0, 2, 1, 2, 0 }, { 1, 2, 2, 2, 0 },
    { 0, 0, 0, 1, 1 }, { 1, 0, 1, 1, 1 }, { 2, 0, 2, 1, 1 },
    { 0, 1, 0, 2, 1 }, { 1, 1, 1, 2, 1 }, { 2, 1, 2, 2, 1 },
    { 1, 0, 1, 0, 0 }, { 1, 2, 1, 2, 0 }, /* long edges */
    { 0, 1, 0, 1, 1 }, { 2, 1, 2, 1, 1 },
    { 3, 0, 4, 0, 0 }, { 3, 1, 4, 1, 0 }, /* the pond */
    { 3, 0, 3, 1, 1 }, { 4, 0, 4, 1, 1 },
    { 3, 0, 2, 1, 1 }, { 4, 0, 0, 1, 1 }, /* the pond to the island */
    { 3, 0, 1, 2, 0 }, { 3, 1, 1, 0, 0 },
    { 4, 2, 0, 0, 0 }, { 2, 2, 4, 2, 0 }, /* the plain tiles */
    { 3, 2, 3, 0, 0 }, { 4, 1, 3, 2, 0 }
  };

  bordertiles_params_t params;
  size_t               i;
  int                  limit, worst;

  for (params.corner = 0; params.corner < bordertiles_CORNER__LIMIT;
       params.corner++)
  {
    params.softness  = 100;
    params.roughness = 40;
    params.seed      = 7;
    if (bordertiles_make(&inner, &outer, &params, &sheet) != result_OK)
      FAIL("making a sheet failed");

    limit = steepest();
    if (limit > 48)
      FAIL("corner %d: a step of %d inside a tile", params.corner, limit);

    for (i = 0; i < NELEMS(pairs); i++)
    {
      worst = seam(pairs[i][0], pairs[i][1], pairs[i][2], pairs[i][3],
                   pairs[i][4]);
      if (worst > limit)
        FAIL("corner %d, pair %d: a step of %d", params.corner, (int) i,
             worst);
    }
  }

  return result_TEST_PASSED;
}

/* A hard, smooth border is half way across an edge. The plain tiles and the
 * padding are as they should be. */
static result_t test_layout(void)
{
  static const bordertiles_params_t hard = { 0, 0, 0, 0 };

  int i, x, y;

  if (bordertiles_make(&inner, &outer, &hard, &sheet) != result_OK)
    FAIL("making a sheet failed");

  for (i = 0; i < SIDE * SIDE; i++)
  {
    x = i % SIDE;
    y = i / SIDE;
    if (at(1, 1, x, y) != 255 || at(3, 2, x, y) != 255 || at(4, 2, x, y) != 0)
      FAIL("a plain tile is not plain at (%d,%d)", x, y);
    if (abs(x - SIDE / 2) > 1 && at(0, 1, x, y) != (x > SIDE / 2 ? 255 : 0))
      FAIL("the left edge is wrong at (%d,%d)", x, y);
  }
  if (at(0, 0, 0, 0) != 0 || at(0, 0, SIDE - 1, SIDE - 1) != 255)
    FAIL("the island's corner is the wrong way round");
  if (at(3, 0, 0, 0) != 255 || at(3, 0, SIDE - 1, SIDE - 1) != 0)
    FAIL("the pond's corner is the wrong way round");
  for (i = 0; i < SHEET_H; i++)
    for (x = SHEET_W; x < STRIDE; x++)
      if (pixels[i * STRIDE + x] != PADDING)
        FAIL("wrote past the end of row %d", i);

  return result_TEST_PASSED;
}

/* With no outer texture the inner fades out and keeps its colour. */
static result_t test_transparent(void)
{
  static const bordertiles_params_t soft = { 0, 100, 0, 0 };

  int      x;
  uint32_t pixel, before;

  if (bordertiles_make(&inner, NULL, &soft, &sheet) != result_OK)
    FAIL("making a sheet failed");

  before = 0;
  for (x = 0; x < SIDE; x++)
  {
    pixel = pixels[SIDE * STRIDE + x]; /* the left edge */
    if ((pixel >> 24) < before || (pixel != 0 && (pixel << 8) != 0xFFFFFF00))
      FAIL("the fade is %08X at %d", pixel, x);
    before = pixel >> 24;
  }
  if (before < 250)
    FAIL("the fade ends at %d", (int) before);

  return result_TEST_PASSED;
}

result_t bordertiles_test(const char *resources)
{
  result_t rc;

  NOT_USED(resources);

  rc = setup();
  if (rc != result_OK)
    return rc;

  rc = test_bad_args();
  if (rc == result_TEST_PASSED)
    rc = test_seams();
  if (rc == result_TEST_PASSED)
    rc = test_layout();
  if (rc == result_TEST_PASSED)
    rc = test_transparent();

  return rc;
}
