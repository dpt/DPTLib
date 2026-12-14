/* framebuf/screen/screen-draw.c */

#include <assert.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "base/utils.h"
#include "framebuf/colour.h"
#include "framebuf/pattern.h"
#include "framebuf/pixelmap.h"
#include "framebuf/span-registry.h"
#include "geom/line.h"
#include "utils/fxp.h"

#include "framebuf/screen.h"

#include "screen-copy-bitmap-rle.h"

/* Number of pixels converted per span call in screen_copy_bitmap(). Bounds
 * the size of its stack scratch buffers so arbitrarily wide bitmaps don't
 * blow the stack (relevant on RISC OS). */
#define BITMAP_BLIT_CHUNK 256

/* Each helper writes the single pixel (x, y), already known to be inside the
 * clip, with the colour previously resolved to "pxl". */

static void screen_set_pixel_p1(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  unsigned char *scrp;
  int            shift;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 3);
  shift = x & 7; /* bit 0 is the leftmost pixel */

  *scrp = (unsigned char) ((*scrp & ~(1 << shift)) | ((pxl & 1) << shift));
}

static void screen_set_pixel_p2(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  unsigned char *scrp;
  int            shift;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 2);
  shift = (x & 3) << 1; /* bits 1..0 are the leftmost pixel */

  *scrp = (unsigned char) ((*scrp & ~(3 << shift)) | ((pxl & 3) << shift));
}

static void screen_set_pixel_p4(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  unsigned char *scrp;
  int            shift;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 1);
  shift = (x & 1) * 4;

  *scrp = (unsigned char) ((*scrp & ~(0xF << shift)) | ((pxl & 0xF) << shift));
}

static void screen_set_pixel_p8(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  pixelfmt_any8_t *scrp;

  scrp = scr->base;
  scrp += y * scr->rowbytes / sizeof(*scrp) + x;

  *scrp = (pixelfmt_any8_t) pxl;
}

static void screen_set_pixel_16(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  pixelfmt_any16_t *scrp;

  scrp = scr->base;
  scrp += y * scr->rowbytes / sizeof(*scrp) + x;

  *scrp = pxl;
}

static void screen_set_pixel_32(screen_t      *scr,
                                int            x,
                                int            y,
                                pixelfmt_any_t pxl)
{
  pixelfmt_any32_t *scrp;

  scrp = scr->base;
  scrp += y * scr->rowbytes / sizeof(*scrp) + x;

  *scrp = pxl;
}

typedef void (*set_pixel_fn_t)(screen_t *, int, int, pixelfmt_any_t);

/* Writes "pxl" at (x, y), already known to be inside the clip. */
static void screen_plot_pixel(screen_t      *scr,
                              int            x,
                              int            y,
                              pixelfmt_any_t pxl)
{
  static const set_pixel_fn_t set_pixel_fns[] =
  {
    screen_set_pixel_p1,
    screen_set_pixel_p2,
    screen_set_pixel_p4,
    screen_set_pixel_p8,
    screen_set_pixel_16,
    screen_set_pixel_32,
  };

  int log2bpp;

  log2bpp = pixelfmt_log2bpp(scr->format);
  assert(log2bpp >= 0 && log2bpp < NELEMS(set_pixel_fns));
  set_pixel_fns[log2bpp](scr, x, y, pxl);
}

/* Whether (x, y) is inside both the screen and its clip; an empty clip means
 * unclipped. Same answer as screen_get_clip + box_contains_point, but open
 * coded: this runs once per plotted pixel and the box_* helpers are out of
 * line. */
static int screen_pixel_visible(const screen_t *scr, int x, int y)
{
  const box_t *c;

  if (x < 0 || y < 0 || x >= scr->size.w || y >= scr->size.h)
    return 0;

  c = &scr->clip;
  if (c->x0 >= c->x1 || c->y0 >= c->y1)
    return 1;

  return x >= c->x0 && y >= c->y0 && x < c->x1 && y < c->y1;
}

void screen_set_pixel(screen_t *scr, int x, int y, colour_t colour)
{
  if (!screen_pixel_visible(scr, x, y))
    return;

  screen_plot_pixel(scr, x, y, screen_colour_to_pixel(scr, colour));
}

pixelfmt_any_t screen_colour_to_pixel(const screen_t *scr, colour_t colour)
{
  return colour_to_pixel(scr->palette,
                         pixelfmt_paletted_nentries(scr->format),
                         colour, scr->format);
}

void screen_set_pixel_value(screen_t *scr, int x, int y, pixelfmt_any_t pxl)
{
  if (!screen_pixel_visible(scr, x, y))
    return;

  screen_plot_pixel(scr, x, y, pxl);
}

/* Each helper alpha-blends "colour" at "alpha" into the single pixel (x, y),
 * already known to be inside the clip. */

static void screen_blend_pixel_p1(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  unsigned char *scrp;
  int            shift;
  unsigned char  idx, out;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 3);
  shift = x & 7;
  idx   = (*scrp >> shift) & 1;

  scr->span->blendconst(&out, &idx, &colour, 1, alpha, scr->palette);

  *scrp = (unsigned char) ((*scrp & ~(1 << shift)) | ((out & 1) << shift));
}

static void screen_blend_pixel_p2(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  unsigned char *scrp;
  int            shift;
  unsigned char  idx, out;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 2);
  shift = (x & 3) << 1;
  idx   = (*scrp >> shift) & 3;

  scr->span->blendconst(&out, &idx, &colour, 1, alpha, scr->palette);

  *scrp = (unsigned char) ((*scrp & ~(3 << shift)) | ((out & 3) << shift));
}

static void screen_blend_pixel_p4(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  unsigned char *scrp;
  int            shift;
  unsigned char  idx, out;

  scrp  = (unsigned char *) scr->base + y * scr->rowbytes + (x >> 1);
  shift = (x & 1) * 4;
  idx   = (*scrp >> shift) & 0xF;

  scr->span->blendconst(&out, &idx, &colour, 1, alpha, scr->palette);

  *scrp = (unsigned char) ((*scrp & ~(0xF << shift)) | ((out & 0xF) << shift));
}

static void screen_blend_pixel_p8(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  unsigned char *scrp;
  unsigned char  idx, out;

  scrp = (unsigned char *) scr->base + y * scr->rowbytes + x;
  idx  = *scrp;

  scr->span->blendconst(&out, &idx, &colour, 1, alpha, scr->palette);

  *scrp = out;
}

static void screen_blend_pixel_y8(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  unsigned char *scrp;
  unsigned char  grey;

  scrp = (unsigned char *) scr->base + y * scr->rowbytes + x;
  grey = (unsigned char) colour_get_luma(&colour);

  scr->span->blendconst(scrp, scrp, &grey, 1, alpha, NULL);
}

static void screen_blend_pixel_16(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  pixelfmt_any16_t *scrp;
  pixelfmt_any_t    colpx;

  colpx = colour_to_pixel(NULL, 0, colour, scr->format);

  scrp = scr->base;
  scrp += y * scr->rowbytes / sizeof(*scrp) + x;

  scr->span->blendconst(scrp, scrp, &colpx, 1, alpha, NULL);
}

static void screen_blend_pixel_32(screen_t *scr,
                                  int       x,
                                  int       y,
                                  colour_t  colour,
                                  int       alpha)
{
  pixelfmt_any32_t *scrp;
  pixelfmt_any_t    colpx;

  colpx = colour_to_pixel(NULL, 0, colour, scr->format);

  scrp = scr->base;
  scrp += y * scr->rowbytes / sizeof(*scrp) + x;

  scr->span->blendconst(scrp, scrp, &colpx, 1, alpha, NULL);
}

typedef void (*blend_pixel_fn_t)(screen_t *, int, int, colour_t, int);

static void screen_blend_pixel(screen_t *scr,
                               int       x,
                               int       y,
                               colour_t  colour,
                               int       alpha)
{
  static const blend_pixel_fn_t blend_pixel_fns[] =
  {
    screen_blend_pixel_p1,
    screen_blend_pixel_p2,
    screen_blend_pixel_p4,
    screen_blend_pixel_p8,
    screen_blend_pixel_16,
    screen_blend_pixel_32,
  };

  box_t clip;
  int   log2bpp;

  assert(alpha >= 0);
  assert(alpha <= 255);

  if (screen_get_clip(scr, &clip) || !box_contains_point(&clip, x, y))
    return;

  if (scr->format == pixelfmt_y8)
  {
    /* y8 shares p8's log2bpp but blends grey bytes, not palette entries */
    screen_blend_pixel_y8(scr, x, y, colour, alpha);
    return;
  }

  log2bpp = pixelfmt_log2bpp(scr->format);
  assert(log2bpp >= 0 && log2bpp < NELEMS(blend_pixel_fns));
  blend_pixel_fns[log2bpp](scr, x, y, colour, alpha);
}

/* ----------------------------------------------------------------------- */

/* Fills with "pxl", or, if "colour" is non-NULL, with "colour" resolved to a
 * pixel only once the rect is known to be at least partly visible. */
static void screen_fill_rect_common(screen_t       *scr,
                                    int             x,
                                    int             y,
                                    size2d_t        size,
                                    const colour_t *colour,
                                    pixelfmt_any_t  pxl)
{
  box_t          clip_box;
  box_t          rect_box;
  box_t          draw_box;
  int            width;
  unsigned char *rowp;
  int            yy;

  if (screen_get_clip(scr, &clip_box))
    return; /* invalid clipped screen */

  rect_box.x0 = x;
  rect_box.y0 = y;
  rect_box.x1 = x + size.w;
  rect_box.y1 = y + size.h;
  if (box_intersection(&clip_box, &rect_box, &draw_box))
    return;

  width = draw_box.x1 - draw_box.x0;

  if (colour != NULL)
    pxl = screen_colour_to_pixel(scr, *colour);

  assert(scr->span && scr->span->fill);
  if (scr->span == NULL || scr->span->fill == NULL)
    return;

  rowp = (unsigned char *) scr->base + draw_box.y0 * scr->rowbytes;
  for (yy = draw_box.y0; yy < draw_box.y1; yy++)
  {
    scr->span->fill(rowp, draw_box.x0, pxl, width);
    rowp += scr->rowbytes;
  }
}

