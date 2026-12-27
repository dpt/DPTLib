/* framebuf/bordertiles.h -- tiles for the border between two textures */

/**
 * \file bordertiles.h
 *
 * Makes the tiles that a tile map needs where one texture, the inner, meets
 * another, the outer. An example is grass that ends at sand.
 *
 * The sheet is \ref bordertiles_COLUMNS tiles by \ref bordertiles_ROWS:
 *
 * - The left three columns are an island of the inner texture in the outer:
 * four corners, four edges and, in the middle, the plain inner texture. -
 * The top two tiles of the right two columns, and the two below them, are a
 * pond of the outer texture in the inner: the four inside corners. - The
 * last two tiles are the plain inner and the plain outer texture.
 *
 * If both textures tile then any two tiles of the sheet whose sides show the
 * same textures join without a seam. That holds for sheets made with the
 * same parameters too.
 */

#ifndef FRAMEBUF_BORDERTILES_H
#define FRAMEBUF_BORDERTILES_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

#include "base/result.h"
#include "framebuf/bitmap.h"

/* ----------------------------------------------------------------------- */

/** Tiles across a sheet. */
#define bordertiles_COLUMNS (5)

/** Tiles down a sheet. */
#define bordertiles_ROWS (3)

/** Shortest side of a tile. */
#define bordertiles_MIN_SIDE (8)

/** Longest side of a tile. */
#define bordertiles_MAX_SIDE (1024)

/** How a border turns a corner. */
typedef enum bordertiles_corner
{
  bordertiles_CORNER_ROUND,  /**< A quarter circle. */
  bordertiles_CORNER_ANGLED, /**< A straight cut. */
  bordertiles_CORNER__LIMIT
}
bordertiles_corner_t;

/** How to draw the border. */
typedef struct bordertiles_params
{
  int      corner;    /**< A \ref bordertiles_corner_t. */
  int      softness;  /**< Width of the fade from one texture to the other, 0
                       *   to 100 percent of a tile. At least a pixel. */
  int      roughness; /**< How far the border wanders, 0 to 100. */
  uint32_t seed;      /**< Each seed gives another rough border. */
}
bordertiles_params_t;

/**
 * Make a sheet of border tiles.
 *
 * Every bitmap is \ref pixelfmt_rgba8888. Colours are mixed in proportion to
 * their alpha, so transparent pixels leave no fringe.
 *
 * \param[in] inner  Inner texture: one tile. It is square, with a side that
 *                   is a power of two from \ref bordertiles_MIN_SIDE to \ref
 *                   bordertiles_MAX_SIDE.
 * \param[in] outer  Outer texture, of the same size, or NULL for
 *                   transparent.
 * \param[in] params How to draw the border.
 * \param[in] sheet  Bitmap for the sheet, \ref bordertiles_COLUMNS by \ref
 *                   bordertiles_ROWS tiles in size.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps or parameters out of range.
 */
result_t bordertiles_make(const bitmap_t             *inner,
                          const bitmap_t             *outer,
                          const bordertiles_params_t *params,
                          bitmap_t                   *sheet);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_BORDERTILES_H */
