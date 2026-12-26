/// museum_build — boxes, finishes and lighting volume of the museum building
#include "baked.h"
#include "museum_build.h"
#include "text_shape.h"

#include "context.h"
#include "renderer.h"
#include "scene.h"
#include "sky_volume_gpu.h"
#include "spatial.h"
#include "vulkan_setup.h"

#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define MAX_BOXES 3072
#define MAX_LIGHTS 12
#define TILE 512u
#define TILE_METRES 2.0f

static struct {
  ObsSkyBox boxes[MAX_BOXES];
  ObsAcousticBox acoustic[MAX_BOXES];
  size_t box_count;
  float dim; /* what boxes added now keep of the light that reaches them */
  struct { int32_t color, normal, rough; } finish[OBS_FINISH_COUNT];

  ObsSkyGrid grids[MAX_LIGHTS];
  ObsSkyLight lights[MAX_LIGHTS];
  size_t light_count;
  float *visibility[MAX_LIGHTS], *bounce[MAX_LIGHTS];
  atomic_bool baked[MAX_LIGHTS];
  atomic_bool cancel;
  atomic_size_t wanted;
  pthread_t worker;
  bool working;
} build;

/// Tiling noise

static float hash2(uint32_t x, uint32_t y, uint32_t seed) {
  uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return (float)((h ^ (h >> 16)) & 0xffffffu) / 16777215.0f;
}

/* Value noise that repeats every `cx` by `cy` lattice cells over u, v 0..1. */
static float noise(float u, float v, uint32_t cx, uint32_t cy, uint32_t seed) {
  const float x = u * (float)cx, y = v * (float)cy;
  const uint32_t ix = (uint32_t)x, iy = (uint32_t)y;
  float fx = x - (float)ix, fy = y - (float)iy;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  const float a = hash2(ix % cx, iy % cy, seed);
  const float b = hash2((ix + 1) % cx, iy % cy, seed);
  const float c = hash2(ix % cx, (iy + 1) % cy, seed);
  const float d = hash2((ix + 1) % cx, (iy + 1) % cy, seed);
  return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

static float fbm(float u, float v, uint32_t cx, uint32_t cy, uint32_t seed,
                 int octaves) {
  float sum = 0, weight = 0.5f, total = 0;
  for (int i = 0; i < octaves; ++i) {
    sum += weight * noise(u, v, cx << i, cy << i, seed + (uint32_t)i * 17u);
    total += weight;
    weight *= 0.5f;
  }
  return sum / total;
}

/* Distance to the nearest of one jittered point per cell; also its tone. */
static float pebbles(float u, float v, uint32_t cells, uint32_t seed,
                     float *tone) {
  const float x = u * (float)cells, y = v * (float)cells;
  const int ix = (int)x, iy = (int)y;
  float best = 9.0f, second = 9.0f;
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      const uint32_t cx = (uint32_t)(ix + dx + (int)cells) % cells;
      const uint32_t cy = (uint32_t)(iy + dy + (int)cells) % cells;
      const float px = (float)(ix + dx) + 0.15f + 0.7f * hash2(cx, cy, seed);
      const float py = (float)(iy + dy) + 0.15f + 0.7f * hash2(cx, cy, seed + 1);
      const float d = hypotf(x - px, y - py);
      if (d < best) {
        second = best;
        best = d;
        *tone = hash2(cx, cy, seed + 2);
      } else if (d < second) {
        second = d;
      }
    }
  return fminf((second - best) * 1.6f, 1.0f); /* 0 in the gaps, 1 on top */
}

static float ramp(float a, float b, float x) {
  const float t = fminf(fmaxf((x - a) / (b - a), 0), 1);
  return t * t * (3 - 2 * t);
}

typedef struct { float height; /* metres */ float shade, rough; } Texel;

