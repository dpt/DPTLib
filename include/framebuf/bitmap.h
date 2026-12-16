/* framebuf/bitmap.h -- bitmap image type */

#ifndef FRAMEBUF_BITMAP_H
#define FRAMEBUF_BITMAP_H

#include <stdint.h>

#include "base/result.h"
#include "framebuf/colour.h"
#include "framebuf/pattern.h"
#include "framebuf/pixelfmt.h"
#include "framebuf/span.h"
#include "geom/box.h"
#include "geom/orient.h"
#include "geom/point.h"
#include "geom/region.h"
#include "geom/size.h"
#include "utils/alloc.h"

/** Common bitmap structure members (used for screens too). */
#define bitmap_COMMON_MEMBERS \
  size2d_t      size;          /**< Width and height of the bitmap in pixels. */ \
  pixelfmt_t    format;        /**< Pixel format of the bitmap. */               \
  int           rowbytes;      /**< Number of bytes per row of the bitmap. */    \
  colour_t     *palette;       /**< Palette of the bitmap, or NULL. */           \
  const span_t *span;          /**< Cached plotting functions for this format. */

/** All members required for a single bitmap. */
#define bitmap_ALL_MEMBERS \
  bitmap_COMMON_MEMBERS \
  void         *base; /**< Base address of the bitmap. */

/** A single bitmap. */
typedef struct bitmap
{
  bitmap_ALL_MEMBERS
}
bitmap_t;

/*
 * Every function here which allocates takes an allocator, `alloc`, first.
 * NULL means \ref alloc_default. A bitmap does not record its allocator, so
 * the caller passes the same one to every function which frees or resizes
 * the bitmap's own blocks, or frees them itself through that allocator.
 */

/**
 * Initialise a previously allocated bitmap structure.
 *
 * \param[in] alloc    Allocator for the palette copy, or NULL.
 * \param[in] bm       Bitmap to initialise.
 * \param[in] size     Width and height of the bitmap in pixels.
 * \param[in] fmt      Pixel format of the bitmap.
 * \param[in] rowbytes Number of bytes per row of the bitmap.
 * \param[in] palette  Palette of the bitmap, or NULL.
 * \param[in] base     Base address of the bitmap.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_init(const alloc_t  *alloc,
                     bitmap_t       *bm,
                     size2d_t        size,
                     pixelfmt_t      fmt,
                     int             rowbytes,
                     const colour_t *palette,
                     void           *base);

/**
 * Initialise a bitmap structure with its own newly allocated pixels, all
 * zero. Its rows are packed with no padding. The caller frees `bm->base` and
 * `bm->palette` through `alloc`.
 *
 * \param[in]  alloc   Allocator for the pixels and palette copy, or NULL.
 * \param[out] bm      Bitmap to initialise.
 * \param[in]  size    Width and height of the bitmap in pixels, both
 *                     positive.
 * \param[in]  fmt     Pixel format of the bitmap.
 * \param[in]  palette Palette of the bitmap, copied in, or NULL.
 * \return \ref result_OK on success, \ref result_BAD_ARG for an empty size,
 *         or \ref result_OOM if out of memory.
 */
result_t bitmap_create(const alloc_t  *alloc,
                       bitmap_t       *bm,
                       size2d_t        size,
                       pixelfmt_t      fmt,
                       const colour_t *palette);

/**
 * Replace a bitmap's palette, reusing its existing palette buffer when one
 * is already allocated and it is large enough. A no-op returning \ref
 * result_OK for formats with no palette (log2bpp > 3).
 *
 * \param[in] alloc   Allocator of the palette, or NULL.
 * \param[in] bm      Bitmap to repalette.
 * \param[in] palette New palette, copied in, or NULL to drop the bitmap's
 *                    palette entirely.
 * \return \ref result_OK on success, \ref result_OOM if a palette buffer
 *         could not be allocated (the bitmap keeps its old palette).
 */
