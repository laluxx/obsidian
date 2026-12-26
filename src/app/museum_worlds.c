/// museum_worlds — places the museum's three dark corridors lead to
#include "museum_worlds.h"
#include "context.h"
#include "gltf_loader.h"
#include "museum_build.h"
#include "museum_field.h"
#include "museum_glow.h"
#include "museum_hall.h"
#include "museum_sound.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_panel.h"
#include "museum_water.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"
#include "water.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// Where things are

#define BATHS_X 700.0f
#define TOWN_X -700.0f
#define EDGE 350.0f /* halfway: whose air one breathes */

#define LONG 6.0f  /* of a corridor, which leads north */
#define HALF 0.8f
#define TALL 2.4f
#define TURN 4.0f  /* metres in, where one passes over */
#define BACK 2.0f  /* the same for the way home */

const ObsDaylight OBS_WORLD_DAY[OBS_WORLD_COUNT] = {
    [OBS_WORLD_BATHS] = {{-0.30f, -0.90f, -0.26f}, {1.0f, 0.97f, 0.90f, 8.5f}, {0.0f, 0.0f, 0.0f},
                         {0.72f, 0.88f, 0.90f}, {1.75f, 1.6f, 0.016f, 0.0018f}, 0.0f, 29.0f, 0.95f},
    [OBS_WORLD_TOWN] = {{-0.62f, -0.40f, -0.42f}, {1.0f, 0.70f, 0.48f, 6.4f}, {0.02f, 0.27f, 0.10f},
                        {0.96f, 0.68f, 0.74f}, {2.0f, 1.3f, 0.010f, 0.0050f}, 0.0f, 21.0f, 0.65f, 1.0f},
    /* Half an hour after sunset, as long as one stays. */
    [OBS_WORLD_GLOW] = {{-0.55f, -0.62f, -0.40f}, {0.45f, 0.55f, 1.0f, 0.0f}, {0.80f, 0.68f, 0.35f},
                        {0.05f, 0.06f, 0.10f}, {1.5f, 0.6f, 0.012f, 0.0020f}, 0.0f, 18.0f, 0.45f},
    /* A long afternoon under somebody else's planet. */
    [OBS_WORLD_FIELD] = {{-0.58f, -0.50f, -0.36f}, {1.0f, 0.83f, 0.62f, 7.0f}, {0.0f, 0.0f, 0.0f},
                         {0.66f, 0.78f, 0.86f}, {1.6f, 1.2f, 0.010f, 0.0034f}, 0.0f, 23.0f, 0.50f, 2.0f}};

const ObsWorldLook OBS_WORLD_LOOK[OBS_WORLD_COUNT] = {
    [OBS_WORLD_MUSEUM] =
        {.post = {.curve = OBS_TONE_AGX, .auto_exposure = true, .saturation = 1.18f,
                  .bloom = 0.055f, .vignette = 0.28f, .grain = 0.005f, .occlusion = 0.85f,
                  .toning = 0.45f, .dark = {0.500f, 0.486f, 0.480f}, .bright = {0.535f, 0.507f, 0.462f}}, /* burnt sugar */
         .sun_width = 1.1f, .ambient = 1.0f, .gravity = 9.81f, .walk = 1.0f, .jump = 1.0f},
    /* As a tape somebody found: sickly tubes, soft whites, a little noise. */
    [OBS_WORLD_BATHS] =
        {.post = {.curve = OBS_TONE_AGX, .auto_exposure = true, .saturation = 1.02f,
                  .bloom = 0.13f, .vignette = 0.46f, .grain = 0.007f, .occlusion = 1.0f,
                  .toning = 0.75f, .dark = {0.40f, 0.55f, 0.54f}, .bright = {0.52f, 0.515f, 0.46f}},
         .sun_width = 2.4f, .ambient = 1.0f, .gravity = 9.81f, .walk = 0.86f, .jump = 0.9f},
    /* A page of a picture book, where one weighs half. */
    [OBS_WORLD_TOWN] =
        {.post = {.curve = OBS_TONE_AGX, .auto_exposure = true, .saturation = 1.42f,
                  .bloom = 0.15f, .vignette = 0.36f, .grain = 0.006f, .occlusion = 0.35f,
                  .paint = 0.9f, .toning = 0.8f, .dark = {0.50f, 0.42f, 0.66f},
                  .bright = {0.55f, 0.50f, 0.46f}},
         .sun_width = 0.5f, .ambient = 1.1f, .gravity = 4.6f, .wind = 0.45f, .walk = 1.12f,
         .jump = 1.7f},
    /* Eyes that have got used to the dark: nothing adapts, colours stay whole. */
    [OBS_WORLD_GLOW] =
        {.post = {.curve = OBS_TONE_AGX, .saturation = 1.45f, .bloom = 0.20f, .vignette = 0.30f,
                  .grain = 0.005f, .occlusion = 0.6f, .toning = 0.35f, .dark = {0.47f, 0.48f, 0.58f},
                  .bright = {0.52f, 0.50f, 0.49f}},
         .sun_width = 3.0f, .ambient = 1.0f, .gravity = 9.81f, .walk = 0.8f, .jump = 1.0f},
    /* Clay in the sun: plain light, full colours, and one falls slowly. */
    [OBS_WORLD_FIELD] =
        {.post = {.curve = OBS_TONE_AGX, .auto_exposure = true, .saturation = 1.32f, .bloom = 0.09f, .vignette = 0.26f,
                  .grain = 0.005f, .occlusion = 0.7f, .toning = 0.5f, .dark = {0.50f, 0.46f, 0.54f}, .bright = {0.55f, 0.51f, 0.45f}},
         .sun_width = 1.4f, .ambient = 1.0f, .gravity = 6.6f, .walk = 1.15f, .jump = 1.6f}};

typedef struct { float museum[3], there[3]; } Door; /* the open end's middle, south */
#define BALLS 3
#define LANTERNS 12
#define ISLAND_N 193u
#define ISLAND_CELL 0.75f
#define ISLAND_HALF (0.5f * ISLAND_CELL * (float)(ISLAND_N - 1))

#define RUNNERS 9 /* pairs of lights along a passage */
typedef struct { size_t lights[RUNNERS]; float glow[RUNNERS], z0; bool home; } Passage;
static struct {
  Passage passages[OBS_WORLD_COUNT][2];
  float running;
  Door doors[OBS_WORLD_COUNT];
  float breeze;
  float black; /* left over from passing through */
  float near_black;
  float *heights, *cover;
  size_t balls[BALLS];
  float tide, drip;
  uint32_t random;
  int tubes[6], deep_lights[4], warm[2]; /* switches */
  struct { size_t mesh; float home[3], at[3], away, spin; int target; } lanterns[LANTERNS];
  int hill_lamp;
  size_t hill_globe;
} worlds = {.random = 77u};

static float random01(void) { return obs_random01(&worlds.random); }
ObsWorld obs_world_at(const float p[3]) {
  if (p[0] < OBS_FIELD_WORLD_X + EDGE)
    return OBS_WORLD_FIELD;
  return p[0] > OBS_GLOW_X - EDGE ? OBS_WORLD_GLOW : p[0] > EDGE ? OBS_WORLD_BATHS : p[0] < -EDGE ? OBS_WORLD_TOWN : OBS_WORLD_MUSEUM;
}

/// Corridors

static const float PITCH[3] = {0.16f, 0.16f, 0.17f};

