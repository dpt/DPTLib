/* framebuf/particles.h -- looping particle animations */

/**
 * \file particles.h
 *
 * Draws an emitter's glowing particles, a frame at a time, as an animation
 * that loops and tiles. The last frame leads back to the first, and what
 * leaves by one edge comes in by the opposite one.
 *
 * The loop closes because every particle is born on the same frame of each
 * loop, lives no longer than the loop and draws its random numbers afresh at
 * birth. It so repeats its path exactly.
 *
 * A frame holds one brightness per pixel. Give it a palette of 256 colours,
 * dark first, to turn it into fire, sparks or smoke.
 *
 * Distances are fractions of the frame's side, so an animation looks the
 * same at every size.
 */

#ifndef FRAMEBUF_PARTICLES_H
#define FRAMEBUF_PARTICLES_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

#include "base/result.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

/** Longest side of a frame. */
#define particles_MAX_SIDE (1024)

/** Most frames in a loop. */
#define particles_MAX_FRAMES (1024)

/** Most particles born in a loop. */
#define particles_MAX_COUNT (1000)

/** How the particles behave. */
typedef struct particles_params
{
  int      frames;     /**< Frames in the loop, 2 to \ref
                        *   particles_MAX_FRAMES. */
  int      count;      /**< Particles born in each loop, 1 to \ref
                        *   particles_MAX_COUNT. */
  int      life;       /**< Longest life, 1 to 100 percent of the loop. */
  int      speed;      /**< Speed at birth, 0 to 100 thousandths of the side
                        *   per frame. */
  int      direction;  /**< Direction at birth, 0 to 360 degrees clockwise
                        *   from rightwards. */
  int      spread;     /**< Range of directions, 0 to 360 degrees. */
  int      wander;     /**< Random change of speed, 0 to 100. */
  int      scatter;    /**< Width of the area of birth, 0 to 100 percent of
                        *   the side. */
  int      size;       /**< Largest particle, 1 to 50 percent of the side. The
                        *   smallest is a quarter of that. */
  int      brightness; /**< Brightness at birth, 1 to 100 percent. */
  int      trail;      /**< Brightness kept from one frame to the next, 0 to
                        *   95 percent. */
  int      damping;    /**< Speed lost each frame, 0 to 50 percent. */
  int      pull;       /**< Strength of the attractor, -100 to 100. Negative
                        *   pushes particles away. */
  float    emitter_x;  /**< Where particles are born, 0 to 1. */
  float    emitter_y;  /**< As emitter_x, downwards. */
  float    attractor_x; /**< Where the attractor is, 0 to 1. */
  float    attractor_y; /**< As attractor_x, downwards. */
  uint32_t seed;       /**< Each seed gives other particles. */
}
particles_params_t;

/** An animation in progress. */
typedef struct particles particles_t;

/**
 * Start an animation, with no particles yet.
 *
 * \param[in]  alloc     Allocator for the animation, or NULL. Must outlive
 *                       it.
 * \param[in]  side      Width and height of a frame in pixels, 1 to \ref
 *                       particles_MAX_SIDE.
 * \param[in]  params    How the particles behave. Copied.
 * \param[out] particles Receives the animation.
 * \return \ref result_OK on success, \ref result_BAD_ARG for a side or a
 *         parameter out of range, \ref result_OOM on allocation failure.
 */
result_t particles_create(const alloc_t            *alloc,
                          int                       side,
                          const particles_params_t *params,
                          particles_t             **particles);

/**
 * Destroy an animation.
 *
 * \param[in] doomed Animation, or NULL.
 */
void particles_destroy(particles_t *doomed);

/**
 * Change how the particles behave, without a break in the animation. The
 * next frames do not form a loop until \ref particles_settle.
 *
 * \param[in] particles Animation.
 * \param[in] params    How the particles behave now. Copied.
 * \return \ref result_OK on success, \ref result_BAD_ARG for a parameter out
 *         of range, which changes nothing.
 */
result_t particles_set_params(particles_t              *particles,
                              const particles_params_t *params);

/**
 * Run the animation unseen until it repeats. The next `frames` calls of \ref
 * particles_step then give a loop, from its first frame.
 *
 * \param[in] particles Animation.
 */
void particles_settle(particles_t *particles);

/**
 * Move the particles on by a frame and draw it.
 *
 * \param[in]  particles Animation.
 * \param[out] pixels    Top left of the frame: a byte of brightness per
 *                       pixel. NULL to move on without an image.
 * \param[in]  rowbytes  Bytes from one row to the next.
 */
void particles_step(particles_t   *particles,
                    unsigned char *pixels,
                    int            rowbytes);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* FRAMEBUF_PARTICLES_H */
