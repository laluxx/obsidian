/// museum_nave — the great hall at the end of the line: height, slow light, and things that swing
#include "museum_nave.h"
#include "heat.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_lights.h"
#include "museum_panel.h"
#include "museum_sound.h"
#include "museum_water.h"
#include "physics.h"
#include "plate.h"
#include "renderer.h"
#include "scene.h"
#include "spray.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/// Where things are

/* One leaves the last rooms through a passage in which one could touch the
 * ceiling, and it opens into fourteen metres of height. East the wall comes
 * apart in slits: coloured glass first, then alabaster. A pool lies along the
 * middle, a bridge crosses it, and where an altar would be stands a piece of
 * obsidian with the light behind it. */
#define AXIS 6.4f
#define W -1.6f
#define E 14.4f
#define S -50.0f
#define N -80.0f
#define TALL 14.0f
#define THICK 0.6f
#define DOWN -5.0f /* the ground falls away under it */

#define POOL_W 3.9f
#define POOL_E 8.9f
#define POOL_S -58.4f
#define POOL_N -77.6f
#define POOL_DEEP 0.36f
#define BAY 3.0f
#define SLIT 1.1f
#define TINTED 6 /* bays with coloured glass; the other four are stone */
#define ROWS 3

#define DECK 4.6f /* of the bridge */
#define BRIDGE_S -60.6f
#define BRIDGE_N -62.4f
#define WALK 2.0f /* how wide the balconies are */
#define STEPS 26

#define LONG_Z -52.6f /* the nearest of the balls */
#define BALLS OBS_NAVE_BALLS
#define BEAM_X 1.75f
#define BEAM_Y 3.95f
#define APART 0.42f

#define TUBES OBS_NAVE_TUBES
#define TUBE_X 12.7f
#define TUBE_Y 4.7f

#define PLATE_AT_X 11.4f
#define PLATE_AT_Z -54.6f
#define PLATE_Y 0.96f
#define PLATE_SIDE 1.1f
#define GRAINS 2200

#define RODS 4
#define CELLS OBS_HEAT_CELLS
#define ROD_X -0.72f
#define ROD_S -67.2f
#define ROD_LONG 1.8f
#define HASTE 60.0f /* a minute passes in a second */
#define AIR 293.0f

static const float CONCRETE[3] = {0.70f, 0.675f, 0.635f}, DARK[3] = {0.20f, 0.195f, 0.19f}, FLOOR[3] = {0.47f, 0.455f, 0.435f};
static const float BRONZE[3] = {0.84f, 0.66f, 0.46f}, IRON[3] = {0.07f, 0.068f, 0.066f}, STEEL[3] = {0.80f, 0.80f, 0.79f};
static const float OBSIDIAN[3] = {0.19f, 0.185f, 0.195f}, ALABASTER[3] = {0.96f, 0.90f, 0.80f}, WARM[3] = {1.0f, 0.68f, 0.36f};
/* From amber through rose to a deep blue, as one walks. */
static const float HUES[TINTED] = {0.095f, 0.065f, 0.030f, 0.965f, 0.640f, 0.560f};
#define LAMPS 4
static const float LAMP_AT[LAMPS][3] = {{2.6f, 5.2f, -57.0f}, {10.2f, 5.2f, -57.0f}, {2.6f, 5.2f, -71.0f}, {10.2f, 5.2f, -71.0f}};

static void swing(float pull, float dt);
static void sway_tubes(float dt);

static struct {
  bool built;
  float clock, drip;
  uint32_t random;

  size_t panes[TINTED * ROWS];
  float hue, depth, hue_now, depth_now;
  bool wander;

  size_t balls[BALLS], wires[BALLS];
  float angle[BALLS], speed[BALLS], reach[BALLS];
  bool swings, sings;
  int met; /* the hall has been entered */

  size_t tubes[TUBES];
  float lean[TUBES], leaning[TUBES], rest[TUBES], tube_long[TUBES];
  int rung;

  size_t sand, plate;
  ObsPlateMode modes[OBS_PLATE_MODES];
  int mode_count, figure;
  float weights[OBS_PLATE_MODES], hz, bow, brushed; /* seconds of brushing left */
  bool bowed;

  ObsHeatRod rods[RODS];
  size_t cells[RODS][CELLS], burner;
  float fire, dips; /* seconds of water left */

  size_t lamps[LAMPS];
  int switches[LAMPS];
} nave;

/// Building

static size_t part(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                   ObsFinish finish, ObsSurface surface) {
  return obs_build_solid((float[]){x0, y0, z0}, (float[]){x1, y1, z1}, color, rough, finish, surface);
}
static void wall(float x0, float y0, float z0, float x1, float y1, float z1) {
  (void)part(x0, y0, z0, x1, y1, z1, CONCRETE, 0.85f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
}
static size_t trim(float x0, float y0, float z0, float x1, float y1, float z1, const float color[3], float rough,
                   ObsFinish finish) { /* seen, not touched */
  return obs_build_box((float[]){0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1)}, (float[]){x1 - x0, y1 - y0, z1 - z0}, NULL,
                       color, rough, finish);
}
static size_t metal(size_t mesh, float combed) {
  if (mesh < scene->meshes.count)
    scene->meshes.items[mesh].metallicFactor = 1.0f;
  return obs_build_layers(mesh, 0.0f, combed, 0.0f);
}

