/* framebuf/screen/screen-copy-ninepatch.c -- 9- and 17-patch bitmap drawing */

#include <assert.h>

#include "base/utils.h"
#include "geom/box.h"
#include "geom/size.h"

#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/screen.h"

/* ----------------------------------------------------------------------- */

#define MAX_CELLS 5 /* most cells along a side */

/* A stretch of one axis of the destination, and what fills it */
typedef struct run
{
  int lo, hi; /* bounds; empty if lo >= hi */
  int origin; /* where the first copy of the cell goes, at or before lo */
}
run_t;

/* Split [d0,d1) into a run for each of ncells (3 or 5) cells of the given
 * size. */
static void split_axis(run_t runs[MAX_CELLS],
                       int   d0,
                       int   d1,
                       int   size,
                       int   ncells)
{
  int mid;
  int near, far;
  int centred;
  int lo, hi;

  /* When the destination is shorter than two cells the near and far corners
   * would overlap, so each boundary is clamped to the midpoint: the near
   * corner gets the near half, the far corner the far half, and the runs
   * between them collapse to nothing. */
  mid  = (d0 + d1) / 2;
  near = MIN(d0 + size, mid);
  far  = MAX(d1 - size, mid);

  /* The far cell stays against the far edge however little of it shows, so
   * that it is its inner part that is lost. */
  runs[0]          = (run_t) { d0, near, d0 };
  runs[ncells - 1] = (run_t) { far, d1, d1 - size };

  if (ncells == 3)
  {
    runs[1] = (run_t) { near, far, near };
    return;
  }

  /* The middle cell, cut by the corners if there is no room for all of it */
  centred = d0 + (d1 - d0 - size) / 2;
  lo      = MAX(centred, near);
  hi      = MIN(centred + size, far);

  /* The gaps' copies start from the corners, on both sides, so that any part
   * copy is beside the middle cell and symmetrical artwork stays so. */
  runs[1] = (run_t) { near, lo, near };
  runs[2] = (run_t) { lo, hi, centred };
  runs[3] = (run_t) { hi, far,
                      far - DIVIDE_ROUNDING_UP(far - hi, size) * size };
}

/* Build a bitmap_t view onto the part of "src" of the given size at (x,y).
 * The view shares "src"'s rowbytes, so screen_copy_bitmap walks the parent
 * image correctly despite the narrower size. */
static void view_init(bitmap_t       *view,
                      const bitmap_t *src,
                      int             x,
                      int             y,
                      size2d_t        size)
{
  int log2bpp;
  int bpp;

  /* Byte stride per pixel. Sub-byte formats have no meaningful cell offset. */
  log2bpp = pixelfmt_log2bpp(src->format);
  assert(log2bpp >= 3);
  bpp = 1 << (log2bpp - 3);

  *view      = *src;
  view->size = size;
  view->base = (unsigned char *) src->base + y * src->rowbytes + x * bpp;
}

/* Tile "cell" across "area" (a screen-space box), with the screen clip set to
 * the intersection of "area" and "bounds". Drawing starts at "origin", which
 * is at or before the area's top left. Overhang past "area" is removed by the
 * clip. */
static void tile_area(screen_t       *scr,
                      const box_t    *bounds,
                      const box_t    *area,
                      point_t         origin,
                      const bitmap_t *cell)
{
  box_t clip;
  int   x, y;

  if (box_is_empty(area) || box_intersection(bounds, area, &clip))
    return; /* nothing visible */

  scr->clip = clip;
  for (y = origin.y; y < area->y1; y += cell->size.h)
    for (x = origin.x; x < area->x1; x += cell->size.w)
      screen_copy_bitmap(scr, x, y, cell);
}

/* ----------------------------------------------------------------------- */

result_t screen_copy_ninepatch(screen_t       *scr,
                               const box_t    *dst,
                               const bitmap_t *src,
                               unsigned int    flags)
{
  int      n;
  int      pw, ph;
  box_t    orig_clip;
  box_t    bounds;
  run_t    cols[MAX_CELLS], rows[MAX_CELLS];
  int      row, col;
  bitmap_t cell;
  box_t    area;

  n = (flags & screen_NINEPATCH_17) ? 5 : 3;

  assert(src->size.w > 0 && src->size.w % n == 0);
  assert(src->size.h > 0 && src->size.h % n == 0);

  if (pixelfmt_is_rle(src->format))
    return result_NOT_SUPPORTED;

  if (box_is_empty(dst))
    return result_OK;

  /* Fold "dst" into the clip once, so every tile_area call is bounded by the
   * destination rectangle as well as the caller's clip. An empty caller clip
   * means "no clipping", so in that case the bound is "dst" alone. */
  orig_clip = scr->clip;
  if (box_is_empty(&orig_clip))
    bounds = *dst;
  else if (box_intersection(&orig_clip, dst, &bounds))
    return result_OK; /* dst entirely outside the clip */

  pw = src->size.w / n;
  ph = src->size.h / n;
  split_axis(cols, dst->x0, dst->x1, pw, n);
  split_axis(rows, dst->y0, dst->y1, ph, n);

  /* Border: every cell of the first and last rows, and the ends of the rest */
  for (row = 0; row < n; row++)
    for (col = 0; col < n; col += (row == 0 || row == n - 1) ? 1 : n - 1)
    {
      view_init(&cell, src, col * pw, row * ph, SIZE2D(pw, ph));
      area = (box_t) { cols[col].lo, rows[row].lo, cols[col].hi, rows[row].hi };
      tile_area(scr, &bounds, &area, POINT(cols[col].origin, rows[row].origin),
                &cell);
    }

  /* Centre: all the inner cells as one */
  if (!(flags & screen_NINEPATCH_NO_CENTRE))
  {
    view_init(&cell, src, pw, ph, SIZE2D((n - 2) * pw, (n - 2) * ph));
    area = (box_t) { cols[0].hi, rows[0].hi, cols[n - 1].lo, rows[n - 1].lo };
    tile_area(scr, &bounds, &area, POINT(area.x0, area.y0), &cell);
  }

  scr->clip = orig_clip;

  return result_OK;
}