static Texel finish_texel(ObsFinish finish, float u, float v) {
  Texel t = {0.0f, 1.0f, 1.0f};
  switch (finish) {
  case OBS_FINISH_PLASTER: {
    const float broad = fbm(u, v, 3, 3, 11, 5);
    const float trowel = fbm(u, v, 5, 26, 23, 4);
    t.height = 0.0022f * trowel + 0.0010f * fbm(u, v, 60, 60, 5, 2);
    t.shade = 0.93f + 0.10f * broad;
    t.rough = 0.92f + 0.08f * trowel;
    break;
  }
  case OBS_FINISH_TILE: {
    const float cloud = fbm(u, v, 3, 3, 31, 6);
    const float fleck = noise(u, v, 256, 256, 41);
    /* One square metre per slab, joints on the tile edge. */
    const float a = fabsf(fmodf(u * 2.0f, 1.0f) - 0.5f);
    const float b = fabsf(fmodf(v * 2.0f, 1.0f) - 0.5f);
    const float joint = ramp(0.4952f, 0.4975f, fmaxf(a, b));
    const uint32_t slab = (uint32_t)(u * 2) + 2u * (uint32_t)(v * 2);
    t.shade = (0.80f + 0.30f * cloud) * (0.96f + 0.08f * hash2(slab, 3, 77)) *
              (fleck > 0.93f ? 0.86f : 1.0f) * (1.0f - 0.72f * joint);
    t.rough = (0.62f + 0.55f * fbm(u, v, 5, 5, 57, 5)) + 0.4f * joint;
    t.height = -0.0022f * joint + 0.00022f * fbm(u, v, 40, 40, 9, 3);
    break;
  }
  case OBS_FINISH_WOOD: { /* the grain follows u */
    const float bend = 0.03f * (fbm(u, v, 2, 3, 71, 3) - 0.5f);
    const float ring = fbm(u, fmodf(v + bend + 1.0f, 1.0f), 2, 38, 73, 4);
    const float pore = noise(u, v, 22, 256, 79);
    t.shade = 0.66f + 0.62f * ring - (pore > 0.80f ? 0.10f : 0.0f);
    t.rough = 0.80f + 0.25f * (1 - ring);
    t.height = 0.0010f * ring - (pore > 0.80f ? 0.0005f : 0.0f);
    break;
  }
  case OBS_FINISH_CARPET: {
    const float weave = fabsf(sinf(u * 3.14159265f * 128)) *
                        fabsf(sinf(v * 3.14159265f * 128));
    const float tuft = noise(u, v, 256, 256, 83);
    t.height = 0.004f * weave * (0.5f + 0.5f * tuft);
    t.shade = 0.55f + 0.45f * weave + 0.2f * (tuft - 0.5f);
    break;
  }
  case OBS_FINISH_GRAVEL: {
    float tone = 0.5f, fine_tone = 0.5f;
    const float big = pebbles(u, v, 46, 91, &tone);
    const float fine = pebbles(u, v, 110, 97, &fine_tone);
    t.height = 0.016f * sqrtf(big) + 0.004f * fine;
    t.shade = (0.30f + 0.70f * ramp(0.0f, 0.35f, big)) * (0.62f + 0.62f * tone);
    t.rough = 0.95f;
    break;
  }
  case OBS_FINISH_SAND: {
    const float bend = 0.5f * fbm(u, v, 2, 2, 141, 4);
    const float ripple = 0.5f + 0.5f * sinf(6.2831853f * (13.0f * v + 3.0f * u + 1.6f * bend));
    const float grain = noise(u, v, 256, 256, 143), broad = fbm(u, v, 3, 3, 147, 5);
    t.height = 0.006f * ripple * (0.4f + 1.2f * broad) + 0.010f * broad + 0.0010f * grain;
    t.shade = 0.84f + 0.10f * ripple + 0.16f * (grain - 0.5f) + 0.16f * (broad - 0.5f);
    t.rough = 0.98f;
    break;
  }
  case OBS_FINISH_MOSAIC: { /* twenty to two metres, none quite like the next */
    const float x = u * 20.0f, y = v * 20.0f;
    const uint32_t tile = (uint32_t)x + 20u * (uint32_t)y;
    const float a = fabsf(x - floorf(x) - 0.5f), b = fabsf(y - floorf(y) - 0.5f);
    const float joint = ramp(0.462f, 0.476f, fmaxf(a, b));
    const float round = ramp(0.40f, 0.47f, fmaxf(a, b));
    const float grime = fbm(u, v, 3, 3, 131, 5);
    t.shade = (0.97f + 0.06f * hash2(tile, 5, 113)) * (1.0f - joint * (0.20f + 0.25f * grime)) *
              (0.97f + 0.05f * grime);
    t.rough = 0.55f + 0.35f * grime + 1.6f * joint;
    t.height = -0.0014f * joint - 0.0004f * round +
               0.0012f * (x - floorf(x) - 0.5f) * (hash2(tile, 9, 117) - 0.5f) +
               0.0012f * (y - floorf(y) - 0.5f) * (hash2(tile, 11, 119) - 0.5f);
    break;
  }
  case OBS_FINISH_STEEL: {
    const float brush = fbm(u, v, 2, 200, 101, 2);
    t.shade = 0.93f + 0.10f * brush;
    t.rough = 0.70f + 0.55f * brush;
    t.height = 0.00012f * brush;
    break;
  }
  case OBS_FINISH_CONCRETE: { /* ten boards to two metres; where two met, a fin of paste */
    const float y = v * 10.0f;
    const uint32_t board = (uint32_t)y;
    const float across = y - floorf(y), edge = fminf(across, 1.0f - across);
    const float at = hash2(board, 3, 211), end = fabsf(fmodf(u + at + 1.0f, 1.0f) - 0.5f);
    const float grain = fbm(fmodf(u + at, 1.0f), v, 3, 90, 151 + board, 3);
    const float cloud = fbm(u, v, 3, 2, 157, 6), run = fbm(u, v, 14, 2, 163, 4);
    float tone = 0.0f; /* air that was caught against the boards */
    const float hole = pebbles(u, v, 72, 167, &tone);
    const bool pit = tone > 0.955f && hole > 0.80f;
    const float seam = 1.0f - ramp(0.0f, 0.045f, edge), butt = 1.0f - ramp(0.0f, 0.0022f, 0.5f - end);
    t.height = 0.0012f * grain + 0.0016f * hash2(board, 7, 173) + 0.0018f * seam * (0.4f + 0.6f * cloud) - 0.0012f * butt - (pit ? 0.004f : 0.0f);
    t.shade = (0.80f + 0.22f * cloud + 0.10f * run) * (0.95f + 0.10f * hash2(board, 9, 179)) * (0.95f + 0.09f * grain) *
              (1.0f - 0.10f * butt) * (pit ? 0.62f : 1.0f);
    t.rough = 0.88f + 0.14f * grain;
    break;
  }
  case OBS_FINISH_TERRAZZO: {
    float tone = 0.5f, fine = 0.5f;
    const float big = pebbles(u, v, 88, 181, &tone), small = pebbles(u, v, 150, 191, &fine);
    const float chip = ramp(0.22f, 0.30f, big), crumb = (1.0f - chip) * ramp(0.42f, 0.52f, small);
    const float cloud = fbm(u, v, 3, 3, 193, 5);
    t.shade = 0.86f * (1.0f - chip - crumb) + chip * (0.80f + 0.26f * tone + (tone > 0.94f ? 0.16f : 0.0f) - (tone < 0.08f ? 0.28f : 0.0f)) + crumb * (0.80f + 0.20f * fine);
    t.shade *= 0.92f + 0.14f * cloud;
    t.rough = (0.74f + 0.50f * fbm(u, v, 5, 5, 197, 5)) * (1.0f + 0.22f * (1.0f - chip));
    t.height = 0.00004f * fbm(u, v, 12, 12, 199, 2);
    break;
  }
  case OBS_FINISH_MARBLE: {
    const float a = fbm(u, v, 2, 2, 221, 6), b = fbm(u, v, 3, 3, 227, 6);
    const float vein = 1.0f - ramp(0.0f, 0.05f, fabsf(a - 0.5f)), hair = 1.0f - ramp(0.0f, 0.016f, fabsf(b - 0.47f));
    t.shade = 0.98f + 0.16f * (b - 0.5f) - 0.26f * vein * (0.4f + 0.6f * b) - 0.16f * hair;
    t.rough = 0.86f + 0.20f * vein;
    t.height = 0.00003f * b;
    break;
  }
  default: break;
  }
  return t;
}

