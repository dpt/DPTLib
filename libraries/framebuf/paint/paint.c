/* framebuf/paint/paint.c -- painting operations */

#include <stdint.h>
#include <stdlib.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/screen.h"
#include "geom/box.h"
#include "geom/region.h"
#include "utils/rng.h"

#include "framebuf/paint.h"

/* ----------------------------------------------------------------------- */

/* the box the screen draws within: its clip box on the screen, which is the
 * whole screen if none is set */
static box_t clip_of(const screen_t *scr)
{
  box_t clip;

  if (screen_get_clip(scr, &clip))
    clip = (box_t) BOX_INIT;

  return clip;
}

/* box covering a and b, grown by margin, clipped to the screen's clip box */
static box_t clipped_box(const screen_t *scr,
                         point_t         a,
                         point_t         b,
                         int             margin)
{
  box_t box;
  box_t clip;
  box_t out;

  box.x0 = MIN(a.x, b.x) - margin;
  box.y0 = MIN(a.y, b.y) - margin;
  box.x1 = MAX(a.x, b.x) + margin + 1;
  box.y1 = MAX(a.y, b.y) + margin + 1;

  clip = clip_of(scr);
  if (box_intersection(&box, &clip, &out))
    out = (box_t) BOX_INIT;

  return out;
}

/* whether (x, y) is inside the box */
static int in_box(const box_t *box, int x, int y)
{
  return x >= box->x0 && x < box->x1 && y >= box->y0 && y < box->y1;
}

/* the pixel value at (x, y), for screens of 8bpp and over; 0 otherwise */
static pixelfmt_any_t pixel_get(const screen_t *scr, int x, int y)
{
  const uint8_t *row;

  row = (const uint8_t *) scr->base + (size_t) y * scr->rowbytes;

  switch (pixelfmt_log2bpp(scr->format))
  {
  case 3:
    return row[x];
  case 4:
    return ((const uint16_t *) row)[x];
  case 5:
    return ((const uint32_t *) row)[x];
  default:
    return 0;
  }
}

/* ----------------------------------------------------------------------- */

box_t paint_stroke(screen_t *scr,
                   point_t   a,
                   point_t   b,
                   int       width,
                   colour_t  colour)
{
  width = MAX(width, 1);

  if (width == 1)
  {
    screen_draw_line(scr, a.x, a.y, b.x, b.y, colour);
  }
  else
  {
    /* a zero-length thick line is a square, not a dab */
    if (a.x != b.x || a.y != b.y)
      screen_draw_thick_line(scr, a.x, a.y, b.x, b.y, width, colour);
    screen_fill_circle(scr, a.x, a.y, width / 2, colour);
    screen_fill_circle(scr, b.x, b.y, width / 2, colour);
  }

  return clipped_box(scr, a, b, width / 2);
}

/* ----------------------------------------------------------------------- */

/* whether the nozzle of radius r covers the pixel offset (dx, dy) from its
 * centre; the thin shapes are r / 4 thick (one pixel at size 1) */
static int nozzle_hits(paint_nozzle_t nozzle, int r, int dx, int dy)
{
  int t;

  t = r / 4;

  switch (nozzle)
  {
  case paint_NOZZLE_SQUARE:
    return 1;

  case paint_NOZZLE_HBAR:
    return abs(dy) <= t;

  case paint_NOZZLE_VBAR:
    return abs(dx) <= t;

  case paint_NOZZLE_SLASH:
    return abs(dx + dy) <= t;

  case paint_NOZZLE_BACKSLASH:
    return abs(dx - dy) <= t;

  case paint_NOZZLE_BRISTLES:
    return dx * dx + dy * dy <= r * r && ((dx + dy) & 1) == 0;

  default:
  case paint_NOZZLE_ROUND:
    return dx * dx + dy * dy <= r * r;
  }
}

