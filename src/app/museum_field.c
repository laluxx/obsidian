/// museum_field — a world that is one single shape: whatever is put there becomes part of it
#include "museum_field.h"
#include "context.h"
#include "field.h"
#include "field_gpu.h"
#include "museum_kit.h"
#include "museum_panel.h"
#include "physics.h"
#include "scene.h"
#include "sdf_world.h"
#include <cglm/cglm.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// Where things are

#define X OBS_FIELD_WORLD_X
/* Shapes of the scene come first and can be edited; then what visitors do, in
 * the order in which they do it; then what moves, which is on top of it all. */
#define HANDS 1024u
#define HANDS_END 3800u
#define MOVERS 3800u
#define TUNNELS 4
#define BORE_PARTS 8
#define BORE 1.35f
#define BORE_LONG 34.0f

#define HOPPERS 12
#define FLYING 10
#define LOOSE 14
#define PAST 4096 /* steps that can be taken back */

/* Ground for bodies: cubes of 16 x 16 x 16 coarse cells around the visitor. */
#define CELL 0.2f
#define CELLS 16
#define PIECE (CELL * CELLS)
#define ACROSS 9
#define UPRIGHT 7
#define WORKERS 4
#define JOBS 12

typedef struct {
  int at[3];
  bool known, dirty, waits;
  uint32_t body;
  uint64_t of; /* which edits it was made from */
} Piece;
typedef struct {
  enum { JOB_FREE, JOB_ASKED, JOB_TAKEN, JOB_DONE } state;
  int at[3];
  uint64_t of;
  uint32_t count, slots[OBS_FIELD_NEAR];
  ObsEdit edits[OBS_FIELD_NEAR];
  void *shape;
} Job;
typedef struct { uint32_t slot; bool had; ObsEdit was; } Step;

static struct {
  bool built, here;
  ObsField *field;
  float clock, door;
  uint32_t random;
  int land, crowd, hill_lamp; /* shapes of the scene */
  /* hand */
  ObsFieldHand hand;
  float size, soft, turn, held, say, dig_wait, back_wait;
  float last_dig[3];
  bool digging;
  uint32_t next; /* slot of the next thing done */
  Step past[PAST];
  uint32_t past_count, past_head;
  /* what moves */
  struct { float at[3], v[3], r, color[3], age; int kind; bool flies; } flying[FLYING];
  struct { void *body; float half, color[3], still, age; } loose[LOOSE];
  struct { float at[3], v[3], home[3], r, wait, squash, look, hue; bool sits; } hoppers[HOPPERS];
  struct { float at[3], look[2], open; } eye;
  struct { float at[3], angle, r; bool on; } hole;
  struct { float from[3], to[3], age, shut; bool on, through; } tunnels[TUNNELS]; /* shut: 0..1 behind */
  float safe[3]; /* where he last stood well */
  bool has_safe;
  /* ground */
  Piece pieces[UPRIGHT][ACROSS][ACROSS];
  uint64_t seen;
  Job jobs[JOBS];
  pthread_t workers[WORKERS];
  pthread_mutex_t lock;
  pthread_cond_t asked, done;
  bool stop;
  int worker_count;
} w = {.lock = PTHREAD_MUTEX_INITIALIZER, .asked = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER};

static float some(float a, float b) { return a + (b - a) * obs_random01(&w.random); }
const ObsField *obs_field_world_field(void) { return w.field; }

/// Shapes

static const float PALE[3] = {0.82f, 0.80f, 0.77f}, ROCK[3] = {0.58f, 0.37f, 0.22f}, VIOLET[3] = {0.32f, 0.07f, 0.72f};
static const float GOLD[3] = {0.95f, 0.55f, 0.12f};

static float ground(float x, float z) {
  const ObsEdit *land = w.land >= 0 ? obs_field_get(w.field, (uint32_t)w.land) : NULL;
  return land ? obs_field_land(land, x, z) : 0.0f;
}
/* A shape `up` over the bare hills, local x and z. */
static int32_t put(const char *name, int type, int op, float x, float up, float z, const float turn[4], const float size[4],
                   const float color[3], float soft, float rough) {
  const int32_t i = obs_sdf_world_add(name, type, op, (float[]){X + x, ground(X + x, z) + up, z}, turn, size, color, soft, rough);
  return i;
}
static void shine(int32_t i, const float color[3], float strength) {
  if (i < 0)
    return;
  for (int a = 0; a < 3; ++a)
    scene->sdfs[i].emissive[a] = color[a];
  scene->sdfs[i].emissiveStrength = strength;
}
static void about(float angle, float x, float y, float z, float q[4]) {
  glm_quatv(q, angle, (vec3){x, y, z});
}
/* Along y from a to b. */
static void between(const float a[3], const float b[3], float at[3], float q[4], float *half) {
  vec3 d = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float l = glm_vec3_norm(d);
  for (int k = 0; k < 3; ++k)
    at[k] = 0.5f * (a[k] + b[k]);
  *half = 0.5f * l;
  if (l > 1e-5f) {
    glm_vec3_scale(d, 1.0f / l, d);
    glm_quat_from_vecs((vec3){0, 1, 0}, d, q);
  } else
    memcpy(q, (float[]){0, 0, 0, 1}, 4 * sizeof(float));
}
static int32_t rope(const char *name, int op, const float a[3], const float b[3], float r, const float color[3], float soft, float rough) {
  float at[3], q[4], half;
  between(a, b, at, q, &half);
  return obs_sdf_world_add(name, SDF_TYPE_CAPSULE, op, at, q, (float[]){r, half, 0, 0}, color, soft, rough);
}

static void build_land(void) {
  w.land = obs_sdf_world_add("Land", SDF_TYPE_LAND, SDF_OP_UNION, (float[]){X, 0, 0}, NULL, (float[]){0.011f, 13.0f, 3.4f, 0}, ROCK, 0, 0.82f);
  scene->sdfs[w.land].octaves = 6;
  (void)obs_sdf_world_sync(w.field);
  scene->sdfs[w.land].inverseTransform[3][1] = ground(X, -5.0f); /* one comes in at the height of the museum */
  (void)obs_sdf_world_sync(w.field);
}

static void build_arrival(void) {
  w.door = ground(X, -5.0f) + 0.35f;
  /* A floor that the land has grown over, and room for the corridor. */
  (void)obs_sdf_world_add("Terrace", SDF_TYPE_CYLINDER, SDF_OP_SMOOTH_UNION, (float[]){X, w.door - 1.45f, -5.2f}, NULL, (float[]){7.4f, 1.42f, 0.25f, 0}, PALE, 1.8f, 0.55f);
  (void)obs_sdf_world_add("Clearing", SDF_TYPE_BOX, SDF_OP_SMOOTH_SUBTRACT, (float[]){X, w.door + 5.0f, -1.0f}, NULL, (float[]){6.5f, 5.0f, 9.0f, 2.0f}, ROCK, 1.6f, 0.8f);
  (void)obs_sdf_world_add("Bed of the corridor", SDF_TYPE_BOX, SDF_OP_UNION, (float[]){X, w.door - 1.2f, 3.6f}, NULL, (float[]){1.8f, 1.16f, 4.2f, 0.1f}, PALE, 0, 0.7f);
}

