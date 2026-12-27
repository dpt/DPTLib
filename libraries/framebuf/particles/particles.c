/* framebuf/particles/particles.c -- looping particle animations */

#include <math.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/particles.h"
#include "utils/rng.h"

/* ----------------------------------------------------------------------- */

#define FULL        (65535) /* full brightness in the glow buffer */
#define PROFILE     (1024)  /* entries in a sprite's profile */
#define MAX_BLUR    (8)     /* most copies drawn along a particle's move */
#define PULL_RADIUS (0.5f)  /* reach of the attractor: with the wrap, any more
                             * would pull from both sides at once */
#define LIFE_VARY   (0.25f) /* shortest life is this much less */
#define SPEED_VARY  (0.2f)  /* speeds differ by this much either way */
#define TWO_PI      (6.28318531f)

/* a particle, in fractions of the side */
typedef struct particle
{
  rng_t rng;
  int   life; /* in frames, 0 if there is no particle */
  float x, y; /* 0 to 1 */
  float vx, vy;
  float radius;
}
particle_t;

struct particles
{
  const alloc_t     *alloc;
  int                side;
  particles_params_t params;
  int                frame; /* the next to draw */
  uint16_t          *glow;  /* side * side */
  float              profile[PROFILE + 1]; /* brightness by distance squared */
  particle_t         all[particles_MAX_COUNT];
};

/* ----------------------------------------------------------------------- */

static int in_range(int value, int min, int max)
{
  return value >= min && value <= max;
}

/* also refuses a NaN */
static int is_place(float x, float y)
{
  return x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f;
}

static int params_valid(const particles_params_t *p)
{
  return in_range(p->frames, 2, particles_MAX_FRAMES) &&
         in_range(p->count, 1, particles_MAX_COUNT) &&
         in_range(p->life, 1, 100) &&
         in_range(p->speed, 0, 100) &&
         in_range(p->direction, 0, 360) &&
         in_range(p->spread, 0, 360) &&
         in_range(p->wander, 0, 100) &&
         in_range(p->scatter, 0, 100) &&
         in_range(p->size, 1, 50) &&
         in_range(p->brightness, 1, 100) &&
         in_range(p->trail, 0, 95) &&
         in_range(p->damping, 0, 50) &&
         in_range(p->pull, -100, 100) &&
         is_place(p->emitter_x, p->emitter_y) &&
         is_place(p->attractor_x, p->attractor_y);
}

result_t particles_create(const alloc_t            *alloc,
                          int                       side,
                          const particles_params_t *params,
                          particles_t             **particles)
{
  particles_t *p;
  size_t       bytes;
  int          i;

  if (!in_range(side, 1, particles_MAX_SIDE) || !params_valid(params))
    return result_BAD_ARG;

  if (alloc == NULL)
    alloc = &alloc_default;

  p = alloc->malloc(sizeof(*p));
  if (p == NULL)
    return result_OOM;

  memset(p, 0, sizeof(*p));
  p->alloc  = alloc;
  p->side   = side;
  p->params = *params;

  bytes   = (size_t) side * side * sizeof(*p->glow);
  p->glow = alloc->malloc(bytes);
  if (p->glow == NULL)
  {
    alloc->free(p);
    return result_OOM;
  }
  memset(p->glow, 0, bytes);

  /* a sharp point of light, falling along a quarter circle to nothing */
  for (i = 0; i <= PROFILE; i++)
  {
    float t;

    t             = 1.0f - sqrtf((float) i / PROFILE);
    p->profile[i] = 1.0f - sqrtf(1.0f - t * t);
  }

  *particles = p;

  return result_OK;
}

void particles_destroy(particles_t *doomed)
{
  if (doomed == NULL)
    return;

  doomed->alloc->free(doomed->glow);
  doomed->alloc->free(doomed);
}

result_t particles_set_params(particles_t              *particles,
                              const particles_params_t *params)
{
  if (!params_valid(params))
    return result_BAD_ARG;

  particles->params = *params;
  particles->frame %= params->frames;

  return result_OK;
}

/* ----------------------------------------------------------------------- */

/* 0 up to 1 */
static float rnd(rng_t *rng)
{
  return (float) (rng_xorshift32(rng) >> 8) / (1 << 24);
}

/* bring a coordinate back to 0 up to 1 */
static float wrap(float x)
{
  x -= floorf(x);

  return x < 1.0f ? x : 0.0f; /* a tiny negative rounds up to 1 */
}

/* Give birth to particle i. Its random numbers depend on nothing but the seed
 * and i, so it lives the same life in every loop. */
static void particle_birth(const particles_t *p, particle_t *q, int i)
{
  const particles_params_t *params;
  float                     angle;
  float                     speed;

  params = &p->params;

  rng_seed(&q->rng, rng_hash32(params->seed, i));

  q->life = (int) (params->frames * params->life / 100.0f *
                   (1.0f - LIFE_VARY * rnd(&q->rng)));
  q->life = MAX(q->life, 1);

  q->x = wrap(params->emitter_x +
              (rnd(&q->rng) - 0.5f) * params->scatter / 100.0f);
  q->y = wrap(params->emitter_y +
              (rnd(&q->rng) - 0.5f) * params->scatter / 100.0f);

  angle = (params->direction + (rnd(&q->rng) - 0.5f) * params->spread) *
          TWO_PI / 360.0f;
  speed = params->speed / 1000.0f *
          (1.0f + SPEED_VARY * (2.0f * rnd(&q->rng) - 1.0f));
  q->vx = cosf(angle) * speed;
  q->vy = sinf(angle) * speed;

  q->radius = params->size / 200.0f * (0.25f + 0.75f * rnd(&q->rng));
}