typedef struct { ObsFinish finish; Texel *texels; } FinishJob;

static void *compute_finish(void *data) {
  FinishJob *job = data;
  for (uint32_t i = 0; job->texels && i < TILE * TILE; ++i)
    job->texels[i] = finish_texel(job->finish, ((float)(i % TILE) + 0.5f) / TILE,
                                  ((float)(i / TILE) + 0.5f) / TILE);
  return NULL;
}

static uint8_t unorm(float x) {
  return (uint8_t)(fminf(fmaxf(x, 0.0f), 1.0f) * 255.0f + 0.5f);
}

/* Colour, normal or roughness of a finish as the material shader reads it. */
static void finish_pixels(const Texel *t, int map, uint8_t *pixels) {
  for (uint32_t y = 0; y < TILE; ++y)
    for (uint32_t x = 0; x < TILE; ++x) {
      const uint32_t i = y * TILE + x;
      uint8_t *p = pixels + (size_t)i * 4;
      p[3] = 255;
      if (map == 0) { /* the material shader decodes gamma 2.2 */
        p[0] = p[1] = p[2] = unorm(powf(fmaxf(t[i].shade, 0) * 0.8f, 1 / 2.2f));
      } else if (map == 1) {
        const float metre = TILE_METRES / TILE;
        const float dx = t[y * TILE + (x + 1) % TILE].height -
                         t[y * TILE + (x + TILE - 1) % TILE].height;
        const float dy = t[(y + 1) % TILE * TILE + x].height -
                         t[(y + TILE - 1) % TILE * TILE + x].height;
        vec3 n = {-dx / (2 * metre), -dy / (2 * metre), 1.0f};
        glm_vec3_normalize(n);
        p[0] = unorm(n[0] * 0.5f + 0.5f);
        p[1] = unorm(-n[1] * 0.5f + 0.5f); /* the shader flips green */
        p[2] = unorm(n[2] * 0.5f + 0.5f);
      } else {
        p[0] = 255;
        p[1] = unorm(t[i].rough * 0.8f);
        p[2] = 255;
      }
    }
}

void obs_build_finishes(void) {
  FinishJob jobs[OBS_FINISH_COUNT];
  pthread_t threads[OBS_FINISH_COUNT];
  bool started[OBS_FINISH_COUNT] = {0};
  build.finish[0].color = build.finish[0].normal = build.finish[0].rough = -1;
  for (int f = 1; f < OBS_FINISH_COUNT; ++f) {
    jobs[f] = (FinishJob){(ObsFinish)f, malloc(TILE * TILE * sizeof(Texel))};
    started[f] = pthread_create(&threads[f], NULL, compute_finish, &jobs[f]) == 0;
    if (!started[f])
      compute_finish(&jobs[f]);
  }
  uint8_t *pixels = malloc((size_t)TILE * TILE * 4);
  for (int f = 1; f < OBS_FINISH_COUNT; ++f) {
    if (started[f])
      pthread_join(threads[f], NULL);
    build.finish[f].color = build.finish[f].normal = build.finish[f].rough = -1;
    const Texel *t = jobs[f].texels;
    if (!t || !pixels) {
      free(jobs[f].texels);
      continue;
    }
    for (int map = 0; map < 3; ++map) {
      finish_pixels(t, map, pixels);
      const int32_t index = texture_pool_add_tile(&context, pixels, TILE, map == 1);
      *(map == 0 ? &build.finish[f].color
                 : map == 1 ? &build.finish[f].normal : &build.finish[f].rough) =
          index;
    }
    free(jobs[f].texels);
  }
  free(pixels);
}

/// Boxes

Mesh obs_build_mesh_defaults(void) {
  Mesh m = {.visible = true,
            .baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f},
            .roughnessFactor = 1.0f,
            .emissiveStrength = 1.0f,
            .aoStrength = 1.0f,
            .textureIndex = -1,
            .materialIndex = -1,
            .normalMapIndex = -1,
            .metallicRoughIndex = -1,
            .aoIndex = -1,
            .emissiveIndex = -1,
            .transmissionIndex = -1,
            .thicknessIndex = -1,
            .ior = 1.5f,
            .attenuationDistance = 100000.0f,
            .attenuationColor = {1.0f, 1.0f, 1.0f}};
  glm_mat4_identity(m.model);
  glm_mat4_identity(m.local_transform);
  return m;
}

void obs_build_dress(Mesh *mesh, ObsFinish finish) {
  mesh->textureIndex = build.finish[finish].color;
  mesh->normalMapIndex = build.finish[finish].normal;
  mesh->metallicRoughIndex = build.finish[finish].rough;
}

