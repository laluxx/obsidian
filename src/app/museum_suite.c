/// museum_suite — three rooms along the west: music, the sky, and a study
#include "museum_suite.h"
#include "context.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_north.h"
#include "museum_panel.h"
#include "museum_sound.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/// Where things are

/* One behind the other, on one line of doors: a tall bright room to be heard
 * in, a black one without a size, and a low warm one to sit down in. */
#define WEST -30.7f
#define EAST -21.62f
#define OUT_W -31.0f
#define OUT_E -21.32f /* the wings' own wall */
#define MUSIC_S -8.2f
#define MUSIC_N -19.4f
#define SKY_S -19.7f
#define SKY_N -29.3f
#define STUDY_S -29.6f
#define STUDY_N -38.9f
#define THICK 0.3f
#define CLOCK_Z -32.4f
#define MUSIC_TALL 5.6f
#define SKY_TALL 6.3f
#define STUDY_TALL 3.3f

static const float PLASTER[3] = {0.84f, 0.82f, 0.78f}, NIGHT[3] = {0.055f, 0.055f, 0.075f};
static const float MOSS[3] = {0.20f, 0.29f, 0.25f}, OAK[3] = {0.46f, 0.28f, 0.15f}, DARK_OAK[3] = {0.24f, 0.13f, 0.07f};
static const float FLOOR[3] = {0.50f, 0.47f, 0.43f}, BRASS[3] = {0.83f, 0.62f, 0.30f}, IRON[3] = {0.07f, 0.07f, 0.075f};
static const float WARM[3] = {1.0f, 0.70f, 0.38f};

/// State

#define KEYS 24
#define WHITES 14
#define PIPES 17
#define PLANETS 8
#define EMBERS 9
#define KEY_W 0.60f
#define KEYS_WEST -30.36f
#define KEYS_N -13.5f
#define KEYS_S -10.9f
#define BLACKS_S -12.0f

static const float SUN_AT[3] = {-26.2f, 1.45f, -24.5f};
#define HEAVEN 4.25f /* how far away the stars are */

typedef struct {
  const char *name, *says;
  float shown, bends, years, radius, color[3]; /* half its orbit's length here; eccentricity */
} Planet;
static const Planet SKY[PLANETS] = {
    {"Mercury", "Mercury. A year of 88 days, on the most crooked path", 0.52f, 0.206f, 0.241f, 0.028f, {0.55f, 0.50f, 0.46f}},
    {"Venus", "Venus. A day there outlasts the year", 0.76f, 0.007f, 0.615f, 0.045f, {0.86f, 0.74f, 0.50f}},
    {"Earth", "Earth. You are here", 1.02f, 0.017f, 1.0f, 0.048f, {0.12f, 0.30f, 0.62f}},
    {"Mars", "Mars. Its path told Kepler that orbits are not circles", 1.30f, 0.093f, 1.881f, 0.036f, {0.72f, 0.27f, 0.12f}},
    {"Jupiter", "Jupiter. Twelve of our years, and the weight of all the others twice over", 1.80f, 0.048f, 11.86f, 0.125f, {0.78f, 0.62f, 0.46f}},
    {"Saturn", "Saturn. It would float", 2.35f, 0.054f, 29.45f, 0.105f, {0.84f, 0.72f, 0.48f}},
    {"Uranus", "Uranus. It rolls around the sun on its side", 2.85f, 0.047f, 84.0f, 0.070f, {0.55f, 0.78f, 0.80f}},
    {"Neptune", "Neptune. Found with a pencil, before anybody saw it", 3.30f, 0.009f, 164.8f, 0.068f, {0.20f, 0.34f, 0.78f}}};
static const float PACES[4] = {0.0f, 0.1f, 1.667f, -0.1f}; /* years in a second */

static struct {
  bool built;
  size_t keys[KEYS], pipes[PIPES], mouths[PIPES];
  float key_glow[KEYS], pipe_glow[PIPES];
  float key_at[KEYS][3], pipe_at[PIPES][3], pipe_hz[PIPES];
  int voice, stood, played; /* strings, bars, pipes; the key underfoot */
  float tune;
  int note;
  /* What somebody played, to be heard again. */
  struct { float at, force; int key; } kept[256];
  int kept_count, kept_next;
  float kept_for, kept_time;
  enum { TAPE_OFF, TAPE_ARMED, TAPE_RECORDS, TAPE_PLAYS } tape;
  float octave;
  int music_lamp;

  size_t sun, planets[PLANETS], arms[PLANETS], ring, moon, stars, lines;
  int sun_lamp, first_planet, pace;
  bool drawn;       /* the constellations */
  double years;
  float heaven, lines_glow, speed, free;

  size_t shade, embers[EMBERS], hands[3], pendulum;
  float beat;
  bool tock;
  int lamp, fire, clock_lamp;
  size_t reading;
  float clock;
} suite = {.stood = -1};

/// Building blocks

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                   ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){x0, y0, z0}, (float[]){x1, y1, z1}, color, rough, finish, surface);
}
/* A wall along z with one doorway, or along x. */
static void wall_z(float x0, float x1, float north, float south, float tall, float door_n, float door_s, float top,
                   const float color[3], ObsFinish finish) {
  (void)part(x0, 0, north, x1, tall, door_n, color, 0.9f, finish, OBS_SURFACE_STONE);
  (void)part(x0, 0, door_s, x1, tall, south, color, 0.9f, finish, OBS_SURFACE_STONE);
  (void)part(x0, top, door_n, x1, tall, door_s, color, 0.9f, finish, OBS_SURFACE_STONE);
}
static void wall_x(float west, float east, float z0, float z1, float tall, const float color[3], ObsFinish finish) {
  const float w = OBS_SUITE_LIQUIDS_W, e = OBS_SUITE_LIQUIDS_E, top = 2.45f;
  (void)part(west, 0, z0, w, tall, z1, color, 0.9f, finish, OBS_SURFACE_STONE);
  (void)part(e, 0, z0, east, tall, z1, color, 0.9f, finish, OBS_SURFACE_STONE);
  (void)part(w, top, z0, e, tall, z1, color, 0.9f, finish, OBS_SURFACE_STONE);
}

/* Something hung up that throws its light down. */
static size_t hang(const float at[3], float above, float wide, const float outside[3]) {
  const float line[][2] = {{0.03f, 0.16f}, {wide, 0.0f}, {wide - 0.006f, 0.0f}, {0.024f, 0.152f}};
  const size_t shade = obs_build_lathe(line, 4, 40);
  if (shade != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[shade];
    glm_vec3_copy((float *)outside, m->baseColorFactor);
    m->roughnessFactor = 0.35f;
    glm_translate_make(m->model, (float *)at);
    glm_mat4_copy(m->model, m->local_transform);
  }
  (void)obs_build_box((float[]){at[0], 0.5f * (at[1] + 0.16f + above), at[2]}, (float[]){0.012f, above - at[1] - 0.16f, 0.012f},
                      NULL, IRON, 0.6f, OBS_FINISH_PLAIN);
  return shade;
}

/// Music

