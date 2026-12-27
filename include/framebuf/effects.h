/* framebuf/effects.h -- bitmap effects */

/**
 * \file effects.h
 *
 * Whole-bitmap effects: blur, sharpen, median, erode, dilate, edges, blend,
 * grey, hue, clear, invert, expand, equalise and tone mapping.
 *
 * Every effect works on the 32bpp formats (`rgbx8888`, `bgrx8888`,
 * `xbgr8888`, `xrgb8888`, `rgba8888`, `bgra8888`, `abgr8888` and
 * `argb8888`). The caller supplies a destination of the same size and format
 * as the source. Source and destination may be the same bitmap unless stated
 * otherwise. Channel order is taken from the pixel format. Except for \ref
 * effects_blend and \ref effects_tonemap_apply, the fourth (alpha or
 * padding) byte of each pixel is copied unchanged.
 *
 * Each function returns \ref result_BAD_ARG if the bitmaps differ in size or
 * format or if the format is unsupported.
 */

#ifndef FRAMEBUF_EFFECTS_H
#define FRAMEBUF_EFFECTS_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "framebuf/tonemap.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

/** Kernel shape used by \ref effects_blur_apply. */
typedef enum effects_blur_method
{
  effects_blur_BOX,
  effects_blur_GAUSSIAN,
}
effects_blur_method_t;

/** Smallest blur amount: a 5-point kernel. */
#define effects_blur_MIN_AMOUNT (2)

/** Largest blur amount: a 95-point kernel. */
#define effects_blur_MAX_AMOUNT (48)

/**
 * Blur a bitmap with a separable kernel.
 *
 * Edge pixels are replicated outwards. Besides the 32bpp formats, this
 * accepts \ref pixelfmt_y8 bitmaps (e.g. masks to feather).
 *
 * \param[in]  alloc  Allocator for working memory, or NULL.
 * \param[in]  src    Source bitmap.
 * \param[out] dst    Destination bitmap.
 * \param[in]  method Kernel shape.
 * \param[in]  amount Kernel half-width, clamped to \ref
 *                    effects_blur_MIN_AMOUNT to \ref
 *                    effects_blur_MAX_AMOUNT.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps, \ref result_OOM on allocation failure.
 */
result_t effects_blur_apply(const alloc_t        *alloc,
                            const bitmap_t       *src,
                            bitmap_t             *dst,
                            effects_blur_method_t method,
                            int                   amount);

/**
 * Sharpen a bitmap.
 *
 * \param[in]  alloc Allocator for working memory, or NULL.
 * \param[in]  src   Source bitmap.
 * \param[out] dst   Destination bitmap.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps, \ref result_OOM on allocation failure.
 */
result_t effects_sharpen_apply(const alloc_t  *alloc,
                               const bitmap_t *src,
                               bitmap_t       *dst);

/** Which of the levels around a pixel \ref effects_rank_apply takes. */
typedef enum effects_rank
{
  effects_rank_MEDIAN,  /**< the middle one: removes specks, keeps edges */
  effects_rank_MINIMUM, /**< the darkest: erodes light areas */
  effects_rank_MAXIMUM, /**< the lightest: dilates light areas */
}
effects_rank_t;

/** Smallest rank radius: a square of 3 by 3 pixels. */
#define effects_rank_MIN_RADIUS (1)

/** Largest rank radius: a square of 33 by 33 pixels. */
#define effects_rank_MAX_RADIUS (16)

/**
 * Set each pixel to the median, minimum or maximum of the square around it,
 * for each colour channel alone, keeping its alpha.
 *
 * Edge pixels are replicated outwards.
 *
 * \param[in]  alloc  Allocator for working memory, or NULL.
 * \param[in]  src    Source bitmap.
 * \param[out] dst    Destination bitmap.
 * \param[in]  rank   Which level to take.
 * \param[in]  radius How far the square reaches from its centre, clamped to
 *                    \ref effects_rank_MIN_RADIUS to \ref
 *                    effects_rank_MAX_RADIUS.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps or an unknown rank, \ref result_OOM on allocation failure.
 */
result_t effects_rank_apply(const alloc_t  *alloc,
                            const bitmap_t *src,
                            bitmap_t       *dst,
                            effects_rank_t  rank,
                            int             radius);

/** Largest edges strength: four times the difference. */
#define effects_edges_MAX_STRENGTH (400)

/**
 * Show the edges in a bitmap, light on black, keeping each pixel's alpha.
 *
 * Each colour channel becomes the difference between the pixels to its left
 * and right, or between those above and below if that is greater. Edge
 * pixels are replicated outwards.
 *
 * \param[in]  alloc    Allocator for working memory, or NULL.
 * \param[in]  src      Source bitmap.
 * \param[out] dst      Destination bitmap.
 * \param[in]  strength Percentage of the difference, clamped to 0 to \ref
 *                      effects_edges_MAX_STRENGTH.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps, \ref result_OOM on allocation failure.
 */
result_t effects_edges_apply(const alloc_t  *alloc,
                             const bitmap_t *src,
                             bitmap_t       *dst,
                             int             strength);

