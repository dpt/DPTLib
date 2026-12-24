/* framebuf/screen.h -- screen type */

#ifndef FRAMEBUF_SCREEN_H
#define FRAMEBUF_SCREEN_H

#include "framebuf/bitmap.h"
#include "framebuf/pattern.h"
#include "geom/box.h"
#include "geom/point.h"
#include "utils/fxp.h"

// TODO: Define screen origin etc.

/**
 * A screen.
 *
 * Drawing calls which need working memory take it from `alloc`. NULL means
 * \ref alloc_default. The init calls set it to NULL; set it after them to
 * use another allocator.
 */
typedef struct screen
{
  bitmap_ALL_MEMBERS
  box_t          clip;  /* rectangular clip region, specified in pixels */
  const alloc_t *alloc; /* allocator for working memory, or NULL */
}
screen_t;

/**
 * Initialize a previously allocated screen structure.
 *
 * A screen is a view onto memory the caller owns: unlike bitmap_init it
 * neither copies the palette nor takes ownership of anything, so there is no
 * matching destroy call. The palette and base must outlive the screen.
 * `alloc` is set to NULL.
 *
 * \param[in] scr       Screen to initialize.
 * \param[in] size      Width and height of the screen in pixels.
 * \param[in] fmt       Pixel format of the screen.
 * \param[in] rowbytes  Number of bytes per row of the screen.
 * \param[in] palette   Palette of the screen, or NULL. Borrowed.
 * \param[in] base      Base address of the screen.
 */
void screen_init(screen_t  *scr,
                 size2d_t   size,
                 pixelfmt_t fmt,
                 int        rowbytes,
                 colour_t  *palette,
                 void      *base);

/**
 * Initialize a previously allocated screen structure, for drawing to an
 * existing bitmap. `alloc` is set to NULL.
 *
 * \param[in] scr Screen to initialize.
 * \param[in] bm  Bitmap to draw to.
 */
void screen_for_bitmap(screen_t *scr, const bitmap_t *bm);

/**
 * Read the clipping box of a screen.
 *
 * \param[in]  scr  Screen to read clipping box of.
 * \param[out] clip Clipping box.
 * \return True if clipping box is valid, false otherwise.
 */
int screen_get_clip(const screen_t *scr, box_t *clip);

/**
 * Draws a single pixel.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of pixel to draw.
 * \param[in] y       Y coordinate of pixel to draw.
 * \param[in] colour  Colour of pixel.
 */
void screen_set_pixel(screen_t *scr, int x, int y, colour_t colour);

/**
 * Resolves a colour to a pixel value in the screen's format. For paletted
 * screens this searches the palette, so callers plotting many pixels of few
 * colours should resolve each colour once and use screen_set_pixel_value.
 *
 * \param[in] scr     Screen whose format and palette to use.
 * \param[in] colour  Colour to resolve.
 *
 * \return Pixel value.
 */
pixelfmt_any_t screen_colour_to_pixel(const screen_t *scr, colour_t colour);

/**
 * Draws a single pixel using a pixel value already in the screen's format.
 *
 * \param[in] scr  Screen to draw upon.
 * \param[in] x    X coordinate of pixel to draw.
 * \param[in] y    Y coordinate of pixel to draw.
 * \param[in] pxl  Pixel value, e.g. from screen_colour_to_pixel.
 */
void screen_set_pixel_value(screen_t *scr, int x, int y, pixelfmt_any_t pxl);

/**
 * Draws a solid rectangle.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Width and height of rectangle.
 * \param[in] colour  Colour of rectangle.
 */
void screen_fill_rect(screen_t *scr,
                      int       x,
                      int       y,
                      size2d_t  size,
                      colour_t  colour);

/**
 * Draws a solid rectangle using a pixel value already in the screen's
 * format.
 *
 * \param[in] scr   Screen to draw upon.
 * \param[in] x     X coordinate of leftmost point of rectangle.
 * \param[in] y     Y coordinate of topmost point of rectangle.
 * \param[in] size  Width and height of rectangle.
 * \param[in] pxl   Pixel value, e.g. from screen_colour_to_pixel.
 */
void screen_fill_rect_value(screen_t      *scr,
                            int            x,
                            int            y,
                            size2d_t       size,
                            pixelfmt_any_t pxl);

/**
 * Fills several solid rectangles in one call, all in the same colour.
 *
 * Equivalent to calling `screen_fill_rect` once per box. A non-positive
 * `nboxes` draws nothing. Each box is inclusive-exclusive and clipped
 * independently to the screen's clip region.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] boxes   Array of boxes to fill.
 * \param[in] nboxes  Number of boxes in `boxes`.
 * \param[in] colour  Colour of the rectangles.
 */