size_t obs_build_box(const float center[3], const float size[3],
                     const float rotation[4], const float color[3],
                     float roughness, ObsFinish finish) {
  Vertex v[24] = {0};
  uint32_t index[36];
  Mesh meta = obs_build_mesh_defaults();
  meta.vertexCount = 24;
  meta.indexCount = 36;
  meta.roughnessFactor = roughness;
  for (int a = 0; a < 3; ++a) {
    meta.baseColorFactor[a] = color[a] * color[a]; /* swatches are perceptual */
    meta.aabbMin[a] = -size[a] / 2;
    meta.aabbMax[a] = size[a] / 2;
  }
  if (finish != OBS_FINISH_PLAIN && build.finish[finish].color >= 0) {
    /* The maps are stored at four fifths to leave room for highlights. */
    for (int a = 0; a < 3; ++a)
      meta.baseColorFactor[a] /= 0.8f;
    meta.roughnessFactor = fminf(roughness / 0.8f, 1.25f);
  }
  /* Grain runs along the longest side. */
  const int grain = size[0] >= size[1] && size[0] >= size[2] ? 0
                    : size[2] >= size[1] ? 2 : 1;
  for (int face = 0; face < 6; ++face) {
    const int n = face / 2, sign = face % 2 ? 1 : -1;
    int s = (n + 1) % 3, t = (n + 2) % 3;
    if (t == grain || (s != grain && s == 1)) { /* walls: v runs upwards */
      const int swap = s;
      s = t;
      t = swap;
    }
    vec3 normal = {0}, tangent = {0}, other = {0}, cross;
    normal[n] = (float)sign;
    tangent[s] = 1.0f;
    other[t] = 1.0f;
    glm_vec3_cross(normal, tangent, cross);
    const float hand = glm_vec3_dot(cross, other);
    for (int k = 0; k < 4; ++k) {
      Vertex *p = &v[face * 4 + k];
      const float a = k == 1 || k == 2 ? 0.5f : -0.5f, b = k >= 2 ? 0.5f : -0.5f;
      p->pos[n] = 0.5f * (float)sign * size[n];
      p->pos[s] = a * size[s];
      p->pos[t] = b * size[t];
      glm_vec3_copy(normal, p->normal);
      glm_vec4_copy((vec4){tangent[0], tangent[1], tangent[2], hand}, p->tangent);
      glm_vec4_one(p->color);
      p->texCoord[0] = (center[s] + p->pos[s]) / TILE_METRES;
      p->texCoord[1] = (center[t] + p->pos[t]) / TILE_METRES;
    }
    static const uint32_t ccw[6] = {0, 1, 2, 0, 2, 3}, cw[6] = {0, 2, 1, 0, 3, 2};
    for (int k = 0; k < 6; ++k)
      index[face * 6 + k] = (uint32_t)face * 4 + (hand > 0 ? ccw[k] : cw[k]);
  }
  glm_translate_make(meta.model, (vec3){center[0], center[1], center[2]});
  if (rotation)
    glm_quat_rotate(meta.model,
                    (versor){rotation[0], rotation[1], rotation[2], rotation[3]},
                    meta.model);
  glm_mat4_copy(meta.model, meta.local_transform);
  if (!obs_renderer_restore_static_mesh(scene, "Box", &meta, v, index))
    return SIZE_MAX;
  const size_t at = scene->meshes.count - 1;
  Mesh *m = &scene->meshes.items[at];
  if (finish != OBS_FINISH_PLAIN) {
    m->textureIndex = build.finish[finish].color;
    m->normalMapIndex = build.finish[finish].normal;
    m->metallicRoughIndex = build.finish[finish].rough;
    if (m->textureIndex >= 0)
      m->texture = texture_pool_get(m->textureIndex);
  }
  return at;
}

size_t obs_build_lathe(const float (*line)[2], size_t count, uint32_t around) {
  if (!line || count < 3 || around < 3)
    return SIZE_MAX;
  const size_t runs = count - 1, corners = runs * 2 * (around + 1);
  Vertex *v = calloc(corners, sizeof(*v));
  uint32_t *index = malloc(runs * around * 6 * sizeof(*index));
  if (!v || !index) {
    free(v);
    free(index);
    return SIZE_MAX;
  }
  Mesh meta = obs_build_mesh_defaults();
  float along = 0.0f;
  float (*facing)[2] = malloc(runs * sizeof(*facing));
  for (size_t i = 0; facing && i < runs; ++i) {
    const float r = line[i + 1][0] - line[i][0], y = line[i + 1][1] - line[i][1];
    const float length = fmaxf(hypotf(r, y), 1.0e-9f);
    facing[i][0] = y / length;
    facing[i][1] = -r / length;
  }
  uint32_t n = 0;
  for (size_t i = 0; facing && i < runs; ++i) {
    for (int end = 0; end < 2; ++end) {
      const size_t at = i + (size_t)end;
      const size_t other = end ? i + 1 : i - 1; /* wraps to none at the start */
      float normal[2] = {facing[i][0], facing[i][1]};
      if (other < runs &&
          facing[i][0] * facing[other][0] + facing[i][1] * facing[other][1] > 0.766f) {
        normal[0] += facing[other][0];
        normal[1] += facing[other][1];
      }
      const float length = hypotf(normal[0], normal[1]);
      for (uint32_t k = 0; k <= around; ++k) {
        const float a = 6.2831853f * (float)(k % around) / (float)around;
        Vertex *p = &v[(i * 2 + (size_t)end) * (around + 1) + k];
        p->pos[0] = line[at][0] * cosf(a);
        p->pos[1] = line[at][1];
        p->pos[2] = line[at][0] * sinf(a);
        p->normal[0] = normal[0] / length * cosf(a);
        p->normal[1] = normal[1] / length;
        p->normal[2] = normal[0] / length * sinf(a);
        glm_vec4_copy((vec4){-sinf(a), 0.0f, cosf(a), 1.0f}, p->tangent);
        glm_vec4_one(p->color);
        p->texCoord[0] = (float)k / (float)around;
        p->texCoord[1] = along + (end ? hypotf(line[i + 1][0] - line[i][0],
                                               line[i + 1][1] - line[i][1]) : 0.0f);
        for (int c = 0; c < 3; ++c) {
          meta.aabbMin[c] = fminf(meta.aabbMin[c], p->pos[c]);
          meta.aabbMax[c] = fmaxf(meta.aabbMax[c], p->pos[c]);
        }
      }
    }
    along = v[(i * 2 + 1) * (around + 1)].texCoord[1];
    for (uint32_t k = 0; k < around; ++k) {
      const uint32_t a = (uint32_t)(i * 2) * (around + 1) + k, up = a + around + 1;
      if (line[i][0] > 0.0f) {
        const uint32_t t[3] = {a, up, a + 1};
        memcpy(&index[n], t, sizeof(t));
        n += 3;
      }
      if (line[i + 1][0] > 0.0f) {
        const uint32_t t[3] = {a + 1, up, up + 1};
        memcpy(&index[n], t, sizeof(t));
        n += 3;
      }
    }
  }
  meta.vertexCount = (uint32_t)corners;
  meta.indexCount = n;
  const bool ok = facing && obs_renderer_restore_static_mesh(scene, "Turned", &meta, v, index);
  free(facing);
  free(v);
  free(index);
  return ok ? scene->meshes.count - 1 : SIZE_MAX;
}

