/* text/mdtext/mdtext.c -- lay out and draw Markdown or plain text in a bmfont */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "base/utils.h"
#include "text/mdtext.h"
#include "text/utf8.h"

#define MDTEXT_MAX_SPANS 128 /* styled runs are few; overflow is dropped */

/* ----------------------------------------------------------------------- */

/* fixed tint of each style, independent of any palette */
static colour_t mdtext_span_colour(mdspans_style_t style)
{
  switch (style)
  {
  case mdspans_BOLD:        return colour_rgb(0xd0, 0x20, 0x20);
  case mdspans_ITALIC:      return colour_rgb(0x20, 0x90, 0x40);
  case mdspans_CODE:        return colour_rgb(0x90, 0x40, 0xc0);
  case mdspans_BOLD_ITALIC: return colour_rgb(0xd0, 0x70, 0x20);
  default:                  return colour_rgb(0x20, 0x60, 0xd0); /* headers */
  }
}

/* the face a run is drawn in: a span's in its own face where there is one,
 * everything else in the regular face. A bold italic span with no bold
 * italic face falls back to italic, then bold. */
static bmfont_t *mdtext_run_font(const mdtext_t *mdtext,
                                 const mdspan_t *span)
{
  bmfont_t *face;

  if (span == NULL)
    return mdtext->font;
  face = mdtext->faces[span->style];
  if (face == NULL && span->style == mdspans_BOLD_ITALIC)
  {
    face = mdtext->faces[mdspans_ITALIC];
    if (face == NULL)
      face = mdtext->faces[mdspans_BOLD];
  }
  return face != NULL ? face : mdtext->font;
}

/* the colour a run is drawn in: a span in its own face needs no tint, so
 * only a span without one is tinted */
static colour_t mdtext_run_colour(const mdtext_t *mdtext,
                                  const mdspan_t *span,
                                  colour_t        fg)
{
  if (span == NULL || mdtext->faces[span->style] != NULL)
    return fg;
  return mdtext_span_colour(span->style);
}

/* Split off the next run of up to len bytes at byte offset off of the text:
 * either part of one span, or unstyled text up to the next span. Returns the
 * span, or NULL for unstyled text, and sets *run_len. Spans are sorted and
 * never overlap, so their ends rise too: span_cursor is stepped back or
 * forward to the first span ending after off. */
static const mdspan_t *mdtext_run(mdtext_t *mdtext,
                                  int       off,
                                  int       len,
                                  int      *run_len)
{
  const mdspan_t *spans;
  int             n;
  int             c;
  const mdspan_t *s;

  spans = mdtext->spans;
  n     = mdtext->nspans;

  c = MIN(mdtext->span_cursor, n);
  while (c > 0 && spans[c - 1].start + spans[c - 1].len > off)
    c--;
  while (c < n && spans[c].start + spans[c].len <= off)
    c++;
  mdtext->span_cursor = c;

  *run_len = len;
  if (c == n)
    return NULL; /* past the last span */

  s = &spans[c];
  if (off >= s->start)
  {
    *run_len = MIN(len, s->start + s->len - off);
    return s;
  }

  *run_len = MIN(len, s->start - off);
  return NULL;
}

/* bmtext_measure_fn over the text: as bmfont_measure, but measuring each run
 * in the face it is drawn in, so bold text wraps and aligns at its own
 * width */
static result_t mdtext_measure(const char     *text,
                               int             len,
                               bmfont_width_t  target_width,
                               int            *split_point,
                               bmfont_width_t *actual_width,
                               void           *opaque)
{
  result_t        rc;
  mdtext_t       *mdtext = opaque;
  int             cursor;
  bmfont_width_t  width;
  const mdspan_t *span;
  int             run_len;
  int             split;
  bmfont_width_t  run_width;

  rc     = result_OK;
  cursor = 0;
  width  = 0;
  while (cursor < len)
  {
    span = mdtext_run(mdtext, (int) (text - mdtext->text) + cursor,
                      len - cursor, &run_len);
    rc   = bmfont_measure(mdtext_run_font(mdtext, span), text + cursor,
                          run_len, &mdtext->spacing, target_width - width,
                          &split, &run_width);
    if (rc != result_OK)
      break;

    cursor += split;
    width  += run_width;
    if (split < run_len)
      break; /* the rest does not fit */
  }

  *split_point  = cursor;
  *actual_width = width;
  return rc;
}

