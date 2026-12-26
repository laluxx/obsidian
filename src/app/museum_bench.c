/// museum_bench — an optical bench: a beam, and glass to put in its way
#include "museum_bench.h"
#include "context.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_sound.h"
#include "optics.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <float.h>
#include <math.h>
#include <string.h>

/// State

#define THINGS 5
#define WAVES 11   /* colours a white beam is made of */
#define POINTS 10
#define HALF_X 0.95f
#define HALF_Z 0.70f
#define BEAM_Y 0.045f
#define TALL 0.09f

typedef struct {
  const char *name;
  ObsOptic shape; /* around the origin */
  float home[3], at[3]; /* x, z, turn */
  float reach;
  size_t mesh;
  int target;
} Thing;

static struct {
  bool built;
  float center[3];
  Thing things[THINGS];
  size_t beams[WAVES][POINTS - 1];
  float ends[WAVES][2];
  int color, over, held; /* things, -1 for none */
  float grip[2];         /* from its middle to the hand */
  float look[2];
  bool looking, dirty, was_down;
} bench = {.over = -1, .held = -1};

/// Building

static void part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                 ObsFinish finish, ObsSurface surface) {
  const float *c = bench.center;
  (void)obs_build_solid((float[]){c[0] + x0, c[1] + y0, c[2] + z0}, (float[]){c[0] + x1, c[1] + y1, c[2] + z1}, color,
                        rough, finish, surface);
}

static void grab(int i) { bench.held = i; }

static void add(int i, const char *name, const ObsOptic *shape, float x, float z, float turn) {
  Thing *t = &bench.things[i];
  *t = (Thing){.name = name, .shape = *shape, .home = {x, z, turn}, .at = {x, z, turn}};
  float outline[OBS_OPTIC_CORNERS][2];
  for (int k = 0; k < shape->count; ++k) {
    memcpy(outline[k], shape->corner[k], sizeof(outline[k]));
    t->reach = fmaxf(t->reach, hypotf(outline[k][0], outline[k][1]));
  }
  t->mesh = obs_build_prism((const float(*)[2])outline, (size_t)shape->count, TALL, (float[]){0.93f, 0.97f, 0.97f}, 0.03f);
  if (t->mesh != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[t->mesh];
    if (shape->mirror) {
      m->metallicFactor = 1.0f;
    } else {
      m->transmissionFactor = 0.94f;
      m->thicknessFactor = 0.05f;
      m->ior = shape->index;
      m->dispersion = 1.0f;
    }
  }
  t->target = obs_panel_count();
  (void)obs_panel_add_target((float[]){0, -100, 0}, 0.10f, &(ObsPanelButton){name, grab, NULL, i});
}

