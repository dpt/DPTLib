/* framebuf/bitmap/bitmap.c */

#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "framebuf/bitmap.h"
#include "framebuf/pixelmap.h"
#include "framebuf/span-registry.h"

#include "rle.h"

result_t bitmap_init(const alloc_t  *alloc,
                     bitmap_t       *bm,
                     size2d_t        size,
                     pixelfmt_t      fmt,
                     int             rowbytes,
                     const colour_t *palette,
                     void           *base)
{
  assert(bm);

  bm->size     = size;
  bm->format   = fmt;
  bm->rowbytes = rowbytes;
  bm->palette  = NULL;
  bm->span     = spanregistry_get(fmt);
  bm->base     = base;

  return bitmap_set_palette(alloc, bm, palette);
}

result_t bitmap_create(const alloc_t  *alloc,
                       bitmap_t       *bm,
                       size2d_t        size,
                       pixelfmt_t      fmt,
                       const colour_t *palette)
{
  result_t rc;
  int      rowbytes;
  size_t   bytes;
  void    *pixels;

  assert(bm);

  if (alloc == NULL)
    alloc = &alloc_default;

  if (size.w <= 0 || size.h <= 0)
    return result_BAD_ARG;

  rowbytes = ((size.w << pixelfmt_log2bpp(fmt)) + 7) >> 3;
  bytes    = (size_t) rowbytes * (size_t) size.h;
  pixels   = alloc->malloc(bytes);
  if (pixels == NULL)
    return result_OOM;

  memset(pixels, 0, bytes);
  rc = bitmap_init(alloc, bm, size, fmt, rowbytes, palette, pixels);
  if (rc != result_OK)
  {
    alloc->free(pixels);
    bm->base = NULL;
  }

  return rc;
}

void bitmap_destroy(const alloc_t *alloc, bitmap_t *bm)
{
  if (bm == NULL)
    return;

  if (alloc == NULL)
    alloc = &alloc_default;

  alloc->free(bm->base);
  alloc->free(bm->palette);
  alloc->free(bm);
}

result_t bitmap_set_palette(const alloc_t  *alloc,
                            bitmap_t       *bm,
                            const colour_t *palette)
{
  int       log2bpp;
  int       nentries;
  colour_t *pal;

  assert(bm);

  if (alloc == NULL)
    alloc = &alloc_default;

  log2bpp = pixelfmt_log2bpp(bm->format);
  if (log2bpp > 3)
    return result_OK; /* no palette for this format */

  if (palette == NULL)
  {
    alloc->free(bm->palette);
    bm->palette = NULL;
    return result_OK;
  }

  nentries = 1 << (1 << log2bpp);

  /* the entry count is fixed by the format, so an existing buffer is always
   * the right size to reuse */
  pal = bm->palette;
  if (pal == NULL)
  {
    pal = alloc->malloc(nentries * sizeof(*pal));
    if (pal == NULL)
      return result_OOM;
  }

  memcpy(pal, palette, nentries * sizeof(*pal));
  bm->palette = pal;

  return result_OK;
}

void bitmap_clear(bitmap_t *bm, colour_t colour)
{
  int            log2bpp;
  pixelfmt_any_t px;
  int            x,y;

  assert(bm);

  if (pixelfmt_is_rle(bm->format))
  {
    assert(!"bitmap_clear on compressed bitmap");
    return;
  }

  log2bpp = pixelfmt_log2bpp(bm->format);
  px = colour_to_pixel(bm->palette,
                       bm->palette ? 1 << (1 << log2bpp) : 0,
                       colour,
                       bm->format);

  switch (log2bpp)
  {
  case 0: /* 1bpp */
  case 1: /* 2bpp */
  case 2: /* 4bpp */
  case 3: /* 8bpp */
    switch (log2bpp)
    {
    case 0: px *= 0xFF; break;
    case 1: px *= 0x55; break;
    case 2: px *= 0x11; break;
    case 3: px *= 0x01; break;
    }
    memset(bm->base, px, bm->rowbytes * bm->size.h);
    break;

  case 4: /* 16bpp - pixels are shorts */
  {
    unsigned short *pixels16;

    for (y = 0; y < bm->size.h; y++)
    {
      pixels16 = (unsigned short *) ((char *) bm->base + y * bm->rowbytes);
      for (x = 0; x < bm->size.w; x++)
        *pixels16++ = (unsigned short) px;
    }
  }
    break;

  case 5: /* 32bpp - pixels are ints */
  {
    /* if all bytes of 'px' are the same, use memset() */
    if (px == (px & 0xFF) * 0x01010101u)
    {
      memset(bm->base, px, bm->rowbytes * bm->size.h);
    }
    else
    {
      pixelfmt_any32_t *pixels;

      pixels = bm->base;
      for (y = 0; y < bm->size.h; y++)
      {
        for (x = 0; x < bm->size.w; x++)
          *pixels++ = px;
        pixels += bm->rowbytes / sizeof(*pixels) - bm->size.w;
      }
    }
  }
    break;

  default:
    assert(0);
    return; /* not implemented */
  }
}