void screen_fill_rects(screen_t    *scr,
                       const box_t *boxes,
                       int          nboxes,
                       colour_t     colour);

/**
 * Special case of `screen_fill_rect`.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Size of rectangle.
 * \param[in] colour  Colour of rectangle.
 */
void screen_fill_square(screen_t *scr,
                        int       x,
                        int       y,
                        int       size,
                        colour_t  colour);

/**
 * Fills a horizontal run of `w` pixels starting at (`x`, `y`).
 *
 * A non-positive `w` draws nothing. Clipped to the screen's clip region.
 * This is the per-row primitive `screen_fill_rect` and `screen_draw_circle`
 * build on.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of the leftmost pixel of the run.
 * \param[in] y       Y coordinate of the run.
 * \param[in] w       Length of the run in pixels.
 * \param[in] colour  Colour of the run.
 */
void screen_fill_hline(screen_t *scr, int x, int y, int w, colour_t colour);

/**
 * Fills every pixel of a region.
 *
 * Pixels are written, not blended. Clipped to the screen's clip region.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] region  Region to fill, or NULL for none.
 * \param[in] colour  Colour of the fill.
 */
void screen_fill_region(screen_t       *scr,
                        const region_t *region,
                        colour_t        colour);

/**
 * Fills a box with a repeating 8x8 pattern.
 *
 * A plain pattern paints every pixel in the box, set bits taking
 * `pattern->fg` and clear bits `pattern->bg`. A stencil pattern (one with
 * `pattern_FLAG_STENCIL`) paints only the set-bit pixels. The tile is phased
 * against `pattern->origin`: the absolute screen coordinate where the tile's
 * top-left bit lands, whatever the box. Setting it to the screen position of
 * the caller's content origin (e.g. window bounds minus scroll) keeps
 * partial redraws in phase and the pattern locked to content, rather than
 * crawling.
 *
 * Clipped to the screen's clip region.
 *
 * \param[in] scr       Screen to draw upon.
 * \param[in] box       Box to fill, inclusive-exclusive.
 * \param[in] pattern   Pattern to fill with.
 */
void screen_fill_pattern(screen_t        *scr,
                         const box_t     *box,
                         const pattern_t *pattern);

/**
 * Fills a box with a checkerboard of `size` by `size` pixel squares in two
 * colours, e.g. to show through transparent pixels drawn over it.
 *
 * The squares are phased against `origin`: the absolute screen coordinate
 * where the top-left corner of an `even` square lands, whatever the box.
 * Setting it to the screen position of the caller's content origin keeps
 * partial redraws in phase and the squares locked to content. Unlike
 * `screen_fill_pattern` the square size is not limited to the 8x8 tile.
 *
 * Clipped to the screen's clip region. A non-positive `size` draws nothing.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] box     Box to fill, inclusive-exclusive.
 * \param[in] origin  Screen coordinate of an `even` square's top-left.
 * \param[in] size    Width and height of each square, in pixels.
 * \param[in] even    Colour of the square at `origin` and those an even
 *                    number of squares away.
 * \param[in] odd     Colour of the other squares.
 */
void screen_fill_checks(screen_t    *scr,
                        const box_t *box,
                        point_t      origin,
                        int          size,
                        colour_t     even,
                        colour_t     odd);

/**
 * Fill a box with a linear gradient, alpha included, from `c0` at `a` to
 * `c1` at `b`. Pixels beyond either end take that end's colour. The gradient
 * is quantised to 256 steps.
 *
 * Pixels are written, not blended. Clipped to the screen's clip region.
 * Draws nothing if `a` equals `b`.
 *
 * \param[in] scr Screen to draw upon.
 * \param[in] box Box to fill, inclusive-exclusive.
 * \param[in] a   Screen coordinate where the gradient is `c0`.
 * \param[in] b   Screen coordinate where the gradient is `c1`.
 * \param[in] c0  Colour at `a`.
 * \param[in] c1  Colour at `b`.
 */
void screen_fill_linear_gradient(screen_t    *scr,
                                 const box_t *box,
                                 point_t      a,
                                 point_t      b,
                                 colour_t     c0,
                                 colour_t     c1);

/**
 * As `screen_fill_linear_gradient`, but the gradient's 256 steps take their
 * colours from `ramp`, from `ramp[0]` at `a` to `ramp[255]` at `b`, so it
 * may run through any number of colours. `colour_ramp` builds such a table
 * from stops.
 *
 * \param[in] scr  Screen to draw upon.
 * \param[in] box  Box to fill, inclusive-exclusive.
 * \param[in] a    Screen coordinate where the gradient is `ramp[0]`.
 * \param[in] b    Screen coordinate where the gradient is `ramp[255]`.
 * \param[in] ramp 256 colours, one per step.
 */
