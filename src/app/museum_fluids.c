/// museum_fluids — a dark wing behind the hall, with four liquids in tanks
#include "museum_fluids.h"
#include "context.h"
#include "fluid.h"
#include "liquid.h"
#include "museum_build.h"
#include "museum_lights.h"
#include "museum_sound.h"
#include "museum_suite.h"
#include "scene.h"
#include "vulkan_setup.h"
#include <math.h>
#include <string.h>

/* Two tanks on either side of an aisle, each before a wall of light, and no
 * other light but two lines under the ceiling. */
#define WEST -30.0f
#define EAST -21.3f /* the hall's own wall */
#define NORTH -7.6f
#define SOUTH 1.3f
#define TALL 3.4f
#define THICK 0.3f
#define SILL 0.72f  /* what a tank stands on */
#define BACK 0.20f  /* from a tank to its light; agrees with fluid_tank.frag */
#define FLOW 8      /* the first of its voices */

static const float DARK[3] = {0.34f, 0.34f, 0.37f};
static const float FLOOR[3] = {0.17f, 0.17f, 0.18f};
static const float IRON[3] = {0.05f, 0.05f, 0.055f};

typedef struct {
  const char *name;
  ObsFluidTank tank;
  ObsLiquid sound;
  float power;   /* of the light it gives the room */
  float hue[3];
  float sway;    /* how far it is rocked, radians */
} Kind;
static const Kind KINDS[OBS_FLUID_TANKS] = {
    {"Water", {.at = {-28.76f, SILL, -7.30f}, .kind = OBS_FLUID_WATER, .fill = 0.36f,
               .viscosity = 1.0e-6f, .density = 998.0f, .absorb = {0.9f, 0.16f, 0.08f},
               .scatter = {0.02f, 0.20f, 0.26f}, .panel = {0.62f, 0.74f, 0.82f}},
     OBS_LIQUID_WATER, 1.3f, {0.75f, 0.95f, 1.0f}, 0.20f},
    {"Honey", {.at = {-24.96f, SILL, -7.30f}, .kind = OBS_FLUID_HONEY, .fill = 0.32f,
               .viscosity = 0.030f, .density = 1420.0f, .absorb = {0.35f, 2.6f, 14.0f},
               .scatter = {2.4f, 0.17f, 0.004f}, .panel = {0.86f, 0.76f, 0.62f}},
     OBS_LIQUID_HONEY, 1.3f, {1.0f, 0.72f, 0.36f}, 0.42f},
    {"Lava", {.at = {-28.76f, SILL, 0.52f}, .lit_north = true, .kind = OBS_FLUID_LAVA, .fill = 0.30f,
              .viscosity = 0.060f, .density = 2700.0f, .panel = {0.10f, 0.05f, 0.03f}},
     OBS_LIQUID_LAVA, 2.6f, {1.0f, 0.36f, 0.08f}, 0.42f},
    {"Mercury", {.at = {-24.96f, SILL, 0.52f}, .lit_north = true, .kind = OBS_FLUID_MERCURY, .fill = 0.24f,
                 .viscosity = 1.1e-7f, .density = 13534.0f, .panel = {0.50f, 0.55f, 0.62f}},
     OBS_LIQUID_MERCURY, 1.1f, {0.85f, 0.9f, 1.0f}, 0.16f}};

static struct {
  bool built;
  bool rocking[OBS_FLUID_TANKS], floating[OBS_FLUID_TANKS];
  size_t strips[2];
  float strips_shown;
  float sway[OBS_FLUID_TANKS], phase[OBS_FLUID_TANKS], stir[OBS_FLUID_TANKS];
  size_t lit[OBS_FLUID_TANKS];
  int lamps, panels[OBS_FLUID_TANKS]; /* switches */
} wing;

/// Building

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3],
                   float roughness, ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){fminf(x0, x1), y0, fminf(z0, z1)},
                         (float[]){fmaxf(x0, x1), y1, fmaxf(z0, z1)}, color, roughness, finish, surface);
}
static void wall(float x0, float y0, float z0, float x1, float y1, float z1) {
  (void)part(x0, y0, z0, x1, y1, z1, DARK, 0.92f, OBS_FINISH_PLASTER, OBS_SURFACE_CARPET);
}
static size_t shine(size_t at, const float color[3], float strength) {
  if (at != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[at];
    glm_vec3_copy((float *)color, m->emissiveFactor);
    m->emissiveStrength = strength;
  }
  return at;
}

