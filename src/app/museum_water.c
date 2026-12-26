/// museum_water — the museum's pools and falls, and whoever wades in them
#include "museum_water.h"
#include "buoyancy.h"
#include "camera.h"
#include "context.h"
#include "museum_build.h"
#include "museum_hall.h"
#include "museum_rain.h"
#include "museum_sound.h"
#include "physics.h"
#include "scene.h"
#include "shatter.h"
#include "spray.h"
#include "vulkan_setup.h"
#include "water.h"

#include <math.h>
#include <string.h>

/// State

#define FALLS OBS_WATER_FALLS
#define SLOT_WADE (OBS_WATER_FALLS + 1) /* of the flows; the falls come first */
#define SLOT_LAP (OBS_WATER_FALLS + 2)
#define STONES 3

static struct {
  ObsPool *pools[OBS_WATER_POOLS];
  int drawn[OBS_WATER_POOLS], count;
  int court;
  ObsWaterFall falls[FALLS];
  bool windy, wet;
  float turning; /* seconds until the wind has settled */
  uint32_t random;
  float feet[3], wading, step_quiet, under;
  bool met;
  size_t stones[STONES];
  int next_stone;
} water = {.random = 7u};

static float random01(void) {
  water.random = water.random * 1664525u + 1013904223u;
  return (float)(water.random >> 8) / 16777216.0f;
}

/* A number that is right on average, however short the frame. */
static int about(float many) { return (int)(many + random01()); }