void screen_fill_linear_gradient_ramp(screen_t       *scr,
                                      const box_t    *box,
                                      point_t         a,
                                      point_t         b,
                                      const colour_t *ramp);

/**
 * Fill a box with a radial gradient, alpha included, centred on `a`: from
 * `ramp[0]` at `a` out to `ramp[255]` at the circle through `b`. Pixels
 * beyond the circle take `ramp[255]`. The gradient is quantised to 256
 * steps.
 *
 * Pixels are written, not blended. Clipped to the screen's clip region.
 * Draws nothing if `a` equals `b`.
 *
 * \param[in] scr  Screen to draw upon.
 * \param[in] box  Box to fill, inclusive-exclusive.
 * \param[in] a    Screen coordinate of the centre, where it is `ramp[0]`.
 * \param[in] b    Screen coordinate on the edge, where it is `ramp[255]`.
 * \param[in] ramp 256 colours, one per step.
 */
void screen_fill_radial_gradient_ramp(screen_t       *scr,
                                      const box_t    *box,
                                      point_t         a,
                                      point_t         b,
                                      const colour_t *ramp);

/** Gradient shapes for `screen_fill_gradient_ramp`. Each runs from `a` to
 *  `b`, measuring along the line from `a` to `b` and across it. */
typedef enum
{
  screen_GRADIENT_LINEAR,    /**< Bands across the line, as
                              *   `screen_fill_linear_gradient_ramp`. */
  screen_GRADIENT_RADIAL,    /**< Circles about `a`, as
                              *   `screen_fill_radial_gradient_ramp`. */
  screen_GRADIENT_CONIC,     /**< A sweep once round `a`, starting towards
                              *   `b`, as CSS's conic-gradient. */
  screen_GRADIENT_SQUARE,    /**< Squares about `a`, an edge's middle at
                              *   `b`. A diagonal `a` to `b` gives
                              *   diamonds. */
  screen_GRADIENT__COUNT
}
screen_gradient_t;

/**
 * Fill a box with a gradient of the given shape, alpha included, through
 * `ramp`'s 256 colours: `ramp[0]` at `a`, `ramp[255]` at `b` and beyond.
 *
 * Pixels are written, not blended. Clipped to the screen's clip region.
 * Draws nothing if `a` equals `b`.
 *
 * \param[in] scr   Screen to draw upon.
 * \param[in] box   Box to fill, inclusive-exclusive.
 * \param[in] a     Screen coordinate where the gradient is `ramp[0]`.
 * \param[in] b     Screen coordinate where the gradient is `ramp[255]`.
 * \param[in] shape The gradient's shape.
 * \param[in] ramp  256 colours, one per step.
 */
void screen_fill_gradient_ramp(screen_t         *scr,
                               const box_t      *box,
                               point_t           a,
                               point_t           b,
                               screen_gradient_t shape,
                               const colour_t   *ramp);

/**
 * Copies a bitmap onto the screen, alpha-blending it against the screen
 * where the bitmap has an alpha channel. On paletted screens, which have no
 * linear channel bits to blend, this falls back to alpha-tested transparency
 * instead (drawn at full strength, or not at all).
 *
 * The bitmap is clipped to the screen's clip region. No scaling is
 * performed.
 *
 * \param[in] scr  Screen to draw upon.
 * \param[in] x    X coordinate of leftmost point to draw bitmap at.
 * \param[in] y    Y coordinate of topmost point to draw bitmap at.
 * \param[in] src  Bitmap to copy.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED if the
 *         screen's pixel format has no blit path.
 */
result_t screen_copy_bitmap(screen_t       *scr,
                            int             x,
                            int             y,
                            const bitmap_t *src);

/** Dithering methods for `screen_copy_bitmap_dithered`. Both are ordered
 *  (threshold-map) dithers: each pixel's offset depends only on its
 *  position, so redrawing any sub-rectangle reproduces the same pixels. */
typedef enum
{
  screen_DITHER_NEAREST,   /**< Nearest palette entry; same as
                            *   `screen_copy_bitmap`. */
  screen_DITHER_BAYER,     /**< 8x8 Bayer matrix: cheap, regular
                            *   cross-hatch texture. */
  screen_DITHER_BLUE_NOISE /**< 64x64 blue-noise map: same cost, fine
                            *   grain with no visible repeat pattern. */
}
screen_dither_t;