size_t obs_build_crates(const char *name, const ObsCrate *crates, size_t count, float roughness) {
  Vertex *v = count ? calloc(24 * count, sizeof(*v)) : NULL;
  uint32_t *index = count ? malloc(36 * count * sizeof(*index)) : NULL;
  Mesh meta = obs_build_mesh_defaults();
  meta.vertexCount = 24 * (uint32_t)count;
  meta.indexCount = 36 * (uint32_t)count;
  meta.roughnessFactor = roughness;
  glm_vec3_fill(meta.aabbMin, FLT_MAX);
  glm_vec3_fill(meta.aabbMax, -FLT_MAX);
  for (size_t i = 0; v && index && i < count; ++i)
    for (int face = 0; face < 6; ++face) {
      const int n = face / 2, s = (n + 1) % 3, t = (n + 2) % 3;
      const float sign = face % 2 ? 1.0f : -1.0f;
      const uint32_t base = (uint32_t)(24 * i) + 4 * (uint32_t)face;
      for (int k = 0; k < 4; ++k) {
        Vertex *p = &v[base + (uint32_t)k];
        p->normal[n] = sign;
        p->tangent[s] = 1.0f;
        p->tangent[3] = sign;
        p->pos[n] = crates[i].center[n] + 0.5f * sign * crates[i].size[n];
        p->pos[s] = crates[i].center[s] + (k == 1 || k == 2 ? 0.5f : -0.5f) * crates[i].size[s];
        p->pos[t] = crates[i].center[t] + (k >= 2 ? 0.5f : -0.5f) * crates[i].size[t];
        for (int a = 0; a < 3; ++a)
          p->color[a] = crates[i].color[a] * crates[i].color[a]; /* swatches are perceptual */
        p->color[3] = 1.0f;
        glm_vec3_minv(meta.aabbMin, p->pos, meta.aabbMin);
        glm_vec3_maxv(meta.aabbMax, p->pos, meta.aabbMax);
      }
      static const uint32_t out[6] = {0, 1, 2, 0, 2, 3}, in[6] = {0, 2, 1, 0, 3, 2};
      for (int k = 0; k < 6; ++k)
        index[36 * i + 6 * (size_t)face + (size_t)k] = base + (sign > 0.0f ? out[k] : in[k]);
    }
  const bool ok = v && index && obs_renderer_restore_static_mesh(scene, name, &meta, v, index);
  free(v);
  free(index);
  return ok ? scene->meshes.count - 1 : SIZE_MAX;
}

size_t obs_build_triangles(const char *name, const float (*points)[3], size_t count, const float color[3],
                           float roughness) {
  count -= count % 3;
  Vertex *v = count ? calloc(count, sizeof(*v)) : NULL;
  uint32_t *index = count ? malloc(count * sizeof(*index)) : NULL;
  Mesh meta = obs_build_mesh_defaults();
  meta.vertexCount = meta.indexCount = (uint32_t)count;
  glm_vec3_copy((float *)color, meta.baseColorFactor);
  meta.roughnessFactor = roughness;
  glm_vec3_fill(meta.aabbMin, FLT_MAX);
  glm_vec3_fill(meta.aabbMax, -FLT_MAX);
  for (size_t i = 0; v && index && i < count; ++i) {
    const float(*t)[3] = &points[i - i % 3];
    vec3 a, b, normal, along;
    glm_vec3_sub((float *)t[1], (float *)t[0], a);
    glm_vec3_sub((float *)t[2], (float *)t[0], b);
    glm_vec3_crossn(a, b, normal);
    glm_vec3_normalize_to(a, along);
    glm_vec3_copy((float *)points[i], v[i].pos);
    glm_vec3_copy(normal, v[i].normal);
    glm_vec4_copy((vec4){along[0], along[1], along[2], 1.0f}, v[i].tangent);
    glm_vec4_one(v[i].color);
    glm_vec3_minv(meta.aabbMin, v[i].pos, meta.aabbMin);
    glm_vec3_maxv(meta.aabbMax, v[i].pos, meta.aabbMax);
    index[i] = (uint32_t)i;
  }
  const bool ok = v && index && obs_renderer_restore_static_mesh(scene, name, &meta, v, index);
  free(v);
  free(index);
  return ok ? scene->meshes.count - 1 : SIZE_MAX;
}