/* Pixel loop only: `dst` must already be initialised (size, format, rowbytes,
 * base) by the caller, e.g. by \ref bmconv_p4_to_bgrx8888 or by a caller
 * reusing a persistent buffer via \ref bitmap_convert_into. */
static result_t bmconv_p4_to_bgrx8888_into(const bitmap_t *src,
                                           bitmap_t       *dst)
{
  const pixelmap_t          *pm;
  const pixelfmt_bgrx8888_t *map;
  pixelfmt_bgrx8888_t       *outpixels;
  const unsigned char       *inrow;
  int                        x, y;
  unsigned char              b;

  assert(src);
  assert(src->palette);

  /* cached p4-palette -> bgrx8888 expansion table (built once, shared across
   * conversions of the same palette) */
  pm = pixelmap_get(pixelfmt_p4, pixelfmt_bgrx8888, src->palette, 16);
  if (pm == NULL)
    return result_NOT_SUPPORTED;
  map = (const pixelfmt_bgrx8888_t *) pm->entries;

  outpixels = dst->base;
  inrow = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    /* a byte (two pixels, low nibble first) at a time, then any odd last
     * pixel; row padding in src->rowbytes is respected */
    for (x = 0; x + 1 < src->size.w; x += 2)
    {
      b = inrow[x >> 1];
      *outpixels++ = map[b & 0xF];
      *outpixels++ = map[b >> 4];
    }
    if (x < src->size.w)
      *outpixels++ = map[inrow[x >> 1] & 0xF];
    inrow += src->rowbytes;
  }

  return result_OK;
}

static result_t bmconv_p4_to_bgrx8888(const alloc_t  *alloc,
                                      const bitmap_t *src,
                                      bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t            *dst;
  pixelfmt_bgrx8888_t *outpixels;

  outpixels = alloc->malloc(src->size.w * sizeof(pixelfmt_bgrx8888_t) * src->size.h); // rowbytes rounding needed?
  if (outpixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(outpixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc,
                   dst,
                   src->size,
                   pixelfmt_bgrx8888,
                   src->size.w * sizeof(pixelfmt_bgrx8888_t),
                   NULL,
                   outpixels);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  rc = bmconv_p4_to_bgrx8888_into(src, dst);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;

  return rc;
}

/* As bmconv_p4_to_bgrx8888_into but for 8bpp paletted: one index per byte, so
 * the inner loop is a plain byte read and table lookup. 'fmt' is
 * pixelfmt_bgrx8888, or pixelfmt_bgra8888 to keep the palette's alpha. */
static result_t bmconv_p8_to_bgrx8888_into(const bitmap_t *src,
                                           pixelfmt_t      fmt,
                                           bitmap_t       *dst)
{
  const pixelmap_t          *pm;
  const pixelfmt_bgrx8888_t *map;
  pixelfmt_bgrx8888_t       *outpixels;
  const unsigned char       *inrow;
  int                        x, y;

  assert(src);
  assert(src->palette);

  pm = pixelmap_get(pixelfmt_p8, fmt, src->palette, 256);
  if (pm == NULL)
    return result_NOT_SUPPORTED;
  map = (const pixelfmt_bgrx8888_t *) pm->entries;

  outpixels = dst->base;
  inrow = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    for (x = 0; x < src->size.w; x++)
      *outpixels++ = map[inrow[x]];
    inrow += src->rowbytes;
  }

  return result_OK;
}