/* bmtext_layout_measured wraps at spaces only, so lay out each
 * '\n'-separated segment on its own. A blank segment still makes one empty
 * line, so paragraph gaps survive. Returns the number of lines written,
 * capped at max. */
static int mdtext_layout_lines(mdtext_t      *mdtext,
                               int            wrap_width,
                               bmtext_line_t *lines,
                               int            max)
{
  int         nlines;
  const char *seg;
  const char *nl;
  int         seglen;

  nlines = 0;
  seg    = mdtext->text;
  while (nlines < max)
  {
    nl     = strchr(seg, '\n');
    seglen = nl != NULL ? (int) (nl - seg) : (int) strlen(seg);

    if (seglen == 0)
    {
      lines[nlines].str = seg;
      lines[nlines].len = 0;
      nlines++;
    }
    else
    {
      nlines += bmtext_layout_measured(mdtext_measure, mdtext, seg, seglen,
                                       wrap_width, lines + nlines,
                                       max - nlines);
    }

    if (nl == NULL)
      break;
    seg = nl + 1;
  }

  return nlines;
}

/* Set line i's ascent and height from the tallest ascent and descent of its
 * faces. The regular face always counts, so that a line of a smaller face
 * keeps the usual pitch. */
static void mdtext_row_metrics(mdtext_t *mdtext, int i)
{
  const bmtext_line_t *line;
  bmfont_t            *font;
  int                  height;
  int                  ascent;
  int                  above;
  int                  below;
  int                  cursor;
  const mdspan_t      *span;
  int                  run_len;

  line = &mdtext->lines[i];

  bmfont_get_info(mdtext->font, NULL, &height, &ascent, NULL);
  above = ascent;
  below = height - ascent;

  for (cursor = 0; cursor < line->len; cursor += run_len)
  {
    span = mdtext_run(mdtext, (int) (line->str - mdtext->text) + cursor,
                      line->len - cursor, &run_len);
    font = mdtext_run_font(mdtext, span);
    bmfont_get_info(font, NULL, &height, &ascent, NULL);
    above = MAX(above, ascent);
    below = MAX(below, height - ascent);
  }

  mdtext->rows[i].ascent = above;
  mdtext->rows[i].height = above + below + mdtext->leading;
}

/* the line holding y, or the nearest one. There must be a line. */
static int mdtext_row_at(const mdtext_t *mdtext, int y)
{
  int i;

  for (i = 0; i < mdtext->nlines - 1; i++)
    if (y < mdtext->rows[i + 1].y)
      break;

  return i;
}

/* ----------------------------------------------------------------------- */

static const alloc_t *mdtext_alloc(const mdtext_t *mdtext)
{
  return mdtext->alloc ? mdtext->alloc : &alloc_default;
}

result_t mdtext_set(mdtext_t *mdtext, const char *src, int len, int markdown)
{
  result_t  rc;
  char     *text;
  mdspan_t *spans;
  int       nspans;

  spans  = NULL;
  nspans = 0;
  if (markdown)
  {
    rc = mdspans_parse(mdtext->alloc, src, len, MDTEXT_MAX_SPANS,
                       &text, &spans, &nspans);
    if (rc != result_OK)
      return rc;
  }
  else
  {
    text = mdtext_alloc(mdtext)->malloc((size_t) len + 1);
    if (text == NULL)
      return result_OOM;
    memcpy(text, src, (size_t) len);
    text[len] = '\0';
  }

  mdtext_free(mdtext);
  mdtext->text   = text;
  mdtext->spans  = spans;
  mdtext->nspans = nspans;
  return result_OK;
}