box_t paint_brush(screen_t      *scr,
                  point_t        a,
                  point_t        b,
                  paint_nozzle_t nozzle,
                  int            size,
                  colour_t       colour,
                  paint_pot_t   *pot)
{
  box_t          clip;
  pixelfmt_any_t pxl;
  int            r, adx, ady, n, stx, sty, qx, qy, ex, ey;
  uint32_t       per_left;
  int            i;
  uint32_t       cover;
  int            cx, cy, dx, dy, x, y;

  clip = clip_of(scr);
  pxl  = screen_colour_to_pixel(scr, colour);
  r   = MAX(size, 1) / 2;
  adx = abs(b.x - a.x);
  ady = abs(b.y - a.y);
  n   = MAX(adx, ady);

  /* stamp i sits at a + (b - a) * i / n, truncated toward zero. step the
   * quotients (qx, qy) and remainders (ex, ey) of |b - a| * i / n instead of
   * dividing per stamp: |b - a| <= n, so each step carries at most once */
  stx = (b.x < a.x) ? -1 : 1;
  sty = (b.y < a.y) ? -1 : 1;
  qx  = 0;
  qy  = 0;
  ex  = 0;
  ey  = 0;

  /* 2^24 / load, so a stamp's cover, left * 2^17 / load, needs no divide;
   * 0 if the paint never runs out */
  per_left = (pot != NULL && pot->load > 0) ? (1u << 24) / (uint32_t) pot->load
                                            : 0;

  for (i = 0; i <= n; i++)
  {
    /* the share of the nozzle's pixels this stamp paints, out of 65536.
     * the first stamp of a later segment repeats the last one's end, so is
     * free */
    cover = 65536;
    if (per_left != 0)
    {
      if (pot->left <= 0)
        break;
      if (pot->left * 2 < pot->load)
        cover = ((uint32_t) pot->left * per_left) >> 7;
      if (i > 0 || n == 0)
        pot->left--;
    }

    cx = a.x + stx * qx;
    cy = a.y + sty * qy;

    ex += adx;
    if (ex >= n && n > 0)
    {
      ex -= n;
      qx++;
    }
    ey += ady;
    if (ey >= n && n > 0)
    {
      ey -= n;
      qy++;
    }

    for (dy = -r; dy <= r; dy++)
    {
      y = cy + dy;
      if (y < clip.y0 || y >= clip.y1)
        continue;

      for (dx = -r; dx <= r; dx++)
      {
        x = cx + dx;
        if (x < clip.x0 || x >= clip.x1)
          continue;

        if (!nozzle_hits(nozzle, r, dx, dy))
          continue;
        if (cover < 65536 &&
            (rng_hash32(pot->seed, y * scr->size.w + x) & 0xFFFFu) >= cover)
          continue;

        screen_set_pixel_value(scr, x, y, pxl);
      }
    }
  }

  return clipped_box(scr, a, b, r);
}

/* ----------------------------------------------------------------------- */

/* stamp a disc at every pixel step: its radius wanders, moving both edges
 * apart and together, and its centre wanders across the stroke, moving them
 * together, so each edge wobbles on its own. the radius swells slowly and
 * jitters quickly: the slow swell alone looks like a string of beads */
box_t paint_wobble(screen_t       *scr,
                   point_t         a,
                   point_t         b,
                   int             width,
                   int             edge,
                   int             wander,
                   colour_t        colour,
                   paint_wobble_t *wobble)
{
  int r, as, aj, ao, ps, pj, dx, dy, n, i, s, rr, o, cx, cy;

  r  = MAX(width, 1) / 2;
  as = r * edge / 400;       /* how far the slow swell moves the radius */
  aj = (r + 4) * edge / 500; /* how far the fast jitter moves it */
  ao = r * wander / 400;     /* how far the centre wanders */
  ps = MAX(3 * r, 8);        /* steps between the swell's knots */
  pj = MAX(r / 2, 2);        /* steps between the jitter's knots */
  dx = b.x - a.x;
  dy = b.y - a.y;
  n  = MAX(abs(dx), abs(dy));

  for (i = 0; i <= n; i++)
  {
    s  = wobble->step + i;
    rr = rng_noise1d(wobble->seed, s, ps) * as +
         rng_noise1d(wobble->seed ^ 0x27D4EB2Fu, s, pj) * aj;
    rr = r + (rr >= 0 ? rr + 128 : rr - 128) / 256; /* rounded: a thin
                                                      * line's one-pixel
                                                      * jitter survives */
    o  = rng_noise1d(wobble->seed ^ 0x5BD1E995u, s, ps) * ao;
    o  = (o >= 0 ? o + 128 : o - 128) / 256;
    cx = a.x;
    cy = a.y;
    if (n)
    {
      /* (-dy, dx) / n is across the stroke, near enough unit length */
      cx += (dx * i - dy * o) / n;
      cy += (dy * i + dx * o) / n;
    }
    screen_fill_circle(scr, cx, cy, MAX(rr, 0), colour);
  }
  wobble->step += n;

  return clipped_box(scr, a, b, r + as + aj + ao + 1);
}

