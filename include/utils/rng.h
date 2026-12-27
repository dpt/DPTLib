/* utils/rng.h -- tiny deterministic pseudo-random number generators */

/**
 * \file rng.h
 *
 * Small, seedable, header-only PRNGs for reproducible procedural content
 * (dither, scatter, wireframe jitter, test fixtures).
 *
 * Every generator here is a pure function of its state word, so re-seeding
 * with the same value always replays the same sequence -- unlike the C
 * library's rand(), which shares one hidden global. State is a single
 * uint32_t the caller owns.
 *
 * Two step functions are provided. rng_xorshift32 is Marsaglia's xorshift32:
 * good bit avalanche, period 2^32 - 1, never returns 0 and must not be
 * seeded 0. rng_lcg32 is the Numerical Recipes linear congruential
 * generator: full period 2^32, but its low bits are weak, so take from the
 * top (rng_range below already does).
 *
 * Prefer rng_xorshift32 unless you specifically need to match an existing
 * LCG stream.
 */

#ifndef UTILS_RNG_H
#define UTILS_RNG_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>

#include "base/utils.h"

/* ----------------------------------------------------------------------- */

/** Generator state. A single 32-bit word the caller stores. */
typedef uint32_t rng_t;

/**
 * Seed a generator.
 *
 * A zero seed is remapped to 1 so rng_xorshift32 (which cannot use a zero
 * state) is always safe; this leaves rng_lcg32 unable to produce the single
 * state value 0 from a fresh seed, which is harmless.
 *
 * \param[out] s    Generator state.
 * \param[in]  seed Seed value.
 */
static INLINE void rng_seed(rng_t *s, uint32_t seed)
{
  *s = seed ? seed : 1u;
}

/**
 * Advance the state one xorshift32 step and return it.
 *
 * \param[in,out] s Generator state (must be non-zero; rng_seed guarantees
 *                  this).
 * \return The new state word.
 */
static INLINE uint32_t rng_xorshift32(rng_t *s)
{
  uint32_t x;

  x   = *s;
  x  ^= x << 13;
  x  ^= x >> 17;
  x  ^= x << 5;
  *s  = x;

  return x;
}

/**
 * Advance the state one LCG step and return it.
 *
 * Constants are those from Numerical Recipes. The low-order bits cycle
 * short; consumers wanting a bounded value should use rng_range, which
 * samples the high bits.
 *
 * \param[in,out] s Generator state.
 * \return The new state word.
 */
static INLINE uint32_t rng_lcg32(rng_t *s)
{
  *s = *s * 1664525u + 1013904223u;

  return *s;
}

/**
 * Return a value in [0, n) using an xorshift32 step.
 *
 * Uses a plain modulo, so the distribution is very slightly biased for n
 * that do not divide 2^32; negligible for the small n typical of grid and
 * palette indexing. n must be positive.
 *
 * \param[in,out] s Generator state.
 * \param[in]     n Exclusive upper bound (> 0).
 * \return A value in [0, n).
 */
static INLINE int rng_range(rng_t *s, int n)
{
  return (int) (rng_xorshift32(s) % (uint32_t) n);
}

/**
 * Return the low nbits of an xorshift32 step.
 *
 * \param[in,out] s     Generator state.
 * \param[in]     nbits Number of bits wanted (> 0). 32 or more returns the
 *                      whole word.
 * \return A value in [0, 2^nbits).
 */
static INLINE uint32_t rng_bits(rng_t *s, int nbits)
{
  uint32_t r;

  r = rng_xorshift32(s);
  return (nbits >= 32) ? r : r & ((1u << nbits) - 1);
}

/* ----------------------------------------------------------------------- */

/**
 * Hash an integer key under a seed to a well-mixed 32-bit value.
 *
 * Stateless: the same seed and key always give the same value, so values can
 * be looked up in any order, unlike the step functions above.
 *
 * \param[in] seed Seed value.
 * \param[in] k    Key, e.g. a position along a line.
 * \return The hashed value.
 */
static INLINE uint32_t rng_hash32(uint32_t seed, int k)
{
  uint32_t h;

  h  = seed ^ ((uint32_t) k * 0x9E3779B9u);
  h ^= h >> 16;
  h *= 0x7FEB352Du;
  h ^= h >> 15;
  h *= 0x846CA68Bu;
  h ^= h >> 16;

  return h;
}

/**
 * Smooth one-dimensional value noise.
 *
 * A random knot sits every "period" steps; between knots the value is eased
 * from one to the next with a smoothstep curve.
 *
 * \param[in] seed   Seed value.
 * \param[in] s      Step (>= 0).
 * \param[in] period Steps between knots (> 0).
 * \return A value in [-256, 256).
 */
