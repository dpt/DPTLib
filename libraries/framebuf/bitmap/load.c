/* framebuf/bitmap/load.c */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <png.h>

#include "base/result.h"
#include "framebuf/bitmap.h"
#include "io/filetype.h"

#include "png-alloc.h"

static int file_is_png(FILE *fp)
{
#define PNGSIGLEN (8)
  unsigned char buf[PNGSIGLEN];

  if (fseek(fp, 0, SEEK_SET) < 0)
    return 0;

  if (fread(buf, 1, PNGSIGLEN, fp) != PNGSIGLEN)
    return 0;

  return png_sig_cmp(&buf[0], 0, PNGSIGLEN) == 0;
}

/* Smallest paletted format holding a PNG's 1, 2, 4 or 8 bits per pixel. PNG
 * packs the leftmost pixel in the high bits but p1, p2 and p4 pack it in the
 * low bits, so a sub-byte PNG needs png_set_packswap. */
static pixelfmt_t paletted_format(png_structp png_ptr, int bitdepth)
{
  if (bitdepth < 8)
    png_set_packswap(png_ptr);

  switch (bitdepth)
  {
  case 1:
    return pixelfmt_p1;
  case 2:
    return pixelfmt_p2;
  case 4:
    return pixelfmt_p4;
  default:
    return pixelfmt_p8;
  }
}

