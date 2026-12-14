/* geom/region/threshold.c -- region of the bytes reaching a threshold */

#include "impl.h"

/* ----------------------------------------------------------------------- */

result_t region_from_threshold(const alloc_t       *alloc,
                               const unsigned char *base,
                               int                  rowbytes,
                               size2d_t             size,
                               int                  threshold,
                               region_t           **out)
{
  result_t             rc;
  region__builder_t    b;
  int                  y;
  const unsigned char *row;
  int                  x, x0;

  *out = NULL;

  if (size.w <= 0 || size.h <= 0)
    return result_OK;

  rc = region__builder_init(&b, alloc, 0, size.h);
  if (rc != result_OK)
    return rc;

  for (y = 0; rc == result_OK && y < size.h; y++)
  {
    region__builder_row(&b, y);

    row = base + (size_t) y * (size_t) rowbytes;
    for (x = 0; rc == result_OK && x < size.w; x++)
    {
      if (row[x] < threshold)
        continue;

      x0 = x;
      while (x < size.w && row[x] >= threshold)
        x++;
      rc = region__builder_add(&b, x0, x);
    }
  }

  if (rc == result_OK)
    rc = region__builder_finish(&b, out);
  else
    region__builder_abort(&b);

  return rc;
}
