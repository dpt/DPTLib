/* framebuf/quadtile/test/quadtile-test.c */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/quadtile.h"
#include "geom/point.h"
#include "utils/rng.h"

#include "test/all-tests.h"

#define SRC_W   200
#define SRC_H   160
#define SIDE    64
#define STRIDE  (SIDE + 3) /* pixels per row, including padding */
#define PADDING 0x12345678u

#define FAIL(...) do { printf("quadtile: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

static uint32_t picture[SRC_W * SRC_H];
static uint32_t pixels[STRIDE * SIDE];

static bitmap_t src, dst;

static const point_t whole[4] =
{
  { 0, 0 }, { SRC_W, 0 }, { SRC_W, SRC_H }, { 0, SRC_H }
};

static const quadtile_params_t plain = { 0, 0, 0 };

static uint32_t grey(int v)
{
  return 0xFF000000u | (uint32_t) v * 0x010101u;
}

static int at(int x, int y)
{
  return pixels[y * STRIDE + x] & 255;
}

static result_t setup(void)
{
  result_t rc;
  int      i;

  for (i = 0; i < STRIDE * SIDE; i++)
    pixels[i] = PADDING;

  rc = bitmap_init(NULL, &src, SIZE2D(SRC_W, SRC_H), pixelfmt_rgba8888,
                   SRC_W * 4, NULL, picture);
  if (rc == result_OK)
    rc = bitmap_init(NULL, &dst, SIZE2D(SIDE, SIDE), pixelfmt_rgba8888,
                     STRIDE * 4, NULL, pixels);

  return rc;
}

static result_t test_bad(void)
{
  static const point_t bad[][4] =
  {
    { { 0, 0 }, { 9, 9 }, { 9, 0 }, { 0, 9 } },  /* crossed */
    { { 0, 0 }, { 9, 0 }, { 2, 2 }, { 0, 9 } },  /* points inwards */
    { { 0, 0 }, { 5, 0 }, { 9, 0 }, { 0, 9 } },  /* three in line */
    { { 5, 5 }, { 5, 5 }, { 5, 5 }, { 5, 5 } }
  };
  static const quadtile_params_t wrong[] =
  {
    { -1, 0, 0 }, { 101, 0, 0 }, { 0, -1, 0 },
    { 0, quadtile_MAX_OVERLAP + 1, 0 }, { 0, 0, -1 }, { 0, 0, 101 }
  };

  int      i;
  bitmap_t other;

  for (i = 0; i < NELEMS(bad); i++)
    if (quadtile_valid(bad[i]) ||
        quadtile_make(NULL, &src, bad[i], &plain, &dst) != result_BAD_ARG)
      FAIL("bad corners %d accepted", i);

  for (i = 0; i < NELEMS(wrong); i++)
    if (quadtile_make(NULL, &src, whole, &wrong[i], &dst) != result_BAD_ARG)
      FAIL("bad parameters %d accepted", i);

  other        = src;
  other.format = pixelfmt_rgbx8888;
  if (quadtile_make(NULL, &other, whole, &plain, &dst) != result_BAD_ARG ||
      quadtile_make(NULL, NULL, whole, &plain, &dst) != result_BAD_ARG)
    FAIL("bad picture accepted");

  return result_OK;
}

/* a patch the size of the tile comes out as it went in */
static result_t test_copy(void)
{
  static const point_t patch[4] =
  {
    { 20, 30 }, { 20 + SIDE, 30 }, { 20 + SIDE, 30 + SIDE }, { 20, 30 + SIDE }
  };

  result_t rc;
  int      i, x, y;

  for (i = 0; i < SRC_W * SRC_H; i++)
    picture[i] = rng_hash32(1, (uint32_t) i) | 0xFF000000u;

  rc = quadtile_make(NULL, &src, patch, &plain, &dst);
  if (rc != result_OK)
    return rc;

  for (y = 0; y < SIDE; y++)
  {
    for (x = 0; x < SIDE; x++)
      if (pixels[y * STRIDE + x] != picture[(y + 30) * SRC_W + x + 20])
        FAIL("copy differs at %d,%d", x, y);
    for (; x < STRIDE; x++)
      if (pixels[y * STRIDE + x] != PADDING)
        FAIL("wrote past the tile on row %d", y);
  }

  return result_OK;
}

/* A chessboard 8 squares across, drawn as a camera would see it. The picture
 * is made from the far side: each of its pixels is taken back to the board,
 * with arithmetic of the test's own. */