/* A thread of light in the ground leads from one thing to the next. */
static void build_path(void) {
  static const float way[][2] = {{0, -11}, {3, -20}, {-4, -31}, {-14, -42}, {-26, -50}, {-36, -62}, {-34, -78}, {-20, -92},
                                 {0, -98}, {20, -92}, {36, -80}, {44, -64}, {38, -46}, {24, -32}, {10, -20}};
  const int n = (int)(sizeof(way) / sizeof(way[0]));
  for (int i = 0; i + 1 < n; ++i)
    for (int k = 0; k < 3; ++k) { /* it follows the hills */
      const float s = (float)k / 3.0f, t = (float)(k + 1) / 3.0f;
      const float x0 = way[i][0] + (way[i + 1][0] - way[i][0]) * s, z0 = way[i][1] + (way[i + 1][1] - way[i][1]) * s;
      const float x1 = way[i][0] + (way[i + 1][0] - way[i][0]) * t, z1 = way[i][1] + (way[i + 1][1] - way[i][1]) * t;
      float color[3];
      obs_hue(((float)i + s) / (float)n, color);
      const int32_t at = rope("Thread", SDF_OP_STAIN, (float[]){X + x0, ground(X + x0, z0) + 0.2f, z0}, (float[]){X + x1, ground(X + x1, z1) + 0.2f, z1}, 0.55f, color, 0.35f, 0.3f);
      if (at >= 0)
        scene->sdfs[at].size[0] = 1.1f;
      shine(at, color, 1.6f);
    }
  /* Rings along the first of it, sunk to their middle. */
  for (int i = 0; i < 6; ++i) {
    float q[4], color[3];
    const float x = way[i][0], z = way[i][1], turn = atan2f(way[i + 1][0] - x, way[i + 1][1] - z);
    versor up, round;
    glm_quatv(up, GLM_PI_2f, (vec3){1, 0, 0});
    glm_quatv(round, turn, (vec3){0, 1, 0});
    glm_quat_mul(round, up, q);
    obs_hue(0.90f + 0.05f * (float)i, color);
    for (int a = 0; a < 3; ++a)
      color[a] = 0.25f * PALE[a] + 0.7f * color[a];
    (void)put("Arch", SDF_TYPE_RING, SDF_OP_SMOOTH_UNION, x, 0.8f, z, q, (float[]){4.2f + 0.35f * (float)i, 0.42f + 0.05f * (float)i, 0, 0}, color, 1.2f, 0.4f);
  }
}

static void build_valley(void) {
  w.crowd = put("The crowd", SDF_TYPE_THINGS, SDF_OP_SMOOTH_UNION, 0, 0, -118.0f, NULL, (float[]){96.0f, 2.35f, 0.42f, 0.13f}, PALE, 0.28f, 0.6f);
  shine(w.crowd, (float[]){0.86f, 0.05f, 0.03f}, 1.0f);
  float q[4];
  about(0.6f, 0.5f, 0.8f, 0.3f, q);
  (void)put("Purple cube", SDF_TYPE_BOX, SDF_OP_SMOOTH_UNION, 13.0f, 1.8f, -27.0f, q, (float[]){3.0f, 3.0f, 3.0f, 0.12f}, VIOLET, 2.4f, 0.42f);
  /* Towers that have grown, not been built. */
  static const float at[7][3] = {{-52, -30, 17}, {-60, -44, 26}, {-47, -57, 13}, {58, -28, 20}, {70, -48, 31}, {-70, -96, 34}, {62, -112, 28}};
  for (int i = 0; i < 7; ++i) {
    const float x = X + at[i][0], z = at[i][1], tall = at[i][2], y = ground(x, z);
    float color[3];
    obs_hue(0.42f + 0.06f * (float)i, color);
    for (int a = 0; a < 3; ++a)
      color[a] = 0.35f * PALE[a] + 0.5f * color[a];
    float from[3] = {x, y - 2.0f, z};
    const int parts = 4;
    for (int k = 0; k < parts; ++k) {
      const float to[3] = {from[0] + some(-2.4f, 2.4f), from[1] + tall / (float)parts, from[2] + some(-2.4f, 2.4f)};
      (void)rope("Tower", SDF_OP_SMOOTH_UNION, from, to, 2.3f - 0.42f * (float)k, color, 1.6f, 0.5f);
      memcpy(from, to, sizeof(from));
    }
    const int32_t tip = obs_sdf_world_add("Fruit", SDF_TYPE_SPHERE, SDF_OP_SMOOTH_UNION, from, NULL, (float[]){2.1f, 0, 0, 0}, GOLD, 0.9f, 0.3f);
    shine(tip, (float[]){1.0f, 0.55f, 0.15f}, 3.0f);
  }
}

/* Islands that drip, and a way up. */
static void build_islands(void) {
  static const float at[4][4] = {{-34, 15, -58, 5.2f}, {-22, 20, -66, 3.8f}, {-40, 25, -72, 6.4f}, {-26, 31, -80, 4.4f}};
  float before[3] = {0};
  for (int i = 0; i < 4; ++i) {
    const float x = X + at[i][0], z = at[i][2], r = at[i][3], y = w.door + at[i][1];
    (void)obs_sdf_world_add("Island", SDF_TYPE_CYLINDER, SDF_OP_SMOOTH_UNION, (float[]){x, y, z}, NULL, (float[]){r, 0.7f, 0.5f, 0}, (float[]){0.30f, 0.56f, 0.30f}, 0.8f, 0.8f);
    for (int k = 0; k < 5; ++k) { /* what hangs from it */
      const float a = 2.1f * (float)k + (float)i, d = k ? 0.55f * r : 0.0f, deep = r * some(0.7f, 1.5f) * (k ? 0.6f : 1.0f);
      (void)rope("Drip", SDF_OP_SMOOTH_UNION, (float[]){x + d * cosf(a), y - 0.6f, z + d * sinf(a)}, (float[]){x + 0.8f * d * cosf(a), y - deep, z + 0.8f * d * sinf(a)}, 0.30f * r * (k ? 0.6f : 1.0f), ROCK, 1.5f, 0.8f);
    }
    /* Steps lead there: from the ground, then from island to island. */
    float from[3] = {x + r + 9.0f, ground(x + r + 9.0f, z + 9.0f) + 0.2f, z + 9.0f};
    if (i)
      memcpy(from, before, sizeof(from));
    const float to[3] = {x + (i ? 0.0f : 0.7f * r), y + 0.6f, z + (i ? 0.0f : 0.7f * r)};
    const int steps = (int)ceilf((to[1] - from[1]) / 0.62f);
    for (int k = 1; k < steps; ++k) {
      const float t = (float)k / (float)steps, bend = 5.0f * sinf(GLM_PIf * t) * (i % 2 ? 1.0f : -1.0f);
      float color[3];
      obs_hue(t + 0.2f * (float)i, color);
      for (int a = 0; a < 3; ++a)
        color[a] = 0.5f * PALE[a] + 0.4f * color[a];
      (void)obs_sdf_world_add("Step", SDF_TYPE_CYLINDER, SDF_OP_SMOOTH_UNION, (float[]){from[0] + (to[0] - from[0]) * t + bend, from[1] + (to[1] - from[1]) * t, from[2] + (to[2] - from[2]) * t + bend * 0.6f}, NULL,
                              (float[]){0.85f, 0.16f, 0.12f, 0}, color, 0.35f, 0.5f);
    }
    memcpy(before, (float[]){x, y + 0.6f, z}, sizeof(before));
  }
}

/* Somebody large has been asleep here for so long that he is part of the hill. */
static void build_giant(void) {
  const float x = X + 40.0f, z = -62.0f, y = ground(x, z);
  static const float skin[3] = {0.72f, 0.42f, 0.34f};
#define PART(name, dx, dy, dz, r, soft) (void)obs_sdf_world_add(name, SDF_TYPE_SPHERE, SDF_OP_SMOOTH_UNION, (float[]){x + (dx), y + (dy), z + (dz)}, NULL, (float[]){r, 0, 0, 0}, skin, soft, 0.6f)
  PART("Giant's belly", 7.0f, 1.0f, -9.0f, 7.5f, 3.5f);
  PART("Giant's shoulder", 2.0f, 1.5f, -4.0f, 4.6f, 3.0f);
  PART("Giant's head", -3.0f, 1.8f, 3.0f, 4.4f, 1.6f);
  PART("Giant's cheek", -5.4f, 1.0f, 5.0f, 2.0f, 1.2f);
  PART("Giant's nose", -6.8f, 2.6f, 4.0f, 1.0f, 0.8f);
#undef PART
  (void)rope("Giant's arm", SDF_OP_SMOOTH_UNION, (float[]){x + 1.0f, y + 3.0f, z - 3.0f}, (float[]){x - 9.0f, y + 0.6f, z - 4.0f}, 1.5f, skin, 1.4f, 0.6f);
  for (int i = 0; i < 4; ++i)
    (void)rope("Giant's finger", SDF_OP_SMOOTH_UNION, (float[]){x - 9.0f, y + 0.7f, z - 4.0f + 0.7f * (float)(i - 1)}, (float[]){x - 12.4f + 0.3f * (float)(i * i), y - 0.1f, z - 4.0f + 1.15f * (float)(i - 1)}, 0.46f, skin, 0.4f, 0.6f);
  (void)rope("Giant's mouth", SDF_OP_SMOOTH_SUBTRACT, (float[]){x - 7.3f, y + 0.9f, z + 3.2f}, (float[]){x - 6.0f, y + 0.7f, z + 6.4f}, 0.22f, (float[]){0.3f, 0.08f, 0.08f}, 0.25f, 0.5f);
  memcpy(w.eye.at, (float[]){x - 5.9f, y + 4.3f, z + 5.0f}, sizeof(w.eye.at));
  (void)obs_sdf_world_add("Giant's socket", SDF_TYPE_SPHERE, SDF_OP_SMOOTH_SUBTRACT, w.eye.at, NULL, (float[]){1.05f, 0, 0, 0}, skin, 0.35f, 0.6f);
}

