/* framebuf/paint/test/paint-test.c */

#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/paint.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/screen.h"
#include "geom/box.h"
#include "geom/point.h"
#include "utils/rng.h"

#include "test/all-tests.h"

#define W 48
#define H 40

#define FAIL(...) do { printf("paint: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

/* ----------------------------------------------------------------------- */

/* a 32bpp and a y8 screen, side by side */
typedef struct
{
  unsigned int  px32[W * H];
  unsigned char px8[W * H];
  screen_t      s32;
  screen_t      s8;
}
pair_t;

static void pair_init(pair_t *p, unsigned int bg)
{
  size2d_t size = { W, H };

  screen_init(&p->s32, size, pixelfmt_bgrx8888, W * 4, NULL, p->px32);
  screen_init(&p->s8, size, pixelfmt_y8, W, NULL, p->px8);
  screen_fill_rect(&p->s32, 0, 0, size, colour_rgb(bg, bg, bg));
  screen_fill_rect(&p->s8, 0, 0, size, colour_rgb(bg, bg, bg));
}

/* draw op onto both screens in grey g, returning each one's dirty box */
static result_t pair_draw(pair_t *p, int op, unsigned int g, box_t *d)
{
  static const point_t lasso[] = { { 4, 4 }, { 40, 8 }, { 20, 36 },
                                   { 30, 6 }, { 2, 30 } };

  colour_t       c;
  int            i;
  screen_t      *scr;
  paint_pot_t    pot;
  paint_wobble_t wob;
  paint_trail_t  trail;
  rng_t          rng;
  box_t          more;

  c = colour_rgb(g, g, g);

  for (i = 0; i < 2; i++)
  {
    scr = (i == 0) ? &p->s32 : &p->s8;

    pot.seed   = 1234;
    pot.load   = 30;
    pot.left   = 30;
    wob.seed   = 99;
    wob.step   = 0;
    trail.n    = 0;
    rng        = 777;

    switch (op)
    {
    case 0: d[i] = paint_stroke(scr, POINT(3, 4), POINT(44, 30), 1, c); break;
    case 1: d[i] = paint_stroke(scr, POINT(3, 4), POINT(44, 30), 7, c); break;
    case 2: d[i] = paint_stroke(scr, POINT(20, 20), POINT(20, 20), 9, c); break;
    case 3:
    case 4:
    case 5:
    case 6:
    case 7:
    case 8:
    case 9:
      d[i] = paint_brush(scr, POINT(6, 30), POINT(42, 8),
                         (paint_nozzle_t) (op - 3), 9, c, &pot);
      break;
    case 10:
      d[i] = paint_wobble(scr, POINT(2, 20), POINT(46, 22), 8, 100, 100, c,
                          &wob);
      break;
    case 11:
      d[i] = paint_pencil(scr, POINT(2, 2), POINT(30, 9), c, &trail);
      more = paint_pencil(scr, POINT(30, 9), POINT(12, 38), c, &trail);
      box_union(&d[i], &more, &d[i]);
      break;
    case 12: d[i] = paint_spray(scr, POINT(24, 20), 12, 40, c, &rng); break;
    case 13: d[i] = paint_rect(scr, POINT(40, 35), POINT(5, 3), 3, 0, c); break;
    case 14: d[i] = paint_rect(scr, POINT(-5, -5), POINT(20, 10), 1, 1, c);
      break;
    case 15: d[i] = paint_ellipse(scr, POINT(4, 4), POINT(44, 34), 3, 0, c);
      break;
    case 16: d[i] = paint_ellipse(scr, POINT(4, 4), POINT(44, 34), 1, 1, c);
      break;
    case 17:
    case 18:
      if (paint_path(scr, lasso, 5, 3, op == 18, c, &d[i]) != result_OK)
        FAIL("path failed");
      break;
    case 19:
      more = paint_rect(scr, POINT(10, 10), POINT(30, 30), 1, 0, c);
      if (paint_fill(scr, POINT(20, 20), colour_rgb(g / 2, g / 2, g / 2),
                     &d[i]) != result_OK)
        FAIL("fill failed");
      box_union(&d[i], &more, &d[i]);
      break;
    default:
      return result_TEST_FAILED;
    }
  }

  return result_OK;
}

#define NOPS 20

