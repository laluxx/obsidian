/// museum_matter — what things in the scene are made of, as far as ears can tell
#include "museum_matter.h"
#include "gltf_average.h"
#include "physics.h"
#include "scene.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

#define MODELS 64
#define PANEL 1.2f /* metres; anything longer is part of a building */

static struct {
  struct {
    uint32_t body_id;
    const char *path;
    float size[3];
    ObsSurface feels;
    ObsPbr look;
    atomic_bool known;
  } models[MODELS];
  size_t count;
  pthread_t worker;
  bool working;
  atomic_bool quit;
} matter;

/// Meshes

static float side(const Mesh *m, int axis) {
  return fabsf(m->aabbMax[axis] - m->aabbMin[axis]) *
         glm_vec3_norm((float *)m->model[axis]);
}

static int by_size(const void *a, const void *b) {
  const float x = *(const float *)a, y = *(const float *)b;
  return (x < y) - (x > y);
}

ObsBody obs_matter_of_mesh(const Mesh *m, ObsSurface hint) {
  const ObsPbr look = {
      .color = {m->baseColorFactor[0], m->baseColorFactor[1], m->baseColorFactor[2]},
      .metallic = m->metallicFactor,
      .roughness = m->roughnessFactor,
      .transmission = m->transmissionFactor,
      .ior = m->ior};
  /* "Stone" is also what untagged bodies say; polish tells porcelain apart. */
  if (hint == OBS_SURFACE_STONE && look.roughness < 0.3f)
    hint = OBS_SURFACE_COUNT;
  ObsBody body = {.matter = obs_matter_from_pbr(&look, hint),
                  .size = {side(m, 0), side(m, 1), side(m, 2)}};
  qsort(body.size, 3, sizeof(float), by_size);
  if (body.size[0] > PANEL) {
    const ObsSurface kind = look.metallic > 0.5f       ? OBS_SURFACE_METAL
                            : look.transmission > 0.5f ? OBS_SURFACE_GLASS
                                                       : hint;
    ObsBody panel = obs_ground_body(kind);
    qsort(panel.size, 3, sizeof(float), by_size);
    for (int a = 0; a < 3; ++a)
      body.size[a] = fminf(body.size[a], panel.size[a]);
    body.damping = panel.damping;
  } else {
    /* Loose things are mostly hollow, and rest on something. */
    body.wall = body.size[2] > 0.45f * body.size[1] ? 0.06f * body.size[2] : 0.0f;
    body.damping = 7.0f;
  }
  return body;
}

/// Models

void obs_matter_add_model(uint32_t body_id, const char *path, const float size[3],
                          ObsSurface feels) {
  if (!body_id || matter.working || matter.count == MODELS)
    return;
  const size_t i = matter.count++;
  matter.models[i].body_id = body_id;
  matter.models[i].path = path;
  /* An untold exhibit is judged by eye, not taken for stone. */
  matter.models[i].feels = feels == OBS_SURFACE_STONE ? OBS_SURFACE_COUNT : feels;
  memcpy(matter.models[i].size, size, sizeof(matter.models[i].size));
  matter.models[i].look = (ObsPbr){.color = {0.6f, 0.6f, 0.6f}, .roughness = 0.4f};
  atomic_store(&matter.models[i].known, false);
}

static void *measure(void *unused) {
  (void)unused;
  for (size_t i = 0; i < matter.count && !atomic_load(&matter.quit); ++i) {
    ObsGltfAverage mean;
    if (!obs_gltf_average(matter.models[i].path, &mean))
      continue;
    matter.models[i].look = (ObsPbr){
        .color = {mean.color[0], mean.color[1], mean.color[2]},
        .metallic = mean.metallic,
        .roughness = mean.roughness,
        .transmission = mean.transmission,
        .ior = mean.ior};
    atomic_store(&matter.models[i].known, true);
  }
  return NULL;
}

void obs_matter_measure(void) {
  if (!matter.working && matter.count)
    matter.working = !pthread_create(&matter.worker, NULL, measure, NULL);
}

void obs_matter_shutdown(void) {
  atomic_store(&matter.quit, true);
  if (matter.working)
    pthread_join(matter.worker, NULL);
  memset(&matter, 0, sizeof(matter));
}

/// Touch

ObsGround obs_matter_touched(const float from[3], const float toward[3], float reach) {
  uint32_t id = 0;
  ObsSurface surface = OBS_SURFACE_STONE;
  if (!physics_raycast_body(from, toward, reach, &id, &surface) || !id)
    return obs_foley_ground(surface);
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    if (m->physics_body_id == id)
      return (ObsGround){obs_matter_of_mesh(m, surface), surface};
  }
  for (size_t i = 0; i < matter.count; ++i) {
    if (matter.models[i].body_id != id)
      continue;
    const float *s = matter.models[i].size;
    const float least = fminf(fminf(s[0], s[1]), s[2]);
    const ObsPbr plain = {.color = {0.6f, 0.6f, 0.6f}, .roughness = 0.4f};
    const ObsPbr *look = atomic_load(&matter.models[i].known) ? &matter.models[i].look
                                                              : &plain;
    const ObsMatter of = obs_matter_from_pbr(look, matter.models[i].feels);
    if (fmaxf(fmaxf(s[0], s[1]), s[2]) > 2.0f) /* one panel of a big thing */
      return (ObsGround){{of, {0.80f, 0.50f, 0.0025f}, 0.0f, 14.0f}, OBS_SURFACE_COUNT};
    return (ObsGround){{of, {s[0], s[1], s[2]}, 0.05f * least, 9.0f}, OBS_SURFACE_COUNT};
  }
  return obs_foley_ground(surface);
}
