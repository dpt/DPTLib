/* framebuf/bmfont/test/bmfont-test.c */

#include <assert.h>
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#ifdef FORTIFY
#include "fortify/fortify.h"
#endif

#include "base/result.h"
#include "base/utils.h"
#include "io/path.h"
#include "framebuf/colour.h"
#include "framebuf/palettes.h"
#include "framebuf/pixelfmt.h"

#include "framebuf/bmfont.h"
#include "framebuf/bmfontfamily.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

#ifdef USE_SDL

#include <SDL3/SDL.h>

typedef struct sdlstate
{
  SDL_Window   *window;
  SDL_Renderer *renderer;
  SDL_Texture  *texture;
}
sdlstate_t;

void PrintEvent(const SDL_Event *event)
{
  switch (event->type)
  {
  case SDL_EVENT_WINDOW_SHOWN:
    SDL_Log("Window %u shown", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_HIDDEN:
    SDL_Log("Window %u hidden", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_EXPOSED:
    SDL_Log("Window %u exposed", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_MOVED:
    SDL_Log("Window %u moved to %d,%d",
            event->window.windowID, event->window.data1,
            event->window.data2);
    break;
  case SDL_EVENT_WINDOW_RESIZED:
    SDL_Log("Window %u resized to %dx%d",
            event->window.windowID, event->window.data1,
            event->window.data2);
    break;
  case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    SDL_Log("Window %u pixel size changed to %dx%d",
            event->window.windowID, event->window.data1,
            event->window.data2);
    break;
  case SDL_EVENT_WINDOW_MINIMIZED:
    SDL_Log("Window %u minimized", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_MAXIMIZED:
    SDL_Log("Window %u maximized", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_RESTORED:
    SDL_Log("Window %u restored", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_MOUSE_ENTER:
    SDL_Log("Mouse entered window %u", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_MOUSE_LEAVE:
    SDL_Log("Mouse left window %u", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_FOCUS_GAINED:
    SDL_Log("Window %u gained keyboard focus", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_FOCUS_LOST:
    SDL_Log("Window %u lost keyboard focus", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    SDL_Log("Window %u closed", event->window.windowID);
    break;
  case SDL_EVENT_WINDOW_HIT_TEST:
    SDL_Log("Window %u has a special hit test", event->window.windowID);
    break;
  default:
    SDL_Log("Window %u got unknown event %d",
            event->window.windowID, event->type);
    break;
  }
}

static result_t start_sdl(sdlstate_t *state, int width, int height)
{
  if (!SDL_Init(SDL_INIT_VIDEO))
  {
    fprintf(stderr, "Error: SDL_Init: %s\n", SDL_GetError());
    goto failure;
  }

  state->window = SDL_CreateWindow("DPTLib SDL Test",
                                   width, height,
                                   SDL_WINDOW_RESIZABLE);
  if (state->window == NULL)
  {
    fprintf(stderr, "Error: SDL_CreateWindow: %s\n", SDL_GetError());
    goto failure;
  }

  state->renderer = SDL_CreateRenderer(state->window, NULL);
  if (state->renderer == NULL)
  {
    fprintf(stderr, "Error: SDL_CreateRenderer: %s\n", SDL_GetError());
    goto failure;
  }

  SDL_SetRenderVSync(state->renderer, 1);

  state->texture = SDL_CreateTexture(state->renderer,
                                     SDL_PIXELFORMAT_ARGB8888,
                                     SDL_TEXTUREACCESS_STREAMING,
                                     width, height);
  if (state->texture == NULL)
  {
    fprintf(stderr, "Error: SDL_CreateTexture: %s\n", SDL_GetError());
    goto failure;
  }

  if (!SDL_SetTextureBlendMode(state->texture, SDL_BLENDMODE_NONE))
  {
    fprintf(stderr, "Error: SDL_SetTextureBlendMode: %s\n", SDL_GetError());
    goto failure;
  }

  return result_OK;


failure:
  return result_NOT_SUPPORTED; /* not ideal */
}

static void stop_sdl(sdlstate_t *state)
{
  if (state == NULL)
    return;

  SDL_DestroyTexture(state->texture);
  SDL_DestroyRenderer(state->renderer);
  SDL_DestroyWindow(state->window);

  SDL_Quit();
}

#endif /* SDL */

/* ----------------------------------------------------------------------- */

typedef struct bmtestfont
{
  const char   *filename;
  bmfont_t     *bmfont;
  int           width, height;
}
bmtestfont_t;

typedef struct bmtestline
{
  int           font_index;
  unsigned char fg, bg; /* palette indices */
  point_t       origin;
  const char   *string;
}
bmtestline_t;

/* ----------------------------------------------------------------------- */

#define MAXFONTS 9

static bmtestfont_t bmfonts[MAXFONTS] =
{
  { "DPT-Daydream Regular",   NULL },
  { "ZX-GliderRider Regular", NULL },
  { "Tiny Regular",           NULL },
  { "DPT-Henry Regular",      NULL },
  { "DPT-CookeTall Regular",  NULL },
  { "MS Sans Serif Regular",  NULL },
  { "DPT-Digits/10 Regular",  NULL },
  { "DPT-Digits/10 Bold",     NULL },
  { "DPT-Digits/20 Bold",     NULL } /* 24px-wide glyphs: exercises the _4w_
                                      * (17-32px) draw variants */
};

/* Fixture PNGs not in bmfonts[] above (which is the Latin-text set the
 * clipping/layout tests draw lorem_ipsum with) but which the enumerate test
 * must still see, since it just walks the fixture directory: Symbols is not
 * Latin text; 04b_03, 04b_25, GrongyUI, Nokia and SF-Embers are tiny pixel
 * faces added for the Wuss demo tasks; DPT-Digits/20 Regular is the
 * regular-weight counterpart of the bold size 20 font already covered above.
 * Labels are "Family Style", or "Family/Size Style" for a sized face, as
 * bmfont_enumerate reports them. */
#define MAXFONTS_ENUM 16

static const char *bmfonts_enum_extra[MAXFONTS_ENUM - MAXFONTS] =
{
  "Symbols Regular",
  "04b_03 Regular",
  "04b_25 Regular",
  "GrongyUI Regular",
  "Nokia Regular",
  "SF-Embers Regular",
  "DPT-Digits/20 Regular"
};

/* ----------------------------------------------------------------------- */

static const char lorem_ipsum[] =
"Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod "
"tempor incididunt ut labore et dolore magna aliqua. Ut enim ad minim veniam, "
"quis nostrud exercitation ullamco laboris nisi ut aliquip ex ea commodo "
"consequat. Duis aute irure dolor in reprehenderit in voluptate velit esse "
"cillum dolore eu fugiat nulla pariatur. Excepteur sint occaecat cupidatat non "
"proident, sunt in culpa qui officia deserunt mollit anim id est laborum.";

static const char *pangrams[] =
{
  "A quart jar of oil mixed with zinc oxide makes a very bright paint.",
  "A quick movement of the enemy will jeopardize six gunboats.",
  "A wizard's job is to vex chumps quickly in fog.",
  "Amazingly few discotheques provide jukeboxes.",
  "Few black taxis drive up major roads on quiet hazy nights.",
  "Jack quietly moved up front and seized the big ball of wax.",
  "Jackdaws love my big sphinx of quartz.",
  "Just keep examining every low bid quoted for zinc etchings.",
  "Just work for improved basic techniques to maximize your typing skill.",
  "My girl wove six dozen plaid jackets before she quit.",
  "Pack my box with five dozen liquor jugs.",
  "Six big devils from Japan quickly forgot how to waltz.",
  "Six boys guzzled cheap raw plum vodka quite joyfully.",
  "Sixty zippers were quickly picked from the woven jute bag.",
  "The five boxing wizards jump quickly.",
  "The public was amazed to view the quickness and dexterity of the juggler.",
  "The quick brown fox jumps over the lazy dog.",
  "We promptly judged antique ivory buckles for the next prize.",
  "Whenever the black fox jumped the squirrel gazed suspiciously."
};

/* ----------------------------------------------------------------------- */

typedef struct bmfontteststate
{
  int         scr_width, scr_height;
  bitmap_t    bm;
  screen_t    scr;
  colour_t    palette[256]; /* p8 screens need every entry */
  colour_t    transparent;
  int         background_colour_index;
#ifdef USE_SDL
  sdlstate_t  sdl_state;
#endif
}
bmfontteststate_t;

static result_t bmfont_clipping_test(bmfontteststate_t *state)
{
  const point_t centres[] =
  {
    {  0                   , state->scr_height * 0 / 4 },
    {  state->scr_width / 2, state->scr_height * 0 / 4 },
    {  state->scr_width    , state->scr_height * 0 / 4 },

    {  0                   , state->scr_height * 1 / 4 },
    {  state->scr_width / 2, state->scr_height * 1 / 4 },
    {  state->scr_width    , state->scr_height * 1 / 4 },

    {  0                   , state->scr_height * 2 / 4 },
    {  state->scr_width / 2, state->scr_height * 2 / 4 },
    {  state->scr_width    , state->scr_height * 2 / 4 },

    {  0                   , state->scr_height * 3 / 4 },
    {  state->scr_width / 2, state->scr_height * 3 / 4 },
    {  state->scr_width    , state->scr_height * 3 / 4 },

    {  0                   , state->scr_height * 4 / 4 },
    {  state->scr_width / 2, state->scr_height * 4 / 4 },
    {  state->scr_width    , state->scr_height * 4 / 4 },
  };

  result_t rc = result_OK;
  int      font;
  int      transparent;
  char     leafname[DPTLIB_MAXPATH];

  for (font = 0; font < MAXFONTS; font++)
  {
    for (transparent = 0; transparent < 2; transparent++)
    {
      int fontwidth, fontheight, fontascent;
      int i;

      bitmap_clear(&state->bm, state->palette[palette_PICO8_DARK_GREEN]);

      bmfont_get_info(bmfonts[font].bmfont, &fontwidth, &fontheight,
                      &fontascent, NULL);

      for (i = 0; i < NELEMS(centres); i++)
      {
        const int nchars = 26;
        int       stringwidth;
        point_t   pos;
        colour_t  bg;

        rc = bmfont_measure(bmfonts[font].bmfont,
                            lorem_ipsum,
                            nchars,
                            NULL,
                            INT_MAX,
                            NULL,
                           &stringwidth);
        if (rc)
          return rc;

        pos.x = centres[i].x - stringwidth / 2;
        pos.y = centres[i].y - fontheight  / 2 + fontascent;

        bg = transparent ? state->transparent : state->palette[palette_PICO8_GREEN];

        if (transparent)
        {
          const point_t shadow_offset = {1, 1};

          rc = bmfont_draw_relief(bmfonts[font].bmfont,
                                 &state->scr,
                                  lorem_ipsum,
                                  nchars,
                                  state->palette[palette_PICO8_WHITE],
                                  state->palette[palette_PICO8_BLACK],
                                  NULL,
                                 &pos,
                                 &shadow_offset,
                                  NULL /*endpos*/);
          if (rc)
            return rc;
        }
        else
        {
          rc = bmfont_draw(bmfonts[font].bmfont,
                          &state->scr,
                           lorem_ipsum,
                           nchars,
                           state->palette[palette_PICO8_WHITE],
                           bg,
                           NULL,
                          &pos,
                           NULL /*endpos*/);
          if (rc)
            return rc;
        }
      }

      snprintf(leafname, sizeof(leafname),
               "bmfont-clipping-font-%d%s-%dbpp",
               font,
               transparent ? "-transparent" : "-filled",
               1 << pixelfmt_log2bpp(state->scr.format));
      bitmap_save_png(NULL, &state->bm, pathf("%s%s.png", DPTLIB_TMPPREFIX, leafname));
    }
  }

  return result_TEST_PASSED;
}

static result_t bmfont_layout_test(bmfontteststate_t *state)
{
  result_t rc = result_OK;
  int      font;
  int      transparent;

  for (font = 0; font < MAXFONTS; font++)
  {
    for (transparent = 0; transparent < 2; transparent++)
    {
      bmfont_t   *bmfont    = bmfonts[font].bmfont;
      int         glyphwidth, glyphheight, glyphascent;
      const char *string;
      size_t      stringlen;
      point_t     origin    = {0,0};
      char        leafname[256];

      bitmap_clear(&state->bm, state->palette[palette_PICO8_DARK_GREEN]);

      bmfont_get_info(bmfont, &glyphwidth, &glyphheight, &glyphascent, NULL);
      origin.y += glyphascent;

      for (;;)
      {
        string    = lorem_ipsum;
        stringlen = strlen(lorem_ipsum);

        do
        {
          int            absolute_break;
          int            friendly_break;
          bmfont_width_t width;
          point_t        endpos;
          colour_t       bg;
          int            newline = 0;

          (void) bmfont_measure(bmfont,
                                string,
                          (int) stringlen,
                                NULL,
                                state->scr_width - origin.x,
                               &absolute_break, /* if no break returns strlen */
                               &width);

          friendly_break = absolute_break;
          if (absolute_break < stringlen) /* if string did need breaking */
          {
            /* Try to split at spaces */
            for (friendly_break = absolute_break - 1; friendly_break >= 0; friendly_break--)
              if (isspace(string[friendly_break]))
                break;

            if (friendly_break < 0)
            {
              /* If no spaces found, break within word */
              friendly_break = absolute_break;
            }
            else
            {
              /* Space found, skip it */
              assert(isspace(string[friendly_break]));
              friendly_break++;
            }

            newline = 1;
          }

          bg = transparent ? state->transparent : state->palette[palette_PICO8_GREEN];

          rc = bmfont_draw(bmfont,
                          &state->scr,
                           string,
                           friendly_break,
                           state->palette[palette_PICO8_WHITE],
                           bg,
                           NULL,
                          &origin,
                          &endpos);
          if (rc)
            return rc;

          if (newline)
          {
            origin.x = 0;
            origin.y += glyphheight + 1; /* 1 => leading */
            if (origin.y >= state->scr_height)
              goto stop;
          }
          else
          {
            origin.x = endpos.x;
          }

          string    += friendly_break;
          stringlen -= friendly_break;
        }
        while (stringlen > 0);
      }

stop:
      snprintf(leafname, sizeof(leafname),
               "bmfont-layout-font-%d%s-%dbpp",
               font,
               transparent ? "-transparent" : "-filled",
               1 << pixelfmt_log2bpp(state->scr.format));
      bitmap_save_png(NULL, &state->bm, pathf("%s%s.png", DPTLIB_TMPPREFIX, leafname));
    }
  }

  return result_TEST_PASSED;
}

static result_t bmfont_interactive_test(bmfontteststate_t *state)
{
#ifdef USE_SDL
  result_t rc;
#endif
  bool  quit          = false;
  int   frame;
  int   mx            = 0;
  int   my            = 0;
  int   dontclear     = 0;
  int   animate       = 0;
  int   firstdraw     = 1;
  int   cycling       = 1;
  int   currfont      = 0;
  int   transparency  = 0;
  int   caps          = 0;
  int   offset        = 0;
  int   shadow        = 0;
  box_t prevdirty;
  box_t overalldirty;
  box_t scrclip;
#ifdef USE_SDL
  void    *convpixels;
  bitmap_t conv;
#endif

  /* test screen clipping */
  (void) screen_get_clip(&state->scr, &scrclip);
  box_grow(&scrclip, -37);
  state->scr.clip = scrclip;

#ifdef USE_SDL
  /* the texture is bgrx8888: other screen formats convert into this buffer,
   * allocated once rather than per frame */
  convpixels = NULL;
  if (state->scr.format != pixelfmt_bgrx8888)
  {
    convpixels = malloc((size_t) state->scr_width * state->scr_height * 4);
    if (convpixels == NULL)
    {
      rc = result_OOM;
      goto failure;
    }

    rc = bitmap_init(NULL, &conv, SIZE2D(state->scr_width, state->scr_height),
                     pixelfmt_bgrx8888, state->scr_width * 4, NULL,
                     convpixels);
    if (rc != result_OK)
      goto failure;
  }
#endif

  for (frame = 0; !quit; frame++)
  {
#ifdef USE_SDL
    {
      SDL_Event event;

      /* Consume all pending events */
      while (SDL_PollEvent(&event))
      {
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
          quit = 1;
          SDL_Log("Quitting after %llu ticks",
                  (unsigned long long) event.quit.timestamp);
          break;

        case SDL_EVENT_KEY_DOWN:
          break;

        case SDL_EVENT_KEY_UP:
          switch (event.key.key)
          {
          case SDLK_C: cycling = !cycling; break;
          case SDLK_F: currfont = (currfont + 1) % NELEMS(bmfonts); break;
          case SDLK_N: offset++; break;
          case SDLK_P: caps = !caps; break;
          case SDLK_Q: quit = true; break;
          case SDLK_S: shadow = !shadow; break;
          case SDLK_T: transparency = !transparency; break;
          }
          break;

        case SDL_EVENT_TEXT_EDITING:
        case SDL_EVENT_TEXT_INPUT:
          break;

        case SDL_EVENT_MOUSE_MOTION:
          mx = (int) event.motion.x - 32;
          my = (int) event.motion.y - 8;
          break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
          {
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT:
              animate = (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
              break;
            case SDL_BUTTON_RIGHT:
              dontclear = (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
              break;
            }
          }
          break;

        case SDL_EVENT_MOUSE_WHEEL:
          break;

        default:
          if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST)
          {
            PrintEvent(&event);
            break;
          }
          printf("Unhandled event code {%d}\n", event.type);
          break;
        }
      }
    }
    if (test_autoquit > 0 && frame >= test_autoquit)
      quit = 1;
#else
    if (frame > 1000)
      quit = 1;
#endif

    colour_t fg = state->palette[palette_PICO8_DARK_BLUE];
    colour_t bg = transparency ? state->transparent : state->palette[palette_PICO8_LIGHT_PEACH];

    if (!dontclear)
    {
      bitmap_clear(&state->bm, state->palette[state->background_colour_index]);
      box_reset(&overalldirty);
    }

    {
      point_t   origin  = {mx,my};
      const int height  = bmfonts[currfont].height;
      const int rows    = state->scr_height / height;
      box_t     dirty;
      int       i;
      char      buf[256];
      int       j;

      for (i = 0; i < rows; i++)
      {
        const char  *message = pangrams[(offset + i) % NELEMS(pangrams)];
        const size_t msglen  = strlen(message);

        if (caps)
        {
          for (j = 0; j < msglen; j++)
            buf[j] = toupper(message[j]);
          message = buf;
        }

        if (animate)
        {
          const double movement_speed = 10;
          const double movement_scale = 10;

          int    j  = i - (rows / 2);
          double t  = (frame + j) / movement_speed;
          origin.x  = mx +              sin(t) * movement_scale;
          origin.y  = my + j * height + cos(t) * movement_scale;
          if (cycling)
          {
            fg = state->palette[(0 + i + frame / 2) % 16];
            bg = transparency ? state->transparent : state->palette[(15 + i + frame / 3) % 16];
          }
        }

        if (shadow)
        {
          (void) bmfont_draw(bmfonts[currfont].bmfont,
                            &state->scr,
                             message,
                       (int) msglen,
                             state->palette[palette_PICO8_BLACK], bg,
                             NULL,
                            &origin,
                             NULL /*endpos*/);

          origin.x--;
          origin.y--;

          (void) bmfont_draw(bmfonts[currfont].bmfont,
                             &state->scr,
                             message,
                             (int) msglen,
                             fg, bg,
                             NULL,
                             &origin,
                             NULL /*endpos*/);

          dirty.x0 = origin.x;
          dirty.y0 = origin.y;
          dirty.x1 = origin.x + 1 + (int) msglen * 15; // HACK
          dirty.y1 = origin.y + 1 + height;
        } else {
          (void) bmfont_draw(bmfonts[currfont].bmfont,
                             &state->scr,
                             message,
                             (int) msglen,
                             fg, bg,
                             NULL,
                             &origin,
                             NULL /*endpos*/);

          dirty.x0 = origin.x;
          dirty.y0 = origin.y;
          dirty.x1 = origin.x + (int) msglen * 15; // HACK
          dirty.y1 = origin.y + height;
        }

        (void) box_intersection(&dirty, &scrclip, &dirty); /* dirtied area clamped to screen bounds */
        box_union(&overalldirty, &dirty, &overalldirty);

        if (!animate)
          break;
      }
    }

    /* Update the texture and render it */

#ifdef USE_SDL
    if (!box_is_empty(&overalldirty))
    {
      bitmap_t *scr_bgrx8888;
      SDL_Rect  texturearea;
      char     *scr;

      if (state->scr.format != pixelfmt_bgrx8888)
      {
        /* convert the screen to bgrx8888 */
        rc = bitmap_convert_into((const bitmap_t *) &state->scr,
                                 pixelfmt_bgrx8888,
                                 &conv);
        if (rc != result_OK)
          goto failure;

        scr_bgrx8888 = &conv;
      }
      else
      {
        scr_bgrx8888 = (bitmap_t *) &state->scr;
      }

      if (firstdraw)
      {
        texturearea.x = 0;
        texturearea.y = 0;
        texturearea.w = state->scr_width;
        texturearea.h = state->scr_height;
        firstdraw = 0;
      }
      else
      {
        box_t uniondirty;

        box_union(&overalldirty, &prevdirty, &uniondirty);

        texturearea.x = uniondirty.x0;
        texturearea.y = uniondirty.y0;
        texturearea.w = uniondirty.x1 - uniondirty.x0;
        texturearea.h = uniondirty.y1 - uniondirty.y0;
      }

      /* the rect passed here says where to draw in the texture */
      scr = (char *) scr_bgrx8888->base +
                     texturearea.y * scr_bgrx8888->rowbytes +
                     texturearea.x * 4;
      SDL_UpdateTexture(state->sdl_state.texture,
                       &texturearea,
                        scr,
                        scr_bgrx8888->rowbytes);
    }

    /* Render texture */
    SDL_RenderTexture(state->sdl_state.renderer, state->sdl_state.texture, NULL, NULL);
    SDL_RenderPresent(state->sdl_state.renderer);

    SDL_Delay(1000 / 60); /* 60fps */
#endif

    prevdirty = overalldirty;
  }

#ifdef USE_SDL
  stop_sdl(&state->sdl_state);
  free(convpixels);
#endif

  return result_TEST_PASSED;

#ifdef USE_SDL
failure:
  stop_sdl(&state->sdl_state);
  free(convpixels);
  printf("bmfont_interactive_test: screen conversion failed: %x\n", rc);
  return result_TEST_FAILED;
#endif
}

/* ----------------------------------------------------------------------- */

typedef struct bmfont_enum_check
{
  int found[MAXFONTS]; /* parallel to bmfonts[]; set when that name is seen */
  int found_extra[MAXFONTS_ENUM - MAXFONTS]; /* parallel to bmfonts_enum_extra[] */
  int total;           /* every callback, including unrecognised names */
  int stop_after;      /* >0: return result_STOP_WALK once total reaches it */
}
bmfont_enum_check_t;

static result_t bmfont_enum_cb(const char *name,
                               const char *path,
                               void       *opaque)
{
  bmfont_enum_check_t *chk = opaque;
  int                  i;

  assert(name);
  assert(path);

  chk->total++;

  for (i = 0; i < MAXFONTS; i++)
    if (strcmp(name, bmfonts[i].filename) == 0)
      chk->found[i] = 1;

  for (i = 0; i < MAXFONTS_ENUM - MAXFONTS; i++)
    if (strcmp(name, bmfonts_enum_extra[i]) == 0)
      chk->found_extra[i] = 1;

  if (chk->stop_after > 0 && chk->total >= chk->stop_after)
    return result_STOP_WALK;

  return result_OK;
}

static result_t bmfont_enumerate_test(const char *resources)
{
  result_t rc;
  char     dir[512]; /* own copy: bmfont_enumerate's per-entry
                                  * pathf calls would otherwise clobber a
                                  * pointer straight into pathf's shared
                                  * buffer */
  bmfont_enum_check_t chk;
  int                 i;

  snprintf(dir, sizeof(dir), "%s", pathf("%s/resources/bmfonts", resources));

  /* full walk: every fixture font is reported exactly once */
  memset(&chk, 0, sizeof(chk));
  rc = bmfont_enumerate(dir, bmfont_enum_cb, &chk);
  if (rc != result_OK)
  {
    fprintf(stderr, "bmfont_enumerate: unexpected rc %x\n", rc);
    return result_TEST_FAILED;
  }
  /* resources/bmfonts/ may carry extra work-in-progress fixtures beyond the
   * known set above, so just require the known ones are all present. */
  if (chk.total < MAXFONTS_ENUM)
  {
    fprintf(stderr, "bmfont_enumerate: saw %d entries, expected at least %d\n",
            chk.total, MAXFONTS_ENUM);
    return result_TEST_FAILED;
  }
  for (i = 0; i < MAXFONTS_ENUM - MAXFONTS; i++)
  {
    if (!chk.found_extra[i])
    {
      fprintf(stderr, "bmfont_enumerate: missing font %s\n",
              bmfonts_enum_extra[i]);
      return result_TEST_FAILED;
    }
  }
  for (i = 0; i < MAXFONTS; i++)
  {
    if (!chk.found[i])
    {
      fprintf(stderr, "bmfont_enumerate: missing font %s\n",
              bmfonts[i].filename);
      return result_TEST_FAILED;
    }
  }

  /* stop-walk: callback returns result_STOP_WALK, enumerate still returns OK */
  memset(&chk, 0, sizeof(chk));
  chk.stop_after = 3;
  rc = bmfont_enumerate(dir, bmfont_enum_cb, &chk);
  if (rc != result_OK)
  {
    fprintf(stderr, "bmfont_enumerate stop-walk: rc %x\n", rc);
    return result_TEST_FAILED;
  }
  if (chk.total != 3)
  {
    fprintf(stderr, "bmfont_enumerate stop-walk: ran %d times, expected 3\n",
            chk.total);
    return result_TEST_FAILED;
  }

  /* missing directory */
  memset(&chk, 0, sizeof(chk));
  rc = bmfont_enumerate("no/such/dir/here", bmfont_enum_cb, &chk);
  if (rc != result_FILE_NOT_FOUND)
  {
    fprintf(stderr, "bmfont_enumerate bad dir: rc %x, expected %x\n",
            rc, result_FILE_NOT_FOUND);
    return result_TEST_FAILED;
  }

  /* NULL arguments */
  if (bmfont_enumerate(NULL, bmfont_enum_cb, &chk) != result_NULL_ARG ||
      bmfont_enumerate(dir, NULL, &chk) != result_NULL_ARG)
  {
    fprintf(stderr, "bmfont_enumerate: NULL arg not rejected\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

/* The bundled fonts drawn to a fixed pitch. */
static const char *const bmfonts_monospaced[] =
{
  "RISC-OS-System Regular",
  "RISC-OS-SystemTall Bold",
  "RISC-OS-SystemTall Regular",
  "Tiny Regular",
  "ZX-Spectrum Regular"
};

typedef struct bmfont_mono_check
{
  int found[NELEMS(bmfonts_monospaced)];
  int proportional; /* a known proportional font was reported */
  int bad_pitch;    /* a font's pitch is not the one it draws at */
}
bmfont_mono_check_t;

static result_t bmfont_mono_cb(const char *name,
                               const char *path,
                               void       *opaque)
{
  result_t             rc;
  bmfont_mono_check_t *chk = opaque;
  bmfont_t            *font;
  bmfont_width_t       one;
  bmfont_width_t       two;
  int                  i;

  rc = bmfont_create(NULL, path, &font);
  if (rc != result_OK)
    return rc;

  (void) bmfont_measure(font, "W", 1, NULL, INT_MAX, NULL, &one);
  (void) bmfont_measure(font, "WW", 2, NULL, INT_MAX, NULL, &two);
  if (bmfont_get_pitch(font) != two - one)
    chk->bad_pitch = 1;
  bmfont_destroy(font);

  for (i = 0; i < (int) NELEMS(bmfonts_monospaced); i++)
    if (strcmp(name, bmfonts_monospaced[i]) == 0)
      chk->found[i]++;

  if (strcmp(name, "DPT-Henry Regular") == 0 ||
      strcmp(name, "Symbols Regular") == 0 ||
      strcmp(name, "ZX-SpectrumProp Regular") == 0)
    chk->proportional = 1;

  return result_OK;
}

static result_t bmfont_is_monospace_test(const char *resources)
{
  result_t            rc;
  char                dir[512]; /* own copy: see bmfont_enumerate_test */
  bmfont_mono_check_t chk;
  int                 i;
  bmfont_t           *font;
  int                 ok;

  snprintf(dir, sizeof(dir), "%s", pathf("%s/resources/bmfonts", resources));

  memset(&chk, 0, sizeof(chk));
  rc = bmfont_enumerate_monospace(dir, bmfont_mono_cb, &chk);
  if (rc != result_OK || chk.proportional || chk.bad_pitch)
  {
    fprintf(stderr, "bmfont_enumerate_monospace: rc %x, proportional %d, "
            "bad pitch %d\n", rc, chk.proportional, chk.bad_pitch);
    return result_TEST_FAILED;
  }
  for (i = 0; i < (int) NELEMS(bmfonts_monospaced); i++)
  {
    if (chk.found[i] != 1)
    {
      fprintf(stderr, "bmfont_enumerate_monospace: saw %s %d times\n",
              bmfonts_monospaced[i], chk.found[i]);
      return result_TEST_FAILED;
    }
  }

  if (bmfont_enumerate_monospace(NULL, bmfont_mono_cb, &chk) !=
      result_NULL_ARG ||
      bmfont_enumerate_monospace(dir, NULL, &chk) != result_NULL_ARG)
  {
    fprintf(stderr, "bmfont_enumerate_monospace: NULL arg not rejected\n");
    return result_TEST_FAILED;
  }

  /* a blank font is monospaced until one mapped glyph differs. The flag does
   * not count; nor do zero-advance and unmapped glyphs. */
  rc = bmfont_create_blank(NULL, 8, 8, 6, 1, &font);
  if (rc != result_OK)
    return result_TEST_FAILED;

  ok = bmfont_is_monospace(font);
  bmfont_set_advance(font, 5, 0);
  ok = ok && bmfont_is_monospace(font);
  bmfont_set_advance(font, 5, 3);
  ok = ok && !bmfont_is_monospace(font);
  bmfont_set_flags(font, bmfont_FLAG_MONOSPACE);
  ok = ok && !bmfont_is_monospace(font);
  ok = ok && bmfont_set_codepoints(font, 5, NULL, 0) == result_OK &&
       bmfont_is_monospace(font);
  bmfont_destroy(font);

  if (!ok)
  {
    fprintf(stderr, "bmfont_is_monospace: wrong answer for an edited font\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

/* ----------------------------------------------------------------------- */

result_t bmfont_test_one_format(const char *resources,
                                int         scr_width,
                                int         scr_height,
                                pixelfmt_t  scr_fmt)
{
  bmfontteststate_t state;

  state.scr_width  = scr_width;
  state.scr_height = scr_height;

  const int scr_rowbytes = (state.scr_width << pixelfmt_log2bpp(scr_fmt)) / 8;

  memset(state.palette, 0, sizeof(state.palette));
  define_pico8_palette(&state.palette[0]);

  state.transparent = colour_rgba(0x00, 0x00, 0x00, 0x00);

  state.background_colour_index = 7; /* near white */

  result_t      rc = result_OK;
  unsigned int *pixels;
  int           bm_inited = 0;
  int           font;

#ifdef USE_SDL
  memset(&state.sdl_state, 0, sizeof(state.sdl_state));

  rc = start_sdl(&state.sdl_state, state.scr_width, state.scr_height);
  if (rc)
    goto Failure;
#endif

  pixels = malloc(scr_rowbytes * state.scr_height);
  if (pixels == NULL)
  {
    rc = result_OOM;
    goto Failure;
  }

  bitmap_init(NULL, &state.bm, SIZE2D(state.scr_width, state.scr_height),
               scr_fmt,
               scr_rowbytes,
               state.palette,
               pixels);
  bm_inited = 1;

  bitmap_clear(&state.bm, state.palette[state.background_colour_index]);

  screen_for_bitmap(&state.scr, &state.bm);

  for (font = 0; font < NELEMS(bmfonts); font++)
  {
    const char *dir;
    char        filename[512];

    dir = pathf("%s/resources/bmfonts", resources);
    rc  = bmfontfamily_label_path(dir, bmfonts[font].filename, filename,
                                  sizeof(filename));
    if (rc)
    {
      fprintf(stderr, "Error: Bad font label %s\n", bmfonts[font].filename);
      goto Failure;
    }

    rc = bmfont_create(NULL, filename, &bmfonts[font].bmfont);
    if (rc)
    {
      fprintf(stderr, "Error: Failed to load font %s\n", filename);
      goto Failure;
    }

    bmfont_get_info(bmfonts[font].bmfont,
                   &bmfonts[font].width,
                   &bmfonts[font].height,
                   NULL,
                   NULL);
  }

  /* ------------------------------------------------------------------------ */

  typedef result_t (*bmfonttestfn_t)(bmfontteststate_t *);

  static const bmfonttestfn_t tests[] =
  {
    bmfont_clipping_test,
    bmfont_layout_test,
    bmfont_interactive_test
  };

  int test;

  for (test = 0; test < NELEMS(tests); test++)
  {
    rc = tests[test](&state);
    if (rc != result_TEST_PASSED)
      goto Failure;
  }

  /* ------------------------------------------------------------------------ */

Cleanup:
  for (int f = 0; f < NELEMS(bmfonts); f++)
    bmfont_destroy(bmfonts[f].bmfont);

  if (bm_inited)
    free(state.bm.base);

  return rc;


Failure:
  fprintf(stderr, "error: %x\n", rc);
  rc = result_TEST_FAILED;
  goto Cleanup;
}

/* ----------------------------------------------------------------------- */

/* Text drawn on an 8bpp screen must pick the same colours, pixel for pixel,
 * as on a 32bpp screen. Every font in bmfonts[] is tried, which covers each
 * glyph width variant, filled and transparent, and drawn hanging off the
 * left edge to exercise clipping. */
static result_t bmfont_p8_test(const char *resources)
{
  static const char sample[] = "Quick 0123 fox";
  static const int  bm_width  = 160;
  static const int  bm_height = 40;

  result_t      rc;
  colour_t      palette[256];
  unsigned char p8[160 * 40];
  unsigned int  ref[160 * 40];
  bitmap_t      bm8, bm32;
  screen_t      scr8, scr32;
  int           font;
  int           transparent;
  const char   *dir;
  char          filename[512];
  bmfont_t     *bmfont;
  int           ascent;
  colour_t      fg, bg;
  point_t       pos;
  int           i;
  unsigned int  want;

  memset(palette, 0, sizeof(palette));
  define_pico8_palette(&palette[0]);

  bitmap_init(NULL, &bm8, SIZE2D(bm_width, bm_height), pixelfmt_p8, bm_width,
              palette, p8);
  bitmap_init(NULL, &bm32, SIZE2D(bm_width, bm_height), pixelfmt_bgrx8888,
              bm_width * 4, NULL, ref);
  screen_for_bitmap(&scr8, &bm8);
  screen_for_bitmap(&scr32, &bm32);

  for (font = 0; font < NELEMS(bmfonts); font++)
  {
    dir = pathf("%s/resources/bmfonts", resources);
    rc  = bmfontfamily_label_path(dir, bmfonts[font].filename, filename,
                                  sizeof(filename));
    if (rc)
      return result_TEST_FAILED;

    rc = bmfont_create(NULL, filename, &bmfont);
    if (rc)
      return result_TEST_FAILED;

    bmfont_get_info(bmfont, NULL, NULL, &ascent, NULL);

    for (transparent = 0; transparent < 2; transparent++)
    {
      fg  = palette[palette_PICO8_WHITE];
      bg  = transparent ? colour_rgba(0, 0, 0, 0)
                        : palette[palette_PICO8_RED];
      pos = POINT(-3, 4 + ascent);

      bitmap_clear(&bm8, palette[palette_PICO8_DARK_BLUE]);
      bitmap_clear(&bm32, palette[palette_PICO8_DARK_BLUE]);

      rc = bmfont_draw(bmfont, &scr8, sample, (int) strlen(sample), fg, bg,
                       NULL, &pos, NULL);
      if (rc == result_OK)
        rc = bmfont_draw(bmfont, &scr32, sample, (int) strlen(sample), fg,
                         bg, NULL, &pos, NULL);
      if (rc)
      {
        bmfont_destroy(bmfont);
        return result_TEST_FAILED;
      }

      if (memchr(p8, palette_PICO8_WHITE, sizeof(p8)) == NULL)
      {
        printf("Failure: %s drew no ink\n", bmfonts[font].filename);
        bmfont_destroy(bmfont);
        return result_TEST_FAILED;
      }

      for (i = 0; i < bm_width * bm_height; i++)
      {
        want = colour_to_pixel(NULL, 0, palette[p8[i]], pixelfmt_bgrx8888);
        if ((ref[i] & 0x00FFFFFFu) != (want & 0x00FFFFFFu))
        {
          printf("Failure: %s%s: pixel %d,%d is %08x at 8bpp, %08x at 32bpp\n",
                 bmfonts[font].filename,
                 transparent ? " transparent" : "",
                 i % bm_width, i / bm_width, want, ref[i]);
          bmfont_destroy(bmfont);
          return result_TEST_FAILED;
        }
      }
    }

    bmfont_destroy(bmfont);
  }

  return result_TEST_PASSED;
}

/* ----------------------------------------------------------------------- */

/* With bmfont_FLAG_MONOSPACE set, every glyph must advance by the same
 * amount, so an N-character string is exactly N times as wide as one
 * character and each successive prefix grows by that fixed step. */
static result_t bmfont_monospace_test(const char *resources)
{
  static const char sample[] = "WiWiWi.1jm";

  result_t       rc;
  const char    *filename;
  bmfont_t      *bmfont = NULL;
  bmfont_width_t onechar;
  bmfont_width_t step;
  bmfont_width_t prev;
  int            i;

  filename = pathf("%s/resources/bmfonts/MS Sans Serif/Regular.png", resources);

  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  bmfont_set_flags(bmfont, bmfont_FLAG_MONOSPACE);

  onechar = 0;
  step    = 0;
  prev    = 0;
  for (i = 1; i <= (int) strlen(sample); i++)
  {
    bmfont_width_t width = 0;
    bmfont_width_t expected;

    rc = bmfont_measure(bmfont, sample, i, NULL, INT_MAX, NULL, &width);
    if (rc)
      goto Failure;

    if (i == 1)
    {
      onechar = width;
      step    = width + 1; /* per-glyph advance, including letter spacing
                             * trimmed from the measured string's end */
    }

    expected = onechar + (i - 1) * step;

    if (width != expected || (i > 1 && width - prev != step))
    {
      fprintf(stderr,
              "error: monospace width mismatch at len %d: got %d, "
              "expected %d\n",
              i, width, expected);
      goto Failure;
    }

    prev = width;
  }

  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

/* letter_spacing adds a fixed amount between every pair of glyphs (N-1 gaps
 * for N glyphs); word_spacing adds on top of that for space glyphs only.
 * Also exercises bmfont_draw with a non-NULL spacing -- this is the path
 * whose worst-case clip-box estimate used to go stale when tracking was
 * nonzero, so a mismatch here would show up as dropped or corrupted glyphs
 * under ASan/UBSan rather than just a wrong measurement. */
static result_t bmfont_spacing_test(const char *resources)
{
  static const char      letters[] = "WiWiWiWiWi";
  static const char      worded[]  = "a a";

  const bmfont_spacing_t letter_only = { 3, 0 };
  const bmfont_spacing_t word_only   = { 0, 5 };

  result_t       rc;
  const char    *filename;
  bmfont_t      *bmfont = NULL;
  bmfont_width_t plain_word_width;
  bmfont_width_t spaced_word_width;
  point_t        pos;
  point_t        end_pos;
  int            i;

  filename = pathf("%s/resources/bmfonts/MS Sans Serif/Regular.png", resources);

  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  /* letter_spacing adds a fixed gap between glyphs, not after the last one
   * (bmfont_measure trims the trailing gap, same as it already does for the
   * font's own built-in letter spacing) -- so an N-character run has N-1
   * spaced gaps. "WiWiWiWiWi" mixes glyphs of different base advance widths,
   * so the per-character step isn't itself constant in a proportional font
   * (unlike bmfont_monospace_test) -- only the total added width is, so
   * that's the invariant checked here. */
  for (i = 1; i <= (int) strlen(letters); i++)
  {
    bmfont_width_t unspaced = 0;
    bmfont_width_t spaced   = 0;

    rc = bmfont_measure(bmfont, letters, i, NULL, INT_MAX, NULL, &unspaced);
    if (rc)
      goto Failure;
    rc = bmfont_measure(bmfont, letters, i, &letter_only, INT_MAX, NULL,
                        &spaced);
    if (rc)
      goto Failure;

    if (spaced - unspaced != letter_only.letter_spacing * (i - 1))
    {
      fprintf(stderr,
              "error: letter_spacing total mismatch at len %d: "
              "spaced=%d unspaced=%d\n",
              i, spaced, unspaced);
      goto Failure;
    }
  }

  /* word_spacing: only the two space glyphs in "a a" should widen, by
   * exactly word_spacing each -- the letters either side are untouched. */
  rc = bmfont_measure(bmfont, worded, (int) strlen(worded), NULL, INT_MAX,
                      NULL, &plain_word_width);
  if (rc)
    goto Failure;
  rc = bmfont_measure(bmfont, worded, (int) strlen(worded), &word_only,
                      INT_MAX, NULL, &spaced_word_width);
  if (rc)
    goto Failure;

  if (spaced_word_width - plain_word_width != word_only.word_spacing)
  {
    fprintf(stderr,
            "error: word_spacing mismatch: plain=%d spaced=%d "
            "expected delta=%d\n",
            plain_word_width, spaced_word_width, word_only.word_spacing);
    goto Failure;
  }

  /* bmfont_draw with spacing must not mis-clip: end_pos is the pen position
   * (unlike bmfont_measure's ink width, it includes the trailing glyph's
   * own advance -- the font's built-in LETTER_SPACING pixel, uninvolved
   * here since word_only has zero letter_spacing and "a a" ends on 'a' not
   * ' '), on a screen wide enough that clipping cannot silently truncate
   * the string. */
  {
    bitmap_t       bm;
    screen_t       scr;
    colour_t       black = colour_rgb(0, 0, 0);
    colour_t       white = colour_rgb(0xFF, 0xFF, 0xFF);
    bmfont_width_t expected_end_x;
    int            scr_width;
    int            rowbytes;
    void          *pixels;

    scr_width = spaced_word_width + 32;
    rowbytes  = (scr_width << pixelfmt_log2bpp(pixelfmt_bgrx8888)) / 8;
    pixels    = malloc(rowbytes * 32);
    if (pixels == NULL)
    {
      rc = result_OOM;
      goto Failure;
    }

    bitmap_init(NULL, &bm, SIZE2D(scr_width, 32), pixelfmt_bgrx8888, rowbytes,
                 NULL, pixels);
    bitmap_clear(&bm, black);
    screen_for_bitmap(&scr, &bm);

    pos = POINT(4, 16);
    rc  = bmfont_draw(bmfont, &scr, worded, (int) strlen(worded), white,
                      black, &word_only, &pos, &end_pos);
    free(pixels);
    if (rc)
      goto Failure;

    /* "a a" ends on 'a': measure trims one pixel of the font's built-in
     * letter spacing (no custom letter_spacing or trailing word_spacing
     * here -- see bmfont_monospace_test's "width + 1" for the same
     * constant), so the untrimmed pen position is the measured width plus
     * that one pixel back. */
    expected_end_x = pos.x + spaced_word_width + 1;
    if (end_pos.x != expected_end_x || end_pos.y != pos.y)
    {
      fprintf(stderr,
              "error: bmfont_draw end_pos mismatch with spacing: "
              "got (%d,%d), expected (%d,%d)\n",
              end_pos.x, end_pos.y, expected_end_x, pos.y);
      goto Failure;
    }
  }

  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

/* Measures "Purpose" then draws it and checks the rendered ink's bounding
 * box against the measurement: ink must fall entirely within the cell that
 * bmfont_measure/bmfont_get_info predict, i.e. [pos.x, pos.x+width) x
 * [pos.y-ascent, pos.y-ascent+height). A 1px offset between glyph border art
 * and text drawn to fill it shows up here as ink starting or ending one
 * pixel outside that box. */
static result_t bmfont_measure_render_match_test(const char *resources)
{
  static const char sample[] = "Purpose";
  static const int  margin   = 8;

  result_t       rc;
  const char    *filename;
  bmfont_t      *bmfont = NULL;
  bmfont_width_t width;
  int            height, ascent;
  bitmap_t       bm;
  screen_t       scr;
  colour_t       white = colour_rgb(0xFF, 0xFF, 0xFF);
  colour_t       black = colour_rgb(0x00, 0x00, 0x00);
  point_t        pos;
  int            bm_width, bm_height, rowbytes;
  void          *pixels = NULL;
  int            ink_x0, ink_y0, ink_x1, ink_y1;
  int            x, y;

  filename = pathf("%s/resources/bmfonts/DPT-Digits/10/Regular.png",
                   resources);

  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  rc = bmfont_measure(bmfont, sample, (int) strlen(sample), NULL, INT_MAX,
                      NULL, &width);
  if (rc)
    goto Failure;

  bmfont_get_info(bmfont, NULL, &height, &ascent, NULL);

  bm_width  = width + margin * 2;
  bm_height = height + margin * 2;
  rowbytes  = (bm_width << pixelfmt_log2bpp(pixelfmt_bgrx8888)) / 8;

  pixels = malloc(rowbytes * bm_height);
  if (pixels == NULL)
  {
    rc = result_OOM;
    goto Failure;
  }

  bitmap_init(NULL, &bm, SIZE2D(bm_width, bm_height), pixelfmt_bgrx8888,
              rowbytes, NULL, pixels);
  bitmap_clear(&bm, white);
  screen_for_bitmap(&scr, &bm);

  pos.x = margin;
  pos.y = margin + ascent;

  rc = bmfont_draw(bmfont, &scr, sample, (int) strlen(sample), black, white,
                   NULL, &pos, NULL);
  if (rc)
    goto Failure;

  /* Find the bounding box of non-white ("ink") pixels. */

  ink_x0 = bm_width;
  ink_y0 = bm_height;
  ink_x1 = 0;
  ink_y1 = 0;

  for (y = 0; y < bm_height; y++)
  {
    const pixelfmt_bgrx8888_t *row =
      (const pixelfmt_bgrx8888_t *) ((const char *) pixels + y * rowbytes);

    for (x = 0; x < bm_width; x++)
    {
      if ((row[x] & 0x00FFFFFFu) != 0x00FFFFFFu) /* not white */
      {
        if (x < ink_x0) ink_x0 = x;
        if (y < ink_y0) ink_y0 = y;
        if (x + 1 > ink_x1) ink_x1 = x + 1;
        if (y + 1 > ink_y1) ink_y1 = y + 1;
      }
    }
  }

  if (ink_x1 <= ink_x0 || ink_y1 <= ink_y0)
  {
    fprintf(stderr, "error: no ink rendered for \"%s\"\n", sample);
    goto Failure;
  }

  {
    const int cell_x0 = pos.x;
    const int cell_x1 = pos.x + width;
    const int cell_y0 = pos.y - ascent;
    const int cell_y1 = cell_y0 + height;

    if (ink_x0 < cell_x0 || ink_x1 > cell_x1 ||
        ink_y0 < cell_y0 || ink_y1 > cell_y1)
    {
      fprintf(stderr,
              "error: rendered ink [%d,%d)x[%d,%d) outside measured cell "
              "[%d,%d)x[%d,%d)\n",
              ink_x0, ink_x1, ink_y0, ink_y1,
              cell_x0, cell_x1, cell_y0, cell_y1);
      goto Failure;
    }
  }

  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

/* Draws a run of full-width glyphs to a p4 screen and checks that each one
 * has ink. In DPT-Digits size 20 'm' fills its whole 16px cell and advances
 * 17px, so the run lands on both even and odd pixels: both 4bpp nibble
 * shifts. */
static result_t bmfont_full_width_test(const char *resources)
{
  static const char sample[]  = "mmmmmm";
  static const int  margin    = 8;
  static const int  bm_width  = 160;
  static const int  bm_height = 40;

  result_t       rc;
  colour_t       palette[16];
  unsigned char  p4[160 / 2 * 40];
  const char    *filename;
  bmfont_t      *bmfont = NULL;
  bmfont_width_t advance;
  int            ascent;
  bitmap_t       bm;
  screen_t       scr;
  int            transparent;
  colour_t       bg;
  point_t        pos;
  int            i;
  int            ink;
  int            x, y;

  define_pico8_palette(&palette[0]);

  filename = pathf("%s/resources/bmfonts/DPT-Digits/20/Regular.png",
                   resources);

  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  rc = bmfont_measure(bmfont, sample, 1, NULL, INT_MAX, NULL, &advance);
  if (rc)
    goto Failure;

  bmfont_get_info(bmfont, NULL, NULL, &ascent, NULL);

  bitmap_init(NULL, &bm, SIZE2D(bm_width, bm_height), pixelfmt_p4,
              bm_width / 2, palette, p4);
  screen_for_bitmap(&scr, &bm);

  for (transparent = 0; transparent < 2; transparent++)
  {
    bg  = transparent ? colour_rgba(0, 0, 0, 0)
                      : palette[palette_PICO8_RED];
    pos = POINT(margin, margin + ascent);

    bitmap_clear(&bm, palette[palette_PICO8_DARK_BLUE]);

    rc = bmfont_draw(bmfont, &scr, sample, (int) strlen(sample),
                     palette[palette_PICO8_WHITE], bg, NULL, &pos, NULL);
    if (rc)
      goto Failure;

    for (i = 0; i < (int) strlen(sample); i++)
    {
      ink = 0;
      for (y = 0; y < bm_height; y++)
        for (x = margin + i * advance; x < margin + (i + 1) * advance; x++)
          if (((p4[y * bm_width / 2 + x / 2] >> ((x & 1) * 4)) & 0xF) ==
              palette_PICO8_WHITE)
            ink++;

      if (ink == 0)
      {
        fprintf(stderr, "error: glyph %d of \"%s\"%s has no ink\n", i,
                sample, transparent ? " (transparent)" : "");
        goto Failure;
      }
    }
  }

  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

/* Checks caret hit-testing against bmfont_caret_x and bmfont_measure, then
 * draws an I-beam and checks its pixels. */
static result_t bmfont_caret_test(const char *resources)
{
  static const char sample[] = "Wim";
  static const int  margin   = 4;

  result_t       rc;
  const char    *filename;
  bmfont_t      *bmfont = NULL;
  int            len;
  bmfont_width_t adv0;
  int            index;
  bmfont_width_t caret_x;
  int            i;
  bmfont_width_t width;
  int            ascent, height;
  bitmap_t       bm;
  screen_t       scr;
  colour_t       white = colour_rgb(0xFF, 0xFF, 0xFF);
  colour_t       black = colour_rgb(0x00, 0x00, 0x00);
  point_t        pos;
  int            bm_width, bm_height, rowbytes;
  void          *pixels = NULL;
  int            inked;
  int            x, y;

  filename = pathf("%s/resources/bmfonts/DPT-Digits/10/Regular.png",
                   resources);

  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  len  = (int) strlen(sample);
  adv0 = bmfont_caret_x(bmfont, sample, 1, NULL) + 1; /* advance of 'W' */

  /* left half of the first glyph, midpoint included, gives index 0 */
  bmfont_find_caret(bmfont, sample, len, NULL, adv0 / 2, &index, &caret_x);
  if (index != 0 || caret_x != 0)
  {
    fprintf(stderr, "error: caret left half: index %d x %d\n", index,
            caret_x);
    goto Failure;
  }

  /* right half gives index 1 */
  bmfont_find_caret(bmfont, sample, len, NULL, adv0 / 2 + 1, &index,
                    &caret_x);
  if (index != 1 || caret_x != adv0 - 1)
  {
    fprintf(stderr, "error: caret right half: index %d x %d\n", index,
            caret_x);
    goto Failure;
  }

  /* clamping and the empty string */
  bmfont_find_caret(bmfont, sample, len, NULL, -5, &index, &caret_x);
  if (index != 0 || caret_x != 0)
    goto Failure;

  bmfont_find_caret(bmfont, sample, len, NULL, 10000, &index, &caret_x);
  if (index != len || caret_x != bmfont_caret_x(bmfont, sample, len, NULL))
    goto Failure;

  bmfont_find_caret(bmfont, NULL, 0, NULL, 7, &index, &caret_x);
  if (index != 0 || caret_x != 0)
    goto Failure;

  /* round trip: a click at each glyph's left edge lands on its index; the
   * caret x matches the measured (trailing-trimmed) prefix width */
  for (i = 0; i <= len; i++)
  {
    caret_x = bmfont_caret_x(bmfont, sample, i, NULL);

    bmfont_find_caret(bmfont, sample, len, NULL, caret_x + 1, &index, NULL);
    if (index != i)
    {
      fprintf(stderr, "error: caret round trip %d gave %d\n", i, index);
      goto Failure;
    }

    if (i > 0)
    {
      rc = bmfont_measure(bmfont, sample, i, NULL, INT_MAX, NULL, &width);
      if (rc || width != caret_x)
      {
        fprintf(stderr, "error: caret x %d vs measure %d at %d\n", caret_x,
                width, i);
        goto Failure;
      }
    }
  }

  /* draw an I-beam and check it's a stem between two pairs of end dots */

  bmfont_get_info(bmfont, NULL, NULL, &ascent, NULL);

  height = ascent + 1 + 2 * 2; /* top of cell to baseline, plus 2px overhang
                                * at each end */

  bm_width  = margin * 2 + 1;
  bm_height = margin * 2 + height;
  rowbytes  = (bm_width << pixelfmt_log2bpp(pixelfmt_bgrx8888)) / 8;

  pixels = malloc(rowbytes * bm_height);
  if (pixels == NULL)
    goto Failure;

  bitmap_init(NULL, &bm, SIZE2D(bm_width, bm_height), pixelfmt_bgrx8888,
              rowbytes, NULL, pixels);
  bitmap_clear(&bm, white);
  screen_for_bitmap(&scr, &bm);

  pos.x = margin;
  pos.y = margin + 2 + ascent;

  bmfont_draw_caret(bmfont, &scr, black, &pos);

  inked = 0;
  for (y = 0; y < bm_height; y++)
  {
    const pixelfmt_bgrx8888_t *row =
      (const pixelfmt_bgrx8888_t *) ((const char *) pixels + y * rowbytes);

    for (x = 0; x < bm_width; x++)
    {
      int want;

      want = (x == margin && y > margin && y < margin + height - 1) ||
             ((y == margin || y == margin + height - 1) &&
              (x == margin - 1 || x == margin + 1));

      if (((row[x] & 0x00FFFFFFu) != 0x00FFFFFFu) != want)
      {
        fprintf(stderr, "error: caret pixel (%d,%d) wrong\n", x, y);
        goto Failure;
      }

      inked += want;
    }
  }

  if (inked != height + 2)
    goto Failure;

  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

#define CMAP_TEST_PNG "bmfont-cmap-test.png"
#define CMAP_TEST_MAP "bmfont-cmap-test.map"

static int copy_file(const char *from, const char *to)
{
  FILE  *in;
  FILE  *out;
  char   buf[4096];
  size_t n;
  int    ok;

  in = fopen(from, "rb");
  if (in == NULL)
    return 0;

  out = fopen(to, "wb");
  if (out == NULL)
  {
    fclose(in);
    return 0;
  }

  ok = 1;
  while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
    if (fwrite(buf, 1, n, out) != n)
      ok = 0;

  fclose(in);
  if (fclose(out) != 0)
    ok = 0;
  return ok;
}

/* Load the test PNG with a sidecar holding 'map' and return the result. */
static result_t load_with_map(const char *map, bmfont_t **bmfont)
{
  FILE *fp;

  fp = fopen(CMAP_TEST_MAP, "wb");
  if (fp == NULL)
    return result_FOPEN_FAILED;

  fputs(map, fp);
  fclose(fp);

  return bmfont_create(NULL, CMAP_TEST_PNG, bmfont);
}

/* Checks the cmap: a real sidecar (GrongyUI), the implicit mapping (scratch
 * copy of Tiny, no sidecar) and a set of well- and ill-formed sidecars loaded
 * against that copy (96 glyphs). */
static result_t bmfont_cmap_test(const char *resources)
{
  static const struct
  {
    unsigned long codepoint;
    int           glyph;
  }
  grongy[] =
  {
    { 0x20,     0  }, /* space */
    { 0x22,     2  }, /* " */
    { 0x23,     3  }, /* # */
    { 0x28,     8  }, /* ( */
    { 0x2A,     10 }, /* * */
    { 0x41,     33 }, /* A */
    { 0x7E,     94 }, /* ~ */
    { 0x7F,     -1 }, /* DEL */
    { 0xA0,     0  }, /* NBSP shares space */
    { 0xA9,     95 }, /* copyright sign */
    { 0x10FFFF, -1 }
  },
  implicit[] =
  {
    { 0x1F, -1 },
    { 0x20, 0  },
    { 0x7F, 95 },
    { 0x80, -1 }
  };
  static const struct
  {
    const char *map;
    result_t    expected;
  }
  maps[] =
  {
    { "# comment\r\n\r\nU+0041..U+0043 10 # ABC\r\nU+10FFFF 95\r\n",
                                            result_OK             },
    { "",                                   result_OK             },
    { "0041 0\n",                           result_BMFONT_BAD_MAP }, /* no U+ */
    { "U+0041\n",                           result_BMFONT_BAD_MAP }, /* no glyph */
    { "U+0041 0 junk\n",                    result_BMFONT_BAD_MAP },
    { "U+0041 x\n",                         result_BMFONT_BAD_MAP },
    { "U+0041..U+0040 0\n",                 result_BMFONT_BAD_MAP }, /* reversed */
    { "U+0042 0\nU+0041 1\n",               result_BMFONT_BAD_MAP }, /* order */
    { "U+0041..U+0043 0\nU+0043 5\n",       result_BMFONT_BAD_MAP }, /* overlap */
    { "U+0041 96\n",                        result_BMFONT_BAD_MAP }, /* glyph */
    { "U+0041..U+0042 95\n",                result_BMFONT_BAD_MAP }, /* run */
    { "U+110000 0\n",                       result_BMFONT_BAD_MAP },
    { "notdef U+FFFD\n",                    result_BMFONT_BAD_MAP }
  };

  result_t    rc;
  const char *filename;
  bmfont_t   *bmfont = NULL;
  int         i;
  int         glyph;

  filename = pathf("%s/resources/bmfonts/GrongyUI/Regular.png", resources);
  rc = bmfont_create(NULL, filename, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    goto Failure;
  }

  for (i = 0; i < NELEMS(grongy); i++)
  {
    glyph = bmfont_lookup(bmfont, grongy[i].codepoint);
    if (glyph != grongy[i].glyph)
    {
      fprintf(stderr, "error: GrongyUI U+%04lX -> %d, expected %d\n",
              grongy[i].codepoint, glyph, grongy[i].glyph);
      goto Failure;
    }
  }

  bmfont_destroy(bmfont);
  bmfont = NULL;

  /* every shipped font has a sidecar, so test the implicit mapping on a
   * scratch copy of Tiny with none */
  filename = pathf("%s/resources/bmfonts/Tiny/Regular.png", resources);
  if (!copy_file(filename, CMAP_TEST_PNG))
  {
    fprintf(stderr, "error: can't copy %s\n", filename);
    goto Failure;
  }

  remove(CMAP_TEST_MAP);
  rc = bmfont_create(NULL, CMAP_TEST_PNG, &bmfont);
  if (rc)
  {
    fprintf(stderr, "Error: Failed to load font %s\n", CMAP_TEST_PNG);
    goto Failure;
  }

  for (i = 0; i < NELEMS(implicit); i++)
  {
    glyph = bmfont_lookup(bmfont, implicit[i].codepoint);
    if (glyph != implicit[i].glyph)
    {
      fprintf(stderr, "error: Tiny U+%04lX -> %d, expected %d\n",
              implicit[i].codepoint, glyph, implicit[i].glyph);
      goto Failure;
    }
  }

  bmfont_destroy(bmfont);
  bmfont = NULL;

  for (i = 0; i < NELEMS(maps); i++)
  {
    rc = load_with_map(maps[i].map, &bmfont);
    if (rc != maps[i].expected)
    {
      fprintf(stderr, "error: map %d loaded with %x, expected %x\n",
              i, rc, maps[i].expected);
      goto Failure;
    }

    bmfont_destroy(bmfont);
    bmfont = NULL;
  }

  /* spot-check the first, well-formed, map's groups */
  rc = load_with_map(maps[0].map, &bmfont);
  if (rc ||
      bmfont_lookup(bmfont, 0x20)     != -1 ||
      bmfont_lookup(bmfont, 0x41)     != 10 ||
      bmfont_lookup(bmfont, 0x43)     != 12 ||
      bmfont_lookup(bmfont, 0x44)     != -1 ||
      bmfont_lookup(bmfont, 0x10FFFF) != 95)
  {
    fprintf(stderr, "error: well-formed map gave wrong lookups\n");
    goto Failure;
  }

  bmfont_destroy(bmfont);
  remove(CMAP_TEST_PNG);
  remove(CMAP_TEST_MAP);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(bmfont);
  remove(CMAP_TEST_PNG);
  remove(CMAP_TEST_MAP);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

/* Ascent and descent come from the first ink-free cell, not always cell 0:
 * Henry-SpaceSwapped is DPT-Henry with 'g' moved into cell 0 (its descender
 * breaks the baseline row) and space moved to g's cell, so it must yield the
 * same metrics as the original. */
static result_t bmfont_metrics_test(const char *resources)
{
  static const char *fonts[] =
  {
    "bmfonts/DPT-Henry/Regular.png",
    "test/bmfonts/Henry-SpaceSwapped.png"
  };

  const char *filename;
  bmfont_t   *bmfont;
  int         ascent[NELEMS(fonts)];
  int         descent[NELEMS(fonts)];
  int         i;

  for (i = 0; i < NELEMS(fonts); i++)
  {
    filename = pathf("%s/resources/%s", resources, fonts[i]);
    if (bmfont_create(NULL, filename, &bmfont))
    {
      fprintf(stderr, "Error: Failed to load font %s\n", filename);
      return result_TEST_FAILED;
    }

    bmfont_get_info(bmfont, NULL, NULL, &ascent[i], &descent[i]);
    bmfont_destroy(bmfont);
  }

  if (descent[0] == 0 || ascent[1] != ascent[0] || descent[1] != descent[0])
  {
    fprintf(stderr, "error: metrics %d/%d, expected %d/%d (nonzero descent)\n",
            ascent[1], descent[1], ascent[0], descent[0]);
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

/* ----------------------------------------------------------------------- */

/* Checks UTF-8 measuring and caret placement, then draws a missing glyph and
 * checks it's the hollow box. GrongyUI maps neither U+00A2 (cent) nor
 * U+FFFD. */
static result_t bmfont_utf8_test(const char *resources)
{
  static const char sample[] = "A\xC2\xA9" "B"; /* 'A', copyright, 'B' */
  static const int  margin   = 2;

  const char *filename;
  bmfont_t   *bmfont = NULL;
  int         cellwidth;
  int         ascent;
  int         len;
  int         target;
  int         split;
  int         index;
  bitmap_t    bm;
  screen_t    scr;
  colour_t    white = colour_rgb(0xFF, 0xFF, 0xFF);
  colour_t    black = colour_rgb(0x00, 0x00, 0x00);
  point_t     pos;
  point_t     end_pos;
  int         bm_width, bm_height, rowbytes;
  void       *pixels = NULL;
  int         x, y;

  filename = pathf("%s/resources/bmfonts/GrongyUI/Regular.png", resources);
  if (bmfont_create(NULL, filename, &bmfont))
  {
    fprintf(stderr, "Error: Failed to load font %s\n", filename);
    return result_TEST_FAILED;
  }

  bmfont_get_info(bmfont, &cellwidth, NULL, &ascent, NULL);
  len = (int) strlen(sample);

  /* missing glyphs and malformed bytes advance by the cell width; unmapped
   * controls advance nothing; NBSP shares space's advance */
  if (bmfont_caret_x(bmfont, "\xC2\xA2", 2, NULL) + 1 != cellwidth ||
      bmfont_caret_x(bmfont, "\x80", 1, NULL) + 1 != cellwidth ||
      bmfont_caret_x(bmfont, "\x01" "A", 2, NULL) !=
        bmfont_caret_x(bmfont, "A", 1, NULL) ||
      bmfont_caret_x(bmfont, "\xC2\xA0", 2, NULL) !=
        bmfont_caret_x(bmfont, " ", 1, NULL))
  {
    fprintf(stderr, "error: utf8 advances wrong\n");
    goto Failure;
  }

  /* an index inside a rune measures to its start */
  if (bmfont_caret_x(bmfont, sample, 2, NULL) !=
      bmfont_caret_x(bmfont, sample, 1, NULL))
  {
    fprintf(stderr, "error: utf8 caret_x inside a rune\n");
    goto Failure;
  }

  /* split points and caret indices never land inside the copyright sign */
  for (target = 0; target < 40; target++)
  {
    bmfont_measure(bmfont, sample, len, NULL, target, &split, NULL);
    bmfont_find_caret(bmfont, sample, len, NULL, target, &index, NULL);
    if (split == 2 || index == 2)
    {
      fprintf(stderr, "error: utf8 split %d / index %d at %d\n", split,
              index, target);
      goto Failure;
    }
  }

  /* draw U+00A2 and check it's a 1px box over all but the last column, from the
   * top of the cell down to just above the baseline */

  bm_width  = margin * 2 + cellwidth;
  bm_height = margin * 2 + ascent;
  rowbytes  = (bm_width << pixelfmt_log2bpp(pixelfmt_bgrx8888)) / 8;

  pixels = malloc(rowbytes * bm_height);
  if (pixels == NULL)
    goto Failure;

  bitmap_init(NULL, &bm, SIZE2D(bm_width, bm_height), pixelfmt_bgrx8888,
              rowbytes, NULL, pixels);
  bitmap_clear(&bm, white);
  screen_for_bitmap(&scr, &bm);

  pos.x = margin;
  pos.y = margin + ascent;

  bmfont_draw(bmfont, &scr, "\xC2\xA2", 2, black, white, NULL, &pos, &end_pos);
  if (end_pos.x != pos.x + cellwidth)
  {
    fprintf(stderr, "error: box advanced to %d\n", end_pos.x);
    goto Failure;
  }

  for (y = 0; y < bm_height; y++)
  {
    const pixelfmt_bgrx8888_t *row =
      (const pixelfmt_bgrx8888_t *) ((const char *) pixels + y * rowbytes);

    for (x = 0; x < bm_width; x++)
    {
      int inside;
      int want;

      inside = x >= margin && x <= margin + cellwidth - 2 &&
               y >= margin && y <= margin + ascent - 1;
      want   = inside &&
               (x == margin || x == margin + cellwidth - 2 ||
                y == margin || y == margin + ascent - 1);

      if (((row[x] & 0x00FFFFFFu) != 0x00FFFFFFu) != want)
      {
        fprintf(stderr, "error: box pixel (%d,%d) wrong\n", x, y);
        goto Failure;
      }
    }
  }

  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_PASSED;


Failure:
  free(pixels);
  bmfont_destroy(bmfont);
  return result_TEST_FAILED;
}

/* ----------------------------------------------------------------------- */

#define SAVE_TEST_PNG_A DPTLIB_TMPPREFIX "bmfont-save-a.png"
#define SAVE_TEST_PNG_B DPTLIB_TMPPREFIX "bmfont-save-b.png"

/* Non-zero if two fonts have the same cells, metrics, advances and ink. */
static int fonts_match(bmfont_t *a, bmfont_t *b)
{
  int w[2], h[2], asc[2], desc[2];
  int gid;
  int x, y;

  bmfont_get_info(a, &w[0], &h[0], &asc[0], &desc[0]);
  bmfont_get_info(b, &w[1], &h[1], &asc[1], &desc[1]);
  if (w[0] != w[1] || h[0] != h[1] || asc[0] != asc[1] ||
      desc[0] != desc[1] || bmfont_get_count(a) != bmfont_get_count(b))
    return 0;

  for (gid = 0; gid < bmfont_get_count(a); gid++)
  {
    if (bmfont_get_advance(a, gid) != bmfont_get_advance(b, gid))
      return 0;

    for (y = 0; y < h[0]; y++)
      for (x = 0; x < w[0]; x++)
        if (bmfont_get_ink(a, gid, x, y) != bmfont_get_ink(b, gid, x, y))
          return 0;
  }

  return 1;
}

/* Non-zero if two files hold the same bytes. */
static int files_match(const char *a, const char *b)
{
  FILE *fa;
  FILE *fb;
  int   ca;
  int   cb;

  fa = fopen(a, "rb");
  fb = fopen(b, "rb");
  ca = cb = 0;
  if (fa && fb)
    do
    {
      ca = getc(fa);
      cb = getc(fb);
    }
    while (ca == cb && ca != EOF);

  if (fa)
    fclose(fa);
  if (fb)
    fclose(fb);
  return fa && fb && ca == cb;
}

/* Save a font, load it back and check nothing that matters changed, then
 * save the copy and check the writer is stable. */
static result_t bmfont_round_trip_cb(const char *name,
                                     const char *path,
                                     void       *opaque)
{
  bmfont_t *a = NULL;
  bmfont_t *b = NULL;
  int       ok;

  NOT_USED(opaque);

  ok = bmfont_create(NULL, path, &a) == result_OK &&
       bmfont_save_png(a, SAVE_TEST_PNG_A) == result_OK &&
       bmfont_create(NULL, SAVE_TEST_PNG_A, &b) == result_OK &&
       fonts_match(a, b) &&
       bmfont_save_png(b, SAVE_TEST_PNG_B) == result_OK &&
       files_match(SAVE_TEST_PNG_A, SAVE_TEST_PNG_B);

  bmfont_destroy(b);
  bmfont_destroy(a);

  if (!ok)
  {
    fprintf(stderr, "error: %s does not survive a save\n", name);
    return result_TEST_FAILED;
  }

  return result_OK;
}

/* Every shipped font survives a save. Then a blank font is built, edited,
 * saved and loaded back. */
static result_t bmfont_edit_test(const char *resources)
{
  result_t      rc;
  char          dir[512];
  bmfont_t     *a = NULL;
  bmfont_t     *b = NULL;
  int           gid;
  unsigned long cps[2];
  int           ascent;
  int           descent;
  int           width, height;

  snprintf(dir, sizeof(dir), "%s", pathf("%s/resources/bmfonts", resources));
  rc = bmfont_enumerate(dir, bmfont_round_trip_cb, NULL);
  if (rc)
    goto Failure;

  /* out-of-range blanks */
  if (bmfont_create_blank(NULL, 2, 8, 4, 1, &a) != result_BAD_ARG ||
      bmfont_create_blank(NULL, 33, 8, 4, 1, &a) != result_BAD_ARG ||
      /* too tall */
      bmfont_create_blank(NULL, 3, 9, 4, 1, &a) != result_BAD_ARG ||
      /* ascent */
      bmfont_create_blank(NULL, 8, 8, 7, 1, &a) != result_BAD_ARG ||
      bmfont_create_blank(NULL, 8, 8, 4, 0, &a) != result_BAD_ARG)
  {
    fprintf(stderr, "error: bmfont_create_blank took a bad argument\n");
    goto Failure;
  }

  rc = bmfont_create_blank(NULL, 8, 10, 7, 2, &a);
  if (rc)
    goto Failure;

  /* implicit cmap over every cell; 'A' is glyph 33 */
  if (bmfont_get_count(a) != 64 || bmfont_lookup(a, 'A') != 33 ||
      bmfont_get_codepoints(a, 33, cps, 2) != 1 || cps[0] != 'A' ||
      bmfont_get_advance(a, 33) != 7 || bmfont_get_ink(a, 33, 3, 3))
  {
    fprintf(stderr, "error: blank font is wrong\n");
    goto Failure;
  }

  bmfont_set_ink(a, 33, 0, 0, 1);
  bmfont_set_ink(a, 33, 7, 9, 1);
  bmfont_set_ink(a, 33, 7, 9, 0);
  bmfont_set_ink(a, 33, 6, 9, 1);
  bmfont_set_advance(a, 33, 0);
  bmfont_set_advance(a, 34, 8);

  rc = bmfont_add_rows(a, 1);
  if (rc)
    goto Failure;

  bmfont_set_ink(a, 63, 4, 5, 1);

  rc = bmfont_set_ascent(a, 5);
  if (rc)
    goto Failure;

  bmfont_get_info(a, NULL, NULL, &ascent, &descent);
  if (bmfont_get_count(a) != 96 || bmfont_lookup(a, ' ' + 95) != 95 ||
      ascent != 5 || descent != 4 ||
      bmfont_set_ascent(a, 9) != result_BAD_ARG ||
      !bmfont_get_ink(a, 33, 0, 0) || bmfont_get_ink(a, 33, 7, 9) ||
      !bmfont_get_ink(a, 33, 6, 9) || bmfont_get_advance(a, 33) != 0)
  {
    fprintf(stderr, "error: edits are wrong\n");
    goto Failure;
  }

  rc = bmfont_save_png(a, SAVE_TEST_PNG_A);
  if (rc)
    goto Failure;

  rc = bmfont_create(NULL, SAVE_TEST_PNG_A, &b);
  if (rc)
    goto Failure;

  if (!fonts_match(a, b))
  {
    fprintf(stderr, "error: edited font did not load back the same\n");
    goto Failure;
  }
  bmfont_destroy(b);
  b = NULL;

  /* resize: a column in at the left and out at the right, two rows on top */
  if (bmfont_resize(a, 0, 0, -6, 0) != result_BAD_ARG ||
      bmfont_resize(a, 0, -5, 0, 0) != result_BAD_ARG)
  {
    fprintf(stderr, "error: bmfont_resize took a bad argument\n");
    goto Failure;
  }

  rc = bmfont_resize(a, 1, 2, -1, 0);
  if (rc)
    goto Failure;

  bmfont_get_info(a, &width, &height, &ascent, &descent);
  if (width != 8 || height != 12 || ascent != 7 || descent != 4 ||
      !bmfont_get_ink(a, 33, 1, 2) || bmfont_get_ink(a, 33, 0, 0) ||
      !bmfont_get_ink(a, 33, 7, 11) || !bmfont_get_ink(a, 63, 5, 7) ||
      bmfont_get_advance(a, 33) != 1 || bmfont_get_advance(a, 34) != 8 ||
      bmfont_lookup(a, 'A') != 33)
  {
    fprintf(stderr, "error: resize is wrong\n");
    goto Failure;
  }

  rc = bmfont_save_png(a, SAVE_TEST_PNG_A);
  if (rc)
    goto Failure;

  rc = bmfont_create(NULL, SAVE_TEST_PNG_A, &b);
  if (rc)
    goto Failure;

  if (!fonts_match(a, b))
  {
    fprintf(stderr, "error: resized font did not load back the same\n");
    goto Failure;
  }

  rc = bmfont_resize(a, -1, -2, 1, 0);
  if (rc)
    goto Failure;

  bmfont_get_info(a, &width, &height, &ascent, &descent);
  if (width != 8 || height != 10 || ascent != 5 || descent != 4 ||
      !bmfont_get_ink(a, 33, 0, 0) || !bmfont_get_ink(a, 33, 6, 9))
  {
    fprintf(stderr, "error: resize back is wrong\n");
    goto Failure;
  }

  /* the implicit cmap follows the last cell with an advance width */
  bmfont_set_advance(a, 95, 0);
  if (bmfont_get_codepoints(a, 95, NULL, 0) != 0 ||
      bmfont_lookup(a, ' ' + 95) >= 0)
  {
    fprintf(stderr, "error: implicit cmap kept a cell with no advance\n");
    goto Failure;
  }
  bmfont_set_advance(a, 95, 4);
  if (bmfont_get_codepoints(a, 95, NULL, 0) != 1 ||
      bmfont_lookup(a, ' ' + 95) != 95)
  {
    fprintf(stderr, "error: implicit cmap missed a cell given an advance\n");
    goto Failure;
  }

  /* a row with no advance widths cannot be saved */
  for (gid = 0; gid < 32; gid++)
    bmfont_set_advance(a, gid, 0);
  if (bmfont_save_png(a, SAVE_TEST_PNG_B) != result_BMFONT_NO_ADVANCE)
  {
    fprintf(stderr, "error: saved a row with no advance widths\n");
    goto Failure;
  }

  bmfont_destroy(b);
  bmfont_destroy(a);
  remove(SAVE_TEST_PNG_A);
  remove(SAVE_TEST_PNG_B);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(b);
  bmfont_destroy(a);
  remove(SAVE_TEST_PNG_A);
  remove(SAVE_TEST_PNG_B);
  return result_TEST_FAILED;
}

#define SAVE_TEST_MAP_A DPTLIB_TMPPREFIX "bmfont-save-a.map"

/* Whether the file at path holds exactly text */
static int file_is(const char *path, const char *text)
{
  FILE  *fp;
  char   buf[512];
  size_t n;

  fp = fopen(path, "r");
  if (fp == NULL)
    return 0;

  n = fread(buf, 1, sizeof(buf) - 1, fp);
  fclose(fp);
  buf[n] = '\0';
  return strcmp(buf, text) == 0;
}

/* Edits the cmap of a blank face (U+0020..U+005F on glyphs 0..63): an alias,
 * a codepoint stolen from another glyph, a save and load, and a return to
 * the start, whose groups must join back up into one */
static result_t bmfont_cmap_edit_test(const char *resources)
{
  static const unsigned long too_big   = 0x110000;
  static const unsigned long a_alpha[] = { 0x391, 'A' };
  static const unsigned long a[]       = { 'A' };
  static const unsigned long space[]   = { ' ' };
  static const char          edited[]  =
    "# test\n"
    "U+0021..U+0040  1\n"
    "U+0041          0\n"
    "U+0042..U+005F  34\n"
    "U+0391          33\n";
  static const char          restored[] = "U+0020..U+005F  0\n";

  result_t      rc;
  bmfont_t     *f = NULL;
  bmfont_t     *g = NULL;
  unsigned long cps[2];

  NOT_USED(resources);

  rc = bmfont_create_blank(NULL, 8, 10, 7, 2, &f);
  if (rc)
    goto Failure;

  if (bmfont_set_codepoints(f, 1, &too_big, 1) != result_BAD_ARG ||
      bmfont_lookup(f, '!') != 1)
  {
    fprintf(stderr, "error: bmfont_set_codepoints took a bad codepoint\n");
    goto Failure;
  }

  rc = bmfont_set_codepoints(f, 33, a_alpha, 2);
  if (rc)
    goto Failure;

  if (bmfont_lookup(f, 'A') != 33 || bmfont_lookup(f, 0x391) != 33 ||
      bmfont_lookup(f, '@') != 32 || bmfont_lookup(f, 'B') != 34 ||
      bmfont_get_codepoints(f, 33, cps, 2) != 2 ||
      cps[0] != 'A' || cps[1] != 0x391)
  {
    fprintf(stderr, "error: alias is wrong\n");
    goto Failure;
  }

  rc = bmfont_set_codepoints(f, 0, a, 1);
  if (rc)
    goto Failure;

  if (bmfont_lookup(f, 'A') != 0 || bmfont_lookup(f, ' ') != -1 ||
      bmfont_get_codepoints(f, 33, cps, 2) != 1 || cps[0] != 0x391)
  {
    fprintf(stderr, "error: stolen codepoint is wrong\n");
    goto Failure;
  }

  rc = bmfont_save_png(f, SAVE_TEST_PNG_A);
  if (rc)
    goto Failure;

  rc = bmfont_save_map(f, SAVE_TEST_MAP_A, "# test\n");
  if (rc)
    goto Failure;

  if (!file_is(SAVE_TEST_MAP_A, edited))
  {
    fprintf(stderr, "error: saved map is wrong\n");
    goto Failure;
  }

  rc = bmfont_create(NULL, SAVE_TEST_PNG_A, &g);
  if (rc)
    goto Failure;

  if (bmfont_lookup(g, 'A') != 0 || bmfont_lookup(g, ' ') != -1 ||
      bmfont_lookup(g, 0x391) != 33)
  {
    fprintf(stderr, "error: saved map did not load back the same\n");
    goto Failure;
  }

  rc = bmfont_set_codepoints(f, 0, space, 1);
  if (rc == result_OK)
    rc = bmfont_set_codepoints(f, 33, a, 1);
  if (rc == result_OK)
    rc = bmfont_save_map(f, SAVE_TEST_MAP_A, NULL);
  if (rc)
    goto Failure;

  if (!file_is(SAVE_TEST_MAP_A, restored))
  {
    fprintf(stderr, "error: restored map did not join up\n");
    goto Failure;
  }

  /* removing a row cuts the group that crosses it */
  if (bmfont_remove_rows(f, 0) != result_BAD_ARG ||
      bmfont_remove_rows(f, 2) != result_BAD_ARG)
  {
    fprintf(stderr, "error: bmfont_remove_rows took a bad argument\n");
    goto Failure;
  }

  rc = bmfont_remove_rows(f, 1);
  if (rc)
    goto Failure;

  if (bmfont_get_count(f) != 32 || bmfont_lookup(f, '?') != 31 ||
      bmfont_lookup(f, '@') != -1 || bmfont_lookup(f, 'A') != -1)
  {
    fprintf(stderr, "error: removed row is still mapped\n");
    goto Failure;
  }

  /* an implicit cmap shrinks with the rows */
  bmfont_destroy(f);
  f  = NULL;
  rc = bmfont_create_blank(NULL, 8, 10, 7, 3, &f);
  if (rc == result_OK)
    rc = bmfont_remove_rows(f, 2);
  if (rc)
    goto Failure;

  if (bmfont_get_count(f) != 32 || bmfont_lookup(f, ' ' + 31) != 31 ||
      bmfont_lookup(f, ' ' + 32) != -1)
  {
    fprintf(stderr, "error: implicit cmap did not shrink\n");
    goto Failure;
  }

  bmfont_destroy(g);
  bmfont_destroy(f);
  remove(SAVE_TEST_PNG_A);
  remove(SAVE_TEST_MAP_A);
  return result_TEST_PASSED;


Failure:
  bmfont_destroy(g);
  bmfont_destroy(f);
  remove(SAVE_TEST_PNG_A);
  remove(SAVE_TEST_MAP_A);
  return result_TEST_FAILED;
}

/* Checks bmfont_wrap on a blank face, where 28 pixels fit three glyphs: it
 * breaks at spaces, at newlines and, for a long word, between characters */
static result_t bmfont_wrap_test(const char *resources)
{
  static const char text[] = "aa bb\ncc dddddd";
  static const int  lines[] = { 2, 2, 2, 3, 3 };

  result_t  rc;
  bmfont_t *font;
  int       len;
  int       at;
  int       i;

  NOT_USED(resources);

  rc = bmfont_create_blank(NULL, 8, 10, 7, 1, &font);
  if (rc)
    return rc;

  len = (int) strlen(text);
  at  = 0;
  for (i = 0; i < (int) NELEMS(lines); i++)
  {
    if (bmfont_wrap(font, text, len, &at, 28) != lines[i])
    {
      fprintf(stderr, "error: bmfont_wrap line %d is wrong\n", i);
      bmfont_destroy(font);
      return result_TEST_FAILED;
    }
  }

  bmfont_destroy(font);
  return at == len ? result_TEST_PASSED : result_TEST_FAILED;
}

/* Count a glyph's ink pixels. */
static int ink_count(const bmfont_t *font, int gid, int w, int h)
{
  int n;
  int y, x;

  n = 0;
  for (y = 0; y < h; y++)
    for (x = 0; x < w; x++)
      n += bmfont_get_ink(font, gid, x, y);

  return n;
}

static result_t bmfont_spread_test(const char *resources)
{
  result_t  rc;
  bmfont_t *font;
  unsigned  all;
  int       ok;

  NOT_USED(resources);

  rc = bmfont_create_blank(NULL, 8, 10, 7, 2, &font);
  if (rc)
    return rc;

  all = 0x1FFu & ~bmfont_SPREAD(1, 1);

  /* thicken one pixel right and down: the advance grows by a pixel */
  bmfont_set_ink(font, 33, 3, 3, 1);
  ok = !bmfont_spread_clips(font, 33, all) &&
       bmfont_spread(font, 33, bmfont_SPREAD(2, 1) | bmfont_SPREAD(1, 2), 0) &&
       ink_count(font, 33, 8, 10) == 3 &&
       bmfont_get_ink(font, 33, 4, 3) && bmfont_get_ink(font, 33, 3, 4) &&
       bmfont_get_advance(font, 33) == 8;

  /* outline one pixel: a ring of 8 round an empty centre; no spread is a
   * no-op */
  bmfont_set_ink(font, 34, 5, 5, 1);
  ok = ok && !bmfont_spread(font, 34, 0, 1) &&
       bmfont_spread(font, 34, all, 1) &&
       ink_count(font, 34, 8, 10) == 8 && !bmfont_get_ink(font, 34, 5, 5) &&
       bmfont_get_ink(font, 34, 4, 4) && bmfont_get_ink(font, 34, 6, 6);

  /* ink in the last column clips only when it spreads right */
  bmfont_set_ink(font, 35, 7, 0, 1);
  ok = ok && bmfont_spread_clips(font, 35, bmfont_SPREAD(2, 1)) &&
       bmfont_spread_clips(font, 35, bmfont_SPREAD(1, 0)) &&
       !bmfont_spread_clips(font, 35, bmfont_SPREAD(0, 2));

  bmfont_destroy(font);
  if (!ok)
  {
    fprintf(stderr, "error: bmfont_spread is wrong\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

/* ----------------------------------------------------------------------- */

/* A codepoint only the fallback maps takes its glyph and advance; ASCII, and
 * codepoints neither font maps, stay with the first font. The fallback's cell
 * is taller, so its ground must still be cut to the first font's cell. */
static result_t bmfont_fallback_test(const char *resources)
{
  enum { W = 40, H = 24, BASELINE = 14 };

  static const char          sample[] = "A\xE2\x9C\x93" "A"; /* U+2713 */
  static const unsigned long tick[]   = { '*', 0x2713 };

  result_t            rc;
  bmfont_t           *font;
  bmfont_t           *symbols;
  int                 ok;
  colour_t            white;
  colour_t            black;
  bitmap_t            bm;
  screen_t            scr;
  pixelfmt_bgrx8888_t pixels[W * H];
  pixelfmt_bgrx8888_t paper;
  point_t             pos;
  point_t             end_pos;
  int                 x, y;
  int                 ink;

  NOT_USED(resources);

  symbols = NULL;
  rc = bmfont_create_blank(NULL, 8, 10, 7, 1, &font);
  if (rc == result_OK)
    rc = bmfont_add_rows(font, 1); /* reach 'A' */
  if (rc == result_OK)
    rc = bmfont_create_blank(NULL, 12, 14, 10, 1, &symbols);
  if (rc == result_OK)
    rc = bmfont_set_codepoints(symbols, 3, tick, NELEMS(tick));
  if (rc == result_OK)
    rc = bmfont_set_codepoints(font, '*' - ' ', NULL, 0);
  if (rc)
  {
    bmfont_destroy(symbols);
    bmfont_destroy(font);
    return rc;
  }

  bmfont_set_advance(symbols, 3, 4);
  bmfont_set_ink(symbols, 3, 1, 9, 1); /* just above the baseline */

  /* caret_x is one less than the advance: 8 for the box, then 5 */
  ok = bmfont_caret_x(font, sample + 1, 3, NULL) == 7;
  bmfont_set_fallback(font, symbols);
  ok = ok && bmfont_caret_x(font, sample + 1, 3, NULL) == 4 &&
       bmfont_caret_x(font, "*", 1, NULL) == 7 &&
       bmfont_caret_x(font, "\xE2\x9C\x94", 3, NULL) == 7 &&
       bmfont_lookup(font, 0x2713) == -1;

  white = colour_rgb(0xFF, 0xFF, 0xFF);
  black = colour_rgb(0x00, 0x00, 0x00);
  bitmap_init(NULL, &bm, SIZE2D(W, H), pixelfmt_bgrx8888,
              W * (int) sizeof(pixels[0]), NULL, pixels);
  bitmap_clear(&bm, black);
  screen_for_bitmap(&scr, &bm);

  /* black ground, white paper: the tick's one ink pixel is black again */
  pos = POINT(2, BASELINE);
  rc  = bmfont_draw(font, &scr, sample, (int) sizeof(sample) - 1, black, white,
                    NULL, &pos, &end_pos);
  ok  = ok && rc == result_OK && end_pos.x == pos.x + 8 + 5 + 8 &&
        end_pos.y == pos.y;

  ink = 0;
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
    {
      int inside;

      inside = x >= pos.x && x < end_pos.x &&
               y >= BASELINE - 7 && y < BASELINE + 3;
      paper  = pixels[y * W + x] & 0x00FFFFFFu;
      if (inside && paper == 0)
      {
        ink++;
        ok = ok && x == pos.x + 8 + 1 && y == BASELINE - 1;
      }
      else if (!inside)
      {
        ok = ok && paper == 0;
      }
    }
  ok = ok && ink == 1;

  /* a monospaced font keeps its pitch */
  bmfont_set_flags(font, bmfont_FLAG_MONOSPACE);
  ok = ok && bmfont_caret_x(font, sample + 1, 3, NULL) ==
             bmfont_caret_x(font, "A", 1, NULL);

  bmfont_destroy(font);
  bmfont_destroy(symbols);
  if (!ok)
  {
    fprintf(stderr, "error: bmfont_set_fallback is wrong\n");
    return result_TEST_FAILED;
  }

  return result_TEST_PASSED;
}

/* ----------------------------------------------------------------------- */

result_t bmfont_test(const char *resources)
{
  static const struct
  {
    int        width, height;
    pixelfmt_t fmt;
    int        log2bpp;
  }
  tab[] =
  {
    { 800, 600, pixelfmt_p1       },
    { 800, 600, pixelfmt_p2       },
    { 800, 600, pixelfmt_p4       },
    { 800, 600, pixelfmt_p8       },
    { 800, 600, pixelfmt_rgbx5551 },
    { 800, 600, pixelfmt_rgb565   },
    { 800, 600, pixelfmt_bgrx8888 },
    { 800, 600, pixelfmt_rgbx8888 }
  };

  result_t rc;
  int      i;

  rc = bmfont_enumerate_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_is_monospace_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_monospace_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_spacing_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_measure_render_match_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_full_width_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_caret_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_cmap_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_metrics_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_utf8_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_p8_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_edit_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_cmap_edit_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_wrap_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_spread_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  rc = bmfont_fallback_test(resources);
  if (rc != result_TEST_PASSED)
    return rc;

  for (i = 0; i < NELEMS(tab); i++)
  {
    rc = bmfont_test_one_format(resources,
                                tab[i].width,
                                tab[i].height,
                                tab[i].fmt);
    if (rc != result_TEST_PASSED)
      return rc;
  }

  return rc;
}

/* vim: set ts=8 sts=2 sw=2 et: */