static result_t test_perspective(void)
{
  /* the board is a floor whose sides converge, seen from 1 above, at depths
   * 2 to 6: a point at depth z is 240 / z below the horizon at 20 */
  static const point_t patch[4] =
  {
    { 60, 60 }, { 140, 60 }, { 220, 140 }, { -20, 140 }
  };

  result_t rc;
  int      x, y;
  double   z, across, along;
  int      odd;

  for (y = 0; y < SRC_H; y++)
    for (x = 0; x < SRC_W; x++)
    {
      z      = 240.0 / MAX(y + 0.5 - 20.0, 1.0);
      across = (x + 0.5 - 100.0) * z / 240.0 * 8.0 / 2.0 + 4.0;
      along  = (6.0 - z) / 4.0 * 8.0;
      odd    = ((int) floor(across) + (int) floor(along)) & 1;
      picture[y * SRC_W + x] = grey(odd ? 255 : 0);
    }

  rc = quadtile_make(NULL, &src, patch, &plain, &dst);
  if (rc != result_OK)
    return rc;

  /* the middle of every square, but for those off the picture's sides */
  for (y = 0; y < 8; y++)
    for (x = 2; x < 6; x++)
      if (abs(at(x * SIDE / 8 + SIDE / 16, y * SIDE / 8 + SIDE / 16) -
              ((x + y) & 1 ? 255 : 0)) > 40)
        FAIL("square %d,%d is wrong", x, y);

  return result_OK;
}

/* a surface lit from one side comes out level */
static result_t test_even(void)
{
  static const quadtile_params_t even = { 100, 0, 0 };

  result_t rc;
  int      x, y;

  for (y = 0; y < SRC_H; y++)
    for (x = 0; x < SRC_W; x++)
      picture[y * SRC_W + x] = grey(60 + x / 2 + y / 4);

  rc = quadtile_make(NULL, &src, whole, &even, &dst);
  if (rc != result_OK)
    return rc;

  for (y = 0; y < SIDE; y++)
    for (x = 0; x < SIDE; x++)
      if (abs(at(x, y) - at(0, 0)) > 3)
        FAIL("light is not even at %d,%d", x, y);

  return result_OK;
}

/* the most that pixels on either side of the tile's edges differ, or, if
 * inside, neighbours within it */
static int step(int inside)
{
  int worst;
  int i, j;

  worst = 0;
  for (i = 0; i < SIDE; i++)
    if (inside)
      for (j = 1; j < SIDE; j++)
      {
        worst = MAX(worst, abs(at(j, i) - at(j - 1, i)));
        worst = MAX(worst, abs(at(i, j) - at(i, j - 1)));
      }
    else
    {
      worst = MAX(worst, abs(at(SIDE - 1, i) - at(0, i)));
      worst = MAX(worst, abs(at(i, SIDE - 1) - at(i, 0)));
    }

  return worst;
}

/* an overlap joins the far sides of a tile that did not meet, with the
 * corners of the overlap in place too */
static result_t test_overlap(void)
{
  static const quadtile_params_t overlap = { 0, 25, 0 };

  result_t rc;
  int      x, y;

  for (y = 0; y < SRC_H; y++)
    for (x = 0; x < SRC_W; x++)
      picture[y * SRC_W + x] = grey(x * 150 / SRC_W + y * 100 / SRC_H);

  rc = quadtile_make(NULL, &src, whole, &plain, &dst);
  if (rc != result_OK)
    return rc;
  if (step(0) < 90)
    FAIL("the picture has no seam to remove");

  rc = quadtile_make(NULL, &src, whole, &overlap, &dst);
  if (rc != result_OK)
    return rc;
  if (step(0) > step(1))
    FAIL("seam of %d with steps of %d inside", step(0), step(1));

  return result_OK;
}

/* sharpening keeps a level area and raises the contrast at an edge */
static result_t test_sharpen(void)
{
  static const quadtile_params_t sharp = { 0, 0, 25 };

  result_t rc;
  int      x, y;

  for (y = 0; y < SRC_H; y++)
    for (x = 0; x < SRC_W; x++)
      picture[y * SRC_W + x] = grey(x < SRC_W / 2 ? 100 : 110);

  rc = quadtile_make(NULL, &src, whole, &sharp, &dst);
  if (rc != result_OK)
    return rc;

  if (at(0, 0) != 100 || at(SIDE - 1, SIDE - 1) != 110)
    FAIL("a level area changed");
  if (at(SIDE / 2 - 1, 9) >= 100 || at(SIDE / 2, 9) <= 110)
    FAIL("the edge is no sharper");

  return result_OK;
}

/* transparent pixels lend their colour to nothing */
static result_t test_alpha(void)
{
  static const quadtile_params_t all = { 50, 10, 10 };

  result_t rc;
  int      i;
  uint32_t px;

  for (i = 0; i < SRC_W * SRC_H; i++)
    picture[i] = (i / 3 + i / SRC_W) & 1 ? 0xFF808080u : 0x000000FFu;

  rc = quadtile_make(NULL, &src, whole, &all, &dst);
  if (rc != result_OK)
    return rc;

  for (i = 0; i < SIDE; i++)
  {
    px = pixels[i * STRIDE + i];
    if (px >> 24 != 0 && abs((int) (px & 255) - (int) (px >> 16 & 255)) > 1)
      FAIL("a fringe of colour at %d", i);
  }

  return result_OK;
}

result_t quadtile_test(const char *resources)
{
  static result_t (*const tests[])(void) =
  {
    test_bad, test_copy, test_perspective, test_even, test_overlap,
    test_sharpen, test_alpha
  };

  result_t rc;
  int      i;

  NOT_USED(resources);

  rc = setup();
  for (i = 0; rc == result_OK && i < NELEMS(tests); i++)
    rc = tests[i]();

  return rc == result_OK ? result_TEST_PASSED : rc;
}
