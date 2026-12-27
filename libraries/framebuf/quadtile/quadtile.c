/* framebuf/quadtile/quadtile.c -- a tile cut from a photograph */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "geom/point.h"
#include "utils/alloc.h"

#include "framebuf/quadtile.h"

/* ----------------------------------------------------------------------- */

/* Most samples to average for a pixel, each way */
#define QUADTILE_MAX_SAMPLES (8)

/* Darkest that the light is taken to be, as a share of its average */
#define QUADTILE_MIN_LIGHT (0.25)

/* Takes u,v, each 0..1 across the tile, to a point in the picture:
 * x = (xu * u + xv * v + x1) / (wu * u + wv * v + 1), y likewise */
typedef struct quadtile_map
{
  double xu, xv, x1;
  double yu, yv, y1;
  double wu, wv;
}
quadtile_map_t;

/* ----------------------------------------------------------------------- */

/* The cross product of the sides that meet at corner i: its sign is the way
 * that the outline turns there */
static double quadtile_turn(const point_t corners[4], int i)
{
  const point_t *a, *b, *c;

  a = &corners[(i + 3) & 3];
  b = &corners[i];
  c = &corners[(i + 1) & 3];

  return ((double) b->x - a->x) * ((double) c->y - b->y) -
         ((double) b->y - a->y) * ((double) c->x - b->x);
}

int quadtile_valid(const point_t corners[4])
{
  int left, right;
  int i;

  left  = 0;
  right = 0;
  for (i = 0; i < 4; i++)
  {
    left  += quadtile_turn(corners, i) < 0.0;
    right += quadtile_turn(corners, i) > 0.0;
  }

  return left == 4 || right == 4;
}

/* The perspective that takes the unit square to the corners */
static quadtile_map_t quadtile_solve(const point_t corners[4])
{
  double         x0, y0, x1, y1, x3, y3;
  double         ax, ay, bx, by, sx, sy;
  double         det;
  quadtile_map_t map;

  x0 = corners[0].x;
  y0 = corners[0].y;
  x1 = corners[1].x;
  y1 = corners[1].y;
  x3 = corners[3].x;
  y3 = corners[3].y;

  /* the sides that meet at corner 2, and how far the patch is from a
   * parallelogram. det is that corner's turn, so is not zero. */
  ax = x1 - corners[2].x;
  ay = y1 - corners[2].y;
  bx = x3 - corners[2].x;
  by = y3 - corners[2].y;
  sx = x0 - x1 + corners[2].x - x3;
  sy = y0 - y1 + corners[2].y - y3;

  det    = ax * by - bx * ay;
  map.wu = (sx * by - bx * sy) / det;
  map.wv = (ax * sy - sx * ay) / det;
  map.xu = x1 - x0 + map.wu * x1;
  map.xv = x3 - x0 + map.wv * x3;
  map.x1 = x0;
  map.yu = y1 - y0 + map.wu * y1;
  map.yv = y3 - y0 + map.wv * y3;
  map.y1 = y0;

  return map;
}

/* ----------------------------------------------------------------------- */

static const pixelfmt_rgba8888_t *quadtile_row(const bitmap_t *bm, int y)
{
  return (const pixelfmt_rgba8888_t *)
         ((const char *) bm->base + (ptrdiff_t) y * bm->rowbytes);
}

/* Add the picture at x,y to sum: alpha, then each colour times alpha */
static void quadtile_sample(const bitmap_t *src,
                            double          x,
                            double          y,
                            double          sum[4])
{
  int                        ix, iy, nx;
  double                     fx, fy;
  const pixelfmt_rgba8888_t *row[2];
  int                        i, j;
  pixelfmt_rgba8888_t        px;
  double                     weight;

  /* from a pixel's top left to its centre */
  x  = CLAMP(x - 0.5, 0.0, src->size.w - 1.0);
  y  = CLAMP(y - 0.5, 0.0, src->size.h - 1.0);
  ix = (int) x;
  iy = (int) y;
  fx = x - ix;
  fy = y - iy;
  nx = MIN(ix + 1, src->size.w - 1);

  row[0] = quadtile_row(src, iy);
  row[1] = quadtile_row(src, MIN(iy + 1, src->size.h - 1));
  for (j = 0; j < 2; j++)
    for (i = 0; i < 2; i++)
    {
      px      = row[j][i ? nx : ix];
      weight  = (j ? fy : 1.0 - fy) * (i ? fx : 1.0 - fx) * (px >> 24);
      sum[0] += weight;
      sum[1] += weight * (px & 255);
      sum[2] += weight * (px >> 8 & 255);
      sum[3] += weight * (px >> 16 & 255);
    }
}

static pixelfmt_rgba8888_t quadtile_level(double v)
{
  return (pixelfmt_rgba8888_t) (CLAMP(v, 0.0, 255.0) + 0.5);
}

/* How many samples each way to average for a pixel, so that a patch bigger
 * than its tile does not lose detail between them.
 * ponytail: one number for the whole tile, so the near end of a steep patch
 * can still alias; work it out for each pixel if that shows. */