/**
 * As `screen_copy_bitmap`, but on a paletted screen the source colour is
 * dithered per pixel by \p method before the nearest-palette-entry lookup,
 * so a smooth gradient stipples between the available entries instead of
 * banding at each quantisation step. A source colour that is exactly the
 * palette entry it maps to is not dithered. The dither is phased to the
 * source bitmap's top-left, so it stays fixed to the image as it moves.
 *
 * A 16bpp (rgb565 or rgbx5551) screen is dithered the same way, so a
 * gradient stipples between the channel steps instead of banding. A colour
 * the screen can show exactly stays that colour.
 *
 * On a 32bpp screen, and for an RLE-compressed source, this is identical to
 * `screen_copy_bitmap` (a deep screen has no banding to break up; an RLE
 * source is already quantised UI art). Alpha handling, clipping and the lack
 * of scaling are all as `screen_copy_bitmap`.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] x      X coordinate of leftmost point to draw bitmap at.
 * \param[in] y      Y coordinate of topmost point to draw bitmap at.
 * \param[in] src    Bitmap to copy.
 * \param[in] method Dithering method.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED if the
 *         screen's pixel format has no blit path.
 */
result_t screen_copy_bitmap_dithered(screen_t       *scr,
                                     int             x,
                                     int             y,
                                     const bitmap_t *src,
                                     screen_dither_t method);

/**
 * As `screen_copy_bitmap`, but each source pixel's colour is first mixed
 * `amount` 256ths of the way toward `colour`, e.g. to shade the image of a
 * disabled control. Source alpha is kept as stored, so transparent pixels
 * leave the screen untouched. Paletted and 16bpp screens are dithered as by
 * `screen_copy_bitmap_dithered` with \ref screen_DITHER_BLUE_NOISE, so a
 * mixed colour between entries stipples rather than snapping. Raw and RLE
 * sources are both accepted.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] x      X coordinate of leftmost point to draw bitmap at.
 * \param[in] y      Y coordinate of topmost point to draw bitmap at.
 * \param[in] src    Bitmap to copy.
 * \param[in] colour Colour to fade toward; its alpha is ignored.
 * \param[in] amount Fade, 0 (none: as `screen_copy_bitmap`) to 256 (all
 *                   `colour`). Clamped to that range.
 * \return \ref result_OK on success, \ref result_OOM if the faded copy could
 *         not be allocated, \ref result_NOT_SUPPORTED if the source or
 *         screen pixel format has no blit path.
 */
result_t screen_copy_bitmap_faded(screen_t       *scr,
                                  int             x,
                                  int             y,
                                  const bitmap_t *src,
                                  colour_t        colour,
                                  int             amount);

/** Flags for `screen_copy_ninepatch`. */
enum
{
  screen_NINEPATCH_NO_CENTRE = 1u << 0, /**< Leave the interior untouched. */
  screen_NINEPATCH_17        = 1u << 1  /**< The source is a 17-patch. */
};

/**
 * Copies a "9-patch" onto the screen: a resizable frame built from a source
 * image that is a 3x3 grid of equal cells. The source width and height must
 * each be a positive multiple of 3; the cell size is a third of each. Given
 * a destination box, the four corner cells are drawn at their natural size
 * in the destination corners, the four edge cells are tiled along the
 * destination edges, and the centre cell is tiled across the interior.
 *
 * With \ref screen_NINEPATCH_17 the source is a "17-patch": a 5x5 grid of
 * equal cells, whose width and height must each be a positive multiple of 5.
 * The corner cells are drawn as before. The middle cell of each edge is
 * drawn once, centred along that destination edge. The cells between the
 * corners and the middles are tiled to fill the gaps, starting from the
 * corners. The inner 3x3 cells are one large tile, tiled across the
 * interior. If an edge is shorter than three cells its middle cell is
 * clipped equally at both ends.
 *
 * If the destination is narrower or shorter than two cells the opposing
 * corners overlap and each is clipped to its own half; the edges and centre
 * are then omitted. Drawing is clipped to both the destination box and the
 * screen's clip region, which is restored on return. Cells are blended
 * exactly as `screen_copy_bitmap` does. No scaling is performed.
 *
 * \param[in] scr   Screen to draw upon.
 * \param[in] dst   Destination box to fill with the frame.
 * \param[in] src   Source image, a 3x3 or 5x5 grid of cells.
 * \param[in] flags Bitwise OR of `screen_NINEPATCH_*`, or 0. Pass
 *                  `screen_NINEPATCH_NO_CENTRE` to draw only the border and
 *                  leave the interior untouched.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED if the
 *         screen's pixel format has no blit path.
 */
result_t screen_copy_ninepatch(screen_t       *scr,
                               const box_t    *dst,
                               const bitmap_t *src,
                               unsigned int    flags);