/* Under the hill: a way in, a hall, and what grows in the dark. */
static void build_cave(void) {
  const float x = X - 14.0f, z = -30.0f;
  float at[3] = {x + 4.0f, ground(x + 4.0f, z + 6.0f) + 1.0f, z + 6.0f};
  static const float bend[7][3] = {{-3, -2.0f, -4}, {-4, -3.0f, -3}, {-5, -3.0f, 1}, {-4, -2.6f, 5}, {1, -2.2f, 6}, {6, -1.6f, 4}, {7, -1.0f, -2}};
  for (int i = 0; i < 7; ++i) {
    const float to[3] = {at[0] + bend[i][0], at[1] + bend[i][1], at[2] + bend[i][2]};
    (void)rope("Tunnel", SDF_OP_SMOOTH_SUBTRACT, at, to, 1.55f, ROCK, 0.7f, 0.8f);
    memcpy(at, to, sizeof(at));
  }
  at[0] += 6.0f;
  at[1] += 1.6f;
  (void)obs_sdf_world_add("Hall under the hill", SDF_TYPE_SPHERE, SDF_OP_SMOOTH_SUBTRACT, at, NULL, (float[]){7.0f, 0, 0, 0}, ROCK, 1.4f, 0.8f);
  (void)obs_sdf_world_add("Floor of the hall", SDF_TYPE_BOX, SDF_OP_SMOOTH_UNION, (float[]){at[0], at[1] - 6.4f, at[2]}, NULL, (float[]){6.5f, 2.6f, 6.5f, 0.8f}, ROCK, 1.6f, 0.7f);
  memcpy(w.hole.at, at, sizeof(at)); /* for the light in there */
  for (int i = 0; i < 26; ++i) {
    const float a = 2.39996f * (float)i, up = -0.45f + 1.35f * (float)i / 25.0f, flat = sqrtf(fmaxf(1.0f - up * up, 0.0f));
    const float n[3] = {flat * cosf(a), up, flat * sinf(a)};
    const float from[3] = {at[0] + 7.4f * n[0], at[1] + 7.4f * n[1], at[2] + 7.4f * n[2]}, l = some(1.0f, 2.6f);
    const float to[3] = {from[0] - l * n[0] + some(-0.5f, 0.5f), from[1] - l * n[1], from[2] - l * n[2] + some(-0.5f, 0.5f)};
    float color[3];
    obs_hue(0.45f + 0.35f * (float)i / 25.0f, color);
    const int32_t c = rope("Crystal", SDF_OP_SMOOTH_UNION, from, to, some(0.16f, 0.34f), color, 0.25f, 0.12f);
    shine(c, color, 5.0f);
  }
}

static void build_movers(void) {
  for (int i = 0; i < HOPPERS; ++i) {
    const float a = 2.39996f * (float)i, d = 7.0f + 2.4f * (float)i;
    float *at = w.hoppers[i].at;
    at[0] = X + d * cosf(a) * 0.8f;
    at[2] = -24.0f + d * sinf(a);
    at[1] = ground(at[0], at[2]) + 3.0f;
    memcpy(w.hoppers[i].home, at, 3 * sizeof(float));
    w.hoppers[i].r = some(0.26f, 0.50f);
    w.hoppers[i].wait = some(0.5f, 4.0f);
    w.hoppers[i].hue = some(0.0f, 1.0f);
    w.hoppers[i].squash = 1.0f;
  }
}

void obs_field_world_build(void) {
  obs_field_world_clear();
  w.field = obs_field_open();
  if (!w.field)
    return;
  w.random = 5u;
  w.land = w.crowd = -1;
  w.size = 0.34f;
  w.soft = 0.5f;
  w.next = HANDS;
  w.turn = 0.93f;
  const int32_t first = scene->tree.count;
  build_land();
  build_arrival();
  build_path();
  build_valley();
  build_islands();
  build_giant();
  build_cave();
  scene_tree_group(&scene->tree, "The soft world", first);
  build_movers();
  (void)obs_sdf_world_sync(w.field);
  w.built = true;
}
float obs_field_world_door(void) { return w.door; }

/// Ground

/* What a piece is made of, as one number: when that stays, so does the piece. */
static uint64_t digest(const Job *j) {
  uint64_t h = 1469598103934665603ull ^ j->count;
  const uint32_t *words = (const uint32_t *)j->edits;
  for (size_t i = 0; i < j->count * sizeof(ObsEdit) / 4; ++i)
    h = (h ^ words[i]) * 1099511628211ull;
  return h | 1u;
}

static void gather(const int at[3], Job *j) {
  float low[3], high[3];
  for (int k = 0; k < 3; ++k) {
    low[k] = (float)at[k] * PIECE - 2.0f * CELL;
    high[k] = low[k] + PIECE + 4.0f * CELL;
  }
  memcpy(j->at, at, sizeof(j->at));
  j->shape = NULL;
  j->count = obs_field_gather(w.field, low, high, false, j->slots, OBS_FIELD_NEAR);
  for (uint32_t i = 0; i < j->count; ++i)
    j->edits[i] = *obs_field_get(w.field, j->slots[i]);
  j->of = digest(j);
}

static void work_out(Job *j) {
  const ObsEdit *edits[OBS_FIELD_NEAR];
  for (uint32_t i = 0; i < j->count; ++i)
    edits[i] = &j->edits[i];
  const float from[3] = {(float)j->at[0] * PIECE, (float)j->at[1] * PIECE, (float)j->at[2] * PIECE};
  /* Most of them are all air or all stone. */
  ObsFieldAt middle;
  obs_field_eval(edits, j->slots, j->count, (float[]){from[0] + 0.5f * PIECE, from[1] + 0.5f * PIECE, from[2] + 0.5f * PIECE}, CELL, &middle);
  if (!j->count || fabsf(middle.d) > 1.15f * PIECE)
    return;
  ObsFieldMesh mesh;
  if (obs_field_mesh(edits, j->slots, j->count, from, CELL, CELLS, &mesh) && mesh.index_count)
    j->shape = physics_mesh_shape_create((const float(*)[3])mesh.points, mesh.point_count, mesh.indices, mesh.index_count);
  free(mesh.points);
  free(mesh.indices);
}

static void *worker(void *unused) {
  (void)unused;
  pthread_mutex_lock(&w.lock);
  while (!w.stop) {
    Job *mine = NULL;
    for (int i = 0; i < JOBS && !mine; ++i)
      if (w.jobs[i].state == JOB_ASKED)
        mine = &w.jobs[i];
    if (!mine) {
      pthread_cond_wait(&w.asked, &w.lock);
      continue;
    }
    mine->state = JOB_TAKEN;
    pthread_mutex_unlock(&w.lock);
    work_out(mine);
    pthread_mutex_lock(&w.lock);
    mine->state = JOB_DONE;
    pthread_cond_broadcast(&w.done);
  }
  pthread_mutex_unlock(&w.lock);
  return NULL;
}

static int wrap(int a, int n) { return (a % n + n) % n; }
static Piece *piece_of(const int at[3]) { return &w.pieces[wrap(at[1], UPRIGHT)][wrap(at[2], ACROSS)][wrap(at[0], ACROSS)]; }
static void piece_at(const float p[3], int at[3]) {
  for (int k = 0; k < 3; ++k)
    at[k] = (int)floorf(p[k] / PIECE);
}
static bool same(const int a[3], const int b[3]) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

static void stand(Piece *p, void *shape, uint64_t of) {
  physics_static_shape_remove(p->body);
  p->body = shape ? physics_static_shape_add(shape, OBS_SURFACE_GRAVEL) : 0;
  p->of = of;
  p->known = true;
}

static void collect(void) { /* what the workers have finished */
  pthread_mutex_lock(&w.lock);
  for (int i = 0; i < JOBS; ++i) {
    Job *j = &w.jobs[i];
    if (j->state != JOB_DONE)
      continue;
    Piece *p = piece_of(j->at);
    if (same(p->at, j->at)) {
      p->waits = false;
      stand(p, j->shape, j->of);
    } else
      physics_mesh_shape_free(j->shape);
    j->shape = NULL;
    j->state = JOB_FREE;
  }
  pthread_mutex_unlock(&w.lock);
}

