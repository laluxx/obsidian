/// museum_tour — nine places worth finding, a line that leads to them, and home
#include "museum_tour.h"
#include "context.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_sound.h"
#include "museum_water.h"
#include "museum_worlds.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "spray.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/// Where things are

/* The paving, from the steps to the gates; the basin in the wider part. */
#define WALK_WEST -3.4f
#define WALK_NORTH 3.74f
#define WALK_SOUTH 8.6f
#define COURT_WEST 9.6f
#define COURT_EAST 26.4f
#define COURT_NORTH 6.6f
#define COURT_SOUTH 17.2f
#define BASIN_WEST 12.6f
#define BASIN_EAST 23.4f
#define BASIN_NORTH 11.2f
#define BASIN_SOUTH 14.4f
#define RIM 0.32f   /* how far the edge of the basin stands up */
#define DEEP 0.46f
/* The house around the corridors, which open at z = 7. */
#define HOUSE_WEST 13.1f
#define HOUSE_EAST 25.3f
#define HOUSE_NORTH 0.2f
#define HOUSE_SOUTH 6.75f
#define HOUSE_TALL 3.5f

#define SLOT_JETS 4 /* of the flows */
#define PIECES 160
#define POST_Z 10.4f

static const ObsTourPlace PLACES[OBS_TOUR_PLACES] = {
    {"The breaking room", "Throw something. One of them never gives", "West of the start, where the glass is thick",
     {-9.9f, 0.02f, 4.6f}, 172.0f, -8.0f, 3.2f},
    {"Four liquids", "Water, honey, lava and mercury, side by side", "A dark door beyond the bottles",
     {-22.4f, 0.02f, -3.15f}, 180.0f, 0.0f, 3.0f},
    {"The music room", "Walk on the keys", "Between two of the tanks there is a way through",
     {-22.8f, 0.02f, -9.3f}, 222.0f, -9.0f, 3.4f},
    {"The planetarium", "Eight worlds on wires, and the sky they belong to", "Past the organ, where the light ends",
     {-23.5f, 0.02f, -20.9f}, 232.0f, 4.0f, 3.2f},
    {"The study", "It is your move", "Behind the stars somebody has lit a fire",
     {-26.6f, 0.02f, -34.2f}, 180.0f, -30.0f, 2.8f},
    {"Two hundred lamps", "They breathe. So does the water", "Through the middle gate, then nine more",
     {1400.0f, 0.02f, -32.4f}, -90.0f, 6.0f, 3.4f},
    {"The deep room", "No floor where one expects it", "The pale gate, and past the columns to where it rushes",
     {700.0f, 0.02f, -22.4f}, -90.0f, -6.0f, 3.4f},
    {"The rose hill", "Take a lantern. Let it go", "Through the rose gate, then west and up",
     {-727.4f, OBS_TOWN_HILL + 0.02f, -20.0f}, 47.0f, -3.0f, 4.0f},
    {"Over the roofs", "One weighs half here; jump", "The highest one can stand",
     {-695.0f, 24.8f, 12.0f}, 221.0f, -12.0f, 4.0f}};
static const ObsTourPlace HOME = {"The beginning", "", "", {0.5f, -0.58f, 8.0f}, -90.0f, 2.0f, 0.0f};

static const float STONE[3] = {0.52f, 0.49f, 0.44f}, PLASTER[3] = {0.78f, 0.76f, 0.72f};
static const float TIMBER[3] = {0.36f, 0.17f, 0.075f}, BRASS[3] = {0.83f, 0.60f, 0.26f};
static const float IRON[3] = {0.05f, 0.05f, 0.055f};

#define SCONCES 4

typedef struct { size_t mesh; float at[3]; float shown; } Piece;

