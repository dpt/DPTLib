/* framebuf/quadtile.h -- a tile cut from a photograph */

/**
 * \file quadtile.h
 *
 * Cuts a four-sided patch out of a picture and flattens it into a rectangle.
 * A wall photographed at an angle comes out square on. The tile can then
 * have its light evened, be made to repeat and be sharpened.
 */

#ifndef FRAMEBUF_QUADTILE_H
#define FRAMEBUF_QUADTILE_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "geom/point.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

/** Longest side of a tile. */
#define quadtile_MAX_SIDE (4096)

/** Largest overlap, in percent. */
#define quadtile_MAX_OVERLAP (50)

/** What to do to a tile once it is flat. */
typedef struct quadtile_params
{
  int evenness;  /**< How much of the change in light across the patch to
                  *   remove, 0 to 100 percent. */
  int overlap;   /**< How much of the tile to mix with what lies beyond its
                  *   far side, so that it repeats: 0 to \ref
                  *   quadtile_MAX_OVERLAP percent. 0 for a tile that need
                  *   not repeat. */
  int sharpness; /**< 0 to 100. */
}
quadtile_params_t;

/**
 * Whether four corners make a patch that can be flattened: one with no
 * corner that points inwards, no crossed sides and no three corners in line.
 *
 * \param[in] corners The corners, in order around the patch.
 * \return Non-zero if so.
 */
int quadtile_valid(const point_t corners[4]);

/**
 * Cut a tile from a picture.
 *
 * Both bitmaps are \ref pixelfmt_rgba8888. Corners are in pixels, measured
 * to the top left of a pixel, so the whole picture is from 0,0 to its width
 * and height. Outside the picture, its edge pixels repeat.
 *
 * \param[in]  alloc   Allocator for working memory, or NULL.
 * \param[in]  src     Picture to cut from.
 * \param[in]  corners Where the tile's top left, top right, bottom right and
 *                     bottom left corners are in the picture. See \ref
 *                     quadtile_valid.
 * \param[in]  params  What to do to the tile.
 * \param[out] dst     Bitmap for the tile, up to \ref quadtile_MAX_SIDE
 *                     square.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps, corners or parameters, \ref result_OOM on allocation
 *         failure.
 */
result_t quadtile_make(const alloc_t           *alloc,
                       const bitmap_t          *src,
                       const point_t            corners[4],
                       const quadtile_params_t *params,
                       bitmap_t                *dst);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_QUADTILE_H */
