/* framebuf/span/y8.c -- Y8 (8bpp grey) format plot methods */

#include <string.h>

#include "base/utils.h"

#include "framebuf/pixelfmt.h"

#include "framebuf/span.h"

#include "framebuf/span-y8.h"

/* One grey level per byte. Both sources of a blend are y8 bytes, as for the
 * deep formats (not colour_t, as for p8). The blend is the 8888 spans'
 * arithmetic on one channel, so a grey drawn here matches the luma of the
 * same grey drawn on a 32bpp screen exactly. */

/* the blend of s1 and s2 at alpha, already adjusted by Y8_ALPHA_PRE. 255
 * selects s2, as SPAN_ALL8888_BLEND_PIX does */
#define Y8_BLEND(s1, s2, a)                                                  \
  ((a) == 0 ? (s1) : (a) >= 255 ? (s2) :                                     \
   (unsigned char) (((s1) * (256 - (a)) + (s2) * (a)) >> 8))

/* map alpha 0..255 to 0..256, as SPAN_ALL8888_BLEND_PIX_PRE does */
#define Y8_ALPHA_PRE(alpha) ((alpha) + ((alpha) >= 128))

static void span_y8_copy(void *vdst, const void *vsrc, int length)
{
  memcpy(vdst, vsrc, (size_t) length);
}

/* "dst" is the row base and "first" the pixel index into it. "pixel" is a
 * grey level in its low byte. */
static void span_y8_fill(void          *vdst,
                         int            first,
                         pixelfmt_any_t pixel,
                         int            length)
{
  unsigned char *base;

  base = vdst;
  memset(base + first, (unsigned char) (pixel & 0xFF), (size_t) length);
}

static void span_y8_blendconst(void       *vdst,
                               const void *vsrc1,
                               const void *vsrc2,
                               int         length,
                               int         alpha,
                               const void *context)
{
  unsigned char       *pdst;
  const unsigned char *psrc1;
  const unsigned char *psrc2;
  int                  i;

  NOT_USED(context);

  pdst  = vdst;
  psrc1 = vsrc1;
  psrc2 = vsrc2;
  alpha = Y8_ALPHA_PRE(alpha);

  for (i = 0; i < length; i++)
    pdst[i] = Y8_BLEND(psrc1[i], psrc2[i], alpha);
}

static void span_y8_blendarray(void                *vdst,
                               const void          *vsrc1,
                               const void          *vsrc2,
                               int                  length,
                               const unsigned char *alphas)
{
  unsigned char       *pdst;
  const unsigned char *psrc1;
  const unsigned char *psrc2;
  int                  i;

  pdst  = vdst;
  psrc1 = vsrc1;
  psrc2 = vsrc2;

  for (i = 0; i < length; i++)
  {
    int alpha;

    alpha   = Y8_ALPHA_PRE(alphas[i]);
    pdst[i] = Y8_BLEND(psrc1[i], psrc2[i], alpha);
  }
}

const span_t span_y8 =
{
  pixelfmt_y8,
  span_y8_copy,
  span_y8_fill,
  span_y8_blendconst,
  span_y8_blendarray,
};