static struct {
  bool built, found[OBS_TOUR_PLACES];
  int lamps[OBS_TOUR_PLACES], posts[OBS_TOUR_PLACES]; /* switches; buttons */
  size_t globes[OBS_TOUR_PLACES], numbers[OBS_TOUR_PLACES];
  float lit[OBS_TOUR_PLACES]; /* as the globes and numbers show it */
  int sconces[SCONCES];
  float washes[SCONCES][3]; /* where their light comes from */
  size_t bars[SCONCES];
  float ground;
  ObsPool *pool;
  Piece line[PIECES];
  int pieces;
  float clock, dark;
  int going;       /* 0 for nowhere */
  bool arrive;
  int banner;      /* of which place, 0 for none */
  float shown_for; /* seconds */
  char note[96];
  float since_all, jets;
  uint32_t random;
} tour;

static float random01(void) { return obs_random01(&tour.random); }
const ObsTourPlace *obs_tour_place(int number) {
  return number >= 1 && number <= OBS_TOUR_PLACES ? &PLACES[number - 1] : NULL;
}
bool obs_tour_found(int number) { return obs_tour_place(number) && tour.found[number - 1]; }
float obs_tour_lamp(int number) { return obs_tour_place(number) ? obs_light_level(tour.lamps[number - 1]) : 0.0f; }
int obs_tour_count(void) {
  int n = 0;
  for (int i = 0; i < OBS_TOUR_PLACES; ++i)
    n += tour.found[i];
  return n;
}

/// Building

float obs_tour_outside(float x, float z) {
  const float walk = obs_outside(x, z, WALK_WEST, COURT_WEST, WALK_NORTH, WALK_SOUTH);
  const float court = obs_outside(x, z, COURT_WEST, COURT_EAST, COURT_NORTH, COURT_SOUTH);
  const float house = obs_outside(x, z, HOUSE_WEST - 0.1f, HOUSE_EAST + 0.1f, HOUSE_NORTH - 0.1f, COURT_NORTH);
  return fminf(fminf(walk, court), house);
}

float obs_tour_ground(float x, float z, float height) {
  return height - 0.9f * obs_smooth(0.6f, 1.6f, -obs_tour_outside(x, z));
}

static size_t block(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3],
                    float rough, ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){x0, tour.ground + y0, z0}, (float[]){x1, tour.ground + y1, z1}, color,
                         rough, finish, surface);
}
static size_t trim(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3],
                   float rough, ObsFinish finish) { /* seen, not touched */
  return obs_build_box((float[]){0.5f * (x0 + x1), tour.ground + 0.5f * (y0 + y1), 0.5f * (z0 + z1)},
                       (float[]){x1 - x0, y1 - y0, z1 - z0}, NULL, color, rough, finish);
}
static void glow(size_t mesh, const float color[3], float strength) {
  if (mesh >= scene->meshes.count)
    return;
  Mesh *m = &scene->meshes.items[mesh];
  memcpy(m->emissiveFactor, color, 3 * sizeof(float));
  m->emissiveStrength = strength;
}

static void build_paving(void) {
#define PAVE(x0, z0, x1, z1) (void)block(x0, -0.95f, z0, x1, 0.0f, z1, STONE, 0.45f, OBS_FINISH_TILE, OBS_SURFACE_STONE)
  PAVE(WALK_WEST, WALK_NORTH, COURT_WEST, WALK_SOUTH);
  PAVE(COURT_WEST, COURT_NORTH, COURT_EAST, BASIN_NORTH);
  PAVE(COURT_WEST, BASIN_NORTH, BASIN_WEST, BASIN_SOUTH);
  PAVE(BASIN_EAST, BASIN_NORTH, COURT_EAST, BASIN_SOUTH);
  PAVE(COURT_WEST, BASIN_SOUTH, COURT_EAST, COURT_SOUTH);
#undef PAVE
}