result_t bitmap_set_palette(const alloc_t  *alloc,
                            bitmap_t       *bm,
                            const colour_t *palette);

/**
 * Free a heap-allocated bitmap whose pixels and palette are its own, as \ref
 * bitmap_convert and \ref bitmap_resize return: its pixels, its palette and
 * the structure itself.
 *
 * \param[in] alloc Allocator the bitmap came from, or NULL.
 * \param[in] bm    Bitmap to free, or NULL for a no-op.
 */
void bitmap_destroy(const alloc_t *alloc, bitmap_t *bm);

/**
 * Clear the given bitmap to the specified colour.
 *
 * \param[in] bm       Bitmap to clear.
 * \param[in] colour   Colour to clear the bitmap to.
 */
void bitmap_clear(bitmap_t *bm, colour_t colour);

// it ought to be possible to provide instant flip_y by adjusting the base pointer and negating the rowbytes (which is why rowbytes is signed).
//void bitmap_flip_y(bitmap_t *bm)
//{
//  uint8_t *base;
//
//  base = bm->base;
//  base += bm->height * bm->rowbytes;
//
//  bm->rowbytes = -bm->rowbytes;
//
//  bm->base = base;
//}

/**
 * Fill a rectangle of the bitmap with a repeating 8x8 pattern.
 *
 * A plain pattern paints every pixel in the area, set bits taking
 * `pattern->fg` and clear bits `pattern->bg`. A stencil pattern (one with
 * `pattern_FLAG_STENCIL`) paints only the set-bit pixels, leaving the rest
 * untouched. The tile is phased against `pattern->origin`, so abutting fills
 * with the same origin line up.
 *
 * Supported for 8bpp, 16bpp and 32bpp formats only; other formats return
 * \ref result_NOT_SUPPORTED.
 *
 * \param[in] bm      Bitmap to fill.
 * \param[in] area    Rectangle to fill, clipped to the bitmap bounds. NULL
 *                    fills the whole bitmap.
 * \param[in] pattern Pattern to fill with.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED for an
 *         unsupported pixel format.
 */
result_t bitmap_fill_pattern(bitmap_t        *bm,
                             const box_t     *area,
                             const pattern_t *pattern);

/**
 * Flood fill the 4-connected area of pixels matching the one at `seed` with
 * `colour`.
 *
 * Pixels match only if exactly equal. Nothing is drawn if `seed` is off the
 * bitmap or already `colour`.
 *
 * Supported for unpaletted 32bpp formats and \ref pixelfmt_y8 only; other
 * formats return \ref result_NOT_SUPPORTED.
 *
 * \param[in]  alloc  Allocator for the fill's work stack, or NULL.
 * \param[in]  bm     Bitmap to fill.
 * \param[in]  seed   Pixel to start from.
 * \param[in]  colour Colour to fill with.
 * \param[out] dirty  Bounds of the pixels changed, or an empty box if none.
 *                    May be NULL.
 * \return \ref result_OK on success, \ref result_OOM if the fill ran out of
 *         memory part way (`dirty` still bounds what was filled) or \ref
 *         result_NOT_SUPPORTED for an unsupported pixel format.
 */
result_t bitmap_flood_fill(const alloc_t *alloc,
                           bitmap_t      *bm,
                           point_t        seed,
                           colour_t       colour,
                           box_t         *dirty);