static void build_tank(int i) {
  const ObsFluidTank *t = &KINDS[i].tank;
  const float way = t->lit_north ? 1.0f : -1.0f, h = OBS_FLUID_CELL;
  const float x0 = t->at[0] + h, x1 = t->at[0] + OBS_FLUID_SIZE[0] - h;
  const float y0 = t->at[1] + h, y1 = t->at[1] + OBS_FLUID_SIZE[1] - h;
  const float zn = t->at[2] + h, zs = t->at[2] + OBS_FLUID_SIZE[2] - h;
  const float back = way > 0 ? t->at[2] + OBS_FLUID_SIZE[2] + BACK : t->at[2] - BACK;
  /* The plinth, the light, and as thin a frame as holds it. */
  (void)part(x0 - 0.10f, 0.0f, zn - 0.05f, x1 + 0.10f, y0 - 0.02f, zs + 0.05f, IRON, 0.35f,
             OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  (void)part(x0, y0 - 0.02f, zn, x1, y0, zs, IRON, 0.3f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  const float mid = 0.5f * (x0 + x1), up = t->at[1] + 0.5f * OBS_FLUID_SIZE[1];
  wing.lit[i] = shine(part(mid - 1.10f, up - 0.68f, back, mid + 1.10f, up + 0.68f, back + way * 0.03f,
                           (float[]){0.9f, 0.9f, 0.9f}, 0.8f, OBS_FINISH_PLAIN, OBS_SURFACE_GLASS),
                      t->panel, 1.0f);
  /* Lava gives its own light; nobody can turn that off. */
  wing.panels[i] = -1;
  if (t->kind != OBS_FLUID_LAVA) {
    wing.panels[i] = obs_light_add(OBS_LIGHT_TUBE, (float[]){mid, up + 0.25f, back}, 0.30f, wing.lit[i]);
    for (int side = -1; side <= 1; side += 2)
      obs_light_reach(wing.panels[i], (float[]){mid + 0.7f * (float)side, up + 0.25f, back}, 0.30f);
  }
  /* Lines to see bend. */
  for (int k = 1; k < 11 && t->kind != OBS_FLUID_LAVA; ++k)
    (void)obs_build_box((float[]){mid - 1.10f + 0.2f * (float)k, up, back - way * 0.006f},
                        (float[]){0.011f, 1.36f, 0.008f}, NULL, IRON, 0.8f, OBS_FINISH_PLAIN);
  for (int k = 1; k < 7 && t->kind != OBS_FLUID_LAVA; ++k)
    (void)obs_build_box((float[]){mid, up - 0.70f + 0.2f * (float)k, back - way * 0.006f},
                        (float[]){2.20f, 0.011f, 0.008f}, NULL, IRON, 0.8f, OBS_FINISH_PLAIN);
  const float e = 0.018f;
  for (int side = 0; side < 4; ++side) {
    const float x = side & 1 ? x1 : x0 - e, z = side & 2 ? zs : zn - e;
    (void)part(x, y0, z, x + e, y1 + e, z + e, IRON, 0.3f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  }
  for (int side = 0; side < 2; ++side) {
    const float z = side ? zs : zn - e, x = side ? x1 : x0 - e;
    (void)part(x0, y1, z, x1, y1 + e, z + e, IRON, 0.3f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
    (void)part(x, y1, zn, x + e, y1 + e, zs, IRON, 0.3f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  }
  /* Where its spout comes in. */
  (void)part(x0 + 0.13f, y1 - 0.02f, zn + 0.16f, x0 + 0.23f, y1 + 0.10f, zn + 0.26f, IRON, 0.25f,
             OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  /* The glass is only there to be walked into. */
  (void)physics_static_box_create((float[]){mid, up, 0.5f * (zn + zs)},
                                  (float[]){0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (zs - zn)}, NULL,
                                  OBS_SURFACE_GLASS);
  (void)obs_fluid_open(t);
}

void obs_fluids_build(void) {
  memset(&wing, 0, sizeof(wing));
  obs_build_dim(0.45f);
  const float w = WEST - THICK, n = NORTH - THICK, s = SOUTH + THICK;
  (void)part(w, -0.9f, n, EAST, 0.0f, s, FLOOR, 0.22f, OBS_FINISH_TILE, OBS_SURFACE_STONE);
  wall(w, TALL, n, EAST, TALL + THICK, s);
  wall(w, 0.0f, n, WEST, TALL, s);
  /* Between two tanks one goes on to the music. */
  wall(WEST, 0.0f, n, OBS_SUITE_LIQUIDS_W, TALL, NORTH);
  wall(OBS_SUITE_LIQUIDS_E, 0.0f, n, EAST, TALL, NORTH);
  wall(OBS_SUITE_LIQUIDS_W, 2.45f, n, OBS_SUITE_LIQUIDS_E, TALL, NORTH);
  wall(WEST, 0.0f, SOUTH, EAST, TALL, s);
  /* East of the court there is no wall of the hall's to borrow. */
  wall(EAST - THICK, 0.0f, NORTH, EAST, TALL, OBS_FLUIDS_DOOR_N);
  wall(EAST - THICK, 0.0f, OBS_FLUIDS_DOOR_S, EAST, TALL, SOUTH);
  wall(EAST - THICK, OBS_FLUIDS_DOOR_TOP, OBS_FLUIDS_DOOR_N, EAST, TALL, OBS_FLUIDS_DOOR_S);
  /* A bench to watch from. */
  (void)part(-29.6f, 0.34f, -3.45f, -26.6f, 0.42f, -2.85f, (float[]){0.16f, 0.10f, 0.06f}, 0.5f,
             OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int i = 0; i < 2; ++i)
    (void)part(-29.4f + 2.5f * (float)i, 0.0f, -3.35f, -29.3f + 2.5f * (float)i, 0.34f, -2.95f, IRON, 0.4f,
               OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  for (int i = 0; i < 2; ++i) {
    const float z = -3.15f + (i ? 0.55f : -0.67f);
    wing.strips[i] = shine(part(-29.4f, TALL - 0.05f, z, -22.0f, TALL - 0.02f, z + 0.12f,
                                (float[]){0.9f, 0.9f, 0.9f}, 0.8f, OBS_FINISH_PLAIN, OBS_SURFACE_GLASS),
                           (float[]){1.0f, 0.95f, 0.87f}, 5.5f);
    /* One switch for both, wherever it is touched. */
    for (int k = 0; k < 8; ++k) {
      const float at[3] = {-29.0f + 0.95f * (float)k, TALL - 0.05f, z + 0.06f};
      if (!i && !k)
        wing.lamps = obs_light_add(OBS_LIGHT_TUBE, at, 0.24f, SIZE_MAX);
      else
        obs_light_reach(wing.lamps, at, 0.24f);
    }
  }
  for (int i = 0; i < OBS_FLUID_TANKS; ++i)
    build_tank(i);
  obs_build_dim(0.0f);
  wing.strips_shown = 1.0f;
  wing.built = true;
}

void obs_fluids_clear(void) {
  for (int i = 0; i < OBS_FLUID_TANKS; ++i)
    obs_museum_sound_flow(FLOW + i, NULL, KINDS[i].tank.at, 0);
  obs_fluid_close();
  wing.built = false;
}

float obs_fluids_outside(float x, float z) {
  const float dx = fmaxf(WEST - THICK - x, x - EAST), dz = fmaxf(NORTH - THICK - z, z - SOUTH - THICK);
  return dx > 0 && dz > 0 ? hypotf(dx, dz) : fmaxf(dx, dz);
}

/// Exhibits

void obs_fluids_spot(int i, float at[3], float *facing) {
  const ObsFluidTank *t = &KINDS[i].tank;
  at[0] = t->at[0] + 0.5f * OBS_FLUID_SIZE[0];
  at[1] = t->at[1] + 0.5f * OBS_FLUID_SIZE[1];
  at[2] = t->at[2] + 0.5f * OBS_FLUID_SIZE[2];
  *facing = t->lit_north ? 270.0f : 90.0f;
}

enum { DAM, STEEL, ROCK, FLOAT, PUMP };
void obs_fluids_press(int button) {
  const int i = button / 10;
  ObsFluidTank *t = obs_fluid_tank(i);
  if (!t)
    return;
  switch (button % 10) {
  case DAM: obs_fluid_reset(i); break;
  case STEEL: obs_fluid_drop(i, 0.085f, 7850.0f); break;
  case ROCK: wing.rocking[i] = !wing.rocking[i]; break;
  case FLOAT: wing.floating[i] = !wing.floating[i]; break;
  case PUMP: t->pour = t->pour > 0 ? 0.0f : 0.5f; break;
  }
}
bool obs_fluids_lit(int button) {
  const int i = button / 10;
  const ObsFluidTank *t = obs_fluid_tank(i);
  switch (t ? button % 10 : -1) {
  case ROCK: return wing.rocking[i];
  case FLOAT: return wing.floating[i];
  case PUMP: return t->pour > 0;
  default: return false;
  }
}

/// Every frame

void obs_fluids_update(const float eye[3], float dt, ObsWorldLight light) {
  if (!wing.built)
    return;
  const bool here = obs_fluids_outside(eye[0], eye[2]) < 5.0f;
  const float strips = obs_light_level(wing.lamps);
  if (strips != wing.strips_shown) {
    wing.strips_shown = strips;
    obs_fluid_set_room(strips);
    for (int i = 0; i < 2; ++i)
      if (wing.strips[i] < scene->meshes.count) {
        scene->meshes.items[wing.strips[i]].emissiveStrength = 5.5f * strips;
        markMeshDirty(&context, (uint32_t)wing.strips[i]);
      }
  }
  for (int i = 0; i < OBS_FLUID_TANKS; ++i) {
    ObsFluidTank *t = obs_fluid_tank(i);
    if (!t)
      continue;
    const Kind *k = &KINDS[i];
    float middle[3], facing;
    obs_fluids_spot(i, middle, &facing);
    /* Near the pace at which it sloshes by itself, so that a little does much. */
    wing.phase[i] = fmodf(wing.phase[i] + 6.2831853f * 0.52f * dt, 6.2831853f);
    const float wanted = wing.rocking[i] ? k->sway : 0.0f;
    wing.sway[i] += (wanted - wing.sway[i]) * (1.0f - expf(-2.0f * dt));
    if (wing.rocking[i] || wing.sway[i] > 0.002f || wing.floating[i] || t->gravity[1] > -1.0f) {
      const float a = wing.sway[i] * sinf(wing.phase[i]), g = wing.floating[i] ? 0.0f : 9.81f;
      t->gravity[0] = g * sinf(a) + (wing.floating[i] ? 0.25f * sinf(0.7f * wing.phase[i]) : 0.0f);
      t->gravity[1] = -g * cosf(a) + (wing.floating[i] ? 0.12f : 0.0f);
      t->gravity[2] = wing.floating[i] ? 0.10f * cosf(wing.phase[i]) : 0.0f;
    }
    if (!here) {
      obs_museum_sound_flow(FLOW + i, NULL, middle, 0.3f);
      continue;
    }
    const float behind = obs_light_level(wing.panels[i]);
    t->unlit = 1.0f - behind;
    if (light) { /* what comes through the front */
      const float out = t->lit_north ? -0.75f : 0.75f;
      const float flicker = t->kind == OBS_FLUID_LAVA ? 1.0f + 0.08f * sinf(7.3f * wing.phase[i]) : 1.0f;
      light((float[]){middle[0], middle[1] + 0.1f, middle[2] + out}, 6.0f, k->hue, k->power * flicker * behind);
    }
    /* Silent while it only leans; what is heard is air going in. */
    const float speed = obs_fluid_speed(i);
    wing.stir[i] += (speed - wing.stir[i]) * (1.0f - expf(-6.0f * dt));
    const float wild = fminf(fmaxf(wing.stir[i] - 0.12f, 0.0f) / 0.9f, 1.0f);
    const float thin = t->viscosity < 1.0e-3f ? 1.0f : 0.05f, poured = t->pour > 0 ? 0.35f : 0.0f;
    const float busy = fminf(wild + poured, 1.0f);
    ObsFlow flow = {.bubbles = (thin < 1 ? 7.0f : 420.0f) * busy, .largest = thin < 1 ? 0.016f : 0.007f,
                    .spray = 0.35f * wild * thin, .rush = 0.55f * wild * thin + 0.04f * busy,
                    .level = fminf(0.9f * sqrtf(busy), 0.9f)};
    if (t->kind == OBS_FLUID_LAVA) /* gas keeps coming up through it */
      flow.bubbles += 1.2f, flow.largest = 0.024f, flow.level = fmaxf(flow.level, 0.35f);
    obs_museum_sound_flow_of(FLOW + i, &k->sound, flow.level > 0.02f ? &flow : NULL, middle, 0.3f);
    float ball[3], entered;
    if (obs_fluid_ball(i, ball, &entered) && entered > 0.3f)
      obs_museum_sound_plunge_in(&k->sound, 0.085f, 7850.0f, entered,
                                 (float[]){t->at[0] + ball[0], t->at[1] + ball[1], t->at[2] + ball[2]});
  }
  if (here && light && strips > 0.0f) {
    light((float[]){-28.0f, 3.0f, -3.15f}, 9.0f, (float[]){1.0f, 0.95f, 0.87f}, 5.0f * strips);
    light((float[]){-23.6f, 3.0f, -3.15f}, 9.0f, (float[]){1.0f, 0.95f, 0.87f}, 5.0f * strips);
  }
  obs_fluid_advance(dt, eye);
}