static void build_basin(void) {
  const float bed = RIM - 0.05f - DEEP, w = 0.34f;
  (void)block(BASIN_WEST, -0.95f, BASIN_NORTH, BASIN_EAST, bed, BASIN_SOUTH, (float[]){0.16f, 0.21f, 0.22f},
              0.35f, OBS_FINISH_MOSAIC, OBS_SURFACE_STONE);
  /* Its edge is a bench; the capstone reaches out a little. */
  const float edge[4][4] = {{BASIN_WEST - w, BASIN_NORTH - w, BASIN_EAST + w, BASIN_NORTH},
                            {BASIN_WEST - w, BASIN_SOUTH, BASIN_EAST + w, BASIN_SOUTH + w},
                            {BASIN_WEST - w, BASIN_NORTH, BASIN_WEST, BASIN_SOUTH},
                            {BASIN_EAST, BASIN_NORTH, BASIN_EAST + w, BASIN_SOUTH}};
  for (int i = 0; i < 4; ++i) {
    const float *e = edge[i];
    (void)block(e[0], bed - 0.4f, e[1], e[2], RIM - 0.06f, e[3], STONE, 0.6f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
    (void)block(e[0] - (i != 3 ? 0.05f : 0.0f), RIM - 0.06f, e[1] - (i == 0 ? 0.05f : 0.0f),
                e[2] + (i != 2 ? 0.05f : 0.0f), RIM, e[3] + (i == 1 ? 0.05f : 0.0f), PLASTER, 0.35f,
                OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  }
  tour.pool = obs_museum_water_basin(&(ObsMuseumBasin){.min = {BASIN_WEST, BASIN_NORTH},
                                                       .max = {BASIN_EAST, BASIN_SOUTH},
                                                       .level = tour.ground + RIM - 0.05f,
                                                       .depth = DEEP,
                                                       .ripples = 0.10f});
}

/* One roof over both corridors, so that they are a house and not two sheds. */
static void build_house(void) {
  static const float gates[4] = {15.6f, 18.0f, 20.4f, 22.8f}, half = 1.06f, tall = 2.66f;
  const float s = HOUSE_SOUTH, f = s + 0.34f;
#define WALL(x0, y0, z0, x1, y1, z1) (void)block(x0, y0, z0, x1, y1, z1, PLASTER, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE)
  /* Solid up to the corridors: a hollow would be a dark one, and the light on
   * these walls is told in half metres. */
  WALL(HOUSE_WEST, -0.5f, HOUSE_NORTH, gates[0] - half, HOUSE_TALL, s);
  WALL(gates[0] + half, -0.5f, HOUSE_NORTH, gates[1] - half, HOUSE_TALL, s);
  WALL(gates[1] + half, -0.5f, HOUSE_NORTH, gates[2] - half, HOUSE_TALL, s);
  WALL(gates[2] + half, -0.5f, HOUSE_NORTH, gates[3] - half, HOUSE_TALL, s);
  WALL(gates[3] + half, -0.5f, HOUSE_NORTH, HOUSE_EAST, HOUSE_TALL, s);
  WALL(HOUSE_WEST, -0.5f, HOUSE_NORTH - 0.3f, HOUSE_EAST, HOUSE_TALL, HOUSE_NORTH);
  WALL(HOUSE_WEST, -0.5f, s, gates[0] - half, HOUSE_TALL, f);
  WALL(gates[0] + half, -0.5f, s, gates[1] - half, HOUSE_TALL, f);
  WALL(gates[1] + half, -0.5f, s, gates[2] - half, HOUSE_TALL, f);
  WALL(gates[2] + half, -0.5f, s, gates[3] - half, HOUSE_TALL, f);
  WALL(gates[3] + half, -0.5f, s, HOUSE_EAST, HOUSE_TALL, f);
  for (int i = 0; i < 4; ++i)
    WALL(gates[i] - half, tall, s, gates[i] + half, HOUSE_TALL, f);
  /* The slab reaches over whoever stands in front, on a row of timber. */
  WALL(HOUSE_WEST - 0.5f, HOUSE_TALL, HOUSE_NORTH - 0.7f, HOUSE_EAST + 0.5f, HOUSE_TALL + 0.28f, 9.5f);
#undef WALL
  for (int side = -1; side <= 1; side += 2)
    for (int i = 0; i < 4; ++i) {
      const float x = 19.2f + (float)side * (6.2f - 0.42f * (float)i);
      (void)block(x - 0.05f, 0.0f, 9.05f, x + 0.05f, HOUSE_TALL, 9.33f, TIMBER, 0.6f, OBS_FINISH_WOOD,
                  OBS_SURFACE_WOOD);
    }
  for (float x = HOUSE_WEST - 0.2f; x < HOUSE_EAST + 0.3f; x += 0.7f)
    (void)trim(x, HOUSE_TALL - 0.16f, f + 0.02f, x + 0.07f, HOUSE_TALL, 9.42f, TIMBER, 0.6f, OBS_FINISH_WOOD);
  /* A band around each gate in the colour of what is behind it. */
  static const float tint[4][3] = {{0.33f, 0.60f, 0.57f}, {0.95f, 0.66f, 0.30f}, {0.80f, 0.30f, 0.38f}, {0.52f, 0.72f, 0.20f}};
  for (int i = 0; i < 4; ++i) {
    const float x = gates[i], o = f + 0.012f;
    const size_t band[3] = {trim(x - half - 0.12f, 0, f, x - half, tall + 0.12f, o, tint[i], 0.3f, OBS_FINISH_PLAIN),
                            trim(x + half, 0, f, x + half + 0.12f, tall + 0.12f, o, tint[i], 0.3f, OBS_FINISH_PLAIN),
                            trim(x - half, tall, f, x + half, tall + 0.12f, o, tint[i], 0.3f, OBS_FINISH_PLAIN)};
    for (int k = 0; k < 3; ++k)
      glow(band[k], tint[i], 0.9f);
  }
}

/// Posts

static void press_post(int i) {
  if (tour.found[i])
    obs_tour_go(i + 1);
  else {
    tour.banner = i + 1;
    tour.shown_for = 0.0f;
    snprintf(tour.note, sizeof(tour.note), "%s", PLACES[i].riddle);
  }
}
static bool lit_post(int i) { return tour.found[i]; }

const char *obs_tour_hint(const ObsPanelButton *b) {
  if (!b || b->press != press_post)
    return NULL;
  return tour.found[b->argument] ? PLACES[b->argument].name : "Not found yet";
}

static float post_x(int i) { return 18.0f + 1.16f * (float)(i - 4); }

/* Smoked glass while it is dark, milk with a flame in it afterwards; the number
 * below takes the light of its lamp. */
static void show_post(int i, float level) {
  tour.lit[i] = level;
  if (tour.globes[i] < scene->meshes.count) {
    Mesh *m = &scene->meshes.items[tour.globes[i]];
    static const float smoke[3] = {0.045f, 0.045f, 0.055f}, milk[3] = {0.93f, 0.90f, 0.84f};
    for (int a = 0; a < 3; ++a)
      m->baseColorFactor[a] = smoke[a] + (milk[a] - smoke[a]) * level;
    m->roughnessFactor = 0.12f + 0.23f * level;
    markMeshDirty(&context, (uint32_t)tour.globes[i]);
  }
  if (tour.numbers[i] < scene->meshes.count) {
    Mesh *m = &scene->meshes.items[tour.numbers[i]];
    m->emissiveStrength = 0.12f + 2.6f * level;
    markMeshDirty(&context, (uint32_t)tour.numbers[i]);
  }
}

static void build_posts(void) {
  static float ball[17][2];
  for (int k = 0; k < 17; ++k) {
    const float a = GLM_PIf * ((float)k / 16.0f - 0.5f);
    ball[k][0] = k % 16 ? 0.13f * cosf(a) : 0.0f;
    ball[k][1] = 0.13f * sinf(a);
  }
  for (int i = 0; i < OBS_TOUR_PLACES; ++i) {
    const float x = post_x(i), top = 1.12f;
    (void)block(x - 0.12f, 0.0f, POST_Z - 0.12f, x + 0.12f, top, POST_Z + 0.12f, IRON, 0.45f, OBS_FINISH_PLAIN,
                OBS_SURFACE_METAL);
    (void)trim(x - 0.13f, top, POST_Z - 0.13f, x + 0.13f, top + 0.02f, POST_Z + 0.13f, BRASS, 0.3f, OBS_FINISH_STEEL);
    const float at[3] = {x, tour.ground + top + 0.15f, POST_Z};
    tour.globes[i] = obs_build_lathe(ball, 17, 28);
    if (tour.globes[i] < scene->meshes.count) {
      Mesh *m = &scene->meshes.items[tour.globes[i]];
      glm_vec3_copy((vec3){0.93f, 0.90f, 0.84f}, m->baseColorFactor);
      m->roughnessFactor = 0.35f;
      glm_translate_make(m->model, (float *)at);
      glm_mat4_copy(m->model, m->local_transform);
      glow(tour.globes[i], (float[]){1.0f, 0.70f, 0.36f}, 7.0f);
    }
    /* Dark, and nobody's to switch, until its place is found. */
    tour.lamps[i] = obs_light_add(OBS_LIGHT_BULB, at, 0.16f, tour.globes[i]);
    obs_light_set(tour.lamps[i], false);
    obs_light_lock(tour.lamps[i], press_post, i);
    /* Clear of the post, whose sides stand out by half a centimetre. */
    mat4 face;
    glm_translate_make(face, (vec3){x, tour.ground + 0.80f, POST_Z + 0.12f + 0.012f});
    tour.numbers[i] = obs_build_text((const char[]){(char)('1' + i), 0}, face, 0.17f, (float[]){1.0f, 0.74f, 0.40f}, 0.12f);
    show_post(i, 0.0f);
    tour.posts[i] = obs_panel_count();
    (void)obs_panel_add_target((float[]){x, tour.ground + 0.80f, POST_Z + 0.12f}, 0.17f,
                               &(ObsPanelButton){PLACES[i].name, press_post, lit_post, i});
  }
}

/* Lamps on the long sides of the house, which look away from the sun. */
static void build_sconces(void) {
  for (int i = 0; i < SCONCES; ++i) {
    const float side = i < 2 ? -1.0f : 1.0f, x = i < 2 ? HOUSE_WEST : HOUSE_EAST, z = i % 2 ? 5.0f : 2.0f;
    (void)trim(x - 0.05f, 1.75f, z - 0.05f, x + 0.05f, 2.45f, z + 0.05f, IRON, 0.4f, OBS_FINISH_PLAIN);
    const float a = x + side * 0.05f, b = a + side * 0.035f;
    tour.bars[i] = trim(fminf(a, b), 1.80f, z - 0.035f, fmaxf(a, b), 2.40f, z + 0.035f, PLASTER, 0.4f, OBS_FINISH_PLAIN);
    glow(tour.bars[i], (float[]){1.0f, 0.74f, 0.42f}, 9.0f);
    memcpy(tour.washes[i], (float[]){x + side * 0.55f, tour.ground + 2.1f, z}, sizeof(tour.washes[i]));
    tour.sconces[i] = obs_light_add(OBS_LIGHT_BULB, (float[]){x + side * 0.07f, tour.ground + 2.1f, z}, 0.30f, tour.bars[i]);
  }
}

void obs_tour_build(float ground) {
  memset(&tour, 0, sizeof(tour));
  tour.ground = ground;
  tour.random = 5u;
  tour.since_all = -1.0f;
  build_paving();
  build_basin();
  build_house();
  build_posts();
  build_sconces();
  tour.built = true;
}

/// The line

static bool floor_at(float x, float z, float from, float *y) {
  float distance, hit[3];
  if (!physics_raycast((float[]){x, from, z}, (float[]){0, -1, 0}, 1.6f, &distance, hit))
    return false;
  *y = hit[1];
  return true;
}

/* One stretch, along one axis, cut where the floor is not where it should be. */
static void stretch(float x0, float z0, float x1, float z1, float level) {
  const float length = fmaxf(fabsf(x1 - x0), fabsf(z1 - z0)), wide = 0.030f;
  const int steps = (int)ceilf(length / 0.25f);
  float start = -1.0f;
  for (int i = 0; i <= steps + 1; ++i) {
    const float t = fminf((float)i / (float)steps, 1.0f);
    float y;
    const bool flat = i <= steps && floor_at(x0 + (x1 - x0) * t, z0 + (z1 - z0) * t, level + 1.3f, &y) &&
                      fabsf(y - level) < 0.006f;
    const float so_far = length * t;
    if (flat && start < 0.0f)
      start = so_far;
    const bool full = flat && so_far - start > 0.99f;
    if (start < 0.0f || (flat && !full))
      continue;
    const float end = flat ? so_far : length * (float)(i - 1) / (float)steps;
    if (end - start > 0.2f && tour.pieces < PIECES) {
      /* Ends reach under the line they meet. */
      const float gap = 0.008f, a = start > 0.0f ? start / length : -0.5f * wide / length;
      const float b = end < length ? end / length : 1.0f + 0.5f * wide / length;
      const float ax = x0 + (x1 - x0) * a, az = z0 + (z1 - z0) * a, bx = x0 + (x1 - x0) * b, bz = z0 + (z1 - z0) * b;
      Piece *p = &tour.line[tour.pieces];
      *p = (Piece){.at = {0.5f * (ax + bx), level, 0.5f * (az + bz)}};
      const bool east = fabsf(x1 - x0) > fabsf(z1 - z0);
      p->mesh = obs_build_box(p->at,
                              (float[]){east ? fabsf(bx - ax) - gap : wide, 0.022f, east ? wide : fabsf(bz - az) - gap},
                              NULL, BRASS, 0.32f, OBS_FINISH_PLAIN);
      if (p->mesh < scene->meshes.count) {
        scene->meshes.items[p->mesh].metallicFactor = 0.9f;
        glow(p->mesh, BRASS, 0.10f);
        ++tour.pieces;
      }
    }
    start = full ? so_far : -1.0f;
  }
}

void obs_tour_line(void) {
  if (!tour.built)
    return;
  /* As one walks it: from the basin past the steps, west to what breaks and
   * what flows, north through music, stars and books, and back to where the
   * other way through the halls ends: the workshop. */
  static const float way[][5] = {
      {18.0f, 10.0f, 18.0f, 7.9f, 1},    {15.6f, 7.9f, 22.8f, 7.9f, 1},  {15.6f, 7.9f, 15.6f, 6.62f, 1},
      {22.8f, 7.9f, 22.8f, 6.62f, 1},
      {20.4f, 7.9f, 20.4f, 6.62f, 1},     {18.0f, 7.9f, 18.0f, 6.62f, 1},
      {15.6f, 7.9f, 0.5f, 7.9f, 1},   {0.5f, 7.9f, 0.5f, 3.9f, 1},
      {0.5f, 2.4f, 0.5f, 0.2f, 0},       {0.5f, 0.2f, -19.4f, 0.2f, 0},  {-10.2f, 0.2f, -10.2f, 4.4f, 0},
      {-10.2f, 0.2f, -10.2f, -3.2f, 0},  {-19.4f, 0.2f, -19.4f, -3.0f, 0}, {-19.4f, -3.0f, -25.75f, -3.0f, 0},
      {-25.75f, -3.0f, -25.75f, -36.3f, 0}, {-25.75f, -36.3f, -5.2f, -36.3f, 0},
      {0.5f, 0.2f, 4.4f, 0.2f, 0},       {4.4f, 0.2f, 4.4f, -14.6f, 0},  {4.4f, -14.6f, 7.2f, -14.6f, 0},
      {7.2f, -14.6f, 7.2f, -26.4f, 0},   {7.2f, -26.4f, 6.4f, -26.4f, 0}, {6.4f, -26.4f, 6.4f, -31.9f, 0},
      {6.4f, -31.9f, -5.2f, -31.9f, 0},  {-5.2f, -31.9f, -5.2f, -41.0f, 0}, {-5.2f, -41.0f, -10.0f, -41.0f, 0}};
  for (size_t i = 0; i < sizeof(way) / sizeof(way[0]); ++i)
    stretch(way[i][0], way[i][1], way[i][2], way[i][3], way[i][4] > 0 ? tour.ground : 0.0f);
}

void obs_tour_clear(void) { memset(&tour, 0, sizeof(tour)); }

/// Going there

#define DUSK 0.22f /* seconds until it is dark */

void obs_tour_go(int number) {
  if (tour.built && (obs_tour_place(number) || number == OBS_TOUR_HOME))
    tour.going = number;
}

bool obs_tour_arrive(float feet[3], float *yaw, float *pitch) {
  if (!tour.arrive)
    return false;
  const ObsTourPlace *p = tour.going == OBS_TOUR_HOME ? &HOME : obs_tour_place(tour.going);
  tour.arrive = false;
  tour.going = 0;
  if (!p)
    return false;
  memcpy(feet, p->feet, sizeof(p->feet));
  *yaw = p->yaw;
  *pitch = p->pitch;
  return true;
}

float obs_tour_darkness(void) { return tour.dark * tour.dark * (3.0f - 2.0f * tour.dark); }

/// Time

static void find(int i) {
  /* A scale that is only whole when all of it was played. */
  static const float notes[OBS_TOUR_PLACES] = {261.6f, 293.7f, 329.6f, 392.0f, 440.0f, 523.3f, 587.3f, 659.3f, 784.0f};
  tour.found[i] = true;
  const int count = obs_tour_count();
  obs_light_lock(tour.lamps[i], NULL, 0);
  obs_light_set(tour.lamps[i], true);
  obs_museum_sound_swell(notes[count - 1]);
  tour.banner = i + 1;
  tour.shown_for = 0.0f;
  if (count == OBS_TOUR_PLACES)
    snprintf(tour.note, sizeof(tour.note), "All nine. Something has begun at the gates");
  else
    snprintf(tour.note, sizeof(tour.note), "%s    %d of %d", PLACES[i].note, count, OBS_TOUR_PLACES);
}

bool obs_tour_banner(const char **title, const char **note, float *alpha) {
  const ObsTourPlace *p = obs_tour_place(tour.banner);
  if (!p)
    return false;
  *title = tour.found[tour.banner - 1] ? p->name : "Not found yet";
  *note = tour.note;
  *alpha = obs_smooth(0.0f, 0.35f, tour.shown_for) * obs_smooth(5.2f, 4.4f, tour.shown_for);
  return *alpha > 0.01f;
}

/* Every few seconds a glimmer runs along the line, away from whoever looks. */
static void run_line(const float feet[3], float dt) {
  if (fabsf(feet[0]) > 300.0f)
    return;
  const float all = obs_tour_count() == OBS_TOUR_PLACES ? 1.0f : 0.0f;
  const float front = fmodf(tour.clock, 6.0f) * 11.0f;
  for (int i = 0; i < tour.pieces; ++i) {
    Piece *p = &tour.line[i];
    const float away = hypotf(p->at[0] - feet[0], p->at[2] - feet[2]) - front;
    const float want = 0.10f + 0.5f * all + 2.6f * expf(-0.5f * away * away) * obs_smooth(46.0f, 20.0f, front);
    p->shown += (want - p->shown) * (1.0f - expf(-(want > p->shown ? 14.0f : 3.0f) * dt));
    if (p->mesh >= scene->meshes.count ||
        fabsf(scene->meshes.items[p->mesh].emissiveStrength - p->shown) < 0.02f)
      continue;
    scene->meshes.items[p->mesh].emissiveStrength = p->shown;
    markMeshDirty(&context, (uint32_t)p->mesh);
  }
}

/* Nine jets, one before each post, in a round. */
static void play_fountain(const float eye[3], float dt) {
  const bool on = tour.since_all >= 0.0f;
  tour.jets += ((on ? 1.0f : 0.0f) - tour.jets) * (1.0f - expf(-0.7f * dt));
  const bool near = hypotf(eye[0] - 18.0f, eye[2] - 12.8f) < 45.0f;
  const float middle[3] = {18.0f, tour.ground + RIM, 12.8f};
  float most = 0.0f;
  for (int i = 0; on && near && i < OBS_TOUR_PLACES; ++i) {
    const float beat = 0.5f + 0.5f * sinf(tour.clock * 1.1f - 0.7f * (float)i);
    const float up = tour.jets * (4.4f + 2.8f * beat), x = post_x(i);
    most = fmaxf(most, up);
    for (int k = (int)(260.0f * dt + random01()); k > 0; --k)
      obs_spray_drop((float[]){x + 0.02f * (random01() - 0.5f), tour.ground + RIM - 0.02f, 12.4f},
                     (float[]){0.20f * (random01() - 0.5f), up * (0.95f + 0.05f * random01()), 0.35f + 0.18f * (random01() - 0.5f)},
                     0.0020f + 0.0040f * random01() * random01());
    if (tour.pool)
      obs_pool_aerate(tour.pool, x, 12.4f + 0.08f * up, 0.22f, 0.10f * up * dt);
  }
  const ObsFlow flow = {.bubbles = 1500.0f * tour.jets, .largest = 0.006f, .spray = 0.5f, .rush = 0.25f,
                        .level = 0.55f * tour.jets};
  obs_museum_sound_flow(SLOT_JETS, on && near && most > 0.5f ? &flow : NULL, middle, 4.0f);
}

void obs_tour_update(const float feet[3], const float eye[3], float dt, ObsTourLight light) {
  if (!tour.built)
    return;
  tour.clock += dt;
  tour.shown_for += dt;
  if (tour.going && !tour.arrive) {
    tour.dark = fminf(tour.dark + dt / DUSK, 1.0f);
    tour.arrive = tour.dark >= 1.0f;
  } else if (!tour.going) {
    tour.dark = fmaxf(tour.dark - dt / 0.7f, 0.0f);
  }
  for (int i = 0; i < OBS_TOUR_PLACES; ++i) {
    const float *at = PLACES[i].feet;
    if (!tour.found[i] && !tour.going && fabsf(feet[1] - at[1]) < 1.6f &&
        hypotf(feet[0] - at[0], feet[2] - at[2]) < PLACES[i].reach)
      find(i);
  }
  for (int i = 0; i < OBS_TOUR_PLACES; ++i) {
    const float level = obs_light_level(tour.lamps[i]);
    if (fabsf(level - tour.lit[i]) > 0.004f)
      show_post(i, level);
  }
  if (tour.since_all < 0.0f && obs_tour_count() == OBS_TOUR_PLACES)
    tour.since_all = 0.0f;
  run_line(feet, dt);
  if (light && hypotf(eye[0] - 18.0f, eye[2] - 8.0f) < 40.0f) {
    for (int i = 0; i < SCONCES; ++i)
      light(tour.washes[i], 6.0f, (float[]){1.0f, 0.74f, 0.42f}, 3.2f * obs_light_level(tour.sconces[i]));
    for (int k = 0; k < 3; ++k) { /* three posts to a light */
      const float level = obs_light_level(tour.lamps[3 * k]) + obs_light_level(tour.lamps[3 * k + 1]) +
                          obs_light_level(tour.lamps[3 * k + 2]);
      light((float[]){post_x(3 * k + 1), tour.ground + 1.5f, POST_Z + 0.15f}, 6.0f, (float[]){1.0f, 0.70f, 0.36f}, 1.6f * level);
    }
  }
  play_fountain(eye, dt);
}

void obs_tour_draw(Font *font) {
  if (!tour.built || !font)
    return;
  const float metre = (float)font->height / (float)font->ascent;
  const Color ink = {0.10f, 0.10f, 0.11f, 1.0f};
  text3D(font, "elsewhere", (vec3){17.0f, tour.ground + 2.95f, HOUSE_SOUTH + 0.352f}, 0.40f * metre, ink);
}

void obs_tour_link(ObsMeshLinks *links) {
  for (int i = 0; i < OBS_TOUR_PLACES; ++i)
    (void)(obs_mesh_links_add(links, scene, &tour.globes[i]) && obs_mesh_links_add(links, scene, &tour.numbers[i]));
  for (int i = 0; i < SCONCES; ++i)
    (void)obs_mesh_links_add(links, scene, &tour.bars[i]);
  for (int i = 0; i < tour.pieces; ++i)
    (void)obs_mesh_links_add(links, scene, &tour.line[i].mesh);
}