static void notice_changes(void) {
  static ObsFieldBox boxes[512];
  bool everything;
  const uint32_t n = obs_field_changes(w.field, &w.seen, boxes, 512, &everything);
  if (!n && !everything)
    return;
  for (int y = 0; y < UPRIGHT; ++y)
    for (int z = 0; z < ACROSS; ++z)
      for (int x = 0; x < ACROSS; ++x) {
        Piece *p = &w.pieces[y][z][x];
        bool hit = everything;
        for (uint32_t i = 0; !hit && i < n; ++i) {
          hit = true;
          for (int k = 0; hit && k < 3; ++k)
            hit = boxes[i].high[k] >= (float)p->at[k] * PIECE - CELL && boxes[i].low[k] <= (float)(p->at[k] + 1) * PIECE + CELL;
        }
        p->dirty |= hit;
      }
}

/* Asks for what is missing around a point, the nearest first. */
static void lay_ground(const float at[3]) {
  collect();
  notice_changes();
  int middle[3];
  piece_at(at, middle);
  int room = 0;
  pthread_mutex_lock(&w.lock);
  Job *free_jobs[JOBS];
  for (int i = 0; i < JOBS; ++i)
    if (w.jobs[i].state == JOB_FREE)
      free_jobs[room++] = &w.jobs[i];
  pthread_mutex_unlock(&w.lock);
  bool any = false;
  for (int ring = 0; ring <= ACROSS / 2 && room; ++ring)
    for (int y = -(UPRIGHT / 2); y <= UPRIGHT / 2 && room; ++y)
      for (int z = -ring; z <= ring && room; ++z)
        for (int x = -ring; x <= ring && room; ++x) {
          const int far = abs(x) > abs(z) ? abs(x) : abs(z);
          if ((far > abs(y) ? far : abs(y)) != ring)
            continue;
          const int here[3] = {middle[0] + x, middle[1] + y, middle[2] + z};
          Piece *p = piece_of(here);
          if (!same(p->at, here)) { /* it came round from the other side */
            stand(p, NULL, 0);
            *p = (Piece){.at = {here[0], here[1], here[2]}, .dirty = true};
          }
          if (!p->dirty || p->waits)
            continue;
          Job *j = free_jobs[room - 1];
          gather(here, j);
          p->dirty = false;
          if (p->known && p->of == j->of)
            continue;
          --room;
          p->waits = true;
          any = true;
          pthread_mutex_lock(&w.lock);
          j->state = JOB_ASKED;
          pthread_mutex_unlock(&w.lock);
        }
  if (any)
    pthread_cond_broadcast(&w.asked);
}

static bool stands(const float p[3]) {
  int at[3];
  piece_at(p, at);
  const Piece *k = piece_of(at);
  return same(k->at, at) && k->known;
}

void obs_field_world_ready(const float feet[3]) {
  if (!w.built)
    return;
  /* The eight pieces he could touch, now and on this thread. */
  static Job now;
  notice_changes();
  collect();
  for (int i = 0; i < 8; ++i) {
    int at[3];
    piece_at((float[]){feet[0] + (i & 1 ? 0.6f : -0.6f), feet[1] + (i & 2 ? 2.0f : -0.6f), feet[2] + (i & 4 ? 0.6f : -0.6f)}, at);
    Piece *p = piece_of(at);
    if (same(p->at, at) && p->known)
      continue; /* a little old is good enough */
    if (!same(p->at, at)) {
      stand(p, NULL, 0);
      *p = (Piece){.at = {at[0], at[1], at[2]}};
    }
    gather(at, &now);
    work_out(&now);
    stand(p, now.shape, now.of);
    p->dirty = p->waits = false;
  }
}

static void start_workers(void) {
  for (; w.worker_count < WORKERS; ++w.worker_count)
    if (pthread_create(&w.workers[w.worker_count], NULL, worker, NULL))
      break;
}
int obs_field_world_pieces(void) {
  int n = 0;
  for (int i = 0; i < UPRIGHT * ACROSS * ACROSS; ++i)
    n += (&w.pieces[0][0][0])[i].body != 0;
  return n;
}

void obs_field_world_clear(void) {
  pthread_mutex_lock(&w.lock);
  w.stop = true;
  pthread_cond_broadcast(&w.asked);
  pthread_mutex_unlock(&w.lock);
  for (int i = 0; i < w.worker_count; ++i)
    pthread_join(w.workers[i], NULL);
  for (int i = 0; i < JOBS; ++i)
    physics_mesh_shape_free(w.jobs[i].shape);
  if (w.built) {
    obs_field_gpu_show(NULL, NULL);
    for (int i = 0; i < UPRIGHT * ACROSS * ACROSS; ++i)
      physics_static_shape_remove((&w.pieces[0][0][0])[i].body);
    for (int i = 0; i < LOOSE; ++i)
      if (w.loose[i].body)
        (void)physics_body_destroy(w.loose[i].body);
  }
  obs_field_close(w.field);
  /* The lock and its signals are left as they are. */
  const size_t from = offsetof(typeof(w), built), till = offsetof(typeof(w), lock);
  memset((char *)&w + from, 0, till - from);
  w.stop = false;
  w.worker_count = 0;
}

/// Asking

/* What one can stand on: without the creatures. */
static void solid_at(const float p[3], float reach, ObsFieldAt *at) {
  uint32_t slots[OBS_FIELD_NEAR];
  const ObsEdit *edits[OBS_FIELD_NEAR];
  float low[3], high[3];
  for (int k = 0; k < 3; ++k) {
    low[k] = p[k] - reach;
    high[k] = p[k] + reach;
  }
  const uint32_t n = obs_field_gather(w.field, low, high, false, slots, OBS_FIELD_NEAR);
  for (uint32_t i = 0; i < n; ++i)
    edits[i] = obs_field_get(w.field, slots[i]);
  obs_field_eval(edits, slots, n, p, 0.0f, at);
  at->d = fminf(at->d, reach);
}
static void start_bore(const ObsFieldActs *a);

/// What visitors do

static void remember(uint32_t slot) {
  Step *s = &w.past[w.past_head];
  const ObsEdit *was = obs_field_get(w.field, slot);
  *s = (Step){.slot = slot, .had = was != NULL};
  if (was)
    s->was = *was;
  w.past_head = (w.past_head + 1) % PAST;
  w.past_count = w.past_count < PAST ? w.past_count + 1 : PAST;
}

/* Now it is part of the world, for good; or until it is taken back. */
static void keep(const ObsEdit *e) {
  /* Where a hundred things meet in one place, the oldest of them goes. */
  float low[3], high[3];
  uint32_t near[OBS_FIELD_NEAR];
  if (obs_edit_bounds(e, low, high)) {
    const uint32_t n = obs_field_gather(w.field, low, high, false, near, OBS_FIELD_NEAR);
    for (uint32_t i = 0; n > OBS_FIELD_NEAR - 24 && i < n; ++i)
      if (near[i] >= HANDS && near[i] < HANDS_END) {
        remember(near[i]);
        obs_field_set(w.field, near[i], NULL);
        break;
      }
  }
  remember(w.next);
  obs_field_set(w.field, w.next, e);
  if (++w.next == HANDS_END)
    w.next = HANDS;
}

static bool take_back(void) {
  if (!w.past_count)
    return false;
  w.past_head = (w.past_head + PAST - 1) % PAST;
  --w.past_count;
  const Step *s = &w.past[w.past_head];
  obs_field_set(w.field, s->slot, s->had ? &s->was : NULL);
  if (!s->had)
    w.next = s->slot;
  return true;
}
int obs_field_world_edits(void) {
  int n = 0;
  for (uint32_t i = HANDS; i < HANDS_END; ++i)
    n += obs_field_get(w.field, i) != NULL;
  return n;
}

