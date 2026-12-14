/* framebuf/bitmap/flood-fill.c -- scanline flood fill */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef FORTIFY
#include "fortify/fortify.h"
#endif

#include "base/utils.h"
#include "geom/box.h"
#include "geom/point.h"
#include "utils/array.h"

#include "framebuf/bitmap.h"

/* ----------------------------------------------------------------------- */

static uint8_t *flood_row(const bitmap_t *bm, int y)
{
  return (uint8_t *) bm->base + (size_t) y * bm->rowbytes;
}

/* pixel x of a row: 32bpp if wide, else 8bpp */
#define GET(ROW, X) \
  (wide ? ((pixelfmt_any32_t *) (ROW))[X] : (pixelfmt_any32_t) (ROW)[X])

result_t bitmap_flood_fill(const alloc_t *alloc,
                           bitmap_t      *bm,
                           point_t        seed,
                           colour_t       colour,
                           box_t         *dirty)
{
  result_t         rc;
  box_t            extent = BOX_INIT;
  int              wide;
  int              w, h;
  pixelfmt_any32_t target, fillpx;
  point_t         *stack;
  int              n, allocated;
  uint8_t         *row;
  int              x, x0, x1, y, dy, in_span;

  assert(bm);

  if (alloc == NULL)
    alloc = &alloc_default;

  if (pixelfmt_is_rle(bm->format) ||
      (pixelfmt_log2bpp(bm->format) != 5 && bm->format != pixelfmt_y8))
    return result_NOT_SUPPORTED;

  rc   = result_OK;
  wide = bm->format != pixelfmt_y8;
  w  = bm->size.w;
  h  = bm->size.h;

  if (seed.x < 0 || seed.x >= w || seed.y < 0 || seed.y >= h)
    goto exit;

  row    = flood_row(bm, seed.y);
  target = GET(row, seed.x);
  fillpx = colour_to_pixel(NULL, 0, colour, bm->format);
  if (target == fillpx)
    goto exit;

  stack     = NULL;
  n         = 0;
  allocated = 0;
  if (array_grow_alloc(alloc, (void **) &stack, sizeof(*stack), n, &allocated,
                       1, 256))
  {
    rc = result_OOM;
    goto exit;
  }

  stack[n++] = seed;

  while (n > 0)
  {
    n--;
    x   = stack[n].x;
    y   = stack[n].y;
    row = flood_row(bm, y);

    /* a seed pushed earlier may since have been filled over by another span */
    if (GET(row, x) != target)
      continue;

    x0 = x;
    while (x0 > 0 && GET(row, x0 - 1) == target)
      x0--;
    x1 = x;
    while (x1 < w - 1 && GET(row, x1 + 1) == target)
      x1++;

    for (x = x0; x <= x1; x++)
    {
      if (wide)
        ((pixelfmt_any32_t *) row)[x] = fillpx;
      else
        row[x] = (uint8_t) fillpx;
    }

    extent.x0 = MIN(extent.x0, x0);
    extent.x1 = MAX(extent.x1, x1 + 1);
    extent.y0 = MIN(extent.y0, y);
    extent.y1 = MAX(extent.y1, y + 1);

    /* one seed per run of target pixels in each adjacent row */
    for (dy = -1; dy <= 1; dy += 2)
    {
      if (y + dy < 0 || y + dy >= h)
        continue;

      row     = flood_row(bm, y + dy);
      in_span = 0;

      for (x = x0; x <= x1; x++)
      {
        if (GET(row, x) != target)
        {
          in_span = 0;
          continue;
        }
        if (in_span)
          continue;

        in_span = 1;

        if (array_grow_alloc(alloc, (void **) &stack, sizeof(*stack), n,
                             &allocated, 1, 256))
        {
          rc = result_OOM;
          goto done;
        }

        stack[n++] = POINT(x, y + dy);
      }
    }
  }

done:
  alloc->free(stack);

exit:
  if (dirty)
    *dirty = extent;

  return rc;
}