/**
 * Load a PNG image into the given bitmap.
 *
 * A palette-type PNG is kept at its own depth in the smallest matching
 * paletted format (\ref pixelfmt_p1, \ref pixelfmt_p2, \ref pixelfmt_p4 or
 * \ref pixelfmt_p8) with its PLTE (and any tRNS) copied into `bm->palette`.
 * A greyscale PNG is treated the same way (16-bit is reduced to 8), with a
 * ramp of greys as `bm->palette`. RGB PNGs are expanded to a 32bpp
 * `rgbx8888` / `rgba8888` bitmap with no palette.
 *
 * libpng's own working memory comes from `alloc` too.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_load_png(const alloc_t *alloc,
                         bitmap_t      *bm,
                         const char    *filename);

/**
 * Load a PNG image as \ref bitmap_load_png, then expand a paletted result
 * (palette-type or greyscale PNG) to the deep format `fmt`, freeing its
 * pixels and palette. Palette alpha is carried across only when `fmt` has an
 * alpha channel. RGB PNGs are left as `rgbx8888` / `rgba8888`. When `fmt` is
 * \ref pixelfmt_y8 every image, paletted or not, becomes its luma (see \ref
 * colour_get_luma) and alpha is dropped. On failure nothing is left
 * allocated.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \param[in] fmt      Deep format to expand a paletted image to, one that
 *                     \ref bitmap_convert accepts from each paletted format
 *                     (e.g. `rgbx8888`, `rgba8888` or `bgrx8888`), or `y8`.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_load_png_deep(const alloc_t *alloc,
                              bitmap_t      *bm,
                              const char    *filename,
                              pixelfmt_t     fmt);

/**
 * Load a JPEG image into the given bitmap.
 *
 * Baseline and progressive JPEGs are read. A greyscale JPEG becomes a \ref
 * pixelfmt_p8 bitmap with a ramp of greys as `bm->palette`. A colour JPEG
 * becomes an `rgbx8888` bitmap with no palette. CMYK and YCCK JPEGs return
 * \ref result_INCOMPATIBLE.
 *
 * libjpeg's own working memory does not come from `alloc`.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_load_jpeg(const alloc_t *alloc,
                          bitmap_t      *bm,
                          const char    *filename);

/**
 * Load the first image of a GIF87a or GIF89a file into the given bitmap.
 *
 * The image becomes a \ref pixelfmt_p8 bitmap the size of its image
 * descriptor, with its local colour table (else the global one, else a ramp
 * of greys) as `bm->palette`. A transparent index from a graphic control
 * extension gets alpha 0 in the palette. Interlaced images are put in row
 * order. Image data that ends early leaves the remaining pixels at index 0.
 * Later images (animation frames) are ignored.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \return \ref result_OK on success, \ref result_FILE_NOT_FOUND, \ref
 *         result_BAD_ARG for a file that is not a GIF or has no image, or
 *         \ref result_OOM.
 */
result_t bitmap_load_gif(const alloc_t *alloc,
                         bitmap_t      *bm,
                         const char    *filename);

/**
 * Load a PNG, JPEG or GIF image, chosen by the file's signature, as \ref
 * bitmap_load_png, \ref bitmap_load_jpeg or \ref bitmap_load_gif.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_load(const alloc_t *alloc,
                     bitmap_t      *bm,
                     const char    *filename);

/**
 * Affirm whether \ref bitmap_load reads files of a RISC OS filetype.
 *
 * \param[in] riscos RISC OS filetype number, e.g. from \ref
 *                   filetype_from_ext.
 * \return Non-zero for PNG, JPEG and GIF.
 */
int bitmap_loads_filetype(unsigned int riscos);

