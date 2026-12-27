/* framebuf/bmfont/bmfont.c */

/* TODOS / IDEAS
 *
 * (1) Instead of relying on hard-coded pixel values for the font input format
 *     we could use the palette to determine the correct values.
 * (2) Support for sidebearings
 * (3) Support for kerning
 * (4) Could try to make the character plotters word-oriented rather than byte.
 */

#include <assert.h>
#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <png.h>

#include "base/debug.h"
#include "base/utils.h"
#include "framebuf/colour.h"
#include "framebuf/bmfont.h"
#include "text/utf8.h"
#include "utils/array.h"
#include "utils/bytesex.h"

#include "../bitmap/png-alloc.h"

/* -------------------------------------------------------------------------- */

/* Configuration */

/* Input font PNGs must have 32 characters per row */
#define CHARS_PER_ROW   (32)

/* Input advance widths are encoded 1px short of the true glyph advance; the
 * missing pixel is letter spacing, added back in at use, not storage. */
#define LETTER_SPACING  (1)

/* -------------------------------------------------------------------------- */

/* Pixel values */
#define PIXEL_BG_IDX    (0) /* background */
#define PIXEL_FG_IDX    (1) /* font */
#define PIXEL_WIDTH_IDX (2) /* advance widths */
#define PIXEL_GRID_IDX  (3) /* grid: left sidebearing (cosmetic), baseline and
                             * cell-bottom rows (read back for ascent/descent) */

/* -------------------------------------------------------------------------- */

/* Highest codepoint a cmap may reference */
#define CMAP_MAX_CODEPOINT (0x10FFFF)

/* Longest .map line accepted, including the newline */
#define CMAP_MAX_LINE      (256)

/* -------------------------------------------------------------------------- */

/** A cmap group: a run of consecutive codepoints mapped to consecutive
 *  glyphs, as in TrueType cmap format 12. */
typedef struct bmfont_cmap_group
{
  unsigned long first, last; /* inclusive codepoint range */
  int           glyph;       /* glyph ID of 'first' */
}
bmfont_cmap_group_t;

struct bmfont
{
  const alloc_t  *alloc; /* for every block below, and the font itself */
  png_uint_32     gridwidth, gridheight; /* pixels */
  png_uint_32     charwidth, charheight; /* em size in pixels */
  int             ascent;  /* baseline offset from the top of a glyph cell */
  int             descent; /* offset from the baseline to the cell bottom */
  int             totalchars; /* cells; a box glyph follows the last */
  int             notdef;     /* glyph for unmapped codepoints: U+FFFD's, or
                               * the box */

  void           *glyphs;
  int             glyphrowbytes;

  bmfont_width_t *adw; /* an array of length totalchars + 1 */
  int             adw_used;
  int             adw_allocated;
  bmfont_width_t  maxadw; /* widest advance width, for monospaced mode */

  bmfont_cmap_group_t *cmap; /* sorted by codepoint, non-overlapping */
  int                  cmap_used;
  int                  cmap_allocated;
  int                  ascii[128]; /* the cmap's answer for each ASCII
                                    * codepoint, saving a bsearch per glyph
                                    * on the common case */
  int                  implicit_cmap; /* no .map sidecar: the cmap runs from
                                       * U+0020 to the last glyph with an
                                       * advance width */

  bmfont_flags_t  flags;

  bmfont_t       *fallback; /* borrowed; supplies glyphs this font lacks, or
                             * NULL */
};

/* -------------------------------------------------------------------------- */

/** The advance width to use for glyph \p gid, honouring the monospace flag
 *  and any caller-supplied extra letter/word spacing. Includes the
 *  LETTER_SPACING pixel not stored in the font. */
static bmfont_width_t bmfont_advance_for(const bmfont_t         *bmfont,
                                         int                     gid,
                                         unsigned long           codepoint,
                                         const bmfont_spacing_t *spacing)
{
  bmfont_width_t adw;

  adw = (bmfont->flags & bmfont_FLAG_MONOSPACE) ? bmfont->maxadw :
                                                  bmfont->adw[gid];
  adw += LETTER_SPACING;

  if (spacing)
  {
    adw += spacing->letter_spacing;
    if (codepoint == 0x20)
      adw += spacing->word_spacing;
  }

  return adw;
}

/* -------------------------------------------------------------------------- */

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

/** Builds a table that yields the count of 2bpp pixels of value `idx`. */
static void build_adw_tab(unsigned char tab[256], int idx)
{
  int i;

  for (i = 0; i < 256; i++)
    tab[i] = (((i >> 0) & 3) == idx) +
             (((i >> 2) & 3) == idx) +
             (((i >> 4) & 3) == idx) +
             (((i >> 6) & 3) == idx);
}

/** Counts advance widths. */
static int count_adw(unsigned char tab[256], uint64_t adw_px)
{
  return tab[(adw_px >>  0) & 0xFF] +
         tab[(adw_px >>  8) & 0xFF] +
         tab[(adw_px >> 16) & 0xFF] +
         tab[(adw_px >> 24) & 0xFF] +
         tab[(adw_px >> 32) & 0xFF] +
         tab[(adw_px >> 40) & 0xFF] +
         tab[(adw_px >> 48) & 0xFF] +
         tab[(adw_px >> 56) & 0xFF];
}

/* -------------------------------------------------------------------------- */

/** True if row \p y of the 2bpp image holds at least one pixel of \p value.
 *  Pixels are packed four to a byte, most significant pair first. */
static int row_has_pixel(const unsigned char *pixels,
                         size_t               rowbytes,
                         png_uint_32          y,
                         png_uint_32          width,
                         int                  value)
{
  const unsigned char *row = pixels + rowbytes * y;
  png_uint_32          x;

  for (x = 0; x < width; x++)
  {
    int px = (row[x >> 2] >> (6 - 2 * (x & 3))) & 3;
    if (px == value)
      return 1;
  }

  return 0;
}

/**
 * Detect the grid cell height from the decoded pixels.
 *
 * The only unknown in the format is the cell height: 32 cells per row, each
 * an advance-width strip row on top of the glyph rows. A strip row carries
 * PIXEL_WIDTH_IDX pixels and no glyph ink (PIXEL_FG_IDX); the glyph rows
 * carry no PIXEL_WIDTH_IDX. A candidate height is correct iff it divides the
 * image and every row it implies matches its role. Returns 0 if nothing
 * fits.
 */
static int detect_gridheight(const unsigned char *pixels,
                             size_t               rowbytes,
                             png_uint_32          width,
                             png_uint_32          height)
{
  int gridwidth = (int) (width / CHARS_PER_ROW);
  int gh;

  /* a cell is at least two rows (one strip, one glyph) and no taller than
   * a generous multiple of its width */
  for (gh = 2; gh <= gridwidth * 3 && (png_uint_32) gh <= height; gh++)
  {
    png_uint_32 y;
    int         ok = 1;

    if ((height % (png_uint_32) gh) != 0)
      continue;

    for (y = 0; y < height && ok; y++)
    {
      int has_adw = row_has_pixel(pixels, rowbytes, y, width, PIXEL_WIDTH_IDX);
      int has_ink = row_has_pixel(pixels, rowbytes, y, width, PIXEL_FG_IDX);

      if ((y % (png_uint_32) gh) == 0)
        ok = has_adw && !has_ink; /* strip row */
      else
        ok = !has_adw;            /* glyph row */
    }

    if (ok)
      return gh;
  }

  return 0;
}

/** The 2bpp pixel at (\p x, \p y). Pixels are packed four to a byte, most
 *  significant pair first. */
static int pixel_at(const unsigned char *pixels,
                    size_t               rowbytes,
                    png_uint_32          x,
                    png_uint_32          y)
{
  return (pixels[rowbytes * y + (x >> 2)] >> (6 - 2 * (x & 3))) & 3;
}

/** True if row \p y of the cell starting at column \p x0 is full-width
 *  PIXEL_GRID_IDX. */
static int row_is_grid(const unsigned char *pixels,
                       size_t               rowbytes,
                       png_uint_32          x0,
                       png_uint_32          gridwidth,
                       png_uint_32          y)
{
  png_uint_32 x;

  for (x = x0; x < x0 + gridwidth; x++)
    if (pixel_at(pixels, rowbytes, x, y) != PIXEL_GRID_IDX)
      return 0;

  return 1;
}

/** True if the cell with top-left (\p x0, \p y0) holds any glyph ink. */
static int cell_has_ink(const unsigned char *pixels,
                        size_t               rowbytes,
                        png_uint_32          x0,
                        png_uint_32          y0,
                        png_uint_32          gridwidth,
                        png_uint_32          gridheight)
{
  png_uint_32 x;
  png_uint_32 y;

  for (y = y0; y < y0 + gridheight; y++)
    for (x = x0; x < x0 + gridwidth; x++)
      if (pixel_at(pixels, rowbytes, x, y) == PIXEL_FG_IDX)
        return 1;

  return 0;
}

/**
 * Find the baseline and descent within a glyph cell.
 *
 * The first cell without ink -- normally the space glyph, but whatever the
 * cmap maps there -- carries grid rows drawn by ttf2bmfont.py as full-width
 * rows of PIXEL_GRID_IDX pixels across the cell, one at the baseline and one
 * at the cell bottom, which are then unambiguous. The first such row within
 * the cell body is the baseline (*ascent is its offset from the top of the
 * cell); the next one found at or below it is the cell bottom (*descent is
 * its offset from the baseline). Returns 0 if every cell has ink or no
 * baseline row is found, e.g. a font predating this convention -- the caller
 * falls back to treating the whole cell body as ascent, with no descender.
 */
static int detect_baseline_metrics(const unsigned char *pixels,
                                   size_t               rowbytes,
                                   png_uint_32          imgwidth,
                                   png_uint_32          imgheight,
                                   png_uint_32          gridwidth,
                                   png_uint_32          gridheight,
                                   int                 *ascent,
                                   int                 *descent)
{
  png_uint_32 x0;
  png_uint_32 y0;
  png_uint_32 y;
  int         baseline_y;

  for (y0 = 0; y0 < imgheight; y0 += gridheight)
    for (x0 = 0; x0 + gridwidth <= imgwidth; x0 += gridwidth)
      if (!cell_has_ink(pixels, rowbytes, x0, y0, gridwidth, gridheight))
        goto found;

  return 0;


found:
  baseline_y = -1;
  for (y = 1; y < gridheight; y++) /* row 0 is the advance-width strip */
  {
    if (!row_is_grid(pixels, rowbytes, x0, gridwidth, y0 + y))
      continue;

    if (baseline_y < 0)
    {
      baseline_y = (int) y;
      continue;
    }

    *ascent  = baseline_y - 1; /* -1: ascent excludes the strip row */
    *descent = (int) y - baseline_y;
    return 1;
  }

  return 0;
}

/** Verify the font format and build the advance width table. */
static result_t extract_advance_widths(bmfont_t   *bmfont,
                                       void       *voidpixels,
                                       png_uint_32 imgwidth,
                                       png_uint_32 imgheight,
                                       size_t      rowbytes)
{
  result_t      rc = result_OK;
  unsigned char adwtab[256];
  unsigned int *pixels;
  unsigned int *pixels_end;
  int           bitsperchar;
  uint64_t      mask;
  png_uint_32   y;
  int           i;

  assert(bmfont);
  assert(voidpixels);
  assert(imgwidth  > 0);
  assert(imgheight > 0);
  assert(rowbytes  > 0);

  build_adw_tab(adwtab, PIXEL_WIDTH_IDX);

  pixels      = (unsigned int *) voidpixels;
  pixels_end  = pixels + (rowbytes * imgheight) / sizeof(*pixels);
  bitsperchar = bmfont->charwidth * 2; /* 2 because 2bpp */
  mask        = 0xFFFFFFFFFFFFFFFFull << (64 - bitsperchar);

  assert(bitsperchar <= 64);

  for (y = 0; y < imgheight; y += bmfont->gridheight)
  {
    uint64_t    currbits;
    int         ncurrbits;
    uint64_t    nextbits;
    int         nnextbits;
    png_uint_32 x;
    uint64_t    adw_px;

    /* maintain two words, a current and a pending so we've always got enough
     * bits ready */
    if (pixels >= pixels_end)
      return result_PARSE_ERROR; /* malformed grid: row starts past the buffer */
    currbits  = (uint64_t) rev_l(*pixels++) << 32;
    ncurrbits = 32; /* bits available in currbits */
    nextbits  = 0;
    nnextbits = 0;  /* bits available in nextbits */

    for (x = 0; x < imgwidth; x += bmfont->charwidth)
    {
      while (ncurrbits < bitsperchar)
      {
        int bitsused;

        if (nnextbits == 0) /* refill if needed */
        {
          if (pixels >= pixels_end)
            return result_PARSE_ERROR; /* malformed grid: row overruns the buffer */
          nextbits  = (uint64_t) rev_l(*pixels++) << 32;
          nnextbits = 32;
        }

        /* shuffle new bits into place */
        currbits |= nextbits >> ncurrbits;
        if ((bitsused = MIN(nnextbits, 64 - ncurrbits)) < 32)
          nextbits <<= bitsused; /* discard used bits */
        nnextbits -= bitsused;
        ncurrbits += bitsused;
      }
      assert(ncurrbits >= bitsperchar);

      adw_px = currbits & mask; /* extract high bits */
      currbits = (bitsperchar == 64) ? 0 : currbits << bitsperchar; /* discard used bits */
      ncurrbits -= bitsperchar;

      if (array_grow_alloc(bmfont->alloc,
                           (void **) &bmfont->adw,
                           sizeof(*bmfont->adw),
                           bmfont->adw_used,
                           (int *) &bmfont->adw_allocated,
                           1,
                           8))
        goto oom;

      bmfont->adw[bmfont->adw_used++] = count_adw(adwtab, adw_px);
    }

    pixels += ((bmfont->gridheight - 1) * rowbytes) / sizeof(*pixels);

    /* a malformed grid can walk pixels outside the decoded image; refuse it
     * rather than read past the buffer on the next row */
    if (pixels < (unsigned int *) voidpixels ||
        pixels > (unsigned int *) voidpixels + (rowbytes * imgheight / 4))
      return result_PARSE_ERROR;
  }

  bmfont->maxadw = 0;
  for (i = 0; i < bmfont->adw_used; i++)
    if (bmfont->adw[i] > bmfont->maxadw)
      bmfont->maxadw = bmfont->adw[i];

  return rc;


oom:
  rc = result_OOM;
  return rc;
}

/** Builds a table that packs a byte of 2bpp pixels to a nibble of 1bpp. */
static void build_repack_tab(unsigned char tab[256], int idx)
{
  int i;

  for (i = 0; i < 256; i++)
    tab[i] = ((((i >> 0) & 3) == idx) << 0) |
             ((((i >> 2) & 3) == idx) << 1) |
             ((((i >> 4) & 3) == idx) << 2) |
             ((((i >> 6) & 3) == idx) << 3);
}