result_t mdtext_layout(mdtext_t *mdtext, int wrap_width)
{
  const alloc_t *alloc;
  int            relaid;
  size_t         max;
  bmtext_line_t *lines;
  mdtext_row_t  *rows;
  int            y;
  int            i;
  int            split;
  bmfont_width_t width;

  if (mdtext->text == NULL)
    return result_OK;

  alloc  = mdtext_alloc(mdtext);
  relaid = 0;
  if (mdtext->lines == NULL || wrap_width != mdtext->laid_wrap ||
      mdtext->font != mdtext->laid_font ||
      memcmp(mdtext->faces, mdtext->laid_faces, sizeof(mdtext->faces)) != 0 ||
      memcmp(&mdtext->spacing, &mdtext->laid_spacing,
             sizeof(mdtext->spacing)) != 0)
  {
    /* every line holds at least one byte, plus one empty line per newline,
     * so strlen + 1 bounds the count */
    max   = strlen(mdtext->text) + 1;
    lines = alloc->malloc(max * sizeof(*lines));
    rows  = alloc->malloc(max * sizeof(*rows));
    if (lines == NULL || rows == NULL)
    {
      alloc->free(lines);
      alloc->free(rows);
      return result_OOM;
    }

    alloc->free(mdtext->lines);
    alloc->free(mdtext->rows);
    mdtext->lines  = lines;
    mdtext->rows   = rows;
    mdtext->nlines = mdtext_layout_lines(mdtext, wrap_width, lines, (int) max);

    mdtext->laid_wrap    = wrap_width;
    mdtext->laid_font    = mdtext->font;
    memcpy(mdtext->laid_faces, mdtext->faces, sizeof(mdtext->faces));
    mdtext->laid_spacing = mdtext->spacing;
    relaid               = 1;
  }

  if (!relaid && mdtext->align == mdtext->laid_align &&
      mdtext->leading == mdtext->laid_leading)
    return result_OK;

  /* stack the lines, and indent each for the alignment; a line wider than
   * the wrap width (a single unbreakable word) measures as the wrap width,
   * so it stays at the left edge */
  y = 0;
  for (i = 0; i < mdtext->nlines; i++)
  {
    mdtext_row_metrics(mdtext, i);
    mdtext->rows[i].y  = y;
    mdtext->rows[i].dx = 0;
    y += mdtext->rows[i].height;

    if (mdtext->align == mdtext_ALIGN_LEFT || mdtext->lines[i].len == 0)
      continue; /* bmfont_measure refuses an empty run */

    if (mdtext_measure(mdtext->lines[i].str, mdtext->lines[i].len, wrap_width,
                       &split, &width, mdtext) != result_OK)
      continue;

    mdtext->rows[i].dx = wrap_width - width;
    if (mdtext->align == mdtext_ALIGN_CENTRE)
      mdtext->rows[i].dx /= 2;
  }
  mdtext->laid_align   = mdtext->align;
  mdtext->laid_leading = mdtext->leading;

  return result_OK;
}

int mdtext_nlines(const mdtext_t *mdtext)
{
  return mdtext->lines != NULL ? mdtext->nlines : 0;
}

int mdtext_line_height(const mdtext_t *mdtext)
{
  int height;

  bmfont_get_info(mdtext->font, NULL, &height, NULL, NULL);

  return height + mdtext->leading;
}

int mdtext_height(const mdtext_t *mdtext)
{
  const mdtext_row_t *last;

  if (mdtext_nlines(mdtext) == 0)
    return 0;

  last = &mdtext->rows[mdtext->nlines - 1];
  return last->y + last->height;
}

void mdtext_draw(mdtext_t *mdtext,
                 screen_t *scr,
                 point_t   origin,
                 colour_t  fg,
                 colour_t  bg)
{
  int             i;
  const char     *str;
  int             len;
  int             off;
  int             cursor;
  point_t         pos;
  const mdspan_t *span;
  int             run_len;

  if (mdtext->lines == NULL || mdtext->nlines == 0)
    return;

  /* only the lines the clip touches */
  for (i = mdtext_row_at(mdtext, scr->clip.y0 - origin.y);
       i < mdtext->nlines && origin.y + mdtext->rows[i].y < scr->clip.y1;
       i++)
  {
    str    = mdtext->lines[i].str;
    len    = mdtext->lines[i].len;
    off    = (int) (str - mdtext->text);
    cursor = 0;
    pos.x  = origin.x + mdtext->rows[i].dx;
    pos.y  = origin.y + mdtext->rows[i].y + mdtext->rows[i].ascent;

    while (cursor < len)
    {
      span = mdtext_run(mdtext, off + cursor, len - cursor, &run_len);
      bmfont_draw(mdtext_run_font(mdtext, span), scr, str + cursor, run_len,
                  mdtext_run_colour(mdtext, span, fg), bg,
                  &mdtext->spacing, &pos, &pos);
      cursor += run_len;
    }
  }
}

