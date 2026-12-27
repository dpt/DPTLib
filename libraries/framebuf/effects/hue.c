/* framebuf/effects/hue.c -- hue, saturation and lightness effect */

#include <math.h>
#include <stdint.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"

#include "framebuf/effects.h"

#include "impl.h"

/* ----------------------------------------------------------------------- */

/* Make the 16.16 matrix that turns a colour about the grey axis, then scales
 * its distance from its luma. Each row sums to exactly 65536, so greys keep
 * their level. */
static void hue_matrix(int hue, int saturation, int m[3][3])
{
  /* EFFECTS_LUMA's weights */
  static const double luma[3] =
  {
    19595 / 65536.0, 38470 / 65536.0, 7471 / 65536.0
  };

  double angle, c, s, scale;
  double turn[3]; /* the first row; each other row is the last moved right */
  int    row, col, k;
  double grey;

  angle   = hue * (3.14159265358979323846 / 180.0);
  c       = (1.0 - cos(angle)) / 3.0;
  s       = sin(angle) / sqrt(3.0);
  scale   = saturation / 100.0;
  turn[0] = cos(angle) + c;
  turn[1] = c - s;
  turn[2] = c + s;

  for (col = 0; col < 3; col++)
  {
    grey = 0.0; /* how much of this channel is in the turned colour's luma */
    for (k = 0; k < 3; k++)
      grey += luma[k] * turn[(col - k + 3) % 3];

    for (row = 0; row < 3; row++)
      m[row][col] = (int) floor((grey + (turn[(col - row + 3) % 3] - grey) *
                                 scale) * 65536.0 + 0.5);
  }

  for (row = 0; row < 3; row++)
    m[row][row] += 65536 - (m[row][0] + m[row][1] + m[row][2]);
}

result_t effects_hue_apply(const bitmap_t *src,
                           bitmap_t       *dst,
                           int             hue,
                           int             saturation,
                           int             lightness)
{
  result_t         rc;
  effects_layout_t layout;
  unsigned int     amask;
  int              m[3][3];
  int              light;
  int              x, y;
  const uint32_t  *sp;
  uint32_t        *dp;
  uint32_t         px;
  int              r, g, b;
  int              i, v;
  uint32_t         out[3];

  rc = effects__check(src, dst, &layout);
  if (rc != result_OK)
    return rc;

  amask = EFFECTS_ALPHA_MASK(&layout);
  hue_matrix(hue % 360, CLAMP(saturation, 0, effects_hue_MAX_SATURATION), m);
  light = CLAMP(lightness, -100, 100) * 256 / 100;

  for (y = 0; y < src->size.h; y++)
  {
    sp = EFFECTS_ROW(src, y);
    dp = EFFECTS_ROW(dst, y);

    for (x = 0; x < src->size.w; x++)
    {
      px = sp[x];
      r  = (px >> layout.r) & 0xFF;
      g  = (px >> layout.g) & 0xFF;
      b  = (px >> layout.b) & 0xFF;

      for (i = 0; i < 3; i++)
      {
        v      = (m[i][0] * r + m[i][1] * g + m[i][2] * b + 32768) >> 16;
        v      = CLAMP(v, 0, 255);
        v     += (light > 0 ? 255 - v : v) * light >> 8;
        out[i] = (uint32_t) v;
      }

      dp[x] = (out[0] << layout.r) | (out[1] << layout.g) |
              (out[2] << layout.b) | (px & amask);
    }
  }

  return result_OK;
}