static result_t bmconv_p8_to_bgrx8888(const alloc_t  *alloc,
                                      const bitmap_t *src,
                                      pixelfmt_t      fmt,
                                      bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t            *dst;
  pixelfmt_bgrx8888_t *outpixels;

  outpixels = alloc->malloc(src->size.w * sizeof(pixelfmt_bgrx8888_t) *
                            src->size.h);
  if (outpixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(outpixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc,
                   dst,
                   src->size,
                   fmt,
                   src->size.w * sizeof(pixelfmt_bgrx8888_t),
                   NULL,
                   outpixels);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  rc = bmconv_p8_to_bgrx8888_into(src, fmt, dst);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;

  return rc;
}

/* As bmconv_p8_to_bgrx8888 but into rgbx8888 -- for a caller wanting the
 * R,G,B,A/X byte order documented on bitmap_load_png(), rather than the
 * SDL-display byte order the *_to_bgrx8888 family targets. 'fmt' is
 * pixelfmt_rgbx8888, or pixelfmt_rgba8888 to keep the palette's alpha. */
static result_t bmconv_p8_to_rgbx8888_into(const bitmap_t *src,
                                           pixelfmt_t      fmt,
                                           bitmap_t       *dst)
{
  const pixelmap_t          *pm;
  const pixelfmt_rgbx8888_t *map;
  pixelfmt_rgbx8888_t       *outpixels;
  const unsigned char       *inrow;
  int                        x, y;

  assert(src);
  assert(src->palette);

  pm = pixelmap_get(pixelfmt_p8, fmt, src->palette, 256);
  if (pm == NULL)
    return result_NOT_SUPPORTED;
  map = (const pixelfmt_rgbx8888_t *) pm->entries;

  outpixels = dst->base;
  inrow = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    for (x = 0; x < src->size.w; x++)
      *outpixels++ = map[inrow[x]];
    inrow += src->rowbytes;
  }

  return result_OK;
}

static result_t bmconv_p8_to_rgbx8888(const alloc_t  *alloc,
                                      const bitmap_t *src,
                                      pixelfmt_t      fmt,
                                      bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t            *dst;
  pixelfmt_rgbx8888_t *outpixels;

  outpixels = alloc->malloc(src->size.w * sizeof(pixelfmt_rgbx8888_t) *
                            src->size.h);
  if (outpixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(outpixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc,
                   dst,
                   src->size,
                   fmt,
                   src->size.w * sizeof(pixelfmt_rgbx8888_t),
                   NULL,
                   outpixels);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  rc = bmconv_p8_to_rgbx8888_into(src, fmt, dst);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;

  return rc;
}

/* As bmconv_p4_to_bgrx8888 but for 1bpp paletted, packed LSB-first (bit 0 is
 * the leftmost pixel) to match the screen p1 plot helpers. */
static result_t bmconv_p1_to_bgrx8888_into(const bitmap_t *src,
                                           bitmap_t       *dst)
{
  const pixelmap_t          *pm;
  const pixelfmt_bgrx8888_t *map;
  pixelfmt_bgrx8888_t       *outpixels;
  const unsigned char       *inrow;
  int                        x, y;

  assert(src);
  assert(src->palette);

  pm = pixelmap_get(pixelfmt_p1, pixelfmt_bgrx8888, src->palette, 2);
  if (pm == NULL)
    return result_NOT_SUPPORTED;
  map = (const pixelfmt_bgrx8888_t *) pm->entries;

  outpixels = dst->base;
  inrow = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    for (x = 0; x < src->size.w; x++)
      *outpixels++ = map[(inrow[x >> 3] >> (x & 7)) & 1];
    inrow += src->rowbytes;
  }

  return result_OK;
}

