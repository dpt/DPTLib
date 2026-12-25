# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > kmeans

`kmeans` builds an optimised palette for a deep (`rgbx8888` or `rgba8888`)
bitmap. It takes the palette from [wu](wu.md) and refines it with k-means
(Lloyd's algorithm). It usually gives lower error than Wu's method alone, and
takes longer. Pair it with [dither](dither.md) to reduce an image to the
palette.

## API

```C
#define kmeans_MIN_COLOURS (2)
#define kmeans_MAX_COLOURS (256)

result_t kmeans_make_palette(const alloc_t  *alloc,
                             const bitmap_t *src,
                             int             ncolours,
                             colour_t       *palette,
                             int            *nfound);
```

The arguments, the errors and the merging of colours that share a histogram bin
are the same as for [wu](wu.md).

## How it works

**Seed.** Wu's method cuts colour space into boxes and never revisits a cut.
Its palette is a good start, and makes the result repeatable. If Wu's palette
is not full then each occupied bin has its own entry, and there is nothing to
refine.

**Histogram.** Each pixel adds to one of 32×32×32 bins: a count and red, green
and blue sums. Only the occupied bins are kept, each with its mean colour.

**Passes.** Each pass maps every bin to the palette entry nearest to its mean.
Then it moves each entry to the mean of the pixels mapped to it. Neither step
raises the total squared error of the bins, apart from rounding in their means.
The passes stop when no entry moves, or after 16.

**Unused entries.** If no bin maps to an entry, the entry moves to the bin that
adds the most error.

## Costs

The bins take 768 KB during the call. Wu's tables are freed first. A pass costs
at most one distance per occupied bin per entry, and three divisions per entry.
The search starts from the bin's last entry and compares green first, which
rejects most entries after one multiplication.

The method minimises squared error, so it favours colours that cover many
pixels. A small vivid detail can lose its colour.