void screen_fill_rect(screen_t *scr,
                      int       x,
                      int       y,
                      size2d_t  size,
                      colour_t  colour)
{
  screen_fill_rect_common(scr, x, y, size, &colour, 0);
}

void screen_fill_rect_value(screen_t      *scr,
                            int            x,
                            int            y,
                            size2d_t       size,
                            pixelfmt_any_t pxl)
{
  screen_fill_rect_common(scr, x, y, size, NULL, pxl);
}

void screen_fill_rects(screen_t    *scr,
                       const box_t *boxes,
                       int          nboxes,
                       colour_t     colour)
{
  int i;

  for (i = 0; i < nboxes; i++)
    screen_fill_rect(scr,
                     boxes[i].x0,
                     boxes[i].y0,
                     box_size(&boxes[i]),
                     colour);
}

void screen_fill_square(screen_t *scr,
                        int       x,
                        int       y,
                        int       size,
                        colour_t  colour)
{
  screen_fill_rect(scr, x, y, SIZE2D(size, size), colour);
}

/* ----------------------------------------------------------------------- */

/* Per-blit ordered-dither state: the threshold map the method selects (8x8
 * Bayer or 64x64 blue noise, both yielding 0..63 per pixel) and one signed
 * bias for each of those 64 thresholds. */
typedef struct
{
  int (*threshold)(int x, int y);
  int   tab[64];
}
dither_t;

/* The bias table, indexed by the method's threshold for (sx, sy).
 *
 * "gap" is the per-channel distance between adjacent output colours; the
 * threshold cell (-32..31 about zero) nudges a channel value by up to half
 * that gap either way, so a value sitting between two entries lands on one or
 * the other in a fixed pattern instead of always snapping to the nearer.
 * Building the table hoists the one divide out of the inner loop -- the
 * per-pixel cost drops to a lookup and an add.
 *
 * For a paletted screen "gap" is the pixelmap's step, measured from the real
 * palette: the quantiser's bucket width alone (8 on p8) is far finer than a
 * 256-entry colour palette's spacing (51 for the web-safe cube), and keying
 * off it leaves the dither too faint to hide the banding. The paletted paths
 * pass three quarters of the step: at the full step a flat colour sitting on
 * one entry is nudged far enough to hit off-grid neighbours (black speckles
 * with a UI colour such as PICO-8 dark blue).
 *
 * dither_bias_build fills "tab" and returns 1 when dithering is on and useful
 * (gap >= 2), 0 when the caller should skip the bias entirely.
 *
 * ponytail: one gap for all three channels and the whole palette -- right
 * for an even palette, weak or strong in parts of a lopsided one; key the
 * bias on the nearest two entries per pixel if that matters. */
static int dither_bias_build(dither_t       *d,
                             int             gap,
                             screen_dither_t method)
{
  int i;

  switch (method)
  {
  case screen_DITHER_BAYER:      d->threshold = pattern_bayer_threshold;      break;
  case screen_DITHER_BLUE_NOISE: d->threshold = pattern_blue_noise_threshold; break;
  default:                       return 0;
  }

  if (gap < 2)
    return 0;

  for (i = 0; i < 64; i++)
    d->tab[i] = ((i - 32) * gap) / 64;

  return 1;
}

/* Apply the pre-built bias for sprite-local pixel (sx, sy) to channel value
 * "v" (0..255), result clamped to 0..255. Coordinates are relative to the
 * source bitmap's top-left, not the screen, so the dither pattern stays fixed
 * to the sprite as its window moves rather than crawling across it. */
static unsigned int dither_channel(unsigned int    v,
                                   const dither_t *d,
                                   int             sx,
                                   int             sy)
{
  int adj;

  adj = d->tab[d->threshold(sx, sy)];

  return (unsigned int) CLAMP((int) v + adj, 0, 255);
}

/* The palette index a deep-to-paletted pixelmap gives for an RGB colour. */
static unsigned int paletted_lookup(const pixelmap_t *pm,
                                    unsigned int      r,
                                    unsigned int      g,
                                    unsigned int      b)
{
  unsigned int idx;
  unsigned int log2bpp;
  unsigned int log2perbyte;

  idx = ((r >> (8 - pm->rbits)) << (pm->gbits + pm->bbits))
      | ((g >> (8 - pm->gbits)) << pm->bbits)
      | ( b >> (8 - pm->bbits));

  log2bpp     = pm->dest_log2bpp;
  log2perbyte = 3 - log2bpp;

  return (pm->entries[idx >> log2perbyte]
          >> ((idx & ((1u << log2perbyte) - 1)) << log2bpp))
       & ((1u << (1u << log2bpp)) - 1);
}

/* The palette index to draw for source colour (r, g, b) at sprite-local pixel
 * (sx, sy), with "bias" NULL for no dither. A colour already on the entry it
 * maps to has no error to spread, so it stays there: the bias would otherwise
 * move it to a close neighbour, as one gap suits only part of a lopsided
 * palette. */
static unsigned int paletted_pixel(const pixelmap_t *pm,
                                   const colour_t   *palette,
                                   const dither_t   *bias,
                                   int               sx,
                                   int               sy,
                                   unsigned int      r,
                                   unsigned int      g,
                                   unsigned int      b)
{
  unsigned int pxl;
  unsigned int pr, pg, pb;

  pxl = paletted_lookup(pm, r, g, b);
  if (bias == NULL)
    return pxl;

  colour_get_rgb(&palette[pxl], &pr, &pg, &pb);
  if (pr == r && pg == g && pb == b)
    return pxl;

  return paletted_lookup(pm,
                         dither_channel(r, bias, sx, sy),
                         dither_channel(g, bias, sx, sy),
                         dither_channel(b, bias, sx, sy));
}

/* Non-zero if "src" is a direct-colour format src_fetch_rgba can read
 * without a palette lookup: any 32bpp, rgb565 / rgbx5551, or y8. */
static int src_is_deep(const bitmap_t *src)
{
  return pixelfmt_log2bpp(src->format) == 5 ||
         src->format == pixelfmt_rgb565 ||
         src->format == pixelfmt_rgbx5551 ||
         src->format == pixelfmt_y8;
}

/* Read source pixel (srcx, srcy) -- relative to the source bitmap's own
 * top-left, not the screen -- as an rgba8888 colour_t. "srcpal" is the
 * source's palette (from src_palette_for), or NULL when src is already deep
 * (a bgr(x|a)8888 one has R and B swapped back here); either way this is the
 * one place that knows how to decode a packed p1/p2/p4/p8 index versus a
 * plain deep read, so every screen_copy_bitmap_p1/p2/p4/p8/16/32 helper below
 * shares it instead of striding a 32bpp read through a narrower source or
 * unpacking to a scratch buffer first. */
static colour_t src_fetch_rgba(const bitmap_t *src,
                               const colour_t *srcpal,
                               int             srcx,
                               int             srcy)
{
  colour_t             c;
  const unsigned char *row;

  row = (const unsigned char *) src->base + srcy * src->rowbytes;

  if (srcpal == NULL && src->format == pixelfmt_y8)
  {
    unsigned int v;

    v = row[srcx];
    c = colour_rgb(v, v, v);
  }
  else if (srcpal == NULL && (src->format == pixelfmt_rgb565 ||
                         src->format == pixelfmt_rgbx5551))
  {
    unsigned int px16;
    unsigned int r, g, b;

    px16 = ((const unsigned short *) row)[srcx];
    if (src->format == pixelfmt_rgb565)
    {
      r = PIXELFMT_Rxx565(px16);
      g = PIXELFMT_xGx565(px16);
      b = PIXELFMT_xxB565(px16);
      g = (g << 2) | (g >> 4);
    }
    else
    {
      r = PIXELFMT_Rxxx5551(px16);
      g = PIXELFMT_xGxx5551(px16);
      b = PIXELFMT_xxBx5551(px16);
      g = (g << 3) | (g >> 2);
    }
    r = (r << 3) | (r >> 2);
    b = (b << 3) | (b >> 2);

    c = colour_rgb(r, g, b);
  }
  else if (srcpal == NULL)
  {
    pixelfmt_any32_t px;

    px = ((const pixelfmt_any32_t *) row)[srcx];

    /* ponytail: only the R/B-swapped orders are decoded; the alpha-first
     * abgr/argb8888 still read as rgba8888 */
    if (src->format == pixelfmt_bgrx8888 || src->format == pixelfmt_bgra8888)
      px = PIXELFMT_MAKE_RGBA8888(PIXELFMT_xxRx8888(px),
                                  PIXELFMT_xGxx8888(px),
                                  PIXELFMT_Bxxx8888(px),
                                  PIXELFMT_xxxA8888(px));

    c.primary = px;
  }
  else
  {
    int idx;

    switch (pixelfmt_log2bpp(src->format))
    {
    case 0:  idx = (row[srcx >> 3] >> (srcx & 7)) & 1;          break;
    case 1:  idx = (row[srcx >> 2] >> ((srcx & 3) << 1)) & 3;   break;
    case 2:  idx = (row[srcx >> 1] >> ((srcx & 1) * 4)) & 0xF;  break;
    default: idx = row[srcx];                                   break;
    }

    c = srcpal[idx];
  }

  return c;
}

/* The palette src_fetch_rgba() decodes a paletted src through, or NULL when
 * src is deep. A palette is already rgba8888 colour_t, so it is read as is:
 * no conversion table, and no pixelmap cache slot taken per source palette.
 * NULL for a paletted src means it has no palette. */