static result_t extract_glyphs(bmfont_t   *bmfont,
                               void       *voidpixels,
                               png_uint_32 imgwidth,
                               png_uint_32 imgheight,
                               size_t      rowbytes)
{
  result_t       rc = result_OK;
  unsigned char  repacktab[256];
  size_t         glyphbytes;
  unsigned char *glyphs;
  unsigned int  *pixels;
  int            bitsperchar;
  int            shift;
  uint64_t       mask;
  int            sizeofchar;
  int            sizeofrow;
  png_uint_32    y;

  NOT_USED(rowbytes);

  assert(bmfont);
  assert(voidpixels);
  assert(imgwidth > 0);
  assert(imgheight > 0);
  assert(rowbytes > 0);

  build_repack_tab(repacktab, PIXEL_FG_IDX);

  glyphbytes = bmfont->glyphrowbytes * bmfont->charheight *
               (bmfont->totalchars + 1); /* +1 for the box */
  glyphs = bmfont->alloc->malloc(glyphbytes);
  if (glyphs == NULL)
    goto oom;

  bmfont->glyphs = glyphs;

  pixels      = (unsigned int *) voidpixels;
  bitsperchar = bmfont->charwidth * 2; /* 2 because 2bpp */
  shift       = 64 - bitsperchar;
  mask        = 0xFFFFFFFFFFFFFFFFull << shift;

  assert(bitsperchar <= 64);

  sizeofchar  = bmfont->glyphrowbytes * bmfont->charheight;
  sizeofrow   = CHARS_PER_ROW * sizeofchar;

  for (y = 0; y < imgheight; y++)
  {
    uint64_t    currbits;
    int         ncurrbits;
    uint64_t    nextbits;
    int         nnextbits;
    int         rowoffset;
    int         lineoffset;
    png_uint_32 x;
    uint64_t    glyph_px;

    /* skip those rows that contain advance widths */
    if ((y % bmfont->gridheight) == 0)
    {
      pixels += imgwidth / (32 / 2);
      continue;
    }

    /* maintain two words, a current and a pending so we've always got enough
     * bits ready */
    currbits  = (uint64_t) rev_l(*pixels++) << 32;
    ncurrbits = 32; /* bits available in currbits */
    nextbits  = 0;
    nnextbits = 0;  /* bits available in nextbits */

    rowoffset  = (y / bmfont->gridheight) * sizeofrow;
    lineoffset = ((y % bmfont->gridheight) - 1) * bmfont->glyphrowbytes;

    for (x = 0; x < imgwidth; x += bmfont->charwidth)
    {
      unsigned int monopixels;
      int          charoffset;
      int          offset;

      while (ncurrbits < bitsperchar)
      {
        int bitsused;

        if (nnextbits == 0) /* refill if needed */
        {
          nextbits  = (uint64_t) rev_l(*pixels++) << 32; // TODO: Check for end of buffer
          nnextbits = 32;
        }

        /* shuffle new bits into place */
        currbits |= nextbits >> ncurrbits;
        if ((bitsused = MIN(nnextbits, 64 - ncurrbits)) < 32)
          nextbits <<= bitsused; /* discard used bits */
        nnextbits -= bitsused;
        ncurrbits += bitsused;
      }
      assert(ncurrbits >= bitsperchar);

      glyph_px = (currbits & mask) >> shift; /* extract high bits */
      currbits = (bitsperchar == 64) ? 0 : currbits << bitsperchar; /* discard used bits */
      ncurrbits -= bitsperchar;

      /* glyph_px now has up to 32 2bpp pixels */
      /* now extract any (PIXEL_FG_IDX) pixels and repack them as monochrome */

      /* The following does the equivalent of:
       *   for (int i = 0; i < 32; i++)
       *     if (((px_out >> (i * 2)) & 3) == PIXEL_FG_IDX)
       *       monopixels |= (1u << i);
       */
      monopixels = (repacktab[(glyph_px >>  0) & 0xFF] <<  0) |
                   (repacktab[(glyph_px >>  8) & 0xFF] <<  4) |
                   (repacktab[(glyph_px >> 16) & 0xFF] <<  8) |
                   (repacktab[(glyph_px >> 24) & 0xFF] << 12) |
                   (repacktab[(glyph_px >> 32) & 0xFF] << 16) |
                   (repacktab[(glyph_px >> 40) & 0xFF] << 20) |
                   (repacktab[(glyph_px >> 48) & 0xFF] << 24) |
                   (repacktab[(glyph_px >> 56) & 0xFF] << 28);

      charoffset = (x / bmfont->gridwidth) * sizeofchar;
      offset     = rowoffset + lineoffset + charoffset;

      if (bmfont->glyphrowbytes == 1)
      {
        unsigned char *glyphs_as_uchar;
        glyphs_as_uchar  = (unsigned char *) glyphs + offset / sizeof(*glyphs_as_uchar);
        *glyphs_as_uchar = (unsigned char) monopixels;
      }
      else if (bmfont->glyphrowbytes == 2)
      {
        unsigned short *glyphs_as_ushort;
        glyphs_as_ushort  = (unsigned short *) glyphs + offset / sizeof(*glyphs_as_ushort);
        *glyphs_as_ushort = (unsigned short) monopixels;
      }
      else
      {
        unsigned int *glyphs_as_uint;
        glyphs_as_uint  = (unsigned int *) glyphs + offset / sizeof(*glyphs_as_uint);
        *glyphs_as_uint = monopixels;
      }
    }
  }

  return rc;


oom:
  rc = result_OOM;
  return rc;
}

/** Build the fallback glyph after the last cell: a 1px hollow box as tall as
 *  the ascent, sitting on the baseline, over columns 0 to charwidth - 2 so its
 *  last column is left blank as letter spacing. It advances by the cell
 *  width. */
static result_t make_box_glyph(bmfont_t *bmfont)
{
  unsigned char *glyph;
  unsigned int   full;
  unsigned int   sides;
  int            y;
  unsigned int   row;

  assert(bmfont->charwidth >= 3);
  assert(bmfont->adw_used == bmfont->totalchars);

  if (array_grow_alloc(bmfont->alloc,
                       (void **) &bmfont->adw,
                       sizeof(*bmfont->adw),
                       bmfont->adw_used,
                       (int *) &bmfont->adw_allocated,
                       1,
                       8))
    return result_OOM;

  /* stored 1px short, like the cells' widths */
  bmfont->adw[bmfont->adw_used++] = (bmfont_width_t) (bmfont->charwidth - 1);

  glyph = (unsigned char *) bmfont->glyphs +
          bmfont->totalchars * bmfont->glyphrowbytes * bmfont->charheight;
  memset(glyph, 0, bmfont->glyphrowbytes * bmfont->charheight);

  /* bit (charwidth - 1 - column) holds each column */
  full  = ((1u << (bmfont->charwidth - 1)) - 1) << 1;
  sides = (1u << (bmfont->charwidth - 1)) | 2u;

  for (y = 0; y < bmfont->ascent; y++)
  {
    row = (y == 0 || y == bmfont->ascent - 1) ? full : sides;

    if (bmfont->glyphrowbytes == 1)
      ((unsigned char *) glyph)[y] = (unsigned char) row;
    else if (bmfont->glyphrowbytes == 2)
      ((unsigned short *) glyph)[y] = (unsigned short) row;
    else
      ((unsigned int *) glyph)[y] = row;
  }

  return result_OK;
}

/* -------------------------------------------------------------------------- */

static const char *skip_space(const char *p)
{
  while (*p == ' ' || *p == '\t')
    p++;

  return p;
}

/** Parse a "U+<hex>" codepoint at \p *pp, advancing \p *pp past it.
 *  Returns 0 if there isn't one. */
static int parse_codepoint(const char **pp, unsigned long *codepoint)
{
  const char *p;
  char       *end;

  p = *pp;
  if (p[0] != 'U' || p[1] != '+' || !isxdigit((unsigned char) p[2]))
    return 0;

  *codepoint = strtoul(p + 2, &end, 16);
  *pp = end;
  return 1;
}

/** Parse one .map line into \p group. Returns 1 for a group, 0 for a blank
 *  or comment-only line and -1 for anything else. */
static int parse_cmap_line(char *line, bmfont_cmap_group_t *group)
{
  char       *hash;
  const char *p;
  char       *end;
  long        glyph;

  hash = strchr(line, '#');
  if (hash)
    *hash = '\0';

  p = skip_space(line);
  if (*p == '\0' || *p == '\r' || *p == '\n')
    return 0;

  if (!parse_codepoint(&p, &group->first))
    return -1;

  group->last = group->first;
  if (p[0] == '.' && p[1] == '.')
  {
    p += 2;
    if (!parse_codepoint(&p, &group->last))
      return -1;
  }

  if (*p != ' ' && *p != '\t')
    return -1;

  p = skip_space(p);
  if (!isdigit((unsigned char) *p))
    return -1;

  glyph = strtol(p, &end, 10);
  if (glyph > INT_MAX)
    return -1;

  group->glyph = (int) glyph;

  p = skip_space(end);
  if (*p != '\0' && *p != '\r' && *p != '\n')
    return -1;

  return 1;
}

static result_t add_cmap_group(bmfont_t                  *bmfont,
                               const bmfont_cmap_group_t *group)
{
  if (array_grow_alloc(bmfont->alloc,
                       (void **) &bmfont->cmap,
                       sizeof(*bmfont->cmap),
                       bmfont->cmap_used,
                       &bmfont->cmap_allocated,
                       1,
                       8))
    return result_OOM;

  bmfont->cmap[bmfont->cmap_used++] = *group;
  return result_OK;
}

/** Read the cmap from the open .map sidecar \p fp. */
static result_t read_cmap(bmfont_t *bmfont, FILE *fp)
{
  result_t            rc;
  int                 lineno;
  char                line[CMAP_MAX_LINE];
  int                 kind;
  bmfont_cmap_group_t group;
  unsigned long       prev_last;

  lineno = 0;
  while (fgets(line, sizeof(line), fp))
  {
    lineno++;

    if (strchr(line, '\n') == NULL && !feof(fp))
    {
      logf_error("bmfont: map line %d is too long", lineno);
      return result_BMFONT_BAD_MAP;
    }

    kind = parse_cmap_line(line, &group);
    if (kind == 0)
      continue;

    if (kind < 0)
    {
      logf_error("bmfont: map line %d is malformed", lineno);
      return result_BMFONT_BAD_MAP;
    }

    prev_last = bmfont->cmap_used ?
                bmfont->cmap[bmfont->cmap_used - 1].last : 0;

    if (group.last < group.first ||
        group.last > CMAP_MAX_CODEPOINT ||
        (bmfont->cmap_used && group.first <= prev_last) ||
        group.glyph >= bmfont->totalchars ||
        group.last - group.first >=
          (unsigned long) (bmfont->totalchars - group.glyph))
    {
      logf_error("bmfont: map line %d is out of order or out of range",
                 lineno);
      return result_BMFONT_BAD_MAP;
    }

    rc = add_cmap_group(bmfont, &group);
    if (rc)
      return rc;
  }

  return result_OK;
}

/** Replace the cmap with the implicit mapping: U+0020 onwards to glyph 0
 *  onwards, ending at the last cell with an advance width. */
static result_t set_implicit_cmap(bmfont_t *bmfont)
{
  int                 i;
  bmfont_cmap_group_t group;

  bmfont->cmap_used     = 0;
  bmfont->implicit_cmap = 1;

  for (i = bmfont->totalchars - 1; i >= 0; i--)
    if (bmfont->adw[i] > 0)
      break;

  if (i < 0)
    return result_OK; /* no glyphs at all */

  group.first = ' ';
  group.last  = ' ' + (unsigned long) i;
  group.glyph = 0;
  return add_cmap_group(bmfont, &group);
}

/**
 * Load the cmap for the font at \p png from its .map sidecar (the path with
 * its trailing "png" swapped for "map", or on RISC OS an extensionless path
 * with "/map" appended). Without a sidecar, map U+0020 onwards to glyph 0
 * onwards, ending at the last cell with an advance width.
 */
static result_t load_cmap(bmfont_t *bmfont, const char *png)
{
  result_t    rc;
  FILE       *fp;
  size_t      len;
  const char *ext;
  char       *mappath;

  fp = NULL;

  len = strlen(png);
  ext = NULL;
  if (len >= 3 && strcmp(png + len - 3, "png") == 0)
  {
    len -= 3;
    ext  = "map";
  }
#ifdef TARGET_RISCOS
  else
  {
    /* pathf() drops the extension on RISC OS (file type is metadata), so
     * the sidecar is the whole path plus "/map" */
    ext = "/map";
  }
#endif

  if (ext)
  {
    mappath = bmfont->alloc->malloc(len + strlen(ext) + 1);
    if (mappath == NULL)
      return result_OOM;

    memcpy(mappath, png, len);
    strcpy(mappath + len, ext);
    fp = fopen(mappath, "r");
    bmfont->alloc->free(mappath);
  }

  if (fp)
  {
    rc = read_cmap(bmfont, fp);
    fclose(fp);
    return rc;
  }

  return set_implicit_cmap(bmfont);
}

/** bsearch() comparator: is the codepoint \p key within \p elem's range? */
static int cmap_group_compare(const void *key, const void *elem)
{
  unsigned long              codepoint;
  const bmfont_cmap_group_t *group;

  codepoint = *(const unsigned long *) key;
  group     = elem;

  if (codepoint < group->first)
    return -1;
  if (codepoint > group->last)
    return 1;
  return 0;
}

/** Look up \p codepoint by searching the cmap. */
static int cmap_lookup(const bmfont_t *bmfont, unsigned long codepoint)
{
  const bmfont_cmap_group_t *group;

  if (bmfont->cmap_used == 0)
    return -1; /* bsearch() may not be passed a NULL base */

  group = bsearch(&codepoint,
                  bmfont->cmap,
                  (size_t) bmfont->cmap_used,
                  sizeof(*bmfont->cmap),
                  cmap_group_compare);
  if (group == NULL)
    return -1;

  return group->glyph + (int) (codepoint - group->first);
}

int bmfont_lookup(bmfont_t *bmfont, unsigned long codepoint)
{
  assert(bmfont);

  if (codepoint < NELEMS(bmfont->ascii))
    return bmfont->ascii[codepoint];

  return cmap_lookup(bmfont, codepoint);
}

/** Rebuild the ASCII lookup table and the notdef glyph from the cmap. */
static void refresh_lookups(bmfont_t *bmfont)
{
  int i;

  for (i = 0; i < (int) NELEMS(bmfont->ascii); i++)
    bmfont->ascii[i] = cmap_lookup(bmfont, (unsigned long) i);

  bmfont->notdef = bmfont_lookup(bmfont, utf8_REPLACEMENT);
  if (bmfont->notdef < 0)
    bmfont->notdef = bmfont->totalchars; /* the box */
}

int bmfont_get_codepoints(const bmfont_t *bmfont,
                          int             gid,
                          unsigned long  *codepoints,
                          int             max)
{
  int                        n;
  int                        i;
  const bmfont_cmap_group_t *group;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);

  n = 0;
  for (i = 0; i < bmfont->cmap_used; i++)
  {
    group = &bmfont->cmap[i];
    if (gid < group->glyph ||
        (unsigned long) (gid - group->glyph) > group->last - group->first)
      continue;

    if (n < max)
      codepoints[n] = group->first + (unsigned long) (gid - group->glyph);
    n++;
  }

  return n;
}

/* ----- cmap editing ----- */

/* ponytail: the editors below scan the cmap linearly; a cmap is a few dozen
 * groups at most. Binary search if one grows to thousands */

/** Insert \p group into the cmap at index \p at. */
static result_t cmap_insert(bmfont_t                  *bmfont,
                            int                        at,
                            const bmfont_cmap_group_t *group)
{
  if (array_grow_alloc(bmfont->alloc,
                       (void **) &bmfont->cmap,
                       sizeof(*bmfont->cmap),
                       bmfont->cmap_used,
                       &bmfont->cmap_allocated,
                       1,
                       8))
    return result_OOM;

  memmove(&bmfont->cmap[at + 1],
          &bmfont->cmap[at],
          (size_t) (bmfont->cmap_used - at) * sizeof(*bmfont->cmap));
  bmfont->cmap[at] = *group;
  bmfont->cmap_used++;
  return result_OK;
}

