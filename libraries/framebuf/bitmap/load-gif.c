/* framebuf/bitmap/load-gif.c -- GIF loader */

/* Reads the first image of a GIF87a or GIF89a file, or all of its images as
 * an animation. The LZW decoder is the one from PrivateEye, after Steven A.
 * Bennett's DECODE.C (1987). */

#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap.h"
#include "framebuf/bitmap-anim.h"
#include "utils/array.h"

/* ----------------------------------------------------------------------- */

enum
{
  MAX_LZW_BITS  = 12,
  MAX_LZW_CODES = 1 << MAX_LZW_BITS
};

/* reads codes from the image data's chain of sub-blocks */
typedef struct
{
  FILE         *fp;
  int           bytes_left; /* in the current sub-block */
  int           ended;      /* the terminating sub-block, or EOF, was read */
  unsigned long bits;       /* pending bits, the next code lowest */
  int           nbits;
}
gif_reader_t;

/* writes decoded indices into the bitmap, de-interlacing as it goes */
typedef struct
{
  unsigned char *base;
  unsigned char *row;
  int            w, h;
  int            x, y;
  int            pass;
  int            interlaced;
}
gif_writer_t;

static const int interlace_start[4] = { 0, 4, 2, 1 };
static const int interlace_step[4]  = { 8, 8, 4, 2 };

/* ----------------------------------------------------------------------- */

/* Next byte of image data, or -1 at the end of the sub-blocks. */
static int gif_data_byte(gif_reader_t *r)
{
  int c;

  while (r->bytes_left == 0)
  {
    if (r->ended)
      return -1;
    c = getc(r->fp);
    if (c == EOF || c == 0)
    {
      r->ended = 1;
      return -1;
    }
    r->bytes_left = c;
  }

  c = getc(r->fp);
  if (c == EOF)
  {
    r->ended      = 1;
    r->bytes_left = 0;
    return -1;
  }
  r->bytes_left--;

  return c;
}

/* Next code of `size` bits, or -1 at the end of the image data. */
static int gif_code(gif_reader_t *r, int size)
{
  int c;
  int code;

  while (r->nbits < size)
  {
    c = gif_data_byte(r);
    if (c < 0)
      return -1;
    r->bits  |= (unsigned long) c << r->nbits;
    r->nbits += 8;
  }

  code       = (int) (r->bits & ((1u << size) - 1));
  r->bits  >>= size;
  r->nbits  -= size;

  return code;
}

/* Store one index. Returns zero once the image is full. */
static int gif_put(gif_writer_t *o, unsigned char index)
{
  if (o->y >= o->h)
    return 0;

  o->row[o->x] = index;
  if (++o->x < o->w)
    return 1;

  o->x = 0;
  if (o->interlaced)
  {
    o->y += interlace_step[o->pass];
    while (o->y >= o->h && o->pass < 3)
      o->y = interlace_start[++o->pass];
  }
  else
  {
    o->y++;
  }
  if (o->y >= o->h)
    return 0;
  o->row = o->base + (size_t) o->y * o->w;

  return 1;
}

/* Decode LZW codes until the end code, the end of the data or a full image.
 * Codes out of range end the decode early, keeping what was written. */
static void gif_lzw(gif_reader_t *r, int min_size, gif_writer_t *o)
{
  unsigned short prefix[MAX_LZW_CODES];
  unsigned char  suffix[MAX_LZW_CODES];
  unsigned char  stack[MAX_LZW_CODES + 1];
  int            clear;
  int            end;
  int            size;
  int            slot;
  int            top;
  int            old;
  int            first;
  int            code;
  int            in;
  unsigned char *sp;

  clear = 1 << min_size;
  end   = clear + 1;
  size  = min_size + 1;
  slot  = end + 1;
  top   = 1 << size;
  old   = -1;
  first = 0;

  for (;;)
  {
    code = gif_code(r, size);
    if (code < 0 || code == end)
      return;

    if (code == clear)
    {
      size = min_size + 1;
      slot = end + 1;
      top  = 1 << size;
      old  = -1;
      continue;
    }

    if (old < 0)
    {
      /* first code after a clear: must be a literal */
      if (code > end)
        code = 0;
      first = old = code;
      if (!gif_put(o, (unsigned char) code))
        return;
      continue;
    }

    if (code > slot)
      return;

    in = code;
    sp = stack;

    if (code == slot)
    {
      /* the code being defined: the previous string plus its first index */
      *sp++ = (unsigned char) first;
      code  = old;
    }

    while (code > end)
    {
      *sp++ = suffix[code];
      code  = prefix[code];
    }
    *sp++ = (unsigned char) code;
    first = code;

    /* once the table is full it stays as it is until the next clear */
    if (slot < MAX_LZW_CODES)
    {
      prefix[slot] = (unsigned short) old;
      suffix[slot] = (unsigned char) first;
      slot++;
      if (slot == top && size < MAX_LZW_BITS)
      {
        size++;
        top <<= 1;
      }
    }
    old = in;

    while (sp > stack)
      if (!gif_put(o, *--sp))
        return;
  }
}

