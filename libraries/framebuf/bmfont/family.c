/* framebuf/bmfont/family.c -- bitmap font families and style selection */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/debug.h"
#include "base/result.h"
#include "base/utils.h"
#include "framebuf/bmfontfamily.h"
#include "io/dirscan.h"
#include "io/path.h"
#include "utils/array.h"

/* ----------------------------------------------------------------------- */

#define BMFONT_EXT ".png"

#ifdef TARGET_RISCOS
#define DIR_SEPARATORS "/\\."
#else
#define DIR_SEPARATORS "/\\"
#endif

struct bmfontfamily
{
  const alloc_t       *alloc; /* for the family and its strings */
  char                *name;
  bmfontface_t *faces;
  int                  nfaces;
  int                  cap;
};

typedef struct
{
  char            dir[512]; /* own copy: see bmfontfamily_scan */
  char            cur[512]; /* directory being walked: dir or a size folder */
  int             size;     /* size of the faces in cur, or 0 */
  int             sized;    /* set once a size folder has given a face */
  int             ignored;  /* loose faces skipped beside size folders */
  bmfontfamily_t *family;
}
scan_ctx_t;

/* ----------------------------------------------------------------------- */

/* True if the first len chars of style spell name, skipping any '-' in
 * style ("Extra-Bold" matches "ExtraBold"). */
static int weight_matches(const char *style, size_t len, const char *name)
{
  size_t i;

  for (i = 0; i < len; i++)
  {
    if (style[i] == '-')
      continue;
    if (style[i] != *name++)
      return 0;
  }

  return *name == '\0';
}

void bmfontfamily_parse_style(const char            *style,
                              bmfontfamily_weight_t *weight,
                              bmfontfamily_slant_t  *slant)
{
  static const struct
  {
    const char            *name;
    bmfontfamily_weight_t  weight;
  }
  weights[] =
  {
    { "Thin",       bmfontfamily_WEIGHT_THIN        },
    { "Hairline",   bmfontfamily_WEIGHT_THIN        },
    { "ExtraLight", bmfontfamily_WEIGHT_EXTRA_LIGHT },
    { "UltraLight", bmfontfamily_WEIGHT_EXTRA_LIGHT },
    { "Light",      bmfontfamily_WEIGHT_LIGHT       },
    { "Regular",    bmfontfamily_WEIGHT_REGULAR     },
    { "Normal",     bmfontfamily_WEIGHT_REGULAR     },
    { "Medium",     bmfontfamily_WEIGHT_MEDIUM      },
    { "SemiBold",   bmfontfamily_WEIGHT_SEMI_BOLD   },
    { "DemiBold",   bmfontfamily_WEIGHT_SEMI_BOLD   },
    { "Bold",       bmfontfamily_WEIGHT_BOLD        },
    { "ExtraBold",  bmfontfamily_WEIGHT_EXTRA_BOLD  },
    { "UltraBold",  bmfontfamily_WEIGHT_EXTRA_BOLD  },
    { "Black",      bmfontfamily_WEIGHT_BLACK       },
    { "Heavy",      bmfontfamily_WEIGHT_BLACK       },
    { "ExtraBlack", bmfontfamily_WEIGHT_EXTRA_BLACK },
    { "UltraBlack", bmfontfamily_WEIGHT_EXTRA_BLACK }
  };
  static const char italic[] = "Italic";

  size_t len;
  size_t italic_len;
  int    i;

  len        = strlen(style);
  italic_len = sizeof(italic) - 1;

  *slant = bmfontfamily_SLANT_UPRIGHT;
  if (len >= italic_len && strcmp(style + len - italic_len, italic) == 0)
  {
    *slant = bmfontfamily_SLANT_ITALIC;
    len   -= italic_len;
    if (len > 0 && style[len - 1] == '-')
      len--;
  }

  *weight = bmfontfamily_WEIGHT_REGULAR;
  for (i = 0; i < NELEMS(weights); i++)
  {
    if (weight_matches(style, len, weights[i].name))
    {
      *weight = weights[i].weight;
      break;
    }
  }
}