static result_t bmconv_p1_to_bgrx8888(const alloc_t  *alloc,
                                      const bitmap_t *src,
                                      bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t            *dst;
  pixelfmt_bgrx8888_t *outpixels;

  outpixels = alloc->malloc(src->size.w * sizeof(pixelfmt_bgrx8888_t) *
                            src->size.h);
  if (outpixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(outpixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc,
                   dst,
                   src->size,
                   pixelfmt_bgrx8888,
                   src->size.w * sizeof(pixelfmt_bgrx8888_t),
                   NULL,
                   outpixels);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  rc = bmconv_p1_to_bgrx8888_into(src, dst);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;

  return rc;
}

/* As bmconv_p1_to_bgrx8888 but for 2bpp paletted, packed LSB-first (bits 1..0
 * are the leftmost pixel) to match the screen p2 plot helpers. */
static result_t bmconv_p2_to_bgrx8888_into(const bitmap_t *src,
                                           bitmap_t       *dst)
{
  const pixelmap_t          *pm;
  const pixelfmt_bgrx8888_t *map;
  pixelfmt_bgrx8888_t       *outpixels;
  const unsigned char       *inrow;
  int                        x, y;

  assert(src);
  assert(src->palette);

  pm = pixelmap_get(pixelfmt_p2, pixelfmt_bgrx8888, src->palette, 4);
  if (pm == NULL)
    return result_NOT_SUPPORTED;
  map = (const pixelfmt_bgrx8888_t *) pm->entries;

  outpixels = dst->base;
  inrow = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    for (x = 0; x < src->size.w; x++)
      *outpixels++ = map[(inrow[x >> 2] >> ((x & 3) << 1)) & 3];
    inrow += src->rowbytes;
  }

  return result_OK;
}