/* ----------------------------------------------------------------------- */

static int gif_read_palette(FILE *fp, unsigned char rgb[256][3], int entries)
{
  return fread(rgb, 3, (size_t) entries, fp) == (size_t) entries;
}

/* Skip a chain of sub-blocks. Returns zero at EOF. */
static int gif_skip_blocks(FILE *fp)
{
  int n;

  for (;;)
  {
    n = getc(fp);
    if (n == EOF)
      return 0;
    if (n == 0)
      return 1;
    if (fseek(fp, n, SEEK_CUR) != 0)
      return 0;
  }
}

/* The file being read, and what applies to all of its images */
typedef struct
{
  FILE          *fp;
  int            w, h;        /* logical screen */
  unsigned char  rgb[256][3]; /* global colour table, else greys */
}
gif_file_t;

/* One image, as gif_read_image reads it */
typedef struct
{
  int            x, y, w, h;
  unsigned char *pixels;    /* w * h indices, from the allocator */
  colour_t       plte[256];
  int            delay_cs;  /* from the graphic control extension, or 0 */
  int            dispose;   /* GIF disposal method, or 0 */
}
gif_image_t;

/* Open filename and read its header, logical screen descriptor and global
 * colour table */
static result_t gif_open(gif_file_t *gf, const char *filename)
{
  unsigned char buf[13];
  int           i;

  gf->fp = fopen(filename, "rb");
  if (gf->fp == NULL)
    return result_FILE_NOT_FOUND;

  if (fread(buf, 1, 13, gf->fp) != 13 || memcmp(buf, "GIF8", 4) != 0 ||
      (buf[4] != '7' && buf[4] != '9') || buf[5] != 'a')
    goto bad;

  gf->w = buf[6] | (buf[7] << 8);
  gf->h = buf[8] | (buf[9] << 8);

  /* an image with no colour table gets a ramp of greys, as in PrivateEye */
  for (i = 0; i < 256; i++)
    gf->rgb[i][0] = gf->rgb[i][1] = gf->rgb[i][2] = (unsigned char) i;

  if ((buf[10] & 0x80) &&
      !gif_read_palette(gf->fp, gf->rgb, 2 << (buf[10] & 7)))
    goto bad;

  return result_OK;

bad:
  fclose(gf->fp);
  gf->fp = NULL;
  return result_BAD_ARG;
}

/* Read the extensions up to the next image, then decode that image. Returns
 * result_NOT_FOUND at the trailer or at the end of the file. On failure
 * nothing is left allocated. */
static result_t gif_read_image(const alloc_t *alloc,
                               gif_file_t    *gf,
                               gif_image_t   *img)
{
  FILE         *fp;
  int           transparent;
  int           c;
  int           n;
  unsigned char buf[9];
  unsigned char rgb[256][3];
  int           min_size;
  size_t        npixels;
  gif_reader_t  reader;
  gif_writer_t  writer;
  int           i;

  fp            = gf->fp;
  transparent   = -1;
  img->delay_cs = 0;
  img->dispose  = 0;

  /* extensions up to the image descriptor */
  for (;;)
  {
    c = getc(fp);
    if (c == ',')
      break;
    if (c == EOF || c == ';')
      return result_NOT_FOUND;
    if (c != '!')
      continue; /* stray byte: skip it, as PrivateEye does */

    c = getc(fp);
    if (c == 0xF9)
    {
      /* graphic control: disposal, delay and transparent index */
      n = getc(fp);
      if (n < 4 || fread(buf, 1, 4, fp) != 4 ||
          fseek(fp, n - 4, SEEK_CUR) != 0)
        return result_BAD_ARG;
      transparent   = (buf[0] & 1) ? buf[3] : -1;
      img->dispose  = (buf[0] >> 2) & 7;
      img->delay_cs = buf[1] | (buf[2] << 8);
    }
    if (c == EOF || !gif_skip_blocks(fp))
      return result_BAD_ARG;
  }

  /* image descriptor */
  if (fread(buf, 1, 9, fp) != 9)
    return result_BAD_ARG;
  img->x = buf[0] | (buf[1] << 8);
  img->y = buf[2] | (buf[3] << 8);
  img->w = buf[4] | (buf[5] << 8);
  img->h = buf[6] | (buf[7] << 8);
  if (img->w == 0 || img->h == 0)
    return result_BAD_ARG;

  memcpy(rgb, gf->rgb, sizeof(rgb));
  if ((buf[8] & 0x80) && !gif_read_palette(fp, rgb, 2 << (buf[8] & 7)))
    return result_BAD_ARG;

  min_size = getc(fp);
  if (min_size < 1 || min_size > 8)
    return result_BAD_ARG;

  npixels     = (size_t) img->w * img->h;
  img->pixels = alloc->malloc(npixels);
  if (img->pixels == NULL)
    return result_OOM;
  /* truncated data leaves the rest at index 0 */
  memset(img->pixels, 0, npixels);

  reader.fp         = fp;
  reader.bytes_left = 0;
  reader.ended      = 0;
  reader.bits       = 0;
  reader.nbits      = 0;

  writer.base       = img->pixels;
  writer.row        = img->pixels;
  writer.w          = img->w;
  writer.h          = img->h;
  writer.x          = 0;
  writer.y          = 0;
  writer.pass       = 0;
  writer.interlaced = (buf[8] & 0x40) != 0;

  gif_lzw(&reader, min_size, &writer);

  /* the decode can stop before the terminating sub-block: skip to the next
   * block. Truncated data leaves the next read at the end of the file. */
  if (!reader.ended && fseek(fp, reader.bytes_left, SEEK_CUR) == 0)
    (void) gif_skip_blocks(fp);

  for (i = 0; i < 256; i++)
    img->plte[i] = colour_rgba(rgb[i][0], rgb[i][1], rgb[i][2],
                               i == transparent ? 0x00 : 0xFF);

  return result_OK;
}