/**
 * Fills a destination rectangle with repeated copies of a bitmap. The copies
 * abut with no gap, in a grid in which one tile has its top-left at \p
 * origin. \p origin need not lie inside \p dst, or even on the screen: the
 * grid extends infinitely in every direction, so moving \p origin scrolls
 * the pattern. Tiles are blended exactly as `screen_copy_bitmap` does.
 *
 * Drawing is clipped to both \p dst and the screen's clip region, which is
 * restored on return. No scaling is performed.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] dst    Rectangle to fill.
 * \param[in] src    Bitmap to repeat.
 * \param[in] origin Screen position of the top-left of one tile.
 * \return \ref result_OK on success, \ref result_BAD_ARG if \p src has no
 *         area, or \ref result_NOT_SUPPORTED if the screen's pixel format
 *         has no blit path.
 */
result_t screen_copy_bitmap_tiled(screen_t       *scr,
                                  const box_t    *dst,
                                  const bitmap_t *src,
                                  point_t         origin);

/**
 * As `screen_copy_bitmap_tiled`, but each tile is drawn as by
 * `screen_copy_bitmap_dithered`. The dither is phased to each tile's
 * top-left, so every tile dithers alike and the pattern stays fixed to the
 * image as \p origin moves.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] dst    Rectangle to fill.
 * \param[in] src    Bitmap to repeat.
 * \param[in] origin Screen position of the top-left of one tile.
 * \param[in] method Dithering method.
 * \return \ref result_OK on success, \ref result_BAD_ARG if \p src has no
 *         area, or \ref result_NOT_SUPPORTED if the screen's pixel format
 *         has no blit path.
 */
result_t screen_copy_bitmap_tiled_dithered(screen_t       *scr,
                                           const box_t    *dst,
                                           const bitmap_t *src,
                                           point_t         origin,
                                           screen_dither_t method);

/** Scale factors for `screen_copy_bitmap_scaled`: each axis of the output
 *  is the input's size times mul, divided by div (as RISC OS sprite scale
 *  factors). All four must be positive. */
typedef struct screen_scale
{
  int xmul; /**< X multiplier. */
  int ymul; /**< Y multiplier. */
  int xdiv; /**< X divisor. */
  int ydiv; /**< Y divisor. */
}
screen_scale_t;

/**
 * Return the size `screen_copy_bitmap_scaled` draws a bitmap at, rounded up
 * to whole pixels. Each side stops at INT_MAX.
 *
 * \param[in] size  Bitmap's size.
 * \param[in] scale Scale factors.
 * \return Scaled size.
 */
size2d_t screen_scaled_size(size2d_t size, const screen_scale_t *scale);

/**
 * Map a source pixel to the first destination offset, on one axis, at which
 * `screen_copy_bitmap_scaled` draws it or a later pixel: `c * mul / div`
 * rounded up. Shrinking can skip pixels, so \p c itself may not be drawn.
 *
 * \param[in] c   Source pixel. Can be negative.
 * \param[in] mul Axis's multiplier, positive.
 * \param[in] div Axis's divisor, positive.
 * \return Destination offset from the scaled image's top-left.
 */
int screen_scale_to_dst(int c, int mul, int div);

/**
 * Map a destination offset, on one axis, to the source pixel which
 * `screen_copy_bitmap_scaled` draws there: `d * div / mul` rounded down.
 *
 * \param[in] d   Destination offset from the scaled image's top-left. Can be
 *                negative.
 * \param[in] mul Axis's multiplier, positive.
 * \param[in] div Axis's divisor, positive.
 * \return Source pixel.
 */
int screen_scale_to_src(int d, int mul, int div);

/**
 * Find the destination span that stands for a source pixel, on one axis.
 * Enlarged, it is the block of offsets that show the pixel. Shrunk, it is
 * always one offset wide, even for a pixel which the scaling skips, so that
 * single-pixel features laid over the image stay visible.
 *
 * \param[in]  c   Source pixel. Can be negative.
 * \param[in]  mul Axis's multiplier, positive.
 * \param[in]  div Axis's divisor, positive.
 * \param[out] d0  First destination offset.
 * \param[out] d1  Last destination offset, exclusive.
 */
void screen_scale_span(int c, int mul, int div, int *d0, int *d1);

/**
 * Return the destination offset at the centre of a source pixel's \ref
 * screen_scale_span.
 *
 * \param[in] c   Source pixel. Can be negative.
 * \param[in] mul Axis's multiplier, positive.
 * \param[in] div Axis's divisor, positive.
 * \return Destination offset from the scaled image's top-left.
 */