/**
 * Load a PNG, JPEG or GIF image as \ref bitmap_load, then expand a paletted
 * result to the deep format `fmt` as \ref bitmap_load_png_deep does.
 *
 * \param[in] alloc    Allocator for the pixels and palette, or NULL.
 * \param[in] bm       Bitmap to load the image into.
 * \param[in] filename Filename of the image to load.
 * \param[in] fmt      Deep format to expand a paletted image to.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_load_deep(const alloc_t *alloc,
                          bitmap_t      *bm,
                          const char    *filename,
                          pixelfmt_t     fmt);

/**
 * Save the given bitmap as a PNG image.
 *
 * Supported formats: `bgrx8888` (written as RGB), `bgra8888` (RGBA), and
 * \ref pixelfmt_p8 (written as a palette-type PNG, its `bm->palette`
 * becoming the PLTE, plus a tRNS chunk if any palette entry is non-opaque).
 * Other formats return \ref result_NOT_SUPPORTED, as does a \ref pixelfmt_p8
 * bitmap with no palette. \ref pixelfmt_y8 is written as a greyscale PNG.
 *
 * \param[in] alloc    Allocator for a row buffer and libpng's working
 *                     memory, or NULL.
 * \param[in] bm       Bitmap to save.
 * \param[in] filename Filename to save the image to.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_save_png(const alloc_t  *alloc,
                         const bitmap_t *bm,
                         const char     *filename);

/**
 * Convert the given bitmap into a different pixel format, allocating a new
 * bitmap structure for the result; free it with \ref bitmap_destroy.
 *
 * Supported: a paletted source to `bgrx8888`, `rgbx8888` or `rgba8888` (and
 * `bgra8888` from `p8`), and any pair of the 32bpp formats as \ref
 * bitmap_convert_in_place, including a format to itself (a copy). \ref
 * pixelfmt_y8 converts to and from `rgbx8888`, `rgba8888`, `bgrx8888` and
 * `bgra8888`: a grey becomes opaque, a colour becomes its luma (see \ref
 * colour_get_luma). Compressed sources are refused.
 *
 * \param[in] alloc    Allocator for the result, or NULL.
 * \param[in] bm       Bitmap to convert.
 * \param[in] newfmt   New pixel format.
 * \param[out] newbm   Converted bitmap.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_convert(const alloc_t  *alloc,
                        const bitmap_t *bm,
                        pixelfmt_t      newfmt,
                        bitmap_t      **newbm);

/**
 * As \ref bitmap_convert, but converting into a caller-owned destination
 * bitmap instead of allocating a new one. For a caller that converts the
 * same size and format every frame (e.g. presenting a paletted framebuffer),
 * this avoids an allocate/free pair per conversion: initialise `newbm` once
 * with \ref bitmap_init over a persistent buffer sized for the largest
 * `bm->size` expected, and pass it in on every call.
 *
 * `newbm` must already be initialised with `newbm->size` matching `bm->size`
 * and a `newbm->base` buffer big enough for `newbm->rowbytes *
 * newbm->size.h` bytes of `newfmt` pixels; its format and rowbytes may
 * differ from a prior call, e.g. a smaller `bm->size` reusing a buffer sized
 * for a larger one.
 *
 * \param[in]     bm     Bitmap to convert.
 * \param[in]     newfmt New pixel format.
 * \param[in,out] newbm  Pre-initialised destination bitmap, pixels
 *                       overwritten in place.
 * \return \ref result_OK on success, or appropriate result code otherwise.
 */
result_t bitmap_convert_into(const bitmap_t *bm,
                             pixelfmt_t      newfmt,
                             bitmap_t       *newbm);

/**
 * Convert the given bitmap's pixels to another format of the same depth, in
 * place.
 *
 * Supported: any pair of `rgbx8888`, `rgba8888`, `bgrx8888` and `bgra8888`,
 * swapping red and blue where their orders differ, and any format to itself.
 * An `x` byte becomes opaque alpha when converting to an alpha format; an
 * alpha byte is kept as-is when converting to an `x` format.
 *
 * \param[in,out] bm     Bitmap to convert.
 * \param[in]     newfmt New pixel format.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED for any other
 *         pair of formats.
 */
result_t bitmap_convert_in_place(bitmap_t *bm, pixelfmt_t newfmt);

/**
 * Make `dst` a copy of `src`: same size, format and rowbytes, with its own
 * newly allocated pixels and (for a paletted format) palette. A compressed
 * `src` gives an uncompressed copy, as \ref bitmap_decompress would leave
 * it, so its format and rowbytes are those of the original pixels. The
 * caller frees `dst->base` and `dst->palette`.
 *
 * \param[in]  alloc Allocator for the copy, or NULL.
 * \param[in]  src   Bitmap to copy.
 * \param[out] dst   Bitmap to initialise as the copy.
 * \return \ref result_OK on success, or \ref result_OOM if out of memory.
 */
