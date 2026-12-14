/* geom/region.h -- sparse sets of integer pixels held as per-row runs */

#ifndef GEOM_REGION_H
#define GEOM_REGION_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "base/result.h"

#include "geom/box.h"
#include "geom/orient.h"
#include "geom/point.h"
#include "geom/size.h"
#include "utils/alloc.h"

/**
 * \file region.h
 *
 * A region is a set of pixels, stored as sorted, disjoint, non-touching
 * horizontal runs [x0,x1) on each scanline. Storage and most operations cost
 * in proportion to the number of runs, not the area, so a large rectangle or
 * a smooth lasso is cheap.
 *
 * An empty region is represented by NULL, and every function here accepts
 * NULL as an empty region.
 *
 * Every function that makes a region takes an allocator, or NULL for the
 * default. The new region keeps it, and region_destroy() frees through it.
 */

/** An opaque region. */
typedef struct region region_t;

/**
 * Creates a region from a box (x1,y1 exclusive).
 *
 * \param[in]  alloc Allocator for the region, or NULL.
 * \param[in]  box   The box to fill.
 * \param[out] out   The new region, or NULL if the box is empty.
 * \return result_OK or result_OOM.
 */
result_t region_from_box(const alloc_t *alloc,
                         const box_t   *box,
                         region_t     **out);

/**
 * Creates a region from the area enclosed by a closed polygon, using the
 * even-odd rule. Pixels on the left and right crossings are included.
 *
 * The cost is O(edges log edges + runs), not O(edges * height).
 *
 * \param[in]  alloc Allocator for the region and working memory, or NULL.
 * \param[in]  pts   The polygon's vertices (the last joins the first).
 * \param[in]  n     The number of vertices.
 * \param[in]  clip  Pixels outside this box (x1,y1 exclusive) are dropped.
 * \param[out] out   The new region, or NULL if no pixels are enclosed.
 * \return result_OK or result_OOM.
 */
result_t region_from_polygon(const alloc_t *alloc,
                             const point_t *pts,
                             int            n,
                             const box_t   *clip,
                             region_t     **out);

/**
 * Decides whether a pixel may join a flood. Called with the `opaque` given
 * to `region_from_flood`; may be called more than once per pixel.
 *
 * \param[in] opaque Caller's data.
 * \param[in] x      Pixel X coordinate.
 * \param[in] y      Pixel Y coordinate.
 * \return Non-zero if the pixel may join.
 */
typedef int (region_inside_fn_t)(void *opaque, int x, int y);

/**
 * Creates the region of pixels 4-connected to a seed through pixels that
 * `inside` accepts: the area a flood fill would cover, as a selection, so
 * nothing is drawn. Suits a paint program's magic wand, with `inside`
 * comparing colours against the seed's.
 *
 * Uses one byte of scratch per pixel of `within` while running.
 *
 * \param[in]  alloc  Allocator for the region and scratch, or NULL.
 * \param[in]  seed   The pixel to start from.
 * \param[in]  within The box (x1,y1 exclusive) the flood may not leave.
 * \param[in]  inside Decides which pixels join.
 * \param[in]  opaque Passed to `inside`.
 * \param[out] out    The new region, or NULL if the seed lies outside
 *                    `within` or `inside` rejects it.
 * \return result_OK or result_OOM.
 */
result_t region_from_flood(const alloc_t      *alloc,
                           point_t             seed,
                           const box_t        *within,
                           region_inside_fn_t *inside,
                           void               *opaque,
                           region_t          **out);

/**
 * Creates the region of the bytes in a block of one-byte-per-pixel values
 * (an 8bpp mask, say) that are at least `threshold`.
 *
 * \param[in]  alloc     Allocator for the region and working memory, or
 *                       NULL.
 * \param[in]  base      The first row's bytes.
 * \param[in]  rowbytes  Bytes from one row to the next.
 * \param[in]  size      Width and height in pixels.
 * \param[in]  threshold The least value a pixel in the region has.
 * \param[out] out       The new region, or NULL if no pixel reaches
 *                       `threshold`.
 * \return result_OK or result_OOM.
 */
result_t region_from_threshold(const alloc_t       *alloc,
                               const unsigned char *base,
                               int                  rowbytes,
                               size2d_t             size,
                               int                  threshold,
                               region_t           **out);