/** Unmap \p codepoint, splitting the group that holds it if need be. */
static result_t cmap_unmap(bmfont_t *bmfont, unsigned long codepoint)
{
  int                  i;
  bmfont_cmap_group_t *group;
  bmfont_cmap_group_t  tail;

  for (i = 0; i < bmfont->cmap_used; i++)
    if (bmfont->cmap[i].last >= codepoint)
      break;

  if (i == bmfont->cmap_used || bmfont->cmap[i].first > codepoint)
    return result_OK; /* not mapped */

  group = &bmfont->cmap[i];
  if (group->first == group->last)
  {
    array_delete_element(bmfont->cmap, sizeof(*bmfont->cmap),
                         bmfont->cmap_used, i);
    bmfont->cmap_used--;
    return result_OK;
  }

  if (codepoint == group->first)
  {
    group->first++;
    group->glyph++;
    return result_OK;
  }

  if (codepoint == group->last)
  {
    group->last--;
    return result_OK;
  }

  /* split: the tail goes in after the group, whose storage may move */
  tail.first  = codepoint + 1;
  tail.last   = group->last;
  tail.glyph  = group->glyph + (int) (tail.first - group->first);
  group->last = codepoint - 1;
  return cmap_insert(bmfont, i + 1, &tail);
}

/** Map the unmapped \p codepoint to \p gid, joining the groups either side
 *  when the run continues. */
static result_t cmap_map(bmfont_t *bmfont, unsigned long codepoint, int gid)
{
  int                  i;
  bmfont_cmap_group_t *prev;
  bmfont_cmap_group_t *next;
  int                  join_prev;
  int                  join_next;
  bmfont_cmap_group_t  group;

  for (i = 0; i < bmfont->cmap_used; i++)
    if (bmfont->cmap[i].first > codepoint)
      break;

  prev = (i > 0) ? &bmfont->cmap[i - 1] : NULL;
  next = (i < bmfont->cmap_used) ? &bmfont->cmap[i] : NULL;

  join_prev = prev && prev->last + 1 == codepoint &&
              prev->glyph + (int) (codepoint - prev->first) == gid;
  join_next = next && next->first == codepoint + 1 && next->glyph == gid + 1;

  if (join_prev && join_next)
  {
    prev->last = next->last;
    array_delete_element(bmfont->cmap, sizeof(*bmfont->cmap),
                         bmfont->cmap_used, i);
    bmfont->cmap_used--;
    return result_OK;
  }

  if (join_prev)
  {
    prev->last = codepoint;
    return result_OK;
  }

  if (join_next)
  {
    next->first = codepoint;
    next->glyph = gid;
    return result_OK;
  }

  group.first = codepoint;
  group.last  = codepoint;
  group.glyph = gid;
  return cmap_insert(bmfont, i, &group);
}

result_t bmfont_set_codepoints(bmfont_t            *bmfont,
                               int                  gid,
                               const unsigned long *codepoints,
                               int                  n)
{
  result_t      rc;
  int           i;
  unsigned long cp;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);
  assert(codepoints || n == 0);

  for (i = 0; i < n; i++)
    if (codepoints[i] > CMAP_MAX_CODEPOINT)
      return result_BAD_ARG;

  /* an edited cmap no longer follows the advance widths */
  bmfont->implicit_cmap = 0;

  rc = result_OK;
  while (bmfont_get_codepoints(bmfont, gid, &cp, 1) > 0)
  {
    rc = cmap_unmap(bmfont, cp);
    if (rc)
      goto cleanup;
  }

  for (i = 0; i < n; i++)
  {
    rc = cmap_unmap(bmfont, codepoints[i]);
    if (rc)
      goto cleanup;

    rc = cmap_map(bmfont, codepoints[i], gid);
    if (rc)
      goto cleanup;
  }

cleanup:
  refresh_lookups(bmfont);
  return rc;
}

/* -------------------------------------------------------------------------- */

/**
 * Loads a PNG as a font.
 *
 * It should be (em_width*32) pixels wide, em_width up to 32px.
 * <PIXEL_WIDTH_IDX> pixels represent advance widths.
 */
result_t bmfont_create(const alloc_t *volatile alloc,
                       const char             *png,
                       bmfont_t              **pbmfont)
{
  result_t       rc;
  bmfont_t      *bmfont       = NULL;
  FILE          *fp;
  png_uint_32    pngwidth, pngheight;
  int            pngbitdepth, pngcolourtype;
  png_structp    png_ptr      = NULL;
  png_infop      info_ptr     = NULL;
  png_bytep     *row_pointers = NULL;
  unsigned char *pixels       = NULL;

  if (alloc == NULL)
    alloc = &alloc_default;

  *pbmfont = NULL;

  fp = fopen(png, "rb");
  if (fp == NULL)
  {
    logf_error("bmfont_create: cannot open \"%s\"", png);
    rc = result_FILE_NOT_FOUND;
    goto cleanup;
  }

  if (!file_is_png(fp))
  {
    logf_error("bmfont_create: \"%s\" is not a PNG", png);
    rc = result_BAD_ARG;
    goto cleanup;
  }

  png_ptr = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL,
                                     (png_voidp) alloc, png_alloc_malloc,
                                     png_alloc_free);
  if (png_ptr == NULL)
  {
    rc = result_BAD_ARG;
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
    rc = result_OOM;
    goto cleanup;
  }

  png_init_io(png_ptr, fp);
  png_set_sig_bytes(png_ptr, PNGSIGLEN);
  png_read_info(png_ptr, info_ptr);
  png_get_IHDR(png_ptr, info_ptr,
              &pngwidth, &pngheight, &pngbitdepth, &pngcolourtype,
               NULL, NULL, NULL);
  logf_info("bmfont load png: w=%d h=%d bit_depth=%d colour_type=%d",
            (int) pngwidth, (int) pngheight, pngbitdepth, pngcolourtype);

  /* we need a 2bpp paletted PNG */
  if (pngbitdepth != 2 || pngcolourtype != PNG_COLOR_TYPE_PALETTE)
  {
    logf_error("bmfont: incompatible PNG format: depth=%d, coltype=%d",
               pngbitdepth, pngcolourtype);
    rc = result_INCOMPATIBLE;
    goto cleanup;
  }

  /* decode the image; the size detector needs the pixels */

  {
    size_t      pngrowbytes;
    png_uint_32 h;

    pngrowbytes = png_get_rowbytes(png_ptr, info_ptr);

    pixels = alloc->malloc(pngrowbytes * pngheight);
    if (pixels == NULL)
      goto oom;

    row_pointers = alloc->malloc(pngheight * sizeof(*row_pointers));
    if (row_pointers == NULL)
      goto oom;

    for (h = 0; h < pngheight; h++)
      row_pointers[h] = pixels + pngrowbytes * h;

    png_read_image(png_ptr, row_pointers);
  }

  /* work out the font size */

  {
    size_t pngrowbytes = png_get_rowbytes(png_ptr, info_ptr);
    int    gridwidth   = pngwidth / CHARS_PER_ROW;
    int    gridheight  = detect_gridheight(pixels, pngrowbytes,
                                           pngwidth, pngheight);

    if (gridheight == 0)
    {
      logf_error("%s", "bmfont: can't determine font height");
      rc = result_BAD_ARG;
      goto cleanup;
    }

    if (gridwidth > CHARS_PER_ROW)
    {
      logf_error("bmfont: character width %d exceeds the maximum of %d",
                 gridwidth, CHARS_PER_ROW);
      rc = result_BAD_ARG;
      goto cleanup;
    }

    bmfont = alloc->malloc(sizeof(*bmfont));
    if (bmfont == NULL)
    {
      rc = result_OOM;
      goto cleanup;
    }
    memset(bmfont, 0, sizeof(*bmfont));

    bmfont->alloc         = alloc;
    bmfont->gridwidth     = gridwidth;      /* width of glyphs in grid */
    bmfont->gridheight    = gridheight;     /* height of glyphs in grid */
    bmfont->charwidth     = gridwidth;      /* currently same as gridwidth */
    bmfont->charheight    = gridheight - 1; /* -1 for the advance width row */
    bmfont->totalchars    = CHARS_PER_ROW * pngheight / gridheight;
    bmfont->glyphrowbytes = gridwidth <=  8 ? 1 :
                             gridwidth <= 16 ? 2 :
                                               4; /* stored glyph row: 1, 2 or 4 */
    if (!detect_baseline_metrics(pixels, pngrowbytes,
                                 pngwidth, pngheight,
                                 (png_uint_32) gridwidth,
                                 (png_uint_32) gridheight,
                                 &bmfont->ascent, &bmfont->descent))
    {
      bmfont->ascent  = bmfont->charheight; /* no grid row: full height, no
                                             * descender */
      bmfont->descent = 0;
    }

    logf_info("bmfont load png: charwidth=%d charheight=%d ascent=%d "
              "descent=%d totalchars=%d glyphrowbytes=%d",
              bmfont->charwidth, bmfont->charheight, bmfont->ascent,
              bmfont->descent, bmfont->totalchars, bmfont->glyphrowbytes);

    rc = extract_advance_widths(bmfont, pixels, pngwidth, pngheight,
                                pngrowbytes);
    if (rc)
      goto cleanup;

    rc = extract_glyphs(bmfont, pixels, pngwidth, pngheight, pngrowbytes);
    if (rc)
      goto cleanup;

    rc = make_box_glyph(bmfont);
    if (rc)
      goto cleanup;

    rc = load_cmap(bmfont, png);
    if (rc)
      goto cleanup;

    refresh_lookups(bmfont);
  }

  *pbmfont = bmfont;

  rc = result_OK;

cleanup:
  alloc->free(row_pointers);
  alloc->free(pixels);
  if (rc)
    bmfont_destroy(bmfont);
  if (png_ptr)
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
  if (fp)
    fclose(fp);
  return rc;

oom:
  rc = result_OOM;
  goto cleanup;
}

void bmfont_destroy(bmfont_t *bmfont)
{
  if (bmfont == NULL)
    return;

  bmfont->alloc->free(bmfont->cmap);
  bmfont->alloc->free(bmfont->adw);
  bmfont->alloc->free(bmfont->glyphs);
  bmfont->alloc->free(bmfont);
}

/* -------------------------------------------------------------------------- */

void bmfont_set_flags(bmfont_t *bmfont, bmfont_flags_t flags)
{
  assert(bmfont);

  bmfont->flags = flags;
}

void bmfont_set_fallback(bmfont_t *bmfont, bmfont_t *fallback)
{
  assert(bmfont);

  bmfont->fallback = fallback;
}

void bmfont_get_info(bmfont_t *bmfont,
                     int      *width,
                     int      *height,
                     int      *ascent,
                     int      *descent)
{
  if (width)
    *width   = bmfont->charwidth;
  if (height)
    *height  = bmfont->charheight;
  if (ascent)
    *ascent  = bmfont->ascent;
  if (descent)
    *descent = bmfont->descent;
}

int bmfont_get_count(bmfont_t *bmfont)
{
  return bmfont->totalchars;
}

int bmfont_is_monospace(const bmfont_t *bmfont)
{
  bmfont_width_t             common;
  int                        i;
  const bmfont_cmap_group_t *group;
  int                        gid;
  int                        last;

  assert(bmfont);

  common = 0;
  for (i = 0; i < bmfont->cmap_used; i++)
  {
    group = &bmfont->cmap[i];
    last  = group->glyph + (int) (group->last - group->first);
    for (gid = group->glyph; gid <= last; gid++)
    {
      if (bmfont->adw[gid] == 0)
        continue;
      if (common == 0)
        common = bmfont->adw[gid];
      else if (bmfont->adw[gid] != common)
        return 0;
    }
  }

  return common > 0;
}

bmfont_width_t bmfont_get_pitch(const bmfont_t *bmfont)
{
  assert(bmfont);

  return bmfont->maxadw + LETTER_SPACING;
}

/* -------------------------------------------------------------------------- */

/* Editing */

/** The bytes of one stored glyph. */
static size_t glyph_bytes(const bmfont_t *bmfont)
{
  return (size_t) bmfont->glyphrowbytes * bmfont->charheight;
}

/** The address of row \p y of glyph \p gid. */
static unsigned char *glyph_row_ptr(const bmfont_t *bmfont, int gid, int y)
{
  return (unsigned char *) bmfont->glyphs +
         (size_t) gid * glyph_bytes(bmfont) +
         (size_t) y * bmfont->glyphrowbytes;
}

/** Row \p y of glyph \p gid. Bit (charwidth - 1 - x) holds column x. */
static unsigned int glyph_row_get(const bmfont_t *bmfont, int gid, int y)
{
  const unsigned char *p;

  p = glyph_row_ptr(bmfont, gid, y);
  if (bmfont->glyphrowbytes == 1)
    return *p;
  else if (bmfont->glyphrowbytes == 2)
    return *(const unsigned short *) p;
  else
    return *(const unsigned int *) p;
}

static void glyph_row_set(bmfont_t *bmfont, int gid, int y, unsigned int row)
{
  unsigned char *p;

  p = glyph_row_ptr(bmfont, gid, y);
  if (bmfont->glyphrowbytes == 1)
    *p = (unsigned char) row;
  else if (bmfont->glyphrowbytes == 2)
    *(unsigned short *) p = (unsigned short) row;
  else
    *(unsigned int *) p = row;
}

/** The body row of the cell bottom: the second grid row. A font loaded
 *  without grid rows (ascent == charheight) gets the last row. */
static int cell_bottom(const bmfont_t *bmfont)
{
  if (bmfont->ascent < (int) bmfont->charheight)
    return bmfont->ascent + bmfont->descent;
  else
    return (int) bmfont->charheight - 1;
}

/** Recompute the widest advance width over the cells, not the box. */
static void refresh_maxadw(bmfont_t *bmfont)
{
  int i;

  bmfont->maxadw = 0;
  for (i = 0; i < bmfont->totalchars; i++)
    if (bmfont->adw[i] > bmfont->maxadw)
      bmfont->maxadw = bmfont->adw[i];
}

result_t bmfont_create_blank(const alloc_t *alloc,
                             int            width,
                             int            height,
                             int            ascent,
                             int            rows,
                             bmfont_t     **pbmfont)
{
  result_t  rc;
  bmfont_t *bmfont;
  size_t    glyphsize;
  int       i;

  if (alloc == NULL)
    alloc = &alloc_default;

  *pbmfont = NULL;

  if (width < 3 || width > 32 || height < 2 || height + 1 > width * 3 ||
      ascent < 1 || ascent > height - 2 || rows < 1)
    return result_BAD_ARG;

  bmfont = alloc->malloc(sizeof(*bmfont));
  if (bmfont == NULL)
    return result_OOM;
  memset(bmfont, 0, sizeof(*bmfont));

  bmfont->alloc         = alloc;
  bmfont->gridwidth     = (png_uint_32) width;
  bmfont->gridheight    = (png_uint_32) height + 1;
  bmfont->charwidth     = (png_uint_32) width;
  bmfont->charheight    = (png_uint_32) height;
  bmfont->ascent        = ascent;
  bmfont->descent       = height - 1 - ascent;
  bmfont->totalchars    = CHARS_PER_ROW * rows;
  bmfont->glyphrowbytes = width <=  8 ? 1 :
                          width <= 16 ? 2 :
                                        4;

  /* +1 for the box */
  glyphsize      = ((size_t) bmfont->totalchars + 1) * glyph_bytes(bmfont);
  bmfont->glyphs = alloc->malloc(glyphsize);
  if (bmfont->glyphs == NULL)
    goto oom;
  memset(bmfont->glyphs, 0, glyphsize);

  if (array_grow_alloc(alloc,
                       (void **) &bmfont->adw,
                       sizeof(*bmfont->adw),
                       0,
                       &bmfont->adw_allocated,
                       bmfont->totalchars + 1,
                       8))
    goto oom;

  for (i = 0; i < bmfont->totalchars; i++)
    bmfont->adw[i] = (bmfont_width_t) (width - 1);
  bmfont->adw_used = bmfont->totalchars;
  bmfont->maxadw   = (bmfont_width_t) (width - 1);

  rc = make_box_glyph(bmfont);
  if (rc)
    goto failure;

  rc = set_implicit_cmap(bmfont);
  if (rc)
    goto failure;

  refresh_lookups(bmfont);

  *pbmfont = bmfont;
  return result_OK;


oom:
  rc = result_OOM;

failure:
  bmfont_destroy(bmfont);
  return rc;
}

