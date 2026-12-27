# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > quadtile

`quadtile` cuts a four-sided patch out of a photograph and flattens it into a
rectangular tile. A wall photographed at an angle comes out square on.

## API

```C
typedef struct quadtile_params
{
  int evenness;  /* 0 to 100 percent */
  int overlap;   /* 0 to quadtile_MAX_OVERLAP percent */
  int sharpness; /* 0 to 100 */
}
quadtile_params_t;

int quadtile_valid(const point_t corners[4]);

result_t quadtile_make(const alloc_t           *alloc,
                       const bitmap_t          *src,
                       const point_t            corners[4],
                       const quadtile_params_t *params,
                       bitmap_t                *dst);
```

Both bitmaps are `pixelfmt_rgba8888`. The tile can be any size up to 4096
square. The corners are where the tile's top left, top right, bottom right and
bottom left are in the photograph, in pixels. They can be outside it: its edge
pixels repeat there.

`quadtile_valid` tells whether four corners will do. No corner can point
inwards, no sides can cross and no three corners can be in line.

## How it works

1. **Flatten.** Four pairs of corners fix one perspective transform. It gives
   the place in the photograph of each pixel of the tile, which is read with
   bilinear filtering. When the patch is bigger than the tile, each pixel is
   the average of up to 8 x 8 samples.
2. **Even the light.** The average brightness of each quarter of the patch
   gives a smooth estimate of the light across it. Each pixel is scaled by how
   far the light there is from the average. `evenness` says how much of this
   to do.
3. **Overlap.** The patch is flattened to be larger than the tile by `overlap`
   percent. The extra strips, at the right and the bottom, fade into the left
   and the top. The tile then runs on into itself when it repeats.
4. **Sharpen.** Each pixel moves away from the average of its eight
   neighbours. The neighbours wrap if there is an overlap.