int screen_scale_centre(int c, int mul, int div);

/**
 * Copies a bitmap onto the screen, scaled by nearest neighbour. The scaled
 * image has its top-left at the top-left of \p dst and is \p src's size
 * scaled by \p scale, rounded up to whole pixels. Destination pixel offset
 * `i` takes source pixel `(i * xdiv) / xmul`, likewise for y, so an integer
 * scale gives exact blocks.
 *
 * Drawing is clipped to \p dst, the scaled image and the screen's clip
 * region. Pixels of \p dst beyond the scaled image are left untouched.
 * Pixels are blended exactly as `screen_copy_bitmap` does.
 *
 * \param[in] scr   Screen to draw upon.
 * \param[in] dst   Area to fill.
 * \param[in] src   Bitmap to copy.
 * \param[in] scale Scale factors.
 * \return \ref result_OK on success, \ref result_BAD_ARG if \p src has no
 *         area or a scale factor is not positive, \ref result_NOT_SUPPORTED
 *         if \p src is RLE-compressed and \p scale is not 1:1 or the
 *         screen's pixel format has no blit path, or \ref result_OOM.
 */
result_t screen_copy_bitmap_scaled(screen_t             *scr,
                                   const box_t          *dst,
                                   const bitmap_t       *src,
                                   const screen_scale_t *scale);

/**
 * As `screen_copy_bitmap_scaled`, but dithered as by
 * `screen_copy_bitmap_dithered`. The dither is phased to source pixels, so
 * each enlarged pixel is a uniform block and the pattern stays fixed to the
 * image.
 *
 * \param[in] scr    Screen to draw upon.
 * \param[in] dst    Area to fill.
 * \param[in] src    Bitmap to copy.
 * \param[in] scale  Scale factors.
 * \param[in] method Dithering method.
 * \return As `screen_copy_bitmap_scaled`.
 */
result_t screen_copy_bitmap_scaled_dithered(screen_t             *scr,
                                            const box_t          *dst,
                                            const bitmap_t       *src,
                                            const screen_scale_t *scale,
                                            screen_dither_t       method);

/**
 * Copies a rectangular region of the screen to another position on the same
 * screen (e.g. sliding an already-rendered window's pixels to a new position
 * without asking its owner to redraw). Source and destination may overlap;
 * copying is done in the correct row order to handle that safely.
 *
 * Both the source and destination are clipped to the screen's clip region,
 * shrinking together so the copied area always maps source pixel to
 * destination pixel 1:1.
 *
 * Callers must check the return value and fall back to a normal
 * invalidate/redraw when it is not \ref result_OK (an unknown pixel format,
 * or the source/destination lying wholly off-screen), since a declined copy
 * leaves the destination untouched.
 *
 * If "src" or the intended destination falls partly off-screen, the actual
 * copied area shrinks to what both ends have in common on-screen: callers
 * must invalidate whatever part of their intended (unclipped) destination
 * falls outside "copied_dst", since it has no valid source pixels to have
 * been copied from and so is left untouched, not merely stale.
 *
 * \param[in]  scr        Screen to copy within.
 * \param[in]  src        Screen-space region to copy from.
 * \param[in]  dst        Top-left of the destination.
 * \param[out] copied_dst Set to the on-screen box actually copied to (may be
 *                        smaller than intended if either end was partly
 *                        off-screen). Pass NULL if not needed. Left unset if
 *                        the copy was declined.
 * \return \ref result_OK if the copy was performed, \ref
 *         result_NOT_SUPPORTED if declined (unsupported pixel format, or
 *         nothing left to copy after clipping).
 */
result_t screen_copy_rect(screen_t    *scr,
                          const box_t *src,
                          point_t      dst,
                          box_t       *copied_dst);

/**
 * Draws a line (Bresenham version with aliasing).
 *
 * Coordinates are `int`s. Coordinates are inclusive.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x0      X coordinate of first point of line.
 * \param[in] y0      Y coordinate of first point of line.
 * \param[in] x1      X coordinate of second point of line.
 * \param[in] y1      Y coordinate of second point of line.
 * \param[in] colour  Colour of line.
 */
void screen_draw_line(screen_t *scr,
                      int       x0,
                      int       y0,
                      int       x1,
                      int       y1,
                      colour_t  colour);

