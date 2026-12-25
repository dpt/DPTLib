/* framebuf/kmeans/kmeans.c -- k-means colour quantiser */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/wu.h"

#include "framebuf/kmeans.h"

/* ----------------------------------------------------------------------- */

#define KMEANS_BINS (32 * 32 * 32)

/* Most of the gain comes in the first few passes. This caps the time spent on
 * an image which is slow to settle. */
#define KMEANS_MAX_PASSES (16)

/* fraction bits in a bin's mean, and in the centres it's compared with. A
 * squared distance needs 2 * (8 + this) + 2 bits. */
#define KMEANS_FRAC (4)

/* a pixel count and its channel sums */
typedef struct kmeans_sum
{
  uint32_t w, r, g, b;
}
kmeans_sum_t;

typedef struct kmeans_bin
{
  kmeans_sum_t sum;
  int16_t      r, g, b; /* mean, with KMEANS_FRAC fraction bits */
  int16_t      centre;  /* index of the nearest centre */
}
kmeans_bin_t;

typedef struct kmeans_centre
{
  int r, g, b; /* whole levels, with KMEANS_FRAC (zero) fraction bits */
}
kmeans_centre_t;

/* ----------------------------------------------------------------------- */

static void kmeans_histogram(const bitmap_t *src, kmeans_bin_t *bins)
{
  const unsigned char       *row;
  const pixelfmt_rgbx8888_t *px;
  int                        x, y;
  unsigned int               r, g, b;
  kmeans_sum_t              *sum;

  row = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    px = (const pixelfmt_rgbx8888_t *) row;
    for (x = 0; x < src->size.w; x++)
    {
      r = PIXELFMT_Rxxx8888(px[x]);
      g = PIXELFMT_xGxx8888(px[x]);
      b = PIXELFMT_xxBx8888(px[x]);

      sum = &bins[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)].sum;
      sum->w++;
      sum->r += r;
      sum->g += g;
      sum->b += b;
    }
    row += src->rowbytes;
  }
}

/* The mean of w levels which share their top five bits. Only the low three
 * bits' total is scaled up, so that it fits 32 bits. */
static int kmeans_bin_mean(uint32_t sum, uint32_t w, uint32_t top)
{
  uint32_t base;
  uint32_t low;

  base = top << 3;
  low  = sum - w * base;

  return (int) ((base << KMEANS_FRAC) + ((low << KMEANS_FRAC) + w / 2) / w);
}

/* Move the occupied bins to the front and find their means. Returns the number
 * of occupied bins. */
static int kmeans_compact(kmeans_bin_t *bins)
{
  int          n;
  int          i;
  kmeans_sum_t sum;

  n = 0;
  for (i = 0; i < KMEANS_BINS; i++)
  {
    sum = bins[i].sum;
    if (sum.w == 0)
      continue;

    bins[n].sum    = sum;
    bins[n].r      = kmeans_bin_mean(sum.r, sum.w, i >> 10);
    bins[n].g      = kmeans_bin_mean(sum.g, sum.w, (i >> 5) & 31);
    bins[n].b      = kmeans_bin_mean(sum.b, sum.w, i & 31);
    bins[n].centre = 0;
    n++;
  }

  return n;
}

/* Point the bin at its nearest centre and return the squared distance to it.
 * Starting from the centre it had last time rejects most others early, and
 * leaves ties alone. */
static int kmeans_nearest(kmeans_bin_t          *bin,
                          const kmeans_centre_t *centres,
                          int                    ncentres)
{
  const kmeans_centre_t *c;
  int                    dr, dg, db;
  int                    best;
  int                    i;
  int                    d;

  c    = &centres[bin->centre];
  dr   = bin->r - c->r;
  dg   = bin->g - c->g;
  db   = bin->b - c->b;
  best = dr * dr + dg * dg + db * db;

  for (i = 0; i < ncentres; i++)
  {
    c  = &centres[i];
    dg = bin->g - c->g;
    d  = dg * dg;
    if (d >= best)
      continue;

    dr = bin->r - c->r;
    db = bin->b - c->b;
    d += dr * dr + db * db;
    if (d < best)
    {
      best        = d;
      bin->centre = i;
    }
  }

  return best;
}

