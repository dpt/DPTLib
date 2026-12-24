/* framebuf/palettes/palettes.c */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "framebuf/colour.h"
#include "framebuf/colourspace.h"

#include "framebuf/palettes.h"

#define PALETTES_SORT_MAX    256
#define PALETTES_GREY_CHROMA 0.06 /* sort: less (0..1) is a grey */

void define_pico8_palette(colour_t palette[palette_PICO8__LENGTH])
{
  palette[palette_PICO8_BLACK      ] = colour_rgb(0x00, 0x00, 0x00);
  palette[palette_PICO8_DARK_BLUE  ] = colour_rgb(0x1D, 0x2B, 0x53);
  palette[palette_PICO8_DARK_PURPLE] = colour_rgb(0x7E, 0x25, 0x53);
  palette[palette_PICO8_DARK_GREEN ] = colour_rgb(0x00, 0x87, 0x51);
  palette[palette_PICO8_BROWN      ] = colour_rgb(0xAB, 0x52, 0x36);
  palette[palette_PICO8_DARK_GREY  ] = colour_rgb(0x5F, 0x57, 0x4F);
  palette[palette_PICO8_LIGHT_GREY ] = colour_rgb(0xC2, 0xC3, 0xC7);
  palette[palette_PICO8_WHITE      ] = colour_rgb(0xFF, 0xF1, 0xE8);
  palette[palette_PICO8_RED        ] = colour_rgb(0xFF, 0x00, 0x4D);
  palette[palette_PICO8_ORANGE     ] = colour_rgb(0xFF, 0xA3, 0x00);
  palette[palette_PICO8_YELLOW     ] = colour_rgb(0xFF, 0xEC, 0x27);
  palette[palette_PICO8_GREEN      ] = colour_rgb(0x00, 0xE4, 0x36);
  palette[palette_PICO8_BLUE       ] = colour_rgb(0x29, 0xAD, 0xFF);
  palette[palette_PICO8_LAVENDER   ] = colour_rgb(0x83, 0x76, 0x9C);
  palette[palette_PICO8_PINK       ] = colour_rgb(0xFF, 0x77, 0xA8);
  palette[palette_PICO8_LIGHT_PEACH] = colour_rgb(0xFF, 0xCC, 0xAA);
}

/* The standard RISC OS desktop (Wimp) 16-colour palette in native Wimp index
 * order: a greyscale ramp (0-7) then eight colours. */
void define_wimp16_palette(colour_t palette[palette_WIMP16__LENGTH])
{
  palette[palette_WIMP16_WHITE     ] = colour_rgb(0xFF, 0xFF, 0xFF);
  palette[palette_WIMP16_GREY_87   ] = colour_rgb(0xDD, 0xDD, 0xDD);
  palette[palette_WIMP16_GREY_75   ] = colour_rgb(0xBB, 0xBB, 0xBB);
  palette[palette_WIMP16_GREY_62   ] = colour_rgb(0x99, 0x99, 0x99);
  palette[palette_WIMP16_GREY_50   ] = colour_rgb(0x77, 0x77, 0x77);
  palette[palette_WIMP16_GREY_37   ] = colour_rgb(0x55, 0x55, 0x55);
  palette[palette_WIMP16_GREY_25   ] = colour_rgb(0x33, 0x33, 0x33);
  palette[palette_WIMP16_BLACK     ] = colour_rgb(0x00, 0x00, 0x00);
  palette[palette_WIMP16_DARK_BLUE ] = colour_rgb(0x00, 0x44, 0x99);
  palette[palette_WIMP16_YELLOW    ] = colour_rgb(0xEE, 0xEE, 0x00);
  palette[palette_WIMP16_GREEN     ] = colour_rgb(0x00, 0xCC, 0x00);
  palette[palette_WIMP16_RED       ] = colour_rgb(0xDD, 0x00, 0x00);
  palette[palette_WIMP16_CREAM     ] = colour_rgb(0xEE, 0xEE, 0xBB);
  palette[palette_WIMP16_DARK_GREEN] = colour_rgb(0x55, 0x88, 0x00);
  palette[palette_WIMP16_ORANGE    ] = colour_rgb(0xFF, 0xBB, 0x00);
  palette[palette_WIMP16_LIGHT_BLUE] = colour_rgb(0x00, 0xBB, 0xFF);
}

result_t palettes_load_hex(const char *filename,
                           colour_t   *palette,
                           int         max,
                           int        *n)
{
  result_t rc;
  FILE    *fp;
  int      count;
  char     line[32];
  size_t   len;
  colour_t c;

  fp = fopen(filename, "r");
  if (fp == NULL)
    return result_FILE_NOT_FOUND;

  rc    = result_OK;
  count = 0;
  while (fgets(line, sizeof(line), fp) != NULL)
  {
    len       = strcspn(line, "\r\n");
    line[len] = '\0';
    if (len == 0)
      continue; /* blank line */

    if (count == max || colourspace_parse_hex(line, &c) != result_OK)
    {
      rc = result_BAD_ARG;
      break;
    }
    palette[count++] = c;
  }

  fclose(fp);

  if (rc == result_OK && count == 0)
    rc = result_BAD_ARG;
  if (rc == result_OK)
    *n = count;

  return rc;
}

result_t palettes_save_hex(const char     *filename,
                           const colour_t *palette,
                           int             n)
{
  FILE        *fp;
  int          i;
  unsigned int px;
  int          bad;

  fp = fopen(filename, "w");
  if (fp == NULL)
    return result_FOPEN_FAILED;

  for (i = 0; i < n; i++)
  {
    px = palette[i].primary;
    fprintf(fp, "%02x%02x%02x\n",
            (unsigned int) PIXELFMT_Rxxx8888(px),
            (unsigned int) PIXELFMT_xGxx8888(px),
            (unsigned int) PIXELFMT_xxBx8888(px));
  }

  bad = ferror(fp);
  if (fclose(fp) != 0)
    bad = 1;

  return bad ? result_FOPEN_FAILED : result_OK;
}

typedef struct palettes_sortee
{
  int      key;
  colour_t colour;
}
palettes_sortee_t;

static int palettes_sortee_cmp(const void *a, const void *b)
{
  return ((const palettes_sortee_t *) a)->key -
         ((const palettes_sortee_t *) b)->key;
}

/* Exact hues rarely tie, so without the bands luma would never get a say. The
 * first band is centred on red. */
void palettes_sort(colour_t *palette, int n)
{
  palettes_sortee_t sortees[PALETTES_SORT_MAX];
  int               i;
  colourspace_rgb_t rgb;
  colourspace_hsv_t hsv;
  int               band;

  assert(n >= 0 && n <= PALETTES_SORT_MAX);

  for (i = 0; i < n; i++)
  {
    colourspace_from_colour(palette[i], &rgb);
    colourspace_rgb_to_hsv(&rgb, &hsv);
    /* s * v is the chroma: too little of it and the hue is not visible */
    if (hsv.s * hsv.v < PALETTES_GREY_CHROMA)
      band = 0;
    else
      band = 1 + (int) ((hsv.h + 15.0) / 30.0) % 12;

    sortees[i].key    = band * 256 + (int) colour_get_luma(&palette[i]);
    sortees[i].colour = palette[i];
  }

  qsort(sortees, (size_t) n, sizeof(*sortees), palettes_sortee_cmp);

  for (i = 0; i < n; i++)
    palette[i] = sortees[i].colour;
}
