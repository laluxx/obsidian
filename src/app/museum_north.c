/// museum_north — a room to listen in, and a stair up to the roof, where the day is
#include "museum_north.h"
#include "slow.h"
#include "museum_ambience.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_panel.h"
#include "museum_sound.h"
#include "post.h"
#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/// Where things are

/* One comes out of the warm study into a room that swallows every step, black
 * but for what is heard; and from there, along a narrow bright cut, up into
 * the open. Small, dark, and then all of the sky. */
#define OUT_W -31.0f
#define WEST -30.7f
#define EAST -21.62f
#define OUT_E -21.32f
#define SOUTH -39.2f
#define NORTH -45.2f
#define TALL 3.3f
#define SPLIT_W -29.0f /* the wall between the room and the stair */
#define SPLIT_E -28.7f
#define STEPS 18
#define FOOT_Z -43.85f /* of the stair */
#define ROOF OBS_NORTH_ROOF
#define RAIL 1.02f
#define SKY_WALL -29.6f /* the planetarium's, south of the roof */

static const float FELT[3] = {0.115f, 0.115f, 0.125f}, OAK[3] = {0.46f, 0.28f, 0.15f}, LIME[3] = {0.80f, 0.78f, 0.73f};
static const float DECK[3] = {0.52f, 0.40f, 0.28f}, BRASS[3] = {0.83f, 0.62f, 0.30f}, IRON[3] = {0.07f, 0.07f, 0.075f};
static const float RUG[3] = {0.34f, 0.17f, 0.12f};
static const float STONE[3] = {0.66f, 0.63f, 0.57f}, WARM[3] = {1.0f, 0.70f, 0.38f};

static const float DIAL_AT[2] = {-26.2f, -34.0f};
#define GNOMON 1.05f /* its tip, over the stone */
#define DIAL_TALL 0.30f
#define DIAL_WIDE 2.1f

#define BARS OBS_SPATIAL_BANDS
#define CHIMES 7
static const float CHIME_AT[3] = {-23.0f, ROOF + 2.25f, -36.9f};

static struct {
  bool built;
  size_t bars[BARS], cones[2], tubes[CHIMES], sail, scope;
  float level[BARS];
  float swing[CHIMES], speed[CHIMES], rest[CHIMES];
  int rung, room_lamp, roof_lamp;
  size_t wash;
  bool looks;
  float zoom, clock, gust;
  uint32_t random;
  ObsWaves waves; /* what the loudspeakers did lately, and where it has got to */
  ObsSlow slow;
  uint64_t heard;
} north = {.zoom = 1.0f};

/// Building

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                   ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){x0, y0, z0}, (float[]){x1, y1, z1}, color, rough, finish, surface);
}

/* A wall that scatters what it hears: wells as deep as the squares of whole
 * numbers modulo seven, which Schroeder found send sound evenly everywhere. */
static void build_diffuser(float x0, float x1, float z, float way) {
  static ObsCrate fins[256];
  size_t n = 0;
  const float wide = 0.105f;
  const int across = (int)((x1 - x0) / wide);
  for (int i = 0; i < across && n + 2 < 256; ++i)
    for (int row = 0; row < 3; ++row) {
      const int k = (i + 3 * row) * (i + 3 * row) % 7;
      const float deep = 0.05f + 0.035f * (float)k, tint = 0.72f + 0.06f * (float)k;
      fins[n++] = (ObsCrate){{x0 + wide * ((float)i + 0.5f), 0.62f + 0.92f * (float)row, z + way * 0.5f * deep},
                             {wide - 0.012f, 0.88f, deep},
                             {OAK[0] * tint, OAK[1] * tint, OAK[2] * tint}};
    }
  (void)obs_build_crates("Diffuser", fins, n, 0.55f);
}