static int quadtile_samples(const point_t corners[4], int width, int height)
{
  int longest;
  int i;
  int dx, dy;

  longest = 0;
  for (i = 0; i < 4; i++)
  {
    dx      = abs(corners[(i + 1) & 3].x - corners[i].x);
    dy      = abs(corners[(i + 1) & 3].y - corners[i].y);
    longest = MAX(longest, MAX(dx, dy));
  }
  i = DIVIDE_ROUNDING_UP(longest, MIN(width, height));

  return CLAMP(i, 1, QUADTILE_MAX_SAMPLES);
}

/* Flatten the patch into width by height pixels */
static void quadtile_flatten(const bitmap_t      *src,
                             const point_t        corners[4],
                             pixelfmt_rgba8888_t *pixels,
                             int                  width,
                             int                  height)
{
  quadtile_map_t map;
  int            samples;
  int            x, y, i, j;
  double         sum[4];
  double         u, v, w;

  map     = quadtile_solve(corners);
  samples = quadtile_samples(corners, width, height);

  for (y = 0; y < height; y++)
    for (x = 0; x < width; x++)
    {
      sum[0] = sum[1] = sum[2] = sum[3] = 0.0;
      for (j = 0; j < samples; j++)
      {
        v = (y + (j + 0.5) / samples) / height;
        for (i = 0; i < samples; i++)
        {
          u = (x + (i + 0.5) / samples) / width;
          w = map.wu * u + map.wv * v + 1.0;
          quadtile_sample(src, (map.xu * u + map.xv * v + map.x1) / w,
                          (map.yu * u + map.yv * v + map.y1) / w, sum);
        }
      }
      *pixels++ = sum[0] <= 0.0 ? 0 :
                  quadtile_level(sum[0] / (samples * samples)) << 24 |
                  quadtile_level(sum[3] / sum[0]) << 16 |
                  quadtile_level(sum[2] / sum[0]) << 8 |
                  quadtile_level(sum[1] / sum[0]);
    }
}

/* Remove evenness percent of the change in light across the pixels. The
 * light is the average of each quarter, carried on in straight lines. */
static void quadtile_even(pixelfmt_rgba8888_t *pixels,
                          int                  width,
                          int                  height,
                          int                  evenness)
{
  double               light[2][2], weight[2][2];
  int                  x, y, i, j;
  pixelfmt_rgba8888_t  px;
  pixelfmt_rgba8888_t *p;
  double               average;
  double               u, v;
  double               here, gain;

  for (j = 0; j < 2; j++)
    for (i = 0; i < 2; i++)
      light[j][i] = weight[j][i] = 0.0;

  p = pixels;
  for (y = 0; y < height; y++)
    for (x = 0; x < width; x++)
    {
      px = *p++;
      i  = x * 2 >= width;
      j  = y * 2 >= height;
      light[j][i]  += (px >> 24) * (0.299 * (px & 255) +
                                    0.587 * (px >> 8 & 255) +
                                    0.114 * (px >> 16 & 255));
      weight[j][i] += px >> 24;
    }

  average = 0.0;
  for (j = 0; j < 2; j++)
    for (i = 0; i < 2; i++)
    {
      if (weight[j][i] <= 0.0)
        return; /* a quarter with nothing in it says nothing of the light */
      light[j][i] /= weight[j][i];
      average     += light[j][i] / 4.0;
    }
  if (average <= 0.0)
    return; /* all black */

  p = pixels;
  for (y = 0; y < height; y++)
  {
    v = (y + 0.5) / height * 2.0 - 0.5; /* 0 and 1 at the quarters' middles */
    for (x = 0; x < width; x++)
    {
      u    = (x + 0.5) / width * 2.0 - 0.5;
      here = (light[0][0] * (1.0 - u) + light[0][1] * u) * (1.0 - v) +
             (light[1][0] * (1.0 - u) + light[1][1] * u) * v;
      here = MAX(here, average * QUADTILE_MIN_LIGHT);
      gain = 1.0 + (average / here - 1.0) * evenness / 100.0;
      px   = *p;
      *p++ = (px & 0xFF000000u) |
             quadtile_level((px >> 16 & 255) * gain) << 16 |
             quadtile_level((px >> 8 & 255) * gain) << 8 |
             quadtile_level((px & 255) * gain);
    }
  }
}

/* Mix a and b, with share 0..1 of a */
static pixelfmt_rgba8888_t quadtile_mix(pixelfmt_rgba8888_t a,
                                        pixelfmt_rgba8888_t b,
                                        double              share)
{
  double              wa, wb;
  pixelfmt_rgba8888_t out;
  int                 shift;

  wa = (a >> 24) * share;
  wb = (b >> 24) * (1.0 - share);
  if (wa + wb <= 0.0)
    return 0;

  out = quadtile_level(wa + wb) << 24;
  for (shift = 0; shift < 24; shift += 8)
    out |= quadtile_level(((a >> shift & 255) * wa +
                           (b >> shift & 255) * wb) / (wa + wb)) << shift;

  return out;
}