/**
 * Creates the complement of a region within a box: the pixels of the box
 * which are not in the region.
 *
 * \param[in]  alloc  Allocator for the new region, or NULL.
 * \param[in]  region The region to invert (may be NULL).
 * \param[in]  within The box to invert within (x1,y1 exclusive).
 * \param[out] out    The new region, or NULL if it is empty.
 * \return result_OK or result_OOM.
 */
result_t region_invert(const alloc_t  *alloc,
                       const region_t *region,
                       const box_t    *within,
                       region_t      **out);

/**
 * Creates the union of two regions: the pixels in either.
 *
 * \param[in]  alloc Allocator for the new region, or NULL.
 * \param[in]  a     A region (may be NULL).
 * \param[in]  b     Another region (may be NULL).
 * \param[out] out   The new region, or NULL if it is empty.
 * \return result_OK or result_OOM.
 */
result_t region_union(const alloc_t  *alloc,
                      const region_t *a,
                      const region_t *b,
                      region_t      **out);

/**
 * Creates the difference of two regions: the pixels of `a` not in `b`.
 *
 * \param[in]  alloc Allocator for the new region, or NULL.
 * \param[in]  a     The region to take from (may be NULL).
 * \param[in]  b     The region to take away (may be NULL).
 * \param[out] out   The new region, or NULL if it is empty.
 * \return result_OK or result_OOM.
 */
result_t region_subtract(const alloc_t  *alloc,
                         const region_t *a,
                         const region_t *b,
                         region_t      **out);

/**
 * Creates a copy of a region shifted by (dx,dy) and clipped to a box.
 *
 * \param[in]  alloc  Allocator for the new region, or NULL.
 * \param[in]  region The region to shift (may be NULL).
 * \param[in]  dx     The horizontal shift.
 * \param[in]  dy     The vertical shift.
 * \param[in]  clip   Pixels outside this box (x1,y1 exclusive) are dropped.
 * \param[out] out    The new region, or NULL if it is empty.
 * \return result_OK or result_OOM.
 */
result_t region_translate(const alloc_t  *alloc,
                          const region_t *region,
                          int             dx,
                          int             dy,
                          const box_t    *clip,
                          region_t      **out);

/**
 * Creates a copy of a region flipped or turned within a (0,0)-based area, as
 * `bitmap_orient` turns a bitmap of that size. Pixels outside the area are
 * dropped.
 *
 * \param[in]  alloc  Allocator for the new region, or NULL.
 * \param[in]  region The region to turn (may be NULL).
 * \param[in]  orient Flip or turn.
 * \param[in]  area   Size of the area before.
 * \param[out] out    The new region, or NULL if it is empty.
 * \return result_OK, result_BAD_ARG for an unknown `orient`, or result_OOM.
 */
result_t region_orient(const alloc_t  *alloc,
                       const region_t *region,
                       orient_t        orient,
                       size2d_t        area,
                       region_t      **out);

/** Frees a region through the allocator it was made with. */
void region_destroy(region_t *region);

/**
 * Returns the box (x1,y1 exclusive) enclosing the region, or an empty box if
 * the region is empty.
 */
box_t region_bounds(const region_t *region);

/** Returns non-zero if the pixel (x,y) is in the region. */
int region_contains(const region_t *region, int x, int y);

/**
 * Returns the runs on scanline y, as pairs x0,x1 (x1 exclusive) in ascending
 * order.
 *
 * \param[in]  region The region.
 * \param[in]  y      The scanline.
 * \param[out] runs   The pairs of values. Valid until the region is
 *                    destroyed.
 * \return The number of runs (0 if none).
 */
int region_row(const region_t *region, int y, const int **runs);

/**
 * Returns the pixels of the region that have a 4-neighbour outside it, as
 * single-row boxes (x1,y1 exclusive).
 *
 * The cost is O(boundary). A pixel may be reported more than once.
 *
 * \param[in]  alloc  Allocator for the array, or NULL. Free the array with
 *                    the same allocator.
 * \param[in]  region The region.
 * \param[out] spans  An array of boxes (NULL if none).
 * \param[out] n      The number of boxes.
 * \return result_OK or result_OOM.
 */
result_t region_outline(const alloc_t  *alloc,
                        const region_t *region,
                        box_t         **spans,
                        int            *n);

#ifdef __cplusplus
}
#endif

#endif /* GEOM_REGION_H */
