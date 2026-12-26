/// museum_glow — a world that is made of light: a harp, gates, lamps, colour, sky
#include "museum_glow.h"
#include "context.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_panel.h"
#include "museum_sound.h"
#include "museum_water.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/// Where things are

/* A nave: one hears light, walks through it, stands among it, and at the end
 * chooses between a room of nothing but colour and one of nothing but sky.
 * Everything from here is told from the end of the corridor, northwards. */
#define HARP_N -12.0f
#define HARP_TALL 6.4f
#define GATES_N -30.4f
#define FIELD_N -52.0f
#define FIELD_HALF 11.0f
#define FIELD_TALL 6.0f
#define DOOR_N -42.2f /* to both sides */
#define DOOR_S -40.2f
#define COLOR_W -26.0f
#define SKY_E 22.6f
#define THICK 0.4f

#define BEAMS 13
#define GATES 9
#define ROWS 15
#define ACROSS 15
#define LAMPS (ROWS * ACROSS)
#define PARTS 7 /* red, green, blue, and wherever they meet */

static const float DARK[3] = {0.40f, 0.40f, 0.43f}, FLOOR[3] = {0.34f, 0.34f, 0.37f}, PALE[3] = {0.94f, 0.94f, 0.94f};
static const float LIME[3] = {0.82f, 0.80f, 0.77f}, WARM[3] = {1.0f, 0.66f, 0.32f}, IRON[3] = {0.05f, 0.05f, 0.055f};

static struct {
  bool built;
  float clock;
  uint32_t random;

  struct { float x, z, hz, shake, cut, was; size_t mesh, spot; bool touched; } beams[BEAMS];
  int plucked;
  float alone; /* seconds since somebody last played */

  size_t gates[GATES];
  float gate_glow[GATES];
  int through;

  struct { float at[3], glow; size_t mesh; } lamps[LAMPS];
  int mood;
  float beat, tempo, warmth, octave; /* the field's own time; what its knobs say */
  float mood_for;
  size_t ring;
  int eclipse;

  size_t parts[PARTS];
  float lamps_at[3]; /* what the knobs ask of red, green and blue */
  bool drift;
  float mix[3];
  float wash[3];
  int wash_choice;
  size_t cove[4];
} glow;

static float random01(void) { return obs_random01(&glow.random); }