static void build_room(void) {
  (void)part(OUT_W, -3.0f, OBS_NORTH_END, OUT_E, 0.0f, SOUTH, RUG, 1.0f, OBS_FINISH_CARPET, OBS_SURFACE_CARPET);
  (void)part(OUT_W, 0, OBS_NORTH_END, OUT_E, TALL, NORTH, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(EAST, 0, NORTH, OUT_E, TALL, SOUTH, FELT, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_CARPET);
  (void)part(SPLIT_E, TALL, NORTH - 0.3f, OUT_E, TALL + 0.3f, SOUTH, FELT, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_CARPET);
  /* Felt over the plaster, where one looks. */
  (void)part(SPLIT_E, 0, NORTH, EAST, TALL, NORTH + 0.06f, FELT, 1.0f, OBS_FINISH_CARPET, OBS_SURFACE_CARPET);
  build_diffuser(-24.6f, -21.7f, SOUTH, -1.0f);
  static ObsCrate slats[64];
  for (int i = 0; i < 52; ++i)
    slats[i] = (ObsCrate){{EAST - 0.03f, 1.62f, NORTH + 0.18f + 0.112f * (float)i}, {0.06f, 2.9f, 0.05f}, {OAK[0], OAK[1], OAK[2]}};
  (void)obs_build_crates("Slats", slats, 52, 0.5f);
  /* Clouds under the ceiling. */
  for (int i = 0; i < 3; ++i)
    (void)part(-27.6f + 2.0f * (float)i, TALL - 0.34f, -43.6f, -26.0f + 2.0f * (float)i, TALL - 0.26f, -40.6f, OAK, 0.6f,
               OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  /* What is heard, from forty hertz on the left to twelve thousand. */
  for (int i = 0; i < BARS; ++i) {
    float color[3];
    obs_hue(0.02f + 0.72f * (float)i / (float)BARS, color);
    north.bars[i] = obs_build_glow(obs_build_box((float[]){0, 0, 0}, (float[]){0.27f, 1.0f, 0.05f}, NULL, IRON, 0.5f, OBS_FINISH_PLAIN), color, 2.0f);
  }
  (void)part(-28.45f, 0.22f, NORTH + 0.06f, -21.95f, 0.30f, NORTH + 0.34f, OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  /* Two loudspeakers, with cones that move. */
  for (int i = 0; i < 2; ++i) {
    const float x = i ? -22.35f : -27.95f, z = -44.1f;
    (void)part(x - 0.22f, 0, z - 0.2f, x + 0.22f, 1.25f, z + 0.2f, (float[]){0.20f, 0.12f, 0.075f}, 0.4f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
    static const float cone[][2] = {{0, 0.012f}, {0.045f, 0.018f}, {0.05f, 0.0f}, {0.145f, 0.05f}, {0.165f, 0.058f}, {0.17f, 0.045f}, {0.17f, 0.0f}};
    for (int k = 0; k < 2; ++k) {
      const size_t at = obs_build_lathe(cone, 7, 40);
      if (at == SIZE_MAX)
        continue;
      mat4 m;
      glm_translate_make(m, (vec3){x, k ? 0.98f : 0.48f, z + 0.202f});
      glm_rotate_x(m, GLM_PI_2f, m);
      if (k)
        glm_scale_uni(m, 0.55f);
      obs_build_move(at, m);
      glm_vec3_copy((vec3){0.02f, 0.02f, 0.022f}, scene->meshes.items[at].baseColorFactor);
      if (!k)
        north.cones[i] = at;
    }
  }
  /* The desk. */
  (void)part(-26.75f, 0.0f, -42.45f, -26.60f, 0.80f, -41.75f, OAK, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  (void)part(-23.70f, 0.0f, -42.45f, -23.55f, 0.80f, -41.75f, OAK, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  (void)part(-26.75f, 0.80f, -42.45f, -23.55f, 0.87f, -41.75f, OAK, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
}

static void build_stair(void) {
  /* Its walls go on above the roof, as a rail. */
  (void)part(OUT_W, 0, OBS_NORTH_END, WEST, ROOF + RAIL, SOUTH, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(WEST, TALL, OBS_NORTH_END, SPLIT_E, ROOF + RAIL, NORTH, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(SPLIT_W, 0, FOOT_Z, SPLIT_E, ROOF + RAIL, SOUTH, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(SPLIT_W, 2.3f, NORTH, SPLIT_E, ROOF + RAIL, FOOT_Z, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  const float run = (SOUTH - FOOT_Z) / (float)STEPS, rise = ROOF / (float)STEPS;
  for (int i = 0; i < STEPS; ++i)
    (void)part(WEST, i ? rise * (float)(i - 1) : 0.0f, FOOT_Z + run * (float)i, SPLIT_W, rise * (float)(i + 1), SOUTH, STONE, 0.7f,
               OBS_FINISH_TILE, OBS_SURFACE_STONE);
  /* A line of light along the wall shows the way at night. */
  north.wash = SIZE_MAX;
  static ObsCrate lights[STEPS];
  for (int i = 0; i < STEPS; ++i)
    lights[i] = (ObsCrate){{WEST + 0.02f, rise * (float)(i + 1) + 0.12f, FOOT_Z + run * ((float)i + 0.5f)}, {0.04f, 0.035f, 0.15f}, {1, 1, 1}};
  north.wash = obs_build_glow(obs_build_crates("Stair lights", lights, STEPS, 0.5f), WARM, 5.0f);
}

static void build_roof(ObsNorthSun sun) {
  const float under = 3.6f;
  /* Boards, laid towards the view. */
  (void)part(OUT_W, under, SOUTH, OUT_E, ROOF, SKY_WALL, DECK, 0.75f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  (void)part(OUT_W, ROOF, SOUTH, WEST + 0.0f, ROOF + RAIL, SKY_WALL, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(EAST, ROOF, SOUTH, OUT_E, ROOF + RAIL, SKY_WALL, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(SPLIT_W, ROOF, SOUTH, EAST, ROOF + RAIL, SOUTH + 0.25f, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* The study's chimney. */
  static const float brick[3] = {0.34f, 0.17f, 0.12f};
  (void)part(-24.55f, ROOF, SOUTH + 0.25f, -23.25f, ROOF + 1.7f, SOUTH + 0.85f, brick, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(-24.63f, ROOF + 1.7f, SOUTH + 0.17f, -23.17f, ROOF + 1.8f, SOUTH + 0.93f, STONE, 0.7f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* The planetarium is black on both sides; up here it has a face. */
  (void)part(OUT_W, ROOF, SKY_WALL - 0.07f, OUT_E, 6.62f, SKY_WALL, LIME, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* A bench under the wall that keeps the warmth of the day. */
  (void)part(-30.2f, ROOF + 0.40f, SKY_WALL - 0.62f, -22.3f, ROOF + 0.47f, SKY_WALL - 0.12f, OAK, 0.6f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int i = 0; i < 4; ++i)
    (void)part(-30.0f + 2.5f * (float)i, ROOF, SKY_WALL - 0.56f, -29.8f + 2.5f * (float)i, ROOF + 0.40f, SKY_WALL - 0.18f, STONE, 0.8f,
               OBS_FINISH_PLASTER, OBS_SURFACE_STONE);

  /* The dial: a slab, a needle, and a mark wherever its shadow ends. */
  const float cx = DIAL_AT[0], cz = DIAL_AT[1], top = ROOF + DIAL_TALL;
  static const float slab[][2] = {{0, 0}, {DIAL_WIDE, 0}, {DIAL_WIDE, DIAL_TALL - 0.03f}, {DIAL_WIDE - 0.03f, DIAL_TALL}, {0, DIAL_TALL}};
  const size_t stone = obs_build_lathe(slab, 5, 96);
  mat4 m;
  if (stone != SIZE_MAX) {
    glm_vec3_copy((vec3){0.62f, 0.59f, 0.52f}, scene->meshes.items[stone].baseColorFactor);
    scene->meshes.items[stone].roughnessFactor = 0.8f;
    glm_translate_make(m, (vec3){cx, ROOF, cz});
    obs_build_move(stone, m);
  }
  const float half = 0.68f * DIAL_WIDE; /* a square inside it is what one steps on */
  obs_build_occluder((float[]){cx - half, ROOF, cz - half}, (float[]){cx + half, top, cz + half}, STONE, OBS_SURFACE_STONE);
  physics_static_box_create((float[]){cx, ROOF + 0.5f * DIAL_TALL, cz}, (float[]){0.92f * DIAL_WIDE, 0.5f * DIAL_TALL, 0.40f * DIAL_WIDE}, NULL, OBS_SURFACE_STONE);
  physics_static_box_create((float[]){cx, ROOF + 0.5f * DIAL_TALL, cz}, (float[]){0.40f * DIAL_WIDE, 0.5f * DIAL_TALL, 0.92f * DIAL_WIDE}, NULL, OBS_SURFACE_STONE);
  physics_static_box_create((float[]){cx, ROOF + 0.5f * DIAL_TALL, cz}, (float[]){half, 0.5f * DIAL_TALL, half}, NULL, OBS_SURFACE_STONE);
  static const float needle[][2] = {{0, 0}, {0.075f, 0}, {0.060f, 0.04f}, {0.012f, GNOMON - 0.03f}, {0, GNOMON}};
  const size_t pin = obs_build_lathe(needle, 5, 24);
  if (pin != SIZE_MAX) {
    Mesh *n = &scene->meshes.items[pin];
    glm_vec3_copy((vec3){0.72f, 0.45f, 0.15f}, n->baseColorFactor);
    n->metallicFactor = 1.0f;
    n->roughnessFactor = 0.3f;
    glm_translate_make(m, (vec3){cx, top, cz});
    obs_build_move(pin, m);
  }
  static ObsCrate marks[40];
  size_t count = 0;
  for (int i = 0; sun && i <= 32 && count < 40; ++i) {
    const float time = (float)i / 16.0f;
    vec3 d;
    sun(time, d);
    if (d[1] > -0.05f)
      continue;
    const float x = -GNOMON * d[0] / d[1], z = -GNOMON * d[2] / d[1];
    if (hypotf(x, z) > DIAL_WIDE - 0.12f)
      continue;
    const float size = i % 16 == 0 ? 0.13f : i % 4 == 0 ? 0.07f : 0.026f;
    marks[count++] = (ObsCrate){{cx + x, top + 0.012f, cz + z}, {size, 0.04f, size}, {BRASS[0], BRASS[1], BRASS[2]}};
  }
  (void)obs_build_crates("Hours", marks, count, 0.35f);
  static const char *const names[3] = {"morning", "noon", "evening"};
  for (int i = 0; sun && i < 3; ++i) { /* read by whoever comes from the stair */
    vec3 d;
    sun(i == 2 ? 1.62f : (float)i, d);
    const float reach = fminf(-GNOMON * hypotf(d[0], d[2]) / d[1], DIAL_WIDE - 0.35f), way = hypotf(d[0], d[2]);
    glm_mat4_identity(m);
    glm_vec3_copy((vec3){0, 0, 1}, m[0]);
    glm_vec3_copy((vec3){1, 0, 0}, m[1]);
    glm_vec3_copy((vec3){0, 1, 0}, m[2]);
    glm_vec3_copy((vec3){cx + reach * d[0] / way - 0.04f, top + 0.012f, cz + reach * d[2] / way + (i == 2 ? 0.12f : -0.52f)}, m[3]);
    (void)obs_build_text(names[i], m, 0.12f, IRON, 0.0f);
  }

  /* Chimes from a bracket on the chimney. */
  (void)part(CHIME_AT[0] - 0.32f, CHIME_AT[1], CHIME_AT[2] - 0.32f, CHIME_AT[0] + 0.32f, CHIME_AT[1] + 0.035f, CHIME_AT[2] + 0.32f, OAK, 0.5f,
             OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  (void)part(CHIME_AT[0] - 0.03f, CHIME_AT[1] + 0.035f, SOUTH + 0.85f, CHIME_AT[0] + 0.03f, CHIME_AT[1] + 0.095f, CHIME_AT[2] + 0.1f, IRON, 0.5f,
             OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  (void)part(CHIME_AT[0] - 0.05f, ROOF, SOUTH + 0.85f, CHIME_AT[0] + 0.05f, CHIME_AT[1] + 0.095f, SOUTH + 0.95f, IRON, 0.5f,
             OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  for (int i = 0; i < CHIMES; ++i)
    north.tubes[i] = obs_build_box((float[]){0, 0, 0}, (float[]){0.034f, 0.62f + 0.075f * (float)i, 0.034f}, NULL, (float[]){0.86f, 0.87f, 0.90f},
                                   0.22f, OBS_FINISH_STEEL);
  north.sail = obs_build_box((float[]){0, 0, 0}, (float[]){0.16f, 0.10f, 0.012f}, NULL, BRASS, 0.3f, OBS_FINISH_STEEL);

  /* A telescope, towards the meadow. */
  const float tx = -22.35f, tz = -31.6f;
  (void)part(tx - 0.04f, ROOF, tz - 0.04f, tx + 0.04f, ROOF + 1.22f, tz + 0.04f, IRON, 0.4f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  static const float tube[][2] = {{0, 0}, {0.03f, 0}, {0.03f, 0.10f}, {0.042f, 0.12f}, {0.042f, 0.52f}, {0.058f, 0.54f}, {0.058f, 0.80f},
                                  {0.066f, 0.80f}, {0.066f, 0.86f}, {0.052f, 0.86f}, {0.052f, 0.80f}, {0, 0.80f}};
  north.scope = obs_build_lathe(tube, 12, 32);
  if (north.scope != SIZE_MAX) {
    Mesh *t = &scene->meshes.items[north.scope];
    glm_vec3_copy((vec3){0.72f, 0.45f, 0.15f}, t->baseColorFactor);
    t->metallicFactor = 1.0f;
    t->roughnessFactor = 0.25f;
    glm_translate_make(m, (vec3){tx - 0.38f, ROOF + 1.24f, tz});
    glm_rotate_z(m, -GLM_PI_2f + 0.10f, m);
    obs_build_move(north.scope, m);
  }
}

void obs_north_build(ObsNorthSun sun) {
  memset(&north, 0, sizeof(north));
  north.zoom = 1.0f;
  north.random = 313u;
  build_room();
  build_stair();
  build_roof(sun);
  north.built = true;
}

/// What can be touched

static float get_bus(int bus) { return 0.5f * obs_museum_sound_bus((ObsMuseumBus)bus); }
static void set_bus(int bus, float v) { obs_museum_sound_set_bus((ObsMuseumBus)bus, 2.0f * v); }
static void say_bus(int bus, float v, char *line, size_t size) {
  (void)bus;
  if (v < 0.01f)
    snprintf(line, size, "silent");
  else
    snprintf(line, size, "%+.0f dB", (double)(20.0f * log10f(2.0f * v)));
}
static float s_echo = 0.5f;
static float get_echo(int unused) { (void)unused; return s_echo; }
static void set_echo(int unused, float v) { (void)unused; s_echo = v; obs_spatial_set_reverb(2.0f * v); }

static void press_place(int place) { obs_ambience_borrow((ObsAmbience)place); }
/* What one sees of it is a matter of taste, so it outlives the room. */
static float s_seen = 0.6f;
static float get_seen(int unused) { (void)unused; return s_seen; }
static void set_seen(int unused, float v) { (void)unused; s_seen = v; }
static void say_seen(int unused, float v, char *line, size_t size) {
  (void)unused;
  if (v < 0.01f)
    snprintf(line, size, "still air");
  else
    snprintf(line, size, "%.0f %%, a hundred times slower", (double)(v * 100.0f));
}

static bool lit_place(int place) { return obs_ambience_borrowed() == (ObsAmbience)place; }

static void chime(int i, float force) {
  static const float hz[CHIMES] = {1174.7f, 987.8f, 880.0f, 739.99f, 659.26f, 587.33f, 493.88f};
  const ObsMatter metal = obs_foley_ground(OBS_SURFACE_METAL).body.matter;
  north.speed[i] += (i % 2 ? -1.0f : 1.0f) * 1.6f * force;
  north.rest[i] = 0.35f;
  ++north.rung;
  obs_museum_sound_bar(&metal, hz[i], force, (float[]){CHIME_AT[0], CHIME_AT[1] - 0.4f, CHIME_AT[2]});
}
static void press_chime(int i) { chime(i, 0.6f); }
static void press_scope(int unused) { (void)unused; north.looks = true; }

void obs_north_panels(int hour) {
#define DIAL(name, get, set, say, arg) {name, obs_panel_grab, NULL, obs_panel_dial(&(ObsPanelDial){get, set, say, arg})}
  const ObsPanelButton faders[] = {
      DIAL("Steps", get_bus, set_bus, say_bus, OBS_BUS_STEPS), DIAL("Things", get_bus, set_bus, say_bus, OBS_BUS_THINGS),
      DIAL("Music", get_bus, set_bus, say_bus, OBS_BUS_MUSIC), DIAL("Weather", get_bus, set_bus, say_bus, OBS_BUS_WEATHER),
      DIAL("Animals", get_bus, set_bus, say_bus, OBS_BUS_LIFE), DIAL("Water", get_bus, set_bus, say_bus, OBS_BUS_WATER),
      DIAL("The rooms", get_bus, set_bus, say_bus, OBS_BUS_ROOMS), DIAL("Echo", get_echo, set_echo, NULL, 0),
      DIAL("Visible", get_seen, set_seen, say_seen, 0)};
  obs_panel_scale(2.0f);
  (void)obs_panel_add(&(ObsPanelPlace){{-25.15f, 1.01f, -41.93f}, 90, 2.0f}, faders, sizeof(faders) / sizeof(faders[0]));
  const ObsPanelButton places[] = {
      {"This room", press_place, NULL, OBS_AMBIENCE_COUNT}, {"The meadow", press_place, lit_place, OBS_AMBIENCE_MEADOW},
      {"The baths", press_place, lit_place, OBS_AMBIENCE_BATHS}, {"The deep", press_place, lit_place, OBS_AMBIENCE_DEEP},
      {"The rose hill", press_place, lit_place, OBS_AMBIENCE_HILL}, {"The lamps", press_place, lit_place, OBS_AMBIENCE_LAMPS},
      {"The planets", press_place, lit_place, OBS_AMBIENCE_PLANETS}, {"Nothing at all", press_place, lit_place, OBS_AMBIENCE_SILENCE}};
  (void)obs_panel_add(&(ObsPanelPlace){{-25.15f, 1.15f, -42.22f}, 90, 2.0f}, places, sizeof(places) / sizeof(places[0]));
  obs_panel_scale(1.0f);
#undef DIAL
  if (hour >= 0)
    for (int k = 0; k < 3; ++k)
      (void)obs_panel_add_target((float[]){DIAL_AT[0], ROOF + DIAL_TALL + 0.15f + 0.34f * (float)k, DIAL_AT[1]}, 0.24f,
                                 &(ObsPanelButton){"The hour", obs_panel_grab, NULL, hour});
  for (int i = 0; i < CHIMES; ++i) {
    const float a = 6.2831853f * (float)i / CHIMES;
    (void)obs_panel_add_target((float[]){CHIME_AT[0] + 0.2f * cosf(a), CHIME_AT[1] - 0.42f, CHIME_AT[2] + 0.2f * sinf(a)}, 0.10f,
                               &(ObsPanelButton){"Ring it", press_chime, NULL, i});
  }
  (void)obs_panel_add_target((float[]){-22.35f, ROOF + 1.24f, -31.6f}, 0.26f, &(ObsPanelButton){"Hold, and look through", press_scope, NULL, 0});

  static const float white[3] = {1.0f, 0.86f, 0.66f};
  const size_t reading = obs_build_glow(obs_build_box((float[]){-25.15f, 2.52f, -42.05f}, (float[]){2.6f, 0.03f, 0.05f}, NULL, white, 0.6f, OBS_FINISH_PLAIN), white, 4.0f);
  north.room_lamp = obs_light_add(OBS_LIGHT_TUBE, (float[]){-25.15f, 2.52f, -42.05f}, 0.22f, reading);
  obs_light_reach(north.room_lamp, (float[]){-24.2f, 2.52f, -42.05f}, 0.22f);
  obs_light_reach(north.room_lamp, (float[]){-26.1f, 2.52f, -42.05f}, 0.22f);
  const size_t line = obs_build_glow(obs_build_box((float[]){-26.2f, ROOF + 2.1f, SKY_WALL - 0.10f}, (float[]){7.4f, 0.04f, 0.06f}, NULL, WARM, 0.6f, OBS_FINISH_PLAIN), WARM, 3.0f);
  north.roof_lamp = obs_light_add(OBS_LIGHT_TUBE, (float[]){-26.2f, ROOF + 2.1f, SKY_WALL - 0.05f}, 0.25f, line);
}

void obs_north_clear(void) {
  obs_post_set_waves(NULL);
  memset(&north, 0, sizeof(north));
  north.zoom = 1.0f;
}
float obs_north_zoom(void) { return north.zoom; }
float obs_north_waves(void) { return north.waves.seen; }
int obs_north_rung(void) { return north.rung; }

/// Time

static void show_bars(float dt) {
  float now[BARS];
  obs_spatial_bands(now);
  for (int i = 0; i < BARS; ++i) {
    /* Sixty decibels from the shelf to the top; high sounds carry less. */
    const float db = 20.0f * log10f(now[i] * (1.0f + 0.16f * (float)i) + 1.0e-6f);
    const float want = fminf(fmaxf((db + 64.0f) / 58.0f, 0.0f), 1.0f);
    north.level[i] = obs_ease(north.level[i], want, want > north.level[i] ? 30.0f : 5.0f, dt);
    const float tall = 0.02f + 2.3f * north.level[i];
    float color[3];
    obs_hue(0.02f + 0.72f * (float)i / (float)BARS, color);
    mat4 m;
    glm_translate_make(m, (vec3){-28.12f + 0.396f * (float)i, 0.32f + 0.5f * tall, NORTH + 0.18f});
    glm_scale(m, (vec3){1.0f, tall, 1.0f});
    obs_build_move(north.bars[i], m);
    obs_build_shine(north.bars[i], color, 0.5f + 5.0f * north.level[i]);
  }
  for (int i = 0; i < 2; ++i) { /* a cone goes where the bass pushes it */
    mat4 m;
    const float push = 0.016f * (north.level[2] + north.level[4]) * sinf(43.0f * north.clock);
    glm_translate_make(m, (vec3){i ? -22.35f : -27.95f, 0.48f, -43.898f + push});
    glm_rotate_x(m, GLM_PI_2f, m);
    obs_build_move(north.cones[i], m);
  }
}

/* What is really heard, at its true length and a hundredth of its speed: rings
 * leave both loudspeakers, meet, and come back from the wall behind whoever listens. */
static void shake_air(const float eye[3], float dt) {
  ObsWaves *w = &north.waves;
  float mono[1024];
  for (uint32_t n; (n = obs_spatial_heard(&north.heard, mono, 1024)) > 0;)
    obs_slow_hear(&north.slow, mono, n);
  obs_slow_travel(&north.slow, 3.43f * dt, dt);
  for (int i = 0; i < 4; ++i) {
    const bool echo = i > 1;
    const float z = -43.86f;
    memcpy(w->at[i], (float[]){i % 2 ? -22.35f : -27.95f, 0.62f, echo ? 2.0f * SOUTH - z : z, echo ? 0.45f : 1.0f}, sizeof(w->at[i]));
  }
  memcpy(w->low, (float[]){SPLIT_E, 0.0f, NORTH}, sizeof(w->low));
  memcpy(w->high, (float[]){EAST, TALL, SOUTH}, sizeof(w->high));
  const float away = obs_outside(eye[0], eye[2], SPLIT_E, EAST, NORTH, SOUTH);
  w->seen = eye[1] < TALL ? 1.6f * s_seen * obs_smooth(3.0f, 0.5f, away) : 0.0f;
  if (w->seen > 0.0f) {
    _Static_assert(OBS_WAVE_LINE == OBS_SLOW_LINE && OBS_WAVE_RAYS == OBS_SLOW_RAYS, "one is a copy of the other");
    obs_slow_rays(&north.slow, w->ray);
    memcpy(w->line, north.slow.line, sizeof(w->line));
    w->part = north.slow.part;
  }
  obs_post_set_waves(w);
}

static void swing_chimes(float wind, float dt) {
  north.gust = obs_ease(north.gust, obs_random01(&north.random), 0.9f, dt);
  const float push = wind * wind * (0.3f + 1.4f * north.gust);
  for (int i = 0; i <= CHIMES; ++i) {
    const float a = 6.2831853f * (float)i / CHIMES;
    mat4 m;
    if (i == CHIMES) { /* the sail that drives the clapper */
      glm_translate_make(m, (vec3){CHIME_AT[0] + 0.10f * push * sinf(2.3f * north.clock), CHIME_AT[1] - 1.32f, CHIME_AT[2]});
      glm_rotate_y(m, 0.8f * sinf(0.7f * north.clock) + push * sinf(3.1f * north.clock), m);
      obs_build_move(north.sail, m);
      break;
    }
    north.rest[i] = fmaxf(north.rest[i] - dt, 0.0f);
    if (north.rest[i] <= 0.0f && obs_random01(&north.random) < 0.75f * push * dt)
      chime(i, 0.05f + 0.20f * push * obs_random01(&north.random));
    north.speed[i] += (-26.0f * north.swing[i] - 1.1f * north.speed[i]) * dt;
    north.swing[i] += north.speed[i] * dt;
    const float tall = 0.62f + 0.075f * (float)i;
    glm_translate_make(m, (vec3){CHIME_AT[0] + 0.2f * cosf(a), CHIME_AT[1] - 0.06f, CHIME_AT[2] + 0.2f * sinf(a)});
    glm_rotate_z(m, 0.16f * north.swing[i] + 0.03f * push * sinf(2.0f * north.clock + a), m);
    glm_translate(m, (vec3){0, -0.5f * tall, 0});
    obs_build_move(north.tubes[i], m);
  }
}

void obs_north_update(const float eye[3], float wind, bool hold, float dt, ObsNorthLight light) {
  if (!north.built)
    return;
  north.looks = north.looks && hold;
  north.zoom = obs_ease(north.zoom, north.looks ? 6.0f : 1.0f, 7.0f, dt);
  if (fabsf(north.zoom - 1.0f) < 0.002f)
    north.zoom = 1.0f;
  const float away = obs_outside(eye[0], eye[2], OUT_W, OUT_E, OBS_NORTH_END, SKY_WALL);
  if (away > 12.0f || fabsf(eye[0]) > 200.0f) {
    north.waves.seen = 0.0f;
    obs_post_set_waves(NULL);
    return;
  }
  north.clock = fmodf(north.clock + dt, 3600.0f);
  show_bars(dt);
  shake_air(eye, dt);
  swing_chimes(wind, dt);
  if (!light || away > 3.0f)
    return;
  if (eye[1] < 3.4f) {
    if (eye[2] > SOUTH + 1.5f)
      return;
    light((float[]){-25.15f, 2.35f, -41.95f}, 6.5f, WARM, 16.0f * obs_light_level(north.room_lamp));
    /* The bars light the room with whatever is loud. */
    for (int g = 0; g < 3; ++g) {
      float color[3] = {0}, sum = 0.0f;
      for (int i = g * 5; i < g * 5 + 6 && i < BARS; ++i) {
        float c[3];
        obs_hue(0.02f + 0.72f * (float)i / (float)BARS, c);
        for (int a = 0; a < 3; ++a)
          color[a] += c[a] * north.level[i];
        sum += north.level[i];
      }
      if (sum > 0.05f)
        light((float[]){-27.2f + 2.1f * (float)g, 1.2f, NORTH + 0.7f}, 6.0f, (float[]){color[0] / sum, color[1] / sum, color[2] / sum}, 2.2f * sum);
    }
    light((float[]){-29.9f, 1.9f, -43.6f}, 4.0f, WARM, 2.0f);
    light((float[]){-29.9f, 3.4f, -41.0f}, 4.0f, WARM, 2.0f);
  } else {
    for (int i = 0; i < 2; ++i)
      light((float[]){-28.4f + 4.4f * (float)i, ROOF + 1.9f, SKY_WALL - 0.4f}, 6.0f, WARM, 4.0f * obs_light_level(north.roof_lamp));
  }
}

void obs_north_link(ObsMeshLinks *links) {
  size_t *lists[] = {north.bars, north.cones, north.tubes, &north.sail, &north.scope, &north.wash};
  static const int counts[] = {BARS, 2, CHIMES, 1, 1, 1};
  for (int l = 0; l < 6; ++l)
    for (int i = 0; i < counts[l]; ++i)
      (void)obs_mesh_links_add(links, scene, &lists[l][i]);
}