static float ramp(float a, float b, float x) {
  const float t = fminf(fmaxf((x - a) / (b - a), 0.0f), 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

/// Building

static uint32_t cells_for(float metres) {
  uint32_t n = 32;
  while (n < 256 && metres / (float)n > 0.09f)
    n *= 2;
  return n;
}

ObsPool *obs_museum_water_basin(const ObsMuseumBasin *b) {
  if (water.count == OBS_WATER_POOLS)
    return NULL;
  ObsPool *pool = obs_pool_open(&(ObsPoolDesc){
      .min = {b->min[0], b->min[1]}, .max = {b->max[0], b->max[1]}, .level = b->level,
      .depth = b->depth, .columns = cells_for(b->max[0] - b->min[0]),
      .rows = cells_for(b->max[1] - b->min[1])});
  ObsWaterLook look = OBS_WATER_CLEAR;
  look.ripples = b->ripples;
  look.murk += b->murk;
  if (b->look[0] > 0)
    memcpy(look.absorb, b->look, sizeof(look.absorb));
  const int drawn = pool ? obs_water_add_pool(pool, &look) : -1;
  if (drawn < 0) {
    obs_pool_close(pool);
    return NULL;
  }
  water.drawn[water.count] = drawn;
  water.pools[water.count++] = pool;
  return pool;
}

void obs_museum_water_fall(int slot, const ObsWaterFall *fall) {
  if (slot < 0 || slot >= FALLS)
    return;
  water.falls[slot] = fall ? *fall : (ObsWaterFall){0};
  obs_water_set_fall(slot, fall);
}

void obs_museum_water_build(void) {
  water.court = water.count;
  (void)obs_museum_water_basin(&(ObsMuseumBasin){.min = {-21.0f, -9.0f},
                                                 .max = {-10.0f, -3.7f},
                                                 .level = OBS_HALL_WATER,
                                                 .depth = OBS_HALL_WATER - OBS_HALL_BED,
                                                 .ripples = 0.34f});
  obs_water_set_room(water.drawn[water.court], (float[]){-21.05f, -30.0f, 40.0f, 30.0f});
  /* Cobbles to throw in; they wait out of sight. */
  for (int i = 0; i < STONES; ++i) {
    static float line[11][2];
    const float r = 0.09f + 0.04f * (float)i;
    for (int k = 0; k < 11; ++k) {
      const float a = GLM_PIf * ((float)k / 10.0f - 0.5f);
      line[k][0] = k % 10 ? r * cosf(a) : 0.0f;
      line[k][1] = 0.7f * r * sinf(a);
    }
    water.stones[i] = obs_build_lathe(line, 11, 20);
    if (water.stones[i] == SIZE_MAX)
      continue;
    Mesh *m = &scene->meshes.items[water.stones[i]];
    glm_vec3_copy((vec3){0.24f, 0.23f, 0.215f}, m->baseColorFactor);
    m->roughnessFactor = 0.7f;
    m->visible = false;
  }
}

void obs_museum_water_clear(void) {
  for (int i = 0; i < water.count; ++i) {
    obs_water_remove_pool(water.drawn[i]);
    obs_pool_close(water.pools[i]);
  }
  for (int i = 0; i < FALLS; ++i)
    obs_museum_water_fall(i, NULL);
  obs_water_set_sea(NULL);
  obs_museum_rain_clear();
  obs_spray_clear();
  obs_buoyancy_reset();
  memset(&water, 0, sizeof(water));
  water.random = 7u;
}

/// Buttons

static void drop_stone(void) {
  const int i = water.next_stone;
  water.next_stone = (i + 1) % STONES;
  if (water.stones[i] >= scene->meshes.count)
    return;
  Mesh *m = &scene->meshes.items[water.stones[i]];
  const float r = 0.09f + 0.04f * (float)i;
  float corner[8][3];
  for (int c = 0; c < 8; ++c)
    for (int a = 0; a < 3; ++a)
      corner[c][a] = (c >> a & 1 ? 0.62f : -0.62f) * r * (a == 1 ? 0.7f : 1.0f);
  m->visible = true;
  m->mass = 2600.0f * 4.18879f * r * r * r * 0.7f;
  m->friction = 0.7f;
  m->restitution = 0.05f;
  glm_translate_make(m->model, (vec3){-12.6f - 0.5f * random01(), 2.4f, -6.2f + 0.6f * random01()});
  glm_mat4_copy(m->model, m->local_transform);
  void *hull = physics_hull_create((const float(*)[3])corner, 8);
  (void)physics_mesh_set_hull(m, hull, OBS_SURFACE_STONE);
  physics_hull_free(hull);
  (void)physics_mesh_set_velocity(m, true, (float[]){2.0f, 1.0f, -3.0f});
  markMeshDirty(&context, (uint32_t)water.stones[i]);
}

void obs_museum_water_press(int what) {
  switch (what) {
  case 0: drop_stone(); break;
  case 1: obs_museum_rain_set(obs_museum_water_lit(1) ? 0.0f : 9.0f); break;
  case 2: obs_museum_rain_set(obs_museum_water_lit(2) ? 0.0f : 60.0f); break;
  default: water.windy = !water.windy; water.turning = 4.0f; break;
  }
}
bool obs_museum_water_lit(int what) {
  const float rate = obs_museum_rain_wanted();
  return what == 1   ? rate > 0 && rate < 20
         : what == 2 ? rate > 20
                     : what == 3 && water.windy;
}

/// Wading

static ObsPool *pool_at(const float p[3], int *which) {
  for (int i = 0; i < water.count; ++i) {
    const ObsPoolDesc *d = obs_pool_desc(water.pools[i]);
    if (obs_pool_over(water.pools[i], p[0], p[2]) && p[1] < d->level + 0.25f &&
        p[1] > d->level - d->depth - 0.5f) {
      *which = i;
      return water.pools[i];
    }
  }
  return NULL;
}

/* Legs part the water, drag some along, and slosh as they go. */
static void wade(const ObsCharacterView *v, float dt) {
  int which = 0;
  ObsPool *pool = pool_at(v->feet, &which);
  const float surface = pool ? obs_pool_height(pool, v->feet[0], v->feet[2])
                             : obs_water_sea_height(v->feet[0], v->feet[2]);
  const float deep = surface - v->feet[1];
  const float move[2] = {v->feet[0] - water.feet[0], v->feet[2] - water.feet[2]};
  const float fall = (v->feet[1] - water.feet[1]) / dt;
  const float speed = fminf(hypotf(move[0], move[1]) / dt, 8.0f);
  const float before = water.wading;
  water.wading = deep > 0.0f ? fminf(deep / 1.6f, 1.0f) : 0.0f;
  water.step_quiet = fmaxf(water.step_quiet - dt, 0.0f);
  const float at[3] = {v->feet[0], surface, v->feet[2]};
  if (water.met && deep > 0.02f) {
    const float legs = fminf(deep / 0.5f, 1.0f);
    if (pool && speed > 0.05f && speed < 7.9f) {
      const float ahead = 0.16f / fmaxf(hypotf(move[0], move[1]), 1e-4f);
      const float stride = 0.6f + 0.4f * sinf(5.0f * speed * (float)glfwGetTime());
      const float shove = 0.55f * speed * legs * stride * dt * 12.0f;
      obs_pool_strike(pool, v->feet[0] + move[0] * ahead, v->feet[2] + move[1] * ahead, 0.15f, shove);
      obs_pool_strike(pool, v->feet[0] - move[0] * ahead, v->feet[2] - move[1] * ahead, 0.17f, -shove);
      obs_pool_foam(pool, v->feet[0], v->feet[2], 0.16f, fmaxf(speed - 1.9f, 0) * 0.7f * dt);
    }
    /* Coming down into it is a plunge, as much as one's legs are. */
    if (before <= 0.0f && fall < -0.6f && water.step_quiet <= 0.0f) {
      if (pool) {
        obs_pool_strike(pool, at[0], at[2], 0.22f, fmaxf(fall, -5.0f) * 0.45f);
        obs_pool_aerate(pool, at[0], at[2], 0.30f, 1.3f * ramp(1.6f, 6.0f, -fall));
      }
      obs_spray_crown(at, 0.16f, fminf(-fall, 7.0f));
      obs_museum_sound_plunge(0.13f, 950.0f, fminf(-fall, 7.0f), at);
      water.step_quiet = 0.25f;
    }
    /* Shins throw it forward. */
    for (int k = about(34.0f * fmaxf(speed - 1.2f, 0.0f) * legs * dt); k > 0 && deep < 1.2f; --k)
      obs_spray_drop((float[]){at[0] + 0.3f * (random01() - 0.5f), surface + 0.02f, at[2] + 0.3f * (random01() - 0.5f)},
                     (float[]){move[0] * (0.7f + 0.8f * random01()) + 0.9f * (random01() - 0.5f), 0.6f + 1.5f * random01(),
                               move[1] * (0.7f + 0.8f * random01()) + 0.9f * (random01() - 0.5f)},
                     0.0010f + 0.0030f * random01() * random01());
    const ObsFlow swash = {.bubbles = 420.0f * speed * legs, .largest = 0.004f + 0.0022f * speed,
                           .spray = fminf(0.05f + 0.05f * speed, 0.35f),
                           .rush = fminf(0.06f * speed, 0.4f),
                           .level = fminf(0.42f * speed * legs, 1.0f)};
    obs_museum_sound_flow(SLOT_WADE, speed > 0.2f ? &swash : NULL, at, 0.2f);
  } else {
    obs_museum_sound_flow(SLOT_WADE, NULL, at, 0.2f);
  }
  memcpy(water.feet, v->feet, sizeof(water.feet));
  water.met = true;
  const float eyes = obs_water_depth_at(v->eye, NULL);
  water.under += ((eyes > 0.0f ? 1.0f : 0.0f) - water.under) * (1.0f - expf(-18.0f * dt));
  obs_museum_sound_immersed(water.under);
}

float obs_museum_water_wading(void) { return water.wading; }

/// Time

static bool near(const float at[3]) {
  return hypotf(at[0] - camera.position[0], at[2] - camera.position[2]) < 60.0f;
}

/// In the air

static float surface_under(const float at[3]) {
  for (int i = 0; i < water.count; ++i)
    if (obs_pool_over(water.pools[i], at[0], at[2])) {
      const ObsPoolDesc *d = obs_pool_desc(water.pools[i]);
      return at[1] > d->level - 1.0f ? obs_pool_height(water.pools[i], at[0], at[2]) : -INFINITY;
    }
  return obs_water_sea_height(at[0], at[2]);
}

/* Every drop leaves a ring of its own. */
static void landed(const ObsDrop *drop, int on) {
  if (on >= 0) {
    obs_museum_rain_landed(drop, on);
    return;
  }
  for (int i = 0; i < water.count; ++i)
    if (obs_pool_over(water.pools[i], drop->at[0], drop->at[2])) {
      const float r = drop->size * 1000.0f, v = -drop->speed[1];
      obs_pool_push(water.pools[i], drop->at[0], drop->at[2], 0.03f,
                    -fminf(0.022f * r * sqrtf(v), 0.16f));
      if (v > 6.0f) /* and a hard one throws up a small one */
        obs_spray_drop(drop->at, (float[]){random01() - 0.5f, 0.9f + random01(), random01() - 0.5f},
                       0.0009f);
      if (water.wet)
        obs_museum_rain_landed(drop, -1);
      return;
    }
}

static void foot_of_fall(const ObsWaterFall *l, const float at[3], const float across[2], float height,
                         float dt) {
  if (hypotf(at[0] - camera.position[0], at[2] - camera.position[2]) > 25.0f)
    return;
  const float v = sqrtf(19.62f * height), heavy = fminf(l->litres / 14.0f, 2.0f);
  for (int k = about(210.0f * heavy * dt * fminf(v / 5.0f, 1.5f)); k > 0; --k) {
    const float along = (random01() - 0.5f) * l->width, u = random01();
    const float up = v * (0.10f + 0.30f * u * u), a = 6.2831853f * random01(), out = v * 0.16f * random01();
    obs_spray_drop((float[]){at[0] + across[0] * along, l->floor + 0.02f, at[2] + across[1] * along},
                   (float[]){cosf(a) * out + 0.12f * l->way[0], up, sinf(a) * out + 0.12f * l->way[1]},
                   0.0007f + 0.0024f * random01() * random01());
  }
  for (int k = about(16.0f * heavy * dt * fminf(v / 5.0f, 1.5f)); k > 0; --k) {
    const float along = (random01() - 0.5f) * l->width;
    obs_spray_mist((float[]){at[0] + across[0] * along, l->floor + 0.06f, at[2] + across[1] * along},
                   (float[]){0.5f * (random01() - 0.5f) + 0.25f * l->way[0], 0.35f + 0.5f * random01(),
                             0.5f * (random01() - 0.5f) + 0.25f * l->way[1]},
                   0.10f + 0.10f * random01());
  }
  /* Threads let go of drops on the way down. */
  for (int k = about(60.0f * heavy * dt); k > 0; --k) {
    const float along = (random01() - 0.5f) * l->width, t = sqrtf(2.0f * height * random01() / 9.81f);
    obs_spray_drop((float[]){l->from[0] + l->way[0] * t + across[0] * along, l->from[1] - 4.905f * t * t,
                             l->from[2] + l->way[1] * t + across[1] * along},
                   (float[]){l->way[0] * (0.8f + 0.5f * random01()) + 0.2f * (random01() - 0.5f), -9.81f * t,
                             l->way[1] * (0.8f + 0.5f * random01()) + 0.2f * (random01() - 0.5f)},
                   0.0010f + 0.0016f * random01());
  }
}

/* Where a wave falls over near the visitor, it is torn. */
static void breakers(float dt) {
  if (!obs_water_sea())
    return;
  for (int k = about(5200.0f * dt); k > 0; --k) {
    const float a = 6.2831853f * random01(), r = 2.0f + 26.0f * random01();
    const float x = camera.position[0] + cosf(a) * r, z = camera.position[2] + sinf(a) * r;
    float roll, deep;
    if (!obs_water_breaker(x, z, &roll, &deep) || roll < 0.45f || random01() > roll * 1.4f)
      continue;
    /* Shoreward is where it gets shallower. */
    float unused, east, south;
    (void)obs_water_breaker(x + 0.6f, z, &unused, &east);
    (void)obs_water_breaker(x, z + 0.6f, &unused, &south);
    float in[2] = {deep - east, deep - south};
    const float n = fmaxf(hypotf(in[0], in[1]), 1.0e-4f), c = sqrtf(9.81f * fmaxf(deep, 0.1f));
    in[0] *= c / n, in[1] *= c / n;
    const float at[3] = {x, obs_water_sea_height(x, z) + 0.02f, z};
    for (int j = 0; j < 3; ++j)
      obs_spray_drop(at, (float[]){in[0] * (0.7f + 0.5f * random01()) + 0.6f * (random01() - 0.5f),
                                   0.3f + 1.5f * random01() * random01() * fminf(deep + 0.4f, 1.5f),
                                   in[1] * (0.7f + 0.5f * random01()) + 0.6f * (random01() - 0.5f)},
                     0.0010f + 0.0035f * random01() * random01());
    if (random01() < 0.10f)
      obs_spray_mist(at, (float[]){in[0] * 0.8f, 0.5f, in[1] * 0.8f}, 0.16f);
  }
}

static void fall_in(int i, float dt) {
  const ObsWaterFall *l = &water.falls[i];
  const float height = fmaxf(l->from[1] - l->floor, 0.0f), t = sqrtf(2.0f * height / 9.81f);
  const float at[3] = {l->from[0] + l->way[0] * t, l->floor + 0.1f, l->from[2] + l->way[1] * t};
  const float throw_ = fmaxf(hypotf(l->way[0], l->way[1]), 1.0e-3f);
  const float across[2] = {-l->way[1] / throw_, l->way[0] / throw_};
  const ObsFlow flow = obs_flow_fall(&OBS_LIQUID_WATER, l->litres, height);
  obs_museum_sound_flow(i, &flow, at, fminf(l->width * 0.2f, 0.7f));
  ObsPool *pool = NULL;
  for (int k = 0; k < water.count && !pool; ++k)
    if (obs_pool_over(water.pools[k], at[0], at[2]))
      pool = water.pools[k];
  if (!pool)
    return;
  foot_of_fall(l, at, across, height, dt);
  /* It never lands evenly. */
  const float speed = sqrtf(19.62f * height), heavy = fminf(l->litres / (12.0f * l->width), 1.6f);
  for (int k = 0; k < 10; ++k) {
    const float along = (random01() - 0.5f) * l->width, off = (random01() - 0.5f) * 0.3f;
    const float x = at[0] + across[0] * along + off, z = at[2] + across[1] * along + off;
    /* What it pushes down here comes up beside: chop, and no swell that would
     * build up from wall to wall for as long as it runs. */
    const float a = 6.2831853f * random01(), blow = (0.5f - random01()) * speed * heavy * dt * 5.0f;
    obs_pool_strike(pool, x, z, 0.13f, blow);
    obs_pool_strike(pool, x + 0.26f * cosf(a), z + 0.26f * sinf(a), 0.13f, -blow);
    obs_pool_aerate(pool, x + l->way[0] * 0.12f, z + l->way[1] * 0.12f, 0.20f, dt * 2.4f * heavy);
    obs_pool_foam(pool, x, z, 0.16f, dt * 1.6f * heavy);
  }
  obs_pool_spring(pool, at[0], at[2], fminf(0.11f * speed * heavy, 1.2f), 0.35f + 0.3f * l->width);
}

void obs_museum_water_drop(const float at[3], float height) {
  const float r = 0.0022f + 0.0008f * random01();
  for (int i = 0; i < water.count; ++i)
    if (obs_pool_over(water.pools[i], at[0], at[2]))
      obs_pool_push(water.pools[i], at[0], at[2], 0.035f, -0.10f);
  obs_museum_sound_drop(r, fminf(sqrtf(19.62f * height), 8.5f), at);
}

float obs_museum_water_surface(const float p[3]) {
  int which = 0;
  ObsPool *pool = pool_at(p, &which);
  return pool ? obs_pool_height(pool, p[0], p[2]) : obs_water_sea_height(p[0], p[2]);
}

/* Over the court always, and wherever else one stands in the open. */
static void rain(float dt) {
  const float middle[3] = {-15.0f, 0.0f, -6.4f};
  const bool here = near(middle);
  const float court[4] = {-21.0f, -9.0f, -10.0f, -3.7f};
  if (here)
    obs_museum_rain_update(camera.position, court, dt);
  ObsWaterLook *look = water.count > water.court ? obs_water_look(water.drawn[water.court]) : NULL;
  const float now = here ? obs_museum_rain_now() : 0.0f;
  if (look && (now > 0.0f || water.wet))
    look->rain = fminf(now / 40.0f, 1.0f);
  water.wet = now > 0.0f;
}

/* Gusts push the surface about in soft patches. */
static void blow(ObsPool *pool, float strength, float dt) {
  const ObsPoolDesc *d = obs_pool_desc(pool);
  for (int k = 0; k < 5; ++k)
    obs_pool_strike(pool, d->min[0] + random01() * (d->max[0] - d->min[0]),
                    d->min[1] + random01() * (d->max[1] - d->min[1]),
                    0.15f + 0.35f * random01(), (random01() - 0.5f) * strength * dt);
}

void obs_museum_water_update(const ObsCharacterView *visitor, float dt) {
  if (!(dt > 0) || !water.count)
    return;
  ObsSplash splash[8];
  const size_t heard = obs_buoyancy_step(water.pools, water.count, dt, splash, 8);
  for (size_t i = 0; i < heard; ++i) {
    ObsPool *pool = water.pools[splash[i].pool];
    const float r = splash[i].radius, v = fminf(splash[i].speed, 12.0f);
    /* What weighs nothing stops at once and digs no hole. */
    const float heavy = fminf(splash[i].density / 500.0f, 1.0f);
    /* Only a hard blow drags air under: a thing let go just above the water, or
     * tossed in lightly, slips through and leaves rings. */
    const float blow = v * sqrtf(fminf(splash[i].density / 1000.0f, 2.5f));
    const float air = ramp(2.6f, 9.0f, blow);
    /* The hole it leaves, and the jet that fills it. */
    obs_pool_push(pool, splash[i].at[0], splash[i].at[2], 1.3f * r, -heavy * fminf(0.06f * v * sqrtf(r), 0.16f));
    obs_pool_strike(pool, splash[i].at[0], splash[i].at[2], 1.5f * r, -heavy * fminf(0.32f * v, 1.7f));
    obs_pool_aerate(pool, splash[i].at[0], splash[i].at[2], (1.6f + 1.4f * air) * r, 1.4f * air);
    for (int k = 0; air > 0.02f && k < 9; ++k) { /* what falls back froths all around */
      const float a = 6.2831853f * random01(), out = r * (1.2f + 6.0f * air * random01());
      obs_pool_aerate(pool, splash[i].at[0] + cosf(a) * out, splash[i].at[2] + sinf(a) * out,
                      r * (0.7f + 1.1f * random01()), 0.8f * air * random01());
    }
    obs_spray_crown(splash[i].at, r, blow);
    if (v > 0.5f)
      obs_museum_sound_plunge(r, splash[i].density, v, splash[i].at);
  }
  if (visitor)
    wade(visitor, dt);
  for (int i = 0; i < FALLS; ++i) {
    if (water.falls[i].litres > 0 && near(water.falls[i].from))
      fall_in(i, dt);
    else
      obs_museum_sound_flow(i, NULL, water.falls[i].from, 0.5f);
  }
  rain(dt);
  breakers(dt);
  obs_spray_step(dt, (float[]){water.windy ? 1.6f : 0.25f, water.windy ? 0.9f : 0.1f},
                 surface_under, landed);
  for (int i = 0; i < water.count; ++i) {
    const ObsPoolDesc *d = obs_pool_desc(water.pools[i]);
    if (!near((float[]){(d->min[0] + d->max[0]) / 2, d->level, (d->min[1] + d->max[1]) / 2}))
      continue; /* nobody would see it move */
    blow(water.pools[i], water.windy ? 16.0f : 2.4f, dt);
    ObsWaterLook *look = obs_water_look(water.drawn[i]);
    if (look && i == water.court && water.turning > 0) {
      water.turning -= dt; /* afterwards it is left as somebody may have set it */
      const float wanted = water.windy ? 1.0f : 0.34f;
      look->ripples += (wanted - look->ripples) * (1.0f - expf(-dt));
    }
    obs_pool_step(water.pools[i], dt);
  }
  /* It laps at the stones even when nobody is about. */
  if (water.count > water.court) {
    const float restless = (float)fmin(sqrt(obs_pool_energy(water.pools[water.court])) * 0.10, 1.0);
    const ObsFlow lap = {.bubbles = 4.0f + 90.0f * restless, .largest = 0.006f,
                         .spray = 0.02f * restless, .rush = 0.10f * restless,
                         .level = 0.16f + 0.5f * restless};
    const float stones[3] = {-14.5f, -0.1f, -5.2f};
    obs_museum_sound_flow(SLOT_LAP, near(stones) ? &lap : NULL, stones, 0.6f);
  }
  obs_water_advance(dt);
}
