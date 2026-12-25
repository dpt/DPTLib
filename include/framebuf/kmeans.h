/* framebuf/kmeans.h -- k-means colour quantiser */

/**
 * \file kmeans.h
 *
 * Builds a reduced palette for a deep image by refining the palette from
 * \ref wu_make_palette with k-means (Lloyd's algorithm). Each pass maps the
 * image's colours to their nearest palette entries then moves each entry to
 * the mean of the pixels mapped to it, until nothing moves or a limit is
 * reached.
 *
 * Passes work on a histogram of 32 bins per channel, so their cost depends
 * upon the spread of the image's colours and the palette size, not upon the
 * image's size. No pixel costs a division. The result is deterministic.
 */

#ifndef FRAMEBUF_KMEANS_H
#define FRAMEBUF_KMEANS_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "framebuf/colour.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

/** Smallest palette size \ref kmeans_make_palette accepts. */
#define kmeans_MIN_COLOURS (2)

/** Largest palette size \ref kmeans_make_palette accepts. */
#define kmeans_MAX_COLOURS (256)

/**
 * Compute an optimised palette for a deep bitmap.
 *
 * Alpha is ignored: every pixel counts as opaque. As with \ref
 * wu_make_palette, colours sharing a histogram bin (the same top five bits
 * of each channel) always merge, so the palette holds `ncolours` entries or
 * one per occupied bin, whichever is fewer.
 *
 * \param[in]  alloc    Allocator for the histogram, or NULL.
 * \param[in]  src      Source bitmap, \ref pixelfmt_rgbx8888 or \ref
 *                      pixelfmt_rgba8888.
 * \param[in]  ncolours Maximum palette size, \ref kmeans_MIN_COLOURS to \ref
 *                      kmeans_MAX_COLOURS.
 * \param[out] palette  Receives up to `ncolours` opaque entries.
 * \param[out] nfound   Receives the number of entries written, or zero on
 *                      failure.
 * \return \ref result_OK on success, \ref result_BAD_ARG for an unsupported
 *         format or palette size, \ref result_TOO_BIG for an image with too
 *         many pixels, \ref result_OOM on allocation failure.
 */
result_t kmeans_make_palette(const alloc_t  *alloc,
                             const bitmap_t *src,
                             int             ncolours,
                             colour_t       *palette,
                             int            *nfound);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_KMEANS_H */
