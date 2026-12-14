/* framebuf/effects/blend.c -- alpha blending between two bitmaps */

#include <stdint.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"

#include "framebuf/effects.h"

#include "impl.h"

/* ----------------------------------------------------------------------- */

static result_t blend(const bitmap_t *a,
                      const bitmap_t *b,
                      bitmap_t       *dst,
                      int             alpha)
{
  result_t         rc;
  effects_layout_t layout;
  int              calpha; /* complement of alpha */
  int              x, y;

  rc = effects__check(a, dst, &layout);
  if (rc != result_OK)
    return rc;

  rc = effects__check(a, b, &layout);
  if (rc != result_OK)
    return rc;

  calpha = 256 - alpha;

  for (y = 0; y < a->size.h; y++)
  {
    const uint32_t *ap;
    const uint32_t *bp;
    uint32_t       *dp;

    ap = EFFECTS_ROW(a, y);
    bp = EFFECTS_ROW(b, y);
    dp = EFFECTS_ROW(dst, y);

    for (x = 0; x < a->size.w; x++)
    {
      uint32_t out;
      int      shift;

      out = 0;
      for (shift = 0; shift < 32; shift += 8)
      {
        uint32_t ca;
        uint32_t cb;
        int      v;

        ca = (ap[x] >> shift) & 0xFF;
        cb = (bp[x] >> shift) & 0xFF;

        v = ((int) ca * calpha + (int) cb * alpha) >> 8;
        out |= (uint32_t) CLAMP(v, 0, 255) << shift;
      }

      dp[x] = out;
    }
  }

  return result_OK;
}

/* ----------------------------------------------------------------------- */

result_t effects_blend(const bitmap_t *a,
                       const bitmap_t *b,
                       bitmap_t       *dst,
                       int             alpha)
{
  return blend(a, b, dst, CLAMP(alpha, 0, 256));
}

result_t effects_blend_extrapolate(const bitmap_t *a,
                                   const bitmap_t *b,
                                   bitmap_t       *dst,
                                   int             alpha)
{
  return blend(a, b, dst, CLAMP(alpha, -256, 512));
}

/* v / 255, rounded, for v in 0..255*255, without a divide */
#define DIV255(v) (((v) + 128 + (((v) + 128) >> 8)) >> 8)

result_t effects_blend_mask(const bitmap_t *a,
                            const bitmap_t *b,
                            const bitmap_t *mask,
                            bitmap_t       *dst)
{
  result_t         rc;
  effects_layout_t layout;
  int              x, y;
  const uint32_t  *ap;
  const uint32_t  *bp;
  const uint8_t   *mp;
  uint32_t        *dp;
  unsigned int     k;
  uint32_t         out;
  int              shift;

  rc = effects__check(a, dst, &layout);
  if (rc != result_OK)
    return rc;

  rc = effects__check(a, b, &layout);
  if (rc != result_OK)
    return rc;

  if (mask->format != pixelfmt_y8 ||
      mask->size.w != a->size.w ||
      mask->size.h != a->size.h)
    return result_BAD_ARG;

  for (y = 0; y < a->size.h; y++)
  {
    ap = EFFECTS_ROW(a, y);
    bp = EFFECTS_ROW(b, y);
    mp = (const uint8_t *) mask->base + (size_t) y * mask->rowbytes;
    dp = EFFECTS_ROW(dst, y);

    for (x = 0; x < a->size.w; x++)
    {
      k = mp[x];
      if (k == 0)
      {
        dp[x] = ap[x];
        continue;
      }
      if (k == 255)
      {
        dp[x] = bp[x];
        continue;
      }

      out = 0;
      for (shift = 0; shift < 32; shift += 8)
        out |= (uint32_t) DIV255(((ap[x] >> shift) & 0xFF) * (255 - k) +
                                 ((bp[x] >> shift) & 0xFF) * k) << shift;
      dp[x] = out;
    }
  }

  return result_OK;
}
