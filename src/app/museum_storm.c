/// museum_storm — lightning, and thunder as much later as it is far away
#include "museum_storm.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_sound.h"
#include "scene.h"

#include <math.h>
#include <string.h>

/// State

#define BOLTS 3
#define PIECES 96
#define COMING 6         /* thunders on their way */
#define SOUND 340.0f     /* m/s */
#define FAR_OFF 2600.0f  /* beyond, nobody hears it */
#define SHOWN 130.0f     /* where a bolt is drawn, however far it is */

static struct {
  bool built;
  size_t bolts[BOLTS];
  int shown; /* 1 + the bolt in the sky, or 0 */
  uint32_t random;
  float due, flash, again, turn;
  int left; /* strokes that follow through the same channel */
  struct { float in, metres, turn; } coming[COMING];
  int strikes, thunders;
} storm = {.random = 77u};

static float some(float from, float till) { return from + (till - from) * obs_random01(&storm.random); }

/// Building

/* One stretch, seen from both sides, that ends as wide as the next begins. */
static size_t stretch(float (*to)[3], const float a[2], const float b[2], float wide_a, float wide_b) {
  const float dx = b[0] - a[0], dy = b[1] - a[1], k = 0.5f / fmaxf(hypotf(dx, dy), 0.01f);
  const float n[2] = {dy * k, -dx * k};
  const float corner[4][2] = {{a[0] - n[0] * wide_a, a[1] - n[1] * wide_a}, {a[0] + n[0] * wide_a, a[1] + n[1] * wide_a},
                              {b[0] + n[0] * wide_b, b[1] + n[1] * wide_b}, {b[0] - n[0] * wide_b, b[1] - n[1] * wide_b}};
  static const int around[12] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
  for (int i = 0; i < 12; ++i) {
    to[i][0] = corner[around[i]][0];
    to[i][1] = corner[around[i]][1];
    to[i][2] = 0.0f;
  }
  return 12;
}

/* A walk downwards that never goes straight, with branches that end thin. */
static size_t build_bolt(void) {
  static float points[12 * PIECES][3];
  size_t count = 0, begun = 0;
  struct { float at[2], lean; } branch[4];
  for (size_t arm = 0; arm <= begun && arm < 5; ++arm) {
    float at[2] = {some(-6.0f, 6.0f), 92.0f}, lean = 0.0f;
    if (arm) {
      memcpy(at, branch[arm - 1].at, sizeof(at));
      lean = branch[arm - 1].lean;
    }
    const float top = at[1], low = arm ? fmaxf(top - some(14.0f, 30.0f), 12.0f) : 7.0f, wide = arm ? 0.30f : 0.62f;
    while (at[1] > low && count + 12 <= 12 * PIECES) {
      const float tall = some(1.2f, 4.2f), thin = arm ? 1.0f : 0.45f;
      const float before = 1.0f - thin * (top - at[1]) / (top - low);
      const float next[2] = {at[0] + lean + some(-2.3f, 2.3f), at[1] - tall};
      count += stretch(points + count, at, next, wide * before, wide * fmaxf(1.0f - thin * (top - next[1]) / (top - low), 0.05f));
      memcpy(at, next, sizeof(at));
      lean = 0.75f * lean + some(-0.5f, 0.5f);
      if (!arm && begun < 4 && at[1] < 78.0f - 15.0f * (float)begun) {
        memcpy(branch[begun].at, at, sizeof(at));
        branch[begun].lean = begun % 2 ? 2.4f : -2.4f;
        ++begun;
      }
    }
  }
  const size_t mesh = obs_build_glow(obs_build_triangles("Lightning", points, count, (float[]){0, 0, 0}, 1.0f), (float[]){0.78f, 0.84f, 1.0f}, 0.0f);
  if (mesh != SIZE_MAX)
    scene->meshes.items[mesh].visible = false;
  return mesh;
}

void obs_storm_build(void) {
  for (int i = 0; i < BOLTS; ++i)
    storm.bolts[i] = build_bolt();
  storm.built = true;
}
void obs_storm_clear(void) {
  memset(&storm, 0, sizeof(storm));
  storm.random = 77u;
}
void obs_storm_link(ObsMeshLinks *links) {
  for (int i = 0; storm.built && i < BOLTS; ++i)
    (void)obs_mesh_links_add(links, scene, &storm.bolts[i]);
}

