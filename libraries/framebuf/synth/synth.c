/* framebuf/synth/synth.c -- texture synthesis from a sample */

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "geom/box.h"
#include "utils/alloc.h"
#include "utils/rng.h"

#include "framebuf/synth.h"

/* ----------------------------------------------------------------------- */

/* Most levels in the pyramid, the full size included */
#define SYNTH_MAX_LEVELS (6)

/* A level is halved only if both pictures then have at least this many pixels
 * a side more than the neighbourhood, so that there are places to choose */
#define SYNTH_MIN_SPARE (8)

/* Pixels in the largest neighbourhood */
#define SYNTH_MAX_AREA \
  ((2 * synth_MAX_RADIUS + 1) * (2 * synth_MAX_RADIUS + 1))

/* Random searches for each pixel at the coarsest level, which settles the
 * layout and is small. Finer levels make one. */
#define SYNTH_COARSE_SEARCHES (8)

/* The advantage of a coherent place, in 64ths, is this at no coherence. The
 * worst distance, 80 pixels of 3 * 255 * 255, times 64 fits 32 bits. */
#define SYNTH_WEIGHT_ONE (64)

/* A place in the sample, at the scale of the current level */
typedef struct synth_place
{
  short x, y;
}
synth_place_t;

struct synth
{
  const alloc_t  *alloc;
  synth_params_t  params;
  rng_t           rng;
  const bitmap_t *levels[SYNTH_MAX_LEVELS]; /* sample, halved each time; owned
                                             * but for the first */
  int             nlevels;
  bitmap_t       *dst;

  int             level;  /* being filled; -1 when finished */
  int             pass;
  int             row;    /* rows of this pass done */
  size2d_t        size;   /* of the result at this level */
  synth_place_t  *places; /* where each pixel of the result came from */
  uint32_t       *pixels; /* and its colour */
};

/* ----------------------------------------------------------------------- */

static const uint32_t *synth_sample(const bitmap_t *bm, int x, int y)
{
  return (const uint32_t *) ((const char *) bm->base +
                             (size_t) y * (size_t) bm->rowbytes) + x;
}

/* size halved "level" times, rounding up */
static size2d_t synth_halve(size2d_t size, int level)
{
  int round;

  round = (1 << level) - 1;

  return SIZE2D((size.w + round) >> level, (size.h + round) >> level);
}

static int synth_format_ok(pixelfmt_t fmt)
{
  /* the colours must be the low three bytes */
  return fmt == pixelfmt_rgbx8888 || fmt == pixelfmt_rgba8888 ||
         fmt == pixelfmt_bgrx8888 || fmt == pixelfmt_bgra8888;
}

static int synth_bitmap_ok(const bitmap_t *bm, int least)
{
  return bm != NULL && bm->base != NULL && synth_format_ok(bm->format) &&
         bm->size.w >= least && bm->size.w <= synth_MAX_SIDE &&
         bm->size.h >= least && bm->size.h <= synth_MAX_SIDE &&
         bm->rowbytes % 4 == 0 && bm->rowbytes >= bm->size.w * 4;
}

/* ----------------------------------------------------------------------- */

/* Set each pixel's colour from its place. */
static void synth_colour(synth_t *synth)
{
  const bitmap_t *bm;
  size_t          i, n;

  bm = synth->levels[synth->level];
  n  = (size_t) synth->size.w * (size_t) synth->size.h;
  for (i = 0; i < n; i++)
    synth->pixels[i] = *synth_sample(bm, synth->places[i].x,
                                     synth->places[i].y);
}

/* Start the coarsest level with places at random. */
static void synth_scatter(synth_t *synth)
{
  const bitmap_t *bm;
  int             r;
  size_t          i, n;

  synth->level = synth->nlevels - 1;
  synth->size  = synth_halve(synth->dst->size, synth->level);

  bm = synth->levels[synth->level];
  r  = synth->params.radius;
  n  = (size_t) synth->size.w * (size_t) synth->size.h;
  for (i = 0; i < n; i++)
  {
    synth->places[i].x = (short) (r + rng_range(&synth->rng,
                                                bm->size.w - 2 * r));
    synth->places[i].y = (short) (r + rng_range(&synth->rng,
                                                bm->size.h - 2 * r));
  }

  synth_colour(synth);
}

/* Go to the next finer level, each place becoming the four it covers. */
static void synth_refine(synth_t *synth)
{
  const bitmap_t *bm;
  int             r, coarse_w;
  int             x, y;

  coarse_w = synth->size.w;

  synth->level--;
  if (synth->level < 0)
    return;

  synth->size = synth_halve(synth->dst->size, synth->level);

  bm = synth->levels[synth->level];
  r  = synth->params.radius;

  /* backwards, as the map grows in place: a pixel is never before the one it
   * comes from */
  for (y = synth->size.h - 1; y >= 0; y--)
    for (x = synth->size.w - 1; x >= 0; x--)
    {
      synth_place_t from;
      int           sx, sy;

      from = synth->places[(y >> 1) * coarse_w + (x >> 1)];
      sx   = from.x * 2 + (x & 1);
      sy   = from.y * 2 + (y & 1);
      sx   = CLAMP(sx, r, bm->size.w - 1 - r);
      sy   = CLAMP(sy, r, bm->size.h - 1 - r);
      synth->places[y * synth->size.w + x].x = (short) sx;
      synth->places[y * synth->size.w + x].y = (short) sy;
    }

  synth_colour(synth);
}

