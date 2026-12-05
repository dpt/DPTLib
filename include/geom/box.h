/* geom/box.h -- box type */

#ifndef GEOM_BOX_H
#define GEOM_BOX_H

#include <limits.h>

#include "geom/size.h"

#ifdef __cplusplus
extern "C"
{
#endif

#ifndef __riscos

/** A box inclusive of (x0,y0) and exclusive of (x1,y1). */
typedef struct box
{
  int x0, y0, x1, y1;
}
box_t;

#else

#include "oslib/os.h"
/* When on RISC OS, use OSLib's box type in preference. */
typedef os_box box_t;

#endif

/**
 * Initialises a box to an invalid state that will still produce a valid
 * result when intersected with.
 */
#define BOX_INIT { INT_MAX, INT_MAX, INT_MIN, INT_MIN }

/** Initialises a box from a position (x,y) and a size (w,h). */
#define BOX_POS_SIZE(x, y, w, h) { (x), (y), (x) + (w), (y) + (h) }

/**
 * Returns the size of the box "b".
 *
 * \param[in] b The box to measure.
 * \return The box's width and height.
 */
size2d_t box_size(const box_t *b);

/**
 * Reset the box to an invalid state.
 *
 * This sets x0,y0 to INT_MAX and the x1,y1 to INT_MIN. This is an invalid
 * box but will still produce a valid result when intersected with.
 *
 * \param[in] b The box to reset.
 */
void box_reset(box_t *b);

/**
 * Affirms if box "outer" entirely contains box "inner".
 *
 * \param[in] inner The inner box.
 * \param[in] outer The outer box.
 * \return Non-zero if the box is contained.
 */
int box_contains_box(const box_t *inner, const box_t *outer);

/**
 * Affirms if the box "b" entirely contains the point (x,y).
 *
 * \param[in] b The box to test.
 * \param[in] x The x coordinate of the point to test.
 * \param[in] y The y coordinate of the point to test.
 * \return Non-zero if the point is contained.
 */
int box_contains_point(const box_t *b, int x, int y);

/**
 * Affirms if the box "a" intersects with box "b".
 *
 * \param[in] a The first box.
 * \param[in] b The second box.
 * \return Non-zero if the boxes intersect.
 */
int box_intersects(const box_t *a, const box_t *b);

/**
 * Populates the box "c" with the intersection of boxes "a" and "b".
 *
 * \param[in]  a The first box.
 * \param[in]  b The second box.
 * \param[out] c The output intersected box.
 * \return Non-zero if the result is invalid.
 */
int box_intersection(const box_t *a, const box_t *b, box_t *c);

/**
 * Populates the box "clipped" with the sizes of the edges discarded when
 * clipping box "b" against "a".
 *
 * \param[in]  a       The first box.
 * \param[in]  b       The second box.
 * \param[out] clipped Not really a box, but one scalar per edge. Values are
 *                     positive where "b" extends outside of "a", zero
 *                     otherwise.
 */
void box_clipped(const box_t *a, const box_t *b, box_t *clipped);

/**
 * Populates the box "c" with the union of boxes "a" and "b".
 *
 * \param[in]  a The first box.
 * \param[in]  b The second box.
 * \param[out] c The output unioned box.
 */
void box_union(const box_t *a, const box_t *b, box_t *c);

/**
 * Splits box "a" minus box "b" into non-overlapping bands: full-width bands
 * above and below "b", then bands to its left and right spanning only the
 * overlap's height.
 *
 * \param[in]  a   The box to cut from.
 * \param[in]  b   The box to remove.
 * \param[out] out Up to four surviving bands, in the order above, below,
 *                 left, right. "a" itself if the boxes do not overlap.
 * \return The number of bands written to "out", 0 if "b" covers "a".
 */
int box_subtract(const box_t *a, const box_t *b, box_t out[4]);

/**
 * Adds a box to a bounded list of boxes, such as a list of dirty regions.
 *
 * Entries the new box covers, or with which it shares a complete edge, are
 * folded into it first, so the list never holds overlapping duplicates. An
 * empty box, or one an entry already covers, leaves the list unchanged.
 *
 * \param[in,out] list The list of boxes, with room for "max" entries.
 * \param[in,out] n    The number of entries in use.
 * \param[in]     max  The capacity of the list.
 * \param[in]     box  The box to add.
 * \return Non-zero if the list was full and two boxes were unioned (the pair
 *         adding the least area), which then over-approximates the area.
 */
int box_list_add(box_t *list, int *n, int max, const box_t *box);

/**
 * Affirms if the specified box is empty.
 *
 * \param[in] b The box to test.
 * \return Non-zero if the box is empty.
 */
int box_is_empty(const box_t *b);

/**
 * Affirms if the specified boxes are the same.
 *
 * \param[in] a The first box.
 * \param[in] b The second box.
 * \return Non-zero if every coordinate matches.
 */
int box_equal(const box_t *a, const box_t *b);

/**
 * Scales the box by log2scale.
 *
 * \param[in] b The box to grow.
 * \param[in] log2scale Log2 scale factor.
 */
void box_scalelog2(box_t *b, int log2scale);

/**
 * Grows the box outwards by "change".
 *
 * \param[in] b The box to grow.
 */
void box_grow(box_t *b, int change);

/**
 * Populates "result" with a copy of "b" grown outwards by "change".
 *
 * \param[in]  b      The source box.
 * \param[in]  change Amount to grow (negative to shrink).
 * \return The resulting box.
 */
box_t box_grown(const box_t *b, int change);

/**
 * Rounds a box's coordinates so that they're a multiple of log2 x,y.
 *
 * x0 and y0 are rounded down. x1 and y1 are rounded up.
 *
 * \param[in] b The box to round.
 */
void box_round(box_t *b, int log2x, int log2y);

/**
 * Rounds a box's coordinates so that they're a multiple of 4.
 *
 * x0 and y0 are rounded down. x1 and y1 are rounded up.
 *
 * \param[in] b The box to round.
 */
void box_round4(box_t *b);

/**
 * Affirms if the box "b" is at least (w,h) in size.
 *
 * \param[in] b The box to test.
 * \param[in] w The width to test.
 * \param[in] h The height to test.
 * \return Non-zero if the box could hold the specified size.
 */
int box_could_hold(const box_t *b, int w, int h);

/**
 * Translates box "b" by (x,y) producing new box "t".
 *
 * \param[in]  b The box to translate.
 * \param[in]  x The amount to translate by horizontally.
 * \param[in]  y The amount to translate by vertically.
 * \param[out] t The new box.
 */
void box_translated(const box_t *b, int x, int y, box_t *t);

/**
 * Make the box num/den of the way from box "a" to box "b", each edge moved
 * on its own. Each edge rounds toward its edge in "a".
 *
 * \param[in]  a   The box at 0.
 * \param[in]  b   The box at 1.
 * \param[in]  num How far along, 0 to den.
 * \param[in]  den The steps from "a" to "b" (> 0).
 * \param[out] out The new box.
 */
void box_lerp(const box_t *a, const box_t *b, int num, int den, box_t *out);

/**
 * Extend box "b" to include the point.
 *
 * \param[in] b The box to extend.
 * \param[in] x The x coordinate of the point to include.
 * \param[in] y The y coordinate of the point to include.
 */
void box_extend(box_t *b, int x, int y);

/**
 * Extend box "b" to include any number of (x,y) points.
 *
 * \param[in] b       The box to extend.
 * \param[in] npoints Number of points supplied.
 * \param[in] varargs Ints (x,y) for every point.
 */
void box_extend_n(box_t *b, int npoints, ...);

#ifdef __cplusplus
}
#endif

#endif /* GEOM_BOX_H */
