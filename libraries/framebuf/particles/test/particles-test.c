/* framebuf/particles/test/particles-test.c */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/result.h"
#include "base/utils.h"
#include "framebuf/particles.h"

#include "test/all-tests.h"

#define SIDE    (48)
#define STRIDE  (SIDE + 5)
#define PADDING (0xA5)
#define FRAMES  (20)

#define FAIL(...) do { printf("particles: " __VA_ARGS__); printf("\n"); \
                       return result_TEST_FAILED; } while (0)

static unsigned char loop[FRAMES][STRIDE * SIDE];

static const particles_params_t usual =
{
  FRAMES, 30, 100, 40, 270, 90, 30, 10, 25, 60, 80, 10, 50,
  0.5f, 0.9f, 0.2f, 0.2f, 7
};

/* fill loop with frames, and one more in last */
static result_t record(const particles_params_t *params, unsigned char *last)
{
  result_t     rc;
  particles_t *p;
  int          i;

  rc = particles_create(NULL, SIDE, params, &p);
  if (rc != result_OK)
    return rc;

  memset(loop, PADDING, sizeof(loop));
  particles_settle(p);
  for (i = 0; i < params->frames; i++)
    particles_step(p, loop[i], STRIDE);
  if (last != NULL)
    particles_step(p, last, STRIDE);

  particles_destroy(p);

  return result_OK;
}

/* the most that any pixel differs by */
static int difference(const unsigned char *a, const unsigned char *b)
{
  int most;
  int x, y;

  most = 0;
  for (y = 0; y < SIDE; y++)
    for (x = 0; x < SIDE; x++)
      most = MAX(most, abs(a[y * STRIDE + x] - b[y * STRIDE + x]));

  return most;
}

static result_t test_bad(void)
{
  particles_params_t params;
  particles_t       *p;

  if (particles_create(NULL, 0, &usual, &p) != result_BAD_ARG ||
      particles_create(NULL, particles_MAX_SIDE + 1, &usual, &p) !=
      result_BAD_ARG)
    FAIL("a bad side was accepted");

  params       = usual;
  params.count = particles_MAX_COUNT + 1;
  if (particles_create(NULL, SIDE, &params, &p) != result_BAD_ARG)
    FAIL("too many particles were accepted");

  params           = usual;
  params.emitter_x = -0.1f;
  if (particles_create(NULL, SIDE, &params, &p) != result_BAD_ARG)
    FAIL("an emitter outside was accepted");

  return result_OK;
}

/* the frame after the last is the first again, with and without trails, and
 * the frames in between move */
static result_t test_loop(void)
{
  static const int trails[] = { 0, 80, 95 };

  static unsigned char last[STRIDE * SIDE];

  int                  i;
  particles_params_t   params;
  result_t             rc;
  int                  y;

  for (i = 0; i < NELEMS(trails); i++)
  {
    params       = usual;
    params.trail = trails[i];
    rc           = record(&params, last);
    if (rc != result_OK)
      return rc;

    if (difference(loop[0], last) > 1)
      FAIL("trail %d: the loop does not close", trails[i]);
    if (difference(loop[0], loop[FRAMES / 2]) < 20)
      FAIL("trail %d: nothing moves", trails[i]);
  }

  for (y = 0; y < SIDE; y++)
    if (loop[0][y * STRIDE + SIDE] != PADDING)
      FAIL("drew outside row %d", y);

  return result_OK;
}

/* a still particle on the corner shows alike in all four corners */
static result_t test_wrap(void)
{
  particles_params_t   params;
  result_t             rc;
  const unsigned char *a;

  params           = usual;
  params.count     = 1;
  params.speed     = 0;
  params.scatter   = 0;
  params.wander    = 0;
  params.pull      = 0;
  params.size      = 50;
  params.emitter_x = 0.0f;
  params.emitter_y = 1.0f;
  rc = record(&params, NULL);
  if (rc != result_OK)
    return rc;

  a = loop[0];
  if (a[0] == 0 || a[0] != a[SIDE - 1] || a[0] != a[STRIDE * (SIDE - 1)] ||
      a[0] != a[STRIDE * (SIDE - 1) + SIDE - 1])
    FAIL("a particle does not wrap");
  if (a[STRIDE * (SIDE / 2) + SIDE / 2] != 0)
    FAIL("a particle at the corner reaches the middle");

  return result_OK;
}

/* a pull towards one side moves the light there, and a push away from it */
static result_t test_pull(void)
{
  static const int pulls[] = { -100, 100 };

  particles_params_t params;
  int                i;
  result_t           rc;
  long               balance[2];
  int                f;
  int                x, y;

  params             = usual;
  params.count       = 60;
  params.speed       = 0;
  params.wander      = 0;
  params.emitter_y   = 0.5f;
  params.attractor_x = 0.75f;
  params.attractor_y = 0.5f;

  for (i = 0; i < 2; i++)
  {
    params.pull = pulls[i];
    rc          = record(&params, NULL);
    if (rc != result_OK)
      return rc;

    balance[i] = 0;
    for (f = 0; f < FRAMES; f++)
      for (y = 0; y < SIDE; y++)
        for (x = 0; x < SIDE; x++)
          balance[i] += (x < SIDE / 2) ? -loop[f][y * STRIDE + x]
                                       : loop[f][y * STRIDE + x];
  }

  if (balance[0] >= balance[1])
    FAIL("the attractor does not pull: %ld, %ld", balance[0], balance[1]);

  return result_OK;
}

/* changes while running are safe, and settling makes a loop of the result */
static result_t test_change(void)
{
  static unsigned char frame[STRIDE * SIDE];

  result_t             rc;
  particles_t         *p;
  particles_params_t   params;
  int                  i;

  rc = record(&usual, NULL);
  if (rc != result_OK)
    return rc;

  params        = usual;
  params.frames = 100;
  params.count  = 200;
  rc = particles_create(NULL, SIDE, &params, &p);
  if (rc != result_OK)
    return rc;

  for (i = 0; i < 77; i++)
    particles_step(p, NULL, 0);

  params.life = 0;
  if (particles_set_params(p, &params) != result_BAD_ARG)
    FAIL("a bad parameter was accepted");

  rc = particles_set_params(p, &usual);
  if (rc != result_OK)
    return rc;

  for (i = 0; i < 77; i++)
    particles_step(p, frame, STRIDE);
  particles_settle(p);
  particles_step(p, frame, STRIDE);
  particles_destroy(p);

  if (difference(frame, loop[0]) != 0)
    FAIL("a settled animation remembers its past");

  return result_OK;
}

result_t particles_test(const char *resources)
{
  static result_t (*const tests[])(void) =
  {
    test_bad, test_loop, test_wrap, test_pull, test_change
  };

  result_t rc;
  int      i;

  NOT_USED(resources);

  rc = result_OK;
  for (i = 0; rc == result_OK && i < NELEMS(tests); i++)
    rc = tests[i]();

  return rc == result_OK ? result_TEST_PASSED : rc;
}