int bmfontfamily_style_cmp(const char *a, const char *b)
{
  bmfontfamily_weight_t wa;
  bmfontfamily_weight_t wb;
  bmfontfamily_slant_t  sa;
  bmfontfamily_slant_t  sb;

  bmfontfamily_parse_style(a, &wa, &sa);
  bmfontfamily_parse_style(b, &wb, &sb);

  if (wa != wb)
    return (int) wa - (int) wb;
  if (sa != sb)
    return (int) sa - (int) sb;

  return strcmp(a, b);
}

static char *dup_string(const alloc_t *alloc, const char *s)
{
  size_t len;
  char  *copy;

  len  = strlen(s) + 1;
  copy = alloc->malloc(len);
  if (copy != NULL)
    memcpy(copy, s, len);

  return copy;
}

static int face_cmp(const void *a, const void *b)
{
  const bmfontface_t *fa;
  const bmfontface_t *fb;

  fa = a;
  fb = b;

  if (fa->size != fb->size)
    return fa->size - fb->size;
  if (fa->weight != fb->weight)
    return (int) fa->weight - (int) fb->weight;
  if (fa->slant != fb->slant)
    return (int) fa->slant - (int) fb->slant;

  return strcmp(fa->style, fb->style);
}

static result_t scan_entry(const char *leaf, void *opaque)
{
  scan_ctx_t     *ctx;
  bmfontfamily_t *family;
  bmfontface_t   *face;
  char            style[256];

  ctx    = opaque;
  family = ctx->family;

  if (!path_leaf_strip_ext(leaf, BMFONT_EXT, style, sizeof(style)))
    return result_OK;

  if (ctx->size == 0 && ctx->sized)
  {
    ctx->ignored++;
    return result_OK;
  }

  if (array_grow_alloc(family->alloc,
                       (void **) &family->faces, sizeof(*family->faces),
                       family->nfaces, &family->cap, 1, 4))
    return result_OOM;

  face = &family->faces[family->nfaces];

  face->style = dup_string(family->alloc, style);
  /* copied out of pathf's shared static buffer straight away */
  face->path  = dup_string(family->alloc, pathf("%s/%s", ctx->cur, leaf));
  if (face->style == NULL || face->path == NULL)
  {
    family->alloc->free((void *) face->style); /* discard const */
    family->alloc->free((void *) face->path);  /* discard const */
    return result_OOM;
  }

  bmfontfamily_parse_style(style, &face->weight, &face->slant);
  face->size = ctx->size;
  family->nfaces++;

  return result_OK;
}

/* A subdirectory whose name is all digits is a size folder: walk its faces
 * at that size. Any other subdirectory is not part of the family. */
static result_t scan_size_dir(const char *leaf, void *opaque)
{
  result_t    rc;
  scan_ctx_t *ctx;
  const char *p;
  int         nfaces;

  ctx = opaque;

  for (p = leaf; *p >= '0' && *p <= '9'; p++)
    ;
  if (p == leaf || *p != '\0' || atoi(leaf) <= 0)
    return result_OK;

  /* own copy: dirscan_walk holds the pointer while scan_entry calls pathf */
  snprintf(ctx->cur, sizeof(ctx->cur), "%s", pathf("%s/%s", ctx->dir, leaf));
  ctx->size = atoi(leaf);
  nfaces    = ctx->family->nfaces;

  rc = dirscan_walk(ctx->cur, scan_entry, ctx);

  if (ctx->family->nfaces > nfaces)
    ctx->sized = 1;
  ctx->size = 0;

  return rc;
}

/* ----------------------------------------------------------------------- */

