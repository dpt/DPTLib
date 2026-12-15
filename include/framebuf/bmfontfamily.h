/* framebuf/bmfontfamily.h -- bitmap font families and style selection */

/**
 * \file bmfontfamily.h
 *
 * A font family is one directory under resources/bmfonts holding one PNG per
 * face, named for its style: "Regular.png", "Bold.png", "Italic.png",
 * "Bold-Italic.png" and so on. The directory's leafname is the family name.
 * Scanning a family reads only the directory listing; no PNG is loaded, so
 * selection queries are cheap. Load the chosen face's path with
 * bmfontcache_acquire().
 *
 * A style name is an optional weight (a CSS font-weight name such as Light,
 * Regular, SemiBold, Bold or Heavy: see bmfontfamily_weight_t) followed by
 * an optional "Italic", with an optional '-' between the two. A name with no
 * recognised weight counts as Regular.
 *
 * A family with more than one size keeps each size in a subdirectory named
 * for its pixel height, e.g. "DPT-Digits/8/Regular.png" and
 * "DPT-Digits/16/Regular.png". Subdirectories with other names are not part
 * of the family. A family with no size folders has one size, 0. If a family
 * has both size folders and loose faces, the loose faces are ignored with a
 * warning. A sized face's label, as bmfont_enumerate() reports it, is
 * "Family/Size Style", e.g. "DPT-Digits/16 Bold".
 */

#ifndef DPTLIB_BMFONTFAMILY_H
#define DPTLIB_BMFONTFAMILY_H

#include <stddef.h>

#include "base/result.h"
#include "utils/alloc.h"

/** Font weight, lightest first, after the CSS font-weight names. Order is
 * significant. */
typedef enum bmfontfamily_weight
{
  bmfontfamily_WEIGHT_THIN,        /**< 100: Thin, Hairline */
  bmfontfamily_WEIGHT_EXTRA_LIGHT, /**< 200: ExtraLight, UltraLight */
  bmfontfamily_WEIGHT_LIGHT,       /**< 300: Light */
  bmfontfamily_WEIGHT_REGULAR,     /**< 400: Regular, Normal */
  bmfontfamily_WEIGHT_MEDIUM,      /**< 500: Medium */
  bmfontfamily_WEIGHT_SEMI_BOLD,   /**< 600: SemiBold, DemiBold */
  bmfontfamily_WEIGHT_BOLD,        /**< 700: Bold */
  bmfontfamily_WEIGHT_EXTRA_BOLD,  /**< 800: ExtraBold, UltraBold */
  bmfontfamily_WEIGHT_BLACK,       /**< 900: Black, Heavy */
  bmfontfamily_WEIGHT_EXTRA_BLACK  /**< 950: ExtraBlack, UltraBlack */
}
bmfontfamily_weight_t;

/** Font slant. */
typedef enum bmfontfamily_slant
{
  bmfontfamily_SLANT_UPRIGHT,
  bmfontfamily_SLANT_ITALIC
}
bmfontfamily_slant_t;

/**
 * One face of a family. Owned by the family; valid until it is destroyed.
 */
typedef struct bmfontface
{
  const char            *style;  /**< Leafname less ".png", e.g. "Bold". */
  const char            *path;   /**< Path for bmfont_create(). */
  bmfontfamily_weight_t  weight;
  bmfontfamily_slant_t   slant;
  int                    size;   /**< Pixel height from the size folder, or
                                      0 if the family has none. */
}
bmfontface_t;

/** A scanned font family handle. */
typedef struct bmfontfamily bmfontfamily_t;

/**
 * Scan a family directory for its faces.
 *
 * \param[in]  alloc   Allocator for the family, or NULL. The family keeps it
 *                     for later calls.
 * \param[in]  dir     The family's directory, e.g. "resources/bmfonts/Tiny".
 * \param[out] family  Newly allocated family. Free it with
 *                     bmfontfamily_destroy().
 * \return \ref result_OK on success, \ref result_FILE_NOT_FOUND if \p dir
 *         cannot be opened, \ref result_NOT_FOUND if it holds no faces, or
 *         appropriate result code otherwise.
 */
result_t bmfontfamily_scan(const alloc_t   *alloc,
                           const char      *dir,
                           bmfontfamily_t **family);

/**
 * Split a "Family Style" label, as reported by bmfont_enumerate(), at its
 * last space.
 *
 * \param[in]  label   Label such as "MS Sans Serif Bold".
 * \param[out] family  Receives the family name, e.g. "MS Sans Serif".
 * \param[in]  cap     Capacity of \p family.
 * \param[out] style   Receives a pointer into \p label at the style, e.g.
 *                     "Bold".
 * \return \ref result_OK on success, \ref result_BAD_ARG if \p label has no
 *         space, or \ref result_BUFFER_OVERFLOW if the family does not fit.
 */
result_t bmfontfamily_split_label(const char  *label,
                                  char        *family,
                                  size_t       cap,
                                  const char **style);

/**
 * Build the path for a face from its "Family Style" label, as reported by
 * bmfont_enumerate() (the style is whatever follows the last space).
 *
 * \param[in]  dir    Directory holding the family directories.
 * \param[in]  label  Label such as "GrongyUI Bold" or, for a sized face,
 *                    "DPT-Digits/16 Bold".
 * \param[out] path   Receives the path for bmfont_create().
 * \param[in]  cap    Capacity of \p path.
 * \return \ref result_OK on success, \ref result_BAD_ARG if \p label has no
 *         space, or \ref result_BUFFER_OVERFLOW if it does not fit.
 */