/* ----------------------------------------------------------------------- */

/* plot p as the pencil's next pixel, dropping the last one if it is the
 * corner of an L */
static void pencil_plot(screen_t      *scr,
                        const box_t   *clip,
                        point_t        p,
                        pixelfmt_any_t pxl,
                        paint_trail_t *trail)
{
  point_t *last;

  last = &trail->p[MAX(trail->n - 1, 0)];
  if (trail->n > 0 && last->x == p.x && last->y == p.y)
    return;

  if (!in_box(clip, p.x, p.y))
  {
    trail->n = 0; /* off the screen: start afresh on coming back */
    return;
  }

  /* the pixel before last and p touch diagonally, so the last is a corner */
  if (trail->n == 2 &&
      abs(p.x - trail->p[0].x) == 1 && abs(p.y - trail->p[0].y) == 1 &&
      pixelfmt_log2bpp(scr->format) >= 3)
  {
    screen_set_pixel_value(scr, last->x, last->y, trail->under);
    trail->n = 1;
  }

  if (trail->n == 2)
    trail->p[0] = trail->p[1];
  else
    trail->n++;
  trail->p[trail->n - 1] = p;
  trail->under           = pixel_get(scr, p.x, p.y);

  screen_set_pixel_value(scr, p.x, p.y, pxl);
}

box_t paint_pencil(screen_t      *scr,
                   point_t        a,
                   point_t        b,
                   colour_t       colour,
                   paint_trail_t *trail)
{
  box_t          clip;
  pixelfmt_any_t pxl;
  point_t        start;
  int            dx, dy, sx, sy, err, e2;

  clip  = clip_of(scr);
  pxl   = screen_colour_to_pixel(scr, colour);
  start = a;

  /* Bresenham, so each step lands on a neighbour of the last */
  dx  = abs(b.x - a.x);
  dy  = -abs(b.y - a.y);
  sx  = a.x < b.x ? 1 : -1;
  sy  = a.y < b.y ? 1 : -1;
  err = dx + dy;

  for (;;)
  {
    pencil_plot(scr, &clip, a, pxl, trail);
    if (a.x == b.x && a.y == b.y)
      break;

    e2 = 2 * err;
    if (e2 >= dy)
    {
      err += dy;
      a.x += sx;
    }
    if (e2 <= dx)
    {
      err += dx;
      a.y += sy;
    }
  }

  /* a dropped corner is a neighbour of the segment's start */
  return clipped_box(scr, start, b, 1);
}

/* ----------------------------------------------------------------------- */

box_t paint_spray(screen_t *scr,
                  point_t   p,
                  int       radius,
                  int       density,
                  colour_t  colour,
                  rng_t    *rng)
{
  box_t          clip;
  pixelfmt_any_t pxl;
  int            w, n, x, y;

  clip   = clip_of(scr);
  pxl    = screen_colour_to_pixel(scr, colour);
  radius = MAX(radius, 1);
  w      = 2 * radius + 1;

  /* aim at density percent of the square round the disc, at least a few
   * dots: those landing outside the disc are dropped, so about that share of
   * the disc's own pixels are hit */
  n = MAX(w * w * density / 100, 3);

  /* scale each random word into [0, w) by the top of a multiply rather than
   * by a remainder, which would divide twice per dot */
  while (n-- > 0)
  {
    x = (int) (((uint64_t) rng_xorshift32(rng) * (uint32_t) w) >> 32) -
        radius;
    y = (int) (((uint64_t) rng_xorshift32(rng) * (uint32_t) w) >> 32) -
        radius;
    if (x * x + y * y > radius * radius)
      continue;

    x += p.x;
    y += p.y;
    if (!in_box(&clip, x, y))
      continue;

    screen_set_pixel_value(scr, x, y, pxl);
  }

  return clipped_box(scr, p, p, radius);
}