result_t bitmap_clone(const alloc_t  *alloc,
                      const bitmap_t *src,
                      bitmap_t       *dst);

/**
 * Copy the pixels of `src` over those of `dst`, which must match it in size,
 * format and rowbytes (e.g. one made by \ref bitmap_clone).
 *
 * \param[in]  src Bitmap to copy from.
 * \param[out] dst Bitmap to copy into.
 * \return \ref result_OK on success, \ref result_INCOMPATIBLE if the bitmaps
 *         differ, or \ref result_NOT_SUPPORTED if either is compressed.
 */
result_t bitmap_copy_pixels(const bitmap_t *src, bitmap_t *dst);

/**
 * Make `dst` a copy of the area `box` of `src`: same format, with its own
 * newly allocated pixels and (for a paletted format) palette. Its rows are
 * packed with no padding. The caller frees `dst->base` and `dst->palette`.
 *
 * \param[in]  alloc Allocator for the copy, or NULL.
 * \param[in]  src   Bitmap to copy from.
 * \param[in]  box   Area to copy, wholly within `src` and not empty. For a
 *                   sub-byte format `box->x0` must fall on a byte boundary.
 * \param[out] dst   Bitmap to initialise as the copy.
 * \return \ref result_OK on success, \ref result_BAD_ARG for a box outside
 *         `src` or empty, \ref result_NOT_SUPPORTED for a compressed `src`
 *         or a sub-byte box not starting on a byte, or \ref result_OOM if
 *         out of memory.
 */
result_t bitmap_extract(const alloc_t  *alloc,
                        const bitmap_t *src,
                        const box_t    *box,
                        bitmap_t       *dst);

/**
 * Make `view` a view of the area `box` of `src`. The view shares the pixels
 * and palette of `src`, and keeps its rowbytes. Do not free the view's
 * blocks. Writing to the view writes to `src`.
 *
 * \param[in]  src  Bitmap to view.
 * \param[in]  box  Area to view, wholly within `src` and not empty. For a
 *                  sub-byte format `box->x0` must fall on a byte boundary.
 * \param[out] view Bitmap to initialise as the view.
 * \return \ref result_OK on success, \ref result_BAD_ARG for a box outside
 *         `src` or empty, or \ref result_NOT_SUPPORTED for a compressed
 *         `src` or a sub-byte box not starting on a byte.
 */
result_t bitmap_view(const bitmap_t *src, const box_t *box, bitmap_t *view);

/**
 * Make `dst` a copy of `src` flipped or turned by `orient`: same format,
 * with its own newly allocated pixels and (for a paletted format) palette.
 * Its rows are packed with no padding. The caller frees `dst->base` and
 * `dst->palette`.
 *
 * \param[in]  alloc  Allocator for the copy, or NULL.
 * \param[in]  src    Bitmap to copy from, of 8, 16 or 32 bpp.
 * \param[in]  orient Flip or turn.
 * \param[out] dst    Bitmap to initialise as the copy.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED for a
 *         compressed or sub-byte `src`, \ref result_BAD_ARG for an unknown
 *         `orient`, or \ref result_OOM if out of memory.
 */
result_t bitmap_orient(const alloc_t  *alloc,
                       const bitmap_t *src,
                       orient_t        orient,
                       bitmap_t       *dst);

/** Non-zero if `bm` holds an RLE-compressed (read-only) pixel store. */
#define bitmap_is_compressed(bm) pixelfmt_is_rle((bm)->format)

/**
 * Copy back from `src` the pixels of `box` that lie outside `region`,
 * undoing drawing that strayed beyond it.
 *
 * The bitmaps must share size and format; their row strides may differ.
 * Supported for 8bpp and deeper formats only.
 *
 * \param[out] dst    Bitmap to restore into.
 * \param[in]  src    Bitmap holding the pixels to put back.
 * \param[in]  region Pixels to leave alone.
 * \param[in]  box    Area to restore, clipped to the bitmap bounds. NULL
 *                    restores the whole bitmap.
 * \return \ref result_OK on success, \ref result_INCOMPATIBLE if the bitmaps
 *         differ, or \ref result_NOT_SUPPORTED for a compressed or sub-byte
 *         format.
 */