/* Fade the first overlap pixels of a line in from those that follow its first
 * length, so that the end of the line runs on into its start */
static void quadtile_overlap(pixelfmt_rgba8888_t *pixels,
                             ptrdiff_t            step,
                             int                  length,
                             int                  overlap)
{
  int    i;
  double t;

  for (i = 0; i < overlap; i++)
  {
    t = (i + 0.5) / overlap;
    pixels[i * step] = quadtile_mix(pixels[i * step],
                                    pixels[(length + i) * step],
                                    t * t * (3.0 - 2.0 * t));
  }
}

/* Copy the first width by height of the pixels to dst, sharpening them. With
 * wrap the far side's pixels are the neighbours of the near side's. */
static void quadtile_sharpen(const pixelfmt_rgba8888_t *pixels,
                             int                        stride,
                             int                        sharpness,
                             int                        wrap,
                             bitmap_t                  *dst)
{
  int                        width, height;
  int                        x, y, i, j;
  int                        xs[3], ys[3];
  pixelfmt_rgba8888_t       *to;
  const pixelfmt_rgba8888_t *row;
  int                        shift;
  int                        around;
  int                        level;
  pixelfmt_rgba8888_t        px, out;

  width  = dst->size.w;
  height = dst->size.h;

  for (y = 0; y < height; y++)
  {
    to    = (pixelfmt_rgba8888_t *) quadtile_row(dst, y);
    ys[0] = y > 0          ? y - 1 : wrap ? height - 1 : y;
    ys[1] = y;
    ys[2] = y < height - 1 ? y + 1 : wrap ? 0 : y;
    for (x = 0; x < width; x++)
    {
      px = pixels[(ptrdiff_t) y * stride + x];
      if (sharpness == 0)
      {
        to[x] = px;
        continue;
      }

      xs[0] = x > 0         ? x - 1 : wrap ? width - 1 : x;
      xs[1] = x;
      xs[2] = x < width - 1 ? x + 1 : wrap ? 0 : x;
      out   = px & 0xFF000000u;
      for (shift = 0; shift < 24; shift += 8)
      {
        /* neighbours beside count twice and those at corners once: 12 */
        around = 0;
        for (j = 0; j < 3; j++)
        {
          row = pixels + (ptrdiff_t) ys[j] * stride;
          for (i = 0; i < 3; i++)
            if (i != 1 || j != 1)
              around += (int) (row[xs[i]] >> shift & 255) *
                        (i == 1 || j == 1 ? 2 : 1);
        }
        level = (int) (px >> shift & 255);
        out  |= quadtile_level(level + (level * 12 - around) * sharpness /
                                       100.0) << shift;
      }
      to[x] = out;
    }
  }
}

/* ----------------------------------------------------------------------- */

result_t quadtile_make(const alloc_t           *alloc,
                       const bitmap_t          *src,
                       const point_t            corners[4],
                       const quadtile_params_t *params,
                       bitmap_t                *dst)
{
  int                  width, height;
  int                  across, down;
  int                  stride, rows;
  pixelfmt_rgba8888_t *pixels;
  int                  i;

  if (src == NULL || corners == NULL || params == NULL || dst == NULL ||
      src->base == NULL || dst->base == NULL ||
      src->format != pixelfmt_rgba8888 || dst->format != pixelfmt_rgba8888 ||
      src->size.w < 1 || src->size.h < 1 ||
      dst->size.w < 1 || dst->size.w > quadtile_MAX_SIDE ||
      dst->size.h < 1 || dst->size.h > quadtile_MAX_SIDE)
    return result_BAD_ARG;

  if (params->evenness < 0 || params->evenness > 100 ||
      params->overlap < 0 || params->overlap > quadtile_MAX_OVERLAP ||
      params->sharpness < 0 || params->sharpness > 100 ||
      !quadtile_valid(corners))
    return result_BAD_ARG;

  if (alloc == NULL)
    alloc = &alloc_default;

  /* the patch fills the tile and the part that overlaps it */
  width  = dst->size.w;
  height = dst->size.h;
  across = width * params->overlap / 100;
  down   = height * params->overlap / 100;
  stride = width + across;
  rows   = height + down;

  pixels = alloc->malloc((size_t) stride * rows * sizeof(*pixels));
  if (pixels == NULL)
    return result_OOM;

  quadtile_flatten(src, corners, pixels, stride, rows);
  if (params->evenness > 0)
    quadtile_even(pixels, stride, rows, params->evenness);
  for (i = 0; i < rows; i++)
    quadtile_overlap(pixels + (ptrdiff_t) i * stride, 1, width, across);
  for (i = 0; i < width; i++)
    quadtile_overlap(pixels + i, stride, height, down);
  quadtile_sharpen(pixels, stride, params->sharpness, params->overlap > 0,
                   dst);

  alloc->free(pixels);

  return result_OK;
}