static const colour_t *src_palette_for(const bitmap_t *src)
{
  if (src_is_deep(src))
    return NULL;

  return src->palette;
}

/* Source coordinate maps for a scaled blit: "x" and "y" give the source
 * column and row for each draw box column and row offset. The copy helpers
 * take NULL in place of a map for a 1:1 blit. */
typedef struct copy_map
{
  const int *x;
  const int *y;
}
copy_map_t;

/* The source column and row for draw box offset "off" of a blit whose
 * top-left is at "org". */
#define COPY_SRCX(map, box, org, off) \
  ((map) ? (map)->x[off] : (box)->x0 + (off) - (org))
#define COPY_SRCY(map, box, org, off) \
  ((map) ? (map)->y[off] : (box)->y0 + (off) - (org))

/* Write the p4 pixel "pxl" at "x" in the screen row "drow". */
static void put_p4(unsigned char *drow, int x, int pxl)
{
  unsigned char *scrp;
  int            shift;

  scrp  = drow + (x >> 1);
  shift = (x & 1) * 4;
  *scrp = (unsigned char) ((*scrp & ~(0xF << shift)) | (pxl << shift));
}

/* screen_copy_bitmap_p4's undithered p4-source case: each of the source's 16
 * palette entries is matched to a screen index once, up front, leaving the
 * inner loop a nibble remap. A source with no transparent entries is copied
 * a whole screen byte, two pixels, per lookup, unless scaled by "map". "pm"
 * is the rgba8888->screen pixelmap and "srcpal" the source's palette. */
static result_t screen_copy_bitmap_p4_from_p4(screen_t         *scr,
                                              int               x,
                                              int               y,
                                              const bitmap_t   *src,
                                              const box_t      *draw_box,
                                              const copy_map_t *map,
                                              int               has_alpha,
                                              const pixelmap_t *pm,
                                              const colour_t   *srcpal)
{
  int           remap[16]; /* source index -> screen index, or -1 if
                            * transparent */
  int           opaque;
  int           i;
  unsigned char pairs[256]; /* source pixel pair -> screen pixel pair */
  int           yy;

  opaque = 1;

  for (i = 0; i < 16; i++)
  {
    colour_t     c;
    unsigned int r, g, b, idx;

    c = srcpal[i];
    if (has_alpha && colour_get_alpha(&c) == 0)
    {
      remap[i] = -1;
      opaque   = 0;
      continue;
    }

    pixelmap_extract_rgb(pm, c.primary, &r, &g, &b);
    idx = ((r >> (8 - pm->rbits)) << (pm->gbits + pm->bbits))
        | ((g >> (8 - pm->gbits)) << pm->bbits)
        | ( b >> (8 - pm->bbits));
    remap[i] = (pm->entries[idx >> 1] >> ((idx & 1) << 2)) & 0xF;
  }

  if (opaque && map == NULL)
    for (i = 0; i < 256; i++)
      pairs[i] = (unsigned char) (remap[i & 0xF] | (remap[i >> 4] << 4));

  for (yy = draw_box->y0; yy < draw_box->y1; yy++)
  {
    const unsigned char *srow;
    unsigned char       *drow;
    int                  dstx;

    srow = (const unsigned char *) src->base +
           COPY_SRCY(map, draw_box, y, yy - draw_box->y0) * src->rowbytes;
    drow = (unsigned char *) scr->base + yy * scr->rowbytes;
    dstx = draw_box->x0;

    if (opaque && map == NULL)
    {
      int srcx;
      int v;

      if (dstx & 1)
      {
        srcx = dstx - x;
        put_p4(drow, dstx, remap[(srow[srcx >> 1] >> ((srcx & 1) * 4)) & 0xF]);
        dstx++;
      }

      /* whole screen bytes; an odd x straddles two source bytes */
      for (; dstx + 1 < draw_box->x1; dstx += 2)
      {
        srcx = dstx - x;
        if (srcx & 1)
          v = (srow[srcx >> 1] >> 4) | (srow[(srcx >> 1) + 1] << 4);
        else
          v = srow[srcx >> 1];
        drow[dstx >> 1] = pairs[v & 0xFF];
      }
    }

    for (; dstx < draw_box->x1; dstx++)
    {
      int srcx;
      int pxl;

      srcx = COPY_SRCX(map, draw_box, x, dstx - draw_box->x0);
      pxl  = remap[(srow[srcx >> 1] >> ((srcx & 1) * 4)) & 0xF];
      if (pxl < 0)
        continue; /* fully transparent: leave background alone */

      put_p4(drow, dstx, pxl);
    }
  }

  return result_OK;
}

/* Blit "src" onto the paletted screen, its top-left at (x, y), clipped to
 * "draw_box". No linear channel bits to blend, so this does an alpha-tested
 * transfer (skip fully transparent, else nearest palette match) rather than
 * true blending, matching screen_set_pixel's case 2. With "dither" set the
 * source RGB is ordered-dithered per pixel before the nearest-match lookup,
 * breaking up the banding a shallow palette otherwise shows on a gradient; the
 * Bayer cell is keyed on the sprite-local pixel so the pattern travels with
 * the sprite. Returns result_NOT_SUPPORTED if there is no deep->paletted
 * conversion table, or a paletted source has no palette. */
static result_t screen_copy_bitmap_p4(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  unsigned char    *dstbase;
  const pixelmap_t *pm;
  const colour_t   *srcpal;
  dither_t          bias;
  int               do_dither;
  int               clipped_width, clipped_height;
  int               yy;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  dstbase = scr->base;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  /* Cached RGB->index table turns the inner loop into a mask-and-lookup. */
  pm = pixelmap_get(pixelfmt_rgba8888, scr->format, scr->palette, 16);
  if (pm == NULL)
    return result_NOT_SUPPORTED;

  do_dither = dither_bias_build(&bias, pm->step * 3 / 4, dither);

  if (src->format == pixelfmt_p4 && !do_dither)
    return screen_copy_bitmap_p4_from_p4(scr, x, y, src, draw_box, map,
                                         has_alpha, pm, srcpal);

  for (yy = 0; yy < clipped_height; yy++)
  {
    unsigned char *rowp;
    int            srcy;
    int            xx;

    srcy = COPY_SRCY(map, draw_box, y, yy);
    rowp = dstbase + (draw_box->y0 + yy) * scr->rowbytes;

    for (xx = 0; xx < clipped_width; xx++)
    {
      colour_t       c;
      unsigned int   r, g, b;
      int            dstx, srcx;
      unsigned char *scrp;
      int            shift;
      pixelfmt_any_t pxl;

      srcx = COPY_SRCX(map, draw_box, x, xx);
      c    = src_fetch_rgba(src, srcpal, srcx, srcy);
      if (has_alpha && colour_get_alpha(&c) == 0)
        continue; /* fully transparent: leave background alone */

      dstx  = draw_box->x0 + xx;
      scrp  = rowp + (dstx >> 1);
      shift = (dstx & 1) * 4;

      pixelmap_extract_rgb(pm, c.primary, &r, &g, &b);
      pxl = paletted_pixel(pm, scr->palette, do_dither ? &bias : NULL,
                           srcx, srcy, r, g, b);

      *scrp = (unsigned char) ((*scrp & ~(0xF << shift)) | ((pxl & 0xF) << shift));
    }
  }

  return result_OK;
}

/* As screen_copy_bitmap_p4 but for the 8bpp screen: alpha-tested transfer,
 * optional ordered dither, nearest palette match. p8 is a plain byte per
 * pixel, so both the deep->index table lookup and the screen store are
 * straight byte accesses with no sub-byte packing. Returns
 * result_NOT_SUPPORTED if there is no deep->paletted conversion table for
 * the screen's format. */
static result_t screen_copy_bitmap_p8(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  unsigned char    *dstbase;
  const pixelmap_t *pm;
  const colour_t   *srcpal;
  dither_t          bias;
  int               do_dither;
  int               clipped_width, clipped_height;
  int               yy;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  dstbase = scr->base;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  pm = pixelmap_get(pixelfmt_rgba8888, scr->format, scr->palette, 256);
  if (pm == NULL)
    return result_NOT_SUPPORTED;

  do_dither = dither_bias_build(&bias, pm->step * 3 / 4, dither);

  for (yy = 0; yy < clipped_height; yy++)
  {
    unsigned char *rowp;
    int            srcy;
    int            xx;

    srcy = COPY_SRCY(map, draw_box, y, yy);
    rowp = dstbase + (draw_box->y0 + yy) * scr->rowbytes;

    for (xx = 0; xx < clipped_width; xx++)
    {
      colour_t     c;
      unsigned int r, g, b;
      int          dstx, srcx;

      srcx = COPY_SRCX(map, draw_box, x, xx);
      c    = src_fetch_rgba(src, srcpal, srcx, srcy);
      if (has_alpha && colour_get_alpha(&c) == 0)
        continue; /* fully transparent: leave background alone */

      dstx = draw_box->x0 + xx;

      pixelmap_extract_rgb(pm, c.primary, &r, &g, &b);

      rowp[dstx] = (unsigned char) paletted_pixel(pm, scr->palette,
                                                  do_dither ? &bias : NULL,
                                                  srcx, srcy, r, g, b);
    }
  }

  return result_OK;
}

/* Blit "src" onto the 1bpp screen, its top-left at (x, y), clipped to
 * "draw_box". Like screen_copy_bitmap_p4 this is an alpha-tested transfer
 * (skip fully transparent, else nearest of the two palette entries) rather
 * than a blend -- a 1bpp screen has no channel bits to blend. "dither"
 * ordered-dithers the source RGB per pixel first. The cached RGB->index table
 * turns the inner loop into a mask-and-lookup; bit 0 of a byte is the
 * leftmost pixel. Returns result_NOT_SUPPORTED if there is no deep->paletted
 * conversion table for the screen's format. */