result_t bitmap_load_png(const alloc_t *volatile alloc,
                         bitmap_t               *bm,
                         const char             *filename)
{
  result_t       rc;
  FILE          *fp;
  png_structp    png_ptr      = NULL;
  png_infop      info_ptr     = NULL;
  png_uint_32    pngwidth, pngheight;
  int            pngbitdepth, pngcolourtype;
  unsigned char *pixels       = NULL;
  pixelfmt_t     bm_fmt;
  int            bm_rowbytes;
  colour_t       plte[256];
  colour_t      *bm_palette   = NULL;
  int            npasses;
  int            pass;
  png_uint_32    h;

  if (alloc == NULL)
    alloc = &alloc_default;

  fp = fopen(filename, "rb");
  if (fp == NULL)
  {
    rc = result_FILE_NOT_FOUND;
    goto cleanup;
  }

  if (!file_is_png(fp))
  {
    rc = result_BAD_ARG;
    goto cleanup;
  }

  png_ptr = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL,
                                     (png_voidp) alloc, png_alloc_malloc,
                                     png_alloc_free);
  if (png_ptr == NULL)
  {
    rc = result_OOM;
    goto cleanup;
  }

  info_ptr = png_create_info_struct(png_ptr);
  if (info_ptr == NULL)
  {
    rc = result_OOM;
    goto cleanup;
  }

  if (setjmp(png_jmpbuf(png_ptr)))
  {
    rc = result_BAD_ARG;
    goto cleanup;
  }

  png_init_io(png_ptr, fp);
  png_set_sig_bytes(png_ptr, PNGSIGLEN);
  png_read_info(png_ptr, info_ptr);
  png_get_IHDR(png_ptr, info_ptr,
              &pngwidth, &pngheight, &pngbitdepth, &pngcolourtype,
               NULL, NULL, NULL);

  /* paletted and greyscale PNGs may be 1/2/4/8 bpp (greyscale also 16, which
   * is stripped to 8). every other colour type must already be 8-bit. */
  if (pngbitdepth != 8 && pngcolourtype != PNG_COLOR_TYPE_PALETTE &&
      pngcolourtype != PNG_COLOR_TYPE_GRAY)
  {
    rc = result_INCOMPATIBLE;
    goto cleanup;
  }

  switch (pngcolourtype)
  {
  case PNG_COLOR_TYPE_PALETTE:
    /* keep a native paletted PNG paletted, at its own depth, carrying its
     * PLTE across as the bitmap's palette, rather than expanding to RGB */
    {
      png_colorp png_palette;
      int        nplte;
      png_bytep  trns       = NULL;
      int        ntrns      = 0;
      int        i;

      if (png_get_PLTE(png_ptr, info_ptr, &png_palette, &nplte) == 0)
      {
        rc = result_INCOMPATIBLE;
        goto cleanup;
      }
      if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
        png_get_tRNS(png_ptr, info_ptr, &trns, &ntrns, NULL);

      for (i = 0; i < nplte; i++)
      {
        int a;

        a = (i < ntrns) ? trns[i] : 0xFF;
        plte[i] = colour_rgba(png_palette[i].red,
                              png_palette[i].green,
                              png_palette[i].blue,
                              a);
      }
      for (; i < 256; i++)
        plte[i] = colour_rgba(0, 0, 0, 0xFF);

      bm_fmt     = paletted_format(png_ptr, pngbitdepth);
      bm_palette = plte;
    }
    break;
  case PNG_COLOR_TYPE_GRAY:
    /* as a paletted PNG, with a ramp of greys as the palette */
    {
      int i;
      int ngrey;
      int grey;
      int was16;

      was16 = (pngbitdepth == 16);
      if (was16)
      {
        png_set_strip_16(png_ptr);
        pngbitdepth = 8;
      }

      bm_fmt = paletted_format(png_ptr, pngbitdepth);

      ngrey = 1 << pngbitdepth;
      for (i = 0; i < ngrey; i++)
      {
        grey    = i * 255 / (ngrey - 1);
        plte[i] = colour_rgba(grey, grey, grey, 0xFF);
      }

      /* a colour-key tRNS makes the keyed grey transparent. A 16-bit key
       * was stripped to 8 bits above, so it no longer names a palette
       * entry; leave those opaque */
      if (!was16 && png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
      {
        png_color_16p key = NULL;

        png_get_tRNS(png_ptr, info_ptr, NULL, NULL, &key);
        if (key != NULL && key->gray < ngrey)
        {
          grey            = key->gray * 255 / (ngrey - 1);
          plte[key->gray] = colour_rgba(grey, grey, grey, 0);
        }
      }
      bm_palette = plte;
    }
    break;
  case PNG_COLOR_TYPE_RGB:
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
    {
      /* a colour-key tRNS: the keyed colour becomes alpha 0 */
      png_set_tRNS_to_alpha(png_ptr);
      bm_fmt = pixelfmt_rgba8888;
    }
    else
    {
      bm_fmt = pixelfmt_rgbx8888;
      png_set_filler(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }
    break;
  case PNG_COLOR_TYPE_RGBA:
    bm_fmt = pixelfmt_rgba8888;
    break;
  case PNG_COLOR_TYPE_GRAY_ALPHA:
    png_set_gray_to_rgb(png_ptr);
    bm_fmt = pixelfmt_rgba8888;
    break;
  default:
    rc = result_INCOMPATIBLE;
    goto cleanup;
  }

  /* rounded up: a sub-byte row ends part way through its last byte */
  bm_rowbytes = ((pngwidth << pixelfmt_log2bpp(bm_fmt)) + 7) >> 3;

  pixels = alloc->malloc(bm_rowbytes * pngheight);
  if (pixels == NULL)
    goto oom;

  npasses = png_set_interlace_handling(png_ptr);
  for (pass = 0; pass < npasses; pass++)
    for (h = 0; h < pngheight; h++)
      png_read_row(png_ptr, pixels + bm_rowbytes * h, NULL);

  rc = bitmap_init(alloc, bm, SIZE2D(pngwidth, pngheight),
                   bm_fmt,
                   bm_rowbytes,
                   bm_palette, /* p8: PLTE copied in; NULL for deep formats */
                   pixels);
  if (rc != result_OK)
    goto cleanup;

  pixels = NULL; /* belongs to bitmap now */

  goto cleanup;

oom:
  rc = result_OOM;
  goto cleanup;

cleanup:
  alloc->free(pixels);
  if (png_ptr)
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
  if (fp)
    fclose(fp);
  return rc;
}

/* JPEG files start with an SOI marker then another marker */
static int file_is_jpeg(const char *filename)
{
  FILE         *fp;
  unsigned char buf[3];
  int           is;

  fp = fopen(filename, "rb");
  if (fp == NULL)
    return 0;

  is = fread(buf, 1, 3, fp) == 3 &&
       buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF;
  fclose(fp);

  return is;
}

/* GIF files start "GIF8" */
static int file_is_gif(const char *filename)
{
  FILE *fp;
  char  buf[4];
  int   is;

  fp = fopen(filename, "rb");
  if (fp == NULL)
    return 0;

  is = fread(buf, 1, 4, fp) == 4 && memcmp(buf, "GIF8", 4) == 0;
  fclose(fp);

  return is;
}

result_t bitmap_load(const alloc_t *alloc,
                     bitmap_t      *bm,
                     const char    *filename)
{
  if (file_is_jpeg(filename))
    return bitmap_load_jpeg(alloc, bm, filename);
  if (file_is_gif(filename))
    return bitmap_load_gif(alloc, bm, filename);
  return bitmap_load_png(alloc, bm, filename);
}

int bitmap_loads_filetype(unsigned int riscos)
{
  return riscos == filetype_RISCOS_PNG || riscos == filetype_RISCOS_JPEG ||
         riscos == filetype_RISCOS_GIF;
}

/* expand a just-loaded paletted bitmap to fmt; leave a deep one alone,
 * unless fmt is y8, which takes the luma of any image */
static result_t load_deepen(const alloc_t *alloc,
                            result_t       rc,
                            bitmap_t      *bm,
                            pixelfmt_t     fmt)
{
  bitmap_t *deep;

  if (rc != result_OK)
    return rc;

  if (alloc == NULL)
    alloc = &alloc_default;

  if (fmt == pixelfmt_y8)
  {
    /* by way of 32bpp: expand any palette first */
    rc = load_deepen(alloc, rc, bm, pixelfmt_rgbx8888);
    if (rc != result_OK)
      return rc;
  }
  else if (bm->format > pixelfmt_p8)
  {
    /* the paletted formats come first, from pixelfmt_p1 (== 0) */
    return result_OK;
  }

  rc = bitmap_convert(alloc, bm, fmt, &deep);
  alloc->free(bm->base);
  alloc->free(bm->palette);
  if (rc != result_OK)
    return rc;

  *bm = *deep;
  alloc->free(deep);

  return result_OK;
}

result_t bitmap_load_png_deep(const alloc_t *alloc,
                              bitmap_t      *bm,
                              const char    *filename,
                              pixelfmt_t     fmt)
{
  return load_deepen(alloc, bitmap_load_png(alloc, bm, filename), bm, fmt);
}

result_t bitmap_load_deep(const alloc_t *alloc,
                          bitmap_t      *bm,
                          const char    *filename,
                          pixelfmt_t     fmt)
{
  return load_deepen(alloc, bitmap_load(alloc, bm, filename), bm, fmt);
}

/* vim: set ts=8 sts=2 sw=2 et: */