int bmfont_get_ink(const bmfont_t *bmfont, int gid, int x, int y)
{
  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);
  assert(x >= 0 && x < (int) bmfont->charwidth);
  assert(y >= 0 && y < (int) bmfont->charheight);

  return (glyph_row_get(bmfont, gid, y) >> (bmfont->charwidth - 1 - x)) & 1;
}

void bmfont_set_ink(bmfont_t *bmfont, int gid, int x, int y, int ink)
{
  unsigned int row;
  unsigned int bit;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);
  assert(x >= 0 && x < (int) bmfont->charwidth);
  assert(y >= 0 && y < (int) bmfont->charheight);

  row = glyph_row_get(bmfont, gid, y);
  bit = 1u << (bmfont->charwidth - 1 - x);
  glyph_row_set(bmfont, gid, y, ink ? (row | bit) : (row & ~bit));
}

bmfont_width_t bmfont_get_advance(const bmfont_t *bmfont, int gid)
{
  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);

  return bmfont->adw[gid];
}

void bmfont_set_advance(bmfont_t *bmfont, int gid, bmfont_width_t advance)
{
  bmfont_width_t old;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);
  assert(advance >= 0 && advance <= (bmfont_width_t) bmfont->charwidth);

  old = bmfont->adw[gid];
  bmfont->adw[gid] = advance;

  if (advance > bmfont->maxadw)
    bmfont->maxadw = advance;
  else if (old == bmfont->maxadw && advance < old)
    refresh_maxadw(bmfont); /* the widest glyph shrank */

  /* the implicit cmap ends at the last cell with an advance width, so a
   * cell gaining or losing its advance can move that end. The group's
   * storage is kept, so only a face with no advances at all can fail to
   * grow here: its cmap then stays empty until it reloads */
  if (bmfont->implicit_cmap && (old == 0) != (advance == 0))
  {
    (void) set_implicit_cmap(bmfont);
    refresh_lookups(bmfont);
  }
}

/* -------------------------------------------------------------------------- */

/** The bits of a glyph row that hold columns. */
static unsigned int row_mask(const bmfont_t *bmfont)
{
  return bmfont->charwidth >= 32 ? ~0u : (1u << bmfont->charwidth) - 1;
}

/** A glyph row moved \p dx (-1, 0 or 1) columns right, cut to \p mask. */
static unsigned int row_shift(unsigned int row, int dx, unsigned int mask)
{
  if (dx > 0)
    row >>= 1;
  else if (dx < 0)
    row <<= 1;

  return row & mask;
}

int bmfont_spread_clips(const bmfont_t *bmfont, int gid, unsigned int spread)
{
  unsigned int left;
  int          h;
  int          y;
  unsigned int row;
  int          dy, dx;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);

  left = 1u << (bmfont->charwidth - 1);
  h    = (int) bmfont->charheight;
  for (y = 0; y < h; y++)
  {
    row = glyph_row_get(bmfont, gid, y);
    if (row == 0)
      continue;

    for (dy = -1; dy <= 1; dy++)
      for (dx = -1; dx <= 1; dx++)
      {
        if ((spread & bmfont_SPREAD(dx + 1, dy + 1)) == 0)
          continue;
        if (y + dy < 0 || y + dy >= h ||
            (dx > 0 && (row & 1)) || (dx < 0 && (row & left)))
          return 1;
      }
  }

  return 0;
}

int bmfont_spread(bmfont_t    *bmfont,
                  int          gid,
                  unsigned int spread,
                  int          outline)
{
  unsigned int mask;
  int          h;
  unsigned int above, cur, below;
  int          changed;
  int          y;
  unsigned int grown;
  int          dy, dx;
  unsigned int src;
  unsigned int row;

  assert(bmfont);
  assert(gid >= 0 && gid < bmfont->totalchars);

  spread &= ~bmfont_SPREAD(1, 1);
  if (spread == 0)
    return 0;

  /* ink at row y comes from row y - dy, so keep the rows above and below
   * as they were before this pass wrote them */
  mask    = row_mask(bmfont);
  h       = (int) bmfont->charheight;
  above   = 0;
  cur     = glyph_row_get(bmfont, gid, 0);
  changed = 0;
  for (y = 0; y < h; y++)
  {
    below = y + 1 < h ? glyph_row_get(bmfont, gid, y + 1) : 0;
    grown = 0;
    for (dy = -1; dy <= 1; dy++)
    {
      src = dy < 0 ? below : dy > 0 ? above : cur;
      for (dx = -1; dx <= 1; dx++)
        if (spread & bmfont_SPREAD(dx + 1, dy + 1))
          grown |= row_shift(src, dx, mask);
    }

    row = outline ? grown & ~cur : cur | grown;
    if (row != cur)
    {
      glyph_row_set(bmfont, gid, y, row);
      changed = 1;
    }

    above = cur;
    cur   = below;
  }

  if (changed && (spread & (bmfont_SPREAD(2, 0) |
                            bmfont_SPREAD(2, 1) |
                            bmfont_SPREAD(2, 2))))
    bmfont_set_advance(bmfont, gid,
                       (bmfont_width_t) MIN((int) bmfont->adw[gid] + 1,
                                            (int) bmfont->charwidth));

  return changed;
}

/* -------------------------------------------------------------------------- */

result_t bmfont_set_ascent(bmfont_t *bmfont, int ascent)
{
  int bottom;

  assert(bmfont);

  bottom = cell_bottom(bmfont);
  if (ascent < 1 || ascent >= bottom)
    return result_BAD_ARG;

  bmfont->ascent  = ascent;
  bmfont->descent = bottom - ascent;

  /* the box is drawn as tall as the ascent: draw it again. Its advance
   * width slot is already allocated, so this cannot fail */
  bmfont->adw_used = bmfont->totalchars;
  return make_box_glyph(bmfont);
}

result_t bmfont_add_rows(bmfont_t *bmfont, int rows)
{
  result_t       rc;
  int            newtotal;
  unsigned char *glyphs;
  int            i;

  assert(bmfont);

  if (rows < 1)
    return result_BAD_ARG;

  newtotal = bmfont->totalchars + CHARS_PER_ROW * rows;

  glyphs = bmfont->alloc->realloc(bmfont->glyphs,
                                  ((size_t) newtotal + 1) *
                                  glyph_bytes(bmfont));
  if (glyphs == NULL)
    return result_OOM;

  bmfont->glyphs = glyphs;

  /* one more than the new cells, for the box */
  if (array_grow_alloc(bmfont->alloc,
                       (void **) &bmfont->adw,
                       sizeof(*bmfont->adw),
                       bmfont->adw_used,
                       &bmfont->adw_allocated,
                       newtotal + 1 - bmfont->adw_used,
                       8))
    return result_OOM;

  /* the new cells start where the box was */
  memset(glyphs + (size_t) bmfont->totalchars * glyph_bytes(bmfont),
         0,
         (size_t) (newtotal - bmfont->totalchars) * glyph_bytes(bmfont));

  for (i = bmfont->totalchars; i < newtotal; i++)
    bmfont->adw[i] = (bmfont_width_t) (bmfont->charwidth - 1);

  bmfont->totalchars = newtotal;
  bmfont->adw_used   = newtotal;
  if ((bmfont_width_t) (bmfont->charwidth - 1) > bmfont->maxadw)
    bmfont->maxadw = (bmfont_width_t) (bmfont->charwidth - 1);

  rc = make_box_glyph(bmfont);
  if (rc)
    return rc;

  if (bmfont->implicit_cmap)
  {
    rc = set_implicit_cmap(bmfont);
    if (rc)
      return rc;
  }

  refresh_lookups(bmfont);
  return result_OK;
}

result_t bmfont_remove_rows(bmfont_t *bmfont, int rows)
{
  int                  newtotal;
  int                  i;
  bmfont_cmap_group_t *group;

  assert(bmfont);

  if (rows < 1 || rows >= bmfont->totalchars / CHARS_PER_ROW)
    return result_BAD_ARG;

  newtotal = bmfont->totalchars - CHARS_PER_ROW * rows;

  /* the glyph and advance width blocks keep their size: the box moves down
   * into the space they already have, so nothing below can fail */
  bmfont->totalchars = newtotal;
  bmfont->adw_used   = newtotal;
  (void) make_box_glyph(bmfont);
  refresh_maxadw(bmfont);

  if (bmfont->implicit_cmap)
  {
    /* never grows: the cmap held a group if any glyph had an advance */
    (void) set_implicit_cmap(bmfont);
  }
  else
  {
    /* drop the groups past the end and cut the one that crosses it */
    for (i = bmfont->cmap_used - 1; i >= 0; i--)
    {
      group = &bmfont->cmap[i];
      if (group->glyph >= newtotal)
      {
        array_delete_element(bmfont->cmap, sizeof(*bmfont->cmap),
                             bmfont->cmap_used, i);
        bmfont->cmap_used--;
      }
      else if ((unsigned long) (newtotal - group->glyph) <=
               group->last - group->first)
      {
        group->last = group->first +
                      (unsigned long) (newtotal - 1 - group->glyph);
      }
    }
  }

  refresh_lookups(bmfont);
  return result_OK;
}

result_t bmfont_resize(bmfont_t *bmfont,
                       int       left,
                       int       top,
                       int       right,
                       int       bottom)
{
  int            width, height;
  int            oldbottom;
  int            ascent;
  int            newbottom;
  int            rowbytes;
  unsigned char *glyphs;
  bmfont_t       old;
  unsigned int   mask;
  int            gid;
  int            y, sy;
  unsigned int   row;
  int            adv;

  assert(bmfont);

  width  = (int) bmfont->charwidth + left + right;
  height = (int) bmfont->charheight + top + bottom;
  if (width < 3 || width > 32 || height < 2 || height + 1 > width * 3)
    return result_BAD_ARG;

  /* the baseline moves with the top edge. The cell bottom does too, unless
   * it is the last row, when it stays the last row */
  oldbottom = cell_bottom(bmfont);
  if (bmfont->ascent >= (int) bmfont->charheight)
  {
    ascent    = height; /* no grid rows */
    newbottom = height - 1;
  }
  else
  {
    ascent    = bmfont->ascent + top;
    newbottom = oldbottom + top;
    if (oldbottom == (int) bmfont->charheight - 1)
      newbottom += bottom;
    newbottom = MIN(newbottom, height - 1);
    if (ascent < 1 || ascent >= newbottom)
      return result_BAD_ARG;
  }

  rowbytes = width <=  8 ? 1 :
             width <= 16 ? 2 :
                           4;

  /* +1 for the box */
  glyphs = bmfont->alloc->malloc(((size_t) bmfont->totalchars + 1) *
                                 (size_t) rowbytes * (size_t) height);
  if (glyphs == NULL)
    return result_OOM;
  memset(glyphs, 0, ((size_t) bmfont->totalchars + 1) *
                    (size_t) rowbytes * (size_t) height);

  old                   = *bmfont; /* to read the old glyphs */
  bmfont->glyphs        = glyphs;
  bmfont->glyphrowbytes = rowbytes;
  bmfont->gridwidth     = (png_uint_32) width;
  bmfont->gridheight    = (png_uint_32) height + 1;
  bmfont->charwidth     = (png_uint_32) width;
  bmfont->charheight    = (png_uint_32) height;
  bmfont->ascent        = ascent;
  bmfont->descent       = newbottom - MIN(ascent, newbottom);

  /* bit (width - 1 - x) holds column x, so the right edge's change is the
   * shift */
  mask = width == 32 ? ~0u : (1u << width) - 1;
  for (gid = 0; gid < bmfont->totalchars; gid++)
  {
    for (y = 0; y < height; y++)
    {
      sy = y - top;
      if (sy < 0 || sy >= (int) old.charheight)
        continue;
      row = glyph_row_get(&old, gid, sy);
      row = right >= 0 ? row << right : row >> -right;
      glyph_row_set(bmfont, gid, y, row & mask);
    }

    adv = CLAMP(bmfont->adw[gid] + left, 0, width);
    bmfont->adw[gid] = (bmfont_width_t) adv;
  }
  refresh_maxadw(bmfont);

  bmfont->alloc->free(old.glyphs);

  /* the box's advance width slot is already allocated, so this cannot
   * fail */
  bmfont->adw_used = bmfont->totalchars;
  return make_box_glyph(bmfont);
}

/** Put the 2bpp pixel \p value at column \p x of a PNG row. */
static void put_pixel(unsigned char *row, int x, int value)
{
  row[x >> 2] |= (unsigned char) (value << (6 - 2 * (x & 3)));
}

/** Fill one PNG row: row \p cy of cell row \p r. Row 0 of a cell is the
 *  advance-width strip; the rest are the glyph rows. */
static void fill_png_row(const bmfont_t *bmfont,
                         unsigned char  *row,
                         size_t          rowbytes,
                         int             r,
                         int             cy,
                         int             gridded,
                         int             bottom)
{
  int          cw;
  int          c;
  int          gid;
  int          x0;
  int          x;
  int          y;
  unsigned int bits;

  memset(row, 0, rowbytes);

  cw = (int) bmfont->charwidth;
  for (c = 0; c < CHARS_PER_ROW; c++)
  {
    gid = r * CHARS_PER_ROW + c;
    x0  = c * cw;

    if (cy == 0)
    {
      for (x = 0; x < bmfont->adw[gid]; x++)
        put_pixel(row, x0 + x, PIXEL_WIDTH_IDX);
      continue;
    }

    y    = cy - 1;
    bits = glyph_row_get(bmfont, gid, y);
    for (x = 0; x < cw; x++)
    {
      if ((bits >> (cw - 1 - x)) & 1)
        put_pixel(row, x0 + x, PIXEL_FG_IDX);
      else if (gridded && (x == 0 || y == bmfont->ascent || y == bottom))
        put_pixel(row, x0 + x, PIXEL_GRID_IDX);
    }
  }
}

