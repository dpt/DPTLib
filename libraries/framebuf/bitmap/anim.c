/* framebuf/bitmap/anim.c -- compose animation frames onto a canvas */

#include <assert.h>
#include <string.h>

#include "base/utils.h"
#include "framebuf/bitmap-anim.h"
#include "geom/box.h"

/* ----------------------------------------------------------------------- */

/* The canvas area that frame f covers */
static box_t anim_frame_box(const bitmap_anim_t       *anim,
                            const bitmap_anim_frame_t *f)
{
  box_t b;

  b.x0 = MAX(f->pos.x, 0);
  b.y0 = MAX(f->pos.y, 0);
  b.x1 = MIN(f->pos.x + f->delta.size.w, anim->canvas.size.w);
  b.y1 = MIN(f->pos.y + f->delta.size.h, anim->canvas.size.h);

  return b;
}

/* Copy the rows of box b from src to dst, both laid out as the canvas */
static void anim_copy_box(const bitmap_anim_t *anim,
                          void                *dst,
                          const void          *src,
                          const box_t         *b)
{
  size_t offset;
  size_t width;
  int    y;

  width = (size_t) (b->x1 - b->x0) * 4;
  for (y = b->y0; y < b->y1; y++)
  {
    offset = (size_t) y * anim->canvas.rowbytes + (size_t) b->x0 * 4;
    memcpy((char *) dst + offset, (const char *) src + offset, width);
  }
}

/* Draw frame i over the canvas, first saving what is under it if it is to
 * be put back */
static void anim_draw(bitmap_anim_t *anim, int i)
{
  const bitmap_anim_frame_t *f;
  box_t                      b;
  int                        y;
  int                        x;
  const unsigned char       *src;
  unsigned int              *dst;
  unsigned int               c;

  f = &anim->frames[i];
  b = anim_frame_box(anim, f);
  if (box_is_empty(&b))
    return;

  if (f->dispose == bitmap_anim_dispose_PREVIOUS)
    anim_copy_box(anim, anim->save, anim->canvas.base, &b);

  for (y = b.y0; y < b.y1; y++)
  {
    src = (const unsigned char *) f->delta.base +
          (size_t) (y - f->pos.y) * f->delta.rowbytes + (b.x0 - f->pos.x);
    dst = (unsigned int *) ((char *) anim->canvas.base +
                            (size_t) y * anim->canvas.rowbytes) + b.x0;
    for (x = b.x0; x < b.x1; x++)
    {
      c = f->delta.palette[*src++].primary;
      if (c >> 24) /* GIF alpha is all or nothing */
        *dst = c;
      dst++;
    }
  }
}

/* Dispose of frame i before the next is drawn */
static void anim_dispose(bitmap_anim_t *anim, int i)
{
  const bitmap_anim_frame_t *f;
  box_t                      b;
  int                        y;

  f = &anim->frames[i];
  b = anim_frame_box(anim, f);
  if (box_is_empty(&b))
    return;

  if (f->dispose == bitmap_anim_dispose_BACKGROUND)
  {
    for (y = b.y0; y < b.y1; y++)
      memset((char *) anim->canvas.base + (size_t) y * anim->canvas.rowbytes +
             (size_t) b.x0 * 4, 0, (size_t) (b.x1 - b.x0) * 4);
  }
  else if (f->dispose == bitmap_anim_dispose_PREVIOUS)
  {
    anim_copy_box(anim, anim->canvas.base, anim->save, &b);
  }
}

/* ----------------------------------------------------------------------- */

void bitmap_anim_seek(bitmap_anim_t *anim, int frame)
{
  int i;

  assert(frame >= 0 && frame < anim->nframes);

  if (frame == anim->current)
    return;

  if (anim->current < 0 || frame < anim->current)
  {
    memset(anim->canvas.base, 0,
           (size_t) anim->canvas.rowbytes * anim->canvas.size.h);
    i = 0;
  }
  else
  {
    anim_dispose(anim, anim->current);
    i = anim->current + 1;
  }

  for (; i < frame; i++)
  {
    anim_draw(anim, i);
    anim_dispose(anim, i);
  }
  anim_draw(anim, frame);

  anim->current = frame;
}

void bitmap_anim_play(bitmap_anim_t *anim,
                      int            first,
                      int            last,
                      int            loop,
                      unsigned int   now)
{
  assert(first >= 0 && first <= last && last < anim->nframes);

  anim->first   = first;
  anim->last    = last;
  anim->loop    = loop;
  anim->playing = 1;
  bitmap_anim_seek(anim, first);
  anim->due     = now + (unsigned int) anim->frames[first].delay_ms;
}

int bitmap_anim_tick(bitmap_anim_t *anim, unsigned int now)
{
  int next;
  int changed;

  if (!anim->playing || (int) (now - anim->due) < 0)
    return 0;

  if (anim->current != anim->last)
  {
    next = anim->current + 1;
  }
  else if (anim->loop)
  {
    next = anim->first;
  }
  else
  {
    anim->playing = 0;
    return 0;
  }

  changed = next != anim->current;
  bitmap_anim_seek(anim, next);

  anim->due += (unsigned int) anim->frames[next].delay_ms;
  if ((int) (now - anim->due) >= 0) /* behind: don't race to catch up */
    anim->due = now + (unsigned int) anim->frames[next].delay_ms;

  return changed;
}

double bitmap_anim_frame_rate(const bitmap_anim_t *anim)
{
  double total_ms;
  int    i;

  total_ms = 0.0;
  for (i = 0; i < anim->nframes; i++)
    total_ms += anim->frames[i].delay_ms;

  return total_ms > 0.0 ? anim->nframes * 1000.0 / total_ms : 0.0;
}

void bitmap_anim_destroy(const alloc_t *alloc, bitmap_anim_t *anim)
{
  int i;

  if (alloc == NULL)
    alloc = &alloc_default;

  for (i = 0; i < anim->nframes; i++)
  {
    alloc->free(anim->frames[i].delta.base);
    alloc->free(anim->frames[i].delta.palette);
  }
  alloc->free(anim->frames);
  alloc->free(anim->canvas.base);
  alloc->free(anim->canvas.palette);
  alloc->free(anim->save);

  memset(anim, 0, sizeof(*anim));
}

/* vim: set ts=8 sts=2 sw=2 et: */
