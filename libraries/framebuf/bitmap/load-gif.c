/* framebuf/bitmap/load-gif.c -- GIF loader */

/* Reads the first image of a GIF87a or GIF89a file. The LZW decoder is the
 * one from PrivateEye, after Steven A. Bennett's DECODE.C (1987). */

#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "framebuf/bitmap.h"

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

result_t bitmap_load_gif(const alloc_t *alloc,
                         bitmap_t      *bm,
                         const char    *filename)
{
  result_t       rc;
  FILE          *fp;
  unsigned char  buf[13];
  unsigned char  rgb[256][3];
  int            i;
  int            transparent;
  int            c;
  int            n;
  int            w, h;
  int            min_size;
  unsigned char *pixels;
  gif_reader_t   reader;
  gif_writer_t   writer;
  colour_t       plte[256];

  pixels = NULL;

  if (alloc == NULL)
    alloc = &alloc_default;

  fp = fopen(filename, "rb");
  if (fp == NULL)
    return result_FILE_NOT_FOUND;

  rc = result_BAD_ARG;

  /* header and logical screen descriptor */
  if (fread(buf, 1, 13, fp) != 13 || memcmp(buf, "GIF8", 4) != 0 ||
      (buf[4] != '7' && buf[4] != '9') || buf[5] != 'a')
    goto cleanup;

  /* an image with no colour table gets a ramp of greys, as in PrivateEye */
  for (i = 0; i < 256; i++)
    rgb[i][0] = rgb[i][1] = rgb[i][2] = (unsigned char) i;

  if ((buf[10] & 0x80) && !gif_read_palette(fp, rgb, 2 << (buf[10] & 7)))
    goto cleanup;

  /* extensions up to the first image descriptor */
  transparent = -1;
  for (;;)
  {
    c = getc(fp);
    if (c == ',')
      break;
    if (c == EOF || c == ';')
      goto cleanup;
    if (c != '!')
      continue; /* stray byte: skip it, as PrivateEye does */

    c = getc(fp);
    if (c == 0xF9)
    {
      /* graphic control: may give a transparent index */
      n = getc(fp);
      if (n < 4 || fread(buf, 1, 4, fp) != 4 ||
          fseek(fp, n - 4, SEEK_CUR) != 0)
        goto cleanup;
      transparent = (buf[0] & 1) ? buf[3] : -1;
    }
    if (c == EOF || !gif_skip_blocks(fp))
      goto cleanup;
  }

  /* image descriptor */
  if (fread(buf, 1, 9, fp) != 9)
    goto cleanup;
  w = buf[4] | (buf[5] << 8);
  h = buf[6] | (buf[7] << 8);
  if (w == 0 || h == 0)
    goto cleanup;

  if ((buf[8] & 0x80) && !gif_read_palette(fp, rgb, 2 << (buf[8] & 7)))
    goto cleanup;

  min_size = getc(fp);
  if (min_size < 1 || min_size > 8)
    goto cleanup;

  pixels = alloc->malloc((size_t) w * h);
  if (pixels == NULL)
  {
    rc = result_OOM;
    goto cleanup;
  }
  /* truncated data leaves the rest at index 0 */
  memset(pixels, 0, (size_t) w * h);

  reader.fp         = fp;
  reader.bytes_left = 0;
  reader.ended      = 0;
  reader.bits       = 0;
  reader.nbits      = 0;

  writer.base       = pixels;
  writer.row        = pixels;
  writer.w          = w;
  writer.h          = h;
  writer.x          = 0;
  writer.y          = 0;
  writer.pass       = 0;
  writer.interlaced = (buf[8] & 0x40) != 0;

  gif_lzw(&reader, min_size, &writer);

  for (i = 0; i < 256; i++)
    plte[i] = colour_rgba(rgb[i][0], rgb[i][1], rgb[i][2],
                          i == transparent ? 0x00 : 0xFF);

  rc = bitmap_init(alloc, bm, SIZE2D(w, h), pixelfmt_p8, w, plte, pixels);
  if (rc != result_OK)
    goto cleanup;

  pixels = NULL; /* belongs to bitmap now */

cleanup:
  alloc->free(pixels);
  fclose(fp);
  return rc;
}

/* vim: set ts=8 sts=2 sw=2 et: */
