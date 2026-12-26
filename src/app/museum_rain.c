/// museum_rain — drops that fall where the sky is open, and are heard to land
#include "museum_rain.h"
#include "museum_sound.h"
#include "physics.h"

#include <math.h>
#include <string.h>

/// State

#define SKY 13.0f     /* higher than any roof */
#define AROUND 11.0f  /* metres; beyond, a drop is thinner than a hair */
#define EARS 6        /* places that landings are heard from */

static struct {
  float rate, wanted;
  float due, due_over;
  uint32_t random;
  struct { float at[3], quiet; } ears[EARS];
  float listener[3];
} rain = {.random = 11u};

static float random01(void) {
  rain.random = rain.random * 1664525u + 1013904223u;
  return (float)(rain.random >> 8) / 16777216.0f;
}

void obs_museum_rain_set(float rate) { rain.wanted = fminf(fmaxf(rate, 0.0f), 150.0f); }
float obs_museum_rain_wanted(void) { return rain.wanted; }
float obs_museum_rain_now(void) { return rain.rate; }

void obs_museum_rain_clear(void) {
  for (int i = 0; i < EARS; ++i)
    obs_museum_sound_rain(i, NULL, NULL);
  memset(&rain, 0, sizeof(rain));
  rain.random = 11u;
}

/// Falling

static void let_go(float x, float z) {
  /* Heavier rain has larger drops, not only more of them. */
  const float most = 0.0009f + 0.00022f * powf(rain.rate, 0.42f), u = random01();
  const float r = 0.0005f + most * u * u, v = sqrtf(9.81f * r / 2.0e-4f);
  const float way[3] = {0.4f, -v, 0.15f}, down[3] = {0.0f, -1.0f, 0.0f};
  float far = 0.0f, hit[3];
  if (!physics_raycast((float[]){x, SKY, z}, down, SKY + 4.0f, &far, hit))
    return;
  ObsSurface on = OBS_SURFACE_STONE;
  (void)physics_raycast_surface((float[]){x, hit[1] + 0.05f, z}, down, 0.2f, &on);
  /* It is seen for its last metres only. */
  const float high = 2.6f + 3.0f * random01(), t = high / v;
  obs_spray_rain((float[]){x - way[0] * t, hit[1] + high, z - way[2] * t}, way, r, hit[1], (int)on);
}

void obs_museum_rain_update(const float around[3], const float over[4], float dt) {
  rain.rate += (rain.wanted - rain.rate) * (1.0f - expf(-0.9f * dt));
  if (rain.rate < 0.05f && rain.wanted <= 0.0f)
    rain.rate = 0.0f;
  memcpy(rain.listener, around, sizeof(rain.listener));
  for (int i = 0; i < EARS; ++i) {
    rain.ears[i].quiet += dt;
    if (rain.ears[i].quiet > 3.0f)
      obs_museum_sound_rain(i, NULL, NULL);
  }
  if (rain.rate <= 0.0f)
    return;
  const float many = powf(rain.rate / 9.0f, 0.62f);
  /* Denser close by, where single drops can be told apart. */
  for (rain.due += dt * 420.0f * many; rain.due >= 1.0f; rain.due -= 1.0f) {
    const float a = 6.2831853f * random01(), out = AROUND * powf(random01(), 0.7f);
    let_go(around[0] + cosf(a) * out, around[2] + sinf(a) * out);
  }
  if (!over)
    return;
  const float area = (over[2] - over[0]) * (over[3] - over[1]);
  for (rain.due_over += dt * 4.0f * area * many; rain.due_over >= 1.0f; rain.due_over -= 1.0f)
    let_go(over[0] + random01() * (over[2] - over[0]), over[1] + random01() * (over[3] - over[1]));
}

/// Landing

/* The nearest of a few places, which goes to meet what it is given; so they
 * settle where drops land, on the pool, the roof and the steps alike. */
static int ear_for(const float at[3]) {
  int best = 0;
  float least = INFINITY;
  for (int i = 0; i < EARS; ++i) {
    const float d[3] = {at[0] - rain.ears[i].at[0], at[1] - rain.ears[i].at[1],
                        at[2] - rain.ears[i].at[2]};
    /* One that has nothing to do is free to go anywhere. */
    const float far = rain.ears[i].quiet > 0.6f ? 4.0f : d[0] * d[0] + 3.0f * d[1] * d[1] + d[2] * d[2];
    if (far < least)
      least = far, best = i;
  }
  const float step = rain.ears[best].quiet > 0.6f ? 1.0f : 0.02f;
  for (int a = 0; a < 3; ++a)
    rain.ears[best].at[a] += (at[a] - rain.ears[best].at[a]) * step;
  rain.ears[best].quiet = 0.0f;
  return best;
}

void obs_museum_rain_landed(const ObsDrop *drop, int on) {
  const float v = -drop->speed[1], mm = drop->size * 1000.0f;
  const float d[3] = {drop->at[0] - rain.listener[0], drop->at[1] - rain.listener[1],
                      drop->at[2] - rain.listener[2]};
  const float far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  if (v > 2.0f && far < 24.0f) {
    const int ear = ear_for(drop->at);
    const ObsRainDrop heard = {.radius = drop->size, .speed = v,
                               .gain = 1.0f / (1.0f + 0.10f * far),
                               .on = on < 0 ? OBS_SURFACE_WATER : (ObsSurface)on};
    obs_museum_sound_rain(ear, &heard, rain.ears[ear].at);
  }
  /* On hard ground it bursts into a little crown. */
  if (on >= 0 && on != OBS_SURFACE_GRASS && on != OBS_SURFACE_CARPET && mm > 0.7f && far < 7.0f)
    for (int k = 0; k < 3; ++k) {
      const float a = 6.2831853f * random01(), out = 0.35f + 0.5f * random01();
      obs_spray_rain((float[]){drop->at[0], drop->at[1] + 0.004f, drop->at[2]},
                     (float[]){cosf(a) * out, 0.5f + 0.6f * random01(), sinf(a) * out},
                     0.00045f, drop->at[1] - 0.001f, on);
    }
}
