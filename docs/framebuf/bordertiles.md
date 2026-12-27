# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > bordertiles

`bordertiles` makes the tiles that a tile map needs where one texture meets
another, such as grass that ends at sand.

## API

```C
typedef struct bordertiles_params
{
  int      corner;    /* bordertiles_CORNER_ROUND or _ANGLED */
  int      softness;  /* 0 to 100 */
  int      roughness; /* 0 to 100 */
  uint32_t seed;
}
bordertiles_params_t;

result_t bordertiles_make(const bitmap_t             *inner,
                          const bitmap_t             *outer,
                          const bordertiles_params_t *params,
                          bitmap_t                   *sheet);
```

Every bitmap is `pixelfmt_rgba8888`. The two textures are squares of the same
size, with a side that is a power of two from 8 to 1024. The outer texture can
be NULL for transparent. The sheet is 5 tiles by 3.

## The sheet

The left three columns are an island of the inner texture in the outer. The
2 x 2 block at the top right is a pond of the outer texture in the inner. The
last two tiles are plain: the inner, then the outer.

| Column 1            | Column 2    | Column 3             | Column 4         | Column 5          |
| ------------------- | ----------- | -------------------- | ---------------- | ----------------- |
| top left corner     | top edge    | top right corner     | pond top left    | pond top right    |
| left edge           | plain inner | right edge           | pond bottom left | pond bottom right |
| bottom left corner  | bottom edge | bottom right corner  | plain inner      | plain outer       |

## How it works

Each pixel has a distance across the border, from 0 at the outer texture to 1
at the inner. An edge uses the distance to one side. A corner uses the distance
to a point, straight for a round corner or the sum of across and down for an
angled one.

Noise moves the border. The same noise, which wraps, serves every tile, so the
border agrees wherever two tiles meet. The noise fades out towards 0 and 1, so
a side that should be plain stays plain.
