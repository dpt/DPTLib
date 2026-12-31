/* test/all-tests.h */

#ifndef TESTS_ALL_TESTS_H
#define TESTS_ALL_TESTS_H

#include "base/result.h"

typedef result_t (testfn_t)(const char *resources);

/* Frames an interactive (SDL) test runs before quitting by itself; 0 waits
 * for the user to quit. Set by DPTLibTest's -autoquit option. */
extern int test_autoquit;

/* datastruct */
extern testfn_t atom_test,
                bitarr_test,
                bitfifo_test,
                bitvec_test,
                cache_test,
                hash_test,
                list_test,
                nodegraph_test,
                ntree_test,
                vector_test;

/* database */
extern testfn_t pickle_test,
                tagdb_test;

/* framebuf */
extern testfn_t bitmap_load_test,
                bitmap_resize_test,
                bitmap_rle_test, bitmap_convert_test, span_test,
                bmfont_test,
                bmfontcache_test,
                bmfontfamily_test,
                bordertiles_test,
                colour_test,
                colourspace_test,
                composite_test,
                curve_test,
                dither_test,
                effects_test,
                kmeans_test,
                octree_test,
                paint_test,
                palettes_test,
                particles_test,
                pattern_test,
                pixelmap_test,
                quadtile_test,
                screen_test,
                synth_test,
                tonemap_test,
                wu_test;

/* geom */
extern testfn_t box_test,
                hull_test,
                layout_test,
                packer_test,
                region_test,
                stack_test,
                stage_test;

/* io */
extern testfn_t dirlist_test,
                fileops_test,
                filetype_test,
                json_test,
                keyval_test,
                path_test,
                stream_test;

/* text */
extern testfn_t bmtext_test,
                mdspans_test,
                mdtext_test,
                numfmt_test,
                txtfmt_test,
                utf8_test;

/* utils */
extern testfn_t array_test,
                barith_test,
                bsearch_test,
                bytesex_test,
                easing_test,
                maths_test,
                pack_test,
                rng_test;

#endif /* TESTS_ALL_TESTS_H */
