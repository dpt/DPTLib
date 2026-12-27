/* framebuf/synth.h -- texture synthesis from a sample */

/**
 * \file synth.h
 *
 * Makes a new texture, of any size, that looks like a sample picture. The
 * result tiles: its left edge meets its right and its top its bottom.
 *
 * Every pixel of the result is a copy of one from the sample. The work runs
 * from coarse to fine over a pyramid of both pictures. Each pass visits
 * every pixel and looks for the place in the sample whose surroundings best
 * match the pixel's own. It tries the places that would continue the copies
 * made around the pixel, then some at random.
 *
 * The work is done in steps, so that a caller can stay responsive and show
 * the result as it forms. The result depends on the sample and the
 * parameters alone, not on the size of the steps.
 */

#ifndef FRAMEBUF_SYNTH_H
#define FRAMEBUF_SYNTH_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "geom/box.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

/** Smallest neighbourhood radius: a square of 3 by 3 pixels. */
#define synth_MIN_RADIUS (1)

/** Largest neighbourhood radius: a square of 9 by 9 pixels. */
#define synth_MAX_RADIUS (4)

/** Largest coherence. */
#define synth_MAX_COHERENCE (100)

/** Most passes over each level. */
#define synth_MAX_PASSES (16)

/** Longest side of a sample or a result. */
#define synth_MAX_SIDE (16384)

/** How to synthesise. */
typedef struct synth_params
{
  int      radius;    /**< How far the surroundings compared reach from a
                       *   pixel, \ref synth_MIN_RADIUS to \ref
                       *   synth_MAX_RADIUS. Larger keeps larger features. */
  int      coherence; /**< How much a place that continues a copy is
                       *   preferred, 0 to \ref synth_MAX_COHERENCE. Larger
                       *   copies larger pieces of the sample whole. */
  int      passes;    /**< Passes over each level, 1 to \ref
                       *   synth_MAX_PASSES. */
  uint32_t seed;      /**< Each seed gives another result. */
}
synth_params_t;

/** A synthesis in progress. */
typedef struct synth synth_t;

/**
 * Start a synthesis.
 *
 * Both bitmaps are borrowed and must outlive the synthesis. The sample must
 * not change meanwhile. The result starts as blocks of colour picked at
 * random from the sample.
 *
 * Colours are compared without their alpha, which is copied with them.
 *
 * \param[in]  alloc  Allocator for the synthesis, or NULL. Must outlive it.
 * \param[in]  src    Sample: \ref pixelfmt_rgbx8888, \ref pixelfmt_rgba8888,
 *                    \ref pixelfmt_bgrx8888 or \ref pixelfmt_bgra8888.
 * \param[in]  dst    Bitmap for the result, of the sample's format and any
 *                    size.
 * \param[in]  params How to synthesise. Copied.
 * \param[out] synth  Receives the synthesis.
 * \return \ref result_OK on success, \ref result_BAD_ARG for unsuitable
 *         bitmaps, parameters out of range or a bitmap with a side shorter
 *         than the neighbourhood or longer than \ref synth_MAX_SIDE, \ref
 *         result_OOM on allocation failure.
 */
result_t synth_create(const alloc_t        *alloc,
                      const bitmap_t       *src,
                      bitmap_t             *dst,
                      const synth_params_t *params,
                      synth_t             **synth);

/**
 * Destroy a synthesis, finished or not.
 *
 * \param[in] synth Synthesis, or NULL.
 */
void synth_destroy(synth_t *synth);

/**
 * Do some of the work, and draw what it changed into the result.
 *
 * Coarse levels are drawn as blocks of pixels.
 *
 * \param[in]  synth   Synthesis.
 * \param[in]  npixels Pixels to visit, rounded up to whole rows of the
 *                     level.
 * \param[out] changed Receives the box of the result that was drawn, empty
 *                     if none was. May be NULL.
 * \return Non-zero while work remains.
 */
int synth_step(synth_t *synth, int npixels, box_t *changed);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_SYNTH_H */