static result_t screen_copy_bitmap_p1(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  unsigned char    *dstbase;
  const pixelmap_t *pm;
  const colour_t   *srcpal;
  dither_t          bias;
  int               do_dither;
  int               clipped_width, clipped_height;
  int               yy;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  dstbase = scr->base;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  pm = pixelmap_get(pixelfmt_rgba8888, scr->format, scr->palette, 2);
  if (pm == NULL)
    return result_NOT_SUPPORTED;

  do_dither = dither_bias_build(&bias, pm->step * 3 / 4, dither);

  for (yy = 0; yy < clipped_height; yy++)
  {
    unsigned char *rowp;
    int            srcy;
    int            xx;

    srcy = COPY_SRCY(map, draw_box, y, yy);
    rowp = dstbase + (draw_box->y0 + yy) * scr->rowbytes;

    for (xx = 0; xx < clipped_width; xx++)
    {
      colour_t       c;
      unsigned int   r, g, b;
      int            dstx, shift, srcx;
      unsigned char *scrp;
      pixelfmt_any_t pxl;

      srcx = COPY_SRCX(map, draw_box, x, xx);
      c    = src_fetch_rgba(src, srcpal, srcx, srcy);
      if (has_alpha && colour_get_alpha(&c) == 0)
        continue; /* fully transparent: leave background alone */

      dstx  = draw_box->x0 + xx;
      scrp  = rowp + (dstx >> 3);
      shift = dstx & 7;

      pixelmap_extract_rgb(pm, c.primary, &r, &g, &b);
      pxl = paletted_pixel(pm, scr->palette, do_dither ? &bias : NULL,
                           srcx, srcy, r, g, b);

      *scrp = (unsigned char) ((*scrp & ~(1 << shift)) | ((pxl & 1) << shift));
    }
  }

  return result_OK;
}

/* Blit "src" onto the 2bpp screen, its top-left at (x, y), clipped to
 * "draw_box". Alpha-tested transfer to the nearest of the four palette
 * entries, exactly as screen_copy_bitmap_p1 but two bits per pixel: bits
 * 1..0 of a byte are the leftmost pixel and the cached RGB->index table is
 * packed four entries to the byte. "dither" ordered-dithers the source RGB
 * per pixel first. Returns result_NOT_SUPPORTED if there is no deep->paletted
 * conversion table for the screen's format. */
static result_t screen_copy_bitmap_p2(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  unsigned char    *dstbase;
  const pixelmap_t *pm;
  const colour_t   *srcpal;
  dither_t          bias;
  int               do_dither;
  int               clipped_width, clipped_height;
  int               yy;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  dstbase = scr->base;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  pm = pixelmap_get(pixelfmt_rgba8888, scr->format, scr->palette, 4);
  if (pm == NULL)
    return result_NOT_SUPPORTED;

  do_dither = dither_bias_build(&bias, pm->step * 3 / 4, dither);

  for (yy = 0; yy < clipped_height; yy++)
  {
    unsigned char *rowp;
    int            srcy;
    int            xx;

    srcy = COPY_SRCY(map, draw_box, y, yy);
    rowp = dstbase + (draw_box->y0 + yy) * scr->rowbytes;

    for (xx = 0; xx < clipped_width; xx++)
    {
      colour_t       c;
      unsigned int   r, g, b;
      int            dstx, shift, srcx;
      unsigned char *scrp;
      pixelfmt_any_t pxl;

      srcx = COPY_SRCX(map, draw_box, x, xx);
      c    = src_fetch_rgba(src, srcpal, srcx, srcy);
      if (has_alpha && colour_get_alpha(&c) == 0)
        continue; /* fully transparent: leave background alone */

      dstx  = draw_box->x0 + xx;
      scrp  = rowp + (dstx >> 2);
      shift = (dstx & 3) << 1;

      pixelmap_extract_rgb(pm, c.primary, &r, &g, &b);
      pxl = paletted_pixel(pm, scr->palette, do_dither ? &bias : NULL,
                           srcx, srcy, r, g, b);

      *scrp = (unsigned char) ((*scrp & ~(3 << shift)) | ((pxl & 3) << shift));
    }
  }

  return result_OK;
}

/* ----------------------------------------------------------------------- */

/* Fast row conversion for a deep 32bpp source onto a deep screen: what
 * src_fetch_rgba then colour_to_pixel does a pixel at a time, chosen once
 * per blit and done in loops the compiler can vectorise. */

typedef struct fastblit
{
  int              swap; /* swap R and B: one of source and screen is bgr */
  pixelfmt_any32_t set;  /* bits forced on, for an opaque (x) screen */
  int              pack; /* 16bpp screen: 0 = 32bpp, 565 or 5551 */
}
fastblit_t;

/* Non-zero, with "fb" filled in, if "src" can blit onto "scr" by fastblit
 * rows. Dithering and paletted or 16bpp sources take the per-pixel path. */
static int fastblit_init(fastblit_t     *fb,
                         const screen_t *scr,
                         const bitmap_t *src,
                         int             do_dither)
{
  int src_bgr;

  if (do_dither || pixelfmt_log2bpp(src->format) != 5)
    return 0;

  /* as src_fetch_rgba: only these are decoded as R/B-swapped */
  src_bgr = src->format == pixelfmt_bgrx8888 ||
            src->format == pixelfmt_bgra8888;

  fb->set  = 0;
  fb->pack = 0;
  switch (scr->format)
  {
  case pixelfmt_rgbx8888:
    fb->set = (pixelfmt_any32_t) PIXELFMT_OPAQUE << PIXELFMT_xxxA8888_SHIFT;
    /* FALLTHROUGH */
  case pixelfmt_rgba8888:
    fb->swap = src_bgr;
    break;

  case pixelfmt_bgrx8888:
    fb->set = (pixelfmt_any32_t) PIXELFMT_OPAQUE << PIXELFMT_xxxA8888_SHIFT;
    /* FALLTHROUGH */
  case pixelfmt_bgra8888:
    fb->swap = !src_bgr;
    break;

  case pixelfmt_rgb565:   fb->swap =  src_bgr; fb->pack = 565;  break;
  case pixelfmt_bgr565:   fb->swap = !src_bgr; fb->pack = 565;  break;
  case pixelfmt_rgbx5551: fb->swap =  src_bgr; fb->pack = 5551; break;
  case pixelfmt_bgrx5551: fb->swap = !src_bgr; fb->pack = 5551; break;

  default:
    return 0;
  }

  return 1;
}

/* Convert "n" source pixels to 32bpp screen pixels, or for a 16bpp screen
 * to rgba8888 in the screen's R/B order, ready for fastblit_pack. */
static void fastblit_row32(const fastblit_t       *fb,
                           pixelfmt_any32_t       *out,
                           const pixelfmt_any32_t *in,
                           int                     n)
{
  pixelfmt_any32_t set;
  int              i;

  set = fb->set;
  if (fb->swap)
    for (i = 0; i < n; i++)
      out[i] = (pixelfmt_any32_t) PIXELFMT_MAKE_RGBA8888(PIXELFMT_xxRx8888(in[i]),
                                                         PIXELFMT_xGxx8888(in[i]),
                                                         PIXELFMT_Bxxx8888(in[i]),
                                                         PIXELFMT_xxxA8888(in[i])) | set;
  else
    for (i = 0; i < n; i++)
      out[i] = in[i] | set;
}

/* Pack "n" pixels from fastblit_row32 down to the 16bpp screen's format. */
static void fastblit_pack(const fastblit_t       *fb,
                          pixelfmt_any16_t       *out,
                          const pixelfmt_any32_t *in,
                          int                     n)
{
  int i;

  if (fb->pack == 565)
    for (i = 0; i < n; i++)
      out[i] = (pixelfmt_any16_t) PIXELFMT_MAKE_RGB565(PIXELFMT_Rxxx8888(in[i]) >> 3,
                                                       PIXELFMT_xGxx8888(in[i]) >> 2,
                                                       PIXELFMT_xxBx8888(in[i]) >> 3);
  else
    for (i = 0; i < n; i++)
      out[i] = (pixelfmt_any16_t) PIXELFMT_MAKE_RGBX5551(PIXELFMT_Rxxx8888(in[i]) >> 3,
                                                         PIXELFMT_xGxx8888(in[i]) >> 3,
                                                         PIXELFMT_xxBx8888(in[i]) >> 3);
}

/* The alpha of "n" source pixels, as src_fetch_rgba reads it. */
static void fastblit_alpha(unsigned char          *out,
                           const pixelfmt_any32_t *in,
                           int                     n)
{
  int i;

  for (i = 0; i < n; i++)
    out[i] = (unsigned char) PIXELFMT_xxxA8888(in[i]);
}

/* The first source pixel of the blit's row "srcy". */
static const pixelfmt_any32_t *fastblit_src(const bitmap_t *src,
                                            const box_t    *draw_box,
                                            int             x,
                                            int             srcy)
{
  return (const pixelfmt_any32_t *) ((const unsigned char *) src->base +
                                     srcy * src->rowbytes) +
         draw_box->x0 - x;
}

/* Blit "src" onto the 32bpp screen, its top-left at (x, y), clipped to
 * "draw_box", alpha-blending row spans through the span registry. A paletted
 * "src" is decoded through its palette (see src_fetch_rgba) a pixel at a time
 * into the same colbuf/alphabuf chunk a deep source fills, so the span blend
 * call itself doesn't care which kind of source it was. Returns
 * result_NOT_SUPPORTED if "src" is paletted and has no palette. */