result_t bmfontfamily_scan(const alloc_t   *alloc,
                           const char      *dir,
                           bmfontfamily_t **family)
{
  result_t        rc;
  scan_ctx_t      ctx;
  bmfontfamily_t *f;
  size_t          len;
  size_t          i;
  const char     *leaf;

  if (dir == NULL || family == NULL)
    return result_NULL_ARG;

  if (alloc == NULL)
    alloc = &alloc_default;

  f = alloc->malloc(sizeof(*f));
  if (f == NULL)
    return result_OOM;
  memset(f, 0, sizeof(*f));

  f->alloc = alloc;

  /* own copy: dir may point into pathf's shared static buffer, which
   * scan_entry's own pathf call would otherwise clobber mid-walk */
  snprintf(ctx.dir, sizeof(ctx.dir), "%s", dir);
  ctx.family = f;

  /* the family name is the last component, ignoring trailing separators */
  len = strlen(ctx.dir);
  while (len > 1 && strchr(DIR_SEPARATORS, ctx.dir[len - 1]) != NULL)
    ctx.dir[--len] = '\0';
  leaf = ctx.dir;
  for (i = 0; i < len; i++)
  {
    if (strchr(DIR_SEPARATORS, ctx.dir[i]) != NULL)
      leaf = ctx.dir + i + 1;
  }
  f->name = dup_string(alloc, leaf);
  if (f->name == NULL)
  {
    bmfontfamily_destroy(f);
    return result_OOM;
  }

  ctx.size    = 0;
  ctx.sized   = 0;
  ctx.ignored = 0;

  /* size folders first, so that loose faces beside them can be skipped */
  rc = dirscan_walk_dirs(ctx.dir, scan_size_dir, &ctx);
  if (rc == result_OK)
  {
    snprintf(ctx.cur, sizeof(ctx.cur), "%s", ctx.dir);
    rc = dirscan_walk(ctx.cur, scan_entry, &ctx);
  }
  if (rc == result_OK && ctx.ignored > 0)
    logf_warning("bmfontfamily_scan: %s: %d face(s) beside size folders "
                 "ignored", f->name, ctx.ignored);
  if (rc == result_OK && f->nfaces == 0)
    rc = result_NOT_FOUND;
  if (rc != result_OK)
  {
    bmfontfamily_destroy(f);
    return rc;
  }

  qsort(f->faces, (size_t) f->nfaces, sizeof(f->faces[0]), face_cmp);

  *family = f;

  return result_OK;
}

result_t bmfontfamily_split_label(const char  *label,
                                  char        *family,
                                  size_t       cap,
                                  const char **style)
{
  const char *space;
  size_t      len;

  if (label == NULL || family == NULL || style == NULL)
    return result_NULL_ARG;

  space = strrchr(label, ' ');
  if (space == NULL)
    return result_BAD_ARG;

  len = (size_t) (space - label);
  if (len >= cap)
    return result_BUFFER_OVERFLOW;
  memcpy(family, label, len);
  family[len] = '\0';

  *style = space + 1;

  return result_OK;
}

result_t bmfontfamily_label_path(const char *dir,
                                 const char *label,
                                 char       *path,
                                 size_t      cap)
{
  result_t    rc;
  char        dircopy[512];
  char        family[256];
  const char *style;

  if (dir == NULL || label == NULL || path == NULL)
    return result_NULL_ARG;

  /* callers pass pathf() results, which alias the buffer pathf writes below */
  if ((size_t) snprintf(dircopy, sizeof(dircopy), "%s", dir) >= sizeof(dircopy))
    return result_BUFFER_OVERFLOW;
  dir = dircopy;

  rc = bmfontfamily_split_label(label, family, sizeof(family), &style);
  if (rc != result_OK)
    return rc;

  /* pathf's buffer is shared, so a copy is unavoidable */
  if ((size_t) snprintf(path, cap, "%s",
                        pathf("%s/%s/%s" BMFONT_EXT, dir, family,
                              style)) >= cap)
    return result_BUFFER_OVERFLOW;

  return result_OK;
}

result_t bmfontfamily_face_label(const char         *family,
                                 const bmfontface_t *face,
                                 char               *label,
                                 size_t              cap)
{
  int n;

  if (face->size > 0)
    n = snprintf(label, cap, "%s/%d %s", family, face->size, face->style);
  else
    n = snprintf(label, cap, "%s %s", family, face->style);

  return (n < 0 || (size_t) n >= cap) ? result_BUFFER_OVERFLOW : result_OK;
}

void bmfontfamily_destroy(bmfontfamily_t *family)
{
  int i;

  if (family == NULL)
    return;

  for (i = 0; i < family->nfaces; i++)
  {
    family->alloc->free((void *) family->faces[i].style); /* discard const */
    family->alloc->free((void *) family->faces[i].path);  /* discard const */
  }
  family->alloc->free(family->faces);
  family->alloc->free(family->name);
  family->alloc->free(family);
}

const char *bmfontfamily_name(const bmfontfamily_t *family)
{
  return family->name;
}

