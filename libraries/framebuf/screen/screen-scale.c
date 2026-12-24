/* framebuf/screen/screen-scale.c -- coordinates of scaled bitmaps */

#include <assert.h>
#include <limits.h>
#include <stdint.h>

#include "base/utils.h"

#include "framebuf/screen.h"

/* ----------------------------------------------------------------------- */

size2d_t screen_scaled_size(size2d_t size, const screen_scale_t *scale)
{
  int64_t w, h;

  assert(scale->xmul > 0 && scale->xdiv > 0);
  assert(scale->ymul > 0 && scale->ydiv > 0);

  w = ((int64_t) size.w * scale->xmul + scale->xdiv - 1) / scale->xdiv;
  h = ((int64_t) size.h * scale->ymul + scale->ydiv - 1) / scale->ydiv;

  return SIZE2D((int) MIN(w, (int64_t) INT_MAX),
                (int) MIN(h, (int64_t) INT_MAX));
}

int screen_scale_to_dst(int c, int mul, int div)
{
  int64_t n;

  assert(mul > 0 && div > 0);

  n = -((int64_t) c * mul);
  return (int) (-FLOOR_DIV(n, div));
}

int screen_scale_to_src(int d, int mul, int div)
{
  int64_t n;

  assert(mul > 0 && div > 0);

  n = (int64_t) d * div;
  return (int) FLOOR_DIV(n, mul);
}

void screen_scale_span(int c, int mul, int div, int *d0, int *d1)
{
  if (mul >= div)
  {
    *d0 = screen_scale_to_dst(c, mul, div);
    *d1 = screen_scale_to_dst(c + 1, mul, div);
  }
  else
  {
    *d0 = screen_scale_to_dst(c + 1, mul, div) - 1;
    *d1 = *d0 + 1;
  }
}

int screen_scale_centre(int c, int mul, int div)
{
  int d0, d1;

  screen_scale_span(c, mul, div, &d0, &d1);
  return d0 + (d1 - d0) / 2;
}
