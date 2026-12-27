/* framebuf/effects/neighbour.c -- median, erode, dilate and edges effects */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"

#include "framebuf/effects.h"

#include "impl.h"

/* ----------------------------------------------------------------------- */

/* Copy src with a border, radius pixels wide, of its replicated edge pixels.
 * Returns NULL if out of memory. */
static uint32_t *neighbour_pad(const alloc_t  *alloc,
                               const bitmap_t *src,
                               int             radius)
{
  int             pw, ph;
  uint32_t       *pixels;
  uint32_t       *to;
  int             x, y;
  const uint32_t *from;

  pw = src->size.w + radius * 2;
  ph = src->size.h + radius * 2;

  pixels = alloc->malloc((size_t) pw * ph * sizeof(*pixels));
  if (pixels == NULL)
    return NULL;

  to = pixels;
  for (y = 0; y < ph; y++)
  {
    from = EFFECTS_ROW(src, CLAMP(y - radius, 0, src->size.h - 1));
    for (x = 0; x < pw; x++)
      *to++ = from[CLAMP(x - radius, 0, src->size.w - 1)];
  }

  return pixels;
}

/* ----------------------------------------------------------------------- */

/* The levels of one channel under the window. */
typedef struct rank_window
{
  int shift;     /* of the channel in a pixel */
  int count[256];
  int level;     /* the level last chosen */
  int below;     /* how many samples are less than it */
}
rank_window_t;

/* Add delta to the counts of n samples down a column. */
static void rank_column(rank_window_t  *win,
                        const uint32_t *sp,
                        int             stride,
                        int             n,
                        int             delta)
{
  int i;
  int v;

  for (i = 0; i < n; i++)
  {
    v = (sp[(ptrdiff_t) i * stride] >> win->shift) & 0xFF;
    win->count[v] += delta;
    if (v < win->level)
      win->below += delta;
  }
}

/* Return the level which has rank samples before it in order. It is near the
 * last one, as most of the window is the same. */
static int rank_level(rank_window_t *win, int rank)
{
  while (win->below > rank)
    win->below -= win->count[--win->level];
  while (win->below + win->count[win->level] <= rank)
    win->below += win->count[win->level++];

  return win->level;
}

result_t effects_rank_apply(const alloc_t  *alloc,
                            const bitmap_t *src,
                            bitmap_t       *dst,
                            effects_rank_t  rank,
                            int             radius)
{
  result_t         rc;
  effects_layout_t layout;
  unsigned int     amask;
  int              n, stride;
  int              place;
  uint32_t        *pixels;
  rank_window_t    win[3];
  int              x, y, c;
  const uint32_t  *sp;
  uint32_t        *dp;
  uint32_t         px;

  rc = effects__check(src, dst, &layout);
  if (rc != result_OK)
    return rc;

  if (src->size.w == 0 || src->size.h == 0)
    return result_OK;

  if (alloc == NULL)
    alloc = &alloc_default;

  amask  = EFFECTS_ALPHA_MASK(&layout);
  radius = CLAMP(radius, effects_rank_MIN_RADIUS, effects_rank_MAX_RADIUS);
  n      = radius * 2 + 1;
  stride = src->size.w + radius * 2;

  switch (rank)
  {
  case effects_rank_MEDIAN:
    place = n * n / 2;
    break;

  case effects_rank_MINIMUM:
    place = 0;
    break;

  case effects_rank_MAXIMUM:
    place = n * n - 1;
    break;

  default:
    return result_BAD_ARG;
  }

  pixels = neighbour_pad(alloc, src, radius);
  if (pixels == NULL)
    return result_OOM;

  for (y = 0; y < src->size.h; y++)
  {
    sp = pixels + (size_t) y * stride; /* the window's top left */
    dp = EFFECTS_ROW(dst, y);

    memset(win, 0, sizeof(win));
    win[0].shift = layout.r;
    win[1].shift = layout.g;
    win[2].shift = layout.b;

    /* all but the last column of the first window */
    for (c = 0; c < 3; c++)
      for (x = 0; x < n - 1; x++)
        rank_column(&win[c], sp + x, stride, n, 1);

    for (x = 0; x < src->size.w; x++, sp++)
    {
      px = sp[(ptrdiff_t) radius * stride + radius] & amask;
      for (c = 0; c < 3; c++)
      {
        rank_column(&win[c], sp + n - 1, stride, n, 1);
        px |= (uint32_t) rank_level(&win[c], place) << win[c].shift;
        rank_column(&win[c], sp, stride, n, -1);
      }
      dp[x] = px;
    }
  }

  alloc->free(pixels);

  return result_OK;
}

/* ----------------------------------------------------------------------- */

result_t effects_edges_apply(const alloc_t  *alloc,
                             const bitmap_t *src,
                             bitmap_t       *dst,
                             int             strength)
{
  result_t         rc;
  effects_layout_t layout;
  unsigned int     amask;
  int              shifts[3];
  int              stride;
  uint32_t        *pixels;
  int              x, y, c;
  const uint32_t  *sp;
  uint32_t        *dp;
  uint32_t         px;
  int              gx, gy;
  int              v;

  rc = effects__check(src, dst, &layout);
  if (rc != result_OK)
    return rc;

  if (src->size.w == 0 || src->size.h == 0)
    return result_OK;

  if (alloc == NULL)
    alloc = &alloc_default;

  amask     = EFFECTS_ALPHA_MASK(&layout);
  shifts[0] = layout.r;
  shifts[1] = layout.g;
  shifts[2] = layout.b;
  strength  = CLAMP(strength, 0, effects_edges_MAX_STRENGTH);
  stride    = src->size.w + 2;

  pixels = neighbour_pad(alloc, src, 1);
  if (pixels == NULL)
    return result_OOM;

  for (y = 0; y < src->size.h; y++)
  {
    sp = pixels + (size_t) (y + 1) * stride + 1;
    dp = EFFECTS_ROW(dst, y);

    for (x = 0; x < src->size.w; x++, sp++)
    {
      px = *sp & amask;
      for (c = 0; c < 3; c++)
      {
        gx  = (int) ((sp[1] >> shifts[c]) & 0xFF) -
              (int) ((sp[-1] >> shifts[c]) & 0xFF);
        gy  = (int) ((sp[stride] >> shifts[c]) & 0xFF) -
              (int) ((sp[-stride] >> shifts[c]) & 0xFF);
        v   = MAX(abs(gx), abs(gy)) * strength / 100;
        px |= (uint32_t) MIN(v, 255) << shifts[c];
      }
      dp[x] = px;
    }
  }

  alloc->free(pixels);

  return result_OK;
}