/* Change a particle's velocity for its next move */
static void particle_steer(const particles_t *p, particle_t *q)
{
  const particles_params_t *params;
  float                     dx, dy;
  float                     f;
  float                     keep;

  params = &p->params;

  q->vx += (rnd(&q->rng) - 0.5f) * params->wander / 2550.0f;
  q->vy += (rnd(&q->rng) - 0.5f) * params->wander / 2550.0f;

  /* the shorter way round to the attractor */
  dx  = params->attractor_x - q->x;
  dy  = params->attractor_y - q->y;
  dx -= floorf(dx + 0.5f);
  dy -= floorf(dy + 0.5f);
  f   = 1.0f - sqrtf(dx * dx + dy * dy) / PULL_RADIUS;
  if (f > 0.0f)
  {
    f     *= f * params->pull / 1000.0f;
    q->vx += dx * f;
    q->vy += dy * f;
  }

  keep   = 1.0f - params->damping / 100.0f;
  q->vx *= keep;
  q->vy *= keep;
}

/* Add a sprite to the glow. x, y and radius are in pixels. */
static void draw_sprite(particles_t *p,
                        float        x,
                        float        y,
                        float        radius,
                        float        level)
{
  int       x0, y0, x1, y1;
  float     scale;
  int       ix, iy;
  float     dx, dy;
  uint16_t *row;
  float     d;
  int       add;
  uint16_t *px;

  /* pixels whose centres are inside */
  x0    = (int) ceilf(x - radius - 0.5f);
  y0    = (int) ceilf(y - radius - 0.5f);
  x1    = (int) floorf(x + radius - 0.5f);
  y1    = (int) floorf(y + radius - 0.5f);
  scale = PROFILE / (radius * radius);

  for (iy = y0; iy <= y1; iy++)
  {
    dy  = iy + 0.5f - y;
    row = p->glow + (size_t) ((iy + p->side) % p->side) * p->side;
    for (ix = x0; ix <= x1; ix++)
    {
      dx = ix + 0.5f - x;
      d  = (dx * dx + dy * dy) * scale;
      if (d >= PROFILE)
        continue;

      add = (int) (p->profile[(int) d] * level);
      px  = &row[(ix + p->side) % p->side];
      *px = (uint16_t) MIN(*px + add, FULL);
    }
  }
}

/* Draw a particle that is about to move, smeared along the move */
static void draw_particle(particles_t *p, const particle_t *q, int age)
{
  float radius;
  float level;
  float step;
  int   n;
  int   i;
  float t;

  radius = MAX(q->radius * p->side, 1.0f);
  level  = FULL * p->params.brightness / 100.0f * (q->life - age) / q->life;

  /* copies half a radius apart look continuous */
  step = sqrtf(q->vx * q->vx + q->vy * q->vy) * p->side;
  n    = (int) MIN(1.0f + step / (radius * 0.5f), (float) MAX_BLUR);

  for (i = 0; i < n; i++)
  {
    t = (float) i / n;
    draw_sprite(p, wrap(q->x + q->vx * t) * p->side,
                wrap(q->y + q->vy * t) * p->side, radius, level / n);
  }
}

void particles_step(particles_t   *particles,
                    unsigned char *pixels,
                    int            rowbytes)
{
  const particles_params_t *params;
  size_t                    npixels;
  uint32_t                  keep;
  size_t                    j;
  int                       i;
  particle_t               *q;
  int                       age;
  const uint16_t           *glow;
  int                       x, y;

  params = &particles->params;

  npixels = (size_t) particles->side * particles->side;
  keep    = (uint32_t) params->trail * 65536 / 100;
  for (j = 0; j < npixels; j++)
    particles->glow[j] = (uint16_t) ((particles->glow[j] * keep) >> 16);

  for (i = 0; i < params->count; i++)
  {
    q   = &particles->all[i];
    age = particles->frame - i * params->frames / params->count;
    if (age < 0)
      age += params->frames;

    if (age == 0)
      particle_birth(particles, q, i);
    if (age >= q->life)
      q->life = 0;
    if (q->life == 0)
      continue;

    draw_particle(particles, q, age);
    q->x = wrap(q->x + q->vx);
    q->y = wrap(q->y + q->vy);
    particle_steer(particles, q);
  }

  particles->frame = (particles->frame + 1) % params->frames;

  if (pixels == NULL)
    return;

  glow = particles->glow;
  for (y = 0; y < particles->side; y++)
  {
    for (x = 0; x < particles->side; x++)
      pixels[x] = (unsigned char) (*glow++ >> 8);
    pixels += rowbytes;
  }
}

void particles_settle(particles_t *particles)
{
  size_t bytes;
  int    n;
  float  left;

  bytes = (size_t) particles->side * particles->side;
  memset(particles->glow, 0, bytes * sizeof(*particles->glow));
  memset(particles->all, 0, sizeof(particles->all));
  particles->frame = 0;

  /* a loop gives birth to every particle. Then the trails need whole loops
   * until nothing is left of the empty start */
  for (n = 0; n < particles->params.frames; n++)
    particles_step(particles, NULL, 0);

  left = FULL;
  while (left >= 1.0f)
    for (n = 0; n < particles->params.frames; n++)
    {
      particles_step(particles, NULL, 0);
      left *= particles->params.trail / 100.0f;
    }
}

/* vim: set ts=8 sts=2 sw=2 et: */
