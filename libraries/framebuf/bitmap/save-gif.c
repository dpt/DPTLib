/* framebuf/bitmap/save-gif.c -- animated GIF writer */

#include <stdio.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bitmap-anim.h"

/* ----------------------------------------------------------------------- */

#define MIN_BITS  (8) /* of a pixel */
#define CLEAR     (1 << MIN_BITS)
#define END       (CLEAR + 1)
#define MAX_BITS  (12) /* of a code */
#define MAX_CODES (1 << MAX_BITS)
#define HASH_SIZE (MAX_CODES * 2) /* a power of two, never over half full */

/* writes codes as the image data's chain of sub-blocks */
typedef struct gif_out
{
  FILE         *fp;
  unsigned char block[255];
  int           used;
  unsigned int  bits; /* pending bits, the next to write lowest */
  int           nbits;
}
gif_out_t;

/* the strings that have a code: a shorter string's code and the pixel that
 * follows it */
typedef struct gif_table
{
  unsigned int   keys[HASH_SIZE]; /* prefix << 8 | pixel, plus one. 0 if
                                   * free */
  unsigned short codes[HASH_SIZE];
}
gif_table_t;

static void put16(FILE *fp, int value)
{
  putc(value & 255, fp);
  putc(value >> 8, fp);
}

static void flush_block(gif_out_t *out)
{
  if (out->used == 0)
    return;

  putc(out->used, out->fp);
  fwrite(out->block, 1, out->used, out->fp);
  out->used = 0;
}

static void put_code(gif_out_t *out, int code, int size)
{
  out->bits  |= (unsigned int) code << out->nbits;
  out->nbits += size;
  while (out->nbits > 0 && (out->nbits >= 8 || code == END))
  {
    out->block[out->used++] = (unsigned char) out->bits;
    out->bits  >>= 8;
    out->nbits  -= 8;
    if (out->used == (int) sizeof(out->block))
      flush_block(out);
  }
}

/* The slot of a key, or the free one where it belongs */
static int find_slot(const gif_table_t *table, unsigned int key)
{
  int slot;

  slot = (int) ((key * 0x9E3779B1u) >> 16) & (HASH_SIZE - 1);
  while (table->keys[slot] != 0 && table->keys[slot] != key)
    slot = (slot + 1) & (HASH_SIZE - 1);

  return slot;
}

/* Write a frame's pixels, compressed. A pixel of a clear palette entry
 * becomes transparent, the one entry that GIF allows. */
static void put_pixels(FILE           *fp,
                       gif_table_t    *table,
                       const bitmap_t *bm,
                       int             transparent)
{
  gif_out_t            out;
  int                  size;
  int                  next;
  int                  prefix;
  int                  x, y;
  const unsigned char *row;
  int                  c;
  unsigned int         key;
  int                  slot;

  putc(MIN_BITS, fp);

  memset(&out, 0, sizeof(out));
  out.fp = fp;

  memset(table->keys, 0, sizeof(table->keys));
  size   = MIN_BITS + 1;
  next   = END + 1;
  prefix = -1;
  put_code(&out, CLEAR, size);

  for (y = 0; y < bm->size.h; y++)
  {
    row = (const unsigned char *) bm->base + (size_t) y * bm->rowbytes;
    for (x = 0; x < bm->size.w; x++)
    {
      c = row[x];
      if (colour_get_alpha(&bm->palette[c]) == 0)
        c = transparent;
      if (prefix < 0)
      {
        prefix = c;
        continue;
      }

      key  = (((unsigned int) prefix << 8) | (unsigned int) c) + 1;
      slot = find_slot(table, key);
      if (table->keys[slot] != 0)
      {
        prefix = table->codes[slot];
        continue;
      }

      put_code(&out, prefix, size);
      prefix = c;

      if (next == MAX_CODES)
      {
        put_code(&out, CLEAR, size);
        memset(table->keys, 0, sizeof(table->keys));
        size = MIN_BITS + 1;
        next = END + 1;
        continue;
      }

      /* the reader learns this code one step later than here, so codes grow
       * once it no longer fits, not before */
      table->keys[slot]  = key;
      table->codes[slot] = (unsigned short) next;
      if (next == 1 << size)
        size++;
      next++;
    }
  }

  put_code(&out, prefix, size);
  if (next == 1 << size && size < MAX_BITS)
    size++;
  put_code(&out, END, size);
  flush_block(&out);
  putc(0, fp); /* no more sub-blocks */
}