static void color_now(float out[3]) {
  obs_hue(w.turn, out);
  for (int a = 0; a < 3; ++a)
    out[a] = 0.04f + 0.86f * out[a];
}
/* Everything that sticks sings; higher where it is high up. */
static void sing(const float at[3], float r, float force) {
  static const int scale[5] = {0, 2, 4, 7, 9};
  const int step = (int)floorf(0.8f * (at[1] - w.door)) + (int)(4.0f / fmaxf(r * 4.0f, 0.5f));
  const int octave = (int)floorf((float)step / 5.0f);
  const float hz = 146.83f * exp2f((float)(scale[wrap(step, 5)]) / 12.0f + fminf(fmaxf((float)octave, -2.0f), 3.0f));
  obs_museum_sound_string(hz, 0.55f * force, at);
  obs_museum_sound_drop(fminf(0.02f + 0.04f * r, 0.05f), 2.0f + 3.0f * force, at);
}

static void carve(const float a[3], const float b[3], float r, float soft) {
  float at[3], q[4], half;
  between(a, b, at, q, &half);
  ObsEdit e = obs_edit(OBS_EDIT_CAPSULE, OBS_EDIT_CUT, at, (float[]){r, half, 0, 0}, ROCK, soft);
  obs_edit_place(&e, at, q);
  keep(&e);
}

static void burst(const float at[3], float r) {
  ObsEdit e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_CUT, at, (float[]){r, 0, 0, 0}, ROCK, 0.5f);
  keep(&e);
  /* It leaves soot, still warm. */
  e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_STAIN, at, (float[]){1.12f * r, 0, 0, 0}, (float[]){0.05f, 0.045f, 0.05f}, 0.5f);
  e.rough = 0.9f;
  keep(&e);
  obs_museum_sound_call(OBS_CALL_THUNDER, 60.0f, 1.0f, at);
  for (int i = 0; i < HOPPERS; ++i) { /* and nobody near stays where he was */
    vec3 d;
    glm_vec3_sub(w.hoppers[i].at, (float *)at, d);
    const float away = glm_vec3_norm(d);
    if (away > 4.0f * r)
      continue;
    glm_vec3_scale(d, 9.0f / fmaxf(away, 0.5f), w.hoppers[i].v);
    w.hoppers[i].v[1] += 6.0f;
    w.hoppers[i].sits = false;
  }
}

static void let_fly(const ObsFieldActs *a, int kind, float speed) {
  int free = 0;
  for (int i = 0; i < FLYING; ++i) {
    if (!w.flying[i].flies) {
      free = i;
      break;
    }
    if (w.flying[i].age > w.flying[free].age)
      free = i;
  }
  for (int k = 0; k < 3; ++k) {
    w.flying[free].at[k] = a->eye[k] + a->aim[k] * (0.7f + w.size) - (k == 1 ? 0.18f : 0.0f);
    w.flying[free].v[k] = a->aim[k] * speed + (k == 1 ? 1.4f : 0.0f);
  }
  w.flying[free].r = w.size;
  w.flying[free].kind = kind;
  w.flying[free].age = 0.0f;
  w.flying[free].flies = true;
  color_now(w.flying[free].color);
  if (kind == OBS_HAND_BOMB)
    memcpy(w.flying[free].color, (float[]){0.03f, 0.03f, 0.035f}, sizeof(float[3]));
}

static void let_go_cube(const ObsFieldActs *a) {
  int free = 0;
  for (int i = 0; i < LOOSE; ++i) {
    if (!w.loose[i].body) {
      free = i;
      break;
    }
    if (w.loose[i].age > w.loose[free].age)
      free = i;
  }
  if (w.loose[free].body)
    return; /* all of them are still falling */
  const float h = 0.9f * w.size;
  float at[3], v[3];
  for (int k = 0; k < 3; ++k) {
    at[k] = a->eye[k] + a->aim[k] * (0.9f + 2.0f * h);
    v[k] = a->aim[k] * 7.0f + (k == 1 ? 1.5f : 0.0f);
  }
  void *body = physics_body_create(1, at, (float[]){h, h, h}, 900.0f * h * h * h * 8.0f, 0.8f, 0.15f);
  if (!body)
    return;
  (void)physics_body_set_velocity(body, v);
  w.loose[free].body = body;
  w.loose[free].half = h;
  w.loose[free].still = w.loose[free].age = 0.0f;
  color_now(w.loose[free].color);
}

static bool aim_at(const ObsFieldActs *a, float most, float *t, float n[3]) {
  ObsFieldAt at;
  return obs_field_ray(w.field, a->eye, a->aim, most, false, t, n, &at);
}

static void use_hand(const ObsFieldActs *a, float dt) {
  if (a->tool) {
    w.hand = (ObsFieldHand)wrap((int)w.hand + a->tool, OBS_HAND_COUNT);
    w.say = 3.0f;
    obs_museum_sound_notch((float)w.hand / OBS_HAND_COUNT, a->eye);
  }
  if (a->wheel != 0.0f) {
    w.size = glm_clamp(w.size * expf(0.12f * a->wheel), 0.12f, 2.6f);
    w.say = 2.5f;
  }
  w.held = a->hold && a->free ? w.held + dt : 0.0f;
  const bool stream = w.held > 0.32f;
  float t, n[3];
  switch (w.hand) {
  case OBS_HAND_CLAY:
  case OBS_HAND_BOMB:
    if (a->click && a->free) {
      let_fly(a, w.hand, w.hand == OBS_HAND_BOMB ? 15.0f : 13.0f);
      obs_museum_sound_throw(13.0f, w.size);
    } else if (stream && w.hand == OBS_HAND_CLAY && aim_at(a, 9.0f, &t, n)) { /* held down it draws */
      w.held = 0.32f - 0.07f;
      float at[3], color[3];
      for (int k = 0; k < 3; ++k)
        at[k] = a->eye[k] + a->aim[k] * t + n[k] * 0.35f * w.size;
      if (glm_vec3_distance(at, w.last_dig) > 0.35f * w.size) {
        color_now(color);
        const ObsEdit e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_MELT, at, (float[]){w.size, 0, 0, 0}, color, w.soft * w.size * 1.6f);
        keep(&e);
        memcpy(w.last_dig, at, sizeof(at));
        obs_museum_sound_drop(0.02f, 1.6f, at);
      }
    }
    break;
  case OBS_HAND_CUBE:
    if (a->click && a->free)
      let_go_cube(a);
    break;
  case OBS_HAND_PAINT:
    if ((a->click || stream) && a->free && aim_at(a, 40.0f, &t, n)) {
      float at[3], color[3];
      for (int k = 0; k < 3; ++k)
        at[k] = a->eye[k] + a->aim[k] * t;
      if (a->click || glm_vec3_distance(at, w.last_dig) > 0.4f * w.size) {
        color_now(color);
        ObsEdit e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_STAIN, at, (float[]){1.4f * w.size, 0, 0, 0}, color, 0.12f + 0.4f * w.soft * w.size);
        for (int k = 0; k < 3; ++k)
          e.glow[k] = 1.4f * color[k]; /* luminous, so that caves can be lit by hand */
        e.rough = 0.25f;
        keep(&e);
        memcpy(w.last_dig, at, sizeof(at));
        if (a->click)
          sing(at, w.size, 0.5f);
      }
    }
    break;
  case OBS_HAND_TUNNEL: /* bores as far as one looks, and heals again behind */
    if (a->click && a->free)
      start_bore(a);
    break;
  default: break;
  }
  /* The other button takes away. */
  w.dig_wait -= dt;
  if (a->dig && aim_at(a, 4.0f, &t, n)) {
    const float r = 0.55f + 0.9f * w.size;
    float at[3];
    for (int k = 0; k < 3; ++k)
      at[k] = a->eye[k] + a->aim[k] * (t + 0.15f * r);
    if (!w.digging || w.dig_wait <= 0.0f) {
      if (!w.digging || glm_vec3_distance(at, w.last_dig) > 0.16f * r) {
        /* In one with the last bite, so that a sweep leaves a groove. */
        const bool near = w.digging && glm_vec3_distance(at, w.last_dig) < 2.5f * r;
        carve(near ? w.last_dig : at, at, r, 0.18f);
        memcpy(w.last_dig, at, sizeof(at));
        obs_museum_sound_call(OBS_CALL_TAP, 90.0f, 0.5f, at);
      }
      w.dig_wait = 0.20f;
    }
    w.digging = true;
  } else
    w.digging = false;
  w.back_wait -= dt;
  if (a->rewind && w.back_wait <= 0.0f) {
    w.back_wait = 0.035f;
    if (take_back())
      obs_museum_sound_notch(0.5f + 0.5f * sinf(3.0f * w.clock), a->eye);
    w.say = 1.0f;
  }
}

/// What moves by itself