static result_t bmconv_p2_to_bgrx8888(const alloc_t  *alloc,
                                      const bitmap_t *src,
                                      bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t            *dst;
  pixelfmt_bgrx8888_t *outpixels;

  outpixels = alloc->malloc(src->size.w * sizeof(pixelfmt_bgrx8888_t) *
                            src->size.h);
  if (outpixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(outpixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc,
                   dst,
                   src->size,
                   pixelfmt_bgrx8888,
                   src->size.w * sizeof(pixelfmt_bgrx8888_t),
                   NULL,
                   outpixels);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  rc = bmconv_p2_to_bgrx8888_into(src, dst);
  if (rc)
  {
    alloc->free(outpixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;

  return rc;
}

/* Expand a p1, p2 or p4 bitmap to rgbx8888 by way of a temporary p8 copy, so
 * the three narrow formats share bmconv_p8_to_rgbx8888 rather than each
 * needing a converter of their own. All three pack the leftmost pixel in the
 * low bits. 'fmt' is as for bmconv_p8_to_rgbx8888. */
static result_t bmconv_packed_to_rgbx8888(const alloc_t  *alloc,
                                          const bitmap_t *src,
                                          pixelfmt_t      fmt,
                                          bitmap_t      **pdst)
{
  result_t             rc;
  bitmap_t             tmp;
  colour_t             pal[256];
  unsigned char       *idx;
  unsigned char       *out;
  const unsigned char *row;
  int                  log2bpp;
  int                  x, y;

  log2bpp = pixelfmt_log2bpp(src->format);

  idx = alloc->malloc((size_t) src->size.w * src->size.h);
  if (idx == NULL)
    return result_OOM;

  out = idx;
  for (y = 0; y < src->size.h; y++)
  {
    row = (const unsigned char *) src->base + y * src->rowbytes;
    for (x = 0; x < src->size.w; x++)
    {
      switch (log2bpp)
      {
      case 0:
        *out++ = (row[x >> 3] >> (x & 7)) & 1;
        break;
      case 1:
        *out++ = (row[x >> 2] >> (2 * (x & 3))) & 3;
        break;
      default:
        *out++ = (row[x >> 1] >> ((x & 1) * 4)) & 0xF;
        break;
      }
    }
  }

  /* only 1 << (1 << log2bpp) entries are real; the rest pad out the 256 a p8
   * bitmap expects */
  memset(pal, 0, sizeof(pal));
  memcpy(pal, src->palette, sizeof(pal[0]) << (1 << log2bpp));

  rc = bitmap_init(alloc, &tmp, src->size, pixelfmt_p8, src->size.w, pal,
                   idx);
  if (rc == result_OK)
  {
    rc = bmconv_p8_to_rgbx8888(alloc, &tmp, fmt, pdst);
    alloc->free(tmp.palette);
  }
  alloc->free(idx);

  return rc;
}

static int bitmap_rb_order(pixelfmt_t fmt);

/* y8 to any 32bpp format: each grey becomes an opaque grey. The four
 * formats agree on that word, since r == g == b. */
static result_t bmconv_y8_to_32_into(const bitmap_t *src, bitmap_t *dst)
{
  const unsigned char *inrow;
  unsigned char       *outrow;
  pixelfmt_rgba8888_t *out;
  unsigned int         v;
  int                  x, y;

  inrow  = src->base;
  outrow = dst->base;
  for (y = 0; y < src->size.h; y++)
  {
    out = (pixelfmt_rgba8888_t *) outrow;
    for (x = 0; x < src->size.w; x++)
    {
      v      = inrow[x];
      out[x] = 0xFF000000u | (v << 16) | (v << 8) | v;
    }
    inrow  += src->rowbytes;
    outrow += dst->rowbytes;
  }

  return result_OK;
}

/* Any 32bpp format to y8: each pixel becomes its luma, as
 * colour_get_luma. Alpha is dropped. */
static result_t bmconv_32_to_y8_into(const bitmap_t *src, bitmap_t *dst)
{
  const unsigned char       *inrow;
  unsigned char             *outrow;
  const pixelfmt_rgba8888_t *in;
  int                        rshift, bshift;
  pixelfmt_rgba8888_t        px;
  unsigned int               r, g, b;
  int                        x, y;

  if (bitmap_rb_order(src->format) == 1)
  {
    rshift = 16;
    bshift = 0;
  }
  else
  {
    rshift = 0;
    bshift = 16;
  }

  inrow  = src->base;
  outrow = dst->base;
  for (y = 0; y < src->size.h; y++)
  {
    in = (const pixelfmt_rgba8888_t *) inrow;
    for (x = 0; x < src->size.w; x++)
    {
      px        = in[x];
      r         = (px >> rshift) & 0xFFu;
      g         = (px >> 8) & 0xFFu;
      b         = (px >> bshift) & 0xFFu;
      outrow[x] = (unsigned char) ((77 * r + 150 * g + 29 * b) >> 8);
    }
    inrow  += src->rowbytes;
    outrow += dst->rowbytes;
  }

  return result_OK;
}

/* Allocate a "newfmt" bitmap the size of "src" and convert into it through
 * bitmap_convert_into. */
static result_t bmconv_alloc_into(const alloc_t  *alloc,
                                  const bitmap_t *src,
                                  pixelfmt_t      newfmt,
                                  bitmap_t      **pdst)
{
  result_t  rc;
  size_t    rowbytes;
  void     *pixels;
  bitmap_t *dst;

  rowbytes = (size_t) src->size.w << (pixelfmt_log2bpp(newfmt) - 3);

  pixels = alloc->malloc(rowbytes * src->size.h);
  if (pixels == NULL)
    return result_OOM;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
  {
    alloc->free(pixels);
    return result_OOM;
  }

  rc = bitmap_init(alloc, dst, src->size, newfmt, (int) rowbytes, NULL,
                   pixels);
  if (rc == result_OK)
    rc = bitmap_convert_into(src, newfmt, dst);
  if (rc != result_OK)
  {
    alloc->free(pixels);
    alloc->free(dst);
    return rc;
  }

  *pdst = dst;
  return result_OK;
}

/* Deep to deep: a copy, put through bitmap_convert_in_place, which refuses
 * anything but the 32bpp formats. */
static result_t bmconv_deep(const alloc_t  *alloc,
                            const bitmap_t *src,
                            pixelfmt_t      newfmt,
                            bitmap_t      **pdst)
{
  result_t  rc;
  bitmap_t *dst;

  dst = alloc->malloc(sizeof(*dst));
  if (dst == NULL)
    return result_OOM;

  rc = bitmap_clone(alloc, src, dst);
  if (rc != result_OK)
  {
    alloc->free(dst);
    return rc;
  }

  rc = bitmap_convert_in_place(dst, newfmt);
  if (rc != result_OK)
  {
    bitmap_destroy(alloc, dst);
    return rc;
  }

  *pdst = dst;
  return result_OK;
}

result_t bitmap_convert(const alloc_t  *alloc,
                        const bitmap_t *src,
                        pixelfmt_t      newfmt,
                        bitmap_t      **dst)
{
  *dst = NULL;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (pixelfmt_is_rle(src->format))
    return result_NOT_SUPPORTED;

  switch (src->format)
  {
  case pixelfmt_p1:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p1_to_bgrx8888(alloc, src, dst);

    case pixelfmt_rgbx8888:
    case pixelfmt_rgba8888:
      return bmconv_packed_to_rgbx8888(alloc, src, newfmt, dst);

    default:
      return result_NOT_SUPPORTED;
    }
    break;

  case pixelfmt_p2:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p2_to_bgrx8888(alloc, src, dst);

    case pixelfmt_rgbx8888:
    case pixelfmt_rgba8888:
      return bmconv_packed_to_rgbx8888(alloc, src, newfmt, dst);

    default:
      return result_NOT_SUPPORTED;
    }
    break;

  case pixelfmt_p4:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p4_to_bgrx8888(alloc, src, dst);

    case pixelfmt_rgbx8888:
    case pixelfmt_rgba8888:
      return bmconv_packed_to_rgbx8888(alloc, src, newfmt, dst);

    default:
      return result_NOT_SUPPORTED;
    }
    break;

  case pixelfmt_p8:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
    case pixelfmt_bgra8888:
      return bmconv_p8_to_bgrx8888(alloc, src, newfmt, dst);

    case pixelfmt_rgbx8888:
    case pixelfmt_rgba8888:
      return bmconv_p8_to_rgbx8888(alloc, src, newfmt, dst);

    default:
      return result_NOT_SUPPORTED;
    }
    break;

  case pixelfmt_y8:
    if (bitmap_rb_order(newfmt) < 0)
      return result_NOT_SUPPORTED;
    return bmconv_alloc_into(alloc, src, newfmt, dst);

  default:
    if (newfmt == pixelfmt_y8)
    {
      if (bitmap_rb_order(src->format) < 0)
        return result_NOT_SUPPORTED;
      return bmconv_alloc_into(alloc, src, newfmt, dst);
    }
    return bmconv_deep(alloc, src, newfmt, dst);
  }
}