int mdtext_caret_pos(mdtext_t *mdtext, int index, point_t *pos)
{
  int             i;
  int             off;
  int             cursor;
  int             x;
  const mdspan_t *span;
  int             run_len;
  int             split;
  bmfont_width_t  width;

  if (mdtext->lines == NULL || mdtext->nlines == 0)
    return 0;

  index = CLAMP(index, 0, (int) strlen(mdtext->text));

  /* the last line starting at or before index */
  for (i = mdtext->nlines - 1; i > 0; i--)
    if (mdtext->lines[i].str - mdtext->text <= index)
      break;

  off   = (int) (mdtext->lines[i].str - mdtext->text);
  index = MIN(index - off, mdtext->lines[i].len);

  /* whole runs advance in full; the run holding the caret places it as
   * bmfont_caret_x does */
  x      = 0;
  cursor = 0;
  while (cursor < index)
  {
    span = mdtext_run(mdtext, off + cursor, index - cursor, &run_len);
    if (cursor + run_len == index)
    {
      x += bmfont_caret_x(mdtext_run_font(mdtext, span),
                          mdtext->lines[i].str + cursor, run_len,
                          &mdtext->spacing);
      break;
    }

    if (bmfont_measure(mdtext_run_font(mdtext, span),
                       mdtext->lines[i].str + cursor, run_len,
                       &mdtext->spacing, INT_MAX, &split,
                       &width) != result_OK)
      return 0;

    x      += width;
    cursor += run_len;
  }

  pos->x = mdtext->rows[i].dx + x;
  pos->y = mdtext->rows[i].y + mdtext->rows[i].ascent;
  return 1;
}

int mdtext_find_caret(mdtext_t *mdtext, point_t pos, int *index)
{
  int             i;
  const char     *str;
  int             len;
  int             off;
  int             x;
  int             cursor;
  const mdspan_t *span;
  int             run_len;
  bmfont_t       *font;
  int             split;
  bmfont_width_t  width;
  int             caret;

  if (mdtext->lines == NULL || mdtext->nlines == 0)
    return 0;

  i   = mdtext_row_at(mdtext, pos.y);
  str = mdtext->lines[i].str;
  len = mdtext->lines[i].len;
  off = (int) (str - mdtext->text);
  x   = pos.x - mdtext->rows[i].dx;

  /* skip the runs wholly left of x; the last run takes any x beyond it */
  cursor = 0;
  while (cursor < len)
  {
    span = mdtext_run(mdtext, off + cursor, len - cursor, &run_len);
    font = mdtext_run_font(mdtext, span);
    if (bmfont_measure(font, str + cursor, run_len, &mdtext->spacing, INT_MAX,
                       &split, &width) != result_OK)
      return 0;

    if (x < width || cursor + run_len == len)
    {
      bmfont_find_caret(font, str + cursor, run_len, &mdtext->spacing, x,
                        &caret, NULL);
      cursor += caret;
      break;
    }

    x      -= width;
    cursor += run_len;
  }

  /* a hard break: this index would draw on the next line */
  if (len > 0 && cursor == len && i + 1 < mdtext->nlines &&
      mdtext->lines[i + 1].str == str + len)
    cursor = utf8_prev(str, len);

  *index = off + cursor;
  return 1;
}

void mdtext_free(mdtext_t *mdtext)
{
  const alloc_t *alloc;

  alloc = mdtext_alloc(mdtext);
  alloc->free(mdtext->text);
  alloc->free(mdtext->spans);
  alloc->free(mdtext->lines);
  alloc->free(mdtext->rows);
  mdtext->text        = NULL;
  mdtext->spans       = NULL;
  mdtext->nspans      = 0;
  mdtext->span_cursor = 0;
  mdtext->lines       = NULL;
  mdtext->rows        = NULL;
  mdtext->nlines      = 0;
}