static result_t screen_copy_bitmap_32(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  pixelfmt_any32_t  colbuf[BITMAP_BLIT_CHUNK];
  unsigned char     alphabuf[BITMAP_BLIT_CHUNK];
  const colour_t   *srcpal;
  fastblit_t        fb;
  int               fast;
  pixelfmt_any32_t *dstrow;
  int               clipped_width, clipped_height;
  int               yy;

  (void) dither;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  /* ponytail: a scaled blit takes the per-pixel path; gather mapped source
   * pixels into a chunk for fastblit_row32 if scaled blits need the speed */
  fast = map == NULL && fastblit_init(&fb, scr, src, 0);
  if (!has_alpha)
    /* as the span blend at full alpha leaves a bgra8888 screen */
    fb.set = (pixelfmt_any32_t) PIXELFMT_OPAQUE << PIXELFMT_xxxA8888_SHIFT;

  dstrow = scr->base;
  dstrow += draw_box->y0 * scr->rowbytes / (int) sizeof(*dstrow) + draw_box->x0;

  for (yy = 0; yy < clipped_height; yy++)
  {
    const pixelfmt_any32_t *srcrow;
    pixelfmt_any32_t       *dstpx;
    int                     srcy;
    int                     remaining, done;

    srcy      = COPY_SRCY(map, draw_box, y, yy);
    dstpx     = dstrow;
    remaining = clipped_width;
    done      = 0;

    if (fast)
    {
      srcrow = fastblit_src(src, draw_box, x, srcy);
      if (!has_alpha)
      {
        /* a blend at full alpha is a copy */
        fastblit_row32(&fb, dstpx, srcrow, clipped_width);
        remaining = 0;
      }
    }
    else
    {
      srcrow = NULL;
    }

    while (remaining > 0)
    {
      int chunk, i;

      chunk = MIN(remaining, BITMAP_BLIT_CHUNK);

      if (fast)
      {
        fastblit_row32(&fb, colbuf, srcrow + done, chunk);
        fastblit_alpha(alphabuf, srcrow + done, chunk);
      }
      else
      {
        for (i = 0; i < chunk; i++)
        {
          colour_t c;

          c           = src_fetch_rgba(src, srcpal,
                                       COPY_SRCX(map, draw_box, x, done + i),
                                       srcy);
          colbuf[i]   = colour_to_pixel(scr->palette, 0, c, scr->format);
          alphabuf[i] = has_alpha ? colour_get_alpha(&c) : PIXELFMT_OPAQUE;
        }
      }

      scr->span->blendarray(dstpx, dstpx, colbuf, chunk, alphabuf);

      dstpx     += chunk;
      done      += chunk;
      remaining -= chunk;
    }

    dstrow += scr->rowbytes / (int) sizeof(*dstrow);
  }

  return result_OK;
}

/* Add ordered-dither offset "off" (0..2^(8-bits)-1) to 8-bit channel value "v",
 * ready for truncating to "bits" bits. A channel expands to 8 bits with its top
 * bits repeated in the low ones, so level k shows as (k << (8-bits)) plus
 * k >> (2*bits-8). Taking that back off first puts each level's own colour on
 * a multiple of the step: it stays on its level at any offset, and values
 * between two levels mix them in proportion. Cannot overflow: 255 becomes the
 * top level's multiple, and the offset stays within the step. */
static unsigned int dither_channel_16(unsigned int v,
                                      int          bits,
                                      unsigned int off)
{
  return v - (v >> bits) + off;
}

/* Like screen_copy_bitmap_32, but for a 16bpp (555x/x555/565) screen. Same
 * restriction: result_NOT_SUPPORTED if "src" is paletted with no palette. */
static result_t screen_copy_bitmap_16(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  pixelfmt_any16_t  colbuf[BITMAP_BLIT_CHUNK];
  pixelfmt_any32_t  rgbbuf[BITMAP_BLIT_CHUNK];
  unsigned char     alphabuf[BITMAP_BLIT_CHUNK];
  const colour_t   *srcpal;
  pixelfmt_any16_t *dstrow;
  dither_t          bias;
  int               do_dither;
  int               gbits;
  fastblit_t        fb;
  int               fast;
  int               clipped_width, clipped_height;
  int               yy;

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  /* 5 bits is the coarsest channel of either format. colour_to_pixel
   * truncates, so the bias is lifted to an offset within one step. */
  do_dither = dither_bias_build(&bias, 255 / 31, dither);
  gbits     = (scr->format == pixelfmt_rgb565 ||
               scr->format == pixelfmt_bgr565) ? 6 : 5;

  fast = map == NULL && fastblit_init(&fb, scr, src, do_dither);

  dstrow = scr->base;
  dstrow += draw_box->y0 * scr->rowbytes / (int) sizeof(*dstrow) + draw_box->x0;

  for (yy = 0; yy < clipped_height; yy++)
  {
    const pixelfmt_any32_t *srcrow;
    pixelfmt_any16_t       *dstpx;
    int                     srcy;
    int                     remaining, done;

    srcy      = COPY_SRCY(map, draw_box, y, yy);
    dstpx     = dstrow;
    remaining = clipped_width;
    done      = 0;

    srcrow = fast ? fastblit_src(src, draw_box, x, srcy) : NULL;

    while (remaining > 0)
    {
      int chunk, i;

      chunk = MIN(remaining, BITMAP_BLIT_CHUNK);

      if (fast)
      {
        fastblit_row32(&fb, rgbbuf, srcrow + done, chunk);
        if (!has_alpha)
        {
          /* a blend at full alpha is a copy */
          fastblit_pack(&fb, dstpx, rgbbuf, chunk);
          dstpx     += chunk;
          done      += chunk;
          remaining -= chunk;
          continue;
        }
        fastblit_pack(&fb, colbuf, rgbbuf, chunk);
        fastblit_alpha(alphabuf, srcrow + done, chunk);
      }
      else
      {
        for (i = 0; i < chunk; i++)
        {
          colour_t     c;
          unsigned int r, g, b;
          unsigned int off;
          int          sx;

          sx = COPY_SRCX(map, draw_box, x, done + i);
          c  = src_fetch_rgba(src, srcpal, sx, srcy);
          if (do_dither)
          {
            colour_get_rgb(&c, &r, &g, &b);
            off = (unsigned int) (bias.tab[bias.threshold(sx, srcy)] + 4);
            r   = dither_channel_16(r, 5, off);
            g   = dither_channel_16(g, gbits, gbits == 6 ? off >> 1 : off);
            b   = dither_channel_16(b, 5, off);
            c   = colour_rgba(r, g, b, colour_get_alpha(&c));
          }
          colbuf[i]   = (pixelfmt_any16_t) colour_to_pixel(scr->palette, 0, c, scr->format);
          alphabuf[i] = has_alpha ? colour_get_alpha(&c) : PIXELFMT_OPAQUE;
        }
      }

      scr->span->blendarray(dstpx, dstpx, colbuf, chunk, alphabuf);

      dstpx     += chunk;
      done      += chunk;
      remaining -= chunk;
    }

    dstrow += scr->rowbytes / (int) sizeof(*dstrow);
  }

  return result_OK;
}

/* Blit "src" onto the y8 screen: each source pixel becomes its luma,
 * alpha-blended by the source alpha through the span. A y8 source copies
 * across unchanged. "dither" is ignored: the screen has a full 8-bit
 * channel. Returns result_NOT_SUPPORTED if "src" is paletted and has no
 * palette. */
static result_t screen_copy_bitmap_y8(screen_t         *scr,
                                      int               x,
                                      int               y,
                                      const bitmap_t   *src,
                                      const box_t      *draw_box,
                                      const copy_map_t *map,
                                      int               has_alpha,
                                      screen_dither_t   dither)
{
  unsigned char   greybuf[BITMAP_BLIT_CHUNK];
  unsigned char   alphabuf[BITMAP_BLIT_CHUNK];
  const colour_t *srcpal;
  unsigned char  *dstrow;
  int             clipped_width, clipped_height;
  int             yy;

  NOT_USED(dither);

  clipped_width  = draw_box->x1 - draw_box->x0;
  clipped_height = draw_box->y1 - draw_box->y0;

  srcpal = src_palette_for(src);
  if (srcpal == NULL && !src_is_deep(src))
    return result_NOT_SUPPORTED;

  dstrow = (unsigned char *) scr->base + draw_box->y0 * scr->rowbytes +
           draw_box->x0;

  for (yy = 0; yy < clipped_height; yy++)
  {
    int srcy;
    int remaining, done;

    srcy = COPY_SRCY(map, draw_box, y, yy);

    if (src->format == pixelfmt_y8 && map == NULL)
    {
      memcpy(dstrow,
             (const unsigned char *) src->base + srcy * src->rowbytes +
             draw_box->x0 - x,
             (size_t) clipped_width);
      dstrow += scr->rowbytes;
      continue;
    }

    remaining = clipped_width;
    done      = 0;

    while (remaining > 0)
    {
      int chunk, i;

      chunk = MIN(remaining, BITMAP_BLIT_CHUNK);

      for (i = 0; i < chunk; i++)
      {
        colour_t c;

        c           = src_fetch_rgba(src, srcpal,
                                     COPY_SRCX(map, draw_box, x, done + i),
                                     srcy);
        greybuf[i]  = (unsigned char) colour_get_luma(&c);
        alphabuf[i] = (unsigned char) (has_alpha ? colour_get_alpha(&c)
                                                 : PIXELFMT_OPAQUE);
      }

      scr->span->blendarray(dstrow + done, dstrow + done, greybuf, chunk,
                            alphabuf);

      done      += chunk;
      remaining -= chunk;
    }

    dstrow += scr->rowbytes;
  }

  return result_OK;
}

typedef result_t (*copy_bitmap_fn_t)(screen_t *,
                                     int,
                                     int,
                                     const bitmap_t *,
                                     const box_t *,
                                     const copy_map_t *,
                                     int,
                                     screen_dither_t);