static uint32_t mover(uint32_t i) { return MOVERS + i; }
#define M_FLYING 0u
#define M_LOOSE (M_FLYING + FLYING)
#define M_HOPPERS (M_LOOSE + LOOSE)
#define M_EYE (M_HOPPERS + 3 * HOPPERS)
#define M_TUNNEL (M_EYE + 3)
_Static_assert(MOVERS + M_TUNNEL + TUNNELS * BORE_PARTS <= OBS_FIELD_SLOTS, "every mover has a slot");

static void show(uint32_t i, const ObsEdit *e) {
  const ObsEdit *had = obs_field_get(w.field, mover(i));
  if (!e && !had)
    return;
  if (e && had && !memcmp(e, had, sizeof(*e)))
    return;
  obs_field_set(w.field, mover(i), e);
}
static ObsEdit live(ObsEditKind kind, ObsEditOp op, const float at[3], const float size[4], const float color[3], float soft) {
  ObsEdit e = obs_edit(kind, op, at, size, color, soft);
  e.op |= (uint32_t)OBS_EDIT_LIVE << 16;
  return e;
}

static void fly(float dt) {
  for (int i = 0; i < FLYING; ++i) {
    if (!w.flying[i].flies)
      continue;
    float *p = w.flying[i].at, *v = w.flying[i].v;
    const float r = w.flying[i].r;
    w.flying[i].age += dt;
    v[1] -= 7.0f * dt;
    const float fast = glm_vec3_norm(v), step = fast * dt;
    vec3 way;
    glm_vec3_scale(v, 1.0f / fmaxf(fast, 1e-4f), way);
    float t, n[3];
    ObsFieldAt at;
    if (obs_field_ray(w.field, p, way, step + 0.7f * r, false, &t, n, &at)) {
      for (int k = 0; k < 3; ++k)
        p[k] += way[k] * (t - 0.2f * r);
      w.flying[i].flies = false;
      show(M_FLYING + (uint32_t)i, NULL);
      if (w.flying[i].kind == OBS_HAND_BOMB) {
        burst(p, 2.0f + 2.6f * r);
        continue;
      }
      const ObsEdit e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_MELT, p, (float[]){r, 0, 0, 0}, w.flying[i].color, fmaxf(2.2f * w.soft * r, 0.02f));
      keep(&e);
      sing(p, r, 1.0f);
      continue;
    }
    glm_vec3_muladds(v, dt, p);
    if (w.flying[i].age > 9.0f) {
      w.flying[i].flies = false;
      show(M_FLYING + (uint32_t)i, NULL);
      continue;
    }
    ObsEdit e = live(OBS_EDIT_BALL, OBS_EDIT_MELT, p, (float[]){r, 0, 0, 0}, w.flying[i].color, fmaxf(2.2f * w.soft * r, 0.02f));
    e.rough = 0.35f;
    if (w.flying[i].kind == OBS_HAND_BOMB)
      memcpy(e.glow, (float[]){2.5f * (0.5f + 0.5f * sinf(30.0f * w.flying[i].age)), 0.2f, 0.05f}, sizeof(e.glow));
    show(M_FLYING + (uint32_t)i, &e);
  }
}

static void tumble(float dt) {
  for (int i = 0; i < LOOSE; ++i) {
    if (!w.loose[i].body)
      continue;
    float at[3], q[4], v[3] = {0};
    bool awake = true;
    w.loose[i].age += dt;
    (void)physics_body_get_position(w.loose[i].body, at);
    (void)physics_body_get_rotation(w.loose[i].body, q);
    (void)physics_body_get_velocity(w.loose[i].body, v);
    (void)physics_body_is_active(w.loose[i].body, &awake);
    w.loose[i].still = glm_vec3_norm(v) < 0.12f ? w.loose[i].still + dt : 0.0f;
    const float h = w.loose[i].half;
    const bool rests = !awake || w.loose[i].still > 0.5f || w.loose[i].age > 14.0f || (w.loose[i].age > 0.3f && !stands(at));
    ObsEdit e = rests ? obs_edit(OBS_EDIT_BOX, OBS_EDIT_MELT, at, (float[]){h, h, h, 0.08f * h}, w.loose[i].color, w.soft * h)
                      : live(OBS_EDIT_BOX, OBS_EDIT_ADD, at, (float[]){h, h, h, 0.08f * h}, w.loose[i].color, 0.0f);
    obs_edit_place(&e, at, q);
    if (rests) { /* it has found its place, and grows into it */
      (void)physics_body_destroy(w.loose[i].body);
      w.loose[i].body = NULL;
      show(M_LOOSE + (uint32_t)i, NULL);
      keep(&e);
      sing(at, h, 0.8f);
    } else
      show(M_LOOSE + (uint32_t)i, &e);
  }
}

/* They sit in the ground up to their eyes, look at whoever comes, and hop. */
static void hop(const ObsFieldActs *a, float dt) {
  for (int i = 0; i < HOPPERS; ++i) {
    float *p = w.hoppers[i].at, *v = w.hoppers[i].v;
    const float r = w.hoppers[i].r;
    vec3 to;
    glm_vec3_sub((float *)a->eye, p, to);
    const float away = glm_vec3_norm(to);
    if (away > 60.0f) {
      for (uint32_t k = 0; k < 3; ++k)
        show(M_HOPPERS + 3 * (uint32_t)i + k, NULL);
      continue;
    }
    ObsFieldAt at;
    float t, n[3];
    if (w.hoppers[i].sits) {
      w.hoppers[i].wait -= dt * (away < 3.0f ? 3.0f : 1.0f);
      obs_field_at(w.field, p, 1.5f * r, &at); /* somebody may have dug under him */
      if (at.d > 1.3f * r)
        w.hoppers[i].sits = false;
      if (w.hoppers[i].wait < 0.0f) {
        /* Curious from afar, shy from close by, and never far from home. */
        float turn = some(0.0f, 6.2832f);
        const float home = glm_vec3_distance(p, w.hoppers[i].home);
        if (home > 26.0f)
          turn = atan2f(w.hoppers[i].home[2] - p[2], w.hoppers[i].home[0] - p[0]);
        else if (away < 3.0f)
          turn = atan2f(-to[2], -to[0]) + some(-0.5f, 0.5f);
        else if (away < 24.0f && i % 3)
          turn = atan2f(to[2], to[0]) + some(-0.6f, 0.6f);
        const float strong = some(2.0f, 3.6f);
        v[0] = strong * cosf(turn);
        v[2] = strong * sinf(turn);
        v[1] = some(3.8f, 6.0f);
        w.hoppers[i].sits = false;
        w.hoppers[i].wait = some(1.2f, 5.0f);
        w.hoppers[i].squash = 1.35f;
        p[1] += 0.5f * r;
        obs_museum_sound_string(293.66f * exp2f(0.5f - r) * (i % 2 ? 1.0f : 1.5f), 0.25f, p);
      }
    } else {
      v[1] -= 9.0f * dt;
      const float fast = glm_vec3_norm(v);
      vec3 way;
      glm_vec3_scale(v, 1.0f / fmaxf(fast, 1e-4f), way);
      if (obs_field_ray(w.field, p, way, fast * dt + 0.6f * r, false, &t, n, &at)) {
        glm_vec3_muladds(way, fmaxf(t - 0.6f * r, 0.0f), p);
        if (n[1] > 0.35f) {
          w.hoppers[i].sits = true;
          w.hoppers[i].squash = 0.62f;
          obs_museum_sound_drop(0.012f + 0.02f * r, 2.2f, p);
          glm_vec3_zero(v);
        } else { /* off the wall */
          const float in = glm_vec3_dot(v, n);
          glm_vec3_muladds(n, -1.6f * in, v);
        }
      } else
        glm_vec3_muladds(v, dt, p);
      if (p[1] < ground(p[0], p[2]) - 60.0f)
        memcpy(p, w.hoppers[i].home, 3 * sizeof(float));
    }
    w.hoppers[i].squash = obs_ease(w.hoppers[i].squash, 1.0f, 7.0f, dt);
    const float s = w.hoppers[i].squash;
    float color[3];
    obs_hue(w.hoppers[i].hue, color);
    for (int k = 0; k < 3; ++k)
      color[k] = 0.15f + 0.75f * color[k];
    ObsEdit e = live(OBS_EDIT_CAPSULE, OBS_EDIT_MELT, p, (float[]){r / sqrtf(s), 0.35f * r * s, 0, 0}, color, 0.7f * r);
    e.rough = 0.25f;
    show(M_HOPPERS + 3 * (uint32_t)i, &e);
    const float turn = atan2f(to[2], to[0]);
    w.hoppers[i].look += glm_clamp(remainderf(turn - w.hoppers[i].look, 6.2831853f), -5.0f * dt, 5.0f * dt);
    for (int side = 0; side < 2; ++side) {
      const float b = w.hoppers[i].look + (side ? 0.42f : -0.42f);
      const float eye[3] = {p[0] + 0.93f * r * cosf(b), p[1] + 0.55f * r * s, p[2] + 0.93f * r * sinf(b)};
      ObsEdit k = live(OBS_EDIT_BALL, OBS_EDIT_ADD, eye, (float[]){0.20f * r + 0.02f, 0, 0, 0}, (float[]){0.01f, 0.01f, 0.012f}, 0);
      k.rough = 0.08f;
      show(M_HOPPERS + 3 * (uint32_t)i + 1 + (uint32_t)side, away < 25.0f ? &k : NULL);
    }
  }
}