/* Deep 16bpp (rgb565 or rgbx5551) to bgrx8888. Channels widen by bit
 * replication so full-scale 31 or 63 maps to 255. */
static result_t bmconv_16_to_bgrx8888_into(const bitmap_t *src,
                                           bitmap_t       *dst)
{
  pixelfmt_bgrx8888_t  *outpixels;
  const unsigned char  *inrow;
  const unsigned short *in;
  unsigned int          px;
  unsigned int          r, g, b;
  int                   is565;
  int                   x, y;

  assert(src);

  is565     = (src->format == pixelfmt_rgb565);
  outpixels = dst->base;
  inrow     = src->base;
  for (y = 0; y < src->size.h; y++)
  {
    in = (const unsigned short *) inrow;
    for (x = 0; x < src->size.w; x++)
    {
      px = in[x];
      if (is565)
      {
        r = PIXELFMT_Rxx565(px);
        g = PIXELFMT_xGx565(px);
        b = PIXELFMT_xxB565(px);
        g = (g << 2) | (g >> 4);
      }
      else
      {
        r = PIXELFMT_Rxxx5551(px);
        g = PIXELFMT_xGxx5551(px);
        b = PIXELFMT_xxBx5551(px);
        g = (g << 3) | (g >> 2);
      }
      r = (r << 3) | (r >> 2);
      b = (b << 3) | (b >> 2);
      *outpixels++ = PIXELFMT_MAKE_BGRX8888(r, g, b);
    }
    inrow += src->rowbytes;
  }

  return result_OK;
}

result_t bitmap_convert_into(const bitmap_t *src,
                             pixelfmt_t      newfmt,
                             bitmap_t       *dst)
{
  if (pixelfmt_is_rle(src->format))
    return result_NOT_SUPPORTED;

  switch (src->format)
  {
  case pixelfmt_rgb565:
  case pixelfmt_rgbx5551:
    if (newfmt != pixelfmt_bgrx8888)
      return result_NOT_SUPPORTED;
    return bmconv_16_to_bgrx8888_into(src, dst);

  case pixelfmt_p1:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p1_to_bgrx8888_into(src, dst);

    default:
      return result_NOT_SUPPORTED;
    }

  case pixelfmt_p2:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p2_to_bgrx8888_into(src, dst);

    default:
      return result_NOT_SUPPORTED;
    }

  case pixelfmt_p4:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
      return bmconv_p4_to_bgrx8888_into(src, dst);

    default:
      return result_NOT_SUPPORTED;
    }

  case pixelfmt_p8:
    switch (newfmt)
    {
    case pixelfmt_bgrx8888:
    case pixelfmt_bgra8888:
      return bmconv_p8_to_bgrx8888_into(src, newfmt, dst);

    case pixelfmt_rgbx8888:
    case pixelfmt_rgba8888:
      return bmconv_p8_to_rgbx8888_into(src, newfmt, dst);

    default:
      return result_NOT_SUPPORTED;
    }

  case pixelfmt_y8:
    if (bitmap_rb_order(newfmt) < 0)
      return result_NOT_SUPPORTED;
    return bmconv_y8_to_32_into(src, dst);

  default:
    if (newfmt == pixelfmt_y8 && bitmap_rb_order(src->format) >= 0)
      return bmconv_32_to_y8_into(src, dst);
    return result_NOT_SUPPORTED;
  }
}

