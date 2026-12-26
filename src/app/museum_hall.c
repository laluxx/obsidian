/// museum_hall — the hall where things break, and the court before it
#include "museum_hall.h"
#include "context.h"
#include "museum_build.h"
#include "museum_panel.h"
#include "museum_fluids.h"
#include "museum_lights.h"
#include "museum_matter.h"
#include "museum_sound.h"
#include "physics.h"
#include "scene.h"
#include "shatter.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* One comes in low, under three metres, and the hall opens to seven: an arena
 * three steps down, a gallery to drop things from, and fins to the east that
 * draw the morning on the floor. North of it lies a court with a sheet of
 * water, which the wing for sound looks out on. */
#define WEST -21.0f
#define EAST -8.62f /* inner face; the first hall is behind it */
#define NORTH -2.0f
#define SOUTH 12.0f
#define THICK 0.3f
#define LOW 3.0f       /* ceiling where one comes in */
#define TALL 7.1f
#define OPENS 1.0f     /* where low becomes tall */
#define COURT -9.0f
#define PIT_W -18.4f
#define PIT_E -11.2f
#define PIT_N 2.0f
#define PIT_S 9.2f
#define PIT_FLOOR -0.6f
#define TREAD 0.45f
#define GALLERY 3.2f
#define EDGE 9.6f      /* of the gallery */
#define GATE_N 4.65f
#define GATE_S 6.55f

static const float PLASTER[3] = {0.80f, 0.78f, 0.75f};
static const float CONCRETE[3] = {0.60f, 0.585f, 0.56f};
static const float FLOOR[3] = {0.44f, 0.42f, 0.395f};
static const float TIMBER[3] = {0.52f, 0.36f, 0.22f};
static const float IRON[3] = {0.16f, 0.16f, 0.17f};
static const float GROUND = -0.64f; /* of the meadow around */

/// Building

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1,
                   const float color[3], float roughness, ObsFinish finish,
                   ObsSurface surface) {
  return obs_build_solid((float[]){x0, y0, z0}, (float[]){x1, y1, z1}, color,
                         roughness, finish, surface);
}

static void wall(float x0, float y0, float z0, float x1, float y1, float z1) {
  (void)part(x0, y0, z0, x1, y1, z1, PLASTER, 0.9f, OBS_FINISH_PLASTER,
             OBS_SURFACE_STONE);
}

static void raw(float x0, float y0, float z0, float x1, float y1, float z1) {
  (void)part(x0, y0, z0, x1, y1, z1, CONCRETE, 0.8f, OBS_FINISH_PLASTER,
             OBS_SURFACE_STONE);
}