/* One eye opens when somebody comes, and follows him. */
static void watch(const ObsFieldActs *a, float dt, ObsFieldLight light) {
  vec3 to;
  glm_vec3_sub((float *)a->eye, w.eye.at, to);
  const float away = glm_vec3_norm(to);
  const float was = w.eye.open;
  w.eye.open = obs_ease(w.eye.open, away < 17.0f && fmodf(w.clock, 5.3f) > 0.16f ? 1.0f : 0.0f, away < 17.0f ? 9.0f : 1.2f, dt);
  if (was < 0.02f && w.eye.open >= 0.02f)
    obs_museum_sound_call(OBS_CALL_GROAN, 48.0f, 1.0f, w.eye.at);
  if (away > 90.0f)
    return;
  glm_vec3_scale(to, 1.0f / fmaxf(away, 0.1f), to);
  ObsEdit e = live(OBS_EDIT_BALL, OBS_EDIT_ADD, w.eye.at, (float[]){0.86f, 0, 0, 0}, (float[]){0.92f, 0.86f, 0.74f}, 0);
  e.rough = 0.12f;
  show(M_EYE, &e);
  float look[3];
  for (int k = 0; k < 3; ++k)
    look[k] = w.eye.at[k] + 0.50f * to[k];
  ObsEdit iris = live(OBS_EDIT_BALL, OBS_EDIT_STAIN, look, (float[]){0.52f, 0, 0, 0}, (float[]){0.9f, 0.45f, 0.05f}, 0.03f);
  memcpy(iris.glow, (float[]){2.2f, 1.0f, 0.1f}, sizeof(iris.glow));
  show(M_EYE + 1, &iris);
  /* The lid is a second skin that rolls up. */
  const float lid[3] = {w.eye.at[0] + 0.62f * w.eye.open, w.eye.at[1] + 0.42f * w.eye.open, w.eye.at[2] - 0.45f * w.eye.open};
  const ObsEdit skin = live(OBS_EDIT_BALL, OBS_EDIT_MELT, lid, (float[]){0.95f, 0, 0, 0}, (float[]){0.66f, 0.37f, 0.30f}, 0.15f);
  show(M_EYE + 2, w.eye.open < 0.97f ? &skin : NULL);
  if (light && w.eye.open > 0.05f && away < 14.0f)
    light((float[]){w.eye.at[0] + 1.6f * to[0], w.eye.at[1] + 1.6f * to[1], w.eye.at[2] + 1.6f * to[2]}, 7.0f, (float[]){1.0f, 0.55f, 0.15f}, 6.0f * w.eye.open);
}

/* How far along a tunnel somebody is, 0..1; -1 for not in it. */
static float inside_bore(int i, const float feet[3]) {
  const float *a = w.tunnels[i].from, *b = w.tunnels[i].to;
  vec3 way, to = {feet[0] - a[0], feet[1] + 0.9f - a[1], feet[2] - a[2]};
  glm_vec3_sub((float *)b, (float *)a, way);
  const float l = glm_vec3_norm(way), t = glm_vec3_dot(to, way) / (l * l);
  glm_vec3_muladds(way, -t, to);
  return t * l > -0.3f && (t - 1.0f) * l < 2.0f && glm_vec3_norm(to) < BORE + 0.6f ? glm_clamp(t, 0.0f, 1.0f) : -1.0f;
}

/* Only as steep as one can walk, or one could not come back. */
static void start_bore(const ObsFieldActs *a) {
  int best = 0;
  for (int i = 0; i < TUNNELS; ++i) { /* a free one, or the oldest that nobody is in */
    const float worth = !w.tunnels[i].on ? 1e6f : inside_bore(i, a->feet) >= 0.0f ? -1.0f : w.tunnels[i].age;
    const float had = !w.tunnels[best].on ? 1e6f : inside_bore(best, a->feet) >= 0.0f ? -1.0f : w.tunnels[best].age;
    if (worth > had)
      best = i;
  }
  vec3 way = {a->aim[0], 0, a->aim[2]};
  const float flat = fmaxf(glm_vec3_norm(way), 1e-3f), rise = glm_clamp(a->aim[1] / flat, -0.62f, 0.62f);
  way[0] /= flat, way[2] /= flat, way[1] = rise;
  glm_vec3_normalize(way);
  for (int k = 0; k < 3; ++k) {
    w.tunnels[best].from[k] = a->eye[k] + 0.8f * way[k] - (k == 1 ? 0.35f : 0.0f);
    w.tunnels[best].to[k] = w.tunnels[best].from[k] + BORE_LONG * way[k];
  }
  w.tunnels[best].age = w.tunnels[best].shut = 0.0f;
  w.tunnels[best].on = true;
  /* With stone at its end it is a cave: then it waits until one is out again. */
  ObsFieldAt end;
  solid_at(w.tunnels[best].to, 3.0f, &end);
  w.tunnels[best].through = end.d > 0.5f;
  obs_museum_sound_call(OBS_CALL_GROAN, 55.0f, 0.8f, w.tunnels[best].from);
}

/* It opens in a breath, stays long enough to run through, and closes behind.
 * In short pieces: only those that change have to be worked out again. */
static void bore(const float feet[3], float dt) {
  for (int i = 0; i < TUNNELS; ++i) {
    float *a = w.tunnels[i].from, *b = w.tunnels[i].to;
    if (w.tunnels[i].on) {
      w.tunnels[i].age += dt;
      const float in = inside_bore(i, feet), most = in < 0.0f ? 1.0f : w.tunnels[i].through ? fmaxf(in - 3.0f / BORE_LONG, 0.0f) : 0.0f;
      if (w.tunnels[i].age > 6.0f && w.tunnels[i].shut < most)
        w.tunnels[i].shut = fminf(w.tunnels[i].shut + dt / 7.0f, most);
      w.tunnels[i].on = w.tunnels[i].shut < 1.0f;
    }
    const float open = obs_smooth(0.0f, 0.7f, w.tunnels[i].age);
    for (int s = 0; s < BORE_PARTS; ++s) {
      const float t0 = fmaxf((float)s / BORE_PARTS, w.tunnels[i].shut), t1 = fminf((float)(s + 1) / BORE_PARTS, open);
      ObsEdit e;
      if (w.tunnels[i].on && t1 > t0) {
        float p[3], q[3], at[3], turn[4], half;
        for (int k = 0; k < 3; ++k) {
          p[k] = a[k] + (b[k] - a[k]) * t0;
          q[k] = a[k] + (b[k] - a[k]) * t1;
        }
        between(p, q, at, turn, &half);
        e = obs_edit(OBS_EDIT_CAPSULE, OBS_EDIT_CUT, at, (float[]){BORE, half, 0, 0}, ROCK, 0.35f);
        obs_edit_place(&e, at, turn);
        show(M_TUNNEL + (uint32_t)(i * BORE_PARTS + s), &e);
      } else
        show(M_TUNNEL + (uint32_t)(i * BORE_PARTS + s), NULL);
    }
  }
}

/// Nobody ends up in the stone

/* Between two pieces of ground that are of a different age there can be a gap, and
 * what is thrown can grow around whoever stands there. True: he belongs at `to`. */