/* 0 for rgbx/rgba8888, 1 for bgrx/bgra8888, -1 for anything else. Each of
 * the four keeps its x or alpha byte on top, so they differ only in whether
 * the low and third bytes are swapped. */
static int bitmap_rb_order(pixelfmt_t fmt)
{
  switch (fmt)
  {
  case pixelfmt_rgbx8888:
  case pixelfmt_rgba8888:
    return 0;

  case pixelfmt_bgrx8888:
  case pixelfmt_bgra8888:
    return 1;

  default:
    return -1;
  }
}

result_t bitmap_convert_in_place(bitmap_t *bm, pixelfmt_t newfmt)
{
  int                  from;
  int                  to;
  int                  swap;
  int                  opaque;
  int                  y;
  pixelfmt_rgba8888_t *row;
  int                  x;
  pixelfmt_rgba8888_t  px;

  if (bm->format == newfmt)
    return result_OK;

  from = bitmap_rb_order(bm->format);
  to   = bitmap_rb_order(newfmt);
  if (from < 0 || to < 0)
    return result_NOT_SUPPORTED;

  swap = (from != to);

  /* an x byte isn't a real alpha channel, so force it opaque */
  opaque = !pixelfmt_has_alpha(bm->format) && pixelfmt_has_alpha(newfmt);

  for (y = 0; y < bm->size.h; y++)
  {
    row = (pixelfmt_rgba8888_t *) ((char *) bm->base +
                                   (size_t) y * bm->rowbytes);
    for (x = 0; x < bm->size.w; x++)
    {
      px = row[x];
      if (swap)
        px = (px & 0xFF00FF00u) | ((px >> 16) & 0xFFu) | ((px & 0xFFu) << 16);
      if (opaque)
        px |= 0xFF000000u;
      row[x] = px;
    }
  }

  bm->format = newfmt;
  bm->span   = spanregistry_get(newfmt);

  return result_OK;
}

result_t bitmap_clone(const alloc_t  *alloc,
                      const bitmap_t *src,
                      bitmap_t       *dst)
{
  result_t rc;
  size_t   n;
  void    *pixels;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (bitmap_is_compressed(src))
  {
    bitmap_t raw;

    /* copy the blob, then expand the copy: never paletted, as no paletted
     * format compresses */
    n   = bitmap__RLE_HEADER_SIZE +
          bitmap__rle_get32((const uint8_t *) src->base + 4);
    raw = *src;
    raw.palette = NULL;
    raw.base    = alloc->malloc(n);
    if (raw.base == NULL)
      return result_OOM;

    memcpy(raw.base, src->base, n);
    rc = bitmap_decompress(alloc, &raw);
    if (rc != result_OK)
    {
      alloc->free(raw.base);
      return rc;
    }

    return bitmap_init(alloc, dst, raw.size, raw.format, raw.rowbytes, NULL,
                       raw.base);
  }

  n      = (size_t) src->size.h * src->rowbytes;
  pixels = alloc->malloc(n);
  if (pixels == NULL)
    return result_OOM;

  memcpy(pixels, src->base, n);

  rc = bitmap_init(alloc, dst, src->size, src->format, src->rowbytes,
                   src->palette, pixels);
  if (rc != result_OK)
    alloc->free(pixels);

  return rc;
}

result_t bitmap_copy_pixels(const bitmap_t *src, bitmap_t *dst)
{
  if (bitmap_is_compressed(src) || bitmap_is_compressed(dst))
    return result_NOT_SUPPORTED;

  if (dst->size.w   != src->size.w ||
      dst->size.h   != src->size.h ||
      dst->format   != src->format ||
      dst->rowbytes != src->rowbytes)
    return result_INCOMPATIBLE;

  memcpy(dst->base, src->base, (size_t) src->size.h * src->rowbytes);

  return result_OK;
}