/**
 * Draws a solid line `width` pixels thick, with square (butt) ends.
 *
 * The stroke is a rectangle centred on the line from (x0,y0) to (x1,y1),
 * extended half a pixel at each end so both endpoint pixels are covered, as
 * for `screen_draw_line`. A pixel is set if its centre lies inside the
 * rectangle. A `width` of 1 is exactly `screen_draw_line`; a `width` <= 0
 * draws nothing; a zero-length line draws a `width` square. Clipped to the
 * screen's clip region.
 *
 * Coordinates are `int`s and inclusive.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x0      X coordinate of first point of line.
 * \param[in] y0      Y coordinate of first point of line.
 * \param[in] x1      X coordinate of second point of line.
 * \param[in] y1      Y coordinate of second point of line.
 * \param[in] width   Thickness of the line in pixels.
 * \param[in] colour  Colour of line.
 */
void screen_draw_thick_line(screen_t *scr,
                            int       x0,
                            int       y0,
                            int       x1,
                            int       y1,
                            int       width,
                            colour_t  colour);

/**
 * Draws a connected polyline through `npoints` points: a `screen_draw_line`
 * segment between each adjacent pair. For a closed shape repeat the first
 * point as the last. Fewer than 2 points draws nothing.
 *
 * Segments share their joint pixel, which is plotted by both adjacent
 * segments; harmless for a solid colour.
 *
 * Coordinates are `int`s and inclusive.
 *
 * \param[in] scr      Screen to draw upon.
 * \param[in] points   Array of `npoints` points.
 * \param[in] npoints  Number of points in `points`.
 * \param[in] colour   Colour of the polyline.
 */
void screen_draw_lines(screen_t      *scr,
                       const point_t *points,
                       int            npoints,
                       colour_t       colour);

/**
 * Draws a one-pixel unfilled rectangle outline. `size` is inclusive of both
 * edges, matching `screen_fill_rect`. A degenerate size (<= 1 in either
 * axis) falls back to a filled `screen_fill_rect`.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Width and height of rectangle.
 * \param[in] colour  Colour of the outline.
 */
void screen_draw_rect(screen_t *scr,
                      int       x,
                      int       y,
                      size2d_t  size,
                      colour_t  colour);

/**
 * Draws one 2px-wide bevel ring just inside `box`: colour `a` along the top
 * and left edges, colour `b` along the bottom and right. The bottom edge
 * owns both bottom corners so the ring closes with no gap or overlap. Only
 * the ring is drawn -- fill the interior first if you want one. `box` is
 * inclusive-exclusive, as elsewhere. Swap `a` and `b` for a sunken rather
 * than a raised look; pass the same colour for both for a plain 2px frame.
 * Nest calls on successively inset boxes to build a thicker surround (as
 * Wuss's action-button border does).
 *
 * Assumes `box` is at least 4x4; smaller boxes lose their edge shape but
 * draw harmlessly. Clipped to the screen's clip region.
 *
 * \param[in] scr  Screen to draw upon.
 * \param[in] box  Box whose inner 2px border is drawn.
 * \param[in] a    Colour of the top and left edges.
 * \param[in] b    Colour of the bottom and right edges.
 */
void screen_draw_bevel_edge(screen_t    *scr,
                            const box_t *box,
                            colour_t     a,
                            colour_t     b);

/**
 * Draws a one-pixel unfilled circle outline (integer midpoint algorithm, no
 * anti-aliasing). Clipped to the screen's clip region. A negative radius
 * draws nothing; a zero radius draws a single pixel at the centre.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] cx      X coordinate of the centre.
 * \param[in] cy      Y coordinate of the centre.
 * \param[in] r       Radius in pixels.
 * \param[in] colour  Colour of the outline.
 */
void screen_draw_circle(screen_t *scr,
                        int       cx,
                        int       cy,
                        int       r,
                        colour_t  colour);

/**
 * Draws a solid filled disc of the given radius. Clipped to the screen's
 * clip region. A negative radius draws nothing; a zero radius draws a single
 * pixel at the centre.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] cx      X coordinate of the centre.
 * \param[in] cy      Y coordinate of the centre.
 * \param[in] r       Radius in pixels.
 * \param[in] colour  Colour of the disc.
 */
void screen_fill_circle(screen_t *scr,
                        int       cx,
                        int       cy,
                        int       r,
                        colour_t  colour);

/**
 * Draws a one-pixel unfilled rectangle outline with quarter-circle corners
 * of radius `r` (integer midpoint algorithm, no anti-aliasing). `size` is
 * inclusive of both edges, as `screen_draw_rect`. `r` is clamped so opposing
 * corners never overlap: a radius of half the shorter side or more gives a
 * pill (or a circle, for a square of odd size). A radius <= 0 draws a plain
 * `screen_draw_rect`; a degenerate size (<= 1 in either axis) falls back to
 * a filled `screen_fill_rect`. Clipped to the screen's clip region.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Width and height of rectangle.
 * \param[in] r       Corner radius in pixels.
 * \param[in] colour  Colour of the outline.
 */