void obs_bench_build(const float center[3]) {
  memset(&bench, 0, sizeof(bench));
  bench.over = bench.held = -1;
  memcpy(bench.center, center, sizeof(bench.center));
  static const float black[3] = {0.035f, 0.035f, 0.04f}, iron[3] = {0.12f, 0.12f, 0.13f}, brass[3] = {0.83f, 0.60f, 0.26f};
  part(-HALF_X, -0.05f, -HALF_Z, HALF_X, 0.0f, HALF_Z, black, 0.55f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  part(-HALF_X + 0.25f, -center[1], -0.30f, -HALF_X + 0.33f, -0.05f, 0.30f, iron, 0.5f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  part(HALF_X - 0.33f, -center[1], -0.30f, HALF_X - 0.25f, -0.05f, 0.30f, iron, 0.5f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  /* The lamp it all comes from, and a pale rim to catch the colours on. */
  part(-HALF_X - 0.02f, 0.0f, 0.09f, -HALF_X + 0.17f, 0.085f, 0.19f, brass, 0.3f, OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  static const float card[3] = {0.88f, 0.87f, 0.84f};
  part(HALF_X - 0.012f, 0.0f, -HALF_Z, HALF_X, 0.13f, HALF_Z, card, 0.95f, OBS_FINISH_PLAIN, OBS_SURFACE_WOOD);
  part(-HALF_X, 0.0f, -HALF_Z, HALF_X, 0.13f, -HALF_Z + 0.012f, card, 0.95f, OBS_FINISH_PLAIN, OBS_SURFACE_WOOD);

  const float glass = 1.60f, parts = 0.034f; /* flint twice as heavy as it exists: the table is short */
  const ObsOptic prism = {.corner = {{0, -0.150f}, {0.13f, 0.075f}, {-0.13f, 0.075f}}, .count = 3, .index = glass, .disperse = parts};
  /* Outlines run counterclockwise in x and z for the rays. */
  ObsOptic lens = {.count = OBS_OPTIC_CORNERS, .index = 1.5f, .disperse = 0.004f};
  for (int k = 0; k < OBS_OPTIC_CORNERS; ++k) { /* two arcs that meet in an edge */
    const int side = k < OBS_OPTIC_CORNERS / 2 ? 0 : 1, i = k - side * OBS_OPTIC_CORNERS / 2;
    const float a = -0.62f + 1.24f * (float)i / (float)(OBS_OPTIC_CORNERS / 2), r = 0.26f, sink = r * cosf(0.62f);
    lens.corner[k][0] = (side ? -1.0f : 1.0f) * (r * cosf(a) - sink);
    lens.corner[k][1] = (side ? -1.0f : 1.0f) * r * sinf(a);
  }
  const ObsOptic mirror = {.corner = {{-0.012f, -0.15f}, {0.012f, -0.15f}, {0.012f, 0.15f}, {-0.012f, 0.15f}}, .count = 4, .mirror = true, .index = 1};
  add(0, "Prism", &prism, -0.25f, 0.08f, -1.46f);
  add(1, "Mirror", &mirror, 0.66f, 0.40f, 0.6f);
  add(2, "Second prism", &prism, 0.24f, 0.44f, 0.3f);
  add(3, "Lens", &lens, 0.72f, -0.22f, 0.0f);
  add(4, "Second mirror", &mirror, -0.68f, -0.30f, 0.0f);
  for (int w = 0; w < WAVES; ++w)
    for (int k = 0; k < POINTS - 1; ++k) {
      bench.beams[w][k] = obs_build_box(center, (float[]){1, 1, 1}, NULL, (float[]){0.02f, 0.02f, 0.02f}, 1.0f, OBS_FINISH_PLAIN);
      if (bench.beams[w][k] != SIZE_MAX)
        scene->meshes.items[bench.beams[w][k]].visible = false;
    }
  bench.dirty = bench.built = true;
}

void obs_bench_clear(void) {
  memset(&bench, 0, sizeof(bench));
  bench.over = bench.held = -1;
}

/// Hands

void obs_bench_aim(const float eye[3], const float aim[3], bool hold) {
  if (!bench.built)
    return;
  const float t = aim[1] < -0.01f ? (bench.center[1] + 0.5f * TALL - eye[1]) / aim[1] : -1.0f;
  bench.look[0] = eye[0] + t * aim[0] - bench.center[0];
  bench.look[1] = eye[2] + t * aim[2] - bench.center[2];
  bench.looking = t > 0.0f && t < 3.2f && fabsf(bench.look[0]) < HALF_X + 0.1f && fabsf(bench.look[1]) < HALF_Z + 0.1f;
  if (!hold && bench.held >= 0) {
    bench.held = -1;
    obs_museum_sound_button(false, bench.center);
  }
  if (bench.held >= 0) {
    Thing *h = &bench.things[bench.held];
    if (!bench.was_down)
      for (int a = 0; a < 2; ++a)
        bench.grip[a] = bench.looking ? h->at[a] - bench.look[a] : 0.0f;
    bench.was_down = true;
    if (bench.looking) {
      const float edge[2] = {HALF_X - 0.16f, HALF_Z - 0.16f};
      for (int a = 0; a < 2; ++a)
        h->at[a] = glm_clamp(bench.look[a] + bench.grip[a], -edge[a], edge[a]);
      bench.dirty = true;
    }
    return;
  }
  bench.was_down = false;
  bench.over = -1;
  float best = 0.05f;
  for (int i = 0; i < THINGS; ++i) {
    const Thing *h = &bench.things[i];
    const float away = hypotf(h->at[0] - bench.look[0], h->at[1] - bench.look[1]) - h->reach;
    if (bench.looking && away < best) {
      best = away;
      bench.over = i;
    }
    obs_panel_move(h->target, (float[]){0, -100, 0});
  }
  if (bench.over >= 0)
    obs_panel_move(bench.things[bench.over].target,
                   (float[]){bench.center[0] + bench.look[0], bench.center[1] + 0.5f * TALL, bench.center[2] + bench.look[1]});
}

bool obs_bench_held(void) { return bench.held >= 0; }

bool obs_bench_wheel(float steps) {
  const int i = bench.held >= 0 ? bench.held : bench.over;
  if (!bench.built || i < 0 || steps == 0.0f)
    return false;
  bench.things[i].at[2] += 0.07f * steps;
  bench.dirty = true;
  return true;
}

const char *obs_bench_hint(const ObsPanelButton *b) {
  static const char *const hints[THINGS] = {
      "Prism: hold to move, scroll to turn", "Mirror: hold to move, scroll to turn", "Prism: hold to move, scroll to turn",
      "Lens: hold to move, scroll to turn", "Mirror: hold to move, scroll to turn"};
  return b && b->press == grab ? hints[b->argument] : NULL;
}

void obs_bench_press(int what) {
  if (what < 4)
    bench.color = what;
  else
    for (int i = 0; i < THINGS; ++i)
      memcpy(bench.things[i].at, bench.things[i].home, sizeof(bench.things[i].at));
  bench.dirty = true;
}
bool obs_bench_lit(int what) { return what == bench.color; }
void obs_bench_place(int i, float x, float z, float turn) {
  if (i < 0 || i >= THINGS)
    return;
  memcpy(bench.things[i].at, (float[]){x, z, turn}, sizeof(bench.things[i].at));
  bench.dirty = true;
}
void obs_bench_thing(int i, float at[3]) {
  const Thing *t = &bench.things[i >= 0 && i < THINGS ? i : 0];
  memcpy(at, (float[]){bench.center[0] + t->at[0], bench.center[1] + 0.5f * TALL, bench.center[2] + t->at[1]}, 3 * sizeof(float));
}
float obs_bench_spread(void) {
  return hypotf(bench.ends[0][0] - bench.ends[WAVES - 1][0], bench.ends[0][1] - bench.ends[WAVES - 1][1]);
}

/// Light

/* A bar of light from one point to the next. */
static void beam(size_t mesh, const float a[2], const float b[2], float y, float wide, const float color[3], float strength) {
  if (mesh >= scene->meshes.count)
    return;
  Mesh *m = &scene->meshes.items[mesh];
  const float dx = b[0] - a[0], dz = b[1] - a[1], length = hypotf(dx, dz);
  mat4 model;
  glm_translate_make(model, (vec3){bench.center[0] + 0.5f * (a[0] + b[0]), bench.center[1] + y,
                                   bench.center[2] + 0.5f * (a[1] + b[1])});
  glm_rotate_y(model, -atan2f(dz, dx), model);
  glm_scale(model, (vec3){fmaxf(length, 0.0005f), wide, wide});
  m->visible = true;
  obs_build_move(mesh, model);
  obs_build_shine(mesh, color, strength);
  markMeshDirty(&context, (uint32_t)mesh);
}

static void trace(void) {
  ObsOptic there[THINGS];
  for (int i = 0; i < THINGS; ++i) {
    const Thing *t = &bench.things[i];
    const float c = cosf(t->at[2]), s = sinf(t->at[2]);
    there[i] = t->shape;
    for (int k = 0; k < there[i].count; ++k) {
      const float x = t->shape.corner[k][0], z = t->shape.corner[k][1];
      there[i].corner[k][0] = t->at[0] + c * x - s * z;
      there[i].corner[k][1] = t->at[1] + s * x + c * z;
    }
    mat4 m;
    glm_translate_make(m, (vec3){bench.center[0] + t->at[0], bench.center[1] + 0.001f, bench.center[2] + t->at[1]});
    glm_rotate_y(m, -t->at[2], m);
    obs_build_move(t->mesh, m);
  }
  static const float laser[4] = {0, 0.640f, 0.532f, 0.415f};
  const float low[2] = {-HALF_X + 0.012f, -HALF_Z + 0.012f}, high[2] = {HALF_X - 0.012f, HALF_Z};
  float points[WAVES][POINTS][2];
  int count[WAVES];
  const int waves = bench.color ? 1 : WAVES;
  for (int w = 0; w < waves; ++w) {
    const float wave = bench.color ? laser[bench.color] : 0.405f + 0.265f * (float)w / (float)(WAVES - 1);
    count[w] = obs_optic_trace(there, THINGS, (float[]){-HALF_X + 0.17f, 0.14f}, (float[]){1, 0}, wave, low, high, points[w], POINTS);
    memcpy(bench.ends[w], points[w][count[w] - 1], sizeof(bench.ends[w]));
    if (bench.color)
      memcpy(bench.ends[WAVES - 1], bench.ends[w], sizeof(bench.ends[w]));
  }
  /* As long as all go the same way they are one white beam. */
  int joint = 0;
  for (bool same = !bench.color; same && joint < POINTS - 1; joint += same)
    for (int w = 0; w < waves && same; ++w)
      same = joint + 1 < count[w] && hypotf(points[w][joint + 1][0] - points[0][joint + 1][0],
                                            points[w][joint + 1][1] - points[0][joint + 1][1]) < 0.0015f;
  for (int w = 0; w < WAVES; ++w)
    for (int k = 0; k < POINTS - 1; ++k) {
      const size_t mesh = bench.beams[w][k];
      if (w >= waves || k + 1 >= count[w] || (k < joint && w)) {
        if (mesh < scene->meshes.count && scene->meshes.items[mesh].visible) {
          scene->meshes.items[mesh].visible = false;
          markMeshDirty(&context, (uint32_t)mesh);
        }
        continue;
      }
      float color[3] = {1.0f, 0.95f, 0.88f};
      if (k >= joint)
        obs_optic_color(bench.color ? laser[bench.color] : 0.405f + 0.265f * (float)w / (float)(WAVES - 1), color);
      beam(mesh, points[w][k], points[w][k + 1], BEAM_Y + 0.0011f * (float)(w - WAVES / 2), k < joint ? 0.0075f : 0.0055f, color,
           k < joint ? 12.0f : 9.0f);
    }
}

void obs_bench_update(const float eye[3], float dt, ObsBenchLight light) {
  (void)dt;
  if (!bench.built)
    return;
  if (bench.dirty)
    trace();
  bench.dirty = false;
  const float *c = bench.center;
  if (light && hypotf(eye[0] - c[0], eye[2] - c[2]) < 9.0f) {
    static const float glow[4][3] = {{1.0f, 0.95f, 0.88f}, {1.0f, 0.1f, 0.05f}, {0.15f, 1.0f, 0.2f}, {0.5f, 0.15f, 1.0f}};
    light((float[]){c[0], c[1] + 0.22f, c[2]}, 1.8f, glow[bench.color], 0.5f);
  }
}

void obs_bench_link(ObsMeshLinks *links) {
  for (int i = 0; i < THINGS; ++i)
    (void)obs_mesh_links_add(links, scene, &bench.things[i].mesh);
  for (int w = 0; w < WAVES; ++w)
    for (int k = 0; k < POINTS - 1; ++k)
      (void)obs_mesh_links_add(links, scene, &bench.beams[w][k]);
}
