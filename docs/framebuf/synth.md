# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > synth

`synth` makes a new texture that looks like a sample picture. The result can be
any size and it tiles. The work is done in steps, so that a caller can stay
responsive and show the result as it forms.

## API

```C
typedef struct synth_params
{
  int      radius;    /* 1 to 4: a 3x3 to 9x9 neighbourhood */
  int      coherence; /* 0 to 100 */
  int      passes;    /* 1 to 16 */
  uint32_t seed;
}
synth_params_t;

result_t synth_create(const alloc_t        *alloc,
                      const bitmap_t       *src,
                      bitmap_t             *dst,
                      const synth_params_t *params,
                      synth_t             **synth);
void synth_destroy(synth_t *synth);
int synth_step(synth_t *synth, int npixels, box_t *changed);
```

Both bitmaps are borrowed. They must be 32bpp and share a format. Call
`synth_step` until it returns zero. After each step `changed` is the part of
`dst` to redraw.

## Parameters

**Radius.** A larger neighbourhood keeps larger features. It should span the
smallest shape that matters, such as the mortar between bricks and the edge of
the brick. 3 suits most samples.

**Coherence.** How much a place that continues a copy is preferred. A larger
value copies larger pieces of the sample whole.

**Passes.** More passes hide more of the joins. 4 is enough for most samples.

**Seed.** Each seed gives another result.

## How it works

**Map.** Each pixel of the result holds the place in the sample that it copies.
The search changes the map, never the colours directly.

**Pyramid.** Both pictures are halved up to five times, while the sample stays
large enough to search. The coarsest map starts at random. Each finished map is
doubled to start the next level.

**Passes.** Each pass visits every pixel, alternate passes in reverse. It
compares the square around the pixel with the square around a candidate, as a
sum of squared differences of red, green and blue. The candidates are the
places that continue the copies made around the pixel, then random places ever
closer to the best so far. The result's coordinates wrap, so the result tiles.
The sample's do not, so the sample need not tile.

## Costs

The time grows with the pixels in the result, the passes and the area of the
neighbourhood. It hardly depends on the size of the sample.

The search is not exhaustive, so the match found is good rather than best.
Large regular patterns tile cleanly only if the result's size is near a multiple
of the pattern's.