result_t bmfont_save_png(const bmfont_t *bmfont, const char *png)
{
  static const png_color palette[4] =
  {
    { 255, 255, 255 }, /* PIXEL_BG_IDX */
    {   0,   0,   0 }, /* PIXEL_FG_IDX */
    {   0,   0, 255 }, /* PIXEL_WIDTH_IDX */
    { 192, 192, 192 }  /* PIXEL_GRID_IDX */
  };

  result_t       rc;
  int            nrows;
  int            r;
  int            c;
  int            gridded;
  int            bottom;
  png_uint_32    width;
  png_uint_32    height;
  size_t         rowbytes;
  unsigned char *row      = NULL;
  FILE          *fp       = NULL;
  png_structp    png_ptr  = NULL;
  png_infop      info_ptr = NULL;
  int            cy;

  assert(bmfont);
  assert(png);

  /* the loader finds the cell height from rows with advance-width pixels,
   * so each row of cells needs one */
  nrows = bmfont->totalchars / CHARS_PER_ROW;
  for (r = 0; r < nrows; r++)
  {
    for (c = 0; c < CHARS_PER_ROW; c++)
      if (bmfont->adw[r * CHARS_PER_ROW + c] > 0)
        break;

    if (c == CHARS_PER_ROW)
      return result_BMFONT_NO_ADVANCE;
  }

  /* a font loaded without grid rows keeps none, so it loads back the same */
  gridded = bmfont->ascent < (int) bmfont->charheight;
  bottom  = cell_bottom(bmfont);

  width    = CHARS_PER_ROW * bmfont->charwidth;
  height   = (png_uint_32) nrows * bmfont->gridheight;
  rowbytes = (width * 2 + 7) / 8;

  row = bmfont->alloc->malloc(rowbytes);
  if (row == NULL)
    return result_OOM;

  fp = fopen(png, "wb");
  if (fp == NULL)
  {
    rc = result_FOPEN_FAILED;
    goto cleanup;
  }

  png_ptr = png_create_write_struct_2(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL,
                                      (png_voidp) bmfont->alloc,
                                      png_alloc_malloc, png_alloc_free);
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
    rc = result_BAD_ARG; /* libpng failed, as in bitmap_save_png */
    goto cleanup;
  }

  png_init_io(png_ptr, fp);
  png_set_IHDR(png_ptr, info_ptr, width, height, 2, PNG_COLOR_TYPE_PALETTE,
               PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
               PNG_FILTER_TYPE_DEFAULT);
  png_set_PLTE(png_ptr, info_ptr, palette, NELEMS(palette));
  png_write_info(png_ptr, info_ptr);

  for (r = 0; r < nrows; r++)
    for (cy = 0; cy < (int) bmfont->gridheight; cy++)
    {
      fill_png_row(bmfont, row, rowbytes, r, cy, gridded, bottom);
      png_write_row(png_ptr, row);
    }

  png_write_end(png_ptr, NULL);

  rc = result_OK;

cleanup:
  if (png_ptr)
    png_destroy_write_struct(&png_ptr, info_ptr ? &info_ptr : NULL);
  if (fp && fclose(fp) != 0 && rc == result_OK)
    rc = result_BAD_ARG; /* the write did not reach the disc */
  bmfont->alloc->free(row);
  return rc;
}

result_t bmfont_save_map(const bmfont_t *bmfont,
                         const char     *map,
                         const char     *header)
{
  FILE                      *fp;
  int                        i;
  const bmfont_cmap_group_t *group;
  char                       range[24];
  int                        ok;

  assert(bmfont);
  assert(map);

  fp = fopen(map, "w");
  if (fp == NULL)
    return result_FOPEN_FAILED;

  if (header)
    fputs(header, fp);

  /* "%-15s " lines up the glyph IDs as the shipped sidecars do */
  for (i = 0; i < bmfont->cmap_used; i++)
  {
    group = &bmfont->cmap[i];
    if (group->first == group->last)
      snprintf(range, sizeof(range), "U+%04lX", group->first);
    else
      snprintf(range, sizeof(range), "U+%04lX..U+%04lX",
               group->first, group->last);
    fprintf(fp, "%-15s %d\n", range, group->glyph);
  }

  ok = !ferror(fp);
  if (fclose(fp) != 0)
    ok = 0;
  return ok ? result_OK : result_BAD_ARG;
}

/* -------------------------------------------------------------------------- */

/* Resolve codepoint to a glyph, returning the font which holds it: bmfont, or
 * its fallback when only that maps the codepoint. A codepoint neither maps
 * takes bmfont's notdef glyph, except below U+0020 where gid is -1. ASCII
 * never falls back: symbol fonts key their pictograms on ASCII codes too. */
static bmfont_t *bmfont_resolve(bmfont_t     *bmfont,
                                unsigned long codepoint,
                                int          *gid)
{
  *gid = bmfont_lookup(bmfont, codepoint);
  if (*gid >= 0)
    return bmfont;

  if (bmfont->fallback != NULL && codepoint >= NELEMS(bmfont->ascii))
  {
    *gid = bmfont_lookup(bmfont->fallback, codepoint);
    if (*gid >= 0)
      return bmfont->fallback;
  }

  if (codepoint >= 0x20)
    *gid = bmfont->notdef;

  return bmfont;
}

/* Decode the rune at text and resolve its glyph (see bmfont_resolve) and
 * advance. A skipped control character has gid -1 and zero advance. A
 * monospaced font keeps its pitch over fallback glyphs. Returns the bytes
 * consumed. */
static int bmfont_next_rune(bmfont_t               *bmfont,
                            const char             *text,
                            int                     len,
                            const bmfont_spacing_t *spacing,
                            unsigned long          *codepoint,
                            int                    *gid,
                            bmfont_width_t         *advance)
{
  int       n;
  bmfont_t *font;

  n    = utf8_decode(text, len, codepoint);
  font = bmfont_resolve(bmfont, *codepoint, gid);
  if (bmfont->flags & bmfont_FLAG_MONOSPACE)
    font = bmfont;

  *advance = (*gid < 0) ? 0 :
             bmfont_advance_for(font, *gid, *codepoint, spacing);

  return n;
}

/* The summed advance of len bytes of text. */
static int bmfont_text_width(bmfont_t               *bmfont,
                             const char             *text,
                             int                     len,
                             const bmfont_spacing_t *spacing)
{
  int            width;
  unsigned long  codepoint;
  int            gid;
  bmfont_width_t advance;

  width = 0;
  while (len > 0)
  {
    int n;

    n = bmfont_next_rune(bmfont, text, len, spacing,
                         &codepoint, &gid, &advance);
    text  += n;
    len   -= n;
    width += advance;
  }

  return width;
}

result_t bmfont_measure(bmfont_t               *bmfont,
                        const char             *text,
                        int                     textlen,
                        const bmfont_spacing_t *spacing,
                        bmfont_width_t          target_width,
                        int                    *split_point,
                        bmfont_width_t         *actual_width)
{
  bmfont_width_t current_width;
  int            any_drawn;
  unsigned long  last_codepoint;
  int            i;
  int            n;

  assert(bmfont);
  assert(text);
  assert(textlen > 0);
  assert(target_width >= 0);
  /* split_point, actual_width may be NULL */

  current_width  = 0;
  any_drawn      = 0;
  last_codepoint = 0;
  for (i = 0; i < textlen; i += n)
  {
    unsigned long  codepoint;
    int            gid;
    bmfont_width_t advance;
    int            next_width;

    n = bmfont_next_rune(bmfont, text + i, textlen - i, spacing,
                         &codepoint, &gid, &advance);
    if (gid < 0)
      continue;

    next_width = current_width + advance;
    if (next_width > target_width)
      break;

    current_width  = next_width;
    any_drawn      = 1;
    last_codepoint = codepoint;
  }

  if (split_point)
    *split_point  = i;
  if (actual_width)
  {
    bmfont_width_t trailing_trim = 0;

    if (any_drawn)
    {
      trailing_trim = LETTER_SPACING;
      if (spacing)
      {
        trailing_trim += spacing->letter_spacing;
        if (last_codepoint == 0x20)
          trailing_trim += spacing->word_spacing;
      }
    }

    *actual_width = current_width - trailing_trim;
  }

  return result_OK;
}

int bmfont_wrap(bmfont_t      *bmfont,
                const char    *text,
                int            len,
                int           *at,
                bmfont_width_t width)
{
  int            start;
  const char    *nl;
  int            end;
  int            split;
  bmfont_width_t actual;
  int            n;
  unsigned long  cp;

  assert(bmfont);
  assert(text);
  assert(at && *at >= 0 && *at <= len);

  start = *at;
  nl    = memchr(text + start, '\n', (size_t) (len - start));
  end   = nl != NULL ? (int) (nl - text) : len;

  split = 0;
  (void) bmfont_measure(bmfont, text + start, end - start, NULL, width, &split,
                        &actual);
  if (split >= end - start)
  {
    *at = end < len ? end + 1 : len;
    return end - start;
  }

  n = split;
  while (n > 0 && text[start + n] != ' ')
    n--;
  if (n == 0)
    n = split > 0 ? split : utf8_decode(text + start, end - start, &cp);

  *at = start + n;
  if (*at < len && text[*at] == ' ')
    (*at)++;

  return n;
}

/* -------------------------------------------------------------------------- */

/* Whether the len bytes at text are the start of a multibyte sequence which
 * continues past len: a lead byte followed only by continuation bytes. */
static int rune_is_cut(const char *text, int len)
{
  const unsigned char *p;
  int                  need;
  int                  i;

  p = (const unsigned char *) text;

  if      ((p[0] & 0xE0) == 0xC0) need = 2;
  else if ((p[0] & 0xF0) == 0xE0) need = 3;
  else if ((p[0] & 0xF8) == 0xF0) need = 4;
  else return 0;

  if (len >= need)
    return 0;

  for (i = 1; i < len; i++)
    if ((p[i] & 0xC0) != 0x80)
      return 0;

  return 1;
}

/* The caret sits in the last pixel of the preceding glyph's advance -- its
 * letter spacing gap -- so it never overlaps ink. */
static bmfont_width_t bmfont_caret_x_for(bmfont_width_t left)
{
  return MAX(0, left - 1);
}

void bmfont_find_caret(bmfont_t               *bmfont,
                       const char             *text,
                       int                     len,
                       const bmfont_spacing_t *spacing,
                       int                     x,
                       int                    *index,
                       bmfont_width_t         *caret_x)
{
  bmfont_width_t left;
  int            i;
  int            n;

  assert(bmfont);
  assert(text || len == 0);
  assert(len >= 0);
  /* index, caret_x may be NULL */

  left = 0;
  for (i = 0; i < len; i += n)
  {
    unsigned long  codepoint;
    int            gid;
    bmfont_width_t advance;

    n = bmfont_next_rune(bmfont, text + i, len - i, spacing,
                         &codepoint, &gid, &advance);

    /* stop before this glyph if x is in its left half; an exact midpoint
     * goes to the lower index */
    if (2 * (x - left) <= advance)
      break;

    left += advance;
  }

  if (index)
    *index = i;
  if (caret_x)
    *caret_x = bmfont_caret_x_for(left);
}

bmfont_width_t bmfont_caret_x(bmfont_t               *bmfont,
                              const char             *text,
                              int                     index,
                              const bmfont_spacing_t *spacing)
{
  bmfont_width_t left;
  int            i;
  int            n;

  assert(bmfont);
  assert(text || index == 0);
  assert(index >= 0);

  left = 0;
  for (i = 0; i < index; i += n)
  {
    unsigned long  codepoint;
    int            gid;
    bmfont_width_t advance;

    /* an index inside a rune measures to its start. Text past index may not
     * be readable, so a stray lead byte just before index looks the same. */
    if (rune_is_cut(text + i, index - i))
      break;

    n = bmfont_next_rune(bmfont, text + i, index - i, spacing,
                         &codepoint, &gid, &advance);
    left += advance;
  }

  return bmfont_caret_x_for(left);
}

void bmfont_draw_caret(bmfont_t      *bmfont,
                       screen_t      *scr,
                       colour_t       colour,
                       const point_t *pos)
{
  static const int overhang = 2; /* extra pixels beyond each end */

  int top;
  int height;

  assert(bmfont);
  assert(scr);
  assert(pos);

  top    = pos->y - bmfont->ascent - overhang;
  height = bmfont->ascent + 1 + 2 * overhang;

  /* I-beam: a stem from the top of the cell down to the baseline row,
   * inset by the overhang at both ends, with dots on its first and
   * last rows. At the text origin the left bars fall at x-1; clipping
   * copes. */
  screen_set_pixel(scr, pos->x - 1, top, colour);
  screen_set_pixel(scr, pos->x - 1, top + height - 1, colour);
  screen_fill_rect(scr, pos->x + 0, top + overhang / 2, SIZE2D(1, height - overhang), colour);
  screen_set_pixel(scr, pos->x + 1, top, colour);
  screen_set_pixel(scr, pos->x + 1, top + height - 1, colour);
}

/* -------------------------------------------------------------------------- */

/* bmfont_drawchar_<pixel format>_<width>w_<o/t>
 * where width is in bytes and o => opaque, t => transparent */
typedef void bmfont_drawchar_t(void          *vscreen,
                               const void    *vglyph,
                               int            top_skip,
                               int            right_skip,
                               int            shift,
                               int            stride,
                               int            charwidth,
                               int            charheight,
                               pixelfmt_any_t fg,
                               pixelfmt_any_t bg);

/* -------------------------------------------------------------------------- */

/* Draw a character, a maximum of one byte wide, to a p4 screen using an opaque
 * background. */
