/* framebuf/bitmap-anim.h -- animated bitmaps built from frame deltas */

/**
 * \file bitmap-anim.h
 *
 * An animation is a run of frames, each a small paletted delta placed over a
 * shared canvas. The canvas is an ordinary `rgba8888` \ref bitmap_t, so
 * anything that draws a bitmap draws the current frame: seek, then draw
 * `&anim->canvas`.
 */

#ifndef FRAMEBUF_BITMAP_ANIM_H
#define FRAMEBUF_BITMAP_ANIM_H

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "geom/point.h"
#include "utils/alloc.h"

/** What happens to a frame's area before the next frame is drawn. */
typedef enum bitmap_anim_dispose
{
  bitmap_anim_dispose_NONE,       /**< Leave the frame in place. */
  bitmap_anim_dispose_BACKGROUND, /**< Clear its area to transparent. */
  bitmap_anim_dispose_PREVIOUS    /**< Put back what was under it. */
}
bitmap_anim_dispose_t;

/** One frame of an animation. */
typedef struct bitmap_anim_frame
{
  bitmap_t              delta;    /**< \ref pixelfmt_p8 pixels. Palette
                                   *   entries of alpha 0 leave the canvas
                                   *   alone. */
  point_t               pos;      /**< Delta's top-left on the canvas. */
  int                   delay_ms; /**< Time to show the frame for. */
  bitmap_anim_dispose_t dispose;  /**< Disposal before the next frame. */
}
bitmap_anim_frame_t;

/** An animation. */
typedef struct bitmap_anim
{
  bitmap_t             canvas;  /**< `rgba8888`: frame `current` composed. */
  bitmap_anim_frame_t *frames;  /**< Array of frames. */
  int                  nframes; /**< Number of frames, at least one. */
  int                  current; /**< Frame shown on the canvas. */
  void                *save;    /**< Canvas-sized store for \ref
                                 *   bitmap_anim_dispose_PREVIOUS, or NULL
                                 *   if no frame needs it. */
  int                  first;   /**< First frame of the range playing. */
  int                  last;    /**< Last frame of the range playing. */
  int                  loop;    /**< Non-zero: the range repeats. */
  int                  playing; /**< Non-zero while the range plays. */
  unsigned int         due;     /**< Time at which the frame shown ends. */
}
bitmap_anim_t;

/**
 * Load every image of a GIF87a or GIF89a file as an animation, and show its
 * first frame.
 *
 * Each image becomes a frame, decoded as \ref bitmap_load_gif decodes the
 * first one. A graphic control extension gives the frame's delay, disposal
 * and transparent index. A delay below 20ms becomes 100ms, as browsers do.
 * The canvas is the size of the logical screen and starts transparent. A
 * file that ends early keeps the frames read before the break. The loop
 * count is ignored: the caller decides how to repeat.
 *
 * \param[in]  alloc    Allocator for all the animation's blocks, or NULL.
 * \param[out] anim     Animation to initialise.
 * \param[in]  filename Filename of the image to load.
 * \return \ref result_OK on success, \ref result_FILE_NOT_FOUND, \ref
 *         result_BAD_ARG for a file that is not a GIF or has no image, or
 *         \ref result_OOM.
 */
result_t bitmap_anim_load_gif(const alloc_t *alloc,
                              bitmap_anim_t *anim,
                              const char    *filename);

/**
 * Save an animation as a GIF89a file, a frame to an image.
 *
 * Only `frames`, `nframes`, `loop` and the size of `canvas` matter, so a
 * caller can fill in those alone. With `loop` non-zero, viewers repeat the
 * animation for ever. Delays are rounded to 10ms. Frames that share the
 * first one's palette take less space.
 *
 * \param[in] alloc    Allocator for workspace, or NULL.
 * \param[in] anim     Animation to save. Its frames must be \ref pixelfmt_p8
 *                     with a palette of 256 entries.
 * \param[in] filename Filename to save the animation to.
 * \return \ref result_OK on success, \ref result_FOPEN_FAILED, \ref
 *         result_BAD_ARG for an animation that does not fit a GIF or a
 *         failed write, or \ref result_OOM.
 */
result_t bitmap_anim_save_gif(const alloc_t       *alloc,
                              const bitmap_anim_t *anim,
                              const char          *filename);

/**
 * Compose frame `frame` onto the canvas. Stepping on by one frame draws only
 * that frame's delta; any other move builds the canvas again from the first
 * frame.
 *
 * \param[in,out] anim  Animation.
 * \param[in]     frame Frame to show, 0 to `anim->nframes` - 1.
 */
void bitmap_anim_seek(bitmap_anim_t *anim, int frame);

/**
 * Start playing frames `first` to `last`: show `first` now, then let \ref
 * bitmap_anim_tick step through the rest, each for its own delay. Times are
 * in milliseconds from any epoch, compared by difference, so the clock may
 * wrap.
 *
 * \param[in,out] anim  Animation.
 * \param[in]     first First frame of the range.
 * \param[in]     last  Last frame of the range, at or after `first`.
 * \param[in]     loop  Non-zero to repeat the range; zero to stop once the
 *                      last frame's delay is up, leaving it shown.
 * \param[in]     now   Current time.
 */
void bitmap_anim_play(bitmap_anim_t *anim,
                      int            first,
                      int            last,
                      int            loop,
                      unsigned int   now);

/**
 * Step the range playing on by a frame if the shown frame's delay is up.
 * Call it often, e.g. once per main-loop pass. A late call steps one frame,
 * not several, and the pace starts afresh from `now`.
 *
 * \param[in,out] anim Animation.
 * \param[in]     now  Current time.
 * \return Non-zero if the canvas changed. `anim->playing` turns zero when a
 *         range that does not loop is done.
 */
int bitmap_anim_tick(bitmap_anim_t *anim, unsigned int now);

/**
 * Get an animation's mean frame rate. Each frame has its own delay, so this
 * is the frame count over the time that one pass of every frame takes.
 *
 * \param[in] anim Animation.
 * \return Frames per second, or 0 if no frame has a delay.
 */
double bitmap_anim_frame_rate(const bitmap_anim_t *anim);

/**
 * Free an animation's frames, canvas and store. The structure itself is the
 * caller's.
 *
 * \param[in] alloc Allocator the animation came from, or NULL.
 * \param[in] anim  Animation to free.
 */
void bitmap_anim_destroy(const alloc_t *alloc, bitmap_anim_t *anim);

#endif /* FRAMEBUF_BITMAP_ANIM_H */
