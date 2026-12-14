/* paint.h -- painting operations */

/**
 * \file paint.h
 *
 * Painting tools' marks, drawn onto any screen: strokes, brush stamps,
 * wobbly ink, pixel-perfect pencil, spray, rectangles, ellipses, paths and
 * flood fills.
 *
 * Drawing is hard-edged: each operation replaces pixels rather than blending
 * over them. Each takes screen pixel coordinates, draws within the screen's
 * clip box and returns the box of pixels it may have changed (x1/y1
 * exclusive), clipped to the clip box, empty (see box_is_empty) if none.
 *
 * The screen may be of any format screen_* draws to, \ref pixelfmt_y8
 * included, so the same tools edit images and 8bpp masks. Exceptions are
 * noted.
 */

#ifndef FRAMEBUF_PAINT_H
#define FRAMEBUF_PAINT_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

#include "base/result.h"
#include "framebuf/colour.h"
#include "framebuf/screen.h"
#include "geom/box.h"
#include "geom/point.h"
#include "utils/rng.h"

/* ----------------------------------------------------------------------- */

/**
 * Draw a round-ended line from a to b. a == b draws a dab.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] a      Start point.
 * \param[in] b      End point.
 * \param[in] width  Width in pixels; 1 is a single pixel wide.
 * \param[in] colour Colour to draw.
 * \return Box changed.
 */
box_t paint_stroke(screen_t *scr,
                   point_t   a,
                   point_t   b,
                   int       width,
                   colour_t  colour);

/** The shape a brush stamps along a stroke. */
typedef enum paint_nozzle
{
  paint_NOZZLE_ROUND,
  paint_NOZZLE_SQUARE,
  paint_NOZZLE_HBAR,      /**< flat chisel, wide */
  paint_NOZZLE_VBAR,      /**< flat chisel, tall */
  paint_NOZZLE_SLASH,     /**< calligraphy pen, rising to the right */
  paint_NOZZLE_BACKSLASH, /**< calligraphy pen, falling to the right */
  paint_NOZZLE_BRISTLES,  /**< every other pixel of a disc */
  paint_NOZZLE__COUNT
}
paint_nozzle_t;

/**
 * The paint a brush stroke draws on, carried from one segment to the next.
 * It holds `load` stamps' worth. Past half full the stroke runs dry: it
 * misses more pixels as the paint runs out, and an empty pot paints nothing.
 * `seed` fixes which pixels it misses, so overlapping stamps agree.
 */
typedef struct paint_pot
{
  uint32_t seed; /**< picks the pixels a drying stroke misses */
  int      load; /**< stamps a full pot paints; 0 never runs dry */
  int      left; /**< stamps left in the pot */
}
paint_pot_t;

/**
 * Stamp a nozzle at every pixel step from a to b. a == b stamps once.
 *
 * \param[in]     scr    Screen to draw upon.
 * \param[in]     a      Start point.
 * \param[in]     b      End point.
 * \param[in]     nozzle Shape to stamp.
 * \param[in]     size   Nozzle size in pixels across.
 * \param[in]     colour Colour to draw.
 * \param[in,out] pot    Paint to draw on, or NULL for endless paint.
 * \return Box changed.
 */
box_t paint_brush(screen_t      *scr,
                  point_t        a,
                  point_t        b,
                  paint_nozzle_t nozzle,
                  int            size,
                  colour_t       colour,
                  paint_pot_t   *pot);

/**
 * A wobbly stroke's progress, carried from one segment to the next so the
 * wobble runs on unbroken. Set `seed` to any value (a fresh one per stroke
 * for a fresh wobble) and `step` to 0 before the first segment.
 */
typedef struct paint_wobble
{
  uint32_t seed;
  int      step; /**< pixel steps drawn so far */
}
paint_wobble_t;

/**
 * Draw a stroke segment whose two edges wander in and out independently,
 * like an inked line drawn with a shaky hand.
 *
 * \param[in]     scr    Screen to draw upon.
 * \param[in]     a      Start point.
 * \param[in]     b      End point.
 * \param[in]     width  Width in pixels, roughly.
 * \param[in]     edge   How far the width swells and jitters, as a
 *                       percentage of the usual: 100 for the usual, 0 for
 *                       none.
 * \param[in]     wander How far the stroke drifts across its path, as a
 *                       percentage of the usual.
 * \param[in]     colour Colour to draw.
 * \param[in,out] wobble The stroke's progress.
 * \return Box changed.
 */