/* Shared body for the screen_copy_bitmap* calls: blit "src" with its
 * top-left at (x, y) into "draw_box", already clipped, through the source
 * coordinate maps "map" (NULL for 1:1). With "dither" set the
 * paletted-screen (p1/p2/p4/p8) and 16bpp paths ordered-dither the source
 * RGB before the nearest-match lookup or truncation; the 32bpp path ignores
 * it (a 32bpp screen has the channel depth not to band). A paletted source
 * (p1/p2/p4/p8, e.g. a PNG saved with a PLTE chunk) is decoded through its
 * own palette a pixel at a time by src_fetch_rgba rather than unpacked to a
 * scratch buffer up front. */
static result_t screen_copy_bitmap_box(screen_t         *scr,
                                       int               x,
                                       int               y,
                                       const bitmap_t   *src,
                                       const box_t      *draw_box,
                                       const copy_map_t *map,
                                       screen_dither_t   dither)
{
  static const copy_bitmap_fn_t copy_bitmap_fns[] =
  {
    screen_copy_bitmap_p1,
    screen_copy_bitmap_p2,
    screen_copy_bitmap_p4,
    screen_copy_bitmap_p8,
    screen_copy_bitmap_16,
    screen_copy_bitmap_32,
  };

  int has_alpha;
  int log2bpp;

  /* A deep source is read into a colour_t by src_fetch_rgba, R and B swapped
   * back for a bgr(x|a)8888 one. A paletted source's tRNS-derived alpha
   * survives into its palette's rgba8888 entries (see bitmap_load_png's
   * plte[i] = colour_rgba(..., a)), so it always carries real per-pixel alpha
   * and must be alpha-tested same as an rgba8888/bgra8888 source would be. */
  has_alpha = (pixelfmt_log2bpp(src->format) < 4 &&
               src->format != pixelfmt_y8) ||
              pixelfmt_has_alpha(src->format);

  if (scr->format == pixelfmt_y8)
    return screen_copy_bitmap_y8(scr, x, y, src, draw_box, map, has_alpha,
                                 dither);

  log2bpp = pixelfmt_log2bpp(scr->format);
  assert(log2bpp >= 0 && log2bpp < NELEMS(copy_bitmap_fns));

  return copy_bitmap_fns[log2bpp](scr, x, y, src, draw_box, map, has_alpha,
                                  dither);
}

/* Blit "src" 1:1 with its top-left at (x, y), clipped to "limit" (NULL for
 * no limit) and the screen's clip. An RLE source goes to its own path,
 * which ignores "dither": an RLE source is pre-quantised UI art. */
static result_t screen_copy_bitmap_i(screen_t       *scr,
                                     int             x,
                                     int             y,
                                     const bitmap_t *src,
                                     const box_t    *limit,
                                     screen_dither_t dither)
{
  box_t clip_box;
  box_t src_box;
  box_t draw_box;

  if (screen_get_clip(scr, &clip_box))
    return result_OK; /* invalid clipped screen: nothing to draw */

  if (limit != NULL && box_intersection(&clip_box, limit, &clip_box))
    return result_OK; /* nothing visible */

  src_box.x0 = x;
  src_box.y0 = y;
  src_box.x1 = x + src->size.w;
  src_box.y1 = y + src->size.h;
  if (box_intersection(&clip_box, &src_box, &draw_box))
    return result_OK; /* nothing visible */

  if (pixelfmt_is_rle(src->format))
    return screen_copy_bitmap_rle(scr, x, y, src, &draw_box);

  return screen_copy_bitmap_box(scr, x, y, src, &draw_box, NULL, dither);
}

result_t screen_copy_bitmap(screen_t *scr, int x, int y, const bitmap_t *src)
{
  return screen_copy_bitmap_i(scr, x, y, src, NULL, screen_DITHER_NEAREST);
}

result_t screen_copy_bitmap_dithered(screen_t       *scr,
                                     int             x,
                                     int             y,
                                     const bitmap_t *src,
                                     screen_dither_t method)
{
  return screen_copy_bitmap_i(scr, x, y, src, NULL, method);
}

/* Mix channel "v" "amount" 256ths of the way to "t". A multiply and a shift:
 * no divide in the per-pixel loop. */
static unsigned int fade_channel(unsigned int v,
                                 unsigned int t,
                                 unsigned int amount)
{
  return (v * (256 - amount) + t * amount) >> 8;
}

/* ponytail: fades a whole-bitmap rgba8888 copy per call, then blits that
 * through the ordinary path -- one allocation per draw and every pixel faded
 * even when clipped; thread a fade through the per-format blitters if this
 * shows in a profile. The copy keeps the source's size so the dither stays
 * phased to the image whatever the clip. */
result_t screen_copy_bitmap_faded(screen_t       *scr,
                                  int             x,
                                  int             y,
                                  const bitmap_t *src,
                                  colour_t        colour,
                                  int             amount)
{
  result_t             rc;
  const alloc_t       *alloc;
  const bitmap_t      *in;
  bitmap_t             raw;
  const colour_t      *srcpal;
  pixelfmt_rgba8888_t *pixels;
  unsigned int         tr, tg, tb;
  pixelfmt_rgba8888_t *out;
  int                  sx, sy;
  colour_t             c;
  unsigned int         r, g, b;
  pixelfmt_t           fmt;
  bitmap_t             faded;

  if (amount <= 0)
    return screen_copy_bitmap(scr, x, y, src);
  if (amount > 256)
    amount = 256;

  if (src->size.w <= 0 || src->size.h <= 0)
    return result_OK;

  alloc = scr->alloc ? scr->alloc : &alloc_default;

  /* an RLE source has no random access: decode a raw copy to read from */
  in = src;
  if (pixelfmt_is_rle(src->format))
  {
    rc = bitmap_clone(alloc, src, &raw);
    if (rc)
      return rc;
    in = &raw;
  }

  srcpal = src_palette_for(in);
  if (!src_is_deep(in) && srcpal == NULL)
  {
    rc = result_NOT_SUPPORTED;
    goto cleanup;
  }

  pixels = alloc->malloc((size_t) in->size.w * in->size.h * sizeof(*pixels));
  if (pixels == NULL)
  {
    rc = result_OOM;
    goto cleanup;
  }

  colour_get_rgb(&colour, &tr, &tg, &tb);

  out = pixels;
  for (sy = 0; sy < in->size.h; sy++)
  {
    for (sx = 0; sx < in->size.w; sx++)
    {
      c = src_fetch_rgba(in, srcpal, sx, sy);
      colour_get_rgb(&c, &r, &g, &b);
      /* alpha kept as stored, so edges still blend against the screen */
      *out++ = PIXELFMT_MAKE_RGBA8888(fade_channel(r, tr, amount),
                                      fade_channel(g, tg, amount),
                                      fade_channel(b, tb, amount),
                                      colour_get_alpha(&c));
    }
  }

  /* a deep source with no alpha stays opaque: its top byte is only padding */
  fmt = (src_is_deep(in) && !pixelfmt_has_alpha(in->format))
      ? pixelfmt_rgbx8888
      : pixelfmt_rgba8888;

  rc = bitmap_init(alloc, &faded, in->size, fmt,
                   in->size.w * (int) sizeof(*pixels), NULL, pixels);
  if (rc == result_OK)
    rc = screen_copy_bitmap_i(scr, x, y, &faded, NULL,
                              screen_DITHER_BLUE_NOISE);

  alloc->free(pixels);

cleanup:
  if (in == &raw)
  {
    alloc->free(raw.base);
    alloc->free(raw.palette);
  }

  return rc;
}

/* Fill "map" with the "n" source coordinates for destination offsets "off"
 * onwards at a scale of "mul" / "div": offset i samples (i * div) / mul. An
 * integer DDA, so the divides happen once, not per pixel. */
static void scale_map(int *map, int n, int off, int mul, int div)
{
  int v, e;
  int q, r;
  int i;

  v = off * div / mul;
  e = off * div % mul;
  q = div / mul;
  r = div % mul;

  for (i = 0; i < n; i++)
  {
    map[i] = v;
    v += q;
    e += r;
    if (e >= mul)
    {
      e -= mul;
      v++;
    }
  }
}

result_t screen_copy_bitmap_scaled(screen_t             *scr,
                                   const box_t          *dst,
                                   const bitmap_t       *src,
                                   const screen_scale_t *scale)
{
  return screen_copy_bitmap_scaled_dithered(scr, dst, src, scale,
                                            screen_DITHER_NEAREST);
}

result_t screen_copy_bitmap_scaled_dithered(screen_t             *scr,
                                            const box_t          *dst,
                                            const bitmap_t       *src,
                                            const screen_scale_t *scale,
                                            screen_dither_t       method)
{
  result_t       rc;
  const alloc_t *alloc;
  box_t          clip_box;
  box_t          img_box;
  box_t          draw_box;
  int            w, h;
  int           *xmap;
  copy_map_t     map;

  if (src->size.w <= 0 || src->size.h <= 0 ||
      scale->xmul <= 0 || scale->ymul <= 0 ||
      scale->xdiv <= 0 || scale->ydiv <= 0)
    return result_BAD_ARG;

  if (box_is_empty(dst))
    return result_OK;

  if (scale->xmul == scale->xdiv && scale->ymul == scale->ydiv)
    return screen_copy_bitmap_i(scr, dst->x0, dst->y0, src, dst, method);

  if (pixelfmt_is_rle(src->format))
    return result_NOT_SUPPORTED;

  if (screen_get_clip(scr, &clip_box))
    return result_OK; /* invalid clipped screen: nothing to draw */

  /* the scaled image, rounded up to whole pixels */
  img_box.x0 = dst->x0;
  img_box.y0 = dst->y0;
  img_box.x1 = dst->x0 + (src->size.w * scale->xmul + scale->xdiv - 1) / scale->xdiv;
  img_box.y1 = dst->y0 + (src->size.h * scale->ymul + scale->ydiv - 1) / scale->ydiv;
  if (box_intersection(&clip_box, dst, &clip_box) ||
      box_intersection(&clip_box, &img_box, &draw_box))
    return result_OK; /* nothing visible */

  w = draw_box.x1 - draw_box.x0;
  h = draw_box.y1 - draw_box.y0;

  alloc = scr->alloc ? scr->alloc : &alloc_default;

  xmap = alloc->malloc((size_t) (w + h) * sizeof(*xmap));
  if (xmap == NULL)
    return result_OOM;

  scale_map(xmap,     w, draw_box.x0 - dst->x0, scale->xmul, scale->xdiv);
  scale_map(xmap + w, h, draw_box.y0 - dst->y0, scale->ymul, scale->ydiv);

  map.x = xmap;
  map.y = xmap + w;

  rc = screen_copy_bitmap_box(scr, dst->x0, dst->y0, src, &draw_box, &map,
                              method);

  alloc->free(xmap);

  return rc;
}

