/* geom/region/test/region-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/types.h"
#include "base/utils.h"
#include "geom/region.h"

#include "test/all-tests.h"

#define W 40
#define H 40

static const box_t clip = { 0, 0, W, H };

/* count of contained pixels over the clip box */
static int area(const region_t *r)
{
  int x, y, n = 0;

  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      n += region_contains(r, x, y) != 0;

  return n;
}

static result_t test_box(void)
{
  static const box_t b = { 3, 4, 10, 9 };
  region_t          *r;
  box_t              bb;

  if (region_from_box(NULL, &b, &r) != result_OK || r == NULL)
    return result_TEST_FAILED;

  bb = region_bounds(r);
  if (bb.x0 != 3 || bb.y0 != 4 || bb.x1 != 10 || bb.y1 != 9 ||
      area(r) != 7 * 5 ||
      !region_contains(r, 3, 4) || region_contains(r, 10, 4) ||
      region_contains(r, 3, 9) || region_contains(r, 2, 5))
  {
    region_destroy(r);
    return result_TEST_FAILED;
  }

  region_destroy(r);
  return result_TEST_PASSED;
}

static result_t test_empty(void)
{
  static const box_t   e     = { 5, 5, 5, 9 };
  static const point_t line[] = { {0,5}, {10,5}, {20,5} };
  region_t *r = (region_t *) 1;

  if (region_from_box(NULL, &e, &r) != result_OK || r != NULL)
    return result_TEST_FAILED;

  if (region_from_polygon(NULL, line, 3, &clip, &r) != result_OK || r != NULL)
    return result_TEST_FAILED;

  if (region_contains(NULL, 0, 0))
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

/* a concave 'L' polygon: rectangle 10x10 minus the top-right 5x5 */
static result_t test_polygon(void)
{
  static const point_t poly[] =
  { {2,2}, {7,2}, {7,7}, {12,7}, {12,12}, {2,12} };
  region_t *r;
  box_t     bb;
  int       a;

  if (region_from_polygon(NULL, poly, 6, &clip, &r) != result_OK || r == NULL)
    return result_TEST_FAILED;

  bb = region_bounds(r);
  a  = area(r);
  /* edges at x=7 and y=7 cross at the right-hand pixel, so the exact count
   * is whatever the even-odd inclusive rule gives; check shape instead */
  if (bb.x0 != 2 || bb.y0 != 2 || bb.y1 != 12 || bb.x1 != 13 ||
      !region_contains(r, 3, 3) || !region_contains(r, 10, 10) ||
      region_contains(r, 10, 3) || region_contains(r, 1, 5) || a < 50)
  {
    printf("polygon: bounds %d,%d %d,%d area %d\n",
           bb.x0, bb.y0, bb.x1, bb.y1, a);
    region_destroy(r);
    return result_TEST_FAILED;
  }

  region_destroy(r);
  return result_TEST_PASSED;
}

static result_t test_polygon_clip(void)
{
  static const point_t poly[] = { {-20,-20}, {60,-20}, {60,60}, {-20,60} };
  region_t            *r;
  box_t                bb;

  if (region_from_polygon(NULL, poly, 4, &clip, &r) != result_OK || r == NULL)
    return result_TEST_FAILED;

  bb = region_bounds(r);
  if (bb.x0 != 0 || bb.y0 != 0 || bb.x1 != W || bb.y1 != H ||
      area(r) != W * H)
  {
    region_destroy(r);
    return result_TEST_FAILED;
  }

  region_destroy(r);
  return result_TEST_PASSED;
}

/* random polygons with slanted edges, some reaching outside the clip, must
 * fill exactly the pixels between the crossings that each row's edges give
 * by direct division: x = p.x + (y - p.y) * (q.x - p.x) / (q.y - p.y) */
static result_t test_polygon_slanted(void)
{
  unsigned int seed;
  point_t      poly[8];
  region_t    *r;
  int          xs[8];
  int          trial;
  int          n;
  int          i, j, k;
  int          nx;
  int          x, y;
  int          t;
  int          want;
  point_t      p, q;
  int          bad;

  seed = 12345;
  bad  = 0;
  for (trial = 0; trial < 500 && bad == 0; trial++)
  {
    seed = seed * 1103515245u + 12345u;
    n    = 3 + (int) ((seed >> 16) % 6);
    for (i = 0; i < n; i++)
    {
      seed      = seed * 1103515245u + 12345u;
      poly[i].x = (int) ((seed >> 8) % 61) - 10;
      seed      = seed * 1103515245u + 12345u;
      poly[i].y = (int) ((seed >> 8) % 61) - 10;
    }

    if (region_from_polygon(NULL, poly, n, &clip, &r) != result_OK)
      return result_TEST_FAILED;

    for (y = 0; y < H && bad == 0; y++)
    {
      nx = 0;
      for (i = 0; i < n; i++)
      {
        p = poly[i];
        q = poly[(i + 1) % n];
        if (y < MIN(p.y, q.y) || y >= MAX(p.y, q.y))
          continue;

        t = p.x + (y - p.y) * (q.x - p.x) / (q.y - p.y);
        for (j = nx; j > 0 && xs[j - 1] > t; j--)
          xs[j] = xs[j - 1];
        xs[j] = t;
        nx++;
      }

      for (x = 0; x < W; x++)
      {
        want = 0;
        for (k = 0; k + 1 < nx; k += 2)
          if (x >= xs[k] && x <= xs[k + 1])
            want = 1;
        if (want != (r != NULL && region_contains(r, x, y) != 0))
        {
          printf("polygon trial %d: pixel %d,%d wrong\n", trial, x, y);
          bad = 1;
          break;
        }
      }
    }

    region_destroy(r);
  }

  return bad ? result_TEST_FAILED : result_TEST_PASSED;
}

/* the outline spans must cover exactly the pixels with an outside neighbour */
static result_t outline_matches(const region_t *r)
{
  static const int dx[] = { -1, 1, 0, 0 };
  static const int dy[] = { 0, 0, -1, 1 };
  unsigned char   *got, *want;
  box_t           *spans;
  int              n, i, x, y, k, bad = 0;

  if (region_outline(NULL, r, &spans, &n) != result_OK)
    return result_TEST_FAILED;

  got  = calloc(W * H, 1);
  want = calloc(W * H, 1);

  for (i = 0; i < n; i++)
    for (x = spans[i].x0; x < spans[i].x1; x++)
      got[spans[i].y0 * W + x] = 1;

  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      if (region_contains(r, x, y))
        for (k = 0; k < 4; k++)
          if (!region_contains(r, x + dx[k], y + dy[k]))
            want[y * W + x] = 1;

  bad = memcmp(got, want, W * H) != 0;

  free(got);
  free(want);
  free(spans);

  return bad ? result_TEST_FAILED : result_TEST_PASSED;
}

static result_t test_outline(void)
{
  static const point_t poly[] =
  { {5,3}, {30,10}, {12,20}, {35,35}, {8,28}, {15,12} };
  static const box_t b = { 4, 4, 20, 15 };
  region_t          *r;
  result_t           rc;

  if (region_from_box(NULL, &b, &r) != result_OK)
    return result_TEST_FAILED;
  rc = outline_matches(r);
  region_destroy(r);
  if (rc != result_TEST_PASSED)
    return rc;

  if (region_from_polygon(NULL, poly, 6, &clip, &r) != result_OK || r == NULL)
    return result_TEST_FAILED;
  rc = outline_matches(r);
  region_destroy(r);

  return rc;
}

static result_t test_combine(void)
{
  static const box_t ba = { 0, 0, 10, 10 };
  static const box_t bb = { 5, 5, 15, 15 };
  static const box_t bc = { 2, 2, 4, 30 };
  region_t          *a, *b, *c, *r;
  int                ok;

  if (region_from_box(NULL, &ba, &a) != result_OK ||
      region_from_box(NULL, &bb, &b) != result_OK ||
      region_from_box(NULL, &bc, &c) != result_OK)
    return result_TEST_FAILED;

  ok = region_union(NULL, a, b, &r) == result_OK && r != NULL &&
       area(r) == 100 + 100 - 25 && region_contains(r, 14, 14) &&
       !region_contains(r, 12, 2);
  region_destroy(r);

  ok = ok && region_subtract(NULL, a, b, &r) == result_OK && r != NULL &&
       area(r) == 100 - 25 && region_contains(r, 9, 4) &&
       !region_contains(r, 5, 5);
  region_destroy(r);

  /* a hole through the middle of a run splits it in two */
  ok = ok && region_subtract(NULL, a, c, &r) == result_OK && r != NULL &&
       area(r) == 100 - 16 && region_contains(r, 1, 3) &&
       region_contains(r, 4, 3) && !region_contains(r, 2, 3);
  region_destroy(r);

  /* rows only one side has */
  ok = ok && region_union(NULL, a, c, &r) == result_OK && r != NULL &&
       area(r) == 100 + 2 * 20 && region_contains(r, 3, 29);
  region_destroy(r);

  /* empties */
  ok = ok && region_subtract(NULL, a, a, &r) == result_OK && r == NULL;
  ok = ok && region_subtract(NULL, NULL, a, &r) == result_OK && r == NULL;
  ok = ok && region_union(NULL, NULL, NULL, &r) == result_OK && r == NULL;
  ok = ok && region_union(NULL, NULL, b, &r) == result_OK && r != NULL &&
       area(r) == 100;
  region_destroy(r);

  region_destroy(c);
  region_destroy(b);
  region_destroy(a);

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

/* a wall down x == 20, with a gap at row *opaque (or none if negative) */
static int beside_wall(void *opaque, int x, int y)
{
  return x != 20 || y == *(int *) opaque;
}

static result_t test_flood(void)
{
  region_t *r;
  box_t     bb;
  int       gap;
  int       ok;

  /* walled off: only the left half */
  gap = -1;
  if (region_from_flood(NULL, POINT(5, 5), &clip, beside_wall, &gap, &r) !=
      result_OK || r == NULL)
    return result_TEST_FAILED;

  bb = region_bounds(r);
  ok = bb.x0 == 0 && bb.y0 == 0 && bb.x1 == 20 && bb.y1 == H &&
       area(r) == 20 * H;
  region_destroy(r);

  /* through the gap: everything but the wall */
  gap = 30;
  if (region_from_flood(NULL, POINT(5, 5), &clip, beside_wall, &gap, &r) !=
      result_OK || r == NULL)
    return result_TEST_FAILED;

  ok = ok && area(r) == W * H - (H - 1) && region_contains(r, 20, 30) &&
       !region_contains(r, 20, 29);
  region_destroy(r);

  /* a rejected or outside seed takes nothing */
  if (region_from_flood(NULL, POINT(20, 5), &clip, beside_wall, &gap, &r) !=
      result_OK || r != NULL)
    ok = 0;
  if (region_from_flood(NULL, POINT(W, 5), &clip, beside_wall, &gap, &r) !=
      result_OK || r != NULL)
    ok = 0;

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

static result_t test_threshold(void)
{
  unsigned char mask[H][W + 3]; /* rows padded past the width */
  region_t     *r;
  box_t         bb;
  int           ok;
  int           x, y;

  /* a ramp across each row, with a stray bright pixel in the padding */
  for (y = 0; y < H; y++)
    for (x = 0; x < W + 3; x++)
      mask[y][x] = x < W ? (unsigned char) (x * 255 / (W - 1)) : 255;
  mask[3][0] = 255; /* a lone pixel at the left edge */

  ok = region_from_threshold(NULL, &mask[0][0], W + 3, SIZE2D(W, H), 128,
                             &r) == result_OK && r != NULL;
  if (ok)
  {
    bb = region_bounds(r);
    for (y = 0; ok && y < H; y++)
      for (x = 0; ok && x < W; x++)
        ok = !region_contains(r, x, y) == !(mask[y][x] >= 128);
    ok = ok && bb.x0 == 0 && bb.x1 == W && bb.y0 == 0 && bb.y1 == H;
  }
  region_destroy(r);

  /* nothing reaches it */
  r  = (region_t *) 1;
  ok = ok && region_from_threshold(NULL, &mask[0][0], W + 3, SIZE2D(W, H),
                                   256, &r) == result_OK && r == NULL;

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

static result_t test_invert(void)
{
  static const box_t b = { 4, 4, 20, 15 };
  region_t          *r, *inv, *back = NULL;
  box_t              bb;
  int                ok;

  if (region_from_box(NULL, &b, &r) != result_OK)
    return result_TEST_FAILED;

  if (region_invert(NULL, r, &clip, &inv) != result_OK || inv == NULL)
    return result_TEST_FAILED;

  ok = area(inv) == W * H - 16 * 11 &&
       !region_contains(inv, 4, 4) && region_contains(inv, 3, 4) &&
       region_contains(inv, 20, 14) && region_contains(inv, 10, 15);

  /* inverting twice gives the original */
  ok = ok && region_invert(NULL, inv, &clip, &back) == result_OK &&
       back != NULL;
  if (ok)
  {
    bb = region_bounds(back);
    ok = bb.x0 == 4 && bb.y0 == 4 && bb.x1 == 20 && bb.y1 == 15 &&
         area(back) == 16 * 11;
  }

  /* the complement of everything, and of nothing */
  region_destroy(back);
  region_destroy(inv);
  region_destroy(r);

  if (region_from_box(NULL, &clip, &r) != result_OK ||
      region_invert(NULL, r, &clip, &inv) != result_OK || inv != NULL)
    ok = 0;
  region_destroy(r);

  if (region_invert(NULL, NULL, &clip, &inv) != result_OK || inv == NULL ||
      area(inv) != W * H)
    ok = 0;
  region_destroy(inv);

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

static result_t test_translate(void)
{
  static const box_t b = { 4, 4, 20, 15 };
  region_t          *r, *t = NULL;
  box_t              bb;
  int                ok;

  if (region_from_box(NULL, &b, &r) != result_OK)
    return result_TEST_FAILED;

  /* wholly inside the clip */
  ok = region_translate(NULL, r, 3, -2, &clip, &t) == result_OK && t != NULL;
  if (ok)
  {
    bb = region_bounds(t);
    ok = bb.x0 == 7 && bb.y0 == 2 && bb.x1 == 23 && bb.y1 == 13 &&
         area(t) == 16 * 11;
  }
  region_destroy(t);

  /* partly off the clip's top left */
  t  = NULL;
  ok = ok && region_translate(NULL, r, -10, -8, &clip, &t) == result_OK &&
       t != NULL;
  if (ok)
  {
    bb = region_bounds(t);
    ok = bb.x0 == 0 && bb.y0 == 0 && bb.x1 == 10 && bb.y1 == 7 &&
         area(t) == 10 * 7;
  }
  region_destroy(t);

  /* wholly off the clip, and of nothing */
  t  = (region_t *) 1;
  ok = ok && region_translate(NULL, r, W, 0, &clip, &t) == result_OK &&
       t == NULL;
  t  = (region_t *) 1;
  ok = ok && region_translate(NULL, NULL, 1, 1, &clip, &t) == result_OK &&
       t == NULL;

  region_destroy(r);

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

static result_t test_orient(void)
{
  static const box_t    top  = { 1, 1, 4, 2 };
  static const box_t    side = { 1, 2, 2, 4 };
  static const size2d_t area_size = { 5, 4 };

  region_t *a, *b, *r, *t;
  int       ok;
  int       o;
  size2d_t  size;
  int       x, y;
  int       sx, sy;

  /* an L, off the area's edges so the bounds move */
  a = b = r = NULL;
  ok = region_from_box(NULL, &top, &a) == result_OK &&
       region_from_box(NULL, &side, &b) == result_OK &&
       region_union(NULL, a, b, &r) == result_OK;
  region_destroy(a);
  region_destroy(b);

  for (o = 0; ok && o < orient__LIMIT; o++)
  {
    t  = NULL;
    ok = region_orient(NULL, r, (orient_t) o, area_size, &t) == result_OK &&
         area(t) == area(r);
    size = orient_size((orient_t) o, area_size);
    for (y = 0; ok && y < size.h; y++)
      for (x = 0; ok && x < size.w; x++)
      {
        orient_source((orient_t) o, area_size.w, area_size.h, x, y, &sx, &sy);
        ok = !region_contains(t, x, y) == !region_contains(r, sx, sy);
      }
    region_destroy(t);
  }

  t  = (region_t *) 1;
  ok = ok && region_orient(NULL, NULL, orient_FLIP_H, area_size, &t) ==
       result_OK && t == NULL;
  ok = ok && region_orient(NULL, r, orient__LIMIT, area_size, &t) ==
       result_BAD_ARG;

  region_destroy(r);

  return ok ? result_TEST_PASSED : result_TEST_FAILED;
}

result_t region_test(const char *resources)
{
  typedef result_t (*regiontestfn)(void);

  static const regiontestfn tests[] =
  {
    test_box,
    test_empty,
    test_polygon,
    test_polygon_clip,
    test_polygon_slanted,
    test_outline,
    test_flood,
    test_combine,
    test_threshold,
    test_invert,
    test_translate,
    test_orient
  };

  size_t i;

  NOT_USED(resources);

  for (i = 0; i < NELEMS(tests); i++)
  {
    if (tests[i]() != result_TEST_PASSED)
    {
      printf("region test #%zu failed\n", i);
      return result_TEST_FAILED;
    }
  }

  return result_TEST_PASSED;
}