/* Move a centre to a colour of whole levels. Returns nonzero if it moved. */
static int kmeans_move(kmeans_centre_t *centre, int r, int g, int b)
{
  int moved;

  r <<= KMEANS_FRAC;
  g <<= KMEANS_FRAC;
  b <<= KMEANS_FRAC;

  moved = centre->r != r || centre->g != g || centre->b != b;

  centre->r = r;
  centre->g = g;
  centre->b = b;

  return moved;
}

/* Map every bin to its nearest centre, then move each centre to the mean of
 * its pixels. Neither step can raise the total squared error: rounding a mean
 * gives the best whole levels, as the error is a parabola in each channel.
 * Returns nonzero if any centre moved. */
static int kmeans_pass(kmeans_bin_t    *bins,
                       int              nbins,
                       kmeans_centre_t *centres,
                       int              ncentres)
{
  kmeans_sum_t        sums[kmeans_MAX_COLOURS];
  uint64_t            worst_error;
  const kmeans_bin_t *worst;
  int                 i;
  uint64_t            error;
  kmeans_sum_t       *sum;
  int                 moved;
  const kmeans_sum_t *from;
  uint32_t            half;

  memset(sums, 0, ncentres * sizeof(*sums));
  worst_error = 0;
  worst       = NULL;

  for (i = 0; i < nbins; i++)
  {
    error = (uint64_t) kmeans_nearest(&bins[i], centres, ncentres) *
            bins[i].sum.w;
    if (error > worst_error)
    {
      worst_error = error;
      worst       = &bins[i];
    }

    sum     = &sums[bins[i].centre];
    sum->w += bins[i].sum.w;
    sum->r += bins[i].sum.r;
    sum->g += bins[i].sum.g;
    sum->b += bins[i].sum.b;
  }

  moved = 0;
  for (i = 0; i < ncentres; i++)
  {
    from = &sums[i];
    if (from->w == 0)
    {
      /* nothing uses this centre: give it to the worst served bin. Any others
       * wait for the next pass. */
      if (worst == NULL)
        continue;
      from  = &worst->sum;
      worst = NULL;
    }

    half   = from->w / 2;
    moved |= kmeans_move(&centres[i],
                         (from->r + half) / from->w,
                         (from->g + half) / from->w,
                         (from->b + half) / from->w);
  }

  return moved;
}

/* ----------------------------------------------------------------------- */

result_t kmeans_make_palette(const alloc_t  *alloc,
                             const bitmap_t *src,
                             int             ncolours,
                             colour_t       *palette,
                             int            *nfound)
{
  result_t        rc;
  int             ncentres;
  kmeans_bin_t   *bins;
  int             nbins;
  int             i;
  unsigned int    r, g, b;
  kmeans_centre_t centres[kmeans_MAX_COLOURS];

  if (alloc == NULL)
    alloc = &alloc_default;

  /* this checks the arguments, and that a sum of every pixel's channel plus
   * half the pixel count fits 32 bits */
  rc = wu_make_palette(alloc, src, ncolours, palette, nfound);
  if (rc != result_OK)
    return rc;

  /* Wu only stops short when every occupied bin has its own entry, which
   * leaves nothing to refine */
  ncentres = *nfound;
  if (ncentres < ncolours)
    return result_OK;

  bins = alloc->malloc(KMEANS_BINS * sizeof(*bins));
  if (bins == NULL)
  {
    *nfound = 0;
    return result_OOM;
  }
  memset(bins, 0, KMEANS_BINS * sizeof(*bins));

  kmeans_histogram(src, bins);
  nbins = kmeans_compact(bins);

  for (i = 0; i < ncentres; i++)
  {
    colour_get_rgb(&palette[i], &r, &g, &b);
    centres[i].r = r << KMEANS_FRAC;
    centres[i].g = g << KMEANS_FRAC;
    centres[i].b = b << KMEANS_FRAC;
  }

  for (i = 0; i < KMEANS_MAX_PASSES; i++)
    if (!kmeans_pass(bins, nbins, centres, ncentres))
      break;

  for (i = 0; i < ncentres; i++)
    palette[i] = colour_rgb(centres[i].r >> KMEANS_FRAC,
                            centres[i].g >> KMEANS_FRAC,
                            centres[i].b >> KMEANS_FRAC);

  alloc->free(bins);

  return result_OK;
}