size_t obs_build_prism(const float (*outline)[2], size_t count, float tall, const float color[3], float roughness) {
  float points[12 * 32][3];
  size_t n = 0;
  if (count < 3 || count > 32)
    return SIZE_MAX;
#define PUT(i, y) memcpy(points[n++], (float[]){outline[i][0], y, outline[i][1]}, sizeof(points[0]))
  for (size_t i = 0; i < count; ++i) {
    const size_t k = (i + 1) % count;
    PUT(i, 0); PUT(k, tall); PUT(k, 0);
    PUT(i, 0); PUT(i, tall); PUT(k, tall);
    if (i && k) {
      PUT(0, tall); PUT(k, tall); PUT(i, tall);
      PUT(0, 0); PUT(i, 0); PUT(k, 0);
    }
  }
#undef PUT
  return obs_build_triangles("Prism", points, n, color, roughness);
}

size_t obs_build_ball(const float at[3], float radius, const float color[3], float roughness) {
  static float line[17][2];
  for (int k = 0; k < 17; ++k) {
    const float a = GLM_PIf * ((float)k / 16.0f - 0.5f);
    line[k][0] = k % 16 ? radius * cosf(a) : 0.0f;
    line[k][1] = radius * sinf(a);
  }
  const size_t mesh = obs_build_lathe(line, 17, 28);
  if (mesh == SIZE_MAX)
    return mesh;
  Mesh *m = &scene->meshes.items[mesh];
  glm_vec3_copy((float *)color, m->baseColorFactor);
  m->roughnessFactor = roughness;
  glm_translate_make(m->model, (float *)at);
  glm_mat4_copy(m->model, m->local_transform);
  return mesh;
}

size_t obs_build_layers(size_t mesh, float lacquer, float brushed, float translucent) {
  if (mesh < scene->meshes.count) {
    scene->meshes.items[mesh].clearcoat = lacquer;
    scene->meshes.items[mesh].anisotropy = brushed;
    scene->meshes.items[mesh].translucency = translucent;
  }
  return mesh;
}

/* Far behind those the loader hands out one after the other. */
#define GRAIN_WEIGHTS 260000

size_t obs_build_grains(const float (*lies)[2], size_t count, size_t figures, const float at[3], float side,
                        float size, const float *weights) {
  float(*points)[3] = malloc(3 * count * sizeof(*points));
  MorphDelta *moves = calloc(3 * count * figures, sizeof(*moves));
  MorphData *morph = calloc(1, sizeof(*morph));
  float *now = malloc(figures * sizeof(*now));
  size_t mesh = SIZE_MAX;
  if (points && moves && morph && now) {
    for (size_t i = 0; i < count; ++i)
      for (int k = 0; k < 3; ++k) {
        const float a = 2.39996f * (float)i - 2.0943951f * (float)k, r = size * (0.6f + 0.4f * hash2((uint32_t)i, 1, 5));
        memcpy(points[3 * i + (size_t)k], (float[]){at[0] + side * lies[i][0] + r * cosf(a), at[1], at[2] + side * lies[i][1] + r * sinf(a)}, sizeof(points[0]));
        for (size_t f = 0; f < figures; ++f) {
          const float *to = lies[(f + 1) * count + i];
          moves[(3 * i + (size_t)k) * figures + f].pos_delta[0] = side * (to[0] - lies[i][0]);
          moves[(3 * i + (size_t)k) * figures + f].pos_delta[2] = side * (to[1] - lies[i][1]);
        }
      }
    mesh = obs_build_triangles("Sand", (const float (*)[3])points, 3 * count, (float[]){0.86f, 0.80f, 0.68f}, 0.9f);
    const uint32_t first = mesh == SIZE_MAX ? UINT32_MAX : megaMorphBufferAllocate(&context, moves, (uint32_t)(3 * count * figures));
    if (first != UINT32_MAX) {
      Mesh *m = &scene->meshes.items[mesh];
      memcpy(now, weights, figures * sizeof(*now));
      *morph = (MorphData){now, figures};
      m->morph_data = morph;
      m->morphDeltaOffset = (int)first;
      m->morphWeightOffset = GRAIN_WEIGHTS;
      m->morphCount = (int)figures;
      now = NULL;
      morph = NULL;
    }
  }
  free(points);
  free(moves);
  free(morph);
  free(now);
  return mesh;
}

size_t obs_build_glow(size_t mesh, const float color[3], float strength) {
  if (mesh < scene->meshes.count) {
    memcpy(scene->meshes.items[mesh].emissiveFactor, color, 3 * sizeof(float));
    scene->meshes.items[mesh].emissiveStrength = strength;
  }
  return mesh;
}

void obs_build_shine(size_t mesh, const float color[3], float strength) {
  if (mesh >= scene->meshes.count)
    return;
  const Mesh *m = &scene->meshes.items[mesh];
  float off = fabsf(m->emissiveStrength - strength);
  for (int a = 0; a < 3; ++a)
    off = fmaxf(off, fabsf(m->emissiveFactor[a] - color[a]) * fmaxf(strength, 0.02f));
  if (off < 0.004f + 0.006f * strength && (strength > 0.0f || m->emissiveStrength == 0.0f))
    return;
  (void)obs_build_glow(mesh, color, strength);
  markMeshDirty(&context, (uint32_t)mesh);
}

void obs_build_move(size_t mesh, mat4 model) {
  if (mesh >= scene->meshes.count || !memcmp(scene->meshes.items[mesh].model, model, sizeof(mat4)))
    return;
  glm_mat4_copy(model, scene->meshes.items[mesh].model);
  glm_mat4_copy(model, scene->meshes.items[mesh].local_transform);
  markMeshDirty(&context, (uint32_t)mesh);
}