result_t bitmap_restore_outside_region(bitmap_t       *dst,
                                       const bitmap_t *src,
                                       const region_t *region,
                                       const box_t    *box);

/**
 * Affirm whether any pixel of `bm` is less than opaque.
 *
 * The 32bpp alpha formats are judged pixel by pixel. Paletted formats are
 * judged by their palette: any entry less than opaque counts, used or not.
 * Other formats, and compressed bitmaps, are always opaque.
 *
 * \param[in] bm Bitmap to examine.
 * \return Non-zero if any pixel is less than opaque.
 */
int bitmap_has_transparency(const bitmap_t *bm);

/**
 * The bounds of the pixels of `bm` which are not blank: a pixel is blank
 * when its bits under `mask` equal those of `blank`. So a mask of all ones
 * with the top-left pixel as `blank` bounds what differs from the
 * background, and a mask of a 32bpp format's alpha byte with a `blank` of
 * zero bounds what is not wholly transparent.
 *
 * \param[in] bm    Bitmap to examine, of 8, 16 or 32 bpp. Others, and
 *                  compressed bitmaps, give the whole bitmap.
 * \param[in] blank Pixel value taken as blank.
 * \param[in] mask  Bits of each pixel to compare.
 * \return The bounds (x1,y1 exclusive), or an empty box (\ref BOX_INIT) if
 *         every pixel is blank.
 */
box_t bitmap_content_bounds(const bitmap_t *bm,
                            unsigned int    blank,
                            unsigned int    mask);

/**
 * Zero every fully transparent pixel of `bm`, colour bits included.
 *
 * A colour-keyed image can load with its key colour kept under alpha 0;
 * clearing it lets \ref bitmap_compress encode those pixels as skips. Only
 * the 32bpp alpha formats are changed: other formats, and compressed
 * bitmaps, are left alone.
 *
 * \param[in,out] bm Bitmap to clear.
 */
void bitmap_clear_transparent(bitmap_t *bm);

/**
 * Compress a bitmap's pixels in place into a read-only run-length-encoded
 * blob, replacing `bm->base`. `bm->size`, `bm->palette` and `bm->span` stay
 * valid for the decoded format; `bm->format` gains \ref pixelfmt_RLE_FLAG
 * and `bm->rowbytes` becomes 0. Idempotent (a second call returns \ref
 * result_OK).
 *
 * Suitable for sparse UI art: long single-colour runs and, for the alpha
 * formats, fully-transparent regions collapse to a few bytes, saving RAM and
 * blit-time memory bandwidth. Only \ref screen_copy_bitmap can consume the
 * result; other bitmap operations decline with \ref result_NOT_SUPPORTED.
 *
 * Supported source formats: \ref pixelfmt_y8, the 32bpp `*8888` formats
 * (`bgrx`/`rgbx`/`xbgr`/`xrgb`) and the 32bpp alpha formats
 * (`bgra`/`rgba`/`abgr`/`argb`). Transparent-run compression applies to
 * `bgra8888`/`rgba8888` only.
 *
 * \param[in] alloc Allocator the pixels came from, or NULL.
 * \param[in] bm    Bitmap to compress in place.
 * \return \ref result_OK on success, \ref result_NOT_SUPPORTED for an
 *         unsupported format, \ref result_OOM on allocation failure.
 */
result_t bitmap_compress(const alloc_t *alloc, bitmap_t *bm);

/**
 * Reverse \ref bitmap_compress, restoring a raw `rowbytes`-strided pixel
 * buffer byte-for-byte. `bm->format` loses \ref pixelfmt_RLE_FLAG and
 * `bm->rowbytes` is restored. A no-op returning \ref result_OK if `bm` is
 * not compressed.
 *
 * \param[in] alloc Allocator the pixels came from, or NULL.
 * \param[in] bm    Bitmap to decompress in place.
 * \return \ref result_OK on success, \ref result_OOM on allocation failure.
 */