static void bmfont_drawchar_p4_1w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUT 0xFFBFFBBB for inner loop (F=fg, B=bg) */
  unsigned int tab = (fg * 0x11011000) | (bg * 0x00100111);

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;

    /* leading case */
    if (shift)
    {
      unsigned int px;

      px = (*scr2 & 0x0F) | ((row & (1u << (cw - 1))) ? fg : bg) << shift;
      *scr2++ = px;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case  7: *scr2++ = tab >> (((row >>  5) & 3) << 3);
    case  5: *scr2++ = tab >> (((row >>  3) & 3) << 3);
    case  3: *scr2++ = tab >> (((row >>  1) & 3) << 3);
    /* trailing case */
    case  1: *scr2 = (((row & (1u << 0)) ? fg : bg) << 0) | (*scr2 & 0xF0);
      break;

    case  8: *scr2++ = tab >> (((row >>  6) & 3) << 3);
    case  6: *scr2++ = tab >> (((row >>  4) & 3) << 3);
    case  4: *scr2++ = tab >> (((row >>  2) & 3) << 3);
    case  2: *scr2++ = tab >> (((row >>  0) & 3) << 3);
      break;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of one byte wide, to a p4 screen using a
 * transparent background. */
static void bmfont_drawchar_p4_1w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;

  NOT_USED(bg);

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUTs for inner loop */
  unsigned int fgtab = fg * 0x11011000;
  unsigned int bgtab =      0x00F00FFF;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;
    unsigned int   ts; /* tab shift */
    unsigned int   px;

    /* leading case */
    if (shift)
    {
      if (row & (1u << (cw - 1)))
        *scr2 = (*scr2 & 0x0F) | (fg << shift);
      scr2++;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case  7: ts = (((row >>  5) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  5: ts = (((row >>  3) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  3: ts = (((row >>  1) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    /* trailing case */
    case  1:
      if (row & (1u << 0))
        *scr2 = (fg << 0) | (*scr2 & 0xF0);
      break;

    case  8: ts = (((row >>  6) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  6: ts = (((row >>  4) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  4: ts = (((row >>  2) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  2: ts = (((row >>  0) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
      break;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to a p4 screen using an opaque
 * background. */
static void bmfont_drawchar_p4_2w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUT 0xFFBFFBBB for inner loop (F=fg, B=bg) */
  unsigned int tab = (fg * 0x11011000) | (bg * 0x00100111);

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;

    /* leading case */
    if (shift)
    {
      unsigned int px;

      px = (*scr2 & 0x0F) | ((row & (1u << (cw - 1))) ? fg : bg) << shift;
      *scr2++ = px;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case 15: *scr2++ = tab >> (((row >> 13) & 3) << 3);
    case 13: *scr2++ = tab >> (((row >> 11) & 3) << 3);
    case 11: *scr2++ = tab >> (((row >>  9) & 3) << 3);
    case  9: *scr2++ = tab >> (((row >>  7) & 3) << 3);
    case  7: *scr2++ = tab >> (((row >>  5) & 3) << 3);
    case  5: *scr2++ = tab >> (((row >>  3) & 3) << 3);
    case  3: *scr2++ = tab >> (((row >>  1) & 3) << 3);
    /* trailing case */
    case  1: *scr2 = (((row & (1u << 0)) ? fg : bg) << 0) | (*scr2 & 0xF0);
      break;

    case 16: *scr2++ = tab >> (((row >> 14) & 3) << 3);
    case 14: *scr2++ = tab >> (((row >> 12) & 3) << 3);
    case 12: *scr2++ = tab >> (((row >> 10) & 3) << 3);
    case 10: *scr2++ = tab >> (((row >>  8) & 3) << 3);
    case  8: *scr2++ = tab >> (((row >>  6) & 3) << 3);
    case  6: *scr2++ = tab >> (((row >>  4) & 3) << 3);
    case  4: *scr2++ = tab >> (((row >>  2) & 3) << 3);
    case  2: *scr2++ = tab >> (((row >>  0) & 3) << 3);
      break;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to a p4 screen using a
 * transparent background. */
static void bmfont_drawchar_p4_2w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;

  NOT_USED(bg);

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUTs for inner loop */
  unsigned int fgtab = fg * 0x11011000;
  unsigned int bgtab =      0x00F00FFF;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;
    unsigned int   ts; /* tab shift */
    unsigned int   px;

    /* leading case */
    if (shift)
    {
      if (row & (1u << (cw - 1)))
        *scr2 = (*scr2 & 0x0F) | (fg << shift);
      scr2++;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case 15: ts = (((row >> 13) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 13: ts = (((row >> 11) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 11: ts = (((row >>  9) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  9: ts = (((row >>  7) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  7: ts = (((row >>  5) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  5: ts = (((row >>  3) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  3: ts = (((row >>  1) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    /* trailing case */
    case  1:
      if (row & (1u << 0))
        *scr2 = (fg << 0) | (*scr2 & 0xF0);
      break;

    case 16: ts = (((row >> 14) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 14: ts = (((row >> 12) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 12: ts = (((row >> 10) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 10: ts = (((row >>  8) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  8: ts = (((row >>  6) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  6: ts = (((row >>  4) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  4: ts = (((row >>  2) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  2: ts = (((row >>  0) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
      break;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to a p4 screen using an opaque
 * background. */
static void bmfont_drawchar_p4_4w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUT 0xFFBFFBBB for inner loop (F=fg, B=bg) */
  unsigned int tab = (fg * 0x11011000) | (bg * 0x00100111);

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;

    /* leading case */
    if (shift)
    {
      unsigned int px;

      px = (*scr2 & 0x0F) | ((row & (1u << (cw - 1))) ? fg : bg) << shift;
      *scr2++ = px;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case 31: *scr2++ = tab >> (((row >> 29) & 3) << 3);
    case 29: *scr2++ = tab >> (((row >> 27) & 3) << 3);
    case 27: *scr2++ = tab >> (((row >> 25) & 3) << 3);
    case 25: *scr2++ = tab >> (((row >> 23) & 3) << 3);
    case 23: *scr2++ = tab >> (((row >> 21) & 3) << 3);
    case 21: *scr2++ = tab >> (((row >> 19) & 3) << 3);
    case 19: *scr2++ = tab >> (((row >> 17) & 3) << 3);
    case 17: *scr2++ = tab >> (((row >> 15) & 3) << 3);
    case 15: *scr2++ = tab >> (((row >> 13) & 3) << 3);
    case 13: *scr2++ = tab >> (((row >> 11) & 3) << 3);
    case 11: *scr2++ = tab >> (((row >>  9) & 3) << 3);
    case  9: *scr2++ = tab >> (((row >>  7) & 3) << 3);
    case  7: *scr2++ = tab >> (((row >>  5) & 3) << 3);
    case  5: *scr2++ = tab >> (((row >>  3) & 3) << 3);
    case  3: *scr2++ = tab >> (((row >>  1) & 3) << 3);
    /* trailing case */
    case  1: *scr2 = (((row & (1u << 0)) ? fg : bg) << 0) | (*scr2 & 0xF0);
      break;

    case 32: *scr2++ = tab >> (((row >> 30) & 3) << 3);
    case 30: *scr2++ = tab >> (((row >> 28) & 3) << 3);
    case 28: *scr2++ = tab >> (((row >> 26) & 3) << 3);
    case 26: *scr2++ = tab >> (((row >> 24) & 3) << 3);
    case 24: *scr2++ = tab >> (((row >> 22) & 3) << 3);
    case 22: *scr2++ = tab >> (((row >> 20) & 3) << 3);
    case 20: *scr2++ = tab >> (((row >> 18) & 3) << 3);
    case 18: *scr2++ = tab >> (((row >> 16) & 3) << 3);
    case 16: *scr2++ = tab >> (((row >> 14) & 3) << 3);
    case 14: *scr2++ = tab >> (((row >> 12) & 3) << 3);
    case 12: *scr2++ = tab >> (((row >> 10) & 3) << 3);
    case 10: *scr2++ = tab >> (((row >>  8) & 3) << 3);
    case  8: *scr2++ = tab >> (((row >>  6) & 3) << 3);
    case  6: *scr2++ = tab >> (((row >>  4) & 3) << 3);
    case  4: *scr2++ = tab >> (((row >>  2) & 3) << 3);
    case  2: *scr2++ = tab >> (((row >>  0) & 3) << 3);
      break;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to a p4 screen using a
 * transparent background. */
static void bmfont_drawchar_p4_4w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;

  NOT_USED(bg);

  assert(shift == 0 || shift == 4);
  assert(charwidth > 0);
  assert(charheight > 0);
  assert((unsigned int) fg < 16);
  assert((unsigned int) bg < 16);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr);

  /* build packed LUTs for inner loop */
  unsigned int fgtab = fg * 0x11011000;
  unsigned int bgtab =      0x00F00FFF;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    unsigned char *scr2 = scr;
    int            cw   = charwidth;
    unsigned int   ts; /* tab shift */
    unsigned int   px;

    /* leading case */
    if (shift)
    {
      if (row & (1u << (cw - 1)))
        *scr2 = (*scr2 & 0x0F) | (fg << shift);
      scr2++;
      cw--;
    }

    /* whole bytes */
    switch (cw)
    {
    case 31: ts = (((row >> 29) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 29: ts = (((row >> 27) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 27: ts = (((row >> 25) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 25: ts = (((row >> 23) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 23: ts = (((row >> 21) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 21: ts = (((row >> 19) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 19: ts = (((row >> 17) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 17: ts = (((row >> 15) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 15: ts = (((row >> 13) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 13: ts = (((row >> 11) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 11: ts = (((row >>  9) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  9: ts = (((row >>  7) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  7: ts = (((row >>  5) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  5: ts = (((row >>  3) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  3: ts = (((row >>  1) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    /* trailing case */
    case  1:
      if (row & (1u << 0))
        *scr2 = (fg << 0) | (*scr2 & 0xF0);
      break;

    case 32: ts = (((row >> 30) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 30: ts = (((row >> 28) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 28: ts = (((row >> 26) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 26: ts = (((row >> 24) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 24: ts = (((row >> 22) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 22: ts = (((row >> 20) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 20: ts = (((row >> 18) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 18: ts = (((row >> 16) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 16: ts = (((row >> 14) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 14: ts = (((row >> 12) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 12: ts = (((row >> 10) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case 10: ts = (((row >>  8) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  8: ts = (((row >>  6) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  6: ts = (((row >>  4) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  4: ts = (((row >>  2) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
    case  2: ts = (((row >>  0) & 3) << 3); px = (*scr2 & (bgtab >> ts)) | (fgtab >> ts); *scr2++ = px;
      break;
    }

    scr += stride;
  }
}

/* -------------------------------------------------------------------------- */

/* Plot one glyph row onto a p1 (1bpp) screen row. "row" is the glyph bits
 * already shifted down by right_skip, so bit (cw - 1) is the leftmost visible
 * pixel. "scr" points at the byte holding pixel column 0; "shift" (0..7) is
 * that pixel's bit offset from the byte's LSB, matching the LSB-first 1bpp
 * packing used elsewhere. When "opaque" is zero, clear glyph bits are left
 * untouched. */
static void bmfont_p1_plot_row(unsigned char *scr,
                               unsigned int   row,
                               int            cw,
                               int            shift,
                               pixelfmt_any_t fg,
                               pixelfmt_any_t bg,
                               int            opaque)
{
  int i;

  for (i = 0; i < cw; i++)
  {
    int            set;
    int            bitpos;
    unsigned char *p;
    int            b;

    set = (row >> (cw - 1 - i)) & 1;
    if (!set && !opaque)
      continue;

    bitpos = shift + i;
    p      = scr + (bitpos >> 3);
    b      = bitpos & 7;

    *p = (unsigned char) ((*p & ~(1 << b))
                        | (((set ? fg : bg) & 1) << b));
  }
}

/* As bmfont_p1_plot_row but for a p2 (2bpp) screen row: two bits per pixel,
 * "shift" is a bit offset (0, 2, 4 or 6) and pixel column i lands at bit-pair
 * (shift + 2 * i), LSB-first within the byte. */
static void bmfont_p2_plot_row(unsigned char *scr,
                               unsigned int   row,
                               int            cw,
                               int            shift,
                               pixelfmt_any_t fg,
                               pixelfmt_any_t bg,
                               int            opaque)
{
  int i;

  for (i = 0; i < cw; i++)
  {
    int            set;
    int            bitpos;
    unsigned char *p;
    int            b;

    set = (row >> (cw - 1 - i)) & 1;
    if (!set && !opaque)
      continue;

    bitpos = shift + (i << 1);
    p      = scr + (bitpos >> 3);
    b      = bitpos & 7;

    *p = (unsigned char) ((*p & ~(3 << b))
                        | (((set ? fg : bg) & 3) << b));
  }
}

/* Draw a character to a p1 screen. One helper covers 1- and 2-byte glyph rows
 * and both opaque and transparent backgrounds -- the p1 inner loop is a plain
 * per-pixel bit write, so the LUT-driven width unrolling the p4 path needs
 * buys nothing here. */
static void bmfont_drawchar_p1_1w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p1_1w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

static void bmfont_drawchar_p1_2w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p1_2w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

static void bmfont_drawchar_p1_4w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p1_4w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = *gly++ >> right_skip;

    bmfont_p1_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

/* -------------------------------------------------------------------------- */

static void bmfont_drawchar_p2_1w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p2_1w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

static void bmfont_drawchar_p2_2w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p2_2w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = (unsigned int) *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

static void bmfont_drawchar_p2_4w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 1);
    scr += stride;
  }
}

static void bmfont_drawchar_p2_4w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  assert(charwidth > 0);
  assert(charheight > 0);

  gly   += top_skip;
  stride = rowbytes;

  while (charheight--)
  {
    unsigned int row = *gly++ >> right_skip;

    bmfont_p2_plot_row(scr, row, charwidth, shift, fg, bg, 0);
    scr += stride;
  }
}

/* -------------------------------------------------------------------------- */

/* Draw a character, a maximum of one byte wide, to any 8888 screen using an
 * opaque background. */
static void bmfont_drawchar_any8888_1w_o(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t *scr = vscreen;
  const unsigned char *gly = vglyph;

  NOT_USED(shift);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 1 byte wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 8: *scr++ = (row & (1u << 7)) ? fg : bg; /* fallthrough! */
      case 7: *scr++ = (row & (1u << 6)) ? fg : bg;
      case 6: *scr++ = (row & (1u << 5)) ? fg : bg;
      case 5: *scr++ = (row & (1u << 4)) ? fg : bg;
      case 4: *scr++ = (row & (1u << 3)) ? fg : bg;
      case 3: *scr++ = (row & (1u << 2)) ? fg : bg;
      case 2: *scr++ = (row & (1u << 1)) ? fg : bg;
      case 1: *scr++ = (row & (1u << 0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of one byte wide, to any 8888 screen using a
 * transparent background. */
static void bmfont_drawchar_any8888_1w_t(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t *scr = vscreen;
  const unsigned char *gly = vglyph;

  NOT_USED(shift);
  NOT_USED(bg);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 1 byte wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 8: if (row & (1u << 7)) *scr = fg; scr++; /* fallthrough! */
      case 7: if (row & (1u << 6)) *scr = fg; scr++;
      case 6: if (row & (1u << 5)) *scr = fg; scr++;
      case 5: if (row & (1u << 4)) *scr = fg; scr++;
      case 4: if (row & (1u << 3)) *scr = fg; scr++;
      case 3: if (row & (1u << 2)) *scr = fg; scr++;
      case 2: if (row & (1u << 1)) *scr = fg; scr++;
      case 1: if (row & (1u << 0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to any 8888 screen using an
 * opaque background. */
static void bmfont_drawchar_any8888_2w_o(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t  *scr = vscreen;
  const unsigned short *gly = vglyph;

  NOT_USED(shift);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 16: *scr++ = (row & (1u << 15)) ? fg : bg; /* fallthrough! */
      case 15: *scr++ = (row & (1u << 14)) ? fg : bg;
      case 14: *scr++ = (row & (1u << 13)) ? fg : bg;
      case 13: *scr++ = (row & (1u << 12)) ? fg : bg;
      case 12: *scr++ = (row & (1u << 11)) ? fg : bg;
      case 11: *scr++ = (row & (1u << 10)) ? fg : bg;
      case 10: *scr++ = (row & (1u <<  9)) ? fg : bg;
      case  9: *scr++ = (row & (1u <<  8)) ? fg : bg;
      case  8: *scr++ = (row & (1u <<  7)) ? fg : bg;
      case  7: *scr++ = (row & (1u <<  6)) ? fg : bg;
      case  6: *scr++ = (row & (1u <<  5)) ? fg : bg;
      case  5: *scr++ = (row & (1u <<  4)) ? fg : bg;
      case  4: *scr++ = (row & (1u <<  3)) ? fg : bg;
      case  3: *scr++ = (row & (1u <<  2)) ? fg : bg;
      case  2: *scr++ = (row & (1u <<  1)) ? fg : bg;
      case  1: *scr++ = (row & (1u <<  0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to any 8888 screen using a
 * transparent background. */
static void bmfont_drawchar_any8888_2w_t(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t  *scr = vscreen;
  const unsigned short *gly = vglyph;

  NOT_USED(shift);
  NOT_USED(bg);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 16: if (row & (1u << 15)) *scr = fg; scr++; /* fallthrough! */
      case 15: if (row & (1u << 14)) *scr = fg; scr++;
      case 14: if (row & (1u << 13)) *scr = fg; scr++;
      case 13: if (row & (1u << 12)) *scr = fg; scr++;
      case 12: if (row & (1u << 11)) *scr = fg; scr++;
      case 11: if (row & (1u << 10)) *scr = fg; scr++;
      case 10: if (row & (1u <<  9)) *scr = fg; scr++;
      case  9: if (row & (1u <<  8)) *scr = fg; scr++;
      case  8: if (row & (1u <<  7)) *scr = fg; scr++;
      case  7: if (row & (1u <<  6)) *scr = fg; scr++;
      case  6: if (row & (1u <<  5)) *scr = fg; scr++;
      case  5: if (row & (1u <<  4)) *scr = fg; scr++;
      case  4: if (row & (1u <<  3)) *scr = fg; scr++;
      case  3: if (row & (1u <<  2)) *scr = fg; scr++;
      case  2: if (row & (1u <<  1)) *scr = fg; scr++;
      case  1: if (row & (1u <<  0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to any 8888 screen using an
 * opaque background. */
static void bmfont_drawchar_any8888_4w_o(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t *scr = vscreen;
  const unsigned int  *gly = vglyph;

  NOT_USED(shift);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 32: *scr++ = (row & (1u << 31)) ? fg : bg; /* fallthrough! */
      case 31: *scr++ = (row & (1u << 30)) ? fg : bg;
      case 30: *scr++ = (row & (1u << 29)) ? fg : bg;
      case 29: *scr++ = (row & (1u << 28)) ? fg : bg;
      case 28: *scr++ = (row & (1u << 27)) ? fg : bg;
      case 27: *scr++ = (row & (1u << 26)) ? fg : bg;
      case 26: *scr++ = (row & (1u << 25)) ? fg : bg;
      case 25: *scr++ = (row & (1u << 24)) ? fg : bg;
      case 24: *scr++ = (row & (1u << 23)) ? fg : bg;
      case 23: *scr++ = (row & (1u << 22)) ? fg : bg;
      case 22: *scr++ = (row & (1u << 21)) ? fg : bg;
      case 21: *scr++ = (row & (1u << 20)) ? fg : bg;
      case 20: *scr++ = (row & (1u << 19)) ? fg : bg;
      case 19: *scr++ = (row & (1u << 18)) ? fg : bg;
      case 18: *scr++ = (row & (1u << 17)) ? fg : bg;
      case 17: *scr++ = (row & (1u << 16)) ? fg : bg;
      case 16: *scr++ = (row & (1u << 15)) ? fg : bg;
      case 15: *scr++ = (row & (1u << 14)) ? fg : bg;
      case 14: *scr++ = (row & (1u << 13)) ? fg : bg;
      case 13: *scr++ = (row & (1u << 12)) ? fg : bg;
      case 12: *scr++ = (row & (1u << 11)) ? fg : bg;
      case 11: *scr++ = (row & (1u << 10)) ? fg : bg;
      case 10: *scr++ = (row & (1u <<  9)) ? fg : bg;
      case  9: *scr++ = (row & (1u <<  8)) ? fg : bg;
      case  8: *scr++ = (row & (1u <<  7)) ? fg : bg;
      case  7: *scr++ = (row & (1u <<  6)) ? fg : bg;
      case  6: *scr++ = (row & (1u <<  5)) ? fg : bg;
      case  5: *scr++ = (row & (1u <<  4)) ? fg : bg;
      case  4: *scr++ = (row & (1u <<  3)) ? fg : bg;
      case  3: *scr++ = (row & (1u <<  2)) ? fg : bg;
      case  2: *scr++ = (row & (1u <<  1)) ? fg : bg;
      case  1: *scr++ = (row & (1u <<  0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to any 8888 screen using a
 * transparent background. */
static void bmfont_drawchar_any8888_4w_t(void          *vscreen,
                                         const void    *vglyph,
                                         int            top_skip,
                                         int            right_skip,
                                         int            shift,
                                         int            rowbytes,
                                         int            charwidth,
                                         int            charheight,
                                         pixelfmt_any_t fg,
                                         pixelfmt_any_t bg)
{
  pixelfmt_bgrx8888_t *scr = vscreen;
  const unsigned int  *gly = vglyph;

  NOT_USED(shift);
  NOT_USED(bg);

  gly += top_skip;

  /* adjust stride */
  int stride = rowbytes / sizeof(*scr) - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 32: if (row & (1u << 31)) *scr = fg; scr++; /* fallthrough! */
      case 31: if (row & (1u << 30)) *scr = fg; scr++;
      case 30: if (row & (1u << 29)) *scr = fg; scr++;
      case 29: if (row & (1u << 28)) *scr = fg; scr++;
      case 28: if (row & (1u << 27)) *scr = fg; scr++;
      case 27: if (row & (1u << 26)) *scr = fg; scr++;
      case 26: if (row & (1u << 25)) *scr = fg; scr++;
      case 25: if (row & (1u << 24)) *scr = fg; scr++;
      case 24: if (row & (1u << 23)) *scr = fg; scr++;
      case 23: if (row & (1u << 22)) *scr = fg; scr++;
      case 22: if (row & (1u << 21)) *scr = fg; scr++;
      case 21: if (row & (1u << 20)) *scr = fg; scr++;
      case 20: if (row & (1u << 19)) *scr = fg; scr++;
      case 19: if (row & (1u << 18)) *scr = fg; scr++;
      case 18: if (row & (1u << 17)) *scr = fg; scr++;
      case 17: if (row & (1u << 16)) *scr = fg; scr++;
      case 16: if (row & (1u << 15)) *scr = fg; scr++;
      case 15: if (row & (1u << 14)) *scr = fg; scr++;
      case 14: if (row & (1u << 13)) *scr = fg; scr++;
      case 13: if (row & (1u << 12)) *scr = fg; scr++;
      case 12: if (row & (1u << 11)) *scr = fg; scr++;
      case 11: if (row & (1u << 10)) *scr = fg; scr++;
      case 10: if (row & (1u <<  9)) *scr = fg; scr++;
      case  9: if (row & (1u <<  8)) *scr = fg; scr++;
      case  8: if (row & (1u <<  7)) *scr = fg; scr++;
      case  7: if (row & (1u <<  6)) *scr = fg; scr++;
      case  6: if (row & (1u <<  5)) *scr = fg; scr++;
      case  5: if (row & (1u <<  4)) *scr = fg; scr++;
      case  4: if (row & (1u <<  3)) *scr = fg; scr++;
      case  3: if (row & (1u <<  2)) *scr = fg; scr++;
      case  2: if (row & (1u <<  1)) *scr = fg; scr++;
      case  1: if (row & (1u <<  0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of one byte wide, to a p8 screen using an
 * opaque background. */
static void bmfont_drawchar_p8_1w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  NOT_USED(shift);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 1 byte wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 8: *scr++ = (row & (1u << 7)) ? fg : bg; /* fallthrough! */
      case 7: *scr++ = (row & (1u << 6)) ? fg : bg;
      case 6: *scr++ = (row & (1u << 5)) ? fg : bg;
      case 5: *scr++ = (row & (1u << 4)) ? fg : bg;
      case 4: *scr++ = (row & (1u << 3)) ? fg : bg;
      case 3: *scr++ = (row & (1u << 2)) ? fg : bg;
      case 2: *scr++ = (row & (1u << 1)) ? fg : bg;
      case 1: *scr++ = (row & (1u << 0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of one byte wide, to a p8 screen using a
 * transparent background. */
static void bmfont_drawchar_p8_1w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char       *scr = vscreen;
  const unsigned char *gly = vglyph;
  int                  stride;

  NOT_USED(shift);
  NOT_USED(bg);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 1 byte wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 8: if (row & (1u << 7)) *scr = fg; scr++; /* fallthrough! */
      case 7: if (row & (1u << 6)) *scr = fg; scr++;
      case 6: if (row & (1u << 5)) *scr = fg; scr++;
      case 5: if (row & (1u << 4)) *scr = fg; scr++;
      case 4: if (row & (1u << 3)) *scr = fg; scr++;
      case 3: if (row & (1u << 2)) *scr = fg; scr++;
      case 2: if (row & (1u << 1)) *scr = fg; scr++;
      case 1: if (row & (1u << 0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to a p8 screen using an
 * opaque background. */
static void bmfont_drawchar_p8_2w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  NOT_USED(shift);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 16: *scr++ = (row & (1u << 15)) ? fg : bg; /* fallthrough! */
      case 15: *scr++ = (row & (1u << 14)) ? fg : bg;
      case 14: *scr++ = (row & (1u << 13)) ? fg : bg;
      case 13: *scr++ = (row & (1u << 12)) ? fg : bg;
      case 12: *scr++ = (row & (1u << 11)) ? fg : bg;
      case 11: *scr++ = (row & (1u << 10)) ? fg : bg;
      case 10: *scr++ = (row & (1u <<  9)) ? fg : bg;
      case  9: *scr++ = (row & (1u <<  8)) ? fg : bg;
      case  8: *scr++ = (row & (1u <<  7)) ? fg : bg;
      case  7: *scr++ = (row & (1u <<  6)) ? fg : bg;
      case  6: *scr++ = (row & (1u <<  5)) ? fg : bg;
      case  5: *scr++ = (row & (1u <<  4)) ? fg : bg;
      case  4: *scr++ = (row & (1u <<  3)) ? fg : bg;
      case  3: *scr++ = (row & (1u <<  2)) ? fg : bg;
      case  2: *scr++ = (row & (1u <<  1)) ? fg : bg;
      case  1: *scr++ = (row & (1u <<  0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of two bytes wide, to a p8 screen using a
 * transparent background. */
static void bmfont_drawchar_p8_2w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char        *scr = vscreen;
  const unsigned short *gly = vglyph;
  int                   stride;

  NOT_USED(shift);
  NOT_USED(bg);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 2 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 16: if (row & (1u << 15)) *scr = fg; scr++; /* fallthrough! */
      case 15: if (row & (1u << 14)) *scr = fg; scr++;
      case 14: if (row & (1u << 13)) *scr = fg; scr++;
      case 13: if (row & (1u << 12)) *scr = fg; scr++;
      case 12: if (row & (1u << 11)) *scr = fg; scr++;
      case 11: if (row & (1u << 10)) *scr = fg; scr++;
      case 10: if (row & (1u <<  9)) *scr = fg; scr++;
      case  9: if (row & (1u <<  8)) *scr = fg; scr++;
      case  8: if (row & (1u <<  7)) *scr = fg; scr++;
      case  7: if (row & (1u <<  6)) *scr = fg; scr++;
      case  6: if (row & (1u <<  5)) *scr = fg; scr++;
      case  5: if (row & (1u <<  4)) *scr = fg; scr++;
      case  4: if (row & (1u <<  3)) *scr = fg; scr++;
      case  3: if (row & (1u <<  2)) *scr = fg; scr++;
      case  2: if (row & (1u <<  1)) *scr = fg; scr++;
      case  1: if (row & (1u <<  0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to a p8 screen using an
 * opaque background. */
static void bmfont_drawchar_p8_4w_o(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  NOT_USED(shift);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 32: *scr++ = (row & (1u << 31)) ? fg : bg; /* fallthrough! */
      case 31: *scr++ = (row & (1u << 30)) ? fg : bg;
      case 30: *scr++ = (row & (1u << 29)) ? fg : bg;
      case 29: *scr++ = (row & (1u << 28)) ? fg : bg;
      case 28: *scr++ = (row & (1u << 27)) ? fg : bg;
      case 27: *scr++ = (row & (1u << 26)) ? fg : bg;
      case 26: *scr++ = (row & (1u << 25)) ? fg : bg;
      case 25: *scr++ = (row & (1u << 24)) ? fg : bg;
      case 24: *scr++ = (row & (1u << 23)) ? fg : bg;
      case 23: *scr++ = (row & (1u << 22)) ? fg : bg;
      case 22: *scr++ = (row & (1u << 21)) ? fg : bg;
      case 21: *scr++ = (row & (1u << 20)) ? fg : bg;
      case 20: *scr++ = (row & (1u << 19)) ? fg : bg;
      case 19: *scr++ = (row & (1u << 18)) ? fg : bg;
      case 18: *scr++ = (row & (1u << 17)) ? fg : bg;
      case 17: *scr++ = (row & (1u << 16)) ? fg : bg;
      case 16: *scr++ = (row & (1u << 15)) ? fg : bg;
      case 15: *scr++ = (row & (1u << 14)) ? fg : bg;
      case 14: *scr++ = (row & (1u << 13)) ? fg : bg;
      case 13: *scr++ = (row & (1u << 12)) ? fg : bg;
      case 12: *scr++ = (row & (1u << 11)) ? fg : bg;
      case 11: *scr++ = (row & (1u << 10)) ? fg : bg;
      case 10: *scr++ = (row & (1u <<  9)) ? fg : bg;
      case  9: *scr++ = (row & (1u <<  8)) ? fg : bg;
      case  8: *scr++ = (row & (1u <<  7)) ? fg : bg;
      case  7: *scr++ = (row & (1u <<  6)) ? fg : bg;
      case  6: *scr++ = (row & (1u <<  5)) ? fg : bg;
      case  5: *scr++ = (row & (1u <<  4)) ? fg : bg;
      case  4: *scr++ = (row & (1u <<  3)) ? fg : bg;
      case  3: *scr++ = (row & (1u <<  2)) ? fg : bg;
      case  2: *scr++ = (row & (1u <<  1)) ? fg : bg;
      case  1: *scr++ = (row & (1u <<  0)) ? fg : bg;
    }

    scr += stride;
  }
}

/* Draw a character, a maximum of four bytes wide, to a p8 screen using a
 * transparent background. */
static void bmfont_drawchar_p8_4w_t(void          *vscreen,
                                    const void    *vglyph,
                                    int            top_skip,
                                    int            right_skip,
                                    int            shift,
                                    int            rowbytes,
                                    int            charwidth,
                                    int            charheight,
                                    pixelfmt_any_t fg,
                                    pixelfmt_any_t bg)
{
  unsigned char      *scr = vscreen;
  const unsigned int *gly = vglyph;
  int                 stride;

  NOT_USED(shift);
  NOT_USED(bg);

  gly    += top_skip;
  stride = rowbytes - charwidth;

  while (charheight--)
  {
    unsigned int row = *gly++; /* 4 bytes wide font data */
    row >>= right_skip; /* compensate when right hand clipping */

    switch (charwidth) /* jump table test */
    {
      case 32: if (row & (1u << 31)) *scr = fg; scr++; /* fallthrough! */
      case 31: if (row & (1u << 30)) *scr = fg; scr++;
      case 30: if (row & (1u << 29)) *scr = fg; scr++;
      case 29: if (row & (1u << 28)) *scr = fg; scr++;
      case 28: if (row & (1u << 27)) *scr = fg; scr++;
      case 27: if (row & (1u << 26)) *scr = fg; scr++;
      case 26: if (row & (1u << 25)) *scr = fg; scr++;
      case 25: if (row & (1u << 24)) *scr = fg; scr++;
      case 24: if (row & (1u << 23)) *scr = fg; scr++;
      case 23: if (row & (1u << 22)) *scr = fg; scr++;
      case 22: if (row & (1u << 21)) *scr = fg; scr++;
      case 21: if (row & (1u << 20)) *scr = fg; scr++;
      case 20: if (row & (1u << 19)) *scr = fg; scr++;
      case 19: if (row & (1u << 18)) *scr = fg; scr++;
      case 18: if (row & (1u << 17)) *scr = fg; scr++;
      case 17: if (row & (1u << 16)) *scr = fg; scr++;
      case 16: if (row & (1u << 15)) *scr = fg; scr++;
      case 15: if (row & (1u << 14)) *scr = fg; scr++;
      case 14: if (row & (1u << 13)) *scr = fg; scr++;
      case 13: if (row & (1u << 12)) *scr = fg; scr++;
      case 12: if (row & (1u << 11)) *scr = fg; scr++;
      case 11: if (row & (1u << 10)) *scr = fg; scr++;
      case 10: if (row & (1u <<  9)) *scr = fg; scr++;
      case  9: if (row & (1u <<  8)) *scr = fg; scr++;
      case  8: if (row & (1u <<  7)) *scr = fg; scr++;
      case  7: if (row & (1u <<  6)) *scr = fg; scr++;
      case  6: if (row & (1u <<  5)) *scr = fg; scr++;
      case  5: if (row & (1u <<  4)) *scr = fg; scr++;
      case  4: if (row & (1u <<  3)) *scr = fg; scr++;
      case  3: if (row & (1u <<  2)) *scr = fg; scr++;
      case  2: if (row & (1u <<  1)) *scr = fg; scr++;
      case  1: if (row & (1u <<  0)) *scr = fg; scr++;
    }

    scr += stride;
  }
}

/* -------------------------------------------------------------------------- */

/* Draw a character to a 16bpp screen (rgb565 or rgbx5551: the pixel value is
 * already native, so the format doesn't matter here). One macro makes the
 * opaque and transparent variants for each glyph row width; a loop instead of
 * the jump tables above, as the 16bpp path isn't speed-critical. */
#define BMFONT_DRAWCHAR_16(NAME, GLYTYPE, OPAQUE)                            \
static void NAME(void          *vscreen,                                     \
                 const void    *vglyph,                                      \
                 int            top_skip,                                    \
                 int            right_skip,                                  \
                 int            shift,                                       \
                 int            rowbytes,                                    \
                 int            charwidth,                                   \
                 int            charheight,                                  \
                 pixelfmt_any_t fg,                                          \
                 pixelfmt_any_t bg)                                          \
{                                                                            \
  unsigned short *scr = vscreen;                                             \
  const GLYTYPE  *gly = vglyph;                                              \
  int             stride;                                                    \
  unsigned int    row;                                                       \
  int             bit;                                                       \
                                                                             \
  NOT_USED(shift);                                                           \
                                                                             \
  gly += top_skip;                                                           \
  stride = rowbytes / (int) sizeof(*scr) - charwidth;                        \
                                                                             \
  while (charheight--)                                                       \
  {                                                                          \
    row = *gly++;                                                            \
    row >>= right_skip;                                                      \
                                                                             \
    for (bit = charwidth - 1; bit >= 0; bit--)                               \
    {                                                                        \
      if (row & (1u << bit))                                                 \
        *scr = (unsigned short) fg;                                          \
      else if (OPAQUE)                                                       \
        *scr = (unsigned short) bg;                                          \
      scr++;                                                                 \
    }                                                                        \
                                                                             \
    scr += stride;                                                           \
  }                                                                          \
}

BMFONT_DRAWCHAR_16(bmfont_drawchar_16_1w_o, unsigned char,  1)
BMFONT_DRAWCHAR_16(bmfont_drawchar_16_1w_t, unsigned char,  0)
BMFONT_DRAWCHAR_16(bmfont_drawchar_16_2w_o, unsigned short, 1)
BMFONT_DRAWCHAR_16(bmfont_drawchar_16_2w_t, unsigned short, 0)
BMFONT_DRAWCHAR_16(bmfont_drawchar_16_4w_o, unsigned int,   1)
BMFONT_DRAWCHAR_16(bmfont_drawchar_16_4w_t, unsigned int,   0)

#undef BMFONT_DRAWCHAR_16

/* Draw a run of text whose glyphs all come from bmfont, which is either owner
 * or owner's fallback. owner, the font the caller is drawing in, sets the
 * advances. */
static result_t bmfont_draw_run(bmfont_t               *bmfont,
                                bmfont_t               *owner,
                                screen_t               *scr,
                                const char             *text,
                                int                     len,
                                colour_t                fg,
                                colour_t                bg,
                                const bmfont_spacing_t *spacing,
                                const point_t          *pos,
                                point_t                *end_pos)
{
  static bmfont_drawchar_t *const drawfns[6][3][2] =
  {
    { /* pixelfmt_p1 */
      { bmfont_drawchar_p1_1w_o,      bmfont_drawchar_p1_1w_t      },
      { bmfont_drawchar_p1_2w_o,      bmfont_drawchar_p1_2w_t      },
      { bmfont_drawchar_p1_4w_o,      bmfont_drawchar_p1_4w_t      },
    },
    { /* pixelfmt_p2 */
      { bmfont_drawchar_p2_1w_o,      bmfont_drawchar_p2_1w_t      },
      { bmfont_drawchar_p2_2w_o,      bmfont_drawchar_p2_2w_t      },
      { bmfont_drawchar_p2_4w_o,      bmfont_drawchar_p2_4w_t      },
    },
    { /* pixelfmt_p4 */
      { bmfont_drawchar_p4_1w_o,      bmfont_drawchar_p4_1w_t      },
      { bmfont_drawchar_p4_2w_o,      bmfont_drawchar_p4_2w_t      },
      { bmfont_drawchar_p4_4w_o,      bmfont_drawchar_p4_4w_t      },
    },
    { /* pixelfmt_p8 / pixelfmt_y8 */
      { bmfont_drawchar_p8_1w_o,      bmfont_drawchar_p8_1w_t      },
      { bmfont_drawchar_p8_2w_o,      bmfont_drawchar_p8_2w_t      },
      { bmfont_drawchar_p8_4w_o,      bmfont_drawchar_p8_4w_t      },
    },
    { /* pixelfmt_{bgra,bgrx,rgba,rgbx}8888 */
      { bmfont_drawchar_any8888_1w_o, bmfont_drawchar_any8888_1w_t },
      { bmfont_drawchar_any8888_2w_o, bmfont_drawchar_any8888_2w_t },
      { bmfont_drawchar_any8888_4w_o, bmfont_drawchar_any8888_4w_t },
    },
    { /* pixelfmt_rgb565 / pixelfmt_rgbx5551 */
      { bmfont_drawchar_16_1w_o,      bmfont_drawchar_16_1w_t      },
      { bmfont_drawchar_16_2w_o,      bmfont_drawchar_16_2w_t      },
      { bmfont_drawchar_16_4w_o,      bmfont_drawchar_16_4w_t      },
    },
  };

  /* glyphrowbytes 1/2/4 maps to drawfns column 0/1/2; -1 flags an invalid value */
  static const int rowbytes_to_idx[5] = { -1, 0, 1, -1, 2 };

  bmfont_drawchar_t *drawfn;
  box_t              scrclip;
  box_t              drawbox;
  box_t              drawclip;
  point_t            top;

  unsigned int bgalpha = colour_get_alpha(&bg);

  /* pos is the baseline; glyph cells are drawn from their top, ascent above
   * the baseline */
  top = POINT(pos->x, pos->y - bmfont->ascent);

  {
    int fmt_idx;
    int rb_idx;

    switch (scr->format)
    {
    case pixelfmt_p1:       fmt_idx = 0; break;
    case pixelfmt_p2:       fmt_idx = 1; break;
    case pixelfmt_p4:       fmt_idx = 2; break;
    case pixelfmt_p8:
    case pixelfmt_y8:       fmt_idx = 3; break; /* both a byte a pixel */
    case pixelfmt_bgra8888:
    case pixelfmt_bgrx8888:
    case pixelfmt_rgba8888:
    case pixelfmt_rgbx8888: fmt_idx = 4; break;
    case pixelfmt_rgb565:
    case pixelfmt_rgbx5551: fmt_idx = 5; break;
    default: assert(0); return result_NOT_SUPPORTED;
    }

    rb_idx = (bmfont->glyphrowbytes > 4) ? -1 : rowbytes_to_idx[bmfont->glyphrowbytes];
    if (rb_idx < 0) { assert(0); return result_NOT_SUPPORTED; }

    drawfn = drawfns[fmt_idx][rb_idx][bgalpha < 255];
  }

  if (screen_get_clip(scr, &scrclip))
    return result_OK; /* invalid clipped screen */

  {
    int extra_per_char;
    int widest;

    extra_per_char = spacing ?
      MAX(spacing->letter_spacing + spacing->word_spacing, 0) : 0;
    widest         = (int) MAX(bmfont->charwidth, owner->charwidth);

    drawbox.x0 = top.x;
    drawbox.y0 = top.y;
    drawbox.x1 = top.x + (widest + extra_per_char) * len; /* worst-case estimate */
    drawbox.y1 = top.y + bmfont->charheight;
  }

  if (!box_intersects(&scrclip, &drawbox))
  {
    /* nothing to paint, but callers that chain draws by feeding this
     * call's end_pos in as the next call's pos (e.g. drawing a line as
     * several separately-coloured runs) still need the correct advance,
     * or the run after this one starts from a stale x and every
     * following run on the line shifts left by this run's width */
    if (end_pos)
      *end_pos = POINT(pos->x + bmfont_text_width(owner, text, len, spacing),
                       pos->y);

    return result_OK; /* not visible */
  }

  box_clipped(&scrclip, &drawbox, &drawclip); /* note: drawclip isn't a proper box */

  int            left_skip         = drawclip.x0;
  int            top_skip          = drawclip.y0;
  /* note: drawclip.x1 doesn't get used */
  int            bottom_skip       = drawclip.y1;

  /* ensure that any computed positions are inside the clip box */
  unsigned int   clamped_pos_x     = CLAMP(top.x, scrclip.x0, scrclip.x1 - 1);
  unsigned int   clamped_pos_y     = CLAMP(top.y, scrclip.y0, scrclip.y1 - 1);

  int            log2bpp           = pixelfmt_log2bpp(scr->format);
  unsigned char *screen            = (unsigned char *) scr->base + clamped_pos_y * scr->rowbytes + ((clamped_pos_x << log2bpp) >> 3);
  int            log2pixperb       = MAX(0, 3 - log2bpp); /* log2 pixels per byte */
  int            shift             = (clamped_pos_x & ((1 << log2pixperb) - 1)) << log2bpp;

  int            rowbytes          = scr->rowbytes;
  int            charwidth         = bmfont->charwidth;
  int            charheight        = bmfont->charheight;
  int            clippedcharheight = charheight - top_skip - bottom_skip;
  int            glyphbytes        = bmfont->glyphrowbytes * charheight;
  pixelfmt_any_t nativefg          = colour_to_pixel(scr->palette, scr->palette ? 1 << (1 << log2bpp) : 0, fg, scr->format);
  pixelfmt_any_t nativebg          = colour_to_pixel(scr->palette, scr->palette ? 1 << (1 << log2bpp) : 0, bg, scr->format);
  int            remaining         = scrclip.x1 - clamped_pos_x; /* in pixels */

  int            x                 = pos->x;

  /* box_intersects said something is visible, but a glyph can still be fully
   * clipped vertically at a boundary. drawfn's `while (charheight--)` would
   * then run ~INT_MAX times, so bail rather than trust the assert alone. */
  assert(clippedcharheight > 0);
  if (clippedcharheight <= 0)
  {
    if (end_pos)
      *end_pos = POINT(pos->x, pos->y);
    return result_OK;
  }

  while (len > 0)
  {
    int            n;
    unsigned long  codepoint;
    int            gid;
    bmfont_width_t advance;
    const void    *glyph;

    n     = bmfont_next_rune(owner, text, len, spacing,
                             &codepoint, &gid, &advance);
    text += n;
    len  -= n;

    /* unmapped control characters draw nothing and advance nothing --
     * matching bmfont_measure */
    if (gid < 0)
      continue;

    x += advance;

    /* skip characters until we can plot */
    if (left_skip > advance)
    {
      left_skip -= advance;
      continue;
    }

    /* draw: the glyph cell itself, then any leftover advance (letter
     * spacing, or monospace padding) as a second, glyph-less segment of
     * the same width the drawfn already knows how to paint as pure
     * background (opaque) or leave untouched (transparent) -- a row of
     * zero bits reads as "no ink" either way. */
    {
      static const unsigned char zero_glyph[128] = { 0 };

      int cellwidth;
      int cellpad;
      int clippedcellwidth;

      glyph     = (unsigned char *) bmfont->glyphs + gid * glyphbytes;
      cellwidth = MIN(advance, charwidth);
      cellpad   = advance - cellwidth;

      clippedcellwidth = MIN(remaining, cellwidth - left_skip); /* in pixels */

      if (clippedcellwidth > 0)
      {
        int right_skip = charwidth - left_skip - clippedcellwidth;

        drawfn(screen, glyph,
               top_skip, right_skip,
               shift, rowbytes,
               clippedcellwidth, clippedcharheight,
               nativefg, nativebg);

        if ((remaining -= clippedcellwidth) <= 0)
          break; /* stop drawing */

        {
          int pixelsused_bits = clippedcellwidth << log2bpp;
          int nbits           = shift + pixelsused_bits;
          screen = (unsigned char *) screen + (nbits >> 3);
          shift  = nbits & 7;
        }

        left_skip = 0;
      }
      else
      {
        /* still entirely left-clipped: the visible clip is narrower than
         * this character's remaining left-clip amount. Skip it exactly
         * like the whole-character skip above, without touching
         * "remaining" or the screen pointer/shift, since nothing of it
         * was drawn. */
        left_skip -= cellwidth;
      }

      if (cellpad > 0 && left_skip < cellpad)
      {
        int clippedspacing = MIN(remaining, cellpad - left_skip);

        if (clippedspacing > 0)
        {
          assert((size_t) clippedcharheight * bmfont->glyphrowbytes <=
                 sizeof(zero_glyph));

          drawfn(screen, zero_glyph,
                 top_skip, 0,
                 shift, rowbytes,
                 clippedspacing, clippedcharheight,
                 nativefg, nativebg);

          if ((remaining -= clippedspacing) <= 0)
            break; /* stop drawing */

          {
            int pixelsused_bits = clippedspacing << log2bpp;
            int nbits           = shift + pixelsused_bits;
            screen = (unsigned char *) screen + (nbits >> 3);
            shift  = nbits & 7;
          }
        }

        left_skip = 0;
      }
      else if (cellpad > 0)
      {
        left_skip -= cellpad;
      }
    }
  }

  if (end_pos)
    *end_pos = POINT(x + bmfont_text_width(owner, text, len, spacing),
                     pos->y); /* add any text left undrawn */

  return result_OK;
}

/* The length of the run at the start of text whose glyphs all come from the
 * same font, which is returned in font. */
static int bmfont_run_length(bmfont_t   *bmfont,
                             const char *text,
                             int         len,
                             bmfont_t  **font)
{
  int i;
  int n;

  *font = bmfont;
  for (i = 0; i < len; i += n)
  {
    bmfont_t *f;

    f = bmfont;
    n = 1;
    if ((unsigned char) text[i] >= NELEMS(bmfont->ascii))
    {
      unsigned long codepoint;
      int           gid;

      n = utf8_decode(text + i, len - i, &codepoint);
      f = bmfont_resolve(bmfont, codepoint, &gid);
    }

    if (i == 0)
      *font = f;
    else if (f != *font)
      break;
  }

  return i;
}

result_t bmfont_draw(bmfont_t               *bmfont,
                     screen_t               *scr,
                     const char             *text,
                     int                     len,
                     colour_t                fg,
                     colour_t                bg,
                     const bmfont_spacing_t *spacing,
                     const point_t          *pos,
                     point_t                *end_pos)
{
  result_t  rc;
  point_t   at;
  bmfont_t *font;
  int       n;
  colour_t  ground;

  if (bmfont->fallback == NULL)
    return bmfont_draw_run(bmfont, bmfont, scr, text, len, fg, bg, spacing,
                           pos, end_pos);

  for (at = *pos; len > 0; text += n, len -= n)
  {
    n      = bmfont_run_length(bmfont, text, len, &font);
    ground = bg;

    /* the fallback's cell can differ in height, so paint the ground to fit
     * this font's cell, as for the text either side */
    if (font != bmfont && colour_get_alpha(&bg) == 255)
    {
      screen_fill_rect(scr, at.x, at.y - bmfont->ascent,
                       SIZE2D(bmfont_text_width(bmfont, text, n, spacing),
                              (int) bmfont->charheight),
                       bg);
      ground = colour_rgba(0, 0, 0, 0);
    }

    rc = bmfont_draw_run(font, bmfont, scr, text, n, fg, ground, spacing, &at,
                         &at);
    if (rc)
      return rc;
  }

  if (end_pos)
    *end_pos = at;

  return result_OK;
}

/* -------------------------------------------------------------------------- */

result_t bmfont_draw_relief(bmfont_t               *bmfont,
                            screen_t               *scr,
                            const char             *text,
                            int                     len,
                            colour_t                fg,
                            colour_t                shadow,
                            const bmfont_spacing_t *spacing,
                            const point_t          *pos,
                            const point_t          *offset,
                            point_t                *end_pos)
{
  result_t rc;
  colour_t transparent;
  point_t  shadowpos;

  transparent = colour_rgba(0, 0, 0, 0);
  shadowpos   = POINT(pos->x + offset->x, pos->y + offset->y);

  rc = bmfont_draw(bmfont, scr, text, len, shadow, transparent, spacing,
                  &shadowpos, NULL);
  if (rc)
    return rc;

  return bmfont_draw(bmfont, scr, text, len, fg, transparent, spacing, pos,
                     end_pos);
}

/* -------------------------------------------------------------------------- */

/* vim: set ts=8 sts=2 sw=2 et: */