size_t obs_build_text(const char *text, mat4 frame, float tall, const float color[3], float glow) {
  ObsTextShape shape = {0};
  size_t mesh = SIZE_MAX;
  if (obs_text_shape("sans", text, &shape) && shape.count) {
    mat4 model;
    glm_mat4_copy(frame, model);
    glm_scale_uni(model, tall);
    const int at = obs_mesh_flat(text, (vec2 const *)shape.points, shape.count, model,
                                 (vec4){color[0], color[1], color[2], 1.0f}, -1);
    if (at >= 0)
      mesh = obs_build_glow((size_t)at, color, glow);
  }
  obs_text_shape_free(&shape);
  return mesh;
}

void obs_build_dim(float dim) { build.dim = dim; }
void obs_build_occluder(const float min[3], const float max[3],
                        const float color[3], ObsSurface surface) {
  if (build.box_count >= MAX_BOXES) {
    fprintf(stderr, "[Museum] too many boxes; some will not cast shade\n");
    return;
  }
  ObsSkyBox *sky = &build.boxes[build.box_count];
  ObsAcousticBox *ear = &build.acoustic[build.box_count++];
  for (int a = 0; a < 3; ++a) {
    sky->min[a] = ear->min[a] = min[a];
    sky->max[a] = ear->max[a] = max[a];
    sky->albedo[a] = color[a] * (1.0f - build.dim);
  }
  ear->surface = surface;
}

size_t obs_build_solid(const float min[3], const float max[3],
                       const float color[3], float roughness, ObsFinish finish,
                       ObsSurface surface) {
  float center[3], size[3], half[3];
  for (int a = 0; a < 3; ++a) {
    center[a] = (min[a] + max[a]) / 2;
    half[a] = (max[a] - min[a]) / 2;
    size[a] = 2 * half[a] + 0.010f; /* overlap neighbours: no hairline gaps */
  }
  obs_build_occluder(min, max, color, surface);
  const size_t at = obs_build_box(center, size, NULL, color, roughness, finish);
  if (at != SIZE_MAX)
    physics_mesh_attach_box(&scene->meshes.items[at], half, surface);
  return at;
}

void obs_build_acoustics(void) {
  obs_spatial_set_world(build.acoustic, (uint32_t)build.box_count);
}

/// Interior light

static size_t probe_values(size_t light) {
  const uint32_t *n = build.grids[light].size;
  return (size_t)n[0] * n[1] * n[2] * 4;
}

static uint64_t fnv(uint64_t hash, const void *data, size_t size) {
  const uint8_t *p = data;
  for (size_t i = 0; i < size; ++i)
    hash = (hash ^ p[i]) * 1099511628211ull;
  return hash;
}

/* Only what stands near a grid can shade it. */
static size_t boxes_near(size_t light, ObsSkyBox *near) {
  const ObsSkyGrid *g = &build.grids[light];
  size_t n = 0;
  for (size_t i = 0; i < build.box_count; ++i) {
    bool close = true;
    for (int a = 0; a < 3; ++a)
      close = close && build.boxes[i].max[a] > g->origin[a] - 60.0f &&
              build.boxes[i].min[a] < g->origin[a] + g->cell * (float)g->size[a] + 60.0f;
    if (close)
      near[n++] = build.boxes[i];
  }
  return n;
}

static bool cache_path(size_t light, const ObsSkyBox *near, size_t boxes, char *out, size_t size,
                       uint64_t *key) {
  const char *home = getenv("HOME");
  if (!home)
    return false;
  *key = fnv(14695981039346656037ull, "sky1", 4);
  *key = fnv(*key, &build.grids[light], sizeof(build.grids[light]));
  *key = fnv(*key, &build.lights[light], sizeof(build.lights[light]));
  *key = fnv(*key, near, boxes * sizeof(*near));
  char dir[512];
  snprintf(dir, sizeof(dir), "%s/.cache/obsidian", home);
  mkdir(dir, 0777);
  return snprintf(out, size, "%s/museum-light-%zu.bin", dir, light) < (int)size;
}

/* Half floats keep a bake to a few megabytes. The key sits in the header, so
 * a changed building simply overwrites its four files. */
static bool cache_read(const char *path, uint64_t key, size_t n, float *a, float *b) {
  FILE *f = obs_cache_open(path);
  if (!f)
    return false;
  uint64_t stored = 0;
  _Float16 *half = malloc(2 * n * sizeof(*half));
  const bool ok = half && fread(&stored, sizeof(stored), 1, f) == 1 &&
                  stored == key && fread(half, sizeof(*half), 2 * n, f) == 2 * n;
  for (size_t i = 0; ok && i < n; ++i) {
    a[i] = (float)half[i];
    b[i] = (float)half[n + i];
  }
  free(half);
  fclose(f);
  return ok;
}

static void cache_write(const char *path, uint64_t key, size_t n, const float *a,
                        const float *b) {
  char temporary[640];
  snprintf(temporary, sizeof(temporary), "%s.part", path);
  FILE *f = fopen(temporary, "wb");
  _Float16 *half = f ? malloc(2 * n * sizeof(*half)) : NULL;
  bool ok = half != NULL;
  for (size_t i = 0; ok && i < n; ++i) {
    half[i] = (_Float16)a[i];
    half[n + i] = (_Float16)b[i];
  }
  ok = ok && fwrite(&key, sizeof(key), 1, f) == 1 &&
       fwrite(half, sizeof(*half), 2 * n, f) == 2 * n;
  free(half);
  if (f)
    ok = fclose(f) == 0 && ok;
  if (!ok || rename(temporary, path) != 0)
    remove(temporary);
}

