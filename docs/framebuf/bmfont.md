# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > bmfont

"bmfont" is a sub-library of DPTLib for drawing proportionally spaced bitmap fonts. It reads font definitions from PNG files like this:

![DPT-Henry Font](../resources/bmfonts/DPT-Henry/Regular.png)

or this:

![DPT-Digits Font](../resources/bmfonts/DPT-Digits/10/Regular.png)

or even this:

![Tiny Font](../resources/bmfonts/Tiny/Regular.png)

...which have the glyphs laid out in a grid, with extra lines inserted, that define the advance widths.

- It can draw to 1, 2, 4bpp, 16bpp (`rgb565`, `rgbx5551`) and 32bpp format screens at the time of writing.
- It supports both opaque and transparent backgrounds.
- Its rendering should be reasonably quick.

## PNG Font Format

The PNG should be 32 characters wide: bmfont works out the character dimensions from the total PNG size. It should be a paletted (colour type 3), 2 bits-per-pixel image with a four-entry palette:

- 0 -- background
- 1 -- glyph ink
- 2 -- advance-width marker (row 0 of each glyph cell: one pixel per column, present wherever that column's glyph should draw, sets the advance width)
- 3 -- grid/baseline (see below)

Pixel value 3 draws the cell's left sidebearing line (cosmetic only) plus two full-width rows that `bmfont_create` reads back to work out `ascent` and `descent`: one at the font's baseline, one at the cell bottom. It scans the first cell with no ink (normally the space glyph in grid column 0; see [Metrics](#metrics)) for the first two full-width rows of value-3 pixels within the cell body; the first is the baseline (its offset from the top of the cell is the ascent) and the second is the cell bottom (its offset from the baseline is the descent). A font predating this convention (no such rows found) falls back to treating the whole cell as ascent, with zero descent.

`tools/bmfont/ttf2bmfont.py` generates conforming PNGs from a TTF automatically. `--no-grid` omits all the value-3 pixels, baseline row included -- don't pass it, or `bmfont_create` will fall back to the no-descender default for that font.

## Unicode Mapping

The PNG format above is unchanged. Unicode coverage is added by a TrueType-style character map (cmap) that maps codepoints to cells:

- **Glyph IDs.** Every cell in the PNG is a glyph, numbered in reading order: glyph ID = row × 32 + column. Blank trailing cells count, so a PNG with R rows has 32 × R glyphs and an ID never depends on content.
- **Unicode → glyph.** The cmap maps each codepoint to at most one glyph. Many codepoints may share a glyph (e.g. Latin A and Greek Alpha, or NBSP and space). Cells no codepoint reaches are ignored, so the PNG needn't be in any particular order.
- **Presence.** The cmap alone decides which codepoints exist. A mapped cell with no advance-width (value 2) pixels is a legitimate zero-advance glyph, such as a combining mark (placing it over its base glyph is a runtime concern).
- **Missing glyphs.** A codepoint the font lacks comes from its fallback font, if set (see [Fallback](#fallback)). Failing that, the glyph mapped from U+FFFD REPLACEMENT CHARACTER, if present, serves as .notdef. Otherwise the renderer draws a 1px hollow box as tall as the ascent, sitting on the baseline, and advances by the cell width. Unmapped codepoints below U+0020 are control characters: they draw nothing and advance nothing.

### The `.map` sidecar

The cmap lives in a plain-text sidecar next to the PNG, found by replacing the trailing `png` of the font's path with `map` (`Foo.png` → `Foo.map`, or `Foo/png` → `Foo/map` on RISC OS). Keeping it out of the PNG means the image can be round-tripped through a paint tool or Aseprite without losing it.

Each line is a sequential group, as in TrueType cmap format 12: a codepoint range and the glyph ID of its first codepoint, with subsequent codepoints taking consecutive glyphs. A single codepoint is a group of one.

```
# GrongyUI
U+0020..U+007E  0     # ASCII
U+00A0          0     # NBSP shares space
U+00A1..U+00FF  95
U+2190..U+2193  192   # arrows
```

- Codepoints are written `U+` followed by hex digits; the `U+` prefix is required so that bare-word lines remain free for future keywords. Glyph IDs are decimal.
- `#` starts a comment; blank lines are ignored.
- Groups must be in strictly ascending codepoint order and must not overlap.
- Every glyph a group reaches must be less than the glyph count (32 × rows).
- Codepoints must not exceed U+10FFFF.

Any violation makes `bmfont_create` fail with `result_BMFONT_BAD_MAP` rather than load a partially mapped font.

With no sidecar the font uses an implicit single group, `U+0020..` → glyph 0, ending at the last cell that has a non-empty advance-width strip. Trailing blank cells stay unmapped, so codepoints beyond the drawn glyphs still reach .notdef or a fallback font. All existing fonts therefore load as before.

### Metrics

The ascent and descent rows (see above) are read from the first cell that contains no ink (value 1), rather than always from grid column 0. For a Latin font that is still the space glyph; for a font whose first row is, say, arrows it is the first empty cell.

### Out of scope for the format

Coverage spanning several PNGs is a runtime concern: a glyph missing from one font is taken from its fallback (see [Fallback](#fallback)). Wide (double-cell) glyphs belong in a separate font with a larger cell. Colour glyphs would need a different format.

## Setup

#### Make a bitmap and a screen:

1. `bitmap_init()` to create a `bitmap_t` for your destination buffer.
2. `screen_for_bitmap()` to create a `screen_t` from the `bitmap_t`.

#### Open a font:

`bmfont_create()` to load a font from a PNG, returning a font handle.

## Measuring

Use `bmfont_measure()` to measure and determine split points for runs of text:

```C
result_t bmfont_measure(bmfont_t       *bmfont,
                        const char     *text,
                        int             textlen,
                        bmfont_width_t  target_width,
                        int            *split_point,
                        bmfont_width_t *actual_width);
```

It requires a font handle, a pointer to some text, the number of bytes to consider and a target width. It returns a split point in bytes, and an actual width (both are optional - pass `NULL` if not required).

Units are in pixels.

Text is UTF-8 throughout. Lengths and indices count bytes, and any split point or caret index bmfont returns falls on a character boundary. Each malformed byte counts as U+FFFD.

## Drawing

Use `bmfont_draw()` to draw runs of text:

```C
result_t bmfont_draw(bmfont_t      *bmfont,
                     screen_t      *scr,
                     const char    *text,
                     int            len,
                     colour_t       fg,
                     colour_t       bg,
                     const point_t *pos,
                     point_t       *end_pos);
```

It requires a font handle, the screen to draw to, a pointer to some text, the number of bytes to consider, foreground and background colours, and a start position. It returns an end position (optional - pass `NULL` if not required).

The screen origin is at the top left. `pos` and `end_pos` are baseline positions, not the top-left of the glyph cells -- use `bmfont_get_info()`'s `ascent` out-param to convert from a top-left layout position (`baseline_y = top_y + ascent`).

```C
void bmfont_get_info(bmfont_t *bmfont,
                     int      *width,
                     int      *height,
                     int      *ascent,
                     int      *descent);
```

Returns the font's cell width, cell height, ascent and descent (any may be `NULL` if not required).

## Fallback

`bmfont_set_fallback()` names a second font to supply the glyphs that a font lacks, e.g. GrongyUI falling back to Symbols. Measuring, caret placement and drawing all follow it. Fallback glyphs sit on the same baseline. The background still fills the first font's cell height. ASCII never falls back, because a symbol font can key pictograms on ASCII codes. A codepoint that neither font maps draws the first font's .notdef. `bmfontcache_set_fallback()` sets the fallback of every font in a cache, including those it loads later.

## Font families

Fonts live one level down, grouped by family: `resources/bmfonts/<Family>/<Style>.png`, with the `.map` sidecar beside it. Every font has a directory, even a family of one (`Tiny/Regular.png`). A family with more than one size keeps each size in a subdirectory named for its pixel height: `DPT-Digits/10/Regular.png` and `DPT-Digits/20/Regular.png`. A sized face's label is `Family/Size Style`, e.g. `DPT-Digits/20 Bold`.

A style name is an optional weight followed by an optional `Italic`, so `Bold.png`, `Italic.png` and `Bold-Italic.png` are all valid. The weights follow the CSS `font-weight` names, lightest first: `Thin` (or `Hairline`), `ExtraLight` (`UltraLight`), `Light`, `Regular` (`Normal`), `Medium`, `SemiBold` (`DemiBold`), `Bold`, `ExtraBold` (`UltraBold`), `Black` (`Heavy`) and `ExtraBlack` (`UltraBlack`). A `-` may separate the weight from `Italic`, and any `-` inside the weight is ignored (`Extra-Bold`). A name with no recognised weight counts as `Regular`. Faces sort by weight, then upright before italic.

`framebuf/bmfontfamily.h` reads a family's directory listing (no PNG is loaded) and answers style questions:

```c
bmfontfamily_t     *family;
const bmfontface_t *face;
bmfont_t           *font;

bmfontfamily_scan("resources/bmfonts/GrongyUI", &family);
face = bmfontfamily_find(family, bmfontfamily_WEIGHT_REGULAR,
                         bmfontfamily_SLANT_UPRIGHT);
face = bmfontfamily_heavier(family, face);   /* the Bold face */
bmfontcache_acquire(cache, face->path, &font);
bmfontfamily_destroy(family);
```

`bmfontfamily_heavier()` and `bmfontfamily_lighter()` step to the nearest face of the same slant and return the face they were given when there is nowhere further to go. `bmfontfamily_with_slant()` switches slant, keeping the weight or the nearest one.

`bmfont_enumerate()` walks every family under a directory and reports each face as a `Family Style` label (e.g. `GrongyUI Bold`), which `bmfontfamily_label_path()` turns back into a path.

### Monospaced fonts

`bmfont_is_monospace()` reports whether a loaded font is monospaced by design: every mapped glyph has the same advance width, zero-advance glyphs aside. The font needs no marker. `bmfont_enumerate_monospace()` works like `bmfont_enumerate()` but reports only those fonts. It must load each font to find out, so keep the result.

To line text up in columns, take the column width from `bmfont_get_pitch()`. Do not measure one character: `bmfont_measure()` leaves out the last glyph's letter spacing.

Monospaced by design is not the same as `bmfont_FLAG_MONOSPACE`, which forces any font to a fixed pitch.

## Editing

A font editor changes a loaded font in place. Each call costs about the same however big the font is, so a font that other code draws with can show each edit at once.

- `bmfont_create_blank()` makes a font with no ink. Every glyph advances by the cell width.
- `bmfont_get_ink()` and `bmfont_set_ink()` read and change one pixel of a glyph.
- `bmfont_get_advance()` and `bmfont_set_advance()` read and change a glyph's advance width as stored: the count of value-2 pixels, without the letter-spacing pixel added at use.
- `bmfont_set_ascent()` moves the baseline. The cell bottom stays where it is.
- `bmfont_add_rows()` adds rows of 32 blank cells. An implicit cmap grows to reach them. A cmap from a `.map` sidecar does not change.
- `bmfont_remove_rows()` removes rows of 32 cells from the end. Codepoints that mapped to a removed cell become unmapped. An implicit cmap shrinks with the cells.
- `bmfont_get_codepoints()` lists the codepoints that map to a glyph.
- `bmfont_set_codepoints()` replaces the codepoints that map to a glyph. A codepoint mapped to another glyph moves. The cmap then stops being implicit.
- `bmfont_save_png()` writes the font back as a PNG. It writes no `.map` sidecar.
- `bmfont_save_map()` writes the cmap as a `.map` sidecar, with an optional comment header. It joins consecutive codepoints on consecutive glyphs into one line.

The writer puts the advance-width pixels at the left of each strip and draws the grid where `ttf2bmfont.py` does. So saving a loaded font keeps its glyphs and metrics, but moves any cosmetic pixels a hand-drawn font has elsewhere. A font loaded without baseline rows is saved without a grid, so it loads back with the same metrics. A font cannot be saved if every glyph in one row of 32 cells has a zero advance width, because the loader finds the cell height from those pixels.

## Limitations

- Font fallback is one level deep: a fallback font's own fallback is not consulted.
- There's no tracking or kerning.