static void build_passage(void) {
  const float w = OBS_NAVE_DOOR_W, e = OBS_NAVE_DOOR_E, tall = OBS_NAVE_DOOR_TALL;
  (void)obs_build_layers(part(w - THICK, DOWN, S - THICK, e + THICK, 0.0f, OBS_NAVE_SOUTH, DARK, 0.22f, OBS_FINISH_TERRAZZO, OBS_SURFACE_STONE), 0.5f, 0, 0);
  (void)part(w - THICK, 0, S, w, tall + 0.5f, OBS_NAVE_SOUTH, DARK, 0.8f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
  (void)part(e, 0, S, e + THICK, tall + 0.5f, OBS_NAVE_SOUTH, DARK, 0.8f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
  (void)part(w, tall, S, e, tall + 0.5f, OBS_NAVE_SOUTH, DARK, 0.8f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
  /* A thread of light at the foot of both walls, and nothing else. */
  for (int side = 0; side < 2; ++side) {
    const float x = side ? e - 0.02f : w;
    (void)obs_build_glow(trim(x, 0.03f, S + 0.1f, x + 0.02f, 0.055f, OBS_NAVE_SOUTH - 0.1f, WARM, 0.6f, OBS_FINISH_PLAIN), WARM, 5.0f);
  }
}

static size_t pane(float x, float y0, float y1, float z, float wide) {
  const size_t at = obs_build_box((float[]){x, 0.5f * (y0 + y1), z}, (float[]){0.024f, y1 - y0 - 0.03f, wide}, NULL, (float[]){1, 1, 1},
                                  0.06f, OBS_FINISH_PLAIN);
  if (at < scene->meshes.count) {
    scene->meshes.items[at].transmissionFactor = 0.96f;
    scene->meshes.items[at].thicknessFactor = 0.008f;
  }
  return at;
}

static void build_shell(void) {
  /* The floor, around the pool. */
#define PAVE(x0, z0, x1, z1) (void)obs_build_layers(part(x0, DOWN, z0, x1, 0.0f, z1, FLOOR, 0.20f, OBS_FINISH_TERRAZZO, OBS_SURFACE_STONE), 0.35f, 0, 0)
  PAVE(W, POOL_S, OBS_NAVE_DOOR_W - THICK, S);
  PAVE(OBS_NAVE_DOOR_E + THICK, POOL_S, E, S);
  PAVE(OBS_NAVE_DOOR_W - THICK, POOL_S, OBS_NAVE_DOOR_E + THICK, S - THICK);
  PAVE(W, N, POOL_W, POOL_S);
  PAVE(POOL_E, N, E, POOL_S);
  PAVE(POOL_W, N, POOL_E, POOL_N);
#undef PAVE
  (void)obs_build_layers(part(POOL_W, DOWN, POOL_N, POOL_E, -POOL_DEEP - 0.05f, POOL_S, OBSIDIAN, 0.25f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE), 0.6f, 0, 0);

  /* South, over the passage; west, whole, for the light to arrive on. */
  wall(W - THICK, DOWN, S, OBS_NAVE_DOOR_W - THICK, TALL, S + THICK);
  wall(OBS_NAVE_DOOR_E + THICK, DOWN, S, E + THICK, TALL, S + THICK);
  wall(OBS_NAVE_DOOR_W - THICK, OBS_NAVE_DOOR_TALL + 0.5f, S, OBS_NAVE_DOOR_E + THICK, TALL, S + THICK);
  wall(W - THICK, DOWN, N - THICK, W, TALL, S);
  /* North: closed at the foot, and open behind the stone. */
  wall(W, DOWN, N - THICK, POOL_W, TALL, N);
  wall(POOL_E, DOWN, N - THICK, E, TALL, N);
  wall(POOL_W, DOWN, N - THICK, POOL_E, 1.1f, N);
  wall(POOL_W, 12.4f, N - THICK, POOL_E, TALL, N);
  /* East: piers, and between them the slits. */
  for (int i = 0; i < 10; ++i) {
    const float z1 = S - BAY * (float)i, slit1 = z1 - 0.5f * (BAY - SLIT), slit0 = slit1 - SLIT, z0 = z1 - BAY;
    wall(E, DOWN, slit1, E + THICK, TALL, z1);
    wall(E, DOWN, z0, E + THICK, TALL, slit0);
    wall(E, DOWN, slit0, E + THICK, 0.5f, slit1);
    wall(E, 12.6f, slit0, E + THICK, TALL, slit1);
    const float z = 0.5f * (slit0 + slit1);
    if (i < TINTED) { /* three panes, never cut at the same height */
      const float low = 0.5f, high = 12.6f;
      const float cut = low + (0.24f + 0.10f * (float)((i * 2) % 3)) * (high - low), up = low + (0.60f + 0.09f * (float)(i % 3)) * (high - low);
      const float ends[ROWS + 1] = {low, cut, up, high};
      for (int r = 0; r < ROWS; ++r) {
        nave.panes[i * ROWS + r] = pane(E + 0.36f, ends[r], ends[r + 1], z, SLIT);
        if (r)
          (void)trim(E + 0.32f, ends[r] - 0.02f, slit0, E + 0.40f, ends[r] + 0.02f, slit1, IRON, 0.5f, OBS_FINISH_PLAIN);
      }
      physics_static_box_create((float[]){E + 0.36f, 0.5f * (low + high), z}, (float[]){0.03f, 0.5f * (high - low), 0.5f * SLIT}, NULL, OBS_SURFACE_GLASS);
    } else {
      for (int k = 0; k < 5; ++k)
        (void)obs_build_layers(part(E + 0.10f, 0.5f + 2.42f * (float)k + 0.012f, slit0, E + 0.16f, 0.5f + 2.42f * (float)(k + 1) - 0.012f, slit1, ALABASTER, 0.30f,
                                    OBS_FINISH_MARBLE, OBS_SURFACE_STONE), 0.25f, 0.0f, 0.95f);
    }
  }
  /* The roof parts along the east of the pool: at noon a blade of sun lies on
   * the floor, and goes from one side to the other. */
  wall(W - THICK, TALL, N - THICK, 8.2f, TALL + 0.6f, S + THICK);
  wall(9.1f, TALL, N - THICK, E + THICK, TALL + 0.6f, S + THICK);
  wall(8.2f, TALL, N - THICK, 9.1f, TALL + 0.6f, N + 3.0f);
  wall(8.2f, TALL, S - 3.0f, 9.1f, TALL + 0.6f, S + THICK);
  for (float z = S - 3.0f; z > N + 3.0f; z -= BAY) /* deep beams */
    wall(W, TALL - 0.9f, z - 0.35f, E, TALL, z);
}

static void build_stone(void) {
  /* What it is all named after. It leans on nothing. */
  (void)obs_build_layers(part(AXIS - 1.55f, -POOL_DEEP - 0.05f, -76.9f, AXIS + 1.55f, 10.4f, -76.35f, OBSIDIAN, 0.12f, OBS_FINISH_MARBLE, OBS_SURFACE_GLASS), 1.0f, 0, 0);
  /* Light under both edges of the pool; by day one hardly knows of it. */
  for (int side = 0; side < 2; ++side) {
    const float x = side ? POOL_E - 0.03f : POOL_W;
    (void)obs_build_glow(trim(x, -0.20f, POOL_N + 0.6f, x + 0.03f, -0.17f, POOL_S, WARM, 0.6f, OBS_FINISH_PLAIN), WARM, 7.0f);
  }
  (void)obs_museum_water_basin(&(ObsMuseumBasin){.min = {POOL_W, POOL_N}, .max = {POOL_E, POOL_S}, .level = -0.05f,
                                                 .depth = POOL_DEEP, .ripples = 0.05f, .look = {0.9f, 0.5f, 0.42f}});
}

static void rail(float x0, float z0, float x1, float z1, float y0, float y1) {
  /* Bars as thin as wire, and bronze where the hand goes. */
  static ObsCrate bars[160];
  const float run = hypotf(x1 - x0, z1 - z0), rise = y1 - y0;
  const int count = (int)fminf(run / 0.115f, 160.0f);
  for (int i = 0; i < count; ++i) {
    const float t = ((float)i + 0.5f) / (float)count;
    bars[i] = (ObsCrate){{x0 + (x1 - x0) * t, y0 + rise * t + 0.51f, z0 + (z1 - z0) * t}, {0.010f, 1.02f, 0.010f}, {IRON[0], IRON[1], IRON[2]}};
  }
  (void)obs_build_crates("Rail", bars, (size_t)count, 0.4f);
  const float middle[3] = {0.5f * (x0 + x1), 0.5f * (y0 + y1) + 1.04f, 0.5f * (z0 + z1)}, length = hypotf(run, rise) + 0.04f;
  const bool along_z = fabsf(z1 - z0) > fabsf(x1 - x0);
  versor turn;
  glm_quatv(turn, along_z ? -atan2f(rise, z1 - z0) : atan2f(rise, x1 - x0), along_z ? (vec3){1, 0, 0} : (vec3){0, 0, 1});
  (void)metal(obs_build_box(middle, along_z ? (float[]){0.055f, 0.035f, length} : (float[]){length, 0.035f, 0.055f}, turn, BRONZE, 0.28f, OBS_FINISH_STEEL), 0.6f);
  if (fabsf(rise) < 0.01f)
    physics_static_box_create((float[]){middle[0], y0 + 0.55f, middle[2]},
                              along_z ? (float[]){0.03f, 0.55f, 0.5f * run} : (float[]){0.5f * run, 0.55f, 0.03f}, NULL, OBS_SURFACE_METAL);
}

static void build_bridge(void) {
  const float run = (S - 0.9f - (BRIDGE_S + 0.3f)) / (float)STEPS, rise = DECK / (float)STEPS, foot = S - 0.9f;
  /* Treads that grow out of the wall. */
  for (int i = 0; i < STEPS; ++i) {
    const float top = rise * (float)(i + 1), z = foot - run * (float)i;
    (void)part(W, top - 0.10f, z - run - 0.03f, W + 1.5f, top, z, CONCRETE, 0.6f, OBS_FINISH_TERRAZZO, OBS_SURFACE_STONE);
  }
  /* A light under every third. */
  static ObsCrate lights[STEPS];
  size_t n = 0;
  for (int i = 0; i < STEPS; i += 3)
    lights[n++] = (ObsCrate){{W + 0.03f, rise * (float)(i + 1) - 0.14f, foot - run * ((float)i + 0.5f)}, {0.05f, 0.02f, 0.22f}, {1, 1, 1}};
  (void)obs_build_glow(obs_build_crates("Stair lights", lights, n, 0.5f), WARM, 5.0f);
  rail(W + 1.46f, foot, W + 1.46f, BRIDGE_S + 0.3f, rise, DECK);

  const float s = BRIDGE_S + 0.3f, n1 = BRIDGE_N - 1.6f, thick = 0.24f;
  (void)part(W, DECK - thick, n1, W + WALK, DECK, s, CONCRETE, 0.6f, OBS_FINISH_TERRAZZO, OBS_SURFACE_STONE);
  (void)part(E - WALK, DECK - thick, n1, E, DECK, BRIDGE_S + 1.4f, CONCRETE, 0.6f, OBS_FINISH_TERRAZZO, OBS_SURFACE_STONE);
  (void)part(W + WALK, DECK - thick, BRIDGE_N, E - WALK, DECK, BRIDGE_S, (float[]){0.52f, 0.41f, 0.31f}, 0.45f, OBS_FINISH_WOOD, OBS_SURFACE_WOOD);
  for (int side = 0; side < 2; ++side) /* the beams that carry it */
    (void)metal(trim(W + WALK, DECK - 0.46f, side ? BRIDGE_N : BRIDGE_S - 0.08f, E - WALK, DECK - thick, side ? BRIDGE_N + 0.08f : BRIDGE_S, IRON, 0.4f, OBS_FINISH_STEEL), 0.4f);
  /* It hangs, too, or looks as if it did. */
  for (int i = 0; i < 4; ++i) {
    const float x = i & 1 ? 9.6f : 3.2f, z = i & 2 ? BRIDGE_N + 0.03f : BRIDGE_S - 0.03f;
    (void)metal(trim(x - 0.012f, DECK - 0.4f, z - 0.012f, x + 0.012f, TALL - 0.9f, z + 0.012f, STEEL, 0.3f, OBS_FINISH_PLAIN), 0);
  }
  rail(W + WALK, BRIDGE_S - 0.04f, E - WALK, BRIDGE_S - 0.04f, DECK, DECK);
  rail(W + WALK, BRIDGE_N + 0.04f, E - WALK, BRIDGE_N + 0.04f, DECK, DECK);
  rail(W, n1 + 0.04f, W + WALK, n1 + 0.04f, DECK, DECK);
  rail(W + WALK - 0.04f, n1, W + WALK - 0.04f, BRIDGE_N, DECK, DECK);
  rail(W + 1.5f, s - 0.04f, W + WALK, s - 0.04f, DECK, DECK);
  rail(E - WALK, n1 + 0.04f, E, n1 + 0.04f, DECK, DECK);
  rail(E - WALK + 0.04f, n1, E - WALK + 0.04f, BRIDGE_N, DECK, DECK);
  rail(E - WALK, BRIDGE_S + 1.36f, E, BRIDGE_S + 1.36f, DECK, DECK);
  rail(E - WALK + 0.04f, BRIDGE_S, E - WALK + 0.04f, BRIDGE_S + 1.4f, DECK, DECK);
}

/* Fifteen balls on lines so long that the first swings 18 times while the last
 * swings 32: every minute they are together again. */
static void build_wave(void) {
  const float far = LONG_Z - APART * (float)(BALLS - 1);
  for (int i = 0; i < 2; ++i) {
    const float z = i ? far - 0.35f : LONG_Z + 0.35f;
    (void)part(BEAM_X - 0.06f, 0, z - 0.06f, BEAM_X + 0.06f, BEAM_Y + 0.14f, z + 0.06f, IRON, 0.4f, OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  }
  (void)trim(BEAM_X - 0.06f, BEAM_Y, far - 0.41f, BEAM_X + 0.06f, BEAM_Y + 0.14f, LONG_Z + 0.41f, IRON, 0.4f, OBS_FINISH_STEEL);
  for (int i = 0; i < BALLS; ++i) {
    const float period = OBS_NAVE_ROUND / (float)(18 + i);
    nave.reach[i] = 9.81f * (period / 6.2831853f) * (period / 6.2831853f);
    nave.balls[i] = metal(obs_build_ball((float[]){0, 0, 0}, 0.092f, (float[]){0.70f, 0.44f, 0.23f}, 0.14f), 0);
    nave.wires[i] = metal(obs_build_box((float[]){0, 0, 0}, (float[]){0.004f, nave.reach[i], 0.004f}, NULL, STEEL, 0.35f, OBS_FINISH_PLAIN), 0);
  }
}

static void build_tubes(void) {
  static const float hz[TUBES] = {146.83f, 164.81f, 185.0f, 220.0f, 246.94f, 293.66f, 329.63f, 369.99f, 440.0f};
  const float south = -65.0f;
  (void)metal(trim(TUBE_X - 0.05f, TUBE_Y, south - 1.05f * (TUBES - 1) - 0.5f, TUBE_X + 0.05f, TUBE_Y + 0.12f, south + 0.5f, IRON, 0.4f, OBS_FINISH_STEEL), 0.4f);
  for (int k = 0; k < 2; ++k) {
    const float z = k ? south - 1.05f * (TUBES - 1) - 0.4f : south + 0.4f;
    (void)metal(trim(TUBE_X - 0.01f, TUBE_Y + 0.12f, z - 0.01f, TUBE_X + 0.01f, TALL - 0.9f, z + 0.01f, STEEL, 0.3f, OBS_FINISH_PLAIN), 0);
  }
  for (int i = 0; i < TUBES; ++i) {
    /* A bar bends higher the shorter it is, by the square. */
    const float tall = nave.tube_long[i] = 3.5f * sqrtf(hz[0] / hz[i]), r = 0.052f;
    const float line[][2] = {{r - 0.008f, 0.0f}, {r, 0.0f}, {r, tall}, {r - 0.008f, tall}, {0, tall}};
    nave.tubes[i] = metal(obs_build_lathe(line, 5, 28), 0.7f);
    if (nave.tubes[i] < scene->meshes.count) {
      glm_vec3_copy((vec3){0.86f, 0.64f, 0.34f}, scene->meshes.items[nave.tubes[i]].baseColorFactor);
      scene->meshes.items[nave.tubes[i]].roughnessFactor = 0.24f;
    }
    physics_static_box_create((float[]){TUBE_X, TUBE_Y - 0.1f - 0.5f * tall, south - 1.05f * (float)i}, (float[]){r, 0.5f * tall, r}, NULL, OBS_SURFACE_METAL);
  }
}

static void build_plate(void) {
  const float x = PLATE_AT_X, z = PLATE_AT_Z, h = 0.5f * PLATE_SIDE;
  (void)part(x - 0.34f, 0, z - 0.34f, x + 0.34f, 0.62f, z + 0.34f, CONCRETE, 0.8f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
  (void)part(x - 0.05f, 0.62f, z - 0.05f, x + 0.05f, PLATE_Y, z + 0.05f, IRON, 0.4f, OBS_FINISH_STEEL, OBS_SURFACE_METAL);
  nave.plate = obs_build_layers(part(x - h, PLATE_Y, z - h, x + h, PLATE_Y + 0.006f, z + h, (float[]){0.13f, 0.13f, 0.14f}, 0.30f, OBS_FINISH_STEEL, OBS_SURFACE_METAL), 0.4f, 0, 0);
  nave.mode_count = obs_plate_modes(PLATE_SIDE, 0.0045f, nave.modes);
  /* The sand, and where each grain would end for every way of swinging. */
  static float lies[OBS_PLATE_MODES + 1][GRAINS][2];
  uint32_t random = 91u;
  for (int i = 0; i < GRAINS; ++i)
    for (int a = 0; a < 2; ++a)
      lies[0][i][a] = 0.02f + 0.96f * obs_random01(&random);
  for (int m = 0; m < nave.mode_count; ++m) {
    memcpy(lies[m + 1], lies[0], sizeof(lies[0]));
    obs_plate_settle(&nave.modes[m], lies[m + 1], GRAINS, 17u + (uint32_t)m);
    for (int i = 0; i < GRAINS; ++i) /* they lie on each other, in a ridge */
      for (int a = 0; a < 2; ++a)
        lies[m + 1][i][a] = fminf(fmaxf(lies[m + 1][i][a] + 0.011f * (obs_random01(&random) + obs_random01(&random) - 1.0f), 0.004f), 0.996f);
  }
  nave.sand = obs_build_grains((const float (*)[2])lies, GRAINS, (size_t)nave.mode_count, (float[]){x - h, PLATE_Y + 0.013f, z - h}, PLATE_SIDE, 0.0068f, nave.weights);
  nave.figure = -1;
  nave.hz = 0.30f;
}

static void build_rods(void) {
  static const ObsHeatMatter *const matter[RODS] = {&OBS_HEAT_COPPER, &OBS_HEAT_IRON, &OBS_HEAT_STAINLESS, &OBS_HEAT_QUARTZ};
  static const float color[RODS][3] = {{0.97f, 0.79f, 0.70f}, {0.50f, 0.49f, 0.48f}, {0.78f, 0.77f, 0.76f}, {0.86f, 0.88f, 0.90f}};
  static const char *const name[RODS] = {"copper", "iron", "steel", "quartz"};
  const float n = ROD_S - ROD_LONG;
  (void)part(W, 0, n - 0.35f, ROD_X + 0.42f, 0.78f, ROD_S + 0.35f, DARK, 0.7f, OBS_FINISH_CONCRETE, OBS_SURFACE_STONE);
  for (int k = 0; k < 2; ++k) {
    const float z = k ? n + 0.12f : ROD_S - 0.62f;
    (void)part(ROD_X - 0.38f, 0.78f, z - 0.02f, ROD_X + 0.38f, 0.90f, z + 0.02f, IRON, 0.5f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  }
  (void)part(ROD_X - 0.40f, 0.78f, ROD_S - 0.10f, ROD_X + 0.40f, 1.02f, ROD_S + 0.16f, (float[]){0.24f, 0.20f, 0.18f}, 0.9f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  nave.burner = trim(ROD_X - 0.36f, 0.86f, ROD_S - 0.115f, ROD_X + 0.36f, 0.965f, ROD_S - 0.10f, IRON, 0.8f, OBS_FINISH_PLAIN);
  const float cell = ROD_LONG / (float)CELLS;
  for (int r = 0; r < RODS; ++r) {
    obs_heat_start(&nave.rods[r], matter[r], 1.0f, 0.014f, AIR);
    const float x = ROD_X - 0.27f + 0.18f * (float)r;
    for (int c = 0; c < CELLS; ++c) {
      const float line[][2] = {{0, 0}, {0.021f, 0}, {0.021f, cell}, {0, cell}};
      const size_t at = nave.cells[r][c] = obs_build_lathe(line, 4, 18);
      if (at == SIZE_MAX)
        continue;
      Mesh *m = &scene->meshes.items[at];
      for (int a = 0; a < 3; ++a)
        m->baseColorFactor[a] = color[r][a] * color[r][a];
      m->metallicFactor = r < 3 ? 1.0f : 0.0f;
      m->roughnessFactor = r == 1 ? 0.55f : 0.25f;
      mat4 to;
      glm_translate_make(to, (vec3){x, 0.915f, ROD_S - 0.10f - cell * (float)c});
      glm_rotate_x(to, -GLM_PI_2f, to);
      obs_build_move(at, to);
    }
    mat4 lies;
    glm_mat4_identity(lies);
    glm_vec3_copy((vec3){0, 0, -1}, lies[0]);
    glm_vec3_copy((vec3){-1, 0, 0}, lies[1]);
    glm_vec3_copy((vec3){0, 1, 0}, lies[2]);
    glm_vec3_copy((vec3){x + 0.035f, 0.784f, n + 0.34f}, lies[3]);
    (void)obs_build_text(name[r], lies, 0.05f, (float[]){0.62f, 0.58f, 0.52f}, 0.0f);
  }
  nave.fire = 0.0f;
}

float obs_nave_outside(float x, float z) {
  return fminf(obs_outside(x, z, W - THICK, E + THICK, N - THICK, S + THICK),
               obs_outside(x, z, OBS_NAVE_DOOR_W - THICK, OBS_NAVE_DOOR_E + THICK, S, OBS_NAVE_SOUTH));
}

void obs_nave_light_grid(float origin[3], float *cell, unsigned int size[3]) {
  *cell = 0.45f;
  memcpy(origin, (float[]){W - 1.2f, -1.2f, N - 1.4f}, 3 * sizeof(float));
  size[0] = (unsigned)ceilf((E - W + 2.6f) / *cell);
  size[1] = (unsigned)ceilf((TALL + 1.6f) / *cell);
  size[2] = (unsigned)ceilf((-46.2f - origin[2]) / *cell);
}

void obs_nave_build(void) {
  memset(&nave, 0, sizeof(nave));
  nave.random = 7117u;
  nave.depth = nave.depth_now = 0.48f;
  nave.sings = true;
  nave.drip = 4.0f;
  build_passage();
  build_shell();
  build_stone();
  build_bridge();
  build_wave();
  build_tubes();
  build_plate();
  build_rods();
  nave.built = true;
  swing(9.81f, 0.0f);
  sway_tubes(0.0f);
}

/// What can be touched

static void let_go(int unused) {
  (void)unused;
  for (int i = 0; i < BALLS; ++i) {
    nave.angle[i] = 0.30f;
    nave.speed[i] = 0.0f;
  }
  nave.swings = true;
  obs_museum_sound_button(false, (float[]){BEAM_X, BEAM_Y, LONG_Z});
}
static void hold_still(int unused) { (void)unused; nave.swings = false; }
static bool lit_swings(int unused) { (void)unused; return nave.swings; }
static void press_sings(int unused) { (void)unused; nave.sings = !nave.sings; }
static bool lit_sings(int unused) { (void)unused; return nave.sings; }
static void push_ball(int i) { nave.speed[i] += 0.9f; nave.swings = true; }

static void ring(int i, float force) {
  static const float hz[TUBES] = {146.83f, 164.81f, 185.0f, 220.0f, 246.94f, 293.66f, 329.63f, 369.99f, 440.0f};
  if (nave.rest[i] > 0.0f)
    return;
  const ObsMatter brass = obs_matter_from_pbr(&(ObsPbr){{0.80f, 0.52f, 0.20f}, 1.0f, 0.24f, 0.0f, 1.5f}, OBS_SURFACE_METAL);
  obs_museum_sound_bar(&brass, hz[i], fminf(force, 1.0f), (float[]){TUBE_X, TUBE_Y - 0.6f * nave.tube_long[i], -65.0f - 1.05f * (float)i});
  nave.leaning[i] += 0.55f * force;
  nave.rest[i] = 0.12f;
  ++nave.rung;
}
static void ring_softly(int i) { ring(i, 0.55f); }
bool obs_nave_touch(const float at[3], float force) {
  if (!nave.built || fabsf(at[0] - TUBE_X) > 0.42f || at[1] > TUBE_Y || at[1] < 0.8f)
    return false;
  const int i = (int)lroundf((-65.0f - at[2]) / 1.05f);
  if (i < 0 || i >= TUBES || fabsf(at[2] + 65.0f + 1.05f * (float)i) > 0.42f || at[1] < TUBE_Y - 0.2f - nave.tube_long[i])
    return false;
  ring(i, 0.15f + force);
  return true;
}
static void strike_stone(int unused) {
  (void)unused;
  const ObsMatter glass = obs_matter_from_pbr(&(ObsPbr){{0.9f, 0.9f, 0.9f}, 0.0f, 0.05f, 1.0f, 1.5f}, OBS_SURFACE_GLASS);
  obs_museum_sound_bar(&glass, 73.42f, 1.0f, (float[]){AXIS, 2.0f, -76.3f});
  obs_museum_sound_bar(&glass, 110.0f, 0.5f, (float[]){AXIS, 5.0f, -76.3f});
}

static float get_hue(int unused) { (void)unused; return nave.hue; }
static void set_hue(int unused, float v) { (void)unused; nave.hue = v; nave.wander = false; }
static void say_hue(int unused, float v, char *line, size_t size) { (void)unused; snprintf(line, size, "turned by %.0f degrees", (double)(360.0f * v)); }
static float get_depth(int unused) { (void)unused; return nave.depth; }
static void set_depth(int unused, float v) { (void)unused; nave.depth = v; }
static void say_depth(int unused, float v, char *line, size_t size) {
  (void)unused;
  snprintf(line, size, "%s", v < 0.05f ? "clear" : v < 0.35f ? "a tinge" : v < 0.7f ? "stained" : "as deep as it goes");
}
static void press_wander(int unused) { (void)unused; nave.wander = !nave.wander; }
static bool lit_wander(int unused) { (void)unused; return nave.wander; }

static float bow_hz(float v) { return 34.0f * powf(48.0f, v); }
static float get_bow(int unused) { (void)unused; return nave.hz; }
static void set_bow(int unused, float v) { (void)unused; nave.hz = v; nave.bowed = true; }
static void say_bow(int unused, float v, char *line, size_t size) {
  (void)unused;
  float much;
  (void)obs_plate_loudest(nave.modes, nave.mode_count, bow_hz(v), &much);
  snprintf(line, size, "%.0f Hz%s", (double)bow_hz(v), much > 0.6f ? ", and it answers" : "");
}
static void press_bow(int unused) { (void)unused; nave.bowed = !nave.bowed; }
static bool lit_bow(int unused) { (void)unused; return nave.bowed; }
static void press_sand(int unused) { /* straightened with a brush */
  (void)unused;
  nave.bowed = false;
  nave.brushed = 1.2f;
  nave.figure = -1;
}
static void press_next(int unused) {
  (void)unused;
  float much;
  const int now = obs_plate_loudest(nave.modes, nave.mode_count, bow_hz(nave.hz), &much);
  const float next = nave.modes[much < 0.6f ? now : (now + 1) % nave.mode_count].hz;
  nave.hz = logf(next / 34.0f) / logf(48.0f);
  nave.bowed = true;
}

static float get_fire(int unused) { (void)unused; return nave.fire; }
static void set_fire(int unused, float v) { (void)unused; nave.fire = v; }
static float flame_kelvin(float v) { return v < 0.04f ? 0.0f : 700.0f + 630.0f * v; }
static void say_fire(int unused, float v, char *line, size_t size) {
  (void)unused;
  if (flame_kelvin(v) <= 0.0f)
    snprintf(line, size, "out");
  else
    snprintf(line, size, "%.0f degrees", (double)(flame_kelvin(v) - 273.0f));
}
static void press_quench(int unused) {
  (void)unused;
  float hottest = 0.0f;
  for (int r = 0; r < RODS; ++r)
    hottest = fmaxf(hottest, nave.rods[r].kelvin[1]);
  nave.fire = 0.0f;
  nave.dips = 2.4f;
  obs_museum_sound_quench(obs_smooth(380.0f, 1200.0f, hottest), (float[]){ROD_X, 0.95f, ROD_S - 0.4f});
}

void obs_nave_panels(void) {
#define DIAL(name, what) {name, obs_panel_grab, NULL, obs_panel_dial(&(ObsPanelDial){get_##what, set_##what, say_##what, 0})}
  const ObsPanelButton wave[] = {{"Let go", let_go, lit_swings, 0}, {"Hold them", hold_still, NULL, 0}, {"Let them ring", press_sings, lit_sings, 0}};
  (void)obs_panel_add(&(ObsPanelPlace){{2.75f, 0.98f, -51.9f}, 90, 0.0f}, wave, 3);
  const ObsPanelButton sand[] = {{"Bow it", press_bow, lit_bow, 0}, DIAL("Pitch", bow), {"The next figure", press_next, NULL, 0}, {"Smooth the sand", press_sand, NULL, 0}};
  (void)obs_panel_add(&(ObsPanelPlace){{PLATE_AT_X, 0.94f, PLATE_AT_Z + 0.95f}, 90, 0.0f}, sand, 4);
  const ObsPanelButton glass[] = {DIAL("Colour", hue), DIAL("Depth", depth), {"Let it wander", press_wander, lit_wander, 0}};
  (void)obs_panel_add(&(ObsPanelPlace){{E - WALK + 0.42f, DECK + 0.98f, -61.5f}, 0, DECK}, glass, 3);
  (void)obs_panel_add(&(ObsPanelPlace){{9.6f, 0.98f, -57.2f}, 90, 0.0f}, glass, 3);
  const ObsPanelButton rods[] = {DIAL("Fire", fire), {"Into the water", press_quench, NULL, 0}};
  (void)obs_panel_add(&(ObsPanelPlace){{ROD_X + 0.95f, 0.96f, ROD_S + 0.15f}, 0, 0.0f}, rods, 2);
#undef DIAL
  for (int i = 0; i < TUBES; ++i)
    for (int k = 0; k < 2; ++k)
      (void)obs_panel_add_target((float[]){TUBE_X, TUBE_Y - 0.25f - nave.tube_long[i] + 0.35f + 0.55f * (float)k, -65.0f - 1.05f * (float)i}, 0.24f,
                                 &(ObsPanelButton){"Strike it", ring_softly, NULL, i});
  for (int i = 0; i < BALLS; i += 1)
    (void)obs_panel_add_target((float[]){BEAM_X, BEAM_Y - nave.reach[i], LONG_Z - APART * (float)i}, 0.13f,
                               &(ObsPanelButton){"Give it a push", push_ball, lit_swings, i});
  (void)obs_panel_add_target((float[]){AXIS, 1.7f, -76.3f}, 0.5f, &(ObsPanelButton){"Knock on it", strike_stone, NULL, 0});
  for (int i = 0; i < LAMPS; ++i) {
    const float *at = LAMP_AT[i];
    (void)trim(at[0] - 0.006f, at[1] + 0.2f, at[2] - 0.006f, at[0] + 0.006f, TALL - 0.0f, at[2] + 0.006f, IRON, 0.6f, OBS_FINISH_PLAIN);
    nave.lamps[i] = obs_build_glow(obs_build_ball(at, 0.24f, (float[]){0.95f, 0.90f, 0.82f}, 0.4f), WARM, 4.0f);
    nave.switches[i] = obs_light_add(OBS_LIGHT_BULB, at, 0.32f, nave.lamps[i]);
  }
}

void obs_nave_clear(void) { memset(&nave, 0, sizeof(nave)); }
float obs_nave_swing(int i) { return i >= 0 && i < BALLS ? nave.angle[i] : 0.0f; }
int obs_nave_rung(void) { return nave.rung; }
int obs_nave_figure(void) { return nave.figure; }
float obs_nave_kelvin(int r, int c) { return r >= 0 && r < RODS && c >= 0 && c < CELLS ? nave.rods[r].kelvin[c] : 0.0f; }

/// Time

static void tint_panes(float dt) {
  if (nave.wander)
    nave.hue = fmodf(nave.hue + dt / 48.0f, 1.0f);
  nave.hue_now += remainderf(nave.hue - nave.hue_now, 1.0f) * (1.0f - expf(-6.0f * dt));
  nave.depth_now = obs_ease(nave.depth_now, nave.depth, 6.0f, dt);
  for (int i = 0; i < TINTED * ROWS; ++i) {
    if (nave.panes[i] >= scene->meshes.count)
      continue;
    float c[3];
    obs_hue(HUES[i / ROWS] + 0.022f * (float)(i % ROWS) + nave.hue_now, c);
    Mesh *m = &scene->meshes.items[nave.panes[i]];
    const float deep = nave.depth_now * (1.0f - 0.14f * (float)(i % ROWS));
    bool new = false;
    for (int a = 0; a < 3; ++a) {
      const float want = powf(0.04f + 0.96f * c[a], 1.35f * deep) * (1.0f - 0.10f * deep);
      new = new || fabsf(want - m->baseColorFactor[a]) > 0.004f;
      if (new || fabsf(want - m->baseColorFactor[a]) > 0.002f)
        m->baseColorFactor[a] = want;
    }
    if (new)
      markMeshDirty(&context, (uint32_t)nave.panes[i]);
  }
}

static void swing(float pull, float dt) {
  /* A pentatonic scale, so that they can only agree. */
  static const float step[5] = {1.0f, 1.125f, 1.25f, 1.5f, 1.6875f};
  const int parts = 6;
  const float h = dt / (float)parts;
  for (int i = 0; i < BALLS; ++i) {
    const float was = nave.angle[i];
    for (int k = 0; k < parts; ++k) {
      nave.speed[i] -= pull / nave.reach[i] * sinf(nave.angle[i]) * h;
      nave.speed[i] *= 1.0f - (nave.swings ? 0.0022f : 2.2f) * h;
      nave.angle[i] += nave.speed[i] * h;
    }
    if (nave.sings && nave.swings && was > 0.0f && nave.angle[i] <= 0.0f && fabsf(nave.speed[i]) > 0.08f) {
      const ObsMatter bronze = obs_matter_from_pbr(&(ObsPbr){{0.62f, 0.33f, 0.12f}, 1.0f, 0.14f, 0.0f, 1.5f}, OBS_SURFACE_METAL);
      obs_museum_sound_chime(&bronze, 293.66f * step[i % 5] * (float)(1 << (i / 5)), 0.13f * fminf(fabsf(nave.speed[i]) * nave.reach[i], 1.2f),
                           (float[]){BEAM_X, BEAM_Y - nave.reach[i], LONG_Z - APART * (float)i});
    }
    const float z = LONG_Z - APART * (float)i, a = nave.angle[i];
    mat4 m;
    glm_translate_make(m, (vec3){BEAM_X + nave.reach[i] * sinf(a), BEAM_Y - nave.reach[i] * cosf(a), z});
    glm_rotate_z(m, a, m);
    obs_build_move(nave.balls[i], m);
    glm_translate_make(m, (vec3){BEAM_X + 0.5f * nave.reach[i] * sinf(a), BEAM_Y - 0.5f * nave.reach[i] * cosf(a), z});
    glm_rotate_z(m, a, m);
    obs_build_move(nave.wires[i], m);
  }
}

static void sway_tubes(float dt) {
  for (int i = 0; i < TUBES; ++i) {
    nave.rest[i] = fmaxf(nave.rest[i] - dt, 0.0f);
    nave.leaning[i] += (-7.0f * nave.lean[i] - 0.55f * nave.leaning[i]) * dt;
    nave.lean[i] += nave.leaning[i] * dt;
    mat4 m;
    glm_translate_make(m, (vec3){TUBE_X, TUBE_Y - 0.10f, -65.0f - 1.05f * (float)i});
    glm_rotate_z(m, 0.16f * nave.lean[i], m);
    glm_translate(m, (vec3){0, -nave.tube_long[i], 0});
    obs_build_move(nave.tubes[i], m);
  }
}

static void move_sand(float dt) {
  float much;
  const int best = obs_plate_loudest(nave.modes, nave.mode_count, bow_hz(nave.hz), &much);
  nave.bow = obs_ease(nave.bow, nave.bowed ? 1.0f : 0.0f, 5.0f, dt);
  const float shakes = nave.bow * much;
  obs_museum_sound_plate(nave.bow * (0.10f + 0.90f * much * much), bow_hz(nave.hz), (float[]){PLATE_AT_X, PLATE_Y, PLATE_AT_Z});
  const bool brushed = nave.brushed > 0.0f;
  nave.brushed = fmaxf(nave.brushed - dt, 0.0f);
  if (shakes < 0.35f && !brushed)
    return; /* it hums, and the sand stays where it is */
  const float share = 1.0f - expf(-(brushed ? 4.0f : 1.5f * shakes * shakes) * dt);
  for (int i = 0; i < nave.mode_count; ++i)
    nave.weights[i] += ((i == best && !brushed ? 1.0f : 0.0f) - nave.weights[i]) * share;
  nave.figure = nave.weights[best] > 0.9f ? best : -1;
  if (nave.sand < scene->meshes.count && scene->meshes.items[nave.sand].morph_data)
    memcpy(scene->meshes.items[nave.sand].morph_data->weights, nave.weights, (size_t)nave.mode_count * sizeof(float));
}

static void warm(const float eye[3], float dt, ObsNaveLight light) {
  const bool wet = nave.dips > 0.0f;
  nave.dips = fmaxf(nave.dips - dt, 0.0f);
  float shines[3] = {0}, most = 0.0f;
  for (int r = 0; r < RODS; ++r) {
    if (wet) {
      const float joules = obs_heat_quench(&nave.rods[r], AIR, 5.0f * dt);
      if (joules > 6000.0f * dt && obs_random01(&nave.random) < 24.0f * dt) {
        const float at[3] = {ROD_X - 0.27f + 0.18f * (float)r, 0.98f, ROD_S - 0.2f - 0.5f * obs_random01(&nave.random)};
        obs_spray_mist(at, (float[]){0.2f * (obs_random01(&nave.random) - 0.5f), 0.9f, 0.1f}, 0.10f);
      }
    } else {
      obs_heat_step(&nave.rods[r], flame_kelvin(nave.fire), AIR, HASTE * dt);
    }
    for (int c = 0; c < CELLS; ++c) {
      float color[3];
      const float much = 5.0f * obs_heat_glow(nave.rods[r].kelvin[c], color);
      obs_build_shine(nave.cells[r][c], color, much);
      for (int a = 0; a < 3; ++a)
        shines[a] += color[a] * much;
      most += much;
    }
  }
  float color[3];
  const float burns = 5.0f * obs_heat_glow(flame_kelvin(nave.fire), color);
  obs_build_shine(nave.burner, color, burns);
  if (light && most + burns > 0.3f) {
    const float high = fmaxf(shines[0] + burns * color[0], 0.01f);
    light((float[]){ROD_X + 0.1f, 1.25f, ROD_S - 0.35f}, 6.0f,
          (float[]){1.0f, (shines[1] + burns * color[1]) / high, (shines[2] + burns * color[2]) / high}, fminf(0.30f * (most + 4.0f * burns), 26.0f));
  }
  (void)eye;
}

void obs_nave_update(const float eye[3], float dt, ObsNaveLight light) {
  if (!nave.built)
    return;
  const float away = obs_nave_outside(eye[0], eye[2]);
  if (away > 24.0f || fabsf(eye[0]) > 200.0f) {
    obs_museum_sound_plate(0.0f, 100.0f, (float[]){PLATE_AT_X, PLATE_Y, PLATE_AT_Z});
    return;
  }
  nave.clock = fmodf(nave.clock + dt, 3600.0f);
  if (!nave.met && eye[2] < S + 2.5f && away < 0.0f) { /* it begins when somebody comes */
    nave.met = 1;
    let_go(0);
  }
  float g[3];
  const float pull = physics_get_gravity(g) ? fmaxf(-g[1], 0.02f) : 9.81f;
  tint_panes(dt);
  swing(pull, dt);
  sway_tubes(dt);
  move_sand(dt);
  warm(eye, dt, away < 2.0f ? light : NULL);
  nave.drip -= dt;
  if (nave.drip <= 0.0f && away < 0.0f) { /* now and then one drop, from very high */
    nave.drip = 4.0f + 9.0f * obs_random01(&nave.random);
    obs_museum_water_drop((float[]){8.4f, -0.05f, -64.0f - 10.0f * obs_random01(&nave.random)}, 13.5f);
  }
  if (!light || away > 3.0f)
    return;
  for (int i = 0; i < LAMPS; ++i)
    light((float[]){LAMP_AT[i][0], LAMP_AT[i][1] - 0.35f, LAMP_AT[i][2]}, 13.0f, WARM, 60.0f * obs_light_level(nave.switches[i]));
  if (eye[2] > S - 3.0f)
    light((float[]){AXIS, 0.4f, -47.8f}, 4.5f, WARM, 2.2f);
}

void obs_nave_link(ObsMeshLinks *links) {
  size_t *lists[] = {nave.panes, nave.balls, nave.wires, nave.tubes, &nave.sand, &nave.plate, &nave.cells[0][0], &nave.burner, nave.lamps};
  static const int counts[] = {TINTED * ROWS, BALLS, BALLS, TUBES, 1, 1, RODS * CELLS, 1, LAMPS};
  for (int l = 0; l < 9; ++l)
    for (int i = 0; i < counts[l]; ++i)
      (void)obs_mesh_links_add(links, scene, &lists[l][i]);
}