bool obs_field_world_keep(const float feet[3], bool stood, float to[3]) {
  if (!w.built)
    return false;
  const float middle[3] = {feet[0], feet[1] + 0.9f, feet[2]};
  ObsFieldAt at;
  solid_at(middle, 2.0f, &at);
  if (at.d > 0.0f) {
    if (stood && at.d > 0.32f && stands((float[]){feet[0], feet[1] - 0.3f, feet[2]})) {
      memcpy(w.safe, feet, sizeof(w.safe));
      w.has_safe = true;
    }
    return false;
  }
  if (w.has_safe && glm_vec3_distance(w.safe, (float *)feet) < 12.0f) {
    solid_at((float[]){w.safe[0], w.safe[1] + 0.9f, w.safe[2]}, 2.0f, &at);
    if (at.d > 0.3f) {
      memcpy(to, w.safe, sizeof(w.safe));
      return true;
    }
  }
  /* That is stone by now too: the shortest way out, else straight up. */
  float p[3] = {middle[0], middle[1], middle[2]};
  for (int i = 0; i < 24; ++i) {
    solid_at(p, 3.0f, &at);
    if (at.d > 0.34f) {
      memcpy(to, (float[]){p[0], p[1] - 0.9f, p[2]}, 3 * sizeof(float));
      return true;
    }
    vec3 n;
    for (int k = 0; k < 3; ++k) {
      float q[3] = {p[0], p[1], p[2]};
      ObsFieldAt more;
      q[k] += 0.05f;
      solid_at(q, 3.0f, &more);
      n[k] = more.d - at.d;
    }
    if (glm_vec3_norm(n) < 1e-5f)
      break;
    glm_vec3_normalize(n);
    for (int k = 0; k < 3; ++k)
      p[k] += n[k] * fmaxf(0.4f - at.d, 0.1f);
  }
  memcpy(p, middle, sizeof(p));
  for (int i = 0; i < 400; ++i, p[1] += 0.5f) {
    solid_at(p, 2.0f, &at);
    if (at.d > 0.5f)
      break;
  }
  memcpy(to, (float[]){p[0], p[1] - 0.9f, p[2]}, 3 * sizeof(float));
  return true;
}

/// All of it

const char *obs_field_world_hint(float *alpha) {
  static const char *const names[OBS_HAND_COUNT] = {"Clay", "Cubes", "Tunnel", "Light", "Bombs"};
  static const char *const does[OBS_HAND_COUNT] = {"click throws, hold draws", "they fall, rest, and grow in", "it closes behind you, never on you", "click or hold to paint", "stand back"};
  static char line[128];
  if (!w.here)
    return NULL;
  *alpha = fminf(w.say, 1.0f);
  if (w.say <= 0.0f)
    return NULL;
  snprintf(line, sizeof(line), "%s  %.0f cm    %s    right button digs    Q E tools    Z takes back", names[w.hand], (double)(200.0f * w.size), does[w.hand]);
  return line;
}
void obs_field_world_hold(ObsFieldHand what) {
  if (what < OBS_HAND_COUNT) {
    w.hand = what;
    w.say = 3.0f;
  }
}
bool obs_field_world_lost(const float feet[3]) {
  return feet[1] < w.door - 160.0f || hypotf(feet[0] - X, feet[2]) > 330.0f;
}

void obs_field_world_leave(void) {
  if (!w.built)
    return;
  w.here = false;
  obs_field_gpu_show(NULL, NULL);
}
void obs_field_world_edit(const float eye[3]) {
  if (!w.built)
    return;
  (void)obs_sdf_world_sync(w.field);
  obs_field_gpu_show(w.field, eye);
}

void obs_field_world_update(const ObsFieldActs *a, float dt, ObsFieldLight light) {
  if (!w.built)
    return;
  if (!w.here) {
    w.here = true;
    w.say = 9.0f;
    start_workers();
  }
  w.clock += dt;
  w.say = fmaxf(w.say - dt, 0.0f);
  (void)obs_sdf_world_sync(w.field);
  use_hand(a, dt);
  bore(a->feet, dt);
  fly(dt);
  tumble(dt);
  hop(a, dt);
  watch(a, dt, light);
  lay_ground(a->feet);
  if (!stands((float[]){a->feet[0], a->feet[1] - 0.3f, a->feet[2]}))
    obs_field_world_ready(a->feet);
  if (light && glm_vec3_distance((float *)a->eye, w.hole.at) < 30.0f)
    light(w.hole.at, 13.0f, (float[]){0.25f, 0.55f, 1.0f}, 10.0f);
  obs_field_gpu_show(w.field, a->eye);
}

/// Panel

static float get_size(int u) { (void)u; return (w.size - 0.12f) / 2.48f; }
static void set_size(int u, float v) { (void)u; w.size = 0.12f + 2.48f * v; }
static void say_size(int u, float v, char *line, size_t n) { (void)u; snprintf(line, n, "%.0f cm across", (double)(200.0f * (0.12f + 2.48f * v))); }
static float get_soft(int u) { (void)u; return w.soft; }
static void set_soft(int u, float v) { (void)u; w.soft = v; }
static void say_soft(int u, float v, char *line, size_t n) {
  (void)u;
  static const char *const names[5] = {"not at all", "a little", "like clay", "like honey", "like a kiss"};
  snprintf(line, n, "%s", names[(int)fminf(5.0f * v, 4.0f)]);
}
static float get_turn(int u) { (void)u; return w.turn; }
static void set_turn(int u, float v) { (void)u; w.turn = v; }
static void say_turn(int u, float v, char *line, size_t n) {
  (void)u;
  static const char *const names[6] = {"red", "yellow", "green", "teal", "blue", "violet"};
  snprintf(line, n, "%s", names[(int)(6.0f * v + 0.5f) % 6]);
}
static SdfPrimitive *shape_of(int i) { return i >= 0 && (uint32_t)i < scene->sdf_count && scene->sdfs[i].world ? &scene->sdfs[i] : NULL; }
static float get_octaves(int u) { (void)u; const SdfPrimitive *s = shape_of(w.land); return s ? (float)s->octaves / 8.0f : 0; }
static void set_octaves(int u, float v) { (void)u; SdfPrimitive *s = shape_of(w.land); if (s) s->octaves = (int)lroundf(8.0f * v); }
static void say_octaves(int u, float v, char *line, size_t n) { (void)u; snprintf(line, n, "%d, one on top of the other", (int)lroundf(8.0f * v)); }
static float get_crowd(int u) { (void)u; const SdfPrimitive *s = shape_of(w.crowd); return s ? s->size[3] : 0; }
static void set_crowd(int u, float v) { (void)u; SdfPrimitive *s = shape_of(w.crowd); if (s) s->size[3] = roundf(20.0f * v) / 20.0f; }
static void say_crowd(int u, float v, char *line, size_t n) { (void)u; snprintf(line, n, "%.0f in a hundred are balls", (double)(5.0f * roundf(20.0f * v))); }
static void press_hand(int i) { obs_field_world_hold((ObsFieldHand)i); }
static bool lit_hand(int i) { return (int)w.hand == i; }
static void press_again(int u) {
  (void)u;
  for (uint32_t i = HANDS; i < HANDS_END; ++i)
    if (obs_field_get(w.field, i))
      obs_field_set(w.field, i, NULL);
  w.past_count = 0;
  w.next = HANDS;
}

void obs_field_world_panels(void) {
  if (!w.built)
    return;
#define KNOB(name, what) {name, obs_panel_grab, NULL, obs_panel_dial(&(ObsPanelDial){get_##what, set_##what, say_##what, 0})}
#define PANEL(x, z, facing, ...)                                                                                        \
  (void)obs_panel_add(&(ObsPanelPlace){{X + (x), w.door + 0.98f, z}, facing, w.door}, (const ObsPanelButton[]){__VA_ARGS__}, \
                      sizeof((const ObsPanelButton[]){__VA_ARGS__}) / sizeof(ObsPanelButton))
  PANEL(2.3f, -3.2f, 125, {"Clay", press_hand, lit_hand, 0}, {"Cubes", press_hand, lit_hand, 1}, {"Tunnel", press_hand, lit_hand, 2},
        {"Light", press_hand, lit_hand, 3}, {"Bombs", press_hand, lit_hand, 4});
  PANEL(-2.3f, -3.2f, 55, KNOB("Size", size), KNOB("Stickiness", soft), KNOB("Colour", turn));
  PANEL(-3.9f, -5.6f, 30, KNOB("Octaves", octaves), KNOB("Balls", crowd), {"As it was", press_again, NULL, 0});
#undef PANEL
#undef KNOB
}
