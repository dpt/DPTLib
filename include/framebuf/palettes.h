/* framebuf/palettes.h -- standard palettes */

#ifndef PALETTES_H
#define PALETTES_H

#include "base/result.h"
#include "framebuf/colour.h"

/* PICO-8 palette */

#define palette_PICO8_BLACK        (0)
#define palette_PICO8_DARK_BLUE    (1)
#define palette_PICO8_DARK_PURPLE  (2)
#define palette_PICO8_DARK_GREEN   (3)
#define palette_PICO8_BROWN        (4)
#define palette_PICO8_DARK_GREY    (5)
#define palette_PICO8_LIGHT_GREY   (6)
#define palette_PICO8_WHITE        (7)
#define palette_PICO8_RED          (8)
#define palette_PICO8_ORANGE       (9)
#define palette_PICO8_YELLOW      (10)
#define palette_PICO8_GREEN       (11)
#define palette_PICO8_BLUE        (12)
#define palette_PICO8_LAVENDER    (13)
#define palette_PICO8_PINK        (14)
#define palette_PICO8_LIGHT_PEACH (15)
#define palette_PICO8__LENGTH     (16)

/* RISC OS desktop (Wimp) 16-colour palette, in native Wimp index order */

#define palette_WIMP16_WHITE       (0)
#define palette_WIMP16_GREY_87     (1)
#define palette_WIMP16_GREY_75     (2)
#define palette_WIMP16_GREY_62     (3)
#define palette_WIMP16_GREY_50     (4)
#define palette_WIMP16_GREY_37     (5)
#define palette_WIMP16_GREY_25     (6)
#define palette_WIMP16_BLACK       (7)
#define palette_WIMP16_DARK_BLUE   (8)
#define palette_WIMP16_YELLOW      (9)
#define palette_WIMP16_GREEN      (10)
#define palette_WIMP16_RED        (11)
#define palette_WIMP16_CREAM      (12)
#define palette_WIMP16_DARK_GREEN (13)
#define palette_WIMP16_ORANGE     (14)
#define palette_WIMP16_LIGHT_BLUE (15)
#define palette_WIMP16__LENGTH    (16)

/**
 * Define the PICO-8 palette.
 *
 * \param[out] palette PICO-8 palette.
 */
void define_pico8_palette(colour_t palette[palette_PICO8__LENGTH]);

/**
 * Define the RISC OS 16-colour desktop (Wimp) palette in native Wimp index
 * order, addressed by the `palette_WIMP16_*` names.
 *
 * \param[out] palette RISC OS 16-colour palette.
 */
void define_wimp16_palette(colour_t palette[palette_WIMP16__LENGTH]);

/**
 * Load a `.hex` palette file, the format Lospec exports: one colour per line
 * as "RRGGBB" (anything \ref colourspace_parse_hex accepts). Blank lines and
 * CR/LF endings are allowed.
 *
 * \param[in]  filename Filename of the palette to load.
 * \param[out] palette  Colours read, with room for "max" entries.
 * \param[in]  max      Capacity of "palette".
 * \param[out] n        Number of colours read. Set only on success.
 * \return \ref result_OK on success, \ref result_FILE_NOT_FOUND if the file
 *         cannot be opened, or \ref result_BAD_ARG if a line is not a
 *         colour, the file holds no colours or more than "max".
 */
result_t palettes_load_hex(const char *filename,
                           colour_t   *palette,
                           int         max,
                           int        *n);

/**
 * Save a palette as a `.hex` file, one "rrggbb" line per colour, which \ref
 * palettes_load_hex reads back. Alpha is dropped.
 *
 * \param[in] filename Filename to write.
 * \param[in] palette  Colours to write.
 * \param[in] n        Number of colours.
 * \return \ref result_OK on success, or \ref result_FOPEN_FAILED if the file
 *         cannot be opened or written.
 */
result_t palettes_save_hex(const char     *filename,
                           const colour_t *palette,
                           int             n);

/**
 * Sort a palette for display: greys first, then the colours by hue from red.
 * Hues are taken in bands of 30 degrees, and each band and the greys run
 * from dark to light. Colours too weak for their hue to show count as greys.
 *
 * \param[in,out] palette Colours to sort.
 * \param[in]     n       Number of colours, at most 256.
 */
void palettes_sort(colour_t *palette, int n);

#endif /* PALETTES_H */