static bool bake_light(size_t i) {
  const size_t n = probe_values(i);
  ObsSkyBox *near = malloc((build.box_count + 1) * sizeof(*near));
  if (!near)
    return false;
  const size_t boxes = boxes_near(i, near);
  char path[600];
  uint64_t key = 0;
  const bool cached = cache_path(i, near, boxes, path, sizeof(path), &key);
  float *visibility = build.visibility[i] = malloc(n * sizeof(float));
  float *bounce = build.bounce[i] = malloc(n * sizeof(float));
  bool ok = visibility && bounce;
  if (ok && (!cached || !cache_read(path, key, n, visibility, bounce))) {
    ok = obs_sky_volume_bake(&build.grids[i], near, boxes, &build.lights[i], visibility, bounce);
    if (ok && cached)
      cache_write(path, key, n, visibility, bounce);
  }
  free(near);
  if (ok)
    atomic_store(&build.baked[i], true);
  return ok;
}

static void *bake_rest(void *data) {
  (void)data;
  bool tried[MAX_LIGHTS] = {true};
  while (!atomic_load(&build.cancel)) {
    /* What somebody stands in and waits for comes first. */
    size_t next = atomic_load(&build.wanted);
    for (size_t i = 1; (next >= build.light_count || tried[next]) && i < build.light_count; ++i)
      if (!tried[i])
        next = i;
    if (next >= build.light_count || tried[next])
      break;
    tried[next] = true;
    (void)bake_light(next);
  }
  return NULL;
}

bool obs_build_ambient(const ObsSkyGrid *grids, const ObsSkyLight *lights,
                       size_t count) {
  if (!grids || !lights || !count || count > MAX_LIGHTS)
    return false;
  memcpy(build.grids, grids, count * sizeof(*grids));
  build.light_count = count;
  memcpy(build.lights, lights, count * sizeof(*lights));
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  if (!bake_light(0) || !obs_build_ambient_show(0, 0))
    return false;
  clock_gettime(CLOCK_MONOTONIC, &to);
  printf("[Museum] ambient volume ready in %.0f ms (%zu boxes)\n",
         (double)(to.tv_sec - from.tv_sec) * 1e3 +
             (double)(to.tv_nsec - from.tv_nsec) / 1e6, build.box_count);
  build.working = pthread_create(&build.worker, NULL, bake_rest, NULL) == 0;
  return true;
}

bool obs_build_ambient_show(size_t index, uint32_t slot) {
  if (index >= build.light_count)
    return false;
  if (!atomic_load(&build.baked[index])) {
    atomic_store(&build.wanted, index);
    return false;
  }
  return obs_sky_volume_upload(&context, slot, &build.grids[index], build.visibility[index],
                               build.bounce[index]);
}

void obs_build_shutdown(void) {
  atomic_store(&build.cancel, true);
  if (build.working)
    pthread_join(build.worker, NULL);
  for (size_t i = 0; i < MAX_LIGHTS; ++i) {
    free(build.visibility[i]);
    free(build.bounce[i]);
  }
  memset(&build, 0, sizeof(build));
}

/// Export

ObsFinish obs_build_finish_of(const Mesh *mesh) {
  for (int f = 1; f < OBS_FINISH_COUNT; ++f)
    if (mesh->textureIndex >= 0 && mesh->textureIndex == build.finish[f].color)
      return (ObsFinish)f;
  return OBS_FINISH_PLAIN;
}

static bool write_half(FILE *f, const float *values, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    const _Float16 half = (_Float16)values[i];
    if (fwrite(&half, sizeof(half), 1, f) != 1)
      return false;
  }
  return true;
}

bool obs_build_export(FILE *json, const char *dir) {
  if (build.working) {
    pthread_join(build.worker, NULL);
    build.working = false;
  }
  fprintf(json, "\"grid\":{\"min\":[%g,%g,%g],\"cell\":%g,\"size\":[%u,%u,%u]},\n",
          (double)build.grids[0].origin[0], (double)build.grids[0].origin[1],
          (double)build.grids[0].origin[2], (double)build.grids[0].cell, build.grids[0].size[0],
          build.grids[0].size[1], build.grids[0].size[2]);
  fputs("\"boxes\":[", json);
  for (size_t i = 0; i < build.box_count; ++i) {
    const ObsSkyBox *b = &build.boxes[i];
    fprintf(json, "%s[%g,%g,%g,%g,%g,%g]", i ? "," : "", (double)b->min[0],
            (double)b->min[1], (double)b->min[2], (double)b->max[0],
            (double)b->max[1], (double)b->max[2]);
  }
  fputs("],\n", json);
  char path[1024];
  snprintf(path, sizeof(path), "%s/finishes.rgba", dir);
  FILE *f = fopen(path, "wb");
  uint8_t *pixels = malloc((size_t)TILE * TILE * 4);
  bool ok = f && pixels;
  for (int finish = 1; ok && finish < OBS_FINISH_COUNT; ++finish) {
    FinishJob job = {(ObsFinish)finish, malloc(TILE * TILE * sizeof(Texel))};
    compute_finish(&job);
    ok = job.texels != NULL;
    for (int map = 0; ok && map < 3; ++map) {
      finish_pixels(job.texels, map, pixels);
      ok = fwrite(pixels, 4, (size_t)TILE * TILE, f) == (size_t)TILE * TILE;
    }
    free(job.texels);
  }
  free(pixels);
  if (f)
    ok = fclose(f) == 0 && ok;
  snprintf(path, sizeof(path), "%s/light.f16", dir);
  f = fopen(path, "wb");
  const size_t n = probe_values(0);
  ok = ok && f && build.light_count && write_half(f, build.visibility[0], n);
  /* Only the lights of the museum itself: they share its grid. */
  for (size_t i = 0; ok && i < build.light_count && probe_values(i) == n; ++i)
    ok = atomic_load(&build.baked[i]) && write_half(f, build.bounce[i], n);
  return f && fclose(f) == 0 && ok;
}