box_t paint_wobble(screen_t       *scr,
                   point_t         a,
                   point_t         b,
                   int             width,
                   int             edge,
                   int             wander,
                   colour_t        colour,
                   paint_wobble_t *wobble);

/**
 * A pencil stroke's last two pixels, carried from one segment to the next.
 * Set `n` to 0 before the first segment.
 */
typedef struct paint_trail
{
  int            n;     /**< pixels held in p, 0..2 */
  point_t        p[2];  /**< the pixel before last, then the last */
  pixelfmt_any_t under; /**< what p[n - 1] covered before */
}
paint_trail_t;

/**
 * Draw a pixel-perfect stroke segment one pixel wide. Where a step turns a
 * corner, leaving an L of three pixels, the corner pixel is put back as it
 * was, so diagonals stay one pixel thin. Corners are put back on screens of
 * 8bpp and over only.
 *
 * \param[in]     scr    Screen to draw upon.
 * \param[in]     a      Start point.
 * \param[in]     b      End point.
 * \param[in]     colour Colour to draw.
 * \param[in,out] trail  The stroke's last pixels.
 * \return Box changed.
 */
box_t paint_pencil(screen_t      *scr,
                   point_t        a,
                   point_t        b,
                   colour_t       colour,
                   paint_trail_t *trail);

/**
 * Scatter dots over a disc. Each call aims a dot at `density` percent of the
 * disc's pixels, so repeat it to build up.
 *
 * \param[in]     scr     Screen to draw upon.
 * \param[in]     p       Centre of the disc.
 * \param[in]     radius  Radius of the disc in pixels.
 * \param[in]     density Percentage of the disc's pixels to aim at.
 * \param[in]     colour  Colour to draw.
 * \param[in,out] rng     Random number state.
 * \return Box changed.
 */
box_t paint_spray(screen_t *scr,
                  point_t   p,
                  int       radius,
                  int       density,
                  colour_t  colour,
                  rng_t    *rng);

/**
 * Draw the rectangle with opposite corners a and b (both inclusive, any
 * order), filled or as an outline drawn inside it.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] a      One corner.
 * \param[in] b      The opposite corner.
 * \param[in] width  Outline thickness in pixels.
 * \param[in] fill   Non-zero to fill.
 * \param[in] colour Colour to draw.
 * \return Box changed.
 */
box_t paint_rect(screen_t *scr,
                 point_t   a,
                 point_t   b,
                 int       width,
                 int       fill,
                 colour_t  colour);

/**
 * Draw the ellipse filling the rectangle with opposite corners a and b, as
 * \ref paint_rect does.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] a      One corner.
 * \param[in] b      The opposite corner.
 * \param[in] width  Outline thickness in pixels.
 * \param[in] fill   Non-zero to fill.
 * \param[in] colour Colour to draw.
 * \return Box changed.
 */
box_t paint_ellipse(screen_t *scr,
                    point_t   a,
                    point_t   b,
                    int       width,
                    int       fill,
                    colour_t  colour);

/**
 * Draw the closed path through n points (the last joins back to the first):
 * filled by the even-odd rule, or as round-ended lines. Draws nothing if
 * there are no points or fewer than 3 to fill.
 *
 * \param[in]  scr    Screen to draw upon. Its `alloc` gives working memory.
 * \param[in]  pts    Points of the path.
 * \param[in]  n      Number of points.
 * \param[in]  width  Line width in pixels.
 * \param[in]  fill   Non-zero to fill.
 * \param[in]  colour Colour to draw.
 * \param[out] dirty  Box changed.
 * \return \ref result_OK on success, or \ref result_OOM, having drawn
 *         nothing.
 */
result_t paint_path(screen_t      *scr,
                    const point_t *pts,
                    int            n,
                    int            width,
                    int            fill,
                    colour_t       colour,
                    box_t         *dirty);

/**
 * Flood fill from p, 4-connected, over pixels exactly equal to the one at p.
 * Draws nothing if p is outside the clip box or already the fill colour.
 * Ignores the clip box otherwise, so clip with a whole-screen box. As \ref
 * bitmap_flood_fill, supports unpaletted 32bpp formats and \ref pixelfmt_y8
 * only.
 *
 * \param[in]  scr    Screen to draw upon. Its `alloc` gives working memory.
 * \param[in]  p      Pixel to start from.
 * \param[in]  colour Colour to fill with.
 * \param[out] dirty  Box changed.
 * \return As \ref bitmap_flood_fill.
 */
result_t paint_fill(screen_t *scr,
                    point_t   p,
                    colour_t  colour,
                    box_t    *dirty);

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_PAINT_H */
