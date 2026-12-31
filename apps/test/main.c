/* test/main.c */
//  main.c
//  DPTLibTest
//
//  Created by David Thomas on 09/12/2014.
//  Copyright (c) 2014-2026 David Thomas. All rights reserved.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

#ifdef FORTIFY
#include "fortify/fortify.h"
#endif

#include "base/result.h"
#include "base/utils.h"

#include "test/all-tests.h"

/* ----------------------------------------------------------------------- */

typedef struct test
{
  const char *name;
  testfn_t   *test;
}
test_t;

/* ----------------------------------------------------------------------- */

static const test_t tests[] =
{
  { "atom",       atom_test       },
  { "bitarr",     bitarr_test     },
  { "bitfifo",    bitfifo_test    },
  { "bitvec",     bitvec_test     },
  { "cache",      cache_test      },
  { "hash",       hash_test       },
  { "list",       list_test       },
  { "nodegraph",  nodegraph_test  },
  { "ntree",      ntree_test      },
  { "bmtext",     bmtext_test     },
  { "mdspans",    mdspans_test    },
  { "mdtext",     mdtext_test     },
  { "numfmt",     numfmt_test     },
  { "txtfmt",     txtfmt_test     },
  { "utf8",       utf8_test       },
  { "vector",     vector_test     },

  { "pickle",     pickle_test     },
  { "tagdb",      tagdb_test      },

  { "bmfont",      bmfont_test      },
  { "bmfontcache", bmfontcache_test },
  { "bmfontfamily", bmfontfamily_test },
  { "bordertiles", bordertiles_test },
  { "colour",     colour_test     },
  { "colourspace", colourspace_test },
  { "composite",   composite_test   },
  { "bitload",     bitmap_load_test },
  { "bitresize",   bitmap_resize_test },
  { "rle",         bitmap_rle_test  },
  { "bitconvert",  bitmap_convert_test },
  { "span",        span_test        },
  { "curve",       curve_test       },
  { "dither",      dither_test      },
  { "effects",     effects_test     },
  { "kmeans",      kmeans_test      },
  { "octree",      octree_test      },
  { "paint",       paint_test       },
  { "palettes",    palettes_test    },
  { "particles",   particles_test   },
  { "pattern",     pattern_test     },
  { "pixelmap",    pixelmap_test    },
  { "quadtile",    quadtile_test    },
  { "screen",      screen_test      },
  { "synth",       synth_test       },
  { "tonemap",     tonemap_test     },
  { "wu",          wu_test          },

  { "box",        box_test        },
  { "hull",       hull_test       },
  { "layout",     layout_test     },
  { "packer",     packer_test     },
  { "region",     region_test     },
  { "stack",      stack_test      },
  { "stage",      stage_test      },

  { "dirlist",    dirlist_test    },
  { "fileops",    fileops_test    },
  { "filetype",   filetype_test   },
  { "json",       json_test       },
  { "keyval",     keyval_test     },
  { "path",     path_test       },
  { "stream",     stream_test     },

  { "array",      array_test      },
  { "barith",     barith_test     },
  { "bsearch",    bsearch_test    },
  { "bytesex",    bytesex_test    },
  { "easing",     easing_test     },
  { "maths",      maths_test      },
  { "pack",       pack_test       },
  { "rng",        rng_test        },
};

static const int ntests = NELEMS(tests);

/* ponytail: fixed frame count; take a number on the command line if a
 * test ever needs longer to cover its draw paths */
#define AUTOQUIT_FRAMES 60

int test_autoquit = 0;

/* ----------------------------------------------------------------------- */

static int runtest(const char *resources, const test_t *t)
{
  clock_t  start, end;
  result_t rc;
  double   elapsed;

  printf(">>\n" ">> Begin %s tests\n" ">>\n", t->name);

  start = clock();
  rc = t->test(resources);
  end = clock();

#ifdef FORTIFY
  Fortify_CheckAllMemory();
#endif

  if (rc != result_TEST_PASSED)
  {
    printf("** ****************\n");
    printf("** * TEST FAILING *\n");
    printf("** ****************\n");
  }

  elapsed = (double)(end - start) / CLOCKS_PER_SEC;
  printf("<<\n" "<< %s tests complete in %.4fs.\n" "<<\n" "\n", t->name, elapsed);

  return rc;
}

int main(int argc, char *argv[])
{
  const char *resources = NULL;
  int         testargvidx[100];
  int         nargs;
  int         nrun;
  int         nfailures;
  clock_t     start, end;
  int         i;
  double      elapsed;
  int         npassed;

#ifdef _MSC_VER
  /* Route assert()/runtime-check failures to stderr instead of a blocking
   * dialog box, so a CI run reports the failure instead of hanging or
   * exiting silently. */
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif

  /* Line-buffer stdout so output up to the point of a crash is still
   * flushed, even when redirected (Windows fully-buffers by default). */
  setvbuf(stdout, NULL, _IOLBF, BUFSIZ);

#ifdef FORTIFY
  Fortify_EnterScope();
#endif

  nrun      = 0;
  nfailures = 0;

  start = clock();

  nargs = 0;
  for (i = 1; i < argc; i++)
    if (strcmp(argv[i], "-resources") == 0)
      resources = argv[++i];
    else if (strcmp(argv[i], "-autoquit") == 0)
      test_autoquit = AUTOQUIT_FRAMES;
    else
      testargvidx[nargs++] = i;

  if (resources == NULL)
  {
    fprintf(stderr, "Error: No resources path was specified\n");
    goto cleanup;
  }

  if (nargs == 0)
  {
    /* run all tests */

    printf("++ Running all tests.\n");

    for (i = 0; i < ntests; i++)
    {
      nrun++;
      if (runtest(resources, &tests[i]) != result_TEST_PASSED)
        nfailures++;
    }
  }
  else
  {
    /* run the specified tests only */

    for (i = 0; i < nargs; i++)
    {
      int j;

      printf("++ Running specified tests only.\n");

      for (j = 0; j < ntests; j++)
        if (strcmp(tests[j].name, argv[testargvidx[i]]) == 0)
          break;

      if (j == ntests)
      {
        printf("** Unknown test '%s'.\n", argv[testargvidx[i]]);
      }
      else
      {
        nrun++;
        if (runtest(resources, &tests[j]) != result_TEST_PASSED)
          nfailures++;
      }
    }
  }

  end = clock();

  elapsed = (double)(end - start) / CLOCKS_PER_SEC;
  npassed = nrun - nfailures;
  printf("++ Tests completed in %.4fs: %d of %d tests passed.\n",
         elapsed,
         npassed,
         nrun);

cleanup:
#ifdef FORTIFY
  Fortify_LeaveScope();
  Fortify_OutputStatistics();
#endif

  exit(nfailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
}