/* ----------------------------------------------------------------------- */

static void put_palette(FILE *fp, const colour_t *palette)
{
  int          i;
  unsigned int r, g, b;

  for (i = 0; i < 256; i++)
  {
    colour_get_rgb(&palette[i], &r, &g, &b);
    putc((int) r, fp);
    putc((int) g, fp);
    putc((int) b, fp);
  }
}

static int fits(int value)
{
  return value >= 0 && value <= 65535;
}

static int frame_valid(const bitmap_anim_frame_t *frame)
{
  return frame->delta.format == pixelfmt_p8 && frame->delta.palette != NULL &&
         frame->delta.size.w > 0 && fits(frame->delta.size.w) &&
         frame->delta.size.h > 0 && fits(frame->delta.size.h) &&
         fits(frame->pos.x) && fits(frame->pos.y) && frame->delay_ms >= 0;
}

static void put_frame(FILE                      *fp,
                      gif_table_t               *table,
                      const bitmap_anim_frame_t *frame,
                      const colour_t            *global)
{
  static const int disposals[] = { 1, 2, 3 }; /* by bitmap_anim_dispose_t */

  const colour_t *palette;
  int             transparent;
  int             local;

  palette = frame->delta.palette;
  for (transparent = 0; transparent < 256; transparent++)
    if (colour_get_alpha(&palette[transparent]) == 0)
      break;

  /* graphic control extension */
  putc('!', fp);
  putc(0xF9, fp);
  putc(4, fp);
  putc(disposals[frame->dispose] << 2 | (transparent < 256), fp);
  put16(fp, MIN((frame->delay_ms + 5) / 10, 65535));
  putc(transparent & 255, fp);
  putc(0, fp);

  /* image descriptor */
  local = memcmp(palette, global, 256 * sizeof(*palette)) != 0;
  putc(',', fp);
  put16(fp, frame->pos.x);
  put16(fp, frame->pos.y);
  put16(fp, frame->delta.size.w);
  put16(fp, frame->delta.size.h);
  putc(local ? 0x87 : 0, fp);
  if (local)
    put_palette(fp, palette);

  put_pixels(fp, table, &frame->delta, transparent);
}

result_t bitmap_anim_save_gif(const alloc_t       *alloc,
                              const bitmap_anim_t *anim,
                              const char          *filename)
{
  static const unsigned char repeat[] = "!\xFF\x0BNETSCAPE2.0\x03\x01\0\0";

  int             i;
  gif_table_t    *table;
  FILE           *fp;
  const colour_t *global;
  int             failed;

  if (anim->nframes < 1 || !fits(anim->canvas.size.w) ||
      !fits(anim->canvas.size.h))
    return result_BAD_ARG;
  for (i = 0; i < anim->nframes; i++)
    if (!frame_valid(&anim->frames[i]))
      return result_BAD_ARG;

  if (alloc == NULL)
    alloc = &alloc_default;

  table = alloc->malloc(sizeof(*table));
  if (table == NULL)
    return result_OOM;

  fp = fopen(filename, "wb");
  if (fp == NULL)
  {
    alloc->free(table);
    return result_FOPEN_FAILED;
  }

  /* header, then the screen with a table of 256 colours for all frames */
  global = anim->frames[0].delta.palette;
  fputs("GIF89a", fp);
  put16(fp, anim->canvas.size.w);
  put16(fp, anim->canvas.size.h);
  putc(0xF7, fp);
  putc(0, fp);
  putc(0, fp);
  put_palette(fp, global);

  if (anim->loop)
    fwrite(repeat, 1, sizeof(repeat), fp); /* its last 0 ends the block */

  for (i = 0; i < anim->nframes; i++)
    put_frame(fp, table, &anim->frames[i], global);

  putc(';', fp);

  alloc->free(table);

  failed  = ferror(fp);
  failed |= fclose(fp);

  return failed ? result_BAD_ARG : result_OK; /* as bitmap_save_png */
}

/* vim: set ts=8 sts=2 sw=2 et: */