/* ----------------------------------------------------------------------- */

/* Build the box covering the whole screen, ignoring the current clip
 * rectangle. Unlike the clip rectangle this is invariant across redraws, so
 * clipping a line's endpoints against it yields the same result every time.
 */
static void screen_get_bounds(const screen_t *scr, box_t *bounds)
{
  bounds->x0 = 0;
  bounds->y0 = 0;
  bounds->x1 = scr->size.w;
  bounds->y1 = scr->size.h;
}

void screen_draw_line(screen_t *scr,
                      int       x0,
                      int       y0,
                      int       x1,
                      int       y1,
                      colour_t  colour)
{
  box_t clip_box;
  box_t bounds;
  int   rx0, ry0, rx1, ry1;
  int   dx, dy;
  int   adx, ady;
  int   sx, sy;
  int   error, e2;

  if (screen_get_clip(scr, &clip_box))
    return; /* invalid clipped screen */

  /* Reject only: the clipped-back endpoints are discarded, since feeding
   * them into the stepping maths below would make the pixels chosen depend
   * on which clip rectangle we happened to be called with. The test is made
   * against the clip grown by a pixel: line_clip rounds, and a line grazing
   * a corner can be rejected though a stepped pixel lands inside, leaving a
   * gap when the line is redrawn piecewise. screen_set_pixel clips exactly. */
  box_grow(&clip_box, 1);
  rx0 = x0;
  ry0 = y0;
  rx1 = x1;
  ry1 = y1;
  if (line_clip(&clip_box, &rx0, &ry0, &rx1, &ry1) == 0)
    return;

  /* Bound the number of steps taken. Safe to feed into the stepping maths
   * as the screen bounds never vary between calls. Cannot reject: the clip
   * box is always a subset of the screen bounds and it just accepted. */
  screen_get_bounds(scr, &bounds);
  (void) line_clip(&bounds, &x0, &y0, &x1, &y1);

  dx  = x1 - x0;
  adx = abs(dx);
  sx  = SGN(dx);

  dy  = y1 - y0;
  ady = -abs(dy);
  sy  = SGN(dy);

  error = adx + ady;

  for (;;)
  {
    screen_set_pixel(scr, x0, y0, colour);

    if (x0 == x1 && y0 == y1)
      break;

    e2 = 2 * error;
    if (e2 >= ady)
    {
      if (x0 == x1) { break; }
      error += ady;
      x0 += sx;
    }
    if (e2 <= adx)
    {
      if (y0 == y1) { break; }
      error += adx;
      y0 += sy;
    }
  }
}

void screen_draw_lines(screen_t      *scr,
                       const point_t *points,
                       int            npoints,
                       colour_t       colour)
{
  int i;

  if (points == NULL || npoints < 2)
    return;

  /* ponytail: per-segment call; joint pixels double-plot, fine for solid fill */
  for (i = 1; i < npoints; i++)
    screen_draw_line(scr,
                     points[i - 1].x, points[i - 1].y,
                     points[i].x,     points[i].y,
                     colour);
}

void screen_draw_rect(screen_t *scr,
                      int       x,
                      int       y,
                      size2d_t  size,
                      colour_t  colour)
{
  int     x1, y1;
  point_t p[5];

  if (size.w <= 1 || size.h <= 1)
  {
    screen_fill_rect(scr, x, y, size, colour);
    return;
  }

  x1 = x + size.w - 1;
  y1 = y + size.h - 1;

  p[0].x = x;  p[0].y = y;
  p[1].x = x1; p[1].y = y;
  p[2].x = x1; p[2].y = y1;
  p[3].x = x;  p[3].y = y1;
  p[4].x = x;  p[4].y = y;

  screen_draw_lines(scr, p, 5, colour);
}

void screen_draw_bevel_edge(screen_t    *scr,
                            const box_t *box,
                            colour_t     a,
                            colour_t     b)
{
  int x0, y0, x1, y1;
  int w, h;
  
  x0 = box->x0;
  y0 = box->y0;
  x1 = box->x1;
  y1 = box->y1;
  w  = x1 - x0;
  h  = y1 - y0;
  
  /* For a 5x5 box draw like so using colours A and B:
   *
   * AAAAB
   * AAABB
   * AA BB
   * AABBB
   * ABBBB
   *
   * Using rects for the bulk of the filling, then single pixel fixups in the
   * following order:
   *
   * 00037
   * 00044
   * 11 44
   * 11555
   * 26555
   */
  
  screen_fill_rect(scr, x0, y0,     SIZE2D(w - 2, 2), a);
  screen_fill_rect(scr, x0, y0 + 2, SIZE2D(2, h - 3), a);
  screen_set_pixel(scr, x0, y1 - 1, a);
  screen_set_pixel(scr, x1 - 2, y0, a);

  screen_fill_rect(scr, x1 - 2, y0 + 1, SIZE2D(2, h - 1), b);
  screen_fill_rect(scr, x0 + 2, y1 - 2, SIZE2D(w - 2, 2), b);
  screen_set_pixel(scr, x0 + 1, y1 - 1, b);
  screen_set_pixel(scr, x1 - 1, y0, b);
}

void screen_draw_dashed_line(screen_t *scr,
                             int       x0,
                             int       y0,
                             int       x1,
                             int       y1,
                             int       on,
                             int       off,
                             colour_t  colour)
{
  box_t clip_box;
  box_t bounds;
  int   rx0, ry0, rx1, ry1;
  int   ox0, oy0;
  int   dx, dy;
  int   adx, ady;
  int   sx, sy;
  int   error, e2;
  int   period;
  int   phase;
  int   skipped;

  if (on <= 0)
    return;
  off    = MAX(off, 0);
  period = on + off;

  if (screen_get_clip(scr, &clip_box))
    return; /* invalid clipped screen */

  /* reject only, against the grown clip: see screen_draw_line() */
  box_grow(&clip_box, 1);
  rx0 = x0;
  ry0 = y0;
  rx1 = x1;
  ry1 = y1;
  if (line_clip(&clip_box, &rx0, &ry0, &rx1, &ry1) == 0)
    return;

  ox0 = x0;
  oy0 = y0;

  screen_get_bounds(scr, &bounds);
  (void) line_clip(&bounds, &x0, &y0, &x1, &y1);

  /* line_clip may have moved the start point inward: keep the dash
   * pattern anchored to the original, unclipped start so it doesn't
   * shift as the line scrolls on/off screen. */
  skipped = MAX(abs(x0 - ox0), abs(y0 - oy0));

  dx  = x1 - x0;
  adx = abs(dx);
  sx  = SGN(dx);

  dy  = y1 - y0;
  ady = -abs(dy);
  sy  = SGN(dy);

  error = adx + ady;
  phase = skipped % period;

  for (;;)
  {
    if (phase < on)
      screen_set_pixel(scr, x0, y0, colour);
    if (++phase >= period)
      phase = 0;

    if (x0 == x1 && y0 == y1)
      break;

    e2 = 2 * error;
    if (e2 >= ady)
    {
      if (x0 == x1) { break; }
      error += ady;
      x0 += sx;
    }
    if (e2 <= adx)
    {
      if (y0 == y1) { break; }
      error += adx;
      y0 += sy;
    }
  }
}

