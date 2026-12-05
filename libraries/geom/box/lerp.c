/* geom/box/lerp.c -- box part way from box "a" to box "b" */

#include "base/utils.h"

#include "geom/box.h"

void box_lerp(const box_t *a, const box_t *b, int num, int den, box_t *out)
{
  out->x0 = a->x0 + (b->x0 - a->x0) * num / den;
  out->y0 = a->y0 + (b->y0 - a->y0) * num / den;
  out->x1 = a->x1 + (b->x1 - a->x1) * num / den;
  out->y1 = a->y1 + (b->y1 - a->y1) * num / den;
}