static INLINE int rng_noise1d(uint32_t seed, int s, int period)
{
  int k, f, v0, v1, t;

  k  = s / period;
  f  = s % period;
  v0 = (int) (rng_hash32(seed, k) & 511) - 256;
  v1 = (int) (rng_hash32(seed, k + 1) & 511) - 256;
  t  = 256 * f * f * (3 * period - 2 * f) / (period * period * period);

  return v0 + (v1 - v0) * t / 256;
}

/**
 * Smooth two-dimensional value noise that tiles.
 *
 * The tile is 2^log2size pixels square. A lattice of 2^log2nx by 2^log2ny
 * cells covers it, with a random knot at each cell corner. The lattice
 * wraps, so the noise repeats every tile in both directions. Between knots
 * the value is eased with a smoothstep curve and blended bilinearly.
 *
 * Integer only, with no division.
 *
 * \param[in] seed     Seed value.
 * \param[in] x        Pixel column (>= 0).
 * \param[in] y        Pixel row (>= 0).
 * \param[in] log2size log2 of the tile size in pixels.
 * \param[in] log2nx   log2 of the cells across (<= log2size).
 * \param[in] log2ny   log2 of the cells down (<= log2size).
 * \return A value in [0, 256).
 */
static INLINE int rng_noise2d(uint32_t seed,
                              int      x,
                              int      y,
                              int      log2size,
                              int      log2nx,
                              int      log2ny)
{
  int log2cx, log2cy, maskx, masky, cx, cy, fx, fy, k0, k1, a, b, c, d, top,
      bot;

  log2cx = log2size - log2nx; /* log2 of the cell size in pixels */
  log2cy = log2size - log2ny;
  maskx  = (1 << log2nx) - 1;
  masky  = (1 << log2ny) - 1;
  cx     = x >> log2cx;
  cy     = y >> log2cy;

  /* 0..256 fractions across the cell, smoothstepped */
  fx = ((x & ((1 << log2cx) - 1)) << 8) >> log2cx;
  fy = ((y & ((1 << log2cy) - 1)) << 8) >> log2cy;
  fx = fx * fx * (768 - 2 * fx) >> 16;
  fy = fy * fy * (768 - 2 * fy) >> 16;

  k0 = (cy & masky) << log2nx;
  k1 = ((cy + 1) & masky) << log2nx;
  a  = (int) (rng_hash32(seed, k0 | (cx & maskx)) & 255);
  b  = (int) (rng_hash32(seed, k0 | ((cx + 1) & maskx)) & 255);
  c  = (int) (rng_hash32(seed, k1 | (cx & maskx)) & 255);
  d  = (int) (rng_hash32(seed, k1 | ((cx + 1) & maskx)) & 255);

  top = a + ((b - a) * fx >> 8);
  bot = c + ((d - c) * fx >> 8);

  return top + ((bot - top) * fy >> 8);
}

/**
 * Fractal sum of tiling two-dimensional value noise.
 *
 * The first octave uses a lattice of 2^log2base cells each way. Each later
 * octave doubles the lattice and halves the weight, stopping after "octaves"
 * octaves or at one-pixel cells. The last octave takes the weight left over,
 * so the weights always sum to 256. Octave n is seeded with seed + n, where
 * n is its log2 lattice size. The sum tiles as rng_noise2d does.
 *
 * Integer only, with no division.
 *
 * \param[in] seed     Seed value.
 * \param[in] x        Pixel column (>= 0).
 * \param[in] y        Pixel row (>= 0).
 * \param[in] log2size log2 of the tile size in pixels.
 * \param[in] log2base log2 of the first octave's cells each way (<=
 *                     log2size).
 * \param[in] octaves  Most octaves to sum (> 0).
 * \return A value in [0, 256).
 */
static INLINE int rng_fbm2d(uint32_t seed,
                            int      x,
                            int      y,
                            int      log2size,
                            int      log2base,
                            int      octaves)
{
  int sum, log2n, last, weight;

  sum    = 0;
  last   = MIN(log2base + octaves - 1, log2size);
  weight = 128;
  for (log2n = log2base; log2n <= last; log2n++)
  {
    sum    += rng_noise2d(seed + (uint32_t) log2n, x, y, log2size, log2n,
                          log2n) *
              (log2n == last ? weight * 2 : weight);
    weight >>= 1;
  }

  return sum >> 8;
}

