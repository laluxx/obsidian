/// fluid — what a ball weighs against a liquid decides whether it swims
#include "fluid.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static ObsFluidTank liquid(float density, float viscosity) {
  return (ObsFluidTank){.density = density, .viscosity = viscosity, .gravity = {0, -9.81f, 0}, .fill = 0.4f};
}
/* As the GPU would report it: how much of the ball is below a still surface. */
static float sunk(const ObsFluidBall *b, float r, float surface) {
  return obs_fluid_ball_sunk(r, surface - b->at[1]);
}
static ObsFluidBall fall(const ObsFluidTank *t, float density, float seconds, float *fastest) {
  const float r = 0.08f, still[3] = {0};
  ObsFluidBall b = {.at = {0.9f, 0.6f, 0.24f}};
  *fastest = 0;
  for (float at = 0; at < seconds; at += 1.0f / 120.0f) {
    obs_fluid_ball_step(&b, r, density, t, sunk(&b, r, 0.45f), still, 1.0f / 120.0f);
    assert(isfinite(b.at[0] + b.at[1] + b.at[2]));
    if (sunk(&b, r, 0.45f) > 0.99f)
      *fastest = fmaxf(*fastest, -b.speed[1]);
  }
  return b;
}

int main(void) {
  float in_water, in_honey, unused;
  const ObsFluidTank water = liquid(998, 1e-6f), honey = liquid(1420, 0.03f), mercury = liquid(13534, 1e-7f);
  const float bottom = OBS_FLUID_CELL + 0.08f;
  assert(fabsf(fall(&water, 7850, 3, &in_water).at[1] - bottom) < 0.01f);
  assert(fabsf(fall(&honey, 7850, 6, &in_honey).at[1] - bottom) < 0.01f);
  assert(in_honey < 0.8f * in_water && in_honey > 0.1f);

  /* Steel swims in mercury, just as deep as Archimedes says; cork on water. */
  const ObsFluidBall swims = fall(&mercury, 7850, 30, &unused), cork = fall(&water, 240, 30, &unused);
  assert(obs_fluid_ball_sunk(1, 0) == 0.5f && obs_fluid_ball_sunk(1, 2) == 1 && obs_fluid_ball_sunk(1, -2) == 0);
  const ObsFluidBall soon = fall(&mercury, 7850, 4, &unused);
  assert(fabsf(soon.speed[1]) < 0.05f && fabsf(soon.at[1] - swims.at[1]) < 0.01f); /* it stops bobbing */
  assert(fabsf(sunk(&swims, 0.08f, 0.45f) - 7850.0f / 13534.0f) < 0.03f);
  assert(fabsf(sunk(&cork, 0.08f, 0.45f) - 240.0f / 998.0f) < 0.03f);

  /* It is carried along, stays in its box, and rests where there is no weight. */
  ObsFluidTank loose = water;
  loose.gravity[1] = 0;
  ObsFluidBall b = {.at = {0.9f, 0.5f, 0.24f}};
  for (int i = 0; i < 1200; ++i)
    obs_fluid_ball_step(&b, 0.08f, 1000, &loose, 1, (float[]){1, 0, 0}, 1.0f / 120.0f);
  assert(b.at[0] <= OBS_FLUID_SIZE[0] - OBS_FLUID_CELL - 0.08f + 1e-4f && b.at[0] > 1.2f);

  /* Only so many tanks; resetting takes the ball away. */
  for (int i = 0; i < OBS_FLUID_TANKS; ++i)
    assert(obs_fluid_open(&water) == i);
  assert(obs_fluid_open(&water) == -1 && !obs_fluid_tank(OBS_FLUID_TANKS) && !obs_fluid_tank(-1));
  obs_fluid_drop(1, 0.08f, 7850);
  float at[3], entered;
  assert(obs_fluid_ball(1, at, &entered) && !obs_fluid_ball(0, at, &entered));
  obs_fluid_reset(1);
  assert(!obs_fluid_ball(1, at, &entered));
  obs_fluid_close();
  assert(!obs_fluid_tank(0) && !obs_fluid_tank_near((float[]){0, 0, 0}) && !obs_fluid_visible());
  puts("ok: steel sinks in water and swims in mercury");
}