result_t bmfontfamily_label_path(const char *dir,
                                 const char *label,
                                 char       *path,
                                 size_t      cap);

/**
 * Build a face's "Family Style" label, or "Family/Size Style" for a sized
 * face, as bmfont_enumerate() reports it.
 *
 * \param[in]  family  Family name, e.g. "DPT-Digits".
 * \param[in]  face    Face of that family.
 * \param[out] label   Receives the label, e.g. "DPT-Digits/20 Bold".
 * \param[in]  cap     Capacity of \p label.
 * \return \ref result_OK on success, or \ref result_BUFFER_OVERFLOW if the
 *         label does not fit.
 */
result_t bmfontfamily_face_label(const char         *family,
                                 const bmfontface_t *face,
                                 char               *label,
                                 size_t              cap);

/**
 * Read the weight and slant from a style name such as "Bold-Italic".
 *
 * A style name is an optional weight then an optional "Italic". The weight
 * takes any name listed against bmfontfamily_weight_t; a '-' inside it is
 * ignored, so "Extra-Bold" matches too. A name with no recognised weight
 * counts as Regular.
 *
 * \param[in]  style   Style name, e.g. "SemiBold-Italic".
 * \param[out] weight  Receives the weight.
 * \param[out] slant   Receives the slant.
 */
void bmfontfamily_parse_style(const char            *style,
                              bmfontfamily_weight_t *weight,
                              bmfontfamily_slant_t  *slant);

/**
 * Compare two style names for sorting: by weight, then slant (upright
 * first), then by name.
 *
 * \return Negative, zero or positive, as for strcmp().
 */
int bmfontfamily_style_cmp(const char *a, const char *b);

/**
 * Destroy a family and every face it owns.
 *
 * \param[in] family  Family to destroy; NULL is ignored.
 */
void bmfontfamily_destroy(bmfontfamily_t *family);

/**
 * \return The family name (the directory's leafname). Borrowed.
 */
const char *bmfontfamily_name(const bmfontfamily_t *family);

/**
 * \return The number of faces in the family.
 */
int bmfontfamily_count(const bmfontfamily_t *family);

/**
 * Get a face by index. Faces are ordered by size, then weight, then slant
 * (upright first), then style name.
 *
 * \param[in] family  Family to look in.
 * \param[in] index   0 to bmfontfamily_count() - 1.
 * \return The face, or NULL if \p index is out of range.
 */
const bmfontface_t *bmfontfamily_face(const bmfontfamily_t *family,
                                      int                   index);

/**
 * Find the face with exactly this weight and slant, in the smallest size
 * that has one.
 *
 * \return The face, or NULL if the family has none.
 */
const bmfontface_t *bmfontfamily_find(const bmfontfamily_t *family,
                                      bmfontfamily_weight_t weight,
                                      bmfontfamily_slant_t  slant);

/**
 * Find the face with exactly this size, weight and slant.
 *
 * \param[in] family  Family to look in.
 * \param[in] size    Size, as in bmfontface_t; 0 for an unsized family.
 * \param[in] weight  Weight.
 * \param[in] slant   Slant.
 * \return The face, or NULL if the family has none.
 */
const bmfontface_t *bmfontfamily_find_sized(const bmfontfamily_t *family,
                                            int                   size,
                                            bmfontfamily_weight_t weight,
                                            bmfontfamily_slant_t  slant);

/**
 * \return The number of distinct sizes in the family: 1 for an unsized
 *         family.
 */
int bmfontfamily_size_count(const bmfontfamily_t *family);

/**
 * Get a size by index, smallest first.
 *
 * \param[in] family  Family to look in.
 * \param[in] index   0 to bmfontfamily_size_count() - 1.
 * \return The size (0 for an unsized family), or -1 if \p index is out of
 *         range.
 */
int bmfontfamily_size(const bmfontfamily_t *family, int index);

/**
 * Get the family's size nearest to \p size, the smaller on a tie.
 *
 * \return The size (0 for an unsized family).
 */
int bmfontfamily_nearest_size(const bmfontfamily_t *family, int size);

/**
 * Get the next heavier face of the same size and slant.
 *
 * \return The nearest face of greater weight, or \p face itself if the
 *         family has none heavier.
 */
const bmfontface_t *bmfontfamily_heavier(const bmfontfamily_t *family,
                                         const bmfontface_t   *face);

/**
 * Get the next lighter face of the same size and slant.
 *
 * \return The nearest face of lesser weight, or \p face itself if the family
 *         has none lighter.
 */
const bmfontface_t *bmfontfamily_lighter(const bmfontfamily_t *family,
                                         const bmfontface_t   *face);

/**
 * Switch slant, keeping size and, where possible, weight.
 *
 * \return The face of the requested slant and \p face's size nearest in
 *         weight to \p face (the lighter one on a tie), or \p face itself if
 *         the family has no face of that slant.
 */
const bmfontface_t *bmfontfamily_with_slant(const bmfontfamily_t *family,
                                            const bmfontface_t   *face,
                                            bmfontfamily_slant_t  slant);

#endif /* DPTLIB_BMFONTFAMILY_H */