/**
 * Find the two nearest feature points of tiling cell (Worley) noise.
 *
 * A wrapping grid of 2^log2n cells each way covers the tile, with one
 * feature point per cell. Each point strays from its cell's centre by the
 * 8.8 jitter multiplier (256 lets it reach the cell's edges).
 *
 * The cells up to "reach" away from the pixel's own are searched. A reach of
 * 1 can miss the second nearest point, and seldom the nearest, at high
 * jitter. A reach of 2 finds both.
 *
 * Integer only, with no division.
 *
 * \param[in]  seed      Seed value.
 * \param[in]  x         Pixel column (>= 0).
 * \param[in]  y         Pixel row (>= 0).
 * \param[in]  log2size  log2 of the tile size in pixels.
 * \param[in]  log2n     log2 of the cells each way (< log2size).
 * \param[in]  jitter    8.8 multiplier of each point's offset (0..256).
 * \param[in]  reach     Cells to search each way (>= 1).
 * \param[in]  manhattan Non-zero to measure by |dx| + |dy|.
 * \param[out] nearest   Distance to the nearest point, in pixels if
 *                       manhattan, else in pixels squared.
 * \param[out] second    Distance to the second nearest point, likewise.
 * \return The nearest point's hash, the same all over its cell. The low
 *         log2size - log2n bits of each half place the point; the others are
 *         free to use.
 */
static INLINE uint32_t rng_cells2d_nearest(uint32_t seed,
                                           int      x,
                                           int      y,
                                           int      log2size,
                                           int      log2n,
                                           int      jitter,
                                           int      reach,
                                           int      manhattan,
                                           int     *nearest,
                                           int     *second)
{
  int      log2c, c, mask, cx, cy, d1, d2, i, j;
  uint32_t hash;

  log2c = log2size - log2n; /* log2 of the cell size in pixels */
  c     = 1 << log2c;
  mask  = (1 << log2n) - 1;
  cx    = x >> log2c;
  cy    = y >> log2c;
  d1    = INT_MAX;
  d2    = INT_MAX;
  hash  = 0;

  for (j = -reach; j <= reach; j++)
    for (i = -reach; i <= reach; i++)
    {
      int      k;
      uint32_t h;
      int      px, py, dx, dy, d;

      /* point position in unwrapped pixels, hashed from the wrapped cell */
      k  = (((cy + j) & mask) << log2n) | ((cx + i) & mask);
      h  = rng_hash32(seed, k);
      px = (int) (h & (unsigned) (c - 1)) - c / 2;
      py = (int) ((h >> 16) & (unsigned) (c - 1)) - c / 2;
      px = (cx + i) * c + c / 2 + (px * jitter >> 8);
      py = (cy + j) * c + c / 2 + (py * jitter >> 8);
      dx = px - x;
      dy = py - y;
      d  = manhattan ? abs(dx) + abs(dy) : dx * dx + dy * dy;
      if (d < d1)
      {
        d2   = d1;
        d1   = d;
        hash = h;
      }
      else if (d < d2)
      {
        d2 = d;
      }
    }

  *nearest = d1;
  *second  = d2;
  return hash;
}

/**
 * Tiling two-dimensional cell (Worley) noise.
 *
 * The cells and their points are as rng_cells2d_nearest's. The result is the
 * squared distance to the nearest point, scaled so that a cell's size
 * squared is 256 and clamped to 255. The 8.8 edges multiplier blends toward
 * the gap between the nearest and second nearest points, which is dark along
 * the borders between cells.
 *
 * Only the 3 x 3 cells around the pixel are searched, so a point more than a
 * cell away is missed; with jitter up to 256 that seldom matters.
 *
 * Integer only, with no division.
 *
 * \param[in] seed     Seed value.
 * \param[in] x        Pixel column (>= 0).
 * \param[in] y        Pixel row (>= 0).
 * \param[in] log2size log2 of the tile size in pixels.
 * \param[in] log2n    log2 of the cells each way (< log2size).
 * \param[in] jitter   8.8 multiplier of each point's offset (0..256).
 * \param[in] edges    8.8 multiplier of the blend toward cell edges.
 * \return A value in [0, 256) for edges in 0..256.
 */
static INLINE int rng_cells2d(uint32_t seed,
                              int      x,
                              int      y,
                              int      log2size,
                              int      log2n,
                              int      jitter,
                              int      edges)
{
  int shift, best, second;

  shift = 2 * (log2size - log2n) - 8; /* takes a cell size squared to 256 */
  (void) rng_cells2d_nearest(seed, x, y, log2size, log2n, jitter, 1, 0, &best,
                             &second);

  second -= best;
  best    = shift >= 0 ? best >> shift : best << -shift;
  second  = shift >= 0 ? second >> shift : second << -shift;
  best    = MIN(best, 255);
  second  = MIN(second, 255);
  return best + ((second - best) * edges >> 8);
}

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* UTILS_RNG_H */