/* ----------------------------------------------------------------------- */

/* Fetch the square of the result around (x,y), wrapping at its edges. */
static void synth_gather(const synth_t *synth,
                         int            x,
                         int            y,
                         uint32_t      *around)
{
  int r, w, h;
  int i, j;

  r = synth->params.radius;
  w = synth->size.w;
  h = synth->size.h;

  for (j = -r; j <= r; j++)
  {
    const uint32_t *row;

    row = synth->pixels + (size_t) ((y + j + h) % h) * (size_t) w;
    if (x >= r && x + r < w)
    {
      memcpy(around, row + x - r, (size_t) (2 * r + 1) * sizeof(*around));
      around += 2 * r + 1;
    }
    else
    {
      for (i = -r; i <= r; i++)
        *around++ = row[(x + i + w) % w];
    }
  }
}

/* The sum of squared differences between "around" and the square of the sample
 * around (x,y), but for the middle pixel. Gives up once it reaches limit. */
static uint32_t synth_distance(const bitmap_t *bm,
                               int             r,
                               const uint32_t *around,
                               int             x,
                               int             y,
                               uint32_t        limit)
{
  uint32_t sum;
  int      i, j;

  sum = 0;
  for (j = -r; j <= r && sum < limit; j++)
  {
    const uint32_t *row;

    row = synth_sample(bm, x - r, y + j);
    for (i = 0; i <= 2 * r; i++)
    {
      uint32_t a, b;
      int      d0, d1, d2;

      a = *around++;
      b = row[i];
      if (j == 0 && i == r)
        continue;

      d0   = (int) ( a        & 0xFF) - (int) ( b        & 0xFF);
      d1   = (int) ((a >>  8) & 0xFF) - (int) ((b >>  8) & 0xFF);
      d2   = (int) ((a >> 16) & 0xFF) - (int) ((b >> 16) & 0xFF);
      sum += (uint32_t) (d0 * d0 + d1 * d1 + d2 * d2);
    }
  }

  return sum;
}

/* Find a better place for the result's pixel (x,y). */
static void synth_visit(synth_t *synth, int x, int y)
{
  const bitmap_t *bm;
  int             r, w, h, x1, y1;
  synth_place_t  *place;
  synth_place_t   best;
  uint32_t        around[SYNTH_MAX_AREA];
  uint32_t        limit, d;
  int             dx, dy;
  int             n, reach;

  bm    = synth->levels[synth->level];
  r     = synth->params.radius;
  w     = synth->size.w;
  h     = synth->size.h;
  x1    = bm->size.w - 1 - r; /* last place whose square is in the sample */
  y1    = bm->size.h - 1 - r;
  place = &synth->places[y * w + x];
  best  = *place;

  synth_gather(synth, x, y, around);
  limit = synth_distance(bm, r, around, best.x, best.y, UINT32_MAX);

  /* places that continue the copies around this pixel */
  for (dy = -1; dy <= 1; dy++)
    for (dx = -1; dx <= 1; dx++)
    {
      const synth_place_t *next;
      int                  sx, sy;

      next = &synth->places[((y + dy + h) % h) * w + (x + dx + w) % w];
      sx   = next->x - dx;
      sy   = next->y - dy;
      if ((sx == best.x && sy == best.y) ||
          sx < r || sx > x1 || sy < r || sy > y1)
        continue;

      d = synth_distance(bm, r, around, sx, sy, limit);
      if (d < limit)
      {
        limit  = d;
        best.x = (short) sx;
        best.y = (short) sy;
      }
    }

  /* places at random, ever nearer the best. They must beat the coherent ones
   * by the margin that coherence sets. */
  limit = limit * SYNTH_WEIGHT_ONE /
          (uint32_t) (SYNTH_WEIGHT_ONE + 2 * synth->params.coherence);
  n     = (synth->level == synth->nlevels - 1) ? SYNTH_COARSE_SEARCHES : 1;
  for (; n > 0; n--)
    for (reach = MAX(bm->size.w, bm->size.h); reach > 0; reach >>= 1)
    {
      int sx, sy;

      if (limit == 0)
        break; /* nothing can be better */

      sx = best.x - reach + rng_range(&synth->rng, 2 * reach + 1);
      sy = best.y - reach + rng_range(&synth->rng, 2 * reach + 1);
      sx = CLAMP(sx, r, x1);
      sy = CLAMP(sy, r, y1);

      d = synth_distance(bm, r, around, sx, sy, limit);
      if (d < limit)
      {
        limit  = d;
        best.x = (short) sx;
        best.y = (short) sy;
      }
    }

  *place                   = best;
  synth->pixels[y * w + x] = *synth_sample(bm, best.x, best.y);
}