result_t bitmap_decompress(const alloc_t *alloc, bitmap_t *bm);

/** Resampling filter for \ref bitmap_resize. */
typedef enum bitmap_resample
{
  bitmap_resample_NEAREST,  /**< Nearest neighbour: blocky. */
  bitmap_resample_BILINEAR, /**< Bilinear: smooth. */
  bitmap_resample_BOX,      /**< Area average: free of ringing. */
  bitmap_resample_BSPLINE,  /**< Cubic B-spline: softest, no ringing. */
  bitmap_resample_GAUSSIAN, /**< Gaussian: soft, no ringing. */
  bitmap_resample_HERMITE,  /**< Hermite: narrow, no ringing. */
  bitmap_resample_MITCHELL, /**< Mitchell-Netravali: balanced. */
  bitmap_resample_CUBIC,    /**< Catmull-Rom: sharp. */
  bitmap_resample_LANCZOS2, /**< Lanczos2: sharp, faster than Lanczos3. */
  bitmap_resample_LANCZOS3, /**< Lanczos3: sharpest, best for shrinking. */
  bitmap_resample__LIMIT
}
bitmap_resample_t;

/**
 * Resample a 32bpp bitmap to a new size, allocating a new bitmap for the
 * result. Any 32bpp format works; alpha is interpolated without
 * premultiplying.
 *
 * With `linear` set, blending of the colour lanes is done in linear light,
 * taking the pixels as sRGB, which avoids darkened edges when shrinking.
 * Alpha and padding lanes are always blended as stored. Nearest neighbour
 * ignores `linear`.
 *
 * When shrinking, every method except \ref bitmap_resample_NEAREST and \ref
 * bitmap_resample_BOX widens its kernel by the shrink factor, so all source
 * pixels contribute and the result does not alias.
 *
 * \ref bitmap_resample_BOX averages every source pixel under each result
 * pixel. It behaves as bilinear unless the result is narrower or shorter
 * than `bm`.
 *
 * \ref bitmap_resample_BSPLINE, \ref bitmap_resample_GAUSSIAN and \ref
 * bitmap_resample_HERMITE have no negative lobes, so they never ring. The
 * first two blur even when enlarging.
 *
 * \ref bitmap_resample_MITCHELL trades sharpness for less ringing than \ref
 * bitmap_resample_CUBIC.
 *
 * \ref bitmap_resample_CUBIC is Catmull-Rom bicubic: sharper than bilinear
 * both ways, at the cost of slight ringing at hard edges (clamped to range).
 *
 * \ref bitmap_resample_LANCZOS2 has four taps per axis at unit scale, like
 * bicubic, and shrinks about as sharply.
 *
 * \ref bitmap_resample_LANCZOS3 keeps the most detail when shrinking, at the
 * cost of six taps per axis and ringing (clamped to range) a little wider
 * than bicubic's.
 *
 * Free the result with \ref bitmap_destroy.
 *
 * \param[in]  alloc  Allocator for the result and work buffers, or NULL.
 * \param[in]  bm     Bitmap to resample.
 * \param[in]  size   Width and height of the result, both above zero.
 * \param[in]  method Resampling filter.
 * \param[in]  linear Non-zero to blend in linear light.
 * \param[out] out    Resampled bitmap.
 * \return \ref result_OK on success, \ref result_BAD_ARG for an empty size
 *         or unknown method, \ref result_NOT_SUPPORTED for a non-32bpp or
 *         compressed source, \ref result_OOM on allocation failure.
 */
result_t bitmap_resize(const alloc_t    *alloc,
                       const bitmap_t   *bm,
                       size2d_t          size,
                       bitmap_resample_t method,
                       int               linear,
                       bitmap_t        **out);

#endif /* FRAMEBUF_BITMAP_H */
