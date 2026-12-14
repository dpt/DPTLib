/* framebuf/span-registry/regdata.h */

#ifndef SPAN_REGISTRY_REGDATA_H
#define SPAN_REGISTRY_REGDATA_H

#include "base/utils.h"

#include "framebuf/span-bgra8888.h"
#include "framebuf/span-bgrx8888.h"
#include "framebuf/span-p1.h"
#include "framebuf/span-p2.h"
#include "framebuf/span-p4.h"
#include "framebuf/span-p8.h"
#include "framebuf/span-rgb565.h"
#include "framebuf/span-rgbx5551.h"
#include "framebuf/span-rgbx8888.h"
#include "framebuf/span-xbgr8888.h"
#include "framebuf/span-y8.h"

/* FIXME: Register these spans at runtime to avoid linking all referenced
 * spans into the binary. */
static const span_t *spans[] =
{
  &span_bgra8888,
  &span_bgrx8888,
  &span_p1,
  &span_p2,
  &span_p4,
  &span_p8,
  &span_rgb565,
  &span_rgbx5551,
  &span_rgbx8888,
  &span_xbgr8888,
  &span_y8,
};

static const int nspans = NELEMS(spans);

#endif /* SPAN_REGISTRY_REGDATA_H */