/* A box given from an origin, in any order of corners. */
static size_t block(const float o[3], float x0, float y0, float z0, float x1, float y1, float z1,
                    const float color[3], float rough, ObsFinish finish, ObsSurface surface) {
  return obs_build_solid(
      (float[]){o[0] + fminf(x0, x1), o[1] + fminf(y0, y1), o[2] + fminf(z0, z1)},
      (float[]){o[0] + fmaxf(x0, x1), o[1] + fmaxf(y0, y1), o[2] + fmaxf(z0, z1)}, color, rough,
      finish, surface);
}

/* Dark inside, so that nobody sees the seam; `home` is the end in the museum,
 * open to the south, and its twin is open to the north. */
static void corridor(const float o[3], bool home, const float color[3], ObsFinish finish) {
  const float skin = 0.05f, out = HALF + 0.22f;
  block(o, -out, -0.8f, home ? -0.40f : 0.0f, out, 0.0f, -LONG, PITCH, 0.9f, OBS_FINISH_CARPET,
        OBS_SURFACE_CARPET);
  for (int side = -1; side <= 1; side += 2) {
    const float s = (float)side;
    block(o, s * HALF, 0, -0.02f, s * (HALF + skin), TALL, -LONG + 0.02f, PITCH, 1.0f, OBS_FINISH_PLAIN,
          OBS_SURFACE_CARPET);
    block(o, s * (HALF + skin), 0, 0, s * out, TALL + 0.25f, -LONG, color, 0.7f, finish,
          OBS_SURFACE_STONE);
  }
  block(o, -HALF, TALL, -0.02f, HALF, TALL + skin, -LONG + 0.02f, PITCH, 1.0f, OBS_FINISH_PLAIN,
        OBS_SURFACE_CARPET);
  block(o, -HALF - skin, TALL + skin, 0, HALF + skin, TALL + 0.25f, -LONG, color, 0.7f, finish,
        OBS_SURFACE_STONE);
  const float end = home ? -LONG : 0.0f, way = home ? -1.0f : 1.0f;
  block(o, -HALF, 0, end, HALF, TALL, end - way * skin, PITCH, 1.0f, OBS_FINISH_PLAIN,
        OBS_SURFACE_CARPET);
  block(o, -out, -0.8f, end, out, TALL + 0.25f, end + way * 0.18f, color, 0.7f, finish,
        OBS_SURFACE_STONE);
}

/* Low lights lead through it. They run ahead of whoever walks, and turn from
 * lamplight into the colour of where one is going. */
static void build_runners(Passage *p, const float o[3], bool home) {
  p->home = home;
  p->z0 = o[2];
  for (int i = 0; i < RUNNERS; ++i) {
    const float z = o[2] - 0.45f - 0.62f * (float)i;
    ObsCrate pair[2];
    for (int k = 0; k < 2; ++k)
      pair[k] = (ObsCrate){{o[0] + (k ? 1.0f : -1.0f) * (HALF - 0.035f), o[1] + 0.16f, z}, {0.07f, 0.035f, 0.40f}, {0.05f, 0.05f, 0.05f}};
    p->lights[i] = obs_build_glow(obs_build_crates("Runners", pair, 2, 0.6f), (float[]){1, 1, 1}, 0.4f);
  }
}

static const float LEADS[OBS_WORLD_COUNT][3] = {{1.0f, 0.52f, 0.16f}, {0.06f, 0.85f, 0.75f}, {1.0f, 0.10f, 0.20f}, {0.20f, 0.14f, 1.0f}, {0.62f, 0.95f, 0.10f}};
static void run_ahead(const float eye[3], float dt, ObsWorldLight light) {
  worlds.running = fmodf(worlds.running + dt, 60.0f);
  for (int w = OBS_WORLD_BATHS; w < OBS_WORLD_COUNT; ++w)
    for (int there = 0; there < 2; ++there) {
      Passage *p = &worlds.passages[w][there];
      const float *o = there ? worlds.doors[w].there : worlds.doors[w].museum;
      if (hypotf(eye[0] - o[0], eye[2] - o[2] + 3.0f) > 26.0f)
        continue;
      const bool in = fabsf(eye[0] - o[0]) < HALF + 0.3f && eye[2] < o[2] + 0.3f && eye[2] > o[2] - LONG - 0.3f;
      float sum = 0.0f, middle = 0.0f, mixed[3] = {0};
      for (int i = 0; i < RUNNERS; ++i) {
        const float z = o[2] - 0.45f - 0.62f * (float)i, deep = p->home ? (float)i / (RUNNERS - 1) : 1.0f - (float)i / (RUNNERS - 1);
        /* A wave goes in every few seconds; under one's feet it is always lit. */
        const float turn = fmodf(worlds.running / 2.6f - 0.75f * deep, 1.0f), wave = expf(-7.0f * (turn < 0.0f ? turn + 1.0f : turn));
        const float near = in ? expf(-0.9f * (z - eye[2]) * (z - eye[2])) : 0.0f;
        const float want = 0.5f + 5.0f * wave + 7.0f * near;
        p->glow[i] = obs_ease(p->glow[i], want, want > p->glow[i] ? 14.0f : 3.0f, dt);
        /* From the museum's end into the world, on either side of the seam. */
        const float over = there ? 1.0f - 0.25f * deep : 0.15f + 0.60f * deep;
        float color[3];
        for (int a = 0; a < 3; ++a) {
          color[a] = LEADS[0][a] + (LEADS[w][a] - LEADS[0][a]) * over;
          mixed[a] += p->glow[i] * color[a];
        }
        obs_build_shine(p->lights[i], color, p->glow[i]);
        sum += p->glow[i];
        middle += p->glow[i] * z;
      }
      if (light && sum > 0.0f && hypotf(eye[0] - o[0], eye[2] - o[2] + 3.0f) < 9.0f)
        light((float[]){o[0], o[1] + 0.45f, middle / sum}, 4.0f, (float[]){mixed[0] / sum, mixed[1] / sum, mixed[2] / sum}, 0.06f * sum);
    }
}

float obs_worlds_outside(float x, float z) {
  float best = 1.0e9f;
  static const float at[4][2] = {{15.6f, 7.0f}, {18.0f, 7.0f}, {20.4f, 7.0f}, {22.8f, 7.0f}};
  for (int i = 0; i < 4; ++i) {
    const float dx = fabsf(x - at[i][0]) - HALF - 0.3f;
    const float dz = fmaxf(z - at[i][1] - 0.6f, at[i][1] - LONG - 0.3f - z);
    best = fminf(best, dx > 0 && dz > 0 ? hypotf(dx, dz) : fmaxf(dx, dz));
  }
  return best;
}

void obs_worlds_door(ObsWorld world, float at[3]) {
  memcpy(at, worlds.doors[world].museum, 3 * sizeof(float));
}

void obs_worlds_opening(ObsWorld world, bool there, float at[3]) {
  const Door *d = &worlds.doors[world];
  memcpy(at, there ? d->there : d->museum, 3 * sizeof(float));
  if (there)
    at[2] -= LONG; /* that one opens to the north */
}

bool obs_worlds_cross(const float feet[3], float shift[3]) {
  for (int w = OBS_WORLD_BATHS; w < OBS_WORLD_COUNT; ++w) {
    const Door *d = &worlds.doors[w];
    for (int there = 0; there < 2; ++there) {
      const float *from = there ? d->there : d->museum, *to = there ? d->museum : d->there;
      const float in = from[2] - feet[2];
      if (fabsf(feet[0] - from[0]) > HALF + 0.1f || fabsf(feet[1] - from[1]) > 1.6f || in < -0.2f ||
          in > LONG + 0.2f)
        continue;
      /* Nearer to the seam it gets dark by itself. */
      worlds.near_black = there ? obs_smooth(BACK + 1.3f, BACK + 0.1f, in)
                                : obs_smooth(TURN - 1.6f, TURN - 0.1f, in);
      if (there ? in > BACK : in < TURN)
        return false;
      for (int a = 0; a < 3; ++a)
        shift[a] = to[a] - from[a];
      worlds.black = 1.0f;
      return true;
    }
  }
  worlds.near_black = 0.0f;
  return false;
}