void screen_draw_rounded_rect(screen_t *scr,
                              int       x,
                              int       y,
                              size2d_t  size,
                              int       r,
                              colour_t  colour);

/**
 * Draws a solid rectangle with quarter-circle corners of radius `r`,
 * covering exactly the pixels `screen_draw_rounded_rect` outlines and those
 * inside them. `r` is clamped as there; a radius <= 0 draws a plain
 * `screen_fill_rect`. An empty size draws nothing. Clipped to the screen's
 * clip region.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Width and height of rectangle.
 * \param[in] r       Corner radius in pixels.
 * \param[in] colour  Colour of the rectangle.
 */
void screen_fill_rounded_rect(screen_t *scr,
                              int       x,
                              int       y,
                              size2d_t  size,
                              int       r,
                              colour_t  colour);

/**
 * Draws an unfilled axis-aligned ellipse inscribed in the rectangle at (`x`,
 * `y`) of `size`, its outline `thickness` pixels wide (at least one). A
 * pixel is inside the ellipse when its centre is. Where the outline is
 * thicker than half the ellipse it draws as filled. An empty size draws
 * nothing. Clipped to the screen's clip region.
 *
 * \param[in] scr        Screen to draw upon.
 * \param[in] x          X coordinate of leftmost point of rectangle.
 * \param[in] y          Y coordinate of topmost point of rectangle.
 * \param[in] size       Width and height of rectangle.
 * \param[in] thickness  Width of the outline in pixels.
 * \param[in] colour     Colour of the outline.
 */
void screen_draw_ellipse(screen_t *scr,
                         int       x,
                         int       y,
                         size2d_t  size,
                         int       thickness,
                         colour_t  colour);

/**
 * Draws a solid axis-aligned ellipse inscribed in the rectangle at (`x`,
 * `y`) of `size`, covering exactly the pixels `screen_draw_ellipse` outlines
 * and those inside them. An empty size draws nothing. Clipped to the
 * screen's clip region.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x       X coordinate of leftmost point of rectangle.
 * \param[in] y       Y coordinate of topmost point of rectangle.
 * \param[in] size    Width and height of rectangle.
 * \param[in] colour  Colour of the ellipse.
 */
void screen_fill_ellipse(screen_t *scr,
                         int       x,
                         int       y,
                         size2d_t  size,
                         colour_t  colour);

/**
 * Draws a stippled line: `on` pixels drawn, then `off` skipped, repeating
 * along the line. Bresenham stepping, so the dash period is measured in
 * steps not Euclidean distance. `on` <= 0 draws nothing; `off` <= 0 gives a
 * solid line.
 *
 * Coordinates are `int`s and inclusive.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x0      X coordinate of first point of line.
 * \param[in] y0      Y coordinate of first point of line.
 * \param[in] x1      X coordinate of second point of line.
 * \param[in] y1      Y coordinate of second point of line.
 * \param[in] on      Length of each dash, in steps.
 * \param[in] off     Gap between dashes, in steps.
 * \param[in] colour  Colour of line.
 */
void screen_draw_dashed_line(screen_t *scr,
                             int       x0,
                             int       y0,
                             int       x1,
                             int       y1,
                             int       on,
                             int       off,
                             colour_t  colour);

/**
 * Draws a line (fixed-point Wu version with anti-aliasing).
 *
 * Coordinates are fixed point values of type `fix8_t`. Coordinates are
 * inclusive.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x0      X coordinate of first point of line.
 * \param[in] y0      Y coordinate of first point of line.
 * \param[in] x1      X coordinate of second point of line.
 * \param[in] y1      Y coordinate of second point of line.
 * \param[in] colour  Colour of line.
 */
void screen_draw_line_wu_fix8(screen_t *scr,
                              fix8_t    x0,
                              fix8_t    y0,
                              fix8_t    x1,
                              fix8_t    y1,
                              colour_t  colour);

/**
 * Draws a line (floating point Wu version with anti-aliasing).
 *
 * Coordinates are floating point values of type `float`. Coordinates are
 * inclusive.
 *
 * \param[in] scr     Screen to draw upon.
 * \param[in] x0      X coordinate of first point of line.
 * \param[in] y0      Y coordinate of first point of line.
 * \param[in] x1      X coordinate of second point of line.
 * \param[in] y1      Y coordinate of second point of line.
 * \param[in] colour  Colour of rectangle.
 */
void screen_draw_line_wu_float(screen_t *scr,
                               float     x0,
                               float     y0,
                               float     x1,
                               float     y1,
                               colour_t  colour);

#endif /* FRAMEBUF_SCREEN_H */