result_t bitmap_load_gif(const alloc_t *alloc,
                         bitmap_t      *bm,
                         const char    *filename)
{
  result_t    rc;
  gif_file_t  gf;
  gif_image_t img;

  if (alloc == NULL)
    alloc = &alloc_default;

  rc = gif_open(&gf, filename);
  if (rc != result_OK)
    return rc;

  rc = gif_read_image(alloc, &gf, &img);
  if (rc == result_NOT_FOUND)
    rc = result_BAD_ARG; /* no image */
  if (rc == result_OK)
  {
    rc = bitmap_init(alloc, bm, SIZE2D(img.w, img.h), pixelfmt_p8, img.w,
                     img.plte, img.pixels);
    if (rc != result_OK)
      alloc->free(img.pixels);
  }

  fclose(gf.fp);
  return rc;
}

/* ----------------------------------------------------------------------- */

result_t bitmap_anim_load_gif(const alloc_t *alloc,
                              bitmap_anim_t *anim,
                              const char    *filename)
{
  result_t             rc;
  gif_file_t           gf;
  int                  allocated;
  gif_image_t          img;
  bitmap_anim_frame_t *frame;
  size2d_t             size;
  int                  i;
  size_t               bytes;
  void                *pixels;

  if (alloc == NULL)
    alloc = &alloc_default;

  memset(anim, 0, sizeof(*anim));

  rc = gif_open(&gf, filename);
  if (rc != result_OK)
    return rc;

  allocated = 0;
  for (;;)
  {
    rc = gif_read_image(alloc, &gf, &img);
    if (rc != result_OK)
      break;

    if (array_grow_alloc(alloc, (void **) &anim->frames, sizeof(*frame),
                         anim->nframes, &allocated, 1, 8))
    {
      alloc->free(img.pixels);
      rc = result_OOM;
      break;
    }

    frame = &anim->frames[anim->nframes];
    rc    = bitmap_init(alloc, &frame->delta, SIZE2D(img.w, img.h),
                        pixelfmt_p8, img.w, img.plte, img.pixels);
    if (rc != result_OK)
    {
      alloc->free(img.pixels);
      break;
    }
    anim->nframes++;

    frame->pos      = POINT(img.x, img.y);
    frame->delay_ms = img.delay_cs < 2 ? 100 : img.delay_cs * 10;
    frame->dispose  = img.dispose == 2 ? bitmap_anim_dispose_BACKGROUND :
                      img.dispose == 3 ? bitmap_anim_dispose_PREVIOUS :
                      bitmap_anim_dispose_NONE;
  }

  fclose(gf.fp);

  /* the trailer, or a break after at least one frame, ends the animation */
  if (rc == result_NOT_FOUND || (rc == result_BAD_ARG && anim->nframes > 0))
    rc = anim->nframes > 0 ? result_OK : result_BAD_ARG;
  if (rc != result_OK)
    goto failure;

  /* a screen too small for its frames (some files give 0x0) grows to fit */
  size = SIZE2D(gf.w, gf.h);
  for (i = 0; i < anim->nframes; i++)
  {
    frame  = &anim->frames[i];
    size.w = MAX(size.w, frame->pos.x + frame->delta.size.w);
    size.h = MAX(size.h, frame->pos.y + frame->delta.size.h);
  }

  bytes  = (size_t) size.w * size.h * 4;
  pixels = alloc->malloc(bytes);
  if (pixels == NULL)
  {
    rc = result_OOM;
    goto failure;
  }
  rc = bitmap_init(alloc, &anim->canvas, size, pixelfmt_rgba8888, size.w * 4,
                   NULL, pixels);
  if (rc != result_OK)
  {
    alloc->free(pixels);
    goto failure;
  }

  for (i = 0; i < anim->nframes; i++)
  {
    if (anim->frames[i].dispose == bitmap_anim_dispose_PREVIOUS)
    {
      anim->save = alloc->malloc(bytes);
      if (anim->save == NULL)
      {
        rc = result_OOM;
        goto failure;
      }
      break;
    }
  }

  anim->current = -1;
  bitmap_anim_seek(anim, 0);

  return result_OK;

failure:
  bitmap_anim_destroy(alloc, anim);
  return rc;
}

/* vim: set ts=8 sts=2 sw=2 et: */