static void beam(float x0, float y0, float z0, float x1, float y1, float z1) {
  (void)part(x0, y0, z0, x1, y1, z1, TIMBER, 0.6f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
}

/* A floor around a hole, in four pieces. */
static void ring(const float out[4], const float in[4], float low, float top,
                 const float color[3], ObsFinish finish) {
  const float runs[4][4] = {{out[0], out[2], out[1], in[2]},
                            {out[0], in[3], out[1], out[3]},
                            {out[0], in[2], in[0], in[3]},
                            {in[1], in[2], out[1], in[3]}};
  for (int i = 0; i < 4; ++i)
    (void)part(runs[i][0], low, runs[i][1], runs[i][2], top, runs[i][3], color, 0.45f,
               finish, OBS_SURFACE_STONE);
}

static float outside_of(float x, float z, float x0, float x1, float z0, float z1) {
  const float dx = fmaxf(x0 - x, x - x1), dz = fmaxf(z0 - z, z - z1);
  return dx > 0 && dz > 0 ? hypotf(dx, dz) : fmaxf(dx, dz);
}

float obs_hall_roofless(float x, float z) {
  return outside_of(x, z, WEST, EAST, NORTH, SOUTH);
}

float obs_hall_outside(float x, float z) {
  const float house = outside_of(x, z, WEST - THICK, -8.0f, COURT, SOUTH + THICK);
  const float path = outside_of(x, z, -8.0f, -3.0f, GATE_N, GATE_S);
  return fminf(house, path);
}

static void build_shell(void) {
  const float w = WEST - THICK, e = EAST + THICK, n = NORTH - THICK, s = SOUTH + THICK;
  /* The floor, and an arena three broad steps down. */
  float around[4] = {w, e, n, s}, hole[4] = {PIT_W, PIT_E, PIT_N, PIT_S};
  ring(around, hole, -0.9f, 0.0f, FLOOR, OBS_FINISH_TILE);
  for (int i = 1; i <= 2; ++i) {
    memcpy(around, hole, sizeof(around));
    hole[0] += TREAD, hole[1] -= TREAD, hole[2] += TREAD, hole[3] -= TREAD;
    ring(around, hole, -0.9f, -0.2f * (float)i, CONCRETE, OBS_FINISH_PLASTER);
  }
  (void)part(hole[0], -0.9f, hole[2], hole[1], PIT_FLOOR, hole[3], FLOOR, 0.35f,
             OBS_FINISH_TILE, OBS_SURFACE_STONE);

  /* West: whole but for one slit that lets the evening in. */
  wall(w, 0.0f, n, WEST, TALL, OBS_FLUIDS_DOOR_N);
  wall(w, OBS_FLUIDS_DOOR_TOP, OBS_FLUIDS_DOOR_N, WEST, TALL, OBS_FLUIDS_DOOR_S);
  wall(w, 0.0f, OBS_FLUIDS_DOOR_S, WEST, TALL, 1.5f);
  wall(w, 0.0f, 1.75f, WEST, TALL, s);
  /* North: low, open to the water. */
  wall(WEST, 0.0f, n, -16.5f, LOW, NORTH);
  wall(-12.9f, 0.0f, n, e, LOW, NORTH);
  wall(-16.5f, 2.55f, n, -12.9f, LOW, NORTH);
  raw(w, LOW, n, e, LOW + THICK, OPENS + THICK);
  wall(WEST, LOW + THICK, OPENS, e, TALL, OPENS + THICK);
  /* East: against the first hall, then fins, then closed below the gallery. */
  wall(EAST, 0.0f, n, e, LOW, -1.2f);
  wall(EAST, 0.0f, 1.0f, e, TALL, 2.75f);
  wall(EAST, 2.8f, -1.2f, e, LOW, 1.0f);
  wall(EAST, 0.0f, 9.1f, e, TALL, s);
  for (int i = 0; i < 9; ++i) {
    const float z = 3.4f + 0.68f * (float)i;
    const bool gate = z > GATE_N && z < GATE_S;
    beam(EAST - 0.15f, gate ? LOW : 0.0f, z - 0.05f, e, TALL, z + 0.05f);
  }
  raw(EAST - 0.15f, LOW - 0.25f, GATE_N - 0.06f, e, LOW, GATE_S + 0.10f);
  /* South: one long window above the gallery. */
  wall(WEST, 0.0f, SOUTH, e, 4.1f, s);
  wall(WEST, 5.3f, SOUTH, e, TALL, s);
  wall(WEST, 4.1f, SOUTH, -19.2f, 5.3f, s);
  wall(-10.4f, 4.1f, SOUTH, e, 5.3f, s);

  /* The roof rests on timber, and parts three times for the sky. */
  static const float roof[][2] = {
      {OPENS, 2.5f}, {3.2f, 5.25f}, {5.95f, 8.0f}, {8.7f, SOUTH + THICK}};
  for (int i = 0; i < 4; ++i)
    raw(w, TALL, roof[i][0], e, TALL + 0.3f, roof[i][1]);
  for (float x = WEST + 0.95f; x < EAST; x += 1.55f)
    beam(x - 0.09f, TALL - 0.75f, OPENS + THICK, x + 0.09f, TALL, SOUTH);

  /* The gallery, and a stair along the west wall. */
  raw(WEST, GALLERY - 0.28f, EDGE, EAST, GALLERY, SOUTH);
  for (int i = 0; i < 16; ++i)
    raw(WEST, 0.0f, EDGE - 0.34f * (float)(16 - i), WEST + 1.5f,
        0.2f * (float)(i + 1), EDGE - 0.34f * (float)(15 - i));
  (void)part(WEST + 1.5f, GALLERY - 0.30f, EDGE - 0.05f, EAST, GALLERY + 0.07f, EDGE,
             IRON, 0.5f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);

  /* Out through the fins, down to the grass and over to the entrance. */
  for (int i = 0; i < 3; ++i)
    raw(-8.32f + 0.38f * (float)i, -1.2f, GATE_N - 0.05f, -8.32f + 0.38f * (float)(i + 1),
        -0.16f * (float)(i + 1), GATE_S + 0.05f);
  for (float x = -6.7f; x < -3.2f; x += 0.95f)
    raw(x - 0.38f, -1.2f, 5.0f, x + 0.38f, GROUND + 0.05f, 6.2f);
}

static void build_court(void) {
  const float w = WEST - THICK, n = NORTH - THICK, east = -8.32f;
  static const float black[3] = {0.055f, 0.055f, 0.065f};
  raw(w, -0.9f, -3.7f, east, 0.0f, n);              /* along the hall */
  raw(-10.0f, -0.9f, COURT, east, 0.0f, -3.7f);     /* and along the first one */
  raw(w, -0.9f, COURT, WEST, 1.0f, -3.7f);
  raw(w, 0.0f, -3.7f, WEST, 1.0f, n);
  /* A pale bed, so that the light the waves throw on it can be seen. */
  static const float sand[3] = {0.78f, 0.74f, 0.66f};
  (void)part(WEST, -0.95f, COURT, -10.0f, OBS_HALL_BED, -3.7f, sand, 0.6f, OBS_FINISH_TILE,
             OBS_SURFACE_STONE);
  /* Two steps lead in, all along the hall. */
  for (int i = 0; i < 2; ++i)
    (void)part(-13.4f, OBS_HALL_BED, -4.5f + 0.4f * (float)i, -10.0f,
               OBS_HALL_BED + 0.2f * (float)(i + 1), -4.1f + 0.4f * (float)i, sand, 0.6f,
               OBS_FINISH_TILE, OBS_SURFACE_STONE);
  for (int i = 0; i < 4; ++i)
    raw(-14.9f - 0.05f * (float)i, OBS_HALL_BED, -4.75f - 0.92f * (float)i,
        -13.9f - 0.05f * (float)i, -0.02f, -4.1f - 0.92f * (float)i);
  /* A few round stones, half in and half out. */
  static const float pebble[][4] = {{-11.6f, -7.4f, 0.34f, 0.2f}, {-12.3f, -8.1f, 0.24f, 0.9f},
                                    {-11.1f, -8.2f, 0.19f, 1.7f}, {-19.8f, -4.9f, 0.30f, 2.2f},
                                    {-19.2f, -8.0f, 0.22f, 0.5f}, {-16.2f, -5.2f, 0.16f, 1.1f}};
  for (size_t i = 0; i < sizeof(pebble) / sizeof(pebble[0]); ++i) {
    static float line[11][2];
    const float r = pebble[i][2];
    for (int k = 0; k < 11; ++k) {
      const float a = GLM_PIf * ((float)k / 10.0f - 0.5f);
      line[k][0] = k % 10 ? r * cosf(a) * (1.0f + 0.08f * sinf(3.0f * a)) : 0.0f;
      line[k][1] = 0.62f * r * sinf(a);
    }
    const size_t mesh = obs_build_lathe(line, 11, 24);
    if (mesh == SIZE_MAX)
      continue;
    Mesh *m = &scene->meshes.items[mesh];
    glm_vec3_copy((vec3){0.17f, 0.165f, 0.155f}, m->baseColorFactor);
    m->roughnessFactor = 0.55f;
    glm_translate_make(m->model, (vec3){pebble[i][0], OBS_HALL_BED + 0.5f * r, pebble[i][1]});
    glm_rotate_y(m->model, pebble[i][3], m->model);
    glm_scale(m->model, (vec3){1.25f, 1.0f, 0.9f});
    glm_mat4_copy(m->model, m->local_transform);
    (void)physics_static_box_create(
        (float[]){pebble[i][0], OBS_HALL_BED + 0.45f * r, pebble[i][1]},
        (float[]){0.8f * r, 0.5f * r, 0.6f * r}, NULL, OBS_SURFACE_STONE);
  }
  /* What the engine is named after. */
  (void)part(-18.4f, -0.5f, -6.9f, -17.1f, 3.5f, -6.45f, black, 0.06f, OBS_FINISH_PLAIN,
             OBS_SURFACE_GLASS);
}

void obs_hall_build(void) {
  build_shell();
  build_court();
}

/// Things

/* Anything here that breaks, or is carried about. */
typedef struct {
  size_t mesh;
  float home[3], yaw, half[3];
  float toughness;  /* 0 is invincible */
  float mass;       /* 0 stays where it is */
  void *hull;       /* NULL for a box */
  ObsSurface surface;
} Thing;

enum { PANES = 4, TARGETS = 5, BOTTLES = 12, KINDS = 4, SAMPLES = 5, WEIGHTS = 10, RAILS = 7 };

static struct {
  Thing panes[PANES], targets[TARGETS], slab, ball, bottles[BOTTLES], samples[SAMPLES];
  Thing shelf[2], weights[WEIGHTS], rails[RAILS];
  void *bottle_hull, *vase_hull, *weight_hull;
  bool invincible, iron, thick;
  int next[KINDS], stacked;

  int sample;
  size_t piston, dial;
  float piston_y, force, hold;
  enum { RESTING, SINKING, PRESSING, RISING } press;
  char sign[32];

  size_t held; /* SIZE_MAX for empty hands */
  const char *hint;
  float quiet;
} hall = {.held = SIZE_MAX, .piston = SIZE_MAX, .dial = SIZE_MAX, .sample = 0};

typedef struct {
  const char *name;
  float color[3], roughness, metallic, clear; /* clear: how much light it lets through */
  ObsSurface surface;
  ObsFinish finish;
} Stuff;
static const Stuff GLASS = {"Glass", {0.86f, 0.96f, 0.94f}, 0.03f, 0, 0.94f, OBS_SURFACE_GLASS, OBS_FINISH_PLAIN};
static const Stuff PORCELAIN = {"Porcelain", {0.93f, 0.93f, 0.91f}, 0.12f, 0, 0, OBS_SURFACE_COUNT, OBS_FINISH_PLAIN};
static const Stuff WOOD = {"Timber", {0.72f, 0.52f, 0.34f}, 0.65f, 0, 0, OBS_SURFACE_WOOD, OBS_FINISH_WOOD};
static const Stuff ROCK = {"Stone", {0.70f, 0.66f, 0.60f}, 0.85f, 0, 0, OBS_SURFACE_STONE, OBS_FINISH_PLASTER};
static const Stuff STEEL = {"Steel", {0.75f, 0.755f, 0.76f}, 0.32f, 1, 0, OBS_SURFACE_METAL, OBS_FINISH_STEEL};
static const Stuff GOLD = {"Invincible", {1.0f, 0.86f, 0.55f}, 0.18f, 1, 0, OBS_SURFACE_METAL, OBS_FINISH_PLAIN};

static Mesh *mesh_of(const Thing *t) {
  return t->mesh < scene->meshes.count ? &scene->meshes.items[t->mesh] : NULL;
}

static void wear(Mesh *m, const Stuff *s) {
  for (int a = 0; a < 3; ++a) /* swatches are perceptual, also for lathed things */
    m->baseColorFactor[a] = s->color[a] * s->color[a];
  m->roughnessFactor = s->roughness;
  m->metallicFactor = s->metallic;
  m->transmissionFactor = s->clear;
  m->thicknessFactor = s->clear > 0.0f ? 0.01f : 0.0f;
}

static void put(Thing *t, const float at[3], float yaw) {
  Mesh *m = mesh_of(t);
  if (!m)
    return;
  if (hall.held == t->mesh)
    hall.held = SIZE_MAX;
  (void)obs_shatter_mend(t->mesh);
  m = mesh_of(t);
  m->visible = true;
  m->mass = t->mass;
  m->friction = 0.6f;
  m->restitution = 0.1f;
  glm_translate_make(m->model, (vec3){at[0], at[1], at[2]});
  glm_rotate_y(m->model, yaw, m->model);
  glm_mat4_copy(m->model, m->local_transform);
  if (t->hull)
    (void)physics_mesh_set_hull(m, t->hull, t->surface);
  else
    (void)physics_mesh_attach_box(m, t->half, t->surface);
  markMeshDirty(&context, (uint32_t)t->mesh);
}

static void put_home(Thing *t) { put(t, t->home, t->yaw); }

static void hide(Thing *t) {
  Mesh *m = mesh_of(t);
  if (!m)
    return;
  (void)obs_shatter_mend(t->mesh);
  m = mesh_of(t);
  m->visible = false;
  (void)physics_mesh_set_present(m, false);
  markMeshDirty(&context, (uint32_t)t->mesh);
}

/* `mass` below 0 weighs what it is made of. */
static void make(Thing *t, size_t mesh, const Stuff *stuff, const float at[3], float yaw,
                 float mass, void *hull, uint32_t pieces, bool breaks) {
  *t = (Thing){.mesh = mesh, .yaw = yaw, .hull = hull, .surface = stuff->surface};
  memcpy(t->home, at, sizeof(t->home));
  if (mesh == SIZE_MAX)
    return;
  Mesh *m = &scene->meshes.items[mesh];
  for (int a = 0; a < 3; ++a)
    t->half[a] = 0.5f * (m->aabbMax[a] - m->aabbMin[a]);
  if (breaks && !obs_shatter_prepare(mesh, pieces))
    fprintf(stderr, "[Museum] %s cannot be cut\n", stuff->name);
  const ObsBody body = obs_shatter_body(m);
  t->mass = mass < 0.0f ? obs_body_mass(&body) : mass;
  t->toughness = breaks ? obs_body_toughness(&body) : 0.0f;
  if (t->mass > 0.0f && !hull) {
    float corner[8][3];
    for (int i = 0; i < 8; ++i)
      for (int a = 0; a < 3; ++a)
        corner[i][a] = i >> a & 1 ? m->aabbMax[a] : m->aabbMin[a];
    t->hull = physics_hull_create((const float(*)[3])corner, 8);
  }
  m->toughness = t->toughness;
  put_home(t);
}

static void make_box(Thing *t, const Stuff *s, const float at[3], const float size[3],
                     float mass, uint32_t pieces, bool breaks) {
  const size_t mesh = obs_build_box(at, size, NULL, s->color, s->roughness, s->finish);
  if (mesh != SIZE_MAX && s->finish == OBS_FINISH_PLAIN)
    wear(&scene->meshes.items[mesh], s);
  if (mesh != SIZE_MAX)
    scene->meshes.items[mesh].metallicFactor = s->metallic;
  make(t, mesh, s, at, 0.0f, mass, NULL, pieces, breaks);
}

/* The outline of a lathed thing as a shape that can fall over. */
static void *lathe_hull(const float (*line)[2], size_t count) {
  float points[96][3];
  uint32_t n = 0;
  for (size_t i = 0; i < count && n + 10 <= 96; ++i)
    for (int k = 0; line[i][0] > 0.0f && k < 10; ++k, ++n) {
      const float a = 0.62831853f * (float)k;
      points[n][0] = line[i][0] * cosf(a);
      points[n][1] = line[i][1];
      points[n][2] = line[i][0] * sinf(a);
    }
  return physics_hull_create((const float(*)[3])points, n);
}

/// The arena

static const float VASE[][2] = {
    {0.0f, -0.20f},  {0.062f, -0.20f}, {0.070f, -0.19f}, {0.105f, -0.10f}, {0.120f, -0.02f},
    {0.108f, 0.07f}, {0.064f, 0.14f},  {0.048f, 0.17f},  {0.062f, 0.20f},  {0.056f, 0.20f},
    {0.041f, 0.17f}, {0.056f, 0.135f}, {0.100f, 0.065f}, {0.112f, -0.02f}, {0.098f, -0.10f},
    {0.062f, -0.185f}, {0.0f, -0.185f}};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static void build_arena(void) {
  const float floor = PIT_FLOOR, row = -17.05f;
  /* Five of the same size, of five materials, against the west. */
  for (int i = 0; i < TARGETS; ++i)
    raw(row - 0.24f, floor, 3.62f + 0.99f * (float)i - 0.24f, row + 0.24f, 0.42f,
        3.62f + 0.99f * (float)i + 0.24f);
  const float top = 0.425f;
#define ROW(i) 3.62f + 0.99f * (float)(i)
  make_box(&hall.targets[0], &GLASS, (float[]){row, top + 0.36f, ROW(0)},
           (float[]){0.010f, 0.72f, 0.62f}, 0.0f, 34, true);
  hall.vase_hull = lathe_hull(VASE, 9);
  const size_t vase = obs_build_lathe(VASE, COUNT(VASE), 24);
  if (vase != SIZE_MAX)
    wear(&scene->meshes.items[vase], &PORCELAIN);
  make(&hall.targets[1], vase, &PORCELAIN, (float[]){row, top + 0.203f, ROW(1)}, 0.0f,
       -1.0f, hall.vase_hull, 30, true);
  make_box(&hall.targets[2], &WOOD, (float[]){row, top + 0.40f, ROW(2)},
           (float[]){0.035f, 0.80f, 0.30f}, 0.0f, 22, true);
  make_box(&hall.targets[3], &ROCK, (float[]){row, top + 0.30f, ROW(3)},
           (float[]){0.09f, 0.60f, 0.42f}, 0.0f, 26, true);
  make_box(&hall.targets[4], &GOLD, (float[]){row, top + 0.30f, ROW(4)},
           (float[]){0.06f, 0.60f, 0.42f}, 0.0f, 0, false);

  /* Panes one behind the other, for something heavy to go through. */
  for (int i = 0; i < PANES; ++i) {
    const float z = 4.0f + 1.05f * (float)i;
    (void)part(-13.45f, floor, z - 0.05f, -12.35f, floor + 0.08f, z + 0.05f, IRON, 0.5f,
               OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
    make_box(&hall.panes[i], &GLASS, (float[]){-12.9f, floor + 0.785f, z},
             (float[]){1.05f, 1.40f, 0.010f}, 0.0f, 40, true);
    if (mesh_of(&hall.panes[i])) /* old window glass: a throw is enough */
      mesh_of(&hall.panes[i])->toughness *= 0.45f;
  }
  /* A slab on two blocks, with a ball waiting right above. */
  const float x = -15.1f, z = 5.6f;
  for (int i = -1; i <= 1; i += 2)
    raw(x + 0.42f * (float)i - 0.10f, floor, z - 0.35f, x + 0.42f * (float)i + 0.10f,
        floor + 0.5f, z + 0.35f);
  make_box(&hall.slab, &ROCK, (float[]){x, floor + 0.545f, z}, (float[]){1.15f, 0.085f, 0.8f},
           0.0f, 34, true);
  static float line[13][2];
  for (int i = 0; i < 13; ++i) {
    const float a = GLM_PIf * ((float)i / 12.0f - 0.5f);
    line[i][0] = i % 12 ? 0.19f * cosf(a) : 0.0f;
    line[i][1] = 0.19f * sinf(a);
  }
  const size_t ball = obs_build_lathe(line, 13, 32);
  if (ball != SIZE_MAX)
    wear(&scene->meshes.items[ball], &(Stuff){"Ball", {0.42f, 0.42f, 0.44f}, 0.35f, 1, 0,
                                              OBS_SURFACE_METAL, OBS_FINISH_PLAIN});
  make(&hall.ball, ball, &STEEL, (float[]){x, 5.9f, z}, 0.0f, 0.0f, lathe_hull(line, 9), 0,
       false);
  (void)obs_build_box((float[]){x, 6.5f, z}, (float[]){0.014f, 0.86f, 0.014f}, NULL, IRON,
                      0.5f, OBS_FINISH_PLAIN);

  /* The gallery is railed with glass that is only glass. */
  for (int i = 0; i < RAILS; ++i)
    make_box(&hall.rails[i], &GLASS,
             (float[]){WEST + 1.5f + 0.77f + 1.553f * (float)i, GALLERY + 0.57f, EDGE - 0.025f},
             (float[]){1.53f, 1.0f, 0.014f}, 0.0f, 40, true);
}

static void each_in_arena(void (*act)(Thing *)) {
  for (int i = 0; i < TARGETS; ++i)
    act(&hall.targets[i]);
  for (int i = 0; i < PANES; ++i)
    act(&hall.panes[i]);
  for (int i = 0; i < RAILS; ++i)
    act(&hall.rails[i]);
  act(&hall.slab);
}

static void harden(Thing *t) {
  Mesh *m = mesh_of(t);
  if (!m)
    return;
  if (hall.invincible) /* what was chosen in the editor comes back afterwards */
    t->toughness = m->toughness;
  m->toughness = hall.invincible ? 0.0f : t->toughness;
}

void obs_hall_arena(int what) {
  switch (what) {
  case 0:
    hall.ball.mass = 90.0f;
    put_home(&hall.ball);
    break;
  case 1:
    each_in_arena(put_home);
    hall.ball.mass = 0.0f; /* back on its rod */
    put_home(&hall.ball);
    break;
  case 2:
    hall.invincible = !hall.invincible;
    each_in_arena(harden);
    for (int i = 0; i < BOTTLES; ++i)
      harden(&hall.bottles[i]);
    break;
  default: hall.iron = !hall.iron; break;
  }
}

bool obs_hall_arena_lit(int what) {
  return what == 2 ? hall.invincible : what == 3 && hall.iron;
}

bool obs_hall_iron(void) { return hall.iron; }

/// Bottles

static const float BOTTLE[][2] = {
    {0.0f, -0.130f},   {0.031f, -0.130f}, {0.036f, -0.124f}, {0.036f, 0.030f},
    {0.031f, 0.056f},  {0.017f, 0.082f},  {0.0135f, 0.098f}, {0.0135f, 0.122f},
    {0.016f, 0.123f},  {0.016f, 0.130f},  {0.0105f, 0.130f}, {0.0105f, 0.098f},
    {0.014f, 0.080f},  {0.0275f, 0.054f}, {0.0325f, 0.029f}, {0.0325f, -0.118f},
    {0.0f, -0.118f}};
static const Stuff DRINKS[KINDS] = {
    {"Clear", {0.93f, 0.98f, 0.97f}, 0.03f, 0, 0.95f, OBS_SURFACE_GLASS, OBS_FINISH_PLAIN},
    {"Green", {0.30f, 0.72f, 0.42f}, 0.04f, 0, 0.90f, OBS_SURFACE_GLASS, OBS_FINISH_PLAIN},
    {"Amber", {0.86f, 0.50f, 0.16f}, 0.04f, 0, 0.90f, OBS_SURFACE_GLASS, OBS_FINISH_PLAIN},
    {"Steel", {0.80f, 0.81f, 0.82f}, 0.25f, 1, 0, OBS_SURFACE_METAL, OBS_FINISH_PLAIN}};
#define MACHINE_X -18.9f
#define MACHINE_Z -1.62f /* middle of its shelves */

static void build_bottles(void) {
  const float x = MACHINE_X, z = MACHINE_Z, front = z + 0.36f, back = NORTH;
  static const float coat[3] = {0.80f, 0.20f, 0.10f};
#define PANEL_OF(x0, y0, z0, x1, y1, z1)                                       \
  (void)part(x0, y0, z0, x1, y1, z1, coat, 0.35f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL)
  PANEL_OF(x - 0.72f, 0.0f, back, x + 0.72f, 0.42f, front);
  PANEL_OF(x - 0.72f, 0.42f, back, x - 0.62f, 2.12f, front);
  PANEL_OF(x + 0.62f, 0.42f, back, x + 0.72f, 2.12f, front);
  PANEL_OF(x - 0.72f, 2.12f, back, x + 0.72f, 2.32f, front);
  PANEL_OF(x - 0.62f, 0.84f, front - 0.05f, x + 0.62f, 0.875f, front);
  PANEL_OF(x - 0.62f, 0.42f, front - 0.03f, x + 0.62f, 0.47f, front);
#undef PANEL_OF
  const size_t light = part(x - 0.62f, 0.42f, back, x + 0.62f, 2.12f, back + 0.03f,
                            (float[]){0.95f, 0.95f, 0.92f}, 0.6f, OBS_FINISH_PLAIN,
                            OBS_SURFACE_METAL);
  if (light != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[light];
    glm_vec3_copy((vec3){1.0f, 0.93f, 0.82f}, m->emissiveFactor);
    m->emissiveStrength = 1.6f;
    (void)obs_light_add(OBS_LIGHT_TUBE, (float[]){x, 1.90f, back + 0.03f}, 0.16f, light);
  }
  for (int row = 0; row < 3; ++row)
    (void)part(x - 0.62f, 0.86f + 0.42f * (float)row, back + 0.03f, x + 0.62f,
               0.875f + 0.42f * (float)row, front - 0.05f, IRON, 0.4f, OBS_FINISH_PLAIN,
               OBS_SURFACE_METAL);
  hall.bottle_hull = lathe_hull(BOTTLE, 10);
  for (int i = 0; i < BOTTLES; ++i) {
    const int kind = i % KINDS;
    const size_t mesh = obs_build_lathe(BOTTLE, COUNT(BOTTLE), 20);
    if (mesh != SIZE_MAX)
      wear(&scene->meshes.items[mesh], &DRINKS[kind]);
    make(&hall.bottles[i], mesh, &DRINKS[kind],
         (float[]){x - 0.45f + 0.30f * (float)kind,
                   0.878f + 0.131f + 0.42f * (float)(2 - i / KINDS), z + 0.10f},
         0.0f, -1.0f, hall.bottle_hull, 26, kind != 3);
  }
}

/* Whichever has been out the longest comes next, whole again if need be. */
void obs_hall_bottle(int kind) {
  Thing *t = &hall.bottles[kind + KINDS * hall.next[kind]];
  const bool last = hall.next[kind] == BOTTLES / KINDS - 1;
  hall.next[kind] = last ? 0 : hall.next[kind] + 1;
  put(t, (float[]){t->home[0], 0.42f + 0.17f, MACHINE_Z + 0.22f}, 0.0f);
  if (last) /* its shelf is filled up behind it */
    for (int i = 0; i < BOTTLES / KINDS - 1; ++i) {
      Thing *other = &hall.bottles[kind + KINDS * i];
      if (other->mesh != hall.held)
        put_home(other);
    }
  obs_museum_sound_button(false, (float[]){t->home[0], 0.6f, MACHINE_Z});
}

/// The press

#define PRESS_X -11.35f
#define PRESS_Z -1.45f
#define ANVIL 0.86f
#define REST_Y 1.62f /* underside of the piston, up */
#define SAMPLE 0.22f
#define MOST_FORCE 4.0e6f
static const Stuff *const KINDS_OF[SAMPLES] = {&GLASS, &ROCK, &WOOD, &STEEL, &GOLD};

bool obs_hall_sample_lit(int kind);
static void build_press_button(void);
static void build_press(void) {
  const float x = PRESS_X, z = PRESS_Z;
  static const float paint[3] = {0.86f, 0.62f, 0.12f};
  raw(x - 0.52f, 0.0f, z - 0.34f, x + 0.52f, 0.70f, z + 0.34f);
  (void)part(x - 0.30f, 0.70f, z - 0.26f, x + 0.30f, ANVIL, z + 0.26f, STEEL.color, 0.35f,
             OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  for (int i = -1; i <= 1; i += 2)
    (void)part(x + 0.42f * (float)i - 0.07f, 0.70f, z - 0.12f, x + 0.42f * (float)i + 0.07f,
               2.05f, z + 0.12f, paint, 0.4f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  (void)part(x - 0.55f, 2.05f, z - 0.22f, x + 0.55f, 2.50f, z + 0.22f, paint, 0.4f,
             OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  hall.dial = obs_build_box((float[]){x, 2.275f, z + 0.225f}, (float[]){0.62f, 0.24f, 0.02f},
                            NULL, (float[]){0.05f, 0.05f, 0.06f}, 0.2f, OBS_FINISH_PLAIN);
  hall.piston = obs_build_box((float[]){x, REST_Y + 0.36f, z}, (float[]){0.30f, 0.72f, 0.30f},
                              NULL, STEEL.color, 0.3f, OBS_FINISH_STEEL);
  if (hall.piston != SIZE_MAX) {
    scene->meshes.items[hall.piston].metallicFactor = 1.0f;
    physics_mesh_attach_box(&scene->meshes.items[hall.piston], (float[]){0.15f, 0.36f, 0.15f},
                            OBS_SURFACE_METAL);
  }
  hall.piston_y = REST_Y;
  build_press_button();
  for (int i = 0; i < SAMPLES; ++i) {
    make_box(&hall.samples[i], KINDS_OF[i], (float[]){x, ANVIL + SAMPLE / 2 + 0.002f, z},
             (float[]){SAMPLE, SAMPLE, SAMPLE}, 0.0f, 40, i != 4);
    if (i)
      hide(&hall.samples[i]);
  }
}

static const char *const PRESS_NAME = "PRESS";
static void press_it(int unused) { (void)unused; obs_hall_sample(SAMPLES); }
static bool pressing(int unused) { (void)unused; return obs_hall_sample_lit(SAMPLES); }

/* Where one looks for it: on the machine, and on what lies in it. */
static void build_press_button(void) {
  const ObsPanelButton button = {PRESS_NAME, press_it, pressing, 0};
  (void)obs_panel_add_big((float[]){PRESS_X, 0.44f, PRESS_Z + 0.345f}, (float[]){0, 0.12f, 1}, 0.075f,
                          (float[]){0.78f, 0.035f, 0.02f}, &button);
  (void)obs_panel_add_target((float[]){PRESS_X, ANVIL + 0.16f, PRESS_Z}, 0.20f, &button);
}

void obs_hall_sample(int kind) {
  if (kind >= SAMPLES) {
    /* What is crushed already is replaced; one button does it all. */
    const Mesh *m = mesh_of(&hall.samples[hall.sample]);
    const bool going = hall.press == SINKING || hall.press == PRESSING;
    if (!going && (!m || !m->visible || m->broken))
      put_home(&hall.samples[hall.sample]);
    hall.press = going ? RISING : SINKING;
    return;
  }
  for (int i = 0; i < SAMPLES; ++i)
    if (i != kind)
      hide(&hall.samples[i]);
  hall.sample = kind;
  put_home(&hall.samples[kind]);
  hall.press = RISING;
}

bool obs_hall_sample_lit(int kind) {
  return kind < SAMPLES ? hall.sample == kind : hall.press == SINKING || hall.press == PRESSING;
}

static void knock(const float at[3], float speed) {
  const ObsPbr steel = {.color = {0.56f, 0.57f, 0.58f}, .metallic = 1.0f, .roughness = 0.3f};
  const ObsBody head = {.matter = obs_matter_from_pbr(&steel, OBS_SURFACE_METAL),
                        .size = {0.3f, 0.7f, 0.3f}, .damping = 30.0f};
  const ObsGround on = {{head.matter, {0.6f, 0.5f, 0.16f}, 0.0f, 25.0f}, OBS_SURFACE_METAL};
  obs_museum_sound_hit(&on, &head, speed, at);
}

static void update_press(float dt) {
  if (hall.piston >= scene->meshes.count)
    return;
  const Thing *t = &hall.samples[hall.sample];
  const Mesh *sample = mesh_of(t);
  const bool there = sample && sample->visible && !sample->broken;
  const float stop = there ? ANVIL + SAMPLE + 0.002f : ANVIL + 0.05f;
  const float before = hall.piston_y;
  const float at[3] = {PRESS_X, stop, PRESS_Z};
  switch (hall.press) {
  case RESTING: break;
  case SINKING:
    hall.force = 0.0f;
    hall.piston_y -= 0.42f * dt;
    if (hall.piston_y <= stop) {
      hall.piston_y = stop;
      hall.press = PRESSING;
      hall.hold = 0.0f;
      hall.force = there ? 2.0e3f : 0.0f;
      knock(at, 0.8f);
    }
    break;
  case PRESSING:
    hall.hold += dt;
    if (!there) { /* gone: down onto the steel */
      hall.piston_y = fmaxf(hall.piston_y - 2.4f * dt, stop);
      if (hall.piston_y != before && hall.piston_y == stop)
        knock(at, 3.0f);
      if (hall.hold > 1.2f)
        hall.press = RISING;
      break;
    }
    hall.force = fminf(hall.force * expf(1.45f * dt), MOST_FORCE);
    if (obs_shatter_press(t->mesh, hall.force))
      hall.hold = 0.0f;
    else if (hall.force >= MOST_FORCE && hall.hold > 7.0f)
      hall.press = RISING; /* the press gives in */
    break;
  case RISING:
    hall.piston_y = fminf(hall.piston_y + 0.5f * dt, REST_Y);
    if (hall.piston_y >= REST_Y)
      hall.press = RESTING;
    break;
  }
  if (hall.press == RESTING && hall.force == 0.0f)
    snprintf(hall.sign, sizeof(hall.sign), "%s", KINDS_OF[hall.sample]->name);
  else if (hall.force >= 1.0e6f)
    snprintf(hall.sign, sizeof(hall.sign), "%.1f MN", (double)hall.force / 1e6);
  else
    snprintf(hall.sign, sizeof(hall.sign), "%.0f kN", (double)hall.force / 1e3);
  if (hall.press == RESTING)
    hall.force = 0.0f;
  if (hall.piston_y == before)
    return;
  Mesh *m = &scene->meshes.items[hall.piston];
  m->model[3][1] = m->local_transform[3][1] = hall.piston_y + 0.36f;
  physics_set_transform(m);
  markMeshDirty(&context, (uint32_t)hall.piston);
}

const char *obs_hall_sign(float at[3]) {
  memcpy(at, (float[]){PRESS_X, 2.235f, PRESS_Z + 0.238f}, 3 * sizeof(float));
  return hall.sign;
}

/// Weights

#define SHELF_X -15.6f
#define SHELF_Z 10.9f
#define SHELF_Y 0.82f

static void build_weights(void) {
  const float x = SHELF_X, z = SHELF_Z;
  for (int i = -1; i <= 1; i += 2)
    raw(x + 0.47f * (float)i - 0.06f, 0.0f, z - 0.26f, x + 0.47f * (float)i + 0.06f, SHELF_Y,
        z + 0.26f);
  for (int i = 0; i < 2; ++i) {
    const float thick = i ? 0.012f : 0.006f;
    make_box(&hall.shelf[i], &GLASS, (float[]){x, SHELF_Y + thick / 2 + 0.001f, z},
             (float[]){0.98f, thick, 0.46f}, 0.0f, 40, true);
  }
  hide(&hall.shelf[1]);
  static const float disc[][2] = {{0.0f, -0.034f},   {0.112f, -0.034f}, {0.116f, -0.030f},
                                  {0.116f, 0.030f},  {0.112f, 0.034f},  {0.0f, 0.034f}};
  hall.weight_hull = lathe_hull(disc, COUNT(disc));
  for (int i = 0; i < WEIGHTS; ++i) {
    const size_t mesh = obs_build_lathe(disc, COUNT(disc), 28);
    if (mesh != SIZE_MAX)
      wear(&scene->meshes.items[mesh], &(Stuff){"Weight", {0.36f, 0.37f, 0.39f}, 0.4f, 1, 0,
                                                OBS_SURFACE_METAL, OBS_FINISH_PLAIN});
    make(&hall.weights[i], mesh, &STEEL,
         (float[]){x + 0.95f + 0.27f * (float)(i % 2), 0.036f + 0.07f * (float)(i / 2), z},
         0.0f, 20.0f, hall.weight_hull, 0, false);
  }
}

void obs_hall_weight(int what) {
  if (what == 0) {
    if (hall.stacked >= WEIGHTS)
      return;
    /* Laid down, not dropped: it is the weight that shall count. */
    const float thick = hall.thick ? 0.012f : 0.006f;
    put(&hall.weights[WEIGHTS - 1 - hall.stacked],
        (float[]){SHELF_X, SHELF_Y + thick + 0.045f + 0.0705f * (float)hall.stacked, SHELF_Z},
        0.0f);
    ++hall.stacked;
    return;
  }
  if (what == 2)
    hall.thick = !hall.thick;
  hall.stacked = 0;
  for (int i = 0; i < WEIGHTS; ++i)
    put_home(&hall.weights[i]);
  hide(&hall.shelf[!hall.thick]);
  put_home(&hall.shelf[hall.thick]);
}

bool obs_hall_weight_lit(int what) { return what == 2 && hall.thick; }

void obs_hall_exhibit(ObsHallExhibit which) {
  switch (which) {
  case OBS_HALL_ARENA: build_arena(); break;
  case OBS_HALL_BOTTLES: build_bottles(); break;
  case OBS_HALL_PRESS: build_press(); break;
  case OBS_HALL_WEIGHTS: build_weights(); break;
  }
}

/// Hands

#define ARM 2.6f
#define STRONG 30.0f /* kg */

static bool liftable(const Mesh *m) {
  return m->mass > 0.0f && m->mass <= STRONG && !m->broken && m->visible &&
         physics_mesh_is_present(m);
}

/* What is looked at, or else what is nearly looked at: bottles are slender. */
static size_t in_reach(const float eye[3], const float aim[3]) {
  uint32_t id = 0;
  ObsSurface surface;
  float clear = ARM, hit[3];
  if (physics_raycast_body(eye, aim, ARM, &id, &surface))
    (void)physics_raycast(eye, aim, ARM, &clear, hit);
  size_t best = SIZE_MAX;
  float least = 0.12f;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    if (!m->physics_body_id || m->mass <= 0.0f)
      continue;
    if (m->physics_body_id == id)
      return liftable(m) ? i : SIZE_MAX;
    vec3 to;
    glm_vec3_sub((float *)m->model[3], (float *)eye, to);
    const float along = glm_vec3_dot(to, (float *)aim);
    if (along < 0.2f || along > clear + 0.25f)
      continue;
    const float beside = sqrtf(fmaxf(glm_vec3_norm2(to) - along * along, 0.0f));
    if (beside < least && liftable(m)) {
      least = beside;
      best = i;
    }
  }
  return best;
}

void obs_hall_let_go(void) {
  if (hall.held < scene->meshes.count)
    (void)physics_mesh_set_gravity_factor(&scene->meshes.items[hall.held], 1.0f);
  hall.held = SIZE_MAX;
}

bool obs_hall_click(const float eye[3], const float aim[3]) {
  if (hall.held < scene->meshes.count) {
    Mesh *m = &scene->meshes.items[hall.held];
    const float speed = 12.0f / (1.0f + m->mass / 14.0f);
    obs_hall_let_go();
    (void)physics_mesh_set_motion_quality(m, 1);
    (void)physics_mesh_set_velocity(
        m, false, (float[]){aim[0] * speed, aim[1] * speed + 0.6f, aim[2] * speed});
    (void)physics_mesh_set_velocity(m, true, (float[]){-5.0f * aim[2], 0.5f, 5.0f * aim[0]});
    obs_museum_sound_throw(speed, 0.2f);
    return true;
  }
  const size_t mesh = in_reach(eye, aim);
  if (mesh == SIZE_MAX)
    return false;
  hall.held = mesh;
  (void)physics_mesh_set_gravity_factor(&scene->meshes.items[mesh], 0.0f);
  return true;
}

const char *obs_hall_hint(void) { return hall.hint; }

static void carry(const float eye[3], const float aim[3], float dt) {
  hall.hint = hall.held < scene->meshes.count ? NULL
              : in_reach(eye, aim) != SIZE_MAX ? "Pick up" : NULL;
  if (hall.held >= scene->meshes.count)
    return;
  Mesh *m = &scene->meshes.items[hall.held];
  if (m->broken || !physics_mesh_is_present(m)) {
    hall.held = SIZE_MAX;
    return;
  }
  /* A little to the right and below, as hands are. */
  vec3 right, up, want;
  glm_vec3_crossn((float *)aim, (vec3){0, 1, 0}, right);
  glm_vec3_cross(right, (float *)aim, up);
  glm_vec3_copy((float *)eye, want);
  glm_vec3_muladds((float *)aim, 0.82f, want);
  glm_vec3_muladds(right, 0.22f, want);
  glm_vec3_muladds(up, -0.24f, want);
  glm_vec3_sub(want, m->model[3], want);
  if (glm_vec3_norm(want) > ARM + 0.8f) { /* torn away by something */
    obs_hall_let_go();
    return;
  }
  glm_vec3_scale(want, fminf(14.0f, 0.8f / fmaxf(dt, 0.004f)), want);
  const float fast = glm_vec3_norm(want);
  if (fast > 9.0f)
    glm_vec3_scale(want, 9.0f / fast, want);
  (void)physics_mesh_set_velocity(m, false, want);
  /* Upright again, gently. */
  vec3 lean;
  vec3 top;
  glm_vec3_normalize_to(m->model[1], top);
  glm_vec3_cross(top, (vec3){0, 1, 0}, lean);
  glm_vec3_scale(lean, 8.0f, lean);
  (void)physics_mesh_set_velocity(m, true, lean);
}

/// What is heard

static const Mesh *owner_of(uint32_t body) {
  for (size_t i = 0; i < scene->meshes.count; ++i)
    if (scene->meshes.items[i].physics_body_id == body)
      return &scene->meshes.items[i];
  return NULL;
}

static bool mine(const Mesh *m) {
  if (!m)
    return false;
  if (m->shard_of)
    return true;
  const size_t at = (size_t)(m - scene->meshes.items);
  const Thing *lists[] = {hall.targets, &hall.ball, hall.bottles, hall.weights};
  static const int counts[] = {TARGETS, 1, BOTTLES, WEIGHTS};
  for (int l = 0; l < 4; ++l)
    for (int i = 0; i < counts[l]; ++i)
      if (lists[l][i].mesh == at)
        return true;
  return false;
}

/* Everything that lands within one frame makes one sound. */
static void listen_to(float dt) {
  ObsShatterEvent broke;
  while (obs_shatter_poll(&broke))
    obs_museum_sound_shatter(&broke);
  hall.quiet = fmaxf(hall.quiet - dt, 0.0f);
  const PhysicsImpact *impacts;
  const size_t count = physics_impacts(&impacts);
  if (!count || hall.quiet > 0.0f)
    return;
  const PhysicsImpact *loud[OBS_FOLEY_LANDINGS];
  float energies[OBS_FOLEY_LANDINGS];
  uint32_t n = 0;
  for (size_t i = 0; i < count; ++i) {
    const float energy = physics_impact_energy(&impacts[i]);
    if (impacts[i].speed < 0.5f || energy < 2.0e-4f)
      continue;
    uint32_t k = n < OBS_FOLEY_LANDINGS ? n++ : OBS_FOLEY_LANDINGS;
    for (; k && energies[k - 1] < energy; --k)
      if (k < OBS_FOLEY_LANDINGS) {
        energies[k] = energies[k - 1];
        loud[k] = loud[k - 1];
      }
    if (k < OBS_FOLEY_LANDINGS) {
      energies[k] = energy;
      loud[k] = &impacts[i];
    }
  }
  ObsBody things[OBS_FOLEY_LANDINGS];
  float speeds[OBS_FOLEY_LANDINGS], at[3] = {0}, total = 0.0f;
  uint32_t heard = 0;
  ObsGround on = obs_foley_ground(OBS_SURFACE_STONE);
  for (uint32_t i = 0; i < n; ++i) {
    const int light = loud[i]->weighs[1] < loud[i]->weighs[0];
    const Mesh *a = owner_of(loud[i]->body[light]), *b = owner_of(loud[i]->body[!light]);
    if (!a || (!mine(a) && !mine(b)))
      continue;
    if (!heard && b)
      on = (ObsGround){obs_matter_of_mesh(b, physics_mesh_surface(b)),
                       physics_mesh_surface(b)};
    things[heard] = a->shard_of ? obs_shatter_body(a)
                                : obs_matter_of_mesh(a, physics_mesh_surface(a));
    speeds[heard++] = loud[i]->speed;
    for (int k = 0; k < 3; ++k)
      at[k] += loud[i]->at[k] * energies[i];
    total += energies[i];
  }
  if (!heard)
    return;
  for (int k = 0; k < 3; ++k)
    at[k] /= total;
  obs_museum_sound_landings(things, speeds, heard, &on, at);
  hall.quiet = 0.03f;
}

void obs_hall_update(const float eye[3], const float aim[3], float dt) {
  carry(eye, aim, dt);
  update_press(dt);
  listen_to(dt);
}

/// Editing

void obs_hall_link(ObsMeshLinks *links) {
  Thing *lists[] = {hall.panes, hall.targets, &hall.slab, &hall.ball, hall.bottles,
                    hall.samples, hall.shelf, hall.weights, hall.rails};
  static const int counts[] = {PANES, TARGETS, 1, 1, BOTTLES, SAMPLES, 2, WEIGHTS, RAILS};
  for (int l = 0; l < 9; ++l)
    for (int i = 0; i < counts[l]; ++i)
      (void)obs_mesh_links_add(links, scene, &lists[l][i].mesh);
  (void)obs_mesh_links_add(links, scene, &hall.piston);
  (void)obs_mesh_links_add(links, scene, &hall.dial);
}

void obs_hall_clear(void) {
  Thing *lists[] = {hall.panes, hall.targets, &hall.slab, &hall.ball, hall.samples,
                    hall.shelf, hall.rails};
  static const int counts[] = {PANES, TARGETS, 1, 1, SAMPLES, 2, RAILS};
  for (int l = 0; l < 7; ++l)
    for (int i = 0; i < counts[l]; ++i)
      if (lists[l][i].hull != hall.vase_hull)
        physics_hull_free(lists[l][i].hull);
  physics_hull_free(hall.vase_hull);
  physics_hull_free(hall.bottle_hull);
  physics_hull_free(hall.weight_hull);
  memset(&hall, 0, sizeof(hall));
  hall.held = hall.piston = hall.dial = SIZE_MAX;
}
