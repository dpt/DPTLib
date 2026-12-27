/* utils/rng/test/rng-test.c -- tests for the stateless hash and noise */

#include <stdio.h>
#include <stdlib.h>

#include "base/utils.h"
#include "utils/rng.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

result_t rng_test(const char *resources)
{
  int      s;
  int      v;
  int      prev;
  int      y;
  int      x;
  uint32_t hash;
  int      near1, near2;
  int      far1, far2;

  NOT_USED(resources);

  if (rng_hash32(1, 2) != rng_hash32(1, 2) ||
      rng_hash32(1, 2) == rng_hash32(1, 3) ||
      rng_hash32(1, 2) == rng_hash32(2, 2))
  {
    printf("rng_hash32: not a stable, keyed hash\n");
    return result_TEST_FAILED;
  }

  /* noise hits each knot exactly, stays in range and moves smoothly: the
   * steepest smoothstep step is 1.5 / period of a knot gap of up to 511,
   * plus rounding */
  prev = rng_noise1d(7, 0, 16);
  for (s = 0; s < 16 * 64; s++)
  {
    v = rng_noise1d(7, s, 16);
    if (v < -256 || v >= 256 || abs(v - prev) > 511 * 3 / (2 * 16) + 2 ||
        (s % 16 == 0 && v != (int) (rng_hash32(7, s / 16) & 511) - 256))
    {
      printf("rng_noise1d: bad value %d at step %d\n", v, s);
      return result_TEST_FAILED;
    }
    prev = v;
  }

  /* 2-D noise on a 64-pixel tile of 8 x 4 cells: in range, hits each knot
   * exactly at a cell corner and repeats every tile */
  for (y = 0; y < 64; y++)
    for (x = 0; x < 64; x++)
    {
      v = rng_noise2d(7, x, y, 6, 3, 2);
      if (v < 0 || v >= 256 ||
          v != rng_noise2d(7, x + 64, y + 128, 6, 3, 2) ||
          (x % 8 == 0 && y % 16 == 0 &&
           v != (int) (rng_hash32(7, (y / 16) << 3 | x / 8) & 255)))
      {
        printf("rng_noise2d: bad value %d at %d,%d\n", v, x, y);
        return result_TEST_FAILED;
      }
    }

  /* fractal noise: one octave is plain noise; more stay in range and tile */
  for (y = 0; y < 64; y++)
    for (x = 0; x < 64; x++)
    {
      v = rng_fbm2d(7, x, y, 6, 2, 1);
      if (v != rng_noise2d(7 + 2, x, y, 6, 2, 2))
      {
        printf("rng_fbm2d: one octave %d is not noise at %d,%d\n", v, x, y);
        return result_TEST_FAILED;
      }
      v = rng_fbm2d(7, x, y, 6, 1, 8);
      if (v < 0 || v >= 256 || v != rng_fbm2d(7, x + 64, y + 64, 6, 1, 8))
      {
        printf("rng_fbm2d: bad value %d at %d,%d\n", v, x, y);
        return result_TEST_FAILED;
      }
    }

  /* cell noise on a 64-pixel tile of 4 x 4 cells: in range, tiles, and with
   * no jitter is zero at each cell's centre */
  for (y = 0; y < 64; y++)
    for (x = 0; x < 64; x++)
    {
      v = rng_cells2d(7, x, y, 6, 2, 256, 128);
      if (v < 0 || v >= 256 ||
          v != rng_cells2d(7, x + 64, y + 128, 6, 2, 256, 128) ||
          (x % 16 == 8 && y % 16 == 8 && rng_cells2d(7, x, y, 6, 2, 0, 0)))
      {
        printf("rng_cells2d: bad value %d at %d,%d\n", v, x, y);
        return result_TEST_FAILED;
      }
    }

  /* the nearest points: a reach of 2 finds the same two as a wider search,
   * by either measure, and they tile */
  for (y = 0; y < 64; y++)
    for (x = 0; x < 64; x++)
      for (s = 0; s < 2; s++)
      {
        hash = rng_cells2d_nearest(7, x, y, 6, 2, 256, 2, s, &near1, &near2);
        if (near1 > near2 ||
            hash != rng_cells2d_nearest(7, x, y, 6, 2, 256, 4, s, &far1,
                                        &far2) ||
            near1 != far1 || near2 != far2 ||
            hash != rng_cells2d_nearest(7, x + 64, y + 128, 6, 2, 256, 2, s,
                                        &far1, &far2) ||
            near1 != far1 || near2 != far2)
        {
          printf("rng_cells2d_nearest: bad distances %d, %d at %d,%d\n",
                 near1, near2, x, y);
          return result_TEST_FAILED;
        }
      }

  return result_TEST_PASSED;
}