void screen_draw_line_wu_fix8(screen_t *scr,
                              fix8_t    x0_f8,
                              fix8_t    y0_f8,
                              fix8_t    x1_f8,
                              fix8_t    y1_f8,
                              colour_t  colour)
{
  box_t   clip_box_f8;
  box_t   bounds_f8;
  fix8_t  rx0_f8, ry0_f8, rx1_f8, ry1_f8;
  fix8_t  dx_f8, dy_f8;
  int     steep_b; /* a bool */
  fix16_t grad_f16;
  int     xend_i;
  fix8_t  yend_f8;
  fix8_t  xgap_f8;
  int     ix0_i, iy0_i;
  int     alpha1_i, alpha2_i;
  fix8_t  yf_f8;
  int     ix1_i, iy1_i;
  int     x_i, y_i;

  if (screen_get_clip(scr, &clip_box_f8))
    return; /* invalid clipped screen */

  /* scale up screen clip box to match the coordinate type, grown by the two
   * pixels an antialiased step can reach */
  box_grow(&clip_box_f8, 2);
  box_scalelog2(&clip_box_f8, FIX8_SHIFT);

  /* Reject only: see screen_draw_line() for why the clipped-back endpoints
   * are discarded rather than used and the clip grown. */
  rx0_f8 = x0_f8;
  ry0_f8 = y0_f8;
  rx1_f8 = x1_f8;
  ry1_f8 = y1_f8;
  if (line_clip(&clip_box_f8, &rx0_f8, &ry0_f8, &rx1_f8, &ry1_f8) == 0)
    return;

  /* Bound the number of steps taken, using the invariant screen bounds. */
  screen_get_bounds(scr, &bounds_f8);
  box_scalelog2(&bounds_f8, FIX8_SHIFT);
  (void) line_clip(&bounds_f8, &x0_f8, &y0_f8, &x1_f8, &y1_f8);

  dx_f8 = x1_f8 - x0_f8;
  dy_f8 = y1_f8 - y0_f8;

  steep_b = abs(dy_f8) > abs(dx_f8);
  if (steep_b)
  {
    SWAP(x0_f8, y0_f8);
    SWAP(x1_f8, y1_f8);
    SWAP(dx_f8, dy_f8);
  }

  if (x0_f8 > x1_f8)
  {
    SWAP(x0_f8, x1_f8);
    SWAP(y0_f8, y1_f8);
  }

  /* 64-bit intermediates: FIX16_ONE * dy_f8 and grad_f16 * dx overflow int. */
  grad_f16 = (dx_f8 == 0) ? FIX16_ONE : (fix16_t) ((long long) FIX16_ONE * dy_f8 / dx_f8);

  /* start point */

  xend_i   = FIX8_ROUND_TO_INT(x0_f8);
  yend_f8  = y0_f8 + (fix8_t) ((long long) grad_f16 * (INT_TO_FIX8(xend_i) - x0_f8) / FIX16_ONE);
  xgap_f8  = INT_TO_FIX8(xend_i) + FIX8_ONE / 2 - x0_f8;
  assert(xgap_f8 >= 0 && xgap_f8 <= FIX8_ONE);
  ix0_i    = xend_i;
  iy0_i    = FIX8_FLOOR_TO_INT(yend_f8);
  /* iy0_i may be negative; use multiply not INT_TO_FIX8's left shift. */
  alpha1_i = (255 *  (iy0_i * FIX8_ONE + FIX8_ONE - yend_f8) * xgap_f8 / FIX8_ONE) / FIX8_ONE;
  alpha2_i = (255 * -(iy0_i * FIX8_ONE            - yend_f8) * xgap_f8 / FIX8_ONE) / FIX8_ONE;
  if (steep_b)
  {
    screen_blend_pixel(scr, iy0_i,     ix0_i, colour, alpha1_i);
    screen_blend_pixel(scr, iy0_i + 1, ix0_i, colour, alpha2_i);
  }
  else
  {
    screen_blend_pixel(scr, ix0_i, iy0_i,     colour, alpha1_i);
    screen_blend_pixel(scr, ix0_i, iy0_i + 1, colour, alpha2_i);
  }

  /* yend_f8 may be negative; form the fix16 sum by multiply (left-shifting a
   * negative is UB) then arithmetic-shift back down. */
  yf_f8 = (yend_f8 * (FIX16_ONE / FIX8_ONE) + grad_f16) >> (FIX16_SHIFT - FIX8_SHIFT);

  /* end point */

  xend_i   = FIX8_ROUND_TO_INT(x1_f8);
  yend_f8  = y1_f8 + (fix8_t) ((long long) grad_f16 * (INT_TO_FIX8(xend_i) - x1_f8) / FIX16_ONE);
  xgap_f8  = x1_f8 + FIX8_ONE / 2 - INT_TO_FIX8(xend_i);
  assert(xgap_f8 >= 0 && xgap_f8 < FIX8_ONE);
  ix1_i    = xend_i;
  iy1_i    = FIX8_FLOOR_TO_INT(yend_f8);
  alpha1_i = (255 *  (iy1_i * FIX8_ONE + FIX8_ONE - yend_f8) * xgap_f8 / FIX8_ONE) / FIX8_ONE;
  alpha2_i = (255 * -(iy1_i * FIX8_ONE            - yend_f8) * xgap_f8 / FIX8_ONE) / FIX8_ONE;
  if (steep_b)
  {
    screen_blend_pixel(scr, iy1_i,     ix1_i, colour, alpha1_i);
    screen_blend_pixel(scr, iy1_i + 1, ix1_i, colour, alpha2_i);
  }
  else
  {
    screen_blend_pixel(scr, ix1_i, iy1_i,     colour, alpha1_i);
    screen_blend_pixel(scr, ix1_i, iy1_i + 1, colour, alpha2_i);
  }

  /* mid points */

  for (x_i = ix0_i + 1; x_i < ix1_i; x_i++)
  {
    y_i      = FIX8_FLOOR_TO_INT(yf_f8);
    alpha1_i = (255 *  (y_i * FIX8_ONE + FIX8_ONE - yf_f8)) / FIX8_ONE;
    alpha2_i = (255 * -(y_i * FIX8_ONE            - yf_f8)) / FIX8_ONE;
    if (steep_b)
    {
      screen_blend_pixel(scr, y_i,     x_i, colour, alpha1_i);
      screen_blend_pixel(scr, y_i + 1, x_i, colour, alpha2_i);
    }
    else
    {
      screen_blend_pixel(scr, x_i, y_i,     colour, alpha1_i);
      screen_blend_pixel(scr, x_i, y_i + 1, colour, alpha2_i);
    }
    yf_f8 = (yf_f8 * (FIX16_ONE / FIX8_ONE) + grad_f16) >> (FIX16_SHIFT - FIX8_SHIFT);
  }
}

/* This is a replacement for C99's lroundf(). */
static int my_lroundf(float x)
{
  return (int)(x + (x >= 0 ? 0.5f : -0.5f));
}

void screen_draw_line_wu_float(screen_t *scr,
                               float     fx0,
                               float     fy0,
                               float     fx1,
                               float     fy1,
                               colour_t  colour)
{
  box_t clip_box;
  box_t bounds;
  int   x0, y0, x1, y1;
  float dx, dy;
  int   steep; /* bool */
  float grad;
  int   xend;
  float yend;
  float xgap;
  int   ix0, iy0;
  int   alpha1, alpha2;
  float yf;
  int   ix1, iy1;
  int   xlo, xhi;
  int   xstart, xstop;
  int   x, y;

  if (screen_get_clip(scr, &clip_box))
    return; /* invalid clipped screen */

  /* This discards the fractional part of the coordinates so for now just use it
   * to discard lines. screen_set_pixel() will be doing clipping too later.
   * Grown by the two pixels an antialiased step can reach: see
   * screen_draw_line(). */
  box_grow(&clip_box, 2);
  x0 = fx0;
  y0 = fy0;
  x1 = fx1;
  y1 = fy1;
  if (line_clip(&clip_box, &x0, &y0, &x1, &y1) == 0)
    return;

  screen_get_bounds(scr, &bounds);

  dx = fx1 - fx0;
  dy = fy1 - fy0;

  steep = fabsf(dy) > fabsf(dx);
  if (steep)
  {
    SWAP(fx0, fy0);
    SWAP(fx1, fy1);
    SWAP(dx, dy);
  }

  if (fx0 > fx1)
  {
    SWAP(fx0, fx1);
    SWAP(fy0, fy1);
  }

  grad = (dx == 0.0f) ? 1.0f : dy / dx;

  /* start point */

  xend   = (int) my_lroundf(fx0);
  yend   = fy0 + grad * (xend - fx0);
  xgap   = xend + 0.5f - fx0;
  assert(xgap >= 0.0f && xgap <= 1.0f);
  ix0    = xend;
  iy0    = floorf(yend);
  alpha1 = 255.0f *  (iy0 + 1.0f - yend) * xgap;
  alpha2 = 255.0f * -(iy0        - yend) * xgap;
  if (steep)
  {
    screen_blend_pixel(scr, iy0,     ix0, colour, alpha1);
    screen_blend_pixel(scr, iy0 + 1, ix0, colour, alpha2);
  }
  else
  {
    screen_blend_pixel(scr, ix0, iy0,     colour, alpha1);
    screen_blend_pixel(scr, ix0, iy0 + 1, colour, alpha2);
  }

  yf = yend + grad;

  /* end point */

  xend   = (int) my_lroundf(fx1);
  yend   = fy1 + grad * (xend - fx1);
  xgap   = fx1 + 0.5f - xend;
  assert(xgap >= 0.0f && xgap < 1.0f);
  ix1    = xend;
  iy1    = floorf(yend);
  alpha1 = 255.0f *  (iy1 + 1.0f - yend) * xgap;
  alpha2 = 255.0f * -(iy1        - yend) * xgap;
  if (steep)
  {
    screen_blend_pixel(scr, iy1,     ix1, colour, alpha1);
    screen_blend_pixel(scr, iy1 + 1, ix1, colour, alpha2);
  }
  else
  {
    screen_blend_pixel(scr, ix1, iy1,     colour, alpha1);
    screen_blend_pixel(scr, ix1, iy1 + 1, colour, alpha2);
  }

  /* mid points */

  /* Bound the loop to the screen. Skipped steps are fast-forwarded through
   * the gradient in closed form, so the pixels drawn stay a function of the
   * true endpoints alone: the screen bounds, unlike the clip box, are the
   * same on every call. */
  xlo    = steep ? bounds.y0 : bounds.x0;
  xhi    = steep ? bounds.y1 : bounds.x1;
  xstart = MAX(ix0 + 1, xlo - 1);
  xstop  = MIN(ix1, xhi + 1);

  yf += grad * (float) (xstart - (ix0 + 1));

  for (x = xstart; x < xstop; x++)
  {
    y      = floorf(yf);
    alpha1 = 255.0f *  (y + 1.0f - yf);
    alpha2 = 255.0f * -(y        - yf);
    if (steep)
    {
      screen_blend_pixel(scr, y,     x, colour, alpha1);
      screen_blend_pixel(scr, y + 1, x, colour, alpha2);
    }
    else
    {
      screen_blend_pixel(scr, x, y,     colour, alpha1);
      screen_blend_pixel(scr, x, y + 1, colour, alpha2);
    }
    yf += grad;
  }
}