/**
 * Blend two bitmaps, every byte of each pixel included.
 *
 * Each destination byte is `(a * (256 - alpha) + b * alpha) >> 8`. An
 * `alpha` of 0 yields `a` and 256 yields `b`.
 *
 * \param[in]  a     First bitmap.
 * \param[in]  b     Second bitmap.
 * \param[out] dst   Destination bitmap.
 * \param[in]  alpha Weight of `b`, clamped to 0 to 256.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_blend(const bitmap_t *a,
                       const bitmap_t *b,
                       bitmap_t       *dst,
                       int             alpha);

/**
 * Blend two bitmaps, extrapolating beyond either end.
 *
 * As \ref effects_blend, but `alpha` may lie outside 0 to 256. A negative
 * `alpha` pushes the result away from `b`, past `a`; above 256 it pushes
 * past `b`. Each destination byte is clamped to 0 to 255.
 *
 * \param[in]  a     First bitmap.
 * \param[in]  b     Second bitmap.
 * \param[out] dst   Destination bitmap.
 * \param[in]  alpha Weight of `b`, clamped to -256 to 512.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_blend_extrapolate(const bitmap_t *a,
                                   const bitmap_t *b,
                                   bitmap_t       *dst,
                                   int             alpha);

/**
 * Blend two bitmaps by a mask, pixel by pixel.
 *
 * Each destination byte is `a` + (`b` - `a`) * m / 255, where m is the
 * mask's byte for that pixel: a mask byte of 0 yields `a` and 255 yields
 * `b`. `dst` may be `a` or `b`.
 *
 * \param[in]  a    First bitmap.
 * \param[in]  b    Second bitmap.
 * \param[in]  mask A \ref pixelfmt_y8 bitmap the size of `a`.
 * \param[out] dst  Destination bitmap.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_blend_mask(const bitmap_t *a,
                            const bitmap_t *b,
                            const bitmap_t *mask,
                            bitmap_t       *dst);

/**
 * Fill the colour channels with a single colour, keeping each pixel's alpha.
 *
 * \param[in]  src    Source bitmap, supplies the alpha bytes.
 * \param[out] dst    Destination bitmap.
 * \param[in]  colour Colour to fill with; its alpha is ignored.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_clear_apply(const bitmap_t *src,
                             bitmap_t       *dst,
                             colour_t        colour);

/** The rows of effects_histogram's counts. */
enum
{
  effects_histogram_RED,
  effects_histogram_GREEN,
  effects_histogram_BLUE,
  effects_histogram_LUMA, /**< as effects_grey_apply's grey */
  effects_histogram__LIMIT
};

/**
 * Pixel counts: a row per effects_histogram_ component, indexed by level.
 */
typedef unsigned int effects_histogram_t[effects_histogram__LIMIT][256];

/**
 * Count the pixels at each level of each colour channel and of luma.
 *
 * \param[in]  src  Source bitmap.
 * \param[out] hist Counts.
 * \return \ref result_OK on success, \ref result_BAD_ARG for an unsuitable
 *         bitmap.
 */
result_t effects_histogram(const bitmap_t *src, effects_histogram_t hist);

/**
 * Equalise the histogram of each colour channel.
 *
 * \param[in]  src Source bitmap.
 * \param[out] dst Destination bitmap.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_equalise_apply(const bitmap_t *src, bitmap_t *dst);

/**
 * Stretch the used range of the colour channels to fill 0 to 255.
 *
 * The range is the span, over all three channels, of the levels used by more
 * than `threshold` pixels. Levels below it become 0 and levels above it 255.
 * If the range is already full or empty the bitmap is copied unchanged.
 *
 * \param[in]  src       Source bitmap.
 * \param[out] dst       Destination bitmap.
 * \param[in]  threshold Pixel count a level must exceed to be counted.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_expand_apply(const bitmap_t *src,
                              bitmap_t       *dst,
                              unsigned int    threshold);

/**
 * Convert a bitmap to grey, keeping each pixel's alpha.
 *
 * \param[in]  src Source bitmap.
 * \param[out] dst Destination bitmap.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_grey_apply(const bitmap_t *src, bitmap_t *dst);

/** Largest saturation: twice the source's. */
#define effects_hue_MAX_SATURATION (200)

/**
 * Turn the hue of a bitmap and change its saturation and lightness, keeping
 * each pixel's alpha.
 *
 * A `hue` of 0, a `saturation` of 100 and a `lightness` of 0 copy the bitmap
 * unchanged. A turn or a change of saturation leaves greys as they are.
 *
 * \param[in]  src        Source bitmap.
 * \param[out] dst        Destination bitmap.
 * \param[in]  hue        Turn in degrees. 120 takes red to green.
 * \param[in]  saturation Percentage of the source's, clamped to 0 (grey) to
 *                        \ref effects_hue_MAX_SATURATION.
 * \param[in]  lightness  Percentage of the way to white, or to black if
 *                        negative, clamped to -100 to 100.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_hue_apply(const bitmap_t *src,
                           bitmap_t       *dst,
                           int             hue,
                           int             saturation,
                           int             lightness);

/**
 * Invert a bitmap: each level v becomes 255 - v. A 32bpp bitmap keeps each
 * pixel's alpha. A y8 bitmap, such as a mask, has its one level inverted.
 *
 * `src` and `dst` may be the same bitmap.
 *
 * \param[in]  src Source bitmap, of a 32bpp format or y8.
 * \param[out] dst Destination bitmap, of the same size and format.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_invert_apply(const bitmap_t *src, bitmap_t *dst);

/**
 * Apply a tone map to a bitmap.
 *
 * All four bytes of each pixel are mapped; the alpha table is linear unless
 * the tone map has an alpha channel.
 *
 * \param[in]  src Source bitmap.
 * \param[out] dst Destination bitmap.
 * \param[in]  map Tone map.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps.
 */
result_t effects_tonemap_apply(const bitmap_t *src,
                               bitmap_t       *dst,
                               tonemap_t      *map);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_EFFECTS_H */