int bmfontfamily_count(const bmfontfamily_t *family)
{
  return family->nfaces;
}

const bmfontface_t *bmfontfamily_face(const bmfontfamily_t *family,
                                      int                   index)
{
  if (index < 0 || index >= family->nfaces)
    return NULL;

  return &family->faces[index];
}

const bmfontface_t *bmfontfamily_find(const bmfontfamily_t *family,
                                      bmfontfamily_weight_t weight,
                                      bmfontfamily_slant_t  slant)
{
  int i;

  for (i = 0; i < family->nfaces; i++)
    if (family->faces[i].weight == weight && family->faces[i].slant == slant)
      return &family->faces[i];

  return NULL;
}

const bmfontface_t *bmfontfamily_find_sized(const bmfontfamily_t *family,
                                            int                   size,
                                            bmfontfamily_weight_t weight,
                                            bmfontfamily_slant_t  slant)
{
  int i;

  for (i = 0; i < family->nfaces; i++)
    if (family->faces[i].size == size &&
        family->faces[i].weight == weight && family->faces[i].slant == slant)
      return &family->faces[i];

  return NULL;
}

int bmfontfamily_size_count(const bmfontfamily_t *family)
{
  int n;
  int i;

  /* faces are sorted by size, so each new size starts a run */
  n = 0;
  for (i = 0; i < family->nfaces; i++)
    if (i == 0 || family->faces[i].size != family->faces[i - 1].size)
      n++;

  return n;
}

int bmfontfamily_size(const bmfontfamily_t *family, int index)
{
  int n;
  int i;

  n = 0;
  for (i = 0; i < family->nfaces; i++)
  {
    if (i == 0 || family->faces[i].size != family->faces[i - 1].size)
    {
      if (n == index)
        return family->faces[i].size;
      n++;
    }
  }

  return -1;
}

int bmfontfamily_nearest_size(const bmfontfamily_t *family, int size)
{
  int best;
  int best_gap;
  int gap;
  int i;

  best     = -1;
  best_gap = -1;

  /* ascending size order: a strict "<" keeps the smaller size on a tie */
  for (i = 0; i < family->nfaces; i++)
  {
    gap = family->faces[i].size - size;
    if (gap < 0)
      gap = -gap;

    if (best_gap < 0 || gap < best_gap)
    {
      best     = family->faces[i].size;
      best_gap = gap;
    }
  }

  return best;
}

const bmfontface_t *bmfontfamily_heavier(const bmfontfamily_t *family,
                                         const bmfontface_t   *face)
{
  const bmfontface_t *best;
  int                 i;

  best = face;

  /* faces are sorted by weight within a size, so the first heavier one is
   * the nearest */
  for (i = 0; i < family->nfaces; i++)
  {
    if (family->faces[i].size == face->size &&
        family->faces[i].slant == face->slant &&
        family->faces[i].weight > face->weight)
    {
      best = &family->faces[i];
      break;
    }
  }

  return best;
}

const bmfontface_t *bmfontfamily_lighter(const bmfontfamily_t *family,
                                         const bmfontface_t   *face)
{
  const bmfontface_t *best;
  int                 i;

  best = face;

  /* the last lighter one in weight order is the nearest */
  for (i = 0; i < family->nfaces; i++)
  {
    if (family->faces[i].size == face->size &&
        family->faces[i].slant == face->slant &&
        family->faces[i].weight < face->weight)
      best = &family->faces[i];
  }

  return best;
}

const bmfontface_t *bmfontfamily_with_slant(const bmfontfamily_t *family,
                                            const bmfontface_t   *face,
                                            bmfontfamily_slant_t  slant)
{
  const bmfontface_t *best;
  int                 best_gap;
  int                 gap;
  int                 i;

  best     = face;
  best_gap = -1;

  /* ascending weight order: a strict "<" keeps the lighter face on a tie */
  for (i = 0; i < family->nfaces; i++)
  {
    if (family->faces[i].size != face->size ||
        family->faces[i].slant != slant)
      continue;

    gap = (int) family->faces[i].weight - (int) face->weight;
    if (gap < 0)
      gap = -gap;

    if (best_gap < 0 || gap < best_gap)
    {
      best     = &family->faces[i];
      best_gap = gap;
    }
  }

  return best;
}