/* ----------------------------------------------------------------------- */

/* Draw rows y0 to y1 of the result, in its own pixels, from the level. */
static void synth_draw(const synth_t *synth, int level, int y0, int y1)
{
  const bitmap_t *dst;
  int             x, y;

  dst = synth->dst;
  for (y = y0; y < y1; y++)
  {
    const uint32_t *from;
    uint32_t       *to;

    from = synth->pixels + (size_t) (y >> level) * (size_t) synth->size.w;
    to   = (uint32_t *) ((char *) dst->base +
                         (size_t) y * (size_t) dst->rowbytes);
    for (x = 0; x < dst->size.w; x++)
      to[x] = from[x >> level];
  }
}

int synth_step(synth_t *synth, int npixels, box_t *changed)
{
  int level;
  int y0, y1; /* rows of the level that changed */

  if (changed != NULL)
    *changed = (box_t) { 0, 0, 0, 0 };

  if (synth->level < 0)
    return 0;

  level = synth->level;
  y0    = synth->size.h;
  y1    = 0;

  for (; npixels > 0; npixels -= synth->size.w)
  {
    int back;
    int x, y;

    /* alternate passes run backwards, so that good places spread both ways */
    back = synth->pass & 1;
    y    = back ? synth->size.h - 1 - synth->row : synth->row;
    if (back)
      for (x = synth->size.w - 1; x >= 0; x--)
        synth_visit(synth, x, y);
    else
      for (x = 0; x < synth->size.w; x++)
        synth_visit(synth, x, y);

    y0 = MIN(y0, y);
    y1 = MAX(y1, y + 1);

    if (++synth->row < synth->size.h)
      continue;

    synth->row = 0;
    if (++synth->pass < synth->params.passes)
      continue;

    synth->pass = 0;
    if (level == 0)
    {
      synth->level = -1;
      break;
    }

    synth_refine(synth);
    level = synth->level;
    y0    = 0; /* the whole level is new */
    y1    = synth->size.h;
  }

  y0 = MIN(y0 << level, synth->dst->size.h);
  y1 = MIN(y1 << level, synth->dst->size.h);
  if (y0 < y1)
  {
    synth_draw(synth, level, y0, y1);
    if (changed != NULL)
      *changed = (box_t) { 0, y0, synth->dst->size.w, y1 };
  }

  return synth->level >= 0;
}

/* ----------------------------------------------------------------------- */

result_t synth_create(const alloc_t        *alloc,
                      const bitmap_t       *src,
                      bitmap_t             *dst,
                      const synth_params_t *params,
                      synth_t             **synth)
{
  result_t rc;
  int      least;
  synth_t *s;
  size_t   n;

  *synth = NULL;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (params->radius < synth_MIN_RADIUS ||
      params->radius > synth_MAX_RADIUS ||
      params->coherence < 0 || params->coherence > synth_MAX_COHERENCE ||
      params->passes < 1 || params->passes > synth_MAX_PASSES)
    return result_BAD_ARG;

  least = 2 * params->radius + 1;
  if (!synth_bitmap_ok(src, least) || !synth_bitmap_ok(dst, least) ||
      src->format != dst->format)
    return result_BAD_ARG;

  s = alloc->malloc(sizeof(*s));
  if (s == NULL)
    return result_OOM;

  memset(s, 0, sizeof(*s));
  s->alloc     = alloc;
  s->params    = *params;
  s->levels[0] = src;
  s->nlevels   = 1;
  s->dst       = dst;
  rng_seed(&s->rng, rng_hash32(params->seed, 0));

  n         = (size_t) dst->size.w * (size_t) dst->size.h;
  s->places = alloc->malloc(n * sizeof(*s->places));
  s->pixels = alloc->malloc(n * sizeof(*s->pixels));
  if (s->places == NULL || s->pixels == NULL)
  {
    synth_destroy(s);
    return result_OOM;
  }

  while (s->nlevels < SYNTH_MAX_LEVELS)
  {
    size2d_t  from, to;
    bitmap_t *half;

    from = synth_halve(s->levels[s->nlevels - 1]->size, 1);
    to   = synth_halve(dst->size, s->nlevels);
    if (MIN(MIN(from.w, from.h), MIN(to.w, to.h)) < least + SYNTH_MIN_SPARE)
      break;

    rc = bitmap_resize(alloc, s->levels[s->nlevels - 1], from,
                       bitmap_resample_BOX, 0, &half);
    if (rc != result_OK)
    {
      synth_destroy(s);
      return rc;
    }

    s->levels[s->nlevels++] = half;
  }

  synth_scatter(s);
  synth_draw(s, s->level, 0, dst->size.h);

  *synth = s;
  return result_OK;
}

void synth_destroy(synth_t *synth)
{
  const alloc_t *alloc;
  int            i;

  if (synth == NULL)
    return;

  alloc = synth->alloc;
  for (i = 1; i < synth->nlevels; i++)
    bitmap_destroy(alloc, (bitmap_t *) synth->levels[i]);
  alloc->free(synth->pixels);
  alloc->free(synth->places);
  alloc->free(synth);
}
