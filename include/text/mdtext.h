/* text/mdtext.h -- lay out and draw Markdown or plain text in a bmfont */

/**
 * \file mdtext.h
 *
 * A block of text, plain or Markdown, wrapped to a width and drawn in a
 * bitmap font. Markdown is reduced to plain text plus styled spans by
 * mdspans_parse. A span is drawn in its style's own face, where there is
 * one, in the caller's colour. A span whose face is absent is drawn in a
 * fixed tint. Lines break at each newline as well as wrapping at spaces.
 *
 * The faces can differ in size. The runs of a line share a baseline, and the
 * line is as tall as its tallest face, but never shorter than a line of the
 * regular face.
 *
 * The caller owns the fonts and sets the public fields directly. The layout
 * is cached and redone only when the text, a font, the spacing, the leading,
 * the alignment or the wrap width changes, so mdtext_layout is cheap to call
 * once per redraw.
 */

#ifndef TEXT_MDTEXT_H
#define TEXT_MDTEXT_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "base/result.h"
#include "framebuf/bmfont.h"
#include "framebuf/colour.h"
#include "framebuf/screen.h"
#include "geom/point.h"
#include "text/bmtext.h"
#include "text/mdspans.h"
#include "utils/alloc.h"

/* ----------------------------------------------------------------------- */

typedef enum mdtext_align
{
  mdtext_ALIGN_LEFT,
  mdtext_ALIGN_CENTRE,
  mdtext_ALIGN_RIGHT
}
mdtext_align_t;

/** Where one laid-out line goes. Private to mdtext. */
typedef struct mdtext_row
{
  int dx;     /* indent for the alignment */
  int y;      /* top, relative to the first line's */
  int ascent; /* top to baseline */
  int height; /* including the leading */
}
mdtext_row_t;

typedef struct mdtext
{
  /* set by the caller; changes take effect at the next mdtext_layout */
  bmfont_t        *font;    /* regular face, borrowed */
  bmfont_t        *faces[mdspans__LIMIT]; /* each style's face, indexed by
                                             mdspans_style_t, borrowed, or
                                             NULL */
  bmfont_spacing_t spacing;
  mdtext_align_t   align;
  int              leading; /* pixels between lines */
  const alloc_t   *alloc;   /* or NULL for the default; set before the first
                               mdtext_set and keep until mdtext_free */

  /* private */
  char            *text;
  mdspan_t        *spans;
  int              nspans;
  int              span_cursor;
  bmtext_line_t   *lines;
  mdtext_row_t    *rows;
  int              nlines;
  int              laid_wrap;
  bmfont_t        *laid_font;
  bmfont_t        *laid_faces[mdspans__LIMIT];
  bmfont_spacing_t laid_spacing;
  mdtext_align_t   laid_align;
  int              laid_leading;
}
mdtext_t;

/* ----------------------------------------------------------------------- */

/**
 * Replace the text with 'len' bytes of 'src'. With 'markdown' set it is
 * parsed as Markdown, otherwise copied as it is.
 *
 * \return result_OK, or an error from mdspans_parse or result_OOM. On error
 *         the previous text is kept.
 */
result_t mdtext_set(mdtext_t   *mdtext,
                    const char *src,
                    int         len,
                    int         markdown);

/**
 * Bring the layout up to date for 'wrap_width' pixels. mdtext->font must be
 * set.
 */
result_t mdtext_layout(mdtext_t *mdtext, int wrap_width);

/**
 * \return The number of laid-out lines.
 */
int mdtext_nlines(const mdtext_t *mdtext);

/**
 * \return The height of a line of the regular face in pixels, including the
 *         leading. Every line of plain text is this tall. A Markdown line
 *         that holds a taller face is taller: see mdtext_height.
 */
int mdtext_line_height(const mdtext_t *mdtext);

/**
 * \return The height of all the laid-out lines in pixels, including the
 *         leading after each.
 */
int mdtext_height(const mdtext_t *mdtext);

/**
 * Draw the laid-out lines that cross scr->clip, the first line's top-left at
 * 'origin'. Unstyled text is drawn in 'fg' on 'bg'.
 */
void mdtext_draw(mdtext_t *mdtext,
                 screen_t *scr,
                 point_t   origin,
                 colour_t  fg,
                 colour_t  bg);

/**
 * Find where a caret before byte 'index' of the laid-out text goes, for
 * bmfont_draw_caret. 'index' counts bytes of the text as shown: of the
 * source itself when it was set as plain text. An index in the spaces at a
 * wrap stays at the end of the earlier line.
 *
 * \param[in]  index Byte index, clamped to 0..length of the text.
 * \param[out] pos   Baseline position relative to mdtext_draw's 'origin'.
 *
 * \return Nonzero on success, zero if the text is not laid out.
 */
int mdtext_caret_pos(mdtext_t *mdtext, int index, point_t *pos);

/**
 * Find the byte index of the caret nearest to a point, e.g. a mouse click.
 * The inverse of mdtext_caret_pos: 'index' counts bytes of the text as
 * shown. A point above or below the text picks the first or last line, and a
 * point beside a line picks that line's start or end. The caret always stays
 * on the line picked: where a word was hard-broken, the end of its first
 * part is one codepoint short of the break, since the break itself draws on
 * the next line.
 *
 * \param[in]  pos   Point relative to mdtext_draw's 'origin'.
 * \param[out] index Byte index of the caret.
 *
 * \return Nonzero on success, zero if the text is not laid out.
 */
int mdtext_find_caret(mdtext_t *mdtext, point_t pos, int *index);

/**
 * Free the text and layout. The fonts are left alone. The block may be set
 * again afterwards.
 */
void mdtext_free(mdtext_t *mdtext);

/* ----------------------------------------------------------------------- */

#ifdef __cplusplus
}
#endif

#endif /* TEXT_MDTEXT_H */
