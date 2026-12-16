/* framebuf/screen/screen-fill-hline.c -- horizontal run and region fills */

#include <assert.h>
#include <stddef.h>

#include "base/utils.h"

#include "framebuf/colour.h"
#include "geom/region.h"

#include "framebuf/screen.h"

/* ----------------------------------------------------------------------- */

void screen_fill_hline(screen_t *scr, int x, int y, int w, colour_t colour)
{
  box_t          clip_box;
  box_t          run_box;
  box_t          draw_box;
  int            clipped_width;
  pixelfmt_any_t fmt;
  unsigned char *rowp;

  if (w <= 0)
    return;

  if (screen_get_clip(scr, &clip_box))
    return; /* invalid clipped screen */

  run_box.x0 = x;
  run_box.y0 = y;
  run_box.x1 = x + w;
  run_box.y1 = y + 1;
  if (box_intersection(&clip_box, &run_box, &draw_box))
    return;

  clipped_width = draw_box.x1 - draw_box.x0;

  fmt = colour_to_pixel(scr->palette,
                        pixelfmt_paletted_nentries(scr->format),
                        colour, scr->format);

  /* the per-format run fill lives in the span table; "first" lets it address
   * an odd P4 nibble so this needn't pack. scr->span is NULL for a pixelfmt_t
   * with no span-registry entry -- the assert catches that in debug builds,
   * but a release build must still no-op rather than dereference NULL. */
  assert(scr->span && scr->span->fill);
  if (scr->span == NULL || scr->span->fill == NULL)
    return;

  rowp = (unsigned char *) scr->base + draw_box.y0 * scr->rowbytes;
  scr->span->fill(rowp, draw_box.x0, fmt, clipped_width);
}

void screen_fill_region(screen_t       *scr,
                        const region_t *region,
                        colour_t        colour)
{
  box_t          clip_box;
  box_t          rows;
  pixelfmt_any_t fmt;
  int            y;
  int            n;
  const int     *runs;
  unsigned char *rowp;
  int            i;
  int            x0, x1;

  if (region == NULL || screen_get_clip(scr, &clip_box))
    return;

  rows = region_bounds(region);
  if (box_intersection(&clip_box, &rows, &rows))
    return;

  assert(scr->span && scr->span->fill);
  if (scr->span == NULL || scr->span->fill == NULL)
    return;

  fmt = colour_to_pixel(scr->palette,
                        pixelfmt_paletted_nentries(scr->format),
                        colour, scr->format);

  for (y = rows.y0; y < rows.y1; y++)
  {
    n    = region_row(region, y, &runs);
    rowp = (unsigned char *) scr->base + y * scr->rowbytes;
    for (i = 0; i < n; i++)
    {
      x0 = MAX(runs[i * 2], clip_box.x0);
      x1 = MIN(runs[i * 2 + 1], clip_box.x1);
      if (x0 < x1)
        scr->span->fill(rowp, x0, fmt, x1 - x0);
    }
  }
}