float obs_worlds_darkness(void) { return fmaxf(fminf(worlds.black, 1.0f), worlds.near_black); }

/// Baths

static const float GLAZE[3] = {0.93f, 0.95f, 0.93f}, AQUA[3] = {0.70f, 0.88f, 0.87f};
#define LEVEL -0.10f

static void bath(float x0, float y0, float z0, float x1, float y1, float z1) {
  block((float[]){BATHS_X, 0, 0}, x0, y0, z0, x1, y1, z1, GLAZE, 0.22f, OBS_FINISH_MOSAIC,
        OBS_SURFACE_STONE);
}
static void basin(float x0, float y0, float z0, float x1, float y1, float z1) {
  block((float[]){BATHS_X, 0, 0}, x0, y0, z0, x1, y1, z1, AQUA, 0.22f, OBS_FINISH_MOSAIC,
        OBS_SURFACE_STONE);
}
static size_t lamp(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3],
                 float strength) {
  const size_t at = obs_build_box(
      (float[]){BATHS_X + (x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2},
      (float[]){fabsf(x1 - x0), fabsf(y1 - y0), fabsf(z1 - z0)}, NULL, color, 0.5f, OBS_FINISH_PLAIN);
  if (at == SIZE_MAX)
    return at;
  Mesh *m = &scene->meshes.items[at];
  glm_vec3_copy((float *)color, m->emissiveFactor);
  m->emissiveStrength = strength;
  return at;
}

static const float TUBE[3] = {1.0f, 0.93f, 0.78f}, DEEP[3] = {0.45f, 0.95f, 1.0f};
static const float SHALLOW_LAMPS[] = {11.0f, 14.4f, 17.8f, 21.2f, 24.6f, 28.0f};
#define SHALLOW_LAMP_COUNT 6

/* The hall of columns: light through three slots, and a pool one can stand in. */
static void build_columns(void) {
  const float roof = 5.0f, w = 9.0f, n = -22.0f, bed = -1.05f;
  /* ring of floor, and the basin's shell */
  bath(-w, -1.4f, 0, w, 0, -3);
  bath(-w, -1.4f, -19, w, 0, n);
  bath(-w, -1.4f, -3, -6.5f, 0, -19);
  bath(6.5f, -1.4f, -3, w, 0, -19);
  basin(-6.5f, -1.4f, -3, 6.5f, bed, -19);
  for (int i = 0; i < 3; ++i) /* steps, all along the south */
    basin(-6.5f, bed, -3.0f - 0.36f * (float)i, 6.5f, -0.26f * (float)(i + 1), -3.36f - 0.36f * (float)i);
  /* walls; a door south, one north, one east */
  bath(-w - 0.4f, -1.4f, 0.0f, -HALF - 0.22f, roof, 0.4f);
  bath(HALF + 0.22f, -1.4f, 0.0f, w + 0.4f, roof, 0.4f);
  bath(-HALF - 0.22f, TALL + 0.25f, 0.0f, HALF + 0.22f, roof, 0.4f);
  bath(-w - 0.4f, -1.4f, 0, -w, roof, -11.0f);
  bath(-w - 0.4f, -1.4f, -12.0f, -w, roof, n - 0.4f);
  bath(-w - 0.4f, 2.15f, -11.0f, -w, roof, -12.0f);
  bath(w, -1.4f, 0, w + 0.4f, roof, -10);
  bath(w, -1.4f, -12.4f, w + 0.4f, roof, n - 0.4f);
  bath(w, 2.5f, -10, w + 0.4f, roof, -12.4f);
  bath(-w, -1.4f, n, -1.6f, roof, n - 0.4f);
  bath(1.6f, -1.4f, n, w, roof, n - 0.4f);
  bath(-1.6f, 3.0f, n, 1.6f, roof, n - 0.4f);
  bath(-1.6f, -1.4f, n, 1.6f, 0.0f, n - 0.4f);
  /* doorways that lead nowhere, but for the middle one */
  for (int i = 0; i < 3; ++i) {
    const float z = -5.5f - 5.5f * (float)i;
    if (i != 1)
      block((float[]){BATHS_X, 0, 0}, -w, 0, z, -w + 0.02f, 2.15f, z - 1.0f, PITCH, 1.0f,
            OBS_FINISH_PLAIN, OBS_SURFACE_STONE);
    bath(-w, 0, z, -w + 0.12f, 2.27f, z + 0.12f);
    bath(-w, 0, z - 1.0f, -w + 0.12f, 2.27f, z - 1.12f);
    bath(-w, 2.15f, z, -w + 0.12f, 2.27f, z - 1.0f);
  }
  /* a roof with three slots, each deep enough to hide the sky */
  static const float slot[3] = {-4.6f, -10.0f, -15.4f};
  float from = 0.4f;
  for (int i = 0; i <= 3; ++i) {
    const float to = i < 3 ? slot[i] : n - 0.4f;
    bath(-w - 0.4f, roof, from, w + 0.4f, roof + 0.5f, to);
    if (i < 3) {
      bath(-w - 0.4f, roof, to, -6.5f, roof + 0.5f, to - 1.3f);
      bath(6.5f, roof, to, w + 0.4f, roof + 0.5f, to - 1.3f);
      from = to - 1.3f;
    }
  }
  for (int x = -1; x <= 1; x += 2)
    for (int i = 0; i < 3; ++i)
      bath(3.4f * (float)x - 0.35f, bed, -7.6f - 4.4f * (float)i, 3.4f * (float)x + 0.35f, roof,
           -8.3f - 4.4f * (float)i);
  (void)obs_museum_water_basin(&(ObsMuseumBasin){
      .min = {BATHS_X - 6.5f, -19.0f}, .max = {BATHS_X + 6.5f, -3.0f}, .level = LEVEL,
      .depth = LEVEL - bed, .ripples = 0.12f, .look = {0.10f, 0.030f, 0.024f}});
}

/* Higher, darker and out of one's depth; a fall at its far end. */
static void build_deep(void) {
  const float s = -22.4f, e = 6.0f, n = -42.0f, roof = 9.0f, bed = -3.6f;
  bath(-e, bed - 0.4f, s, e, 0, -25);
  basin(-e, bed - 0.4f, -25, e, bed, n);
  bath(-e - 0.4f, bed - 0.4f, s, -e, roof, n - 0.4f);
  bath(e, bed - 0.4f, s, e + 0.4f, roof, n - 0.4f);
  bath(-e, bed - 0.4f, n, e, roof, n - 0.4f);
  bath(-e - 0.4f, 5.0f, s + 0.4f, e + 0.4f, roof, s); /* above the lower hall's roof */
  /* a way down along the west side, and out again */
  for (int i = 0; i < 12; ++i)
    basin(-e, bed, -25.0f - 0.36f * (float)i, -e + 1.6f, -0.29f * (float)(i + 1), -25.36f - 0.36f * (float)i);
  /* one square of sky */
  bath(-e - 0.4f, roof, s + 0.4f, e + 0.4f, roof + 0.6f, -31);
  bath(-e - 0.4f, roof, -35, e + 0.4f, roof + 0.6f, n - 0.4f);
  bath(-e - 0.4f, roof, -31, -2, roof + 0.6f, -35);
  bath(2, roof, -31, e + 0.4f, roof + 0.6f, -35);
  /* a darker wall for the water to be seen against, and the lip it comes over */
  static const float slate[3] = {0.20f, 0.42f, 0.44f};
  block((float[]){BATHS_X, 0, 0}, -3.0f, bed, n, 3.0f, 6.0f, n + 0.05f, slate, 0.2f,
        OBS_FINISH_MOSAIC, OBS_SURFACE_STONE);
  bath(-1.9f, 4.4f, n, 1.9f, 4.8f, n + 0.9f);
  bath(-1.9f, 4.8f, n, -1.6f, 5.2f, n + 0.9f);
  bath(1.6f, 4.8f, n, 1.9f, 5.2f, n + 0.9f);
  for (int side = -1; side <= 1; side += 2)
    for (int i = 0; i < 2; ++i) {
      const float x = (float)side * e, z = -30.0f - 7.0f * (float)i;
      worlds.deep_lights[(side > 0) * 2 + i] = obs_light_add(
          OBS_LIGHT_BULB, (float[]){BATHS_X + x, -1.9f, z}, 0.34f,
          lamp(x, -2.1f, z - 0.2f, x - 0.04f * (float)side, -1.7f, z + 0.2f, DEEP, 9.0f));
    }
  (void)obs_museum_water_basin(&(ObsMuseumBasin){
      .min = {BATHS_X - e, n}, .max = {BATHS_X + e, -25.0f}, .level = LEVEL, .depth = LEVEL - bed,
      .ripples = 0.10f, .look = {0.13f, 0.030f, 0.022f}});
  obs_museum_water_fall(0, &(ObsWaterFall){.from = {BATHS_X, 4.86f, n + 0.9f}, .way = {0, 1.3f},
                                           .width = 3.1f, .litres = 70.0f, .floor = LEVEL});
}

/* Ankle-deep and all the same, to a room without a roof. */
static void build_shallows(void) {
  const float bed = -0.28f, roof = 2.6f, w = 9.4f, m = 31.0f, e = 39.0f;
  basin(w - 0.4f, -0.8f, -10, m, bed, -12.4f);
  basin(m, -0.8f, -7.2f, e, bed, -15.2f);
  bath(w, -0.8f, -9.6f, m, roof + 0.4f, -10);
  bath(w, -0.8f, -12.4f, m, roof + 0.4f, -12.8f);
  bath(w, roof, -10, m, roof + 0.4f, -12.4f);
  for (int i = 0; i < 6; ++i) { /* the same door, again and again */
    const float x = 12.7f + 3.4f * (float)i;
    bath(x - 0.15f, bed, -10, x + 0.15f, roof, -10.42f);
    bath(x - 0.15f, bed, -11.98f, x + 0.15f, roof, -12.4f);
    bath(x - 0.15f, 2.15f, -10.42f, x + 0.15f, roof, -11.98f);
  }
  for (int i = 0; i < SHALLOW_LAMP_COUNT; ++i) {
    const float at[3] = {BATHS_X + SHALLOW_LAMPS[i], roof - 0.02f, -11.2f};
    worlds.tubes[i] = obs_light_add(
        OBS_LIGHT_TUBE, at, 0.24f,
        lamp(SHALLOW_LAMPS[i] - 0.6f, roof - 0.04f, -11.0f, SHALLOW_LAMPS[i] + 0.6f, roof + 0.01f,
             -11.4f, TUBE, 7.0f));
    for (int side = -1; side <= 1; side += 2)
      obs_light_reach(worlds.tubes[i], (float[]){at[0] + 0.42f * (float)side, at[1], at[2]}, 0.24f);
  }
  const float high = 11.0f;
  bath(m - 0.4f, -0.8f, -6.8f, m, high, -10);
  bath(m - 0.4f, -0.8f, -12.4f, m, high, -15.6f);
  bath(m - 0.4f, roof, -10, m, high, -12.4f);
  bath(m, -0.8f, -6.8f, e + 0.4f, high, -7.2f);
  bath(m, -0.8f, -15.2f, e + 0.4f, high, -15.6f);
  bath(e, -0.8f, -7.2f, e + 0.4f, high, -15.2f);
  /* an island, just large enough to sit on */
  bath(34.0f, bed, -10.2f, 36.0f, 0.12f, -12.2f);
  bath(34.75f, 0.12f, -10.95f, 35.25f, 0.55f, -11.45f);
  (void)obs_museum_water_basin(&(ObsMuseumBasin){
      .min = {BATHS_X + w - 0.4f, -15.2f}, .max = {BATHS_X + e, -7.2f}, .level = LEVEL,
      .depth = LEVEL - bed, .ripples = 0.10f, .look = {0.10f, 0.030f, 0.024f}});
}

/* Warm stone under a lid full of stars: the only daylight comes in by the hand. */
static void build_hammam(void) {
  static const float clay[3] = {0.62f, 0.36f, 0.28f}, marble[3] = {0.80f, 0.74f, 0.68f};
  const float o[3] = {BATHS_X, 0, 0}, e = -10.6f, w = -20.0f, s = -6.9f, n = -16.1f, tall = 3.1f, t = 0.4f;
#define CLAY(x0, y0, z0, x1, y1, z1) (void)block(o, x0, y0, z0, x1, y1, z1, clay, 0.3f, OBS_FINISH_MOSAIC, OBS_SURFACE_STONE)
#define MARBLE(x0, y0, z0, x1, y1, z1) (void)block(o, x0, y0, z0, x1, y1, z1, marble, 0.22f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE)
  /* the way in, low and long enough to forget the hall */
  CLAY(-9.0f, -0.6f, -10.6f, e, 0.0f, -12.4f);
  CLAY(-9.4f, 0.0f, -10.6f, e, 2.15f, -11.0f);
  CLAY(-9.4f, 0.0f, -12.0f, e, 2.15f, -12.4f);
  CLAY(-9.4f, 2.15f, -10.6f, e, 2.55f, -12.4f);
  CLAY(e, -0.6f, s, w, 0.0f, n);
  CLAY(e, 0.0f, s + t, e + 0.2f, tall, -11.0f);
  CLAY(e, 0.0f, -12.0f, e + 0.2f, tall, n - t);
  CLAY(e, 2.15f, -11.0f, e + 0.2f, tall, -12.0f);
  CLAY(w, -0.6f, s + t, w - t, tall, n - t);
  CLAY(e, -0.6f, s + t, w, tall, s);
  CLAY(e, -0.6f, n, w, tall, n - t);
  /* each course reaches a little further in */
  const float cx = 0.5f * (e + w), cz = 0.5f * (s + n);
  float half = 4.65f;
  for (int i = 0; i < 4; ++i) {
    const float in = half - 0.62f, y = tall + 0.42f * (float)i, up = y + 0.42f, out = half + 0.5f;
    CLAY(cx - out, y, cz + out, cx + out, up, cz + in);
    CLAY(cx - out, y, cz - out, cx + out, up, cz - in);
    CLAY(cx - out, y, cz + in, cx - in, up, cz - in);
    CLAY(cx + out, y, cz + in, cx + in, up, cz - in);
    half = in;
  }
  /* the lid: five by five holes, each as wide as a hand */
  const float y = tall + 0.42f * 4.0f, pitch = 2.0f * half / 5.0f, hole = 0.24f;
  for (int i = 0; i <= 5; ++i) {
    const float from = i ? cz + half - pitch * ((float)i - 0.5f) - 0.5f * hole : cz + half + 0.5f;
    const float to = i < 5 ? cz + half - pitch * ((float)i + 0.5f) + 0.5f * hole : cz - half - 0.5f;
    CLAY(cx - half - 0.5f, y, from, cx + half + 0.5f, y + 0.22f, to);
    if (i == 5)
      break;
    for (int k = 0; k <= 5; ++k) {
      const float a = k ? cx - half + pitch * ((float)k - 0.5f) + 0.5f * hole : cx - half - 0.5f;
      const float b = k < 5 ? cx - half + pitch * ((float)k + 0.5f) - 0.5f * hole : cx + half + 0.5f;
      CLAY(a, y, to, b, y + 0.22f, to - hole);
    }
  }
  /* the stone in the middle, and a bench along three sides */
  MARBLE(cx - 1.7f, 0.0f, cz + 1.7f, cx + 1.7f, 0.42f, cz - 1.7f);
  MARBLE(cx - 1.8f, 0.42f, cz + 1.8f, cx + 1.8f, 0.48f, cz - 1.8f);
  MARBLE(w, 0.0f, s, w + 0.55f, 0.44f, n);
  MARBLE(w + 0.55f, 0.0f, s, e - 0.9f, 0.44f, s - 0.55f);
  MARBLE(w + 0.55f, 0.0f, n + 0.55f, e - 0.9f, 0.44f, n);
  /* light behind the back of it, close to the floor */
  static const float ember[3] = {1.0f, 0.50f, 0.20f};
  for (int i = 0; i < 2; ++i) {
    const float z = i ? cz - 1.72f : cz + 1.72f, way = i ? -1.0f : 1.0f;
    worlds.warm[i] = obs_light_add(OBS_LIGHT_FLAME, (float[]){BATHS_X + cx, 0.36f, z}, 0.3f,
                                   lamp(cx - 1.5f, 0.34f, z, cx + 1.5f, 0.40f, z + 0.035f * way, ember, 6.0f));
  }
#undef CLAY
#undef MARBLE
}

/* Somebody was here, once. */
static void build_balls(void) {
  static const struct { float at[3], radius, color[3]; } balls[BALLS] = {
      {{1.4f, 0.1f, -11.0f}, 0.26f, {0.80f, 0.055f, 0.035f}},
      {{-1.9f, 0.1f, -15.0f}, 0.20f, {0.95f, 0.62f, 0.05f}},
      {{36.8f, 0.1f, -9.0f}, 0.26f, {0.05f, 0.20f, 0.62f}}};
  for (int i = 0; i < BALLS; ++i) {
    const float r = balls[i].radius;
    uv_sphere((vec3){0, 0, 0}, r, 32, 48, (Color){1, 1, 1, 1});
    const size_t at = worlds.balls[i] = scene->meshes.count - 1;
    Mesh *m = &scene->meshes.items[at];
    glm_translate_make(m->local_transform,
                       (vec3){BATHS_X + balls[i].at[0], balls[i].at[1], balls[i].at[2]});
    glm_mat4_copy(m->local_transform, m->model);
    glm_vec3_copy((float *)balls[i].color, m->baseColorFactor);
    m->roughnessFactor = 0.35f;
    m->collider_type = 2;
    m->mass = 0.6f;
    m->friction = 0.5f;
    m->restitution = 0.6f;
    physics_rebuild_mesh(m);
    physics_mesh_set_surface(m, OBS_SURFACE_CARPET);
  }
}

/// Town

#define SCALE 14.0f /* a railing comes to one's waist */
#define BASE 2.7f   /* height of the model's origin over the sea */

/* From the middle of the island. */
static float island(float x, float z) {
  const float r = hypotf(x, z), a = atan2f(z, x);
  const float shore = 46.0f + 6.0f * sinf(3.0f * a + 1.2f) + 3.0f * sinf(5.0f * a + 0.4f);
  const float in = shore - r;
  float h = -7.5f + 7.7f * obs_smooth(-34.0f, 3.0f, in) + 1.8f * obs_smooth(-1.0f, 15.0f, in);
  /* a knoll to look back from */
  h += 6.5f * exp2f(-(powf(x + 27.0f, 2) + powf(z + 21.0f, 2)) / 85.0f);
  const float town = fmaxf(fabsf(x - 0.5f) - 13.0f, fabsf(z - 1.0f) - 17.5f);
  const float free_ = obs_smooth(0.0f, 9.0f, town) * obs_smooth(2.0f, 14.0f, in);
  h += free_ * (0.55f * sinf(x * 0.19f + 0.6f) * cosf(z * 0.16f) + 0.25f * sinf(x * 0.41f + z * 0.33f));
  /* the tallest house stands higher than its neighbours */
  const float px = fmaxf(1.9f - x, x - 11.2f), pz = fmaxf(7.2f - z, z - 16.4f);
  const float by = px > 0 && pz > 0 ? hypotf(px, pz) : fmaxf(px, pz);
  h += 2.45f * obs_smooth(5.5f, 0.0f, by);
  /* and the knoll is flat where the belvedere stands */
  const float seat = fmaxf(fabsf(x + 27.0f), fabsf(z + 21.0f));
  return h + (OBS_TOWN_HILL - 0.12f - h) * obs_smooth(4.6f, 2.6f, seat);
}
static float island_grass(float x, float z) {
  const float h = island(x, z);
  const float slope = hypotf(island(x + 0.4f, z) - island(x - 0.4f, z),
                             island(x, z + 0.4f) - island(x, z - 0.4f)) / 0.8f;
  float cover = obs_smooth(0.95f, 1.75f, h) * (1.0f - obs_smooth(0.9f, 1.8f, slope));
  /* a trodden way from the corridor to the stairs on the west side */
  static const float way[5][2] = {{-15.0f, 29.0f}, {-17.5f, 20.0f}, {-20.0f, 13.0f}, {-15.5f, -1.0f},
                                  {-8.5f, -7.0f}};
  float off = 1.0e9f;
  for (int i = 0; i < 4; ++i) {
    const float ax = way[i][0], az = way[i][1], bx = way[i + 1][0] - ax, bz = way[i + 1][1] - az;
    const float t = fminf(fmaxf(((x - ax) * bx + (z - az) * bz) / (bx * bx + bz * bz), 0), 1);
    off = fminf(off, hypotf(x - ax - t * bx, z - az - t * bz));
  }
  cover *= obs_smooth(0.7f, 1.7f, off + 0.35f * sinf(x * 1.7f + z * 0.9f));
  const float town = fmaxf(fabsf(x - 0.3f) - 9.6f, fabsf(z - 1.0f) - 14.5f);
  const float seat = fmaxf(fabsf(x + 27.0f), fabsf(z + 21.0f)) - 2.7f;
  return cover * obs_smooth(-1.0f, 1.2f, town) * obs_smooth(-0.1f, 0.5f, seat);
}

static bool build_island(void) {
  const uint32_t n = ISLAND_N, count = n * n, index_count = (n - 1) * (n - 1) * 6;
  worlds.heights = malloc(count * sizeof(float));
  worlds.cover = malloc(count * sizeof(float));
  float(*points)[3] = malloc(count * sizeof(*points));
  Vertex *v = calloc(count, sizeof(*v));
  uint32_t *index = malloc(index_count * sizeof(*index));
  bool ok = worlds.heights && worlds.cover && points && v && index;
  Mesh meta = obs_build_mesh_defaults();
  obs_build_dress(&meta, OBS_FINISH_SAND);
  meta.vertexCount = count;
  meta.indexCount = index_count;
  meta.roughnessFactor = 0.95f;
  glm_vec3_fill(meta.aabbMin, FLT_MAX);
  glm_vec3_fill(meta.aabbMax, -FLT_MAX);
  for (uint32_t i = 0; ok && i < count; ++i) {
    const float x = (float)(i % n) * ISLAND_CELL - ISLAND_HALF, z = (float)(i / n) * ISLAND_CELL - ISLAND_HALF;
    const float y = island(x, z), grass = island_grass(x, z);
    worlds.heights[i] = y;
    worlds.cover[i] = grass;
    glm_vec3_copy((vec3){TOWN_X + x, y, z}, points[i]);
    glm_vec3_copy(points[i], v[i].pos);
    vec3 normal = {island(x - 0.3f, z) - island(x + 0.3f, z), 0.6f, island(x, z - 0.3f) - island(x, z + 0.3f)};
    glm_vec3_normalize(normal);
    glm_vec3_copy(normal, v[i].normal);
    glm_vec4_copy((vec4){1, 0, 0, 1}, v[i].tangent);
    /* Shell sand, wet where the waves reach; rosy earth under the grass. */
    const vec3 sand = {0.72f, 0.52f, 0.46f}, earth = {0.20f, 0.085f, 0.095f};
    const float wet = 0.55f + 0.45f * obs_smooth(0.12f, 0.55f, y);
    for (int a = 0; a < 3; ++a)
      v[i].color[a] = (sand[a] + (earth[a] - sand[a]) * grass) * (y < 0.6f ? wet : 1.0f);
    v[i].color[3] = 1.0f;
    v[i].texCoord[0] = x / 2.0f;
    v[i].texCoord[1] = z / 2.0f;
    glm_vec3_minv(meta.aabbMin, points[i], meta.aabbMin);
    glm_vec3_maxv(meta.aabbMax, points[i], meta.aabbMax);
  }
  for (uint32_t z = 0, i = 0; ok && z + 1 < n; ++z)
    for (uint32_t x = 0; x + 1 < n; ++x, i += 6) {
      const uint32_t a = z * n + x, b = a + 1, c = a + n;
      memcpy(index + i, (uint32_t[]){a, c, b, b, c, c + 1}, 6 * sizeof(uint32_t));
    }
  ok = ok && obs_renderer_restore_static_mesh(scene, "Island", &meta, v, index) &&
       physics_static_mesh_create((const float(*)[3])points, count, index, index_count,
                                  OBS_SURFACE_GRASS) &&
       obs_water_set_bed(&context, worlds.heights, n, n,
                         (float[]){TOWN_X - ISLAND_HALF, -ISLAND_HALF}, ISLAND_CELL);
  free(points);
  free(v);
  free(index);
  return ok;
}

/* What is drawn is also what one walks on, triangle by triangle. */
static bool walk_on(const Mesh *m, ObsSurface surface) {
  if (m->megaBaseVertex == UINT32_MAX || m->megaBaseIndex == UINT32_MAX || !m->indexCount)
    return false;
  Vertex *v = malloc((size_t)m->vertexCount * sizeof(*v));
  uint32_t *index = malloc((size_t)m->indexCount * sizeof(*index));
  float(*p)[3] = malloc((size_t)m->vertexCount * sizeof(*p));
  bool ok = v && index && p &&
            megaBufferReadbackRange(&context, context.megaVertexBuffer,
                                    (VkDeviceSize)m->megaBaseVertex * sizeof(*v),
                                    (VkDeviceSize)m->vertexCount * sizeof(*v), v) &&
            megaBufferReadbackRange(&context, context.megaIndexBuffer,
                                    (VkDeviceSize)m->megaBaseIndex * sizeof(*index),
                                    (VkDeviceSize)m->indexCount * sizeof(*index), index);
  for (uint32_t i = 0; ok && i < m->vertexCount; ++i)
    glm_mat4_mulv3((vec4 *)m->model, v[i].pos, 1.0f, p[i]);
  ok = ok && physics_static_mesh_create((const float(*)[3])p, m->vertexCount, index,
                                        m->indexCount - m->indexCount % 3, surface);
  free(v);
  free(index);
  free(p);
  return ok;
}

static void build_houses(void) {
  const char *path = "./assets/gltf/fantasy_town.glb";
  const size_t before = scene->gltf_instance_count;
  if (!load_gltf(path, scene) || scene->gltf_instance_count == before) {
    fprintf(stderr, "[Museum] the town is missing: %s\n", path);
    return;
  }
  GLTFInstance *town = &scene->gltf_instances[before];
  glm_translate_make(town->instance_transform, (vec3){TOWN_X, BASE, 0.0f});
  glm_scale_uni(town->instance_transform, SCALE);
  animate_scene(scene, 0.0f);
  size_t solid = 0;
  for (size_t i = 0; i < town->mesh_count; ++i) {
    const Mesh *m = &scene->meshes.items[town->mesh_start_index + i];
    /* Outlines are the same shapes blown up a little and turned inside out:
     * nothing but dark ink, and nothing to bump into. */
    const bool line = m->textureIndex < 0 && m->baseColorFactor[1] < 0.02f;
    if (!line)
      solid += walk_on(m, OBS_SURFACE_STONE);
  }
  printf("[Museum] town: %zu parts, %zu to walk on\n", town->mesh_count, solid);
  /* The front terrace had lost its way up. */
  static const float stone[3] = {0.86f, 0.66f, 0.64f};
  const float o[3] = {TOWN_X, 0, 0}, top = BASE + SCALE * 0.231f;
  for (int i = 0; i < 15; ++i)
    block(o, -12.0f - 0.44f * (float)i, 1.0f, 11.6f, -12.44f - 0.44f * (float)i,
          top - 0.27f * (float)i, 14.0f, stone, 0.85f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  /* The great stairs were drawn for longer legs: an unseen step between any two. */
  for (int i = 0; i < 11; ++i) {
    const float edge = -9.55f + 0.375f * (float)i, high = 5.92f + 0.382f * (float)i + 0.19f;
    (void)physics_static_box_create((float[]){TOWN_X + edge - 0.08f, high - 0.2f, 10.9f},
                                    (float[]){0.10f, 0.2f, 1.3f}, NULL, OBS_SURFACE_STONE);
  }
  /* For light and echo the houses are boxes, a little slimmer than drawn. */
  static const float house[][6] = {
      {-0.86f, -0.19f, 0.66f, -0.30f, 0.22f, 1.04f},  {0.15f, 0.11f, 0.52f, 0.76f, 1.50f, 1.13f},
      {0.42f, -0.05f, -0.18f, 0.61f, 0.98f, 0.45f},   {0.35f, 0.05f, -0.55f, 0.65f, 1.70f, -0.25f},
      {-0.55f, -0.05f, -0.87f, 0.12f, 1.05f, -0.67f}, {-0.55f, -0.14f, -0.34f, 0.04f, 1.00f, 0.10f},
      {-0.12f, -0.06f, -1.05f, 0.44f, 0.16f, 0.46f}};
  for (size_t i = 0; i < sizeof(house) / sizeof(house[0]); ++i) {
    float low[3], high[3];
    for (int a = 0; a < 3; ++a) {
      const float o = a == 0 ? TOWN_X : a == 1 ? BASE : 0.0f;
      low[a] = o + SCALE * house[i][a];
      high[a] = o + SCALE * house[i][3 + a];
    }
    obs_build_occluder(low, high, (float[]){0.72f, 0.55f, 0.52f}, OBS_SURFACE_STONE);
  }
}

/* Four thin posts and a roof on the knoll, and lanterns nobody has lit yet. */
static void build_belvedere(void) {
  static const float stone[3] = {0.86f, 0.66f, 0.64f}, wood[3] = {0.52f, 0.20f, 0.20f};
  const float o[3] = {TOWN_X - 27.0f, OBS_TOWN_HILL, -21.0f}, h = 2.35f;
  block(o, -h, -1.4f, -h, h, 0.0f, h, stone, 0.7f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  for (int i = 0; i < 4; ++i) {
    const float x = i & 1 ? h - 0.28f : 0.18f - h, z = i & 2 ? h - 0.28f : 0.18f - h;
    block(o, x, 0.0f, z, x + 0.10f, 2.75f, z + 0.10f, wood, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  }
  block(o, -h - 0.35f, 2.75f, -h - 0.35f, h + 0.35f, 2.87f, h + 0.35f, wood, 0.5f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int i = 0; i < 9; ++i) {
    const float x = -h + 0.1f + 0.55f * (float)i;
    (void)obs_build_box((float[]){o[0] + x, o[1] + 2.70f, o[2]}, (float[]){0.06f, 0.10f, 2 * h + 0.5f}, NULL, wood, 0.5f, OBS_FINISH_WOOD);
  }
  /* The bench turns its back on the way up. */
  block(o, -h + 0.45f, 0.0f, -h + 0.32f, h - 0.45f, 0.42f, -h + 0.80f, stone, 0.6f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  static const float warm[3] = {1.0f, 0.60f, 0.28f}, paper[3] = {0.95f, 0.86f, 0.72f};
  worlds.hill_globe = obs_build_glow(obs_build_ball((float[]){o[0], o[1] + 2.36f, o[2]}, 0.13f, paper, 0.7f), warm, 6.0f);
  (void)obs_build_box((float[]){o[0], o[1] + 2.58f, o[2]}, (float[]){0.008f, 0.22f, 0.008f}, NULL, wood, 0.6f, OBS_FINISH_PLAIN);
  static const float bag[][2] = {{0.085f, 0.0f}, {0.120f, 0.07f}, {0.140f, 0.18f}, {0.125f, 0.29f}, {0.070f, 0.345f}, {0.0f, 0.355f},
                                 {0.0f, 0.352f}, {0.068f, 0.342f}, {0.122f, 0.288f}, {0.137f, 0.18f}, {0.117f, 0.07f}, {0.082f, 0.0f}};
  for (int i = 0; i < LANTERNS; ++i) { /* along the edge that looks at the town */
    const bool east = i % 2;
    const float along = -1.65f + 0.64f * (float)(i / 2);
    float *home = worlds.lanterns[i].home;
    home[0] = o[0] + (east ? h - 0.28f : along);
    home[1] = o[1] + 0.005f;
    home[2] = o[2] + (east ? along : h - 0.28f);
    memcpy(worlds.lanterns[i].at, home, 3 * sizeof(float));
    worlds.lanterns[i].spin = 6.28f * random01();
    const size_t at = worlds.lanterns[i].mesh = obs_build_glow(obs_build_lathe(bag, 12, 20), warm, 0.5f);
    if (at == SIZE_MAX)
      continue;
    glm_vec3_copy((float *)paper, scene->meshes.items[at].baseColorFactor);
    scene->meshes.items[at].roughnessFactor = 0.95f;
    mat4 m;
    glm_translate_make(m, home);
    obs_build_move(at, m);
  }
}

static void press_lantern(int i) {
  if (worlds.lanterns[i].away > 0.0f)
    return;
  worlds.lanterns[i].away = 0.001f;
  static const float notes[5] = {392.0f, 440.0f, 523.3f, 587.3f, 698.5f};
  obs_museum_sound_swell(notes[i % 5] * (i < 5 ? 1.0f : 0.5f));
}
int obs_worlds_lanterns_up(void) {
  int n = 0;
  for (int i = 0; i < LANTERNS; ++i)
    n += worlds.lanterns[i].away > 0.0f;
  return n;
}

void obs_worlds_panels(void) {
  worlds.hill_lamp = obs_light_add(OBS_LIGHT_FLAME, (float[]){TOWN_X - 27.0f, OBS_TOWN_HILL + 2.36f, -21.0f}, 0.24f, worlds.hill_globe);
  for (int i = 0; i < LANTERNS; ++i) {
    const float *home = worlds.lanterns[i].home;
    worlds.lanterns[i].target = obs_panel_count();
    (void)obs_panel_add_target((float[]){home[0], home[1] + 0.18f, home[2]}, 0.19f,
                               &(ObsPanelButton){"Let it go", press_lantern, NULL, i});
  }
}

/* A flame of that size carries little more than the paper: it takes a moment,
 * then the wind has it. After two minutes somebody has made a new one. */
static void fly_lanterns(float dt, ObsWorldLight light) {
  static const float warm[3] = {1.0f, 0.56f, 0.22f};
  worlds.breeze += dt;
  for (int i = 0; i < LANTERNS; ++i) {
    float *at = worlds.lanterns[i].at, *away = &worlds.lanterns[i].away;
    if (*away <= 0.0f)
      continue;
    *away += dt;
    const float t = *away, up = 0.85f * obs_smooth(1.2f, 6.0f, t), high = at[1] - OBS_TOWN_HILL;
    const float gust = 0.6f + 0.4f * sinf(0.31f * worlds.breeze + 0.9f * (float)i);
    /* Under the roof there is no wind; it slips out over the edge first. */
    const float out = obs_smooth(0.05f, 0.5f, high) * (high < 3.2f ? 0.55f : 1.0f);
    at[0] += dt * out * (0.75f * gust + 0.25f * sinf(0.7f * t + (float)i));
    at[2] += dt * out * (0.55f + 0.25f * cosf(0.6f * t + 2.0f * (float)i));
    at[1] += dt * up * (high > 60.0f ? 0.3f : 1.0f);
    if (t > 120.0f) {
      *away = 0.0f;
      memcpy(at, worlds.lanterns[i].home, 3 * sizeof(float));
    }
    mat4 m;
    glm_translate_make(m, at);
    glm_rotate_y(m, worlds.lanterns[i].spin + 0.2f * t, m);
    glm_rotate_x(m, 0.07f * sinf(1.1f * t + (float)i) * out, m);
    obs_build_move(worlds.lanterns[i].mesh, m);
    const float fade = obs_smooth(118.0f, 104.0f, t), flicker = 1.0f + 0.12f * sinf(17.0f * t + (float)i) * sinf(7.3f * t);
    obs_build_shine(worlds.lanterns[i].mesh, warm, t > 120.0f || *away == 0.0f ? 0.5f : 0.5f + 9.0f * obs_smooth(0.0f, 1.2f, t) * fade * flicker);
    obs_panel_move(worlds.lanterns[i].target, *away > 0.0f ? (float[]){0, -100, 0} : (float[]){at[0], at[1] + 0.18f, at[2]});
    if (light && high < 9.0f && *away > 0.0f)
      light((float[]){at[0], at[1] + 0.2f, at[2]}, 4.0f, warm, 2.4f * obs_smooth(0.0f, 1.2f, t));
  }
  if (light)
    light((float[]){TOWN_X - 27.0f, OBS_TOWN_HILL + 2.2f, -21.0f}, 6.0f, warm, 5.0f * obs_light_level(worlds.hill_lamp));
}

void obs_worlds_link(ObsMeshLinks *links) {
  for (int w = OBS_WORLD_BATHS; w < OBS_WORLD_COUNT; ++w)
    for (int there = 0; there < 2; ++there)
      for (int i = 0; i < RUNNERS; ++i)
        (void)obs_mesh_links_add(links, scene, &worlds.passages[w][there].lights[i]);
  for (int i = 0; i < LANTERNS && worlds.heights; ++i)
    (void)obs_mesh_links_add(links, scene, &worlds.lanterns[i].mesh);
}

bool obs_worlds_grass(ObsGrassField *field) {
  if (!worlds.heights)
    return false;
  *field = (ObsGrassField){.origin = {TOWN_X - ISLAND_HALF, -ISLAND_HALF}, .cell = ISLAND_CELL,
                           .nx = ISLAND_N, .nz = ISLAND_N, .heights = worlds.heights,
                           .cover = worlds.cover, .blade_height = 0.62f, .blade_width = 0.012f,
                           .foot = {0.040f, 0.014f, 0.040f}, .middle = {0.40f, 0.105f, 0.170f},
                           .tip = {0.95f, 0.47f, 0.40f}};
  return true;
}

/// Building

void obs_worlds_build(float floor) {
  worlds.doors[OBS_WORLD_BATHS] = (Door){{15.6f, floor, 7.0f}, {BATHS_X, 0.0f, LONG}};
  worlds.doors[OBS_WORLD_TOWN] =
      (Door){{20.4f, floor, 7.0f}, {TOWN_X - 15.0f, island(-15.0f, 32.0f) + 0.12f, 36.0f}};
  worlds.doors[OBS_WORLD_GLOW] = (Door){{18.0f, floor, 7.0f}, {OBS_GLOW_X, 0.0f, LONG}};
  obs_field_world_build();
  worlds.doors[OBS_WORLD_FIELD] = (Door){{22.8f, floor, 7.0f}, {OBS_FIELD_WORLD_X, obs_field_world_door(), LONG}};
  static const float clay[3] = {0.66f, 0.62f, 0.56f};
  static const float shell[3] = {0.80f, 0.52f, 0.52f}, coal[3] = {0.10f, 0.10f, 0.12f};
  corridor(worlds.doors[OBS_WORLD_BATHS].museum, true, GLAZE, OBS_FINISH_MOSAIC);
  corridor(worlds.doors[OBS_WORLD_BATHS].there, false, GLAZE, OBS_FINISH_MOSAIC);
  corridor(worlds.doors[OBS_WORLD_TOWN].museum, true, shell, OBS_FINISH_PLASTER);
  corridor(worlds.doors[OBS_WORLD_TOWN].there, false, shell, OBS_FINISH_PLASTER);
  corridor(worlds.doors[OBS_WORLD_GLOW].museum, true, coal, OBS_FINISH_PLASTER);
  corridor(worlds.doors[OBS_WORLD_GLOW].there, false, coal, OBS_FINISH_PLASTER);
  corridor(worlds.doors[OBS_WORLD_FIELD].museum, true, clay, OBS_FINISH_PLASTER);
  corridor(worlds.doors[OBS_WORLD_FIELD].there, false, clay, OBS_FINISH_PLASTER);
  for (int w = OBS_WORLD_BATHS; w < OBS_WORLD_COUNT; ++w) {
    build_runners(&worlds.passages[w][0], worlds.doors[w].museum, true);
    build_runners(&worlds.passages[w][1], worlds.doors[w].there, false);
  }
  obs_glow_build();
  build_columns();
  build_deep();
  build_shallows();
  build_hammam();
  build_balls();
  if (build_island()) {
    build_houses();
    build_belvedere();
  }
}

void obs_worlds_clear(void) {
  obs_glow_clear();
  obs_field_world_clear();
  free(worlds.heights);
  free(worlds.cover);
  memset(&worlds, 0, sizeof(worlds));
  worlds.random = 77u;
}

void obs_worlds_light_grid(ObsWorld world, float origin[3], float *cell, unsigned size[3]) {
  if (world == OBS_WORLD_BATHS) {
    memcpy(origin, (float[]){BATHS_X - 21.0f, -4.2f, -43.0f}, 3 * sizeof(float));
    *cell = 0.5f;
    memcpy(size, (unsigned[]){123, 34, 100}, 3 * sizeof(unsigned));
  } else if (world == OBS_WORLD_GLOW) {
    memcpy(origin, (float[]){OBS_GLOW_X - 27.0f, -0.9f, -53.0f}, 3 * sizeof(float));
    *cell = 0.5f;
    memcpy(size, (unsigned[]){102, 16, 109}, 3 * sizeof(unsigned));
  } else if (world == OBS_WORLD_FIELD) { /* only the corridor; the rest is lit by its own distances */
    memcpy(origin, (float[]){OBS_FIELD_WORLD_X - 3.0f, obs_field_world_door() - 1.0f, -2.0f}, 3 * sizeof(float));
    *cell = 0.5f;
    memcpy(size, (unsigned[]){13, 11, 20}, 3 * sizeof(unsigned));
  } else {
    memcpy(origin, (float[]){TOWN_X - 31.0f, 0.5f, -25.0f}, 3 * sizeof(float));
    *cell = 0.75f;
    memcpy(size, (unsigned[]){67, 40, 61}, 3 * sizeof(unsigned));
  }
}

/// Time

static void baths_now(float dt, ObsWorldLight light) {
  for (int i = 0; i < SHALLOW_LAMP_COUNT; ++i) {
    /* One of them has been about to fail for years. */
    const float now = i == 3 && random01() < 0.10f ? 0.35f : 1.0f;
    light((float[]){BATHS_X + SHALLOW_LAMPS[i], 2.35f, -11.2f}, 5.0f, TUBE, 5.0f * now * obs_light_level(worlds.tubes[i]));
  }
  for (int side = -1; side <= 1; side += 2)
    for (int i = 0; i < 2; ++i)
      light((float[]){BATHS_X + 5.6f * (float)side, -1.9f, -30.0f - 7.0f * (float)i}, 9.0f, DEEP,
            26.0f * obs_light_level(worlds.deep_lights[(side > 0) * 2 + i]));
  for (int i = 0; i < 2; ++i)
    light((float[]){BATHS_X - 15.3f, 0.45f, i ? -13.6f : -9.4f}, 7.5f, (float[]){1.0f, 0.50f, 0.20f}, 7.0f * obs_light_level(worlds.warm[i]));
  /* Drops gather under the roof. */
  worlds.drip -= dt;
  if (worlds.drip <= 0) {
    worlds.drip = 0.7f + 3.2f * random01();
    const bool deep = random01() < 0.4f;
    const float at[3] = {BATHS_X + (random01() - 0.5f) * (deep ? 10.0f : 12.0f), LEVEL,
                         deep ? -27.0f - 12.0f * random01() : -4.5f - 14.0f * random01()};
    obs_museum_water_drop(at, deep ? 12.0f : 9.5f);
  }
}

static void town_now(const float eye[3], float dt, ObsWorldLight light) {
  fly_lanterns(dt, light);
  /* Waves come in sets, and are heard from the nearest shore. */
  worlds.tide += dt;
  const float beat = 0.5f + 0.5f * sinf(worlds.tide * 0.75f + 1.3f * sinf(worlds.tide * 0.13f));
  const float x = eye[0] - TOWN_X, z = eye[2], r = fmaxf(hypotf(x, z), 0.5f);
  const ObsFlow surf = obs_flow_surf(0.8f, beat * beat);
  obs_museum_sound_flow(OBS_FLOW_SHORE, &surf, (float[]){TOWN_X + x / r * 47.0f, 0.3f, z / r * 47.0f}, 0.75f);
}

void obs_worlds_update(ObsWorld here, const float eye[3], float dt, ObsWorldLight light) {
  worlds.black = fmaxf(worlds.black - dt / 0.7f, 0.0f);
  run_ahead(eye, dt, light);
  if (here == OBS_WORLD_BATHS)
    baths_now(dt, light);
  if (here == OBS_WORLD_TOWN)
    town_now(eye, dt, light);
  else
    obs_museum_sound_flow(OBS_FLOW_SHORE, NULL, eye, 0.75f);
}
