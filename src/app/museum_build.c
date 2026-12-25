/// museum_build — boxes, finishes and lighting volume of the museum building
#include "baked.h"
#include "museum_build.h"

#include "context.h"
#include "renderer.h"
#include "scene.h"
#include "sky_volume_gpu.h"
#include "spatial.h"
#include "vulkan_setup.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define MAX_BOXES 512
#define MAX_LIGHTS 6
#define TILE 512u
#define TILE_METRES 2.0f

static struct {
  ObsSkyBox boxes[MAX_BOXES];
  ObsAcousticBox acoustic[MAX_BOXES];
  size_t box_count;
  struct { int32_t color, normal, rough; } finish[OBS_FINISH_COUNT];

  ObsSkyGrid grid;
  ObsSkyLight lights[MAX_LIGHTS];
  size_t light_count;
  float *visibility[MAX_LIGHTS], *bounce[MAX_LIGHTS];
  atomic_bool baked[MAX_LIGHTS];
  atomic_bool cancel;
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
  case OBS_FINISH_STEEL: {
    const float brush = fbm(u, v, 2, 200, 101, 2);
    t.shade = 0.93f + 0.10f * brush;
    t.rough = 0.70f + 0.55f * brush;
    t.height = 0.00012f * brush;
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
    sky->albedo[a] = color[a];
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

static size_t probe_values(void) {
  return (size_t)build.grid.size[0] * build.grid.size[1] * build.grid.size[2] * 4;
}

static uint64_t fnv(uint64_t hash, const void *data, size_t size) {
  const uint8_t *p = data;
  for (size_t i = 0; i < size; ++i)
    hash = (hash ^ p[i]) * 1099511628211ull;
  return hash;
}

static bool cache_path(size_t light, char *out, size_t size, uint64_t *key) {
  const char *home = getenv("HOME");
  if (!home)
    return false;
  *key = fnv(14695981039346656037ull, "sky1", 4);
  *key = fnv(*key, &build.grid, sizeof(build.grid));
  *key = fnv(*key, &build.lights[light], sizeof(build.lights[light]));
  *key = fnv(*key, build.boxes, build.box_count * sizeof(build.boxes[0]));
  char dir[512];
  snprintf(dir, sizeof(dir), "%s/.cache/obsidian", home);
  mkdir(dir, 0777);
  return snprintf(out, size, "%s/museum-light-%zu.bin", dir, light) < (int)size;
}

/* Half floats keep a bake to a few megabytes. The key sits in the header, so
 * a changed building simply overwrites its four files. */
static bool cache_read(const char *path, uint64_t key, float *a, float *b) {
  FILE *f = obs_cache_open(path);
  if (!f)
    return false;
  const size_t n = probe_values();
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

static void cache_write(const char *path, uint64_t key, const float *a,
                        const float *b) {
  char temporary[640];
  snprintf(temporary, sizeof(temporary), "%s.part", path);
  FILE *f = fopen(temporary, "wb");
  const size_t n = probe_values();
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
  const size_t n = probe_values();
  char path[600];
  uint64_t key = 0;
  const bool cached = cache_path(i, path, sizeof(path), &key);
  build.visibility[i] = malloc(n * sizeof(float));
  build.bounce[i] = malloc(n * sizeof(float));
  if (!build.visibility[i] || !build.bounce[i])
    return false;
  if (!cached || !cache_read(path, key, build.visibility[i], build.bounce[i])) {
    if (!obs_sky_volume_bake(&build.grid, build.boxes, build.box_count,
                             &build.lights[i], build.visibility[i],
                             build.bounce[i]))
      return false;
    if (cached)
      cache_write(path, key, build.visibility[i], build.bounce[i]);
  }
  atomic_store(&build.baked[i], true);
  return true;
}

static void *bake_rest(void *data) {
  (void)data;
  for (size_t i = 1; i < build.light_count && !atomic_load(&build.cancel); ++i)
    (void)bake_light(i);
  return NULL;
}

bool obs_build_ambient(const ObsSkyGrid *grid, const ObsSkyLight *lights,
                       size_t count) {
  if (!grid || !lights || !count || count > MAX_LIGHTS)
    return false;
  build.grid = *grid;
  build.light_count = count;
  memcpy(build.lights, lights, count * sizeof(*lights));
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  if (!bake_light(0) || !obs_build_ambient_show(0))
    return false;
  clock_gettime(CLOCK_MONOTONIC, &to);
  printf("[Museum] ambient volume ready in %.0f ms (%zu boxes)\n",
         (double)(to.tv_sec - from.tv_sec) * 1e3 +
             (double)(to.tv_nsec - from.tv_nsec) / 1e6, build.box_count);
  build.working = pthread_create(&build.worker, NULL, bake_rest, NULL) == 0;
  return true;
}

bool obs_build_ambient_show(size_t index) {
  if (index >= build.light_count || !atomic_load(&build.baked[index]))
    return false;
  return obs_sky_volume_upload(&context, &build.grid, build.visibility[index],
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
          (double)build.grid.origin[0], (double)build.grid.origin[1],
          (double)build.grid.origin[2], (double)build.grid.cell, build.grid.size[0],
          build.grid.size[1], build.grid.size[2]);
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
  const size_t n = probe_values();
  ok = ok && f && build.light_count && write_half(f, build.visibility[0], n);
  for (size_t i = 0; ok && i < build.light_count; ++i)
    ok = atomic_load(&build.baked[i]) && write_half(f, build.bounce[i], n);
  return f && fclose(f) == 0 && ok;
}