/// Striking

static void show(int bolt) {
  if (storm.shown && storm.shown != bolt && storm.bolts[storm.shown - 1] < scene->meshes.count)
    scene->meshes.items[storm.bolts[storm.shown - 1]].visible = false;
  storm.shown = bolt;
  if (bolt && storm.bolts[bolt - 1] < scene->meshes.count)
    scene->meshes.items[storm.bolts[bolt - 1]].visible = true;
}

void obs_storm_strike(float metres) {
  if (!storm.built)
    return;
  if (!(metres > 0.0f))
    metres = 180.0f + (FAR_OFF - 180.0f) * powf(obs_random01(&storm.random), 1.6f);
  storm.turn = some(-0.4f, 2.6f); /* over the meadow, where one looks */
  storm.flash = glm_clamp(1.15f - metres / FAR_OFF, 0.25f, 1.0f);
  storm.left = (int)some(1.0f, 4.0f);
  storm.again = some(0.05f, 0.12f);
  ++storm.strikes;
  show(1 + (int)some(0.0f, (float)BOLTS - 0.01f));
  for (int i = 0; i < COMING; ++i)
    if (!(storm.coming[i].metres > 0.0f)) {
      storm.coming[i].in = metres / SOUND;
      storm.coming[i].metres = metres;
      storm.coming[i].turn = storm.turn;
      break;
    }
}

void obs_storm_rest(void) {
  storm.flash = 0.0f;
  storm.left = 0;
  if (storm.built)
    show(0);
}

void obs_storm_update(float rain, bool here, const float eye[3], float dt) {
  if (!storm.built)
    return;
  if (!here) { /* what is on its way does not follow through a door */
    memset(storm.coming, 0, sizeof(storm.coming));
    obs_storm_rest();
    return;
  }
  if (rain < 50.0f) {
    storm.due = some(2.0f, 5.0f); /* the first one does not keep one waiting */
  } else if ((storm.due -= dt) <= 0.0f) {
    obs_storm_strike(0.0f);
    storm.due = some(0.6f, 1.5f) * (22.0f - 16.0f * glm_clamp((rain - 50.0f) / 70.0f, 0.0f, 1.0f));
  }
  for (int i = 0; i < COMING; ++i) {
    if (!(storm.coming[i].metres > 0.0f) || (storm.coming[i].in -= dt) > 0.0f)
      continue;
    const float close = 1.0f - fminf(storm.coming[i].metres / FAR_OFF, 1.0f), a = storm.coming[i].turn;
    obs_museum_sound_call(OBS_CALL_THUNDER, fmaxf(close, 0.05f), 0.55f + 0.75f * close * close,
                          (float[]){eye[0] + 40.0f * cosf(a), eye[1] + 18.0f, eye[2] + 40.0f * sinf(a)});
    storm.coming[i].metres = 0.0f;
    ++storm.thunders;
  }
  if (storm.left && (storm.again -= dt) <= 0.0f) {
    storm.flash = fmaxf(storm.flash, some(0.45f, 0.9f));
    storm.again = some(0.05f, 0.16f);
    --storm.left;
  }
  storm.flash *= expf(-13.0f * dt);
  if (storm.flash < 0.012f && !storm.left)
    storm.flash = 0.0f;
  if (!storm.shown)
    return;
  if (storm.flash <= 0.0f) {
    show(0);
    return;
  }
  const size_t mesh = storm.bolts[storm.shown - 1];
  mat4 m;
  glm_translate_make(m, (vec3){eye[0] + SHOWN * cosf(storm.turn), 0.0f, eye[2] + SHOWN * sinf(storm.turn)});
  glm_rotate_y(m, 1.5707963f - storm.turn, m);
  obs_build_move(mesh, m);
  obs_build_shine(mesh, (float[]){0.78f, 0.84f, 1.0f}, 60.0f * storm.flash);
}

float obs_storm_flash(float direction[3]) {
  vec3 d = {-cosf(storm.turn), -0.75f, -sinf(storm.turn)};
  glm_vec3_normalize(d);
  memcpy(direction, d, sizeof(d));
  return storm.flash;
}
int obs_storm_strikes(void) { return storm.strikes; }
int obs_storm_thunders(void) { return storm.thunders; }
