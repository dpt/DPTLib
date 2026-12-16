/* framebuf/effects/invert.c -- invert effect */

#include <stddef.h>
#include <stdint.h>

#include "base/result.h"
#include "framebuf/bitmap.h"

#include "framebuf/effects.h"

#include "impl.h"

/* ----------------------------------------------------------------------- */

static result_t invert_y8(const bitmap_t *src, bitmap_t *dst)
{
  int            x, y;
  const uint8_t *sp;
  uint8_t       *dp;

  if (src->base == NULL || dst == NULL || dst->base == NULL ||
      dst->format != pixelfmt_y8 ||
      dst->size.w != src->size.w || dst->size.h != src->size.h)
    return result_BAD_ARG;

  for (y = 0; y < src->size.h; y++)
  {
    sp = (const uint8_t *) src->base + (size_t) y * src->rowbytes;
    dp = (uint8_t *) dst->base + (size_t) y * dst->rowbytes;
    for (x = 0; x < src->size.w; x++)
      dp[x] = (uint8_t) (255 - sp[x]);
  }

  return result_OK;
}

result_t effects_invert_apply(const bitmap_t *src, bitmap_t *dst)
{
  result_t         rc;
  effects_layout_t layout;
  uint32_t         cmask;
  int              x, y;
  const uint32_t  *sp;
  uint32_t        *dp;

  if (src != NULL && src->format == pixelfmt_y8)
    return invert_y8(src, dst);

  rc = effects__check(src, dst, &layout);
  if (rc != result_OK)
    return rc;

  cmask = ~EFFECTS_ALPHA_MASK(&layout);

  for (y = 0; y < src->size.h; y++)
  {
    sp = EFFECTS_ROW(src, y);
    dp = EFFECTS_ROW(dst, y);
    for (x = 0; x < src->size.w; x++)
      dp[x] = sp[x] ^ cmask;
  }

  return result_OK;
}