static int white(int key) { /* its place among the white ones, or -1 */
  static const int8_t place[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
  return place[key % 12] < 0 ? -1 : key / 12 * 7 + place[key % 12];
}

static void build_music(void) {
  (void)part(OUT_W, -3.0f, SKY_S, OUT_E, 0.0f, MUSIC_S + THICK, FLOOR, 0.35f, OBS_FINISH_TILE, OBS_SURFACE_STONE);
  /* The west side carries the pipes; above them comes the evening. */
  (void)part(OUT_W, -0.5f, MUSIC_N - THICK, WEST, 4.25f, MUSIC_S + THICK, PLASTER, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OUT_W, 5.15f, MUSIC_N - THICK, WEST, MUSIC_TALL, MUSIC_S + THICK, PLASTER, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  for (int i = 0; i <= 6; ++i) {
    const float z = MUSIC_N - THICK + (MUSIC_S - MUSIC_N + 2 * THICK - 0.35f) * (float)i / 6.0f;
    (void)part(OUT_W, 4.25f, z, WEST, 5.15f, z + 0.35f, PLASTER, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  }
  wall_z(EAST, OUT_E, MUSIC_N - THICK, MUSIC_S + THICK, MUSIC_TALL, OBS_SUITE_MUSIC_N, OBS_SUITE_MUSIC_S, OBS_SUITE_DOOR, PLASTER, OBS_FINISH_PLASTER);
  wall_x(WEST, EAST, MUSIC_S, MUSIC_S + THICK, MUSIC_TALL, PLASTER, OBS_FINISH_PLASTER);
  wall_x(WEST, EAST, MUSIC_N - THICK, MUSIC_N, SKY_TALL, PLASTER, OBS_FINISH_PLASTER);
  (void)part(OUT_W, MUSIC_TALL, MUSIC_N - THICK, OUT_E, MUSIC_TALL + THICK, MUSIC_S + THICK, PLASTER, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* Baffles under the ceiling: a hall for music is never flat. */
  for (int i = 0; i < 7; ++i) {
    const float z = MUSIC_N + 0.9f + 1.55f * (float)i;
    (void)part(WEST, MUSIC_TALL - 0.55f, z, EAST, MUSIC_TALL, z + 0.10f, OAK, 0.6f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  }

  /* Keys as large as steps, ivory and ebony. */
  (void)part(KEYS_WEST - 0.08f, 0.0f, KEYS_N - 0.08f, KEYS_WEST + KEY_W * WHITES + 0.08f, 0.012f, KEYS_S + 0.08f, IRON, 0.4f,
             OBS_FINISH_PLAIN, OBS_SURFACE_WOOD);
  for (int k = 0; k < KEYS; ++k) {
    const int w = white(k), left = w >= 0 ? w : white(k - 1);
    const float x = KEYS_WEST + KEY_W * (float)(w >= 0 ? left : left + 1);
    float low[3] = {x + 0.008f, 0.0f, KEYS_N}, high[3] = {x + KEY_W - 0.008f, 0.030f, KEYS_S};
    if (w < 0) {
      low[0] = x - 0.16f;
      high[0] = x + 0.16f;
      high[1] = 0.075f;
      high[2] = BLACKS_S;
    }
    suite.keys[k] = part(low[0], low[1], low[2], high[0], high[1], high[2], w < 0 ? (float[]){0.11f, 0.11f, 0.12f} : (float[]){0.93f, 0.91f, 0.86f},
                         w < 0 ? 0.18f : 0.28f, OBS_FINISH_PLAIN, OBS_SURFACE_WOOD);
    memcpy(suite.key_at[k], (float[]){0.5f * (low[0] + high[0]), high[1], w < 0 ? KEYS_N + 0.7f : KEYS_S - 0.6f}, sizeof(suite.key_at[k]));
  }

  /* Pipes, the longest in the middle; each really as long as it sounds, or half
   * as long: closed at the top it reaches an octave deeper. */
  for (int i = 0; i < PIPES; ++i) {
    static const int8_t order[PIPES] = {16, 14, 12, 10, 8, 6, 4, 2, 0, 1, 3, 5, 7, 9, 11, 13, 15};
    static const int8_t scale[7] = {0, 2, 4, 5, 7, 9, 11};
    const int note = order[i];
    const float hz = 130.81f * exp2f((float)(note / 7) + (float)scale[note % 7] / 12.0f);
    const float body = 343.0f / (4.0f * hz) * 3.6f, wide = 0.055f + 0.0085f * body * 3.0f + 0.03f;
    const float tall = fminf(0.5f + body, 3.75f), z = 0.5f * (MUSIC_N + MUSIC_S) + 0.60f * (float)(i - 8);
    const float line[][2] = {{0.0f, 0.45f}, {0.018f, 0.45f}, {0.6f * wide, 0.85f}, {wide, 0.92f}, {wide, 0.95f + tall * 0.8f},
                             {wide * 0.86f, 0.95f + tall * 0.8f}, {wide * 0.86f, 0.93f + tall * 0.72f}, {0, 0.93f + tall * 0.72f}};
    const float at[3] = {WEST + 0.42f, 0.0f, z};
    suite.pipes[i] = obs_build_lathe(line, 8, 28);
    if (suite.pipes[i] != SIZE_MAX) {
      Mesh *m = &scene->meshes.items[suite.pipes[i]];
      glm_vec3_copy(i % 2 ? (vec3){0.86f, 0.85f, 0.82f} : (vec3){0.90f, 0.68f, 0.36f}, m->baseColorFactor);
      m->metallicFactor = 1.0f;
      m->roughnessFactor = 0.26f;
      glm_translate_make(m->model, (float *)at);
      glm_mat4_copy(m->model, m->local_transform);
    }
    suite.mouths[i] = obs_build_box((float[]){at[0] + wide - 0.004f, 1.02f, z}, (float[]){0.018f, 0.055f, 1.1f * wide}, NULL, IRON, 0.5f, OBS_FINISH_PLAIN);
    memcpy(suite.pipe_at[i], (float[]){at[0] + wide, 1.05f, z}, sizeof(suite.pipe_at[i]));
    suite.pipe_hz[i] = hz;
  }
  (void)part(WEST, 0.0f, MUSIC_N + 0.35f, WEST + 0.80f, 0.46f, MUSIC_S - 0.35f, DARK_OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
}

void obs_suite_pipe(int i) {
  if (!suite.built || i < 0 || i >= PIPES)
    return;
  suite.pipe_glow[i] = 1.0f;
  obs_museum_sound_pipe(suite.pipe_hz[i], 1.5f, 0.9f, suite.pipe_at[i]);
}

void obs_suite_key(int key, float force) {
  if (!suite.built)
    return;
  if (suite.tape == TAPE_ARMED) { /* it begins with the first note */
    suite.tape = TAPE_RECORDS;
    suite.kept_time = 0.0f;
  }
  if (suite.tape == TAPE_RECORDS && suite.kept_count < 256) {
    suite.kept[suite.kept_count].at = suite.kept_time;
    suite.kept[suite.kept_count].force = force;
    suite.kept[suite.kept_count++].key = key;
  }
  const float hz = 261.63f * exp2f((float)key / 12.0f + suite.octave);
  const int shown = (key % KEYS + KEYS) % KEYS;
  const float *at = suite.key_at[shown];
  const float from[3] = {at[0], 0.3f, at[2]};
  suite.key_glow[shown] = fmaxf(suite.key_glow[shown], 0.55f + 0.45f * force);
  ++suite.played;
  if (suite.voice == 0) {
    obs_museum_sound_string(hz, 0.35f + 0.6f * force, from);
  } else if (suite.voice == 1) {
    const ObsPbr brass = {.color = {0.9f, 0.7f, 0.4f}, .metallic = 1.0f, .roughness = 0.2f};
    const ObsMatter matter = obs_matter_from_pbr(&brass, OBS_SURFACE_METAL);
    obs_museum_sound_bar(&matter, hz, 0.2f + 0.6f * force, from);
  } else {
    int nearest = 0;
    for (int i = 1; i < PIPES; ++i)
      if (fabsf(suite.pipe_hz[i] - hz) < fabsf(suite.pipe_hz[nearest] - hz))
        nearest = i;
    suite.pipe_glow[nearest] = 1.0f;
    obs_museum_sound_pipe(hz, 0.35f + 0.4f * force, 0.8f, suite.pipe_at[nearest]);
  }
}
int obs_suite_keys_played(void) { return suite.played; }

static int key_under(float x, float z) {
  if (z < KEYS_N || z > KEYS_S || x < KEYS_WEST || x >= KEYS_WEST + KEY_W * WHITES)
    return -1;
  const float along = (x - KEYS_WEST) / KEY_W;
  if (z < BLACKS_S)
    for (int k = 0; k < KEYS; ++k)
      if (white(k) < 0 && fabsf(along - (float)(white(k - 1) + 1)) < 0.16f / KEY_W)
        return k;
  for (int k = 0; k < KEYS; ++k)
    if (white(k) == (int)along)
      return k;
  return -1;
}

void obs_suite_touch(const float at[3], float force) {
  const int key = suite.built && at[1] < 0.45f && at[1] > -0.2f ? key_under(at[0], at[2]) : -1;
  if (key >= 0)
    obs_suite_key(key, fminf(force, 1.0f));
}

/* Once to record, once more to hear it go round, and again to stop. */
static void press_tape(int unused) {
  (void)unused;
  switch (suite.tape) {
  case TAPE_OFF:
    suite.tape = TAPE_ARMED;
    suite.kept_count = 0;
    break;
  case TAPE_RECORDS:
    suite.kept_for = fmaxf(suite.kept_time, 0.5f);
    suite.kept_time = 0.0f;
    suite.kept_next = 0;
    suite.tape = TAPE_PLAYS;
    break;
  default: suite.tape = TAPE_OFF; break;
  }
}
static bool lit_tape(int unused) {
  (void)unused;
  return suite.tape == TAPE_PLAYS || (suite.tape == TAPE_ARMED && fmodf(suite.clock, 1.0f) < 0.5f) ||
         (suite.tape == TAPE_RECORDS && fmodf(suite.clock, 0.4f) < 0.2f);
}
static void run_tape(float dt) {
  if (suite.tape != TAPE_RECORDS && suite.tape != TAPE_PLAYS)
    return;
  suite.kept_time += dt;
  if (suite.tape == TAPE_RECORDS) {
    if (suite.kept_time > 40.0f || suite.kept_count == 256)
      press_tape(0);
    return;
  }
  if (suite.kept_time >= suite.kept_for) {
    suite.kept_time -= suite.kept_for;
    suite.kept_next = 0;
  }
  while (suite.kept_next < suite.kept_count && suite.kept[suite.kept_next].at <= suite.kept_time) {
    const int n = suite.kept_next++;
    obs_suite_key(suite.kept[n].key, suite.kept[n].force);
  }
}
static float get_octave(int unused) { (void)unused; return 0.5f * (suite.octave + 1.0f); }
static void set_octave(int unused, float v) { (void)unused; suite.octave = roundf(24.0f * v - 12.0f) / 12.0f; }
static void say_octave(int unused, float v, char *line, size_t size) {
  (void)unused;
  snprintf(line, size, "%+.0f half steps", (double)roundf(24.0f * v - 12.0f));
}
/* From a year in a second backwards, over standing still, to forwards. */
static float get_years(int unused) { (void)unused; return 0.5f + 0.5f * cbrtf(suite.speed / 3.0f); }
static void set_years(int unused, float v) {
  (void)unused;
  const float x = 2.0f * v - 1.0f;
  suite.free = fabsf(x) < 0.03f ? 0.0f : 3.0f * x * x * x;
  suite.speed = suite.free;
  suite.pace = -1;
}
static void say_years(int unused, float v, char *line, size_t size) {
  (void)unused;
  (void)v;
  const float days = 365.25f * fabsf(suite.speed);
  if (days < 0.5f)
    snprintf(line, size, "stands still");
  else if (days < 400.0f)
    snprintf(line, size, "%.0f days a second%s", (double)days, suite.speed < 0 ? ", back" : "");
  else
    snprintf(line, size, "%.1f years a second%s", (double)(days / 365.25f), suite.speed < 0 ? ", back" : "");
}
#define KNOB(name, what, says) {name, obs_panel_grab, NULL, obs_panel_dial(&(ObsPanelDial){get_##what, set_##what, says, 0})}

static void press_voice(int voice) { suite.voice = voice; }
static bool lit_voice(int voice) { return suite.voice == voice; }
static void press_prelude(int unused) {
  (void)unused;
  suite.tune = suite.tune < 0.0f ? 0.0f : -1.0f;
  suite.note = 0;
}
static bool lit_prelude(int unused) { (void)unused; return suite.tune >= 0.0f; }

/* The first bars of the first prelude: five notes to a bar, broken the same
 * way sixteen times. */
static void play_prelude(float dt) {
  static const int8_t bars[][5] = {{0, 4, 7, 12, 16}, {0, 2, 9, 14, 17}, {-1, 2, 7, 14, 17}, {0, 4, 7, 12, 16},
                                   {0, 4, 9, 16, 21}, {0, 2, 6, 9, 14},  {-1, 2, 7, 14, 19}, {-1, 0, 4, 7, 12}, {0, 4, 7, 12, 16}};
  static const int8_t way[8] = {0, 1, 2, 3, 4, 2, 3, 4};
  const int all = (int)(sizeof(bars) / sizeof(bars[0])) * 16;
  if (suite.tune < 0.0f)
    return;
  suite.tune += dt;
  while (suite.note < all && suite.tune >= 0.165f * (float)suite.note) {
    const int step = suite.note % 16;
    obs_suite_key(bars[suite.note / 16][way[step % 8]], step % 8 == 0 ? 0.6f : 0.35f);
    if (++suite.note == all - 11) /* the last bar stops on its chord */
      suite.note = all;
  }
  if (suite.note >= all && suite.tune > 0.165f * (float)all)
    suite.tune = -1.0f;
}

static void update_music(const float feet[3], bool grounded, float dt) {
  const int key = grounded && feet[1] < 0.3f && feet[1] > -0.2f ? key_under(feet[0], feet[2]) : -1;
  if (key >= 0 && key != suite.stood)
    obs_suite_key(key, 0.65f);
  suite.stood = key;
  play_prelude(dt);
  for (int k = 0; k < KEYS; ++k) {
    float color[3];
    obs_hue((float)(k % 12) / 12.0f, color);
    suite.key_glow[k] = fmaxf(suite.key_glow[k] * expf(-(k == suite.stood ? 0.8f : 2.2f) * dt), k == suite.stood ? 0.25f : 0.0f);
    obs_build_shine(suite.keys[k], color, 2.4f * suite.key_glow[k] * suite.key_glow[k]);
  }
  for (int i = 0; i < PIPES; ++i) {
    suite.pipe_glow[i] *= expf(-1.5f * dt);
    obs_build_shine(suite.mouths[i], WARM, 0.35f + 7.0f * suite.pipe_glow[i]);
  }
}

/// Sky

typedef struct { float hours, degrees, bright; } Star;
/* Those one learns first: right ascension, declination, magnitude. */
static const Star STARS[] = {
    {5.92f, 7.4f, 0.5f},    {5.24f, -8.2f, 0.1f},  {5.42f, 6.35f, 1.6f},  {5.80f, -9.67f, 2.1f}, {5.68f, -1.94f, 1.8f}, /* 0 Orion */
    {5.60f, -1.2f, 1.7f},   {5.53f, -0.3f, 2.2f},
    {11.06f, 61.75f, 1.8f}, {11.03f, 56.4f, 2.4f}, {11.90f, 53.7f, 2.4f}, {12.26f, 57.0f, 3.3f}, {12.90f, 55.96f, 1.8f}, /* 7 the Plough */
    {13.40f, 54.9f, 2.2f},  {13.79f, 49.3f, 1.9f},
    {0.15f, 59.15f, 2.3f},  {0.68f, 56.5f, 2.2f},  {0.95f, 60.7f, 2.5f},  {1.43f, 60.2f, 2.7f},  {1.91f, 63.7f, 3.4f}, /* 14 Cassiopeia */
    {20.69f, 45.3f, 1.25f}, {20.37f, 40.3f, 2.2f}, {19.51f, 27.96f, 3.1f}, {20.77f, 33.97f, 2.5f}, {19.75f, 45.1f, 2.9f}, /* 19 the Swan */
    {10.14f, 11.97f, 1.4f}, {11.82f, 14.6f, 2.1f}, {10.33f, 19.8f, 2.0f}, {11.24f, 20.5f, 2.6f}, {10.12f, 16.8f, 3.5f}, /* 24 the Lion */
    {10.28f, 23.4f, 3.4f},  {9.76f, 23.8f, 3.0f},  {11.24f, 15.4f, 3.3f},
    {16.49f, -26.4f, 1.0f}, {16.09f, -19.8f, 2.6f}, {16.01f, -22.6f, 2.3f}, {15.98f, -26.1f, 2.9f}, {16.84f, -34.3f, 2.3f}, /* 32 the Scorpion */
    {17.56f, -37.1f, 1.6f}, {17.62f, -43.0f, 1.9f},
    {12.44f, -63.1f, 0.8f}, {12.80f, -59.7f, 1.3f}, {12.52f, -57.1f, 1.6f}, {12.25f, -58.7f, 2.8f}, /* 39 the Southern Cross */
    {23.08f, 15.2f, 2.5f},  {23.06f, 28.1f, 2.4f}, {0.22f, 15.2f, 2.8f},  {0.14f, 29.1f, 2.1f}, /* 43 Pegasus */
    {7.58f, 31.9f, 1.6f},   {7.76f, 28.0f, 1.1f},  {6.63f, 16.4f, 1.9f}, /* 47 the Twins */
    {6.75f, -16.7f, -1.4f}, {7.65f, 5.2f, 0.4f},   {5.28f, 46.0f, 0.1f},  {4.60f, 16.5f, 0.9f},  {2.53f, 89.2f, 2.0f},
    {14.85f, 74.2f, 2.1f},  {15.35f, 71.8f, 3.0f}, {14.26f, 19.2f, 0.0f}, {13.42f, -11.2f, 1.0f}, {22.96f, -29.6f, 1.2f},
    {18.62f, 38.8f, 0.0f},  {19.85f, 8.9f, 0.8f},  {6.40f, -52.7f, -0.7f}, {1.63f, -57.2f, 0.5f}, {14.66f, -60.8f, -0.3f}};
static const uint8_t LINES[][2] = {
    {0, 2}, {0, 4}, {2, 6}, {4, 5}, {5, 6}, {4, 3}, {6, 1}, {3, 1},
    {7, 8}, {8, 9}, {9, 10}, {10, 7}, {10, 11}, {11, 12}, {12, 13},
    {14, 15}, {15, 16}, {16, 17}, {17, 18}, {19, 20}, {20, 21}, {20, 22}, {20, 23},
    {24, 28}, {28, 26}, {26, 29}, {29, 30}, {26, 27}, {27, 25}, {25, 31}, {31, 24}, {27, 31},
    {33, 34}, {34, 35}, {34, 32}, {32, 36}, {36, 38}, {38, 37}, {39, 41}, {40, 42},
    {43, 44}, {44, 46}, {46, 45}, {45, 43}, {47, 48}, {47, 49}};

static void up_there(float hours, float degrees, float out[3]) {
  const float a = hours * 0.26179939f, d = degrees * 0.0174532925f;
  out[0] = HEAVEN * cosf(d) * cosf(a);
  out[1] = HEAVEN * sinf(d);
  out[2] = -HEAVEN * cosf(d) * sinf(a);
}

/* Eight faces are enough for something that small. */
static size_t star_at(float (*p)[3], size_t n, const float at[3], float r) {
  for (int f = 0; f < 8; ++f) {
    const float sx = f & 1 ? r : -r, sy = f & 2 ? r : -r, sz = f & 4 ? r : -r;
    const float a[3] = {at[0] + sx, at[1], at[2]}, b[3] = {at[0], at[1] + sy, at[2]}, c[3] = {at[0], at[1], at[2] + sz};
    const bool even = (sx * sy * sz) > 0.0f;
    memcpy(p[n++], a, sizeof(a));
    memcpy(p[n++], even ? b : c, sizeof(b));
    memcpy(p[n++], even ? c : b, sizeof(c));
  }
  return n;
}

static void build_heaven(void) {
  static float p[24 * 760][3];
  size_t n = 0;
  uint32_t dice = 41u;
  const size_t named = sizeof(STARS) / sizeof(STARS[0]);
  for (size_t i = 0; i < named; ++i) {
    float at[3];
    up_there(STARS[i].hours, STARS[i].degrees, at);
    n = star_at(p, n, at, 0.0165f * exp2f(-0.42f * STARS[i].bright));
  }
  for (size_t i = named; i < 760; ++i) { /* and the crowd, thicker along the Milky Way */
    float v[3], at[3];
    do
      for (int a = 0; a < 3; ++a)
        v[a] = 2.0f * obs_random01(&dice) - 1.0f;
    while (glm_vec3_norm2(v) > 1.0f || glm_vec3_norm2(v) < 0.01f);
    if (i % 5 < 3)
      v[1] *= 0.16f;
    glm_vec3_normalize(v);
    const float lean = 1.09f; /* its plane against the equator */
    at[0] = HEAVEN * v[0];
    at[1] = HEAVEN * (v[1] * cosf(lean) - v[2] * sinf(lean));
    at[2] = HEAVEN * (v[1] * sinf(lean) + v[2] * cosf(lean));
    n = star_at(p, n, at, 0.0035f + 0.0045f * obs_random01(&dice) * obs_random01(&dice));
  }
  static const float white[3] = {0.9f, 0.93f, 1.0f}, blue[3] = {0.25f, 0.45f, 1.0f};
  suite.stars = obs_build_glow(obs_build_triangles("Stars", (const float(*)[3])p, n, white, 1.0f), white, 5.0f);
  n = 0;
  for (size_t i = 0; i < sizeof(LINES) / sizeof(LINES[0]); ++i) { /* ribbons that face the middle */
    vec3 a, b, along, side;
    up_there(STARS[LINES[i][0]].hours, STARS[LINES[i][0]].degrees, a);
    up_there(STARS[LINES[i][1]].hours, STARS[LINES[i][1]].degrees, b);
    glm_vec3_sub(b, a, along);
    glm_vec3_normalize(along);
    glm_vec3_muladds(along, 0.05f, a);
    glm_vec3_muladds(along, -0.05f, b);
    glm_vec3_crossn(along, a, side);
    glm_vec3_scale(side, 0.0035f, side);
    vec3 q[4];
    glm_vec3_add(a, side, q[0]);
    glm_vec3_add(b, side, q[1]);
    glm_vec3_sub(b, side, q[2]);
    glm_vec3_sub(a, side, q[3]);
    static const int tri[12] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    for (int k = 0; k < 12; ++k)
      memcpy(p[n++], q[tri[k]], sizeof(vec3));
  }
  suite.lines = obs_build_glow(obs_build_triangles("Constellations", (const float(*)[3])p, n, blue, 1.0f), blue, 0.0f);
}

static void update_sky(float dt);
static void build_sky(void) {
  obs_build_dim(0.92f);
  (void)part(OUT_W, -3.0f, STUDY_S, OUT_E, 0.0f, SKY_S, (float[]){0.07f, 0.07f, 0.09f}, 0.16f, OBS_FINISH_PLAIN, OBS_SURFACE_CARPET);
  (void)part(OUT_W, -0.5f, STUDY_S, WEST, SKY_TALL, SKY_S, NIGHT, 1.0f, OBS_FINISH_PLAIN, OBS_SURFACE_CARPET);
  wall_z(EAST, OUT_E, STUDY_S, SKY_S, SKY_TALL, OBS_SUITE_SKY_N, OBS_SUITE_SKY_S, 2.3f, NIGHT, OBS_FINISH_PLAIN);
  wall_x(WEST, EAST, STUDY_S, SKY_N, SKY_TALL, NIGHT, OBS_FINISH_PLAIN);
  wall_x(WEST, EAST, SKY_S - 0.02f, SKY_S, SKY_TALL, NIGHT, OBS_FINISH_PLAIN); /* the music's wall, painted */
  (void)part(OUT_W, SKY_TALL, STUDY_S, OUT_E, SKY_TALL + THICK, SKY_S + THICK, NIGHT, 1.0f, OBS_FINISH_PLAIN, OBS_SURFACE_CARPET);
  obs_build_dim(0.0f);
  build_heaven();

  const float *o = SUN_AT;
  static const float stem[][2] = {{0, 0}, {0.30f, 0}, {0.30f, 0.03f}, {0.07f, 0.09f}, {0.028f, 0.30f}, {0.020f, 1.28f}, {0, 1.28f}};
  const size_t post = obs_build_lathe(stem, 7, 40);
  if (post != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[post];
    glm_vec3_copy((float *)BRASS, m->baseColorFactor);
    m->metallicFactor = 1.0f;
    m->roughnessFactor = 0.3f;
    glm_translate_make(m->model, (vec3){o[0], 0, o[2]});
    glm_mat4_copy(m->model, m->local_transform);
  }
  (void)physics_static_box_create((float[]){o[0], 0.6f, o[2]}, (float[]){0.09f, 0.6f, 0.09f}, NULL, OBS_SURFACE_METAL);
  static const float yellow[3] = {1.0f, 0.78f, 0.42f};
  suite.sun = obs_build_glow(obs_build_ball(o, 0.17f, yellow, 0.6f), yellow, 16.0f);
  for (int i = 0; i < PLANETS; ++i) {
    const Planet *p = &SKY[i];
    const float r = p->shown, line[][2] = {{r - 0.004f, -0.0015f}, {r + 0.004f, -0.0015f}, {r + 0.004f, 0.0015f}, {r - 0.004f, 0.0015f}, {r - 0.004f, -0.0015f}};
    const size_t orbit = obs_build_glow(obs_build_lathe(line, 5, 128), BRASS, 0.10f);
    if (orbit != SIZE_MAX) { /* a circle, squeezed and set off: the sun stands in a focus */
      mat4 m;
      glm_translate_make(m, (vec3){o[0] - r * p->bends, o[1], o[2]});
      glm_scale(m, (vec3){1, 1, sqrtf(1.0f - p->bends * p->bends)});
      obs_build_move(orbit, m);
      glm_vec3_copy((float *)BRASS, scene->meshes.items[orbit].baseColorFactor);
    }
    suite.planets[i] = obs_build_ball((float[]){o[0] + r, o[1], o[2]}, p->radius, p->color, 0.75f);
    suite.arms[i] = obs_build_box(o, (float[]){1, 0.006f, 0.006f}, NULL, BRASS, 0.3f, OBS_FINISH_PLAIN);
  }
  suite.moon = obs_build_ball(o, 0.013f, (float[]){0.7f, 0.7f, 0.7f}, 0.9f);
  static const float ring[][2] = {{0.150f, -0.001f}, {0.225f, -0.001f}, {0.225f, 0.001f}, {0.150f, 0.001f}, {0.150f, -0.001f}};
  suite.ring = obs_build_lathe(ring, 5, 64);
  if (suite.ring != SIZE_MAX)
    glm_vec3_copy((vec3){0.80f, 0.70f, 0.52f}, scene->meshes.items[suite.ring].baseColorFactor);
  suite.pace = 1;
  suite.speed = PACES[1];
  suite.years = 26.0;
  suite.first_planet = -PLANETS; /* no targets yet */
  update_sky(0.0f); /* the room sleeps while nobody is near */
}

/* Where Kepler puts it, this long after it was nearest. */
static void planet_at(const Planet *p, double years, float out[3]) {
  const double e = (double)p->bends, mean = 6.283185307179586 * fmod(years / (double)p->years, 1.0);
  double E = mean;
  for (int i = 0; i < 6; ++i)
    E -= (E - e * sin(E) - mean) / (1.0 - e * cos(E));
  out[0] = SUN_AT[0] + p->shown * (float)(cos(E) - e);
  out[1] = SUN_AT[1];
  out[2] = SUN_AT[2] - p->shown * (float)(sqrt(1.0 - e * e) * sin(E));
}

static void update_sky(float dt) {
  suite.speed = obs_ease(suite.speed, suite.pace < 0 ? suite.free : PACES[suite.pace], 2.5f, dt);
  suite.years += (double)(suite.speed * dt);
  const float *o = SUN_AT;
  for (int i = 0; i < PLANETS; ++i) {
    vec3 at;
    mat4 m;
    planet_at(&SKY[i], suite.years, at);
    glm_translate_make(m, at);
    glm_rotate_y(m, (float)fmod(suite.years * 3.0, 6.2831853), m);
    obs_build_move(suite.planets[i], m);
    const float x = at[0] - o[0], z = at[2] - o[2], far = hypotf(x, z);
    glm_translate_make(m, (vec3){o[0] + 0.5f * x, o[1] - 0.004f, o[2] + 0.5f * z});
    glm_rotate_y(m, -atan2f(z, x), m);
    glm_scale(m, (vec3){far, 1, 1});
    obs_build_move(suite.arms[i], m);
    obs_panel_move(suite.first_planet + i, at);
    if (i == 2) {
      const float turn = (float)fmod(suite.years * 13.37 * 6.283185307, 6.283185307);
      glm_translate_make(m, (vec3){at[0] + 0.105f * cosf(turn), at[1] + 0.008f * sinf(turn), at[2] - 0.105f * sinf(turn)});
      obs_build_move(suite.moon, m);
    }
    if (i == 5) {
      glm_translate_make(m, at);
      glm_rotate_x(m, 0.466f, m);
      obs_build_move(suite.ring, m);
    }
  }
  /* Heaven turns about its pole, which stands as high as the place is north. */
  suite.heaven = fmodf(suite.heaven + 0.022f * dt, 6.2831853f);
  mat4 m;
  glm_translate_make(m, (vec3){o[0], o[1], o[2]});
  glm_rotate_x(m, -0.75f, m);
  glm_rotate_y(m, suite.heaven, m);
  obs_build_move(suite.stars, m);
  obs_build_move(suite.lines, m);
  suite.lines_glow = obs_ease(suite.lines_glow, suite.drawn ? 1.6f : 0.0f, 2.0f, dt);
  obs_build_shine(suite.lines, (float[]){0.25f, 0.45f, 1.0f}, suite.lines_glow < 0.01f ? 0.0f : suite.lines_glow);
}

static void press_pace(int pace) { suite.pace = pace; }
static bool lit_pace(int pace) { return suite.pace == pace; }
static void press_lines(int unused) { (void)unused; suite.drawn = !suite.drawn; }
static bool lit_lines(int unused) { (void)unused; return suite.drawn; }
/* Whoever goes round faster sings higher, as Kepler thought. */
static void press_planet(int i) {
  float at[3];
  planet_at(&SKY[i], suite.years, at);
  obs_museum_sound_pipe(523.25f * powf(SKY[i].years, -0.36f), 2.2f, 0.7f, at);
}
const char *obs_suite_hint(int button) {
  const int i = button - suite.first_planet;
  return suite.built && suite.first_planet > 0 && i >= 0 && i < PLANETS ? SKY[i].says : NULL;
}

/// Study

static void build_shelf(float west, float east, float z, float way, uint32_t *dice) {
  /* Back, boards, and more books than anybody has read. `way` is out of the wall. */
  static const float cloth[7][3] = {{0.50f, 0.12f, 0.10f}, {0.14f, 0.24f, 0.36f}, {0.18f, 0.32f, 0.22f}, {0.62f, 0.50f, 0.30f},
                                    {0.30f, 0.18f, 0.12f}, {0.72f, 0.68f, 0.58f}, {0.20f, 0.14f, 0.26f}};
  static ObsCrate books[256];
  size_t shelved = 0;
  const float deep = 0.32f, z0 = way > 0 ? z : z - deep, z1 = way > 0 ? z + deep : z;
  for (int i = 0; i <= 1; ++i) {
    const float x = i ? east - 0.04f : west;
    (void)part(x, 0, z0, x + 0.04f, 2.45f, z1, DARK_OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  }
  for (int row = 0; row < 7; ++row) {
    const float y = 0.08f + 0.385f * (float)row;
    (void)part(west, y - 0.03f, z0, east, y, z1, DARK_OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
    if (row == 6)
      break;
    for (float x = west + 0.06f; x < east - 0.10f;) {
      if (obs_random01(dice) < 0.07f) { /* somebody has borrowed a few */
        x += 0.10f + 0.12f * obs_random01(dice);
        continue;
      }
      /* Volumes of one work are one block: it is the row that one sees. */
      const float wide = fminf(0.03f + 0.10f * obs_random01(dice) * obs_random01(dice), east - 0.05f - x), tall = 0.20f + 0.12f * obs_random01(dice);
      const float back = 0.03f + 0.05f * obs_random01(dice);
      const float *c = cloth[(int)(7.0f * obs_random01(dice)) % 7];
      if (shelved < sizeof(books) / sizeof(books[0]))
        books[shelved++] = (ObsCrate){{x + 0.5f * wide, y + 0.5f * tall, z + way * 0.5f * (deep - back)},
                                      {wide - 0.003f, tall, deep - back}, {c[0], c[1], c[2]}};
      x += wide;
    }
  }
  (void)obs_build_crates("Books", books, shelved, 0.75f);
}

static void build_study(void) {
  uint32_t dice = 11u;
  (void)part(OUT_W, -3.0f, STUDY_N - THICK, OUT_E, 0.0f, STUDY_S, OAK, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  /* A window as wide as the table, to the west. */
  static const float n = -36.4f, s = -32.0f, sill = 0.75f, top = 2.75f;
  (void)part(OUT_W, -0.5f, STUDY_N - THICK, WEST, STUDY_TALL, n, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OUT_W, -0.5f, s, WEST, STUDY_TALL, STUDY_S, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OUT_W, -0.5f, n, WEST, sill, s, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OUT_W, top, n, WEST, STUDY_TALL, s, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OUT_W - 0.05f, sill, n, WEST + 0.22f, sill + 0.05f, s, DARK_OAK, 0.4f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int i = 1; i < 4; ++i) {
    const float z = n + (s - n) * (float)i / 4.0f;
    (void)part(OUT_W + 0.1f, sill, z - 0.025f, WEST - 0.1f, top, z + 0.025f, DARK_OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  }
  (void)part(OUT_W + 0.1f, 2.05f, n, WEST - 0.1f, 2.10f, s, DARK_OAK, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  wall_z(EAST, OUT_E, STUDY_N - THICK, STUDY_S, STUDY_TALL, OBS_SUITE_STUDY_N, OBS_SUITE_STUDY_S, 2.45f, MOSS, OBS_FINISH_PLASTER);
  (void)part(WEST, 0, STUDY_N - THICK, OBS_NORTH_DOOR_W, STUDY_TALL, STUDY_N, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OBS_NORTH_DOOR_E, 0, STUDY_N - THICK, EAST, STUDY_TALL, STUDY_N, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(OBS_NORTH_DOOR_W, OBS_NORTH_DOOR, STUDY_N - THICK, OBS_NORTH_DOOR_E, STUDY_TALL, STUDY_N, MOSS, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  wall_x(WEST, EAST, STUDY_S - 0.02f, STUDY_S, STUDY_TALL, MOSS, OBS_FINISH_PLASTER); /* the sky's wall, painted */
  (void)part(OUT_W, STUDY_TALL, STUDY_N - THICK, OUT_E, STUDY_TALL + THICK, STUDY_S, DARK_OAK, 0.8f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int i = 0; i < 6; ++i) {
    const float z = STUDY_N + 0.7f + 1.55f * (float)i;
    (void)part(WEST, STUDY_TALL - 0.22f, z, EAST, STUDY_TALL, z + 0.16f, DARK_OAK, 0.6f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  }
  /* A rug under the game. */
  (void)part(-29.9f, 0.0f, -36.0f, -26.5f, 0.015f, -31.6f, (float[]){0.44f, 0.12f, 0.10f}, 1.0f, OBS_FINISH_CARPET, OBS_SURFACE_CARPET);
  build_shelf(-30.6f, -28.7f, STUDY_N, 1.0f, &dice);
  build_shelf(-24.7f, -21.75f, STUDY_S - 0.02f, -1.0f, &dice);
  build_shelf(-30.6f, -26.8f, STUDY_S - 0.02f, -1.0f, &dice);

  /* The hearth. */
  const float x = -23.9f, z = STUDY_N;
  static const float brick[3] = {0.34f, 0.17f, 0.12f}, stone[3] = {0.62f, 0.58f, 0.52f};
  for (int side = -1; side <= 1; side += 2)
    (void)part(x + 0.62f * (float)side - 0.22f, 0, z, x + 0.62f * (float)side + 0.22f, 1.15f, z + 0.55f, brick, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(x - 0.84f, 0.90f, z, x + 0.84f, STUDY_TALL, z + 0.42f, brick, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(x - 1.0f, 1.15f, z, x + 1.0f, 1.23f, z + 0.66f, stone, 0.6f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(x - 0.84f, 0, z, x + 0.84f, 0.05f, z + 0.95f, stone, 0.6f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  (void)part(x - 0.40f, 0.05f, z, x + 0.40f, 0.90f, z + 0.02f, IRON, 1.0f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  for (int i = 0; i < EMBERS; ++i) {
    const float turn = 6.28f * obs_random01(&dice);
    versor q;
    glm_quatv(q, turn, (vec3){0.3f, 1.0f, 0.2f});
    suite.embers[i] = obs_build_box((float[]){x - 0.26f + 0.065f * (float)i, 0.10f + 0.05f * obs_random01(&dice), z + 0.20f + 0.16f * obs_random01(&dice)},
                                    (float[]){0.09f, 0.06f, 0.16f}, q, IRON, 1.0f, OBS_FINISH_PLAIN);
  }
  /* A clock that is right. */
  static const float dial[][2] = {{0, 0}, {0.21f, 0}, {0.21f, 0.030f}, {0.19f, 0.030f}, {0.19f, 0.018f}, {0, 0.018f}};
  const size_t face = obs_build_lathe(dial, 6, 48);
  (void)part(EAST - 0.16f, 1.30f, CLOCK_Z - 0.15f, EAST, 1.92f, CLOCK_Z + 0.15f, DARK_OAK, 0.4f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  if (face != SIZE_MAX) {
    mat4 m;
    glm_vec3_copy((vec3){0.86f, 0.82f, 0.72f}, scene->meshes.items[face].baseColorFactor);
    glm_translate_make(m, (vec3){EAST - 0.16f, 2.05f, CLOCK_Z});
    glm_rotate_z(m, GLM_PI_2f, m);
    obs_build_move(face, m);
  }
  static ObsCrate marks[12];
  for (int i = 0; i < 12; ++i) {
    const float a = GLM_PIf * (float)i / 6.0f;
    marks[i] = (ObsCrate){{EAST - 0.182f, 2.05f + 0.165f * cosf(a), CLOCK_Z + 0.165f * sinf(a)}, {0.006f, 0.014f, 0.014f}, {0.1f, 0.1f, 0.1f}};
  }
  (void)obs_build_crates("Hours", marks, 12, 0.6f);
  static const float hand[3][2] = {{0.105f, 0.012f}, {0.150f, 0.008f}, {0.155f, 0.003f}};
  for (int i = 0; i < 3; ++i)
    suite.hands[i] = obs_build_box((float[]){0, 0, 0}, (float[]){0.004f, hand[i][0], hand[i][1]}, NULL,
                                   i == 2 ? (float[]){0.6f, 0.1f, 0.05f} : IRON, 0.5f, OBS_FINISH_PLAIN);
  suite.pendulum = obs_build_ball((float[]){EAST - 0.19f, 1.42f, CLOCK_Z}, 0.035f, BRASS, 0.25f);
  static const float wick[3] = {1.0f, 0.78f, 0.50f};
  (void)part(EAST - 0.26f, 2.44f, CLOCK_Z - 0.17f, EAST, 2.47f, CLOCK_Z + 0.17f, BRASS, 0.3f, OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  suite.reading = obs_build_glow(obs_build_box((float[]){EAST - 0.23f, 2.43f, CLOCK_Z}, (float[]){0.03f, 0.02f, 0.30f}, NULL, wick, 0.5f,
                                               OBS_FINISH_PLAIN), wick, 8.0f);
  suite.shade = hang((float[]){-28.0f, 1.98f, -34.2f}, STUDY_TALL - 0.2f, 0.30f, (float[]){0.03f, 0.16f, 0.10f});
}

/// All of it

float obs_suite_outside(float x, float z) { return obs_outside(x, z, OUT_W, OUT_E, OBS_NORTH_END, MUSIC_S + THICK); }

void obs_suite_build(void) {
  memset(&suite, 0, sizeof(suite));
  suite.stood = -1;
  suite.tune = -1.0f;
  build_music();
  build_sky();
  build_study();
  suite.built = true;
}

static void name(const char *what, float x, float y, float z, const float normal[3], float tall, const float ink[3], float glow) {
  mat4 frame = GLM_MAT4_IDENTITY_INIT;
  glm_vec3_copy((float *)normal, frame[2]);
  glm_vec3_crossn((vec3){0, 1, 0}, frame[2], frame[0]);
  glm_vec3_copy((vec3){x, y, z}, frame[3]);
  (void)obs_build_text(what, frame, tall, ink, glow);
}

void obs_suite_panels(void) {
  static const float ink[3] = {0.10f, 0.10f, 0.11f}, pale[3] = {0.55f, 0.65f, 1.0f}, gold[3] = {0.83f, 0.62f, 0.30f};
  /* Over the ways in, seen from the halls; and from one room into the next. */
  name("music", -20.985f, 2.95f, 0.5f * (OBS_SUITE_MUSIC_N + OBS_SUITE_MUSIC_S), (float[]){1, 0, 0}, 0.20f, ink, 0);
  name("sky", -20.985f, 2.95f, 0.5f * (OBS_SUITE_SKY_N + OBS_SUITE_SKY_S), (float[]){1, 0, 0}, 0.20f, ink, 0);
  name("study", -20.985f, 2.95f, 0.5f * (OBS_SUITE_STUDY_N + OBS_SUITE_STUDY_S), (float[]){1, 0, 0}, 0.20f, ink, 0);
  name("sky", -25.75f, 2.75f, MUSIC_N + 0.012f, (float[]){0, 0, 1}, 0.18f, ink, 0);
  name("music", -25.75f, 2.75f, SKY_S - 0.035f, (float[]){0, 0, -1}, 0.14f, pale, 0.8f);
  name("study", -25.75f, 2.75f, SKY_N + 0.015f, (float[]){0, 0, 1}, 0.14f, pale, 0.8f);
  name("liquids", -25.75f, 2.75f, MUSIC_S - 0.012f, (float[]){0, 0, -1}, 0.18f, ink, 0);
  name("listen, and up", -27.4f, 2.28f, STUDY_N + 0.012f, (float[]){0, 0, 1}, 0.10f, gold, 0.4f);
  name("sky", -25.75f, 2.70f, STUDY_S - 0.035f, (float[]){0, 0, -1}, 0.14f, gold, 0.1f);

#define PANEL(x, z, facing, ...)                                                                                        \
  (void)obs_panel_add(&(ObsPanelPlace){{x, 0.98f, z}, facing, 0.0f}, (const ObsPanelButton[]){__VA_ARGS__},             \
                      sizeof((const ObsPanelButton[]){__VA_ARGS__}) / sizeof(ObsPanelButton))
  PANEL(-23.4f, -13.95f, 270, {"Strings", press_voice, lit_voice, 0}, {"Bars", press_voice, lit_voice, 1},
        {"Pipes", press_voice, lit_voice, 2}, {"Play something", press_prelude, lit_prelude, 0},
        {"Record, repeat", press_tape, lit_tape, 0}, KNOB("Octave", octave, say_octave));
  PANEL(-23.0f, -23.0f, 0, {"Stop", press_pace, lit_pace, 0}, {"A year in ten seconds", press_pace, lit_pace, 1},
        {"A century a minute", press_pace, lit_pace, 2}, {"Backwards", press_pace, lit_pace, 3},
        {"Constellations", press_lines, lit_lines, 0}, KNOB("Time", years, say_years));
#undef PANEL
  for (int i = 0; i < PIPES; ++i)
    for (int k = 0; k < 3; ++k)
      (void)obs_panel_add_target((float[]){suite.pipe_at[i][0] - 0.05f, 1.05f + 0.42f * (float)k, suite.pipe_at[i][2]}, 0.22f,
                                 &(ObsPanelButton){"Sound it", obs_suite_pipe, NULL, i});
  suite.first_planet = obs_panel_count();
  for (int i = 0; i < PLANETS; ++i)
    (void)obs_panel_add_target(SUN_AT, SKY[i].radius + 0.045f, &(ObsPanelButton){SKY[i].name, press_planet, NULL, i});
  suite.sun_lamp = obs_light_add(OBS_LIGHT_FLAME, SUN_AT, 0.17f, suite.sun);

  static const float white[3] = {1.0f, 0.93f, 0.82f};
  const size_t bulb = obs_build_glow(obs_build_ball((float[]){-28.0f, 2.03f, -34.2f}, 0.055f, white, 0.5f), white, 12.0f);
  suite.lamp = obs_light_add(OBS_LIGHT_BULB, (float[]){-28.0f, 2.05f, -34.2f}, 0.24f, bulb);
  suite.clock_lamp = obs_light_add(OBS_LIGHT_BULB, (float[]){EAST - 0.22f, 2.45f, CLOCK_Z}, 0.2f, suite.reading);
  suite.fire = obs_light_add(OBS_LIGHT_FLAME, (float[]){-23.9f, 0.25f, STUDY_N + 0.35f}, 0.34f, SIZE_MAX);
  /* The music is lit from behind the pipes, along the whole wall. */
  const size_t strip = obs_build_glow(obs_build_box((float[]){WEST + 0.06f, 0.52f, 0.5f * (MUSIC_N + MUSIC_S)},
                                                    (float[]){0.05f, 0.05f, 9.9f}, NULL, white, 0.6f, OBS_FINISH_PLAIN), white, 7.0f);
  suite.music_lamp = -1;
  for (int i = 0; i < 9; ++i) {
    const float at[3] = {WEST + 0.30f, 0.50f, MUSIC_N + 1.3f + 1.1f * (float)i};
    if (!i)
      suite.music_lamp = obs_light_add(OBS_LIGHT_TUBE, at, 0.20f, strip);
    else
      obs_light_reach(suite.music_lamp, at, 0.20f);
  }
}

void obs_suite_clear(void) {
  memset(&suite, 0, sizeof(suite));
  suite.stood = -1;
}

static void update_clock(float dt) {
  suite.beat += dt;
  if (suite.beat >= 1.0f) {
    suite.beat = fmodf(suite.beat, 1.0f);
    suite.tock = !suite.tock;
    obs_museum_sound_tick(suite.tock, (float[]){EAST - 0.2f, 1.9f, CLOCK_Z});
  }
  const time_t now = time(NULL);
  struct tm t;
  if (!localtime_r(&now, &t))
    return;
  const float s = (float)t.tm_sec, m = (float)t.tm_min + s / 60.0f, h = (float)(t.tm_hour % 12) + m / 60.0f;
  const float turns[3] = {h / 12.0f, m / 60.0f, s / 60.0f}, reach[3] = {0.045f, 0.065f, 0.06f};
  for (int i = 0; i < 3; ++i) { /* seen from the west, clockwise is towards the south */
    const float a = 6.2831853f * turns[i];
    mat4 w;
    glm_translate_make(w, (vec3){EAST - 0.187f - 0.005f * (float)i, 2.05f + reach[i] * cosf(a), CLOCK_Z + reach[i] * sinf(a)});
    glm_rotate_x(w, a, w);
    obs_build_move(suite.hands[i], w);
  }
  const float swing = 0.12f * cosf(GLM_PIf * (suite.beat + (suite.tock ? 1.0f : 0.0f)));
  mat4 w;
  glm_translate_make(w, (vec3){EAST - 0.19f, 1.80f - 0.38f * cosf(swing), CLOCK_Z + 0.38f * sinf(swing)});
  obs_build_move(suite.pendulum, w);
}

void obs_suite_update(const float eye[3], const float feet[3], bool grounded, float dt, ObsSuiteLight light) {
  if (!suite.built || obs_suite_outside(eye[0], eye[2]) > 14.0f)
    return;
  suite.clock += dt;
  update_music(feet, grounded, dt);
  run_tape(dt);
  update_sky(dt);
  const float t = suite.clock, fire = obs_light_level(suite.fire);
  if (eye[2] < SKY_N + 6.0f)
    update_clock(dt);
  obs_museum_sound_hearth(eye[2] < SKY_N + 6.0f ? fire : 0.0f, (float[]){-23.9f, 0.3f, STUDY_N + 0.4f});
  const float flicker = 0.80f + 0.10f * sinf(9.1f * t) + 0.07f * sinf(14.7f * t + 1.0f) + 0.05f * sinf(23.3f * t);
  for (int i = 0; i < EMBERS; ++i)
    obs_build_shine(suite.embers[i], (float[]){1.0f, 0.26f + 0.10f * sinf((float)i), 0.05f},
                    fire * (5.0f + 2.5f * sinf(2.1f * t + 1.7f * (float)i) + 1.5f * sinf(5.3f * t + 2.9f * (float)i)));
  if (!light || obs_suite_outside(eye[0], eye[2]) > 4.0f)
    return;
  const float z = eye[2];
  if (z > MUSIC_N - 4.0f) {
    const float on = obs_light_level(suite.music_lamp);
    for (int i = 0; i < 3; ++i)
      light((float[]){WEST + 0.55f, 1.9f, MUSIC_N + 2.2f + 3.4f * (float)i}, 6.5f, (float[]){1.0f, 0.80f, 0.55f}, 6.0f * on);
    /* The keys that sound light the room, the three brightest of them. */
    bool used[KEYS] = {0};
    for (int n = 0; n < 3; ++n) {
      int best = -1;
      for (int k = 0; k < KEYS; ++k)
        if (!used[k] && suite.key_glow[k] > 0.12f && (best < 0 || suite.key_glow[k] > suite.key_glow[best]))
          best = k;
      if (best < 0)
        break;
      used[best] = true;
      float color[3];
      obs_hue((float)(best % 12) / 12.0f, color);
      light((float[]){suite.key_at[best][0], 0.5f, suite.key_at[best][2]}, 4.0f, color, 2.6f * suite.key_glow[best]);
    }
  }
  if (z < MUSIC_N + 3.0f && z > STUDY_S - 3.0f)
    light(SUN_AT, 9.0f, (float[]){1.0f, 0.82f, 0.55f}, 5.5f * obs_light_level(suite.sun_lamp));
  if (z < SKY_N + 3.0f) {
    light((float[]){EAST - 0.42f, 2.32f, CLOCK_Z}, 3.4f, WARM, 2.2f * obs_light_level(suite.clock_lamp));
    light((float[]){-28.0f, 1.92f, -34.2f}, 5.5f, WARM, 9.0f * obs_light_level(suite.lamp));
    light((float[]){-23.9f + 0.03f * sinf(7.0f * t), 0.45f, STUDY_N + 0.75f}, 7.0f, (float[]){1.0f, 0.42f, 0.12f}, 6.5f * fire * flicker);
  }
}


void obs_suite_link(ObsMeshLinks *links) {
  size_t *lists[] = {suite.keys, suite.mouths, suite.planets, suite.arms, suite.embers, &suite.ring, &suite.moon,
                     &suite.stars, &suite.lines, &suite.sun, suite.hands, &suite.pendulum};
  static const int counts[] = {KEYS, PIPES, PLANETS, PLANETS, EMBERS, 1, 1, 1, 1, 1, 3, 1};
  for (int l = 0; l < 12; ++l)
    for (int i = 0; i < counts[l]; ++i)
      (void)obs_mesh_links_add(links, scene, &lists[l][i]);
}
