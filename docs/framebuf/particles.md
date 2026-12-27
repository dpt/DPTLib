# [DPTLib](https://github.com/dpt/DPTLib) > framebuf > particles

`particles` draws an emitter's glowing particles as an animation, a frame at a
time. The animation loops: its last frame leads back to its first. It also
tiles: what leaves by one edge comes in by the opposite one.

## API

```C
result_t particles_create(const alloc_t            *alloc,
                          int                       side,
                          const particles_params_t *params,
                          particles_t             **particles);

void particles_destroy(particles_t *doomed);

result_t particles_set_params(particles_t              *particles,
                              const particles_params_t *params);

void particles_settle(particles_t *particles);

void particles_step(particles_t   *particles,
                    unsigned char *pixels,
                    int            rowbytes);
```

A frame is square, up to 1024 pixels a side, and holds one brightness per
pixel. Give it a palette of 256 colours, dark first, to turn it into fire,
sparks or smoke. Distances in `particles_params_t` are fractions of the side,
so an animation looks the same at every size.

To make a loop, call `particles_settle` and then `particles_step` once for each
of `params.frames` frames. `bitmap_anim_save_gif` in `framebuf/bitmap-anim.h`
can save the result.

For a live view, call only `particles_step`. `particles_set_params` changes the
settings without a break.

## How it works

1. **Birth.** The births are spread evenly over the loop. Each particle is born
   on the same frame of every loop and lives no longer than the loop. Its
   random numbers start again at birth from the seed and its own number, so it
   takes exactly the same path each time. This is what closes the loop.
2. **Movement.** Each frame, wander adds a random change to the velocity, the
   attractor pulls on particles near to it and damping slows them down.
   Positions wrap at the edges, and the attractor pulls by the shorter way
   round.
3. **Drawing.** A particle is a round spot, bright in the middle, that fades
   as it ages. Copies of it along its move blur a fast one. The spots add up in
   a 16-bit buffer, which stops at full brightness.
4. **Trails.** Before the particles are drawn, the buffer fades to `trail`
   percent of its brightness. Trails outlast one loop, so `particles_settle`
   runs whole loops until the oldest trail has gone.