/* ----------------------------------------------------------------------- */

box_t paint_rect(screen_t *scr,
                 point_t   a,
                 point_t   b,
                 int       width,
                 int       fill,
                 colour_t  colour)
{
  int x0, y0, w, h, t;

  x0 = MIN(a.x, b.x);
  y0 = MIN(a.y, b.y);
  w  = MAX(a.x, b.x) - x0 + 1;
  h  = MAX(a.y, b.y) - y0 + 1;
  t  = MAX(width, 1);

  if (fill || 2 * t >= w || 2 * t >= h)
  {
    screen_fill_rect(scr, x0, y0, SIZE2D(w, h), colour);
  }
  else
  {
    screen_fill_rect(scr, x0, y0, SIZE2D(w, t), colour);
    screen_fill_rect(scr, x0, y0 + h - t, SIZE2D(w, t), colour);
    screen_fill_rect(scr, x0, y0 + t, SIZE2D(t, h - 2 * t), colour);
    screen_fill_rect(scr, x0 + w - t, y0 + t, SIZE2D(t, h - 2 * t), colour);
  }

  return clipped_box(scr, a, b, 0);
}

box_t paint_ellipse(screen_t *scr,
                    point_t   a,
                    point_t   b,
                    int       width,
                    int       fill,
                    colour_t  colour)
{
  int      x, y;
  size2d_t size;

  x    = MIN(a.x, b.x);
  y    = MIN(a.y, b.y);
  size = SIZE2D(MAX(a.x, b.x) - x + 1, MAX(a.y, b.y) - y + 1);

  if (fill)
    screen_fill_ellipse(scr, x, y, size, colour);
  else
    screen_draw_ellipse(scr, x, y, size, width, colour);

  return clipped_box(scr, a, b, 0);
}

result_t paint_path(screen_t      *scr,
                    const point_t *pts,
                    int            n,
                    int            width,
                    int            fill,
                    colour_t       colour,
                    box_t         *dirty)
{
  result_t   rc;
  point_t    lo, hi;
  int        i;
  box_t      clip;
  region_t  *area;
  int        y, nruns;
  const int *runs;

  *dirty = (box_t) BOX_INIT;

  if (n < (fill ? 3 : 1))
    return result_OK;

  lo = hi = pts[0];
  for (i = 1; i < n; i++)
  {
    lo.x = MIN(lo.x, pts[i].x);
    lo.y = MIN(lo.y, pts[i].y);
    hi.x = MAX(hi.x, pts[i].x);
    hi.y = MAX(hi.y, pts[i].y);
  }

  if (fill)
  {
    clip = clip_of(scr);
    rc   = region_from_polygon(scr->alloc, pts, n, &clip, &area);
    if (rc != result_OK)
      return rc;

    for (y = lo.y; y <= hi.y; y++)
    {
      nruns = region_row(area, y, &runs);
      for (i = 0; i < nruns; i++)
        screen_fill_hline(scr, runs[i * 2], y, runs[i * 2 + 1] - runs[i * 2],
                          colour);
    }

    region_destroy(area);
  }
  else
  {
    /* the last point joins back to the first */
    for (i = 0; i < n; i++)
      (void) paint_stroke(scr, pts[i], pts[(i + 1) % n], width, colour);
  }

  *dirty = clipped_box(scr, lo, hi, fill ? 0 : MAX(width, 1) / 2);

  return result_OK;
}

result_t paint_fill(screen_t *scr,
                    point_t   p,
                    colour_t  colour,
                    box_t    *dirty)
{
  box_t clip;

  *dirty = (box_t) BOX_INIT;

  clip = clip_of(scr);
  if (!in_box(&clip, p.x, p.y))
    return result_OK;

  /* a screen starts with a bitmap's members */
  return bitmap_flood_fill(scr->alloc, (bitmap_t *) scr, p, colour, dirty);
}