result_t bitmap_extract(const alloc_t  *alloc,
                        const bitmap_t *src,
                        const box_t    *box,
                        bitmap_t       *dst)
{
  result_t       rc;
  int            log2bpp;
  size2d_t       size;
  int            rowbytes;
  unsigned char *pixels;
  const char    *from;
  int            y;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (bitmap_is_compressed(src))
    return result_NOT_SUPPORTED;

  if (box->x0 < 0 || box->y0 < 0 ||
      box->x1 > src->size.w || box->y1 > src->size.h || box_is_empty(box))
    return result_BAD_ARG;

  /* a sub-byte format must start on a byte: no shifting */
  log2bpp = pixelfmt_log2bpp(src->format);
  if (((box->x0 << log2bpp) & 7) != 0)
    return result_NOT_SUPPORTED;

  size     = SIZE2D(box->x1 - box->x0, box->y1 - box->y0);
  rowbytes = ((size.w << log2bpp) + 7) >> 3;
  pixels   = alloc->malloc((size_t) size.h * rowbytes);
  if (pixels == NULL)
    return result_OOM;

  from = (const char *) src->base + (size_t) box->y0 * src->rowbytes +
         ((box->x0 << log2bpp) >> 3);
  for (y = 0; y < size.h; y++)
    memcpy(pixels + (size_t) y * rowbytes, from + (size_t) y * src->rowbytes,
           (size_t) rowbytes);

  rc = bitmap_init(alloc, dst, size, src->format, rowbytes, src->palette,
                   pixels);
  if (rc != result_OK)
    alloc->free(pixels);

  return rc;
}

result_t bitmap_view(const bitmap_t *src, const box_t *box, bitmap_t *view)
{
  int log2bpp;

  if (bitmap_is_compressed(src))
    return result_NOT_SUPPORTED;

  if (box->x0 < 0 || box->y0 < 0 ||
      box->x1 > src->size.w || box->y1 > src->size.h || box_is_empty(box))
    return result_BAD_ARG;

  /* a sub-byte format must start on a byte: no shifting */
  log2bpp = pixelfmt_log2bpp(src->format);
  if (((box->x0 << log2bpp) & 7) != 0)
    return result_NOT_SUPPORTED;

  *view        = *src;
  view->base   = (char *) src->base + (size_t) box->y0 * src->rowbytes +
                 ((box->x0 << log2bpp) >> 3);
  view->size.w = box->x1 - box->x0;
  view->size.h = box->y1 - box->y0;

  return result_OK;
}

result_t bitmap_orient(const alloc_t  *alloc,
                       const bitmap_t *src,
                       orient_t        orient,
                       bitmap_t       *dst)
{
  result_t       rc;
  int            log2bpp;
  size_t         bpp;
  size2d_t       size;
  int            rowbytes;
  unsigned char *pixels;
  const char    *from;
  int            y;
  int            x;
  int            sx;
  int            sy;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (bitmap_is_compressed(src))
    return result_NOT_SUPPORTED;

  if ((unsigned) orient >= orient__LIMIT)
    return result_BAD_ARG;

  log2bpp = pixelfmt_log2bpp(src->format);
  if (log2bpp < 3)
    return result_NOT_SUPPORTED;

  bpp      = (size_t) 1 << (log2bpp - 3);
  size     = orient_size(orient, src->size);
  rowbytes = (int) (size.w * bpp);
  pixels   = alloc->malloc((size_t) size.h * rowbytes);
  if (pixels == NULL)
    return result_OOM;

  from = src->base;
  for (y = 0; y < size.h; y++)
    for (x = 0; x < size.w; x++)
    {
      orient_source(orient, src->size.w, src->size.h, x, y, &sx, &sy);
      memcpy(pixels + (size_t) y * rowbytes + x * bpp,
             from + (size_t) sy * src->rowbytes + sx * bpp,
             bpp);
    }

  rc = bitmap_init(alloc, dst, size, src->format, rowbytes, src->palette,
                   pixels);
  if (rc != result_OK)
    alloc->free(pixels);

  return rc;
}