/* each op draws the same pixels on y8 as on 32bpp, inside its dirty box */
static result_t test_y8_matches(void)
{
  static pair_t p;

  int           op;
  box_t         d[2];
  int           x, y;
  unsigned int  v32, v8;
  int           changed;

  for (op = 0; op < NOPS; op++)
  {
    pair_init(&p, 200);

    if (pair_draw(&p, op, 60, d) != result_OK)
      return result_TEST_FAILED;

    if (memcmp(&d[0], &d[1], sizeof(d[0])) != 0)
      FAIL("op %d: dirty boxes differ", op);

    changed = 0;
    for (y = 0; y < H; y++)
    {
      for (x = 0; x < W; x++)
      {
        v32 = p.px32[y * W + x] & 0xFF; /* bgrx: blue, a grey's level */
        v8  = p.px8[y * W + x];

        if (v32 != v8)
          FAIL("op %d: %d,%d is %u on y8, %u on 32bpp", op, x, y, v8, v32);

        if (v8 != 200)
        {
          changed++;
          if (x < d[0].x0 || x >= d[0].x1 || y < d[0].y0 || y >= d[0].y1)
            FAIL("op %d: %d,%d changed outside the dirty box", op, x, y);
        }
      }
    }

    if (changed == 0)
      FAIL("op %d drew nothing", op);
  }

  return result_TEST_PASSED;
}

/* the pencil's corners are put back, so a diagonal stays one pixel thin */
static result_t test_pencil(void)
{
  static pair_t p;

  paint_trail_t trail;
  int           n;
  int           i;

  pair_init(&p, 255);

  trail.n = 0;
  (void) paint_pencil(&p.s8, POINT(5, 5), POINT(5, 5), colour_rgb(0, 0, 0),
                      &trail);
  (void) paint_pencil(&p.s8, POINT(6, 5), POINT(6, 5), colour_rgb(0, 0, 0),
                      &trail);
  (void) paint_pencil(&p.s8, POINT(6, 6), POINT(6, 6), colour_rgb(0, 0, 0),
                      &trail);

  if (p.px8[5 * W + 6] != 255)
    FAIL("pencil kept the corner of an L");

  n = 0;
  for (i = 0; i < W * H; i++)
    n += p.px8[i] == 0;
  if (n != 2)
    FAIL("pencil left %d pixels, not 2", n);

  return result_TEST_PASSED;
}

/* an empty pot paints nothing; a drying one paints less */
static result_t test_pot(void)
{
  static pair_t p;

  paint_pot_t   pot;
  int           i, n;

  pair_init(&p, 255);

  pot.seed = 1;
  pot.load = 10;
  pot.left = 0;
  (void) paint_brush(&p.s8, POINT(5, 5), POINT(40, 5), paint_NOZZLE_ROUND, 5,
                     colour_rgb(0, 0, 0), &pot);
  for (i = 0; i < W * H; i++)
    if (p.px8[i] != 255)
      FAIL("empty pot painted");

  pot.left = 10;
  (void) paint_brush(&p.s8, POINT(5, 5), POINT(40, 5), paint_NOZZLE_ROUND, 5,
                     colour_rgb(0, 0, 0), &pot);
  if (pot.left != 0)
    FAIL("pot not used up: %d left", pot.left);

  n = 0;
  for (i = 0; i < W * H; i++)
    n += p.px8[i] == 0;
  if (p.px8[5 * W + 40] != 255 || n == 0)
    FAIL("pot ran too far or not at all");

  return result_TEST_PASSED;
}

/* drawing keeps within the screen's clip box */
static result_t test_clip(void)
{
  static pair_t p;

  box_t         d;
  int           x, y;

  pair_init(&p, 255);

  p.s8.clip = (box_t) { 10, 10, 20, 20 };
  d = paint_stroke(&p.s8, POINT(0, 0), POINT(47, 39), 9, colour_rgb(0, 0, 0));
  if (d.x0 < 10 || d.y0 < 10 || d.x1 > 20 || d.y1 > 20)
    FAIL("dirty box beyond the clip");

  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      if (p.px8[y * W + x] != 255 && (x < 10 || x >= 20 || y < 10 || y >= 20))
        FAIL("drew outside the clip at %d,%d", x, y);

  return result_TEST_PASSED;
}

result_t paint_test(const char *resources)
{
  NOT_USED(resources);

  if (test_y8_matches() != result_TEST_PASSED ||
      test_pencil() != result_TEST_PASSED ||
      test_pot() != result_TEST_PASSED ||
      test_clip() != result_TEST_PASSED)
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}
