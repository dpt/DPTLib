/* framebuf/bordertiles/bordertiles.c -- tiles for a border of two textures */

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/pixelfmt.h"
#include "utils/rng.h"

#include "framebuf/bordertiles.h"

/* ----------------------------------------------------------------------- */

/* The noise's first octave has 8 cells across a tile */
#define BORDERTILES_LOG2_CELLS (3)
#define BORDERTILES_OCTAVES    (3)

/* The kinds of tile */
enum
{
  BORDERTILES_ISLAND, /* the inner texture, up to the sides dx and dy name */
  BORDERTILES_POND,   /* the outer texture, in a corner */
  BORDERTILES_OUTER   /* plain */
};

/* A tile of the sheet. dx and dy are -1 for the left or top of its island or
 * pond, 1 for the right or bottom, 0 for neither. */
typedef struct bordertiles_tile
{
  signed char kind, dx, dy;
}
bordertiles_tile_t;

static const bordertiles_tile_t bordertiles_layout[bordertiles_ROWS]
                                                  [bordertiles_COLUMNS] =
{
  {
    { BORDERTILES_ISLAND, -1, -1 },
    { BORDERTILES_ISLAND,  0, -1 },
    { BORDERTILES_ISLAND,  1, -1 },
    { BORDERTILES_POND,   -1, -1 },
    { BORDERTILES_POND,    1, -1 }
  },
  {
    { BORDERTILES_ISLAND, -1,  0 },
    { BORDERTILES_ISLAND,  0,  0 },
    { BORDERTILES_ISLAND,  1,  0 },
    { BORDERTILES_POND,   -1,  1 },
    { BORDERTILES_POND,    1,  1 }
  },
  {
    { BORDERTILES_ISLAND, -1,  1 },
    { BORDERTILES_ISLAND,  0,  1 },
    { BORDERTILES_ISLAND,  1,  1 },
    { BORDERTILES_ISLAND,  0,  0 },
    { BORDERTILES_OUTER,   0,  0 }
  }
};

/* ----------------------------------------------------------------------- */

/* How far p, 0..1 across a tile, is towards the side that d names */
static double bordertiles_towards(int d, double p)
{
  return d < 0 ? 1.0 - p : d > 0 ? p : 0.0;
}

/* The share of the inner texture, 0..256, at u,v in a tile. noise is -1..1. */
static int bordertiles_share(const bordertiles_tile_t   *tile,
                             const bordertiles_params_t *params,
                             double                      width,
                             double                      u,
                             double                      v,
                             double                      noise)
{
  double x, y, t;

  if (tile->kind == BORDERTILES_OUTER)
    return 0;

  x = bordertiles_towards(tile->dx, u);
  y = bordertiles_towards(tile->dy, v);
  t = params->corner == bordertiles_CORNER_ROUND ? sqrt(x * x + y * y) : x + y;
  if (tile->kind == BORDERTILES_ISLAND)
    t = 1.0 - t;
  t = CLAMP(t, 0.0, 1.0);

  /* no noise at either end, so that plain sides stay plain */
  t += 4.0 * t * (1.0 - t) * noise * params->roughness / 100.0;

  t = (t - 0.5) / width + 0.5;
  t = CLAMP(t, 0.0, 1.0);

  return (int) (t * t * (3.0 - 2.0 * t) * 256.0 + 0.5);
}

/* Mix a and b, with share 0..256 of a */
static pixelfmt_rgba8888_t bordertiles_mix(pixelfmt_rgba8888_t a,
                                           pixelfmt_rgba8888_t b,
                                           int                 share)
{
  uint32_t            wa, wb, total;
  pixelfmt_rgba8888_t out;
  int                 shift;

  wa    = (a >> 24) * (uint32_t) share;
  wb    = (b >> 24) * (uint32_t) (256 - share);
  total = wa + wb;
  if (total == 0)
    return 0;

  out = ((total + 128) >> 8) << 24;
  for (shift = 0; shift < 24; shift += 8)
    out |= (((a >> shift) & 255) * wa + ((b >> shift) & 255) * wb +
            total / 2) / total << shift;

  return out;
}

static int bordertiles_fits(const bitmap_t *bm, int width, int height)
{
  return bm->base != NULL && bm->format == pixelfmt_rgba8888 &&
         bm->size.w == width && bm->size.h == height;
}

result_t bordertiles_make(const bitmap_t             *inner,
                          const bitmap_t             *outer,
                          const bordertiles_params_t *params,
                          bitmap_t                   *sheet)
{
  int                        side, log2side;
  double                     width;
  int                        x, y;
  const pixelfmt_rgba8888_t *in, *out;
  pixelfmt_rgba8888_t        a, b;
  double                     noise;
  int                        row, column;
  int                        share;
  pixelfmt_rgba8888_t       *to;

  if (inner == NULL || params == NULL || sheet == NULL)
    return result_BAD_ARG;

  side = inner->size.w;
  if (side < bordertiles_MIN_SIDE || side > bordertiles_MAX_SIDE ||
      (side & (side - 1)) != 0 || !bordertiles_fits(inner, side, side) ||
      (outer != NULL && !bordertiles_fits(outer, side, side)) ||
      !bordertiles_fits(sheet, side * bordertiles_COLUMNS,
                        side * bordertiles_ROWS))
    return result_BAD_ARG;

  if (params->corner < 0 || params->corner >= bordertiles_CORNER__LIMIT ||
      params->softness < 0 || params->softness > 100 ||
      params->roughness < 0 || params->roughness > 100)
    return result_BAD_ARG;

  for (log2side = 0; 1 << log2side < side; log2side++)
    ;
  width = MAX(params->softness / 100.0, 1.0 / side);

  /* each pixel of a tile in turn, in every tile of the sheet, as all share the
   * noise: it wraps, so it agrees wherever two tiles meet */
  for (y = 0; y < side; y++)
  {
    in  = (const pixelfmt_rgba8888_t *)
          ((const char *) inner->base + (ptrdiff_t) y * inner->rowbytes);
    out = outer == NULL ? NULL : (const pixelfmt_rgba8888_t *)
          ((const char *) outer->base + (ptrdiff_t) y * outer->rowbytes);
    for (x = 0; x < side; x++)
    {
      a     = in[x];
      b     = out ? out[x] : 0;
      noise = params->roughness == 0 ? 0.0 :
              rng_fbm2d(params->seed, x, y, log2side, BORDERTILES_LOG2_CELLS,
                        BORDERTILES_OCTAVES) / 128.0 - 1.0;
      for (row = 0; row < bordertiles_ROWS; row++)
      {
        to = (pixelfmt_rgba8888_t *)
             ((char *) sheet->base +
              (ptrdiff_t) (row * side + y) * sheet->rowbytes) + x;
        for (column = 0; column < bordertiles_COLUMNS; column++)
        {
          share = bordertiles_share(&bordertiles_layout[row][column], params,
                                    width, (x + 0.5) / side,
                                    (y + 0.5) / side, noise);
          to[column * side] = share == 256 ? a : share == 0 ? b :
                              bordertiles_mix(a, b, share);
        }
      }
    }
  }

  return result_OK;
}