/// Building blocks

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                   ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){OBS_GLOW_X + fminf(x0, x1), fminf(y0, y1), fminf(z0, z1)},
                         (float[]){OBS_GLOW_X + fmaxf(x0, x1), fmaxf(y0, y1), fmaxf(z0, z1)}, color, rough, finish, surface);
}
static size_t seen(float x, float y, float z, float w, float h, float d, const float color[3], float rough) {
  return obs_build_box((float[]){OBS_GLOW_X + x, y, z}, (float[]){w, h, d}, NULL, color, rough, OBS_FINISH_PLAIN);
}
static void wall(float x0, float z0, float x1, float z1, float tall, const float color[3]) {
  (void)part(x0, -1.0f, z0, x1, tall, z1, color, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
}
static void ground(float x0, float z0, float x1, float z1, const float color[3], float rough) {
  (void)part(x0, -1.0f, z0, x1, 0.0f, z1, color, rough, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
}
static void roof(float x0, float z0, float x1, float z1, float at, const float color[3]) {
  (void)part(x0, at, z0, x1, at + 0.4f, z1, color, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
}

/// The harp

static void build_harp(void) {
  const float w = 5.4f, t = THICK;
  ground(-w, 0.0f, w, HARP_N, FLOOR, 0.22f);
  wall(-w - t, t, -1.02f, 0.0f, HARP_TALL, DARK);
  wall(1.02f, t, w + t, 0.0f, HARP_TALL, DARK);
  (void)part(-1.02f, 2.65f, t, 1.02f, HARP_TALL, 0.0f, DARK, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  wall(-w - t, 0.0f, -w, HARP_N, HARP_TALL, DARK);
  wall(w, 0.0f, w + t, HARP_N, HARP_TALL, DARK);
  wall(-w - t, HARP_N, -1.7f, HARP_N - t, HARP_TALL, DARK);
  wall(1.7f, HARP_N, w + t, HARP_N - t, HARP_TALL, DARK);
  (void)part(-1.7f, 3.2f, HARP_N, 1.7f, HARP_TALL, HARP_N - t, DARK, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  roof(-w - t, t, w + t, HARP_N - t, HARP_TALL, DARK);
  /* Five notes to the octave: whatever one touches goes together. */
  static const float five[5] = {1.0f, 1.125f, 1.25f, 1.5f, 1.6667f};
  for (int i = 0; i < BEAMS; ++i) {
    const float s = (float)i / (float)(BEAMS - 1) * 2.0f - 1.0f;
    float color[3];
    glow.beams[i].x = 4.3f * s;
    glow.beams[i].z = -4.6f - 3.0f * sqrtf(1.0f - 0.8f * s * s);
    glow.beams[i].hz = 146.83f * five[i % 5] * exp2f((float)(i / 5));
    obs_hue(0.02f + 0.75f * (float)i / (float)(BEAMS - 1), color);
    const float x = glow.beams[i].x, z = glow.beams[i].z;
    glow.beams[i].mesh = obs_build_glow(obs_build_box((float[]){OBS_GLOW_X + x, 0.5f * HARP_TALL, z}, (float[]){0.014f, 1.0f, 0.014f},
                                                      NULL, IRON, 1.0f, OBS_FINISH_PLAIN), color, 6.0f);
    glow.beams[i].spot = obs_build_glow(seen(x, 0.0125f, z, 0.055f, 0.025f, 0.055f, IRON, 1.0f), color, 5.0f);
    (void)seen(x, HARP_TALL - 0.06f, z, 0.09f, 0.12f, 0.09f, IRON, 0.5f);
  }
}

static void pluck(int i, float force) {
  glow.beams[i].shake = 1.0f;
  ++glow.plucked;
  obs_museum_sound_string(glow.beams[i].hz * exp2f(glow.octave), force, (float[]){OBS_GLOW_X + glow.beams[i].x, 1.4f, glow.beams[i].z});
}

void obs_glow_pass(const float at[3], float radius) {
  if (!glow.built || at[2] < HARP_N || at[2] > 0.0f || fabsf(at[0] - OBS_GLOW_X) > 5.5f)
    return;
  for (int i = 0; i < BEAMS; ++i)
    if (hypotf(at[0] - OBS_GLOW_X - glow.beams[i].x, at[2] - glow.beams[i].z) < radius) {
      glow.beams[i].touched = true;
      glow.beams[i].cut = fmaxf(glow.beams[i].cut, at[1] + radius);
    }
}

static void update_harp(const float feet[3], float dt, ObsGlowLight light) {
  obs_glow_pass((float[]){feet[0], feet[1] + 1.5f, feet[2]}, 0.27f);
  glow.alone += dt;
  if (glow.alone > 9.0f) { /* and when nobody does, it remembers */
    glow.alone = 9.0f - 0.7f - 2.4f * random01();
    pluck((int)(random01() * (float)BEAMS) % BEAMS, 0.22f);
  }
  for (int i = 0; i < BEAMS; ++i) {
    float color[3];
    obs_hue(0.02f + 0.75f * (float)i / (float)(BEAMS - 1), color);
    if (glow.beams[i].touched && glow.beams[i].was <= 0.0f) {
      pluck(i, 0.6f + 0.3f * random01());
      glow.alone = 0.0f;
    }
    /* A body in the way takes the light from everything below. */
    const float low = glow.beams[i].touched ? glm_clamp(glow.beams[i].cut, 0.0f, 3.0f) : 0.0f;
    glow.beams[i].was = glow.beams[i].touched ? 0.12f : glow.beams[i].was - dt;
    glow.beams[i].touched = false;
    glow.beams[i].cut = 0.0f;
    glow.beams[i].shake *= expf(-2.6f * dt);
    const float sway = 0.022f * glow.beams[i].shake * sinf(58.0f * glow.clock + (float)i), tall = HARP_TALL - low;
    mat4 m;
    glm_translate_make(m, (vec3){OBS_GLOW_X + glow.beams[i].x + sway, low + 0.5f * tall, glow.beams[i].z});
    glm_scale(m, (vec3){1.0f + 1.8f * glow.beams[i].shake, tall, 1.0f + 1.8f * glow.beams[i].shake});
    obs_build_move(glow.beams[i].mesh, m);
    obs_build_shine(glow.beams[i].mesh, color, 5.0f + 16.0f * glow.beams[i].shake);
    obs_build_shine(glow.beams[i].spot, color, low > 0.0f ? 0.0f : 6.0f);
    if (light && i % 2 == 0)
      light((float[]){OBS_GLOW_X + glow.beams[i].x, 0.55f + low, glow.beams[i].z + 0.1f}, 4.6f, color,
            7.0f + 26.0f * glow.beams[i].shake);
  }
}

int obs_glow_plucked(void) { return glow.plucked; }

/// The gates

static float gate_z(int i) { return HARP_N - 1.6f - 1.95f * (float)i; }

static void build_gates(void) {
  const float w = 1.7f, tall = 3.2f, t = THICK;
  ground(-w, HARP_N, w, GATES_N - t, FLOOR, 0.10f);
  wall(-w - t, HARP_N - t, -w, GATES_N, tall, DARK);
  wall(w, HARP_N - t, w + t, GATES_N, tall, DARK);
  roof(-w - t, HARP_N - t, w + t, GATES_N, tall, DARK);
  for (int i = 0; i < GATES; ++i) { /* four bars, one mesh */
    const float z = gate_z(i), x = OBS_GLOW_X, b = 0.045f;
    const ObsCrate bars[4] = {{{x - w + 0.05f, 0.5f * tall, z}, {b, tall - 0.06f, b}, {1, 1, 1}},
                              {{x + w - 0.05f, 0.5f * tall, z}, {b, tall - 0.06f, b}, {1, 1, 1}},
                              {{x, tall - 0.05f, z}, {2 * w - 0.1f, b, b}, {1, 1, 1}},
                              {{x, 0.018f, z}, {2 * w - 0.1f, 0.036f, b}, {1, 1, 1}}};
    float color[3];
    obs_hue((float)i / (float)GATES, color);
    glow.gates[i] = obs_build_glow(obs_build_crates("Gate", bars, 4, 0.5f), color, 1.0f);
  }
}

static void update_gates(const float feet[3], float dt, ObsGlowLight light) {
  const bool inside = fabsf(feet[0] - OBS_GLOW_X) < 2.0f;
  int through = 0;
  for (int i = 0; i < GATES; ++i) {
    const float away = feet[2] - gate_z(i);
    float color[3];
    obs_hue((float)i / (float)GATES, color);
    through += away < 0.0f;
    const float want = inside ? 1.0f + 9.0f * expf(-0.55f * away * away) : 1.0f;
    glow.gate_glow[i] = obs_ease(glow.gate_glow[i], want, want > glow.gate_glow[i] ? 9.0f : 1.6f, dt);
    obs_build_shine(glow.gates[i], color, glow.gate_glow[i]);
    if (light)
      light((float[]){OBS_GLOW_X, 2.5f, gate_z(i)}, 4.2f, color, 1.6f + 2.4f * glow.gate_glow[i]);
  }
  /* A step of a scale for every one of them, up on the way in. */
  static const float notes[GATES] = {196.0f, 220.0f, 246.9f, 293.7f, 329.6f, 392.0f, 440.0f, 493.9f, 587.3f};
  if (inside && through != glow.through)
    obs_museum_sound_swell(notes[(through > glow.through ? through : glow.through) - 1]);
  glow.through = through;
}

/// The lamps

static void build_field(void) {
  const float w = FIELD_HALF, t = THICK, tall = FIELD_TALL, bed = -0.7f, s = GATES_N - t, path = 1.25f;
  static const float black[3] = {0.02f, 0.02f, 0.025f};
  (void)part(-w, bed - 0.3f, s, w, bed, FIELD_N, black, 0.6f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  (void)part(-path, bed, s, path, 0.0f, FIELD_N + 1.6f, FLOOR, 0.25f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  (void)part(-w, bed, DOOR_S, -path, 0.0f, DOOR_N, FLOOR, 0.25f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  (void)part(path, bed, DOOR_S, w, 0.0f, DOOR_N, FLOOR, 0.25f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  (void)part(-3.2f, bed, FIELD_N + 1.6f, 3.2f, 0.0f, FIELD_N, FLOOR, 0.25f, OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
  wall(-w - t, GATES_N, -1.7f, s, tall, DARK);
  wall(1.7f, GATES_N, w + t, s, tall, DARK);
  (void)part(-1.7f, 3.2f, GATES_N, 1.7f, tall, s, DARK, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  for (int side = -1; side <= 1; side += 2) {
    const float a = (float)side * w, b = (float)side * (w + t);
    wall(a, s, b, DOOR_S, tall, DARK);
    wall(a, DOOR_N, b, FIELD_N - t, tall, DARK);
    (void)part(a, 2.7f, DOOR_S, b, tall, DOOR_N, DARK, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  }
  wall(-w, FIELD_N, w, FIELD_N - t, tall, DARK);
  roof(-w - t, GATES_N, w + t, FIELD_N - t, tall, DARK);
  (void)obs_museum_water_basin(&(ObsMuseumBasin){.min = {OBS_GLOW_X - w, FIELD_N}, .max = {OBS_GLOW_X + w, s},
                                                 .level = -0.05f, .depth = -0.05f - bed, .ripples = 0.05f,
                                                 .look = {3.0f, 2.6f, 2.2f}});

  /* Where the path ends one has to know in the dark. */
  const float edge_y = -0.012f, x = OBS_GLOW_X, far = FIELD_N + 1.6f;
  const ObsCrate rims[8] = {
      {{x - path - 0.012f, edge_y, 0.5f * (s + DOOR_S)}, {0.02f, 0.02f, s - DOOR_S}, {1, 1, 1}},
      {{x + path + 0.012f, edge_y, 0.5f * (s + DOOR_S)}, {0.02f, 0.02f, s - DOOR_S}, {1, 1, 1}},
      {{x - path - 0.012f, edge_y, 0.5f * (DOOR_N + far)}, {0.02f, 0.02f, DOOR_N - far}, {1, 1, 1}},
      {{x + path + 0.012f, edge_y, 0.5f * (DOOR_N + far)}, {0.02f, 0.02f, DOOR_N - far}, {1, 1, 1}},
      {{x - 0.5f * (w + path), edge_y, DOOR_S + 0.012f}, {w - path, 0.02f, 0.02f}, {1, 1, 1}},
      {{x + 0.5f * (w + path), edge_y, DOOR_S + 0.012f}, {w - path, 0.02f, 0.02f}, {1, 1, 1}},
      {{x - 0.5f * (w + path), edge_y, DOOR_N - 0.012f}, {w - path, 0.02f, 0.02f}, {1, 1, 1}},
      {{x + 0.5f * (w + path), edge_y, DOOR_N - 0.012f}, {w - path, 0.02f, 0.02f}, {1, 1, 1}}};
  (void)obs_build_glow(obs_build_crates("Edges", rims, 8, 0.6f), WARM, 1.6f);

  static ObsCrate wires[LAMPS];
  static const float drop[][2] = {{0, -0.075f}, {0.045f, -0.055f}, {0.062f, -0.01f}, {0.045f, 0.045f}, {0.018f, 0.075f}, {0, 0.078f}};
  for (int i = 0; i < LAMPS; ++i) {
    const float x = ((float)(i % ACROSS) - 0.5f * (float)(ACROSS - 1)) * 1.42f + 0.7f * (random01() - 0.5f);
    const float z = s - 1.0f - 1.37f * (float)(i / ACROSS) + 0.7f * (random01() - 0.5f);
    const bool over = fabsf(x) < path + 0.35f || (z < DOOR_S + 0.4f && z > DOOR_N - 0.4f);
    const float y = (over ? 2.35f : 0.75f) + (over ? 2.4f : 3.8f) * random01();
    memcpy(glow.lamps[i].at, (float[]){OBS_GLOW_X + x, y, z}, sizeof(glow.lamps[i].at));
    glow.lamps[i].mesh = obs_build_lathe(drop, 6, 14);
    if (glow.lamps[i].mesh != SIZE_MAX) {
      Mesh *m = &scene->meshes.items[glow.lamps[i].mesh];
      glm_translate_make(m->model, glow.lamps[i].at);
      glm_mat4_copy(m->model, m->local_transform);
      m->roughnessFactor = 0.4f;
    }
    wires[i] = (ObsCrate){{OBS_GLOW_X + x, 0.5f * (y + 0.07f + tall), z}, {0.004f, tall - y - 0.07f, 0.004f}, {0.05f, 0.05f, 0.05f}};
  }
  (void)obs_build_crates("Wires", wires, LAMPS, 0.6f);

  /* At the end the moon goes before the sun. */
  static const float edge[][2] = {{1.50f, -0.02f}, {1.56f, -0.02f}, {1.56f, 0.02f}, {1.50f, 0.02f}, {1.50f, -0.02f}};
  static const float disc[][2] = {{0, -0.015f}, {1.49f, -0.015f}, {1.49f, 0.015f}, {0, 0.015f}};
  glow.ring = obs_build_glow(obs_build_lathe(edge, 5, 96), WARM, 9.0f);
  const size_t moon = obs_build_lathe(disc, 4, 96);
  mat4 m;
  glm_translate_make(m, (vec3){OBS_GLOW_X, 2.35f, FIELD_N + 0.14f});
  glm_rotate_x(m, GLM_PI_2f, m);
  obs_build_move(glow.ring, m);
  obs_build_move(moon, m);
  if (moon != SIZE_MAX) {
    glm_vec3_copy((float *)black, scene->meshes.items[moon].baseColorFactor);
    scene->meshes.items[moon].roughnessFactor = 1.0f;
  }
}

static float lamp_wants(int i, const float eye[3]) {
  const float *at = glow.lamps[i].at, t = glow.beat;
  const float x = at[0] - OBS_GLOW_X, z = at[2] + 41.2f, r = hypotf(x, z);
  switch (glow.mood) {
  case 0: { /* everybody breathes together, a little late at the edges */
    const float b = 0.5f + 0.5f * sinf(1.05f * t - 0.16f * r);
    return 0.35f + 3.6f * b * b;
  }
  case 1: { /* a wave comes over the water */
    const float b = 0.5f + 0.5f * sinf(0.62f * z + 0.18f * x + 1.5f * t);
    return 0.12f + 6.0f * b * b * b * b;
  }
  case 2: { /* it rains: something falls through the lamps */
    const float column = sinf(12.9898f * floorf(x / 1.42f + 40.0f) + 78.233f * floorf(z / 1.37f + 40.0f)) * 43758.547f;
    const float fall = fmodf(t * 0.55f + (column - floorf(column)) + at[1] / 9.0f, 1.0f);
    return 0.06f + 11.0f * expf(-14.0f * fall);
  }
  default: { /* it knows where one is */
    const float d = hypotf(at[0] - eye[0], at[2] - eye[2]);
    return 0.30f + 9.0f * expf(-0.045f * d * d);
  }
  }
}

static void update_field(const float eye[3], float dt, ObsGlowLight light) {
  static const float tint[4][2][3] = {{{1.0f, 0.62f, 0.28f}, {1.0f, 0.74f, 0.44f}},
                                      {{0.12f, 0.45f, 1.0f}, {0.55f, 0.85f, 1.0f}},
                                      {{0.62f, 0.75f, 1.0f}, {0.85f, 0.92f, 1.0f}},
                                      {{1.0f, 0.42f, 0.14f}, {1.0f, 0.80f, 0.40f}}};
  float middle[3][4] = {0}, tones[2][3];
  static const float ends[2][3] = {{0.45f, 0.62f, 1.0f}, {1.0f, 0.20f, 0.13f}}; /* moon, and rose */
  const float away = 2.0f * fabsf(glow.warmth - 0.5f);
  for (int k = 0; k < 2; ++k)
    for (int a = 0; a < 3; ++a)
      tones[k][a] = tint[glow.mood][k][a] + (ends[glow.warmth > 0.5f][a] - tint[glow.mood][k][a]) * away;
  for (int i = 0; i < LAMPS; ++i) {
    const float want = lamp_wants(i, eye);
    glow.lamps[i].glow = obs_ease(glow.lamps[i].glow, want, want > glow.lamps[i].glow ? 10.0f : 2.5f, dt);
    const float g = glow.lamps[i].glow, k = fminf(g / 6.0f, 1.0f);
    float color[3];
    for (int a = 0; a < 3; ++a)
      color[a] = tones[0][a] + (tones[1][a] - tones[0][a]) * k;
    obs_build_shine(glow.lamps[i].mesh, color, g);
    /* Eight lights must do for all of them: near, to the left and to the right. */
    const float *at = glow.lamps[i].at, dx = at[0] - eye[0], dz = at[2] - eye[2];
    const int group = dx * dx + dz * dz < 9.0f ? 0 : dx < 0.0f ? 1 : 2;
    const float weight = g / (1.0f + 0.05f * (dx * dx + dz * dz));
    for (int a = 0; a < 3; ++a)
      middle[group][a] += weight * at[a];
    middle[group][3] += weight;
  }
  for (int g = 0; light && g < 3; ++g)
    if (middle[g][3] > 0.01f)
      light((float[]){middle[g][0] / middle[g][3], middle[g][1] / middle[g][3], middle[g][2] / middle[g][3]}, 10.0f,
            tones[1], fminf(2.4f * middle[g][3], 60.0f));
  if (light)
    light((float[]){OBS_GLOW_X, 2.35f, FIELD_N + 0.9f}, 7.0f, WARM, 16.0f * obs_light_level(glow.eclipse));
}

static void press_mood(int mood) { glow.mood = mood; }
static bool lit_mood(int mood) { return glow.mood == mood; }

/// Colour

/* Three circles of light on a wall, cut into what each point gets. */
static void build_parts(void) {
  static const float middle[3][2] = {{0.0f, 0.62f}, {-0.54f, -0.31f}, {0.54f, -0.31f}};
  static float points[PARTS][6 * 4096][3];
  size_t count[PARTS] = {0};
  const float r = 1.02f, cell = 0.03f, x = OBS_GLOW_X + COLOR_W + 0.06f, y = 2.5f, z = -41.2f;
  /* Rows of the wall; each is cut exactly where a circle begins or ends. */
  for (float v = -1.5f; v < 1.8f; v += cell) {
    float cuts[8] = {-2.0f, 2.0f};
    int n = 2;
    for (int c = 0; c < 3; ++c) {
      const float h = r * r - (v + 0.5f * cell - middle[c][1]) * (v + 0.5f * cell - middle[c][1]);
      if (h > 0.0f) {
        cuts[n++] = middle[c][0] - sqrtf(h);
        cuts[n++] = middle[c][0] + sqrtf(h);
      }
    }
    for (int i = 1; i < n; ++i)
      for (int k = i; k > 0 && cuts[k] < cuts[k - 1]; --k)
        glm_swapf(&cuts[k], &cuts[k - 1]);
    for (int i = 0; i + 1 < n; ++i) {
      const float u = 0.5f * (cuts[i] + cuts[i + 1]), w = v + 0.5f * cell;
      int who = 0;
      for (int c = 0; c < 3; ++c)
        who |= (hypotf(u - middle[c][0], w - middle[c][1]) < r) << c;
      if (!who || count[who - 1] + 6 > 6 * 4096)
        continue;
      const float q[4][3] = {{x, y + v, z - cuts[i]}, {x, y + v, z - cuts[i + 1]}, {x, y + v + cell, z - cuts[i + 1]}, {x, y + v + cell, z - cuts[i]}};
      static const int tri[6] = {0, 1, 2, 0, 2, 3};
      for (int k = 0; k < 6; ++k)
        memcpy(points[who - 1][count[who - 1]++], q[tri[k]], sizeof(q[0]));
    }
  }
  for (int i = 0; i < PARTS; ++i)
    glow.parts[i] = obs_build_glow(obs_build_triangles("Colours", (const float(*)[3])points[i], count[i], IRON, 1.0f), PALE, 1.0f);
}

static void build_color(void) {
  const float e = -FIELD_HALF - THICK, w = COLOR_W, n = -47.4f, s = -35.0f, tall = 5.0f, t = THICK;
  static const float pale[3] = {0.90f, 0.90f, 0.90f};
  ground(w, s, e, n, pale, 0.55f);
  wall(w - t, s, w, n, tall, pale);
  wall(w - t, s + t, e, s, tall, pale);
  wall(w - t, n, e, n - t, tall, pale);
  /* The way in is seen from here as white as everything else. */
  wall(e - 0.05f, s, e, DOOR_S, tall, pale);
  wall(e - 0.05f, DOOR_N, e, n, tall, pale);
  (void)part(e - 0.05f, 2.7f, DOOR_S, e, tall, DOOR_N, pale, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  roof(w - t, s + t, e, n - t, tall, pale);
  build_parts();
}

void obs_glow_mix(float color[3]) { memcpy(color, glow.mix, sizeof(glow.mix)); }

static void update_color(float dt, ObsGlowLight light) {
  for (int a = 0; a < 3; ++a) {
    const float wave = 0.5f + 0.5f * sinf(0.19f * glow.clock + 2.0944f * (float)a);
    const float want = glow.drift ? wave * wave * (3.0f - 2.0f * wave) : glow.lamps_at[a] * glow.lamps_at[a];
    glow.mix[a] = obs_ease(glow.mix[a], want, glow.drift ? 2.2f : 12.0f, dt);
  }
  for (int i = 0; i < PARTS; ++i) {
    float color[3];
    for (int a = 0; a < 3; ++a)
      color[a] = (i + 1) >> a & 1 ? fmaxf(glow.mix[a], 0.004f) : 0.0f;
    obs_build_shine(glow.parts[i], color, 3.2f);
  }
  const float most = fmaxf(fmaxf(glow.mix[0], glow.mix[1]), glow.mix[2]);
  if (light && most > 0.004f) {
    const float full[3] = {0.02f + glow.mix[0], 0.02f + glow.mix[1], 0.02f + glow.mix[2]};
    for (int i = 0; i < 4; ++i)
      light((float[]){OBS_GLOW_X - 15.0f - 7.4f * (float)(i % 2), 2.6f, -38.2f - 6.0f * (float)(i / 2)}, 13.0f, full, 34.0f);
  }
}

/* The eye sees half the light as nearly as bright, so the knobs go by squares. */
static float get_lamp(int a) { return glow.drift ? sqrtf(fmaxf(glow.mix[a], 0.0f)) : glow.lamps_at[a]; }
static void set_lamp(int a, float v) {
  if (glow.drift) /* what it was just then is where one takes over */
    for (int k = 0; k < 3; ++k)
      glow.lamps_at[k] = sqrtf(fmaxf(glow.mix[k], 0.0f));
  glow.drift = false;
  glow.lamps_at[a] = v;
}
static void press_drift(int unused) { (void)unused; glow.drift = !glow.drift; }
static bool lit_drift(int unused) { (void)unused; return glow.drift; }

/// Sky

static const float WASHES[4][3] = {{1.0f, 0.36f, 0.12f}, {0.95f, 0.16f, 0.42f}, {0.10f, 0.62f, 0.55f}, {0.92f, 0.86f, 0.78f}};

static void build_sky(void) {
  const float w = FIELD_HALF + THICK, e = SKY_E, n = -46.2f, s = -36.2f, tall = 5.4f, t = THICK, hole = 1.7f;
  const float cx = 0.5f * (w + e), cz = 0.5f * (n + s);
  ground(w, s, e, n, (float[]){0.45f, 0.42f, 0.38f}, 0.7f);
  wall(e, s + t, e + t, n - t, tall, LIME);
  wall(w, s + t, e, s, tall, LIME);
  wall(w, n, e, n - t, tall, LIME);
  wall(w, s, w + 0.05f, DOOR_S, tall, LIME);
  wall(w, DOOR_N, w + 0.05f, n, tall, LIME);
  (void)part(w, 2.7f, DOOR_S, w + 0.05f, tall, DOOR_N, LIME, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* The roof ends as thin as paper, so that the sky lies on it. */
  static const float thin = 0.03f;
#define LID(x0, z0, x1, z1) (void)part(x0, tall, z0, x1, tall + thin, z1, LIME, 0.95f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE)
  LID(w, s + t, cx - hole, n - t);
  LID(cx + hole, s + t, e + t, n - t);
  LID(cx - hole, s + t, cx + hole, cz + hole);
  LID(cx - hole, cz - hole, cx + hole, n - t);
#undef LID
  /* A bench all around, with light behind its back. */
  const float d = 0.52f, h = 0.44f;
  static const float oak[3] = {0.42f, 0.28f, 0.17f};
#define BENCH(x0, z0, x1, z1) (void)part(x0, 0.0f, z0, x1, h, z1, oak, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD)
  BENCH(e - d, s - d, e, n + d);
  BENCH(w + 1.0f, s, e, s - d);
  BENCH(w + 1.0f, n + d, e, n);
#undef BENCH
  for (int i = 0; i < 3; ++i) {
    const float at[3][3] = {{e - 0.03f, 1.52f, cz}, {0.5f * (w + e) + 0.5f, 1.52f, s - 0.03f}, {0.5f * (w + e) + 0.5f, 1.52f, n + 0.03f}};
    const float size[3][3] = {{0.03f, 0.03f, 9.6f}, {e - w - 1.4f, 0.03f, 0.03f}, {e - w - 1.4f, 0.03f, 0.03f}};
    glow.cove[i] = obs_build_glow(seen(at[i][0], at[i][1], at[i][2], size[i][0], size[i][1], size[i][2], IRON, 0.8f), WASHES[0], 4.0f);
    /* what hides it from whoever sits */
    (void)seen(at[i][0] - (i == 0 ? 0.03f : 0.0f), at[i][1] - 0.03f, at[i][2] + (i == 1 ? -0.03f : i == 2 ? 0.03f : 0.0f),
               size[i][0] + (i == 0 ? 0.03f : 0.0f), 0.015f, size[i][2] + (i == 0 ? 0.0f : 0.03f), LIME, 0.9f);
  }
}

static void update_sky(float dt, ObsGlowLight light) {
  float want[3];
  if (glow.wash_choice == 4) { /* through all of them, a minute and a half each time */
    const float turn = glow.clock / 24.0f, mix = obs_smooth(0.3f, 1.0f, turn - floorf(turn));
    const int from = (int)turn % 4;
    for (int a = 0; a < 3; ++a)
      want[a] = WASHES[from][a] + (WASHES[(from + 1) % 4][a] - WASHES[from][a]) * mix;
  } else {
    memcpy(want, WASHES[glow.wash_choice], sizeof(want));
  }
  for (int a = 0; a < 3; ++a)
    glow.wash[a] = obs_ease(glow.wash[a], want[a], 0.8f, dt);
  for (int i = 0; i < 3; ++i)
    obs_build_shine(glow.cove[i], glow.wash, 5.0f);
  if (light)
    for (int i = 0; i < 4; ++i)
      light((float[]){OBS_GLOW_X + (i % 2 ? 20.4f : 14.0f), 2.5f, -38.6f - 5.2f * (float)(i / 2)}, 9.0f, glow.wash, 17.0f);
}
static void press_wash(int i) { glow.wash_choice = i; }
static bool lit_wash(int i) { return glow.wash_choice == i; }

/// Knobs

static float get_tempo(int unused) { (void)unused; return 0.5f + 0.25f * log2f(fmaxf(glow.tempo, 0.25f)); }
static void set_tempo(int unused, float v) { (void)unused; glow.tempo = v < 0.01f ? 0.0f : exp2f(4.0f * v - 2.0f); }
static void say_tempo(int unused, float v, char *line, size_t size) {
  (void)unused;
  (void)v;
  if (glow.tempo <= 0.0f)
    snprintf(line, size, "they hold their breath");
  else
    snprintf(line, size, "%.0f breaths a minute", (double)(10.0f * glow.tempo));
}
static float get_warmth(int unused) { (void)unused; return glow.warmth; }
static void set_warmth(int unused, float v) { (void)unused; glow.warmth = v; }
static void say_warmth(int unused, float v, char *line, size_t size) {
  (void)unused;
  static const char *const names[6] = {"moon", "frost", "as it is", "candle", "ember", "rose"};
  snprintf(line, size, "%s", v == 0.5f ? names[2] : names[(int)(5.0f * v + 0.5f)]);
}
static float get_octave(int unused) { (void)unused; return 0.5f * (glow.octave + 1.0f); }
static void set_octave(int unused, float v) { (void)unused; glow.octave = roundf(24.0f * v - 12.0f) / 12.0f; }
static void say_octave(int unused, float v, char *line, size_t size) {
  (void)unused;
  snprintf(line, size, "%+.0f half steps", (double)roundf(24.0f * v - 12.0f));
}
#define KNOB(name, what, says, argument) {name, obs_panel_grab, NULL, obs_panel_dial(&(ObsPanelDial){get_##what, set_##what, says, argument})}

/// All of it

void obs_glow_build(void) {
  memset(&glow, 0, sizeof(glow));
  glow.random = 99u;
  glow.tempo = 1.0f;
  glow.warmth = 0.5f;
  glow.drift = true;
  glow.wash_choice = 4;
  memcpy(glow.wash, WASHES[0], sizeof(glow.wash));
  obs_build_dim(0.6f);
  build_harp();
  build_gates();
  build_field();
  obs_build_dim(0.0f);
  build_color();
  build_sky();
  glow.built = true;
}

void obs_glow_panels(void) {
#define PANEL(x, z, facing, ...)                                                                                        \
  (void)obs_panel_add(&(ObsPanelPlace){{OBS_GLOW_X + (x), 0.98f, z}, facing, 0.0f}, (const ObsPanelButton[]){__VA_ARGS__}, \
                      sizeof((const ObsPanelButton[]){__VA_ARGS__}) / sizeof(ObsPanelButton))
  PANEL(1.05f, -39.2f, 135, {"Breathe", press_mood, lit_mood, 0}, {"Tide", press_mood, lit_mood, 1},
        {"Rain", press_mood, lit_mood, 2}, {"Follow me", press_mood, lit_mood, 3},
        KNOB("Tempo", tempo, say_tempo, 0), KNOB("Warmth", warmth, say_warmth, 0));
  PANEL(1.62f, -1.0f, 100, KNOB("Octave", octave, say_octave, 0));
  PANEL(-19.2f, -41.2f, 0, KNOB("Red", lamp, NULL, 0), KNOB("Green", lamp, NULL, 1),
        KNOB("Blue", lamp, NULL, 2), {"Let it drift", press_drift, lit_drift, 0});
  PANEL(12.2f, -43.1f, 0, {"Ember", press_wash, lit_wash, 0}, {"Rose", press_wash, lit_wash, 1},
        {"Lagoon", press_wash, lit_wash, 2}, {"Chalk", press_wash, lit_wash, 3}, {"All of them", press_wash, lit_wash, 4});
#undef PANEL
  glow.eclipse = obs_light_add(OBS_LIGHT_FLAME, (float[]){OBS_GLOW_X, 2.35f, FIELD_N + 0.15f}, 1.5f, glow.ring);
}

void obs_glow_clear(void) { memset(&glow, 0, sizeof(glow)); }

void obs_glow_update(const float eye[3], const float feet[3], float dt, ObsGlowLight light) {
  if (!glow.built)
    return;
  glow.clock += dt;
  glow.beat += glow.tempo * dt;
  const float z = eye[2], x = fabsf(eye[0] - OBS_GLOW_X);
  update_harp(feet, dt, z > HARP_N - 6.0f ? light : NULL);
  update_gates(feet, dt, z < -7.0f && z > GATES_N - 5.0f && x < 6.0f ? light : NULL);
  update_field(eye, dt, z < GATES_N + 7.0f && x < FIELD_HALF + 2.0f ? light : NULL);
  update_color(dt, z < GATES_N && eye[0] - OBS_GLOW_X < -FIELD_HALF + 5.0f ? light : NULL);
  update_sky(dt, z < GATES_N && eye[0] - OBS_GLOW_X > FIELD_HALF - 5.0f ? light : NULL);
}

void obs_glow_link(ObsMeshLinks *links) {
  for (int i = 0; i < BEAMS; ++i) {
    (void)obs_mesh_links_add(links, scene, &glow.beams[i].mesh);
    (void)obs_mesh_links_add(links, scene, &glow.beams[i].spot);
  }
  for (int i = 0; i < GATES; ++i)
    (void)obs_mesh_links_add(links, scene, &glow.gates[i]);
  for (int i = 0; i < LAMPS; ++i)
    (void)obs_mesh_links_add(links, scene, &glow.lamps[i].mesh);
  for (int i = 0; i < PARTS; ++i)
    (void)obs_mesh_links_add(links, scene, &glow.parts[i]);
  for (int i = 0; i < 3; ++i)
    (void)obs_mesh_links_add(links, scene, &glow.cove[i]);
}
