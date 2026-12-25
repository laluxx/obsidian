/// shatter — what breaks, what never does, and what is left afterwards
#include "camera.h"
#include "context.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "shatter.h"
#include "vulkan_setup.h"
#include "window.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int s_failed;

static void expect(bool ok, const char *what, double got) {
  printf("%s %-62s %g\n", ok ? "ok  " : "FAIL", what, got);
  s_failed += !ok;
}

/// Scene

static Mesh *at(size_t i) { return &scene->meshes.items[i]; }

static size_t box(vec3 where, vec3 size, float mass) {
  cube((vec3){0, 0, 0}, 1.0f, (Color){1, 1, 1, 1});
  const size_t i = scene->meshes.count - 1;
  Mesh *m = at(i);
  glm_translate_make(m->model, where);
  glm_scale(m->model, size);
  glm_mat4_copy(m->model, m->local_transform);
  m->collider_type = 1;
  m->mass = mass;
  m->friction = 0.6f;
  if (!physics_rebuild_mesh(m))
    exit(EXIT_FAILURE);
  return i;
}

static size_t ball(vec3 where, float radius, float mass) {
  uv_sphere((vec3){0, 0, 0}, radius, 24, 32, (Color){1, 1, 1, 1});
  const size_t i = scene->meshes.count - 1;
  Mesh *m = at(i);
  glm_translate_make(m->model, where);
  glm_mat4_copy(m->model, m->local_transform);
  m->collider_type = 2;
  m->mass = mass;
  if (!physics_rebuild_mesh(m))
    exit(EXIT_FAILURE);
  return i;
}

static void glass(size_t i) {
  at(i)->transmissionFactor = 1.0f;
  at(i)->roughnessFactor = 0.05f;
  at(i)->ior = 1.5f;
  (void)physics_mesh_set_surface(at(i), OBS_SURFACE_GLASS);
}

static size_t shards(uint32_t of) {
  size_t n = 0;
  for (size_t i = 0; i < scene->meshes.count; ++i)
    n += of ? at(i)->shard_of == of
            : at(i)->shard_of != 0 && at(i)->shard_of != UINT32_MAX;
  return n;
}

static void run(int frames) {
  for (int i = 0; i < frames; ++i) {
    physics_step(1.0f / 60.0f);
    obs_shatter_update();
  }
}

static void throw_at(size_t b, vec3 from, vec3 velocity) {
  Mesh *m = at(b);
  glm_translate_make(m->model, from);
  glm_mat4_copy(m->model, m->local_transform);
  (void)physics_rebuild_mesh(m);
  (void)physics_mesh_set_velocity(m, false, velocity);
}

int main(void) {
  obs_set_editor_enabled(false);
  if (!obs_headless_init(64, 64, true))
    return EXIT_FAILURE;
  physics_init();
  if (!physics_is_initialized())
    return EXIT_FAILURE;
  (void)box((vec3){0, -0.5f, 0}, (vec3){60, 1, 60}, 0.0f);

  /* Invincible is what everything is until told otherwise. */
  const size_t wall = box((vec3){0, 1, 0}, (vec3){2, 2, 0.02f}, 0.0f);
  const size_t iron = ball((vec3){0, 1, 5}, 0.3f, 900.0f);
  glass(wall);
  throw_at(iron, (vec3){0, 1, 3}, (vec3){0, 0, -60});
  float v[3];
  run(6);
  expect(!at(wall)->broken && at(wall)->visible, "a 900 kg ball at 60 m/s leaves it whole", 0);
  (void)physics_mesh_get_velocity(at(iron), false, v);
  expect(v[2] > -1.0f, "and is stopped by it", v[2]);
  expect(!shards(0), "no shards", (double)shards(0));

  /* The same pane, now of real glass. */
  const ObsBody body = obs_shatter_body(at(wall));
  const float toughness = obs_body_toughness(&body);
  at(wall)->toughness = toughness;
  const size_t light = ball((vec3){5, 1, 5}, 0.05f, 0.05f);
  throw_at(light, (vec3){0, 1, 1}, (vec3){0, 0, -6});
  run(30);
  expect(!at(wall)->broken, "too soft a blow does nothing (J needed)", toughness);
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  expect(obs_shatter_prepare(wall, 40), "pieces are cut beforehand", 0);
  clock_gettime(CLOCK_MONOTONIC, &to);
  const double cut = (double)(to.tv_sec - from.tv_sec) * 1e3 +
                     (double)(to.tv_nsec - from.tv_nsec) / 1e6;
  throw_at(iron, (vec3){0, 1, 1.5f}, (vec3){0, 0, -20});
  double worst = 0.0;
  for (int i = 0; i < 12; ++i) {
    physics_step(1.0f / 60.0f);
    clock_gettime(CLOCK_MONOTONIC, &from);
    obs_shatter_update();
    clock_gettime(CLOCK_MONOTONIC, &to);
    worst = fmax(worst, (double)(to.tv_sec - from.tv_sec) * 1e3 +
                            (double)(to.tv_nsec - from.tv_nsec) / 1e6);
  }
  expect(at(wall)->broken && !at(wall)->visible, "a hard one breaks it", 0);
  expect(!physics_mesh_is_present(at(wall)), "and nothing stands in the way any more", 0);
  (void)physics_mesh_get_velocity(at(iron), false, v);
  expect(v[2] < -15.0f, "the ball goes on, a little slower", v[2]);
  const size_t pieces = shards(at(wall)->broken);
  expect(pieces >= 20 && pieces <= 40, "into pieces", (double)pieces);
  float mass = 0.0f;
  for (size_t i = 0; i < scene->meshes.count; ++i)
    if (at(i)->shard_of == at(wall)->broken)
      mass += at(i)->mass;
  const float weighs = obs_body_mass(&body);
  expect(fabsf(mass / weighs - 1.0f) < 0.06f, "that weigh what the whole did (kg)", mass);
  ObsShatterEvent event;
  const bool told = obs_shatter_poll(&event);
  expect(told && event.count > 0 && event.energy > event.toughness,
         "it is told once, with its energy (J)", event.energy);
  expect(!obs_shatter_poll(&event), "and only once", 0);
  run(240);
  int lost = 0, wild = 0;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    if (at(i)->shard_of != at(wall)->broken)
      continue;
    lost += at(i)->model[3][1] < -0.05f || !isfinite(at(i)->model[3][1]);
    wild += glm_vec3_norm(at(i)->model[3]) > 28.0f;
  }
  expect(!lost, "no shard falls through the floor", lost);
  expect(!wild, "or is flung away", wild);
  printf("     cut in %.1f ms, broken in %.2f ms\n", cut, worst);
  expect(worst < 8.0, "breaking takes less than half a frame (ms)", worst);

  /* Whole again, as often as one likes, without taking more memory. */
  const uint32_t last = at(wall)->broken;
  expect(obs_shatter_mend(wall) && !at(wall)->broken && at(wall)->visible, "mended", 0);
  expect(!shards(last) && physics_mesh_is_present(at(wall)), "shards gone, body back", 0);
  const size_t meshes = scene->meshes.count;
  for (int i = 0; i < 20; ++i)
    if (!obs_shatter(wall, NULL, (float[]){0, 0, -4}) || !obs_shatter_mend(wall))
      ++s_failed;
  expect(scene->meshes.count == meshes, "twenty more breaks make no new meshes",
         (double)(scene->meshes.count - meshes));
  expect(!obs_shatter_mend(wall), "what is whole cannot be mended", 0);
  while (obs_shatter_poll(&event)) {}

  /* Falling: from the table it holds, from the roof it does not. */
  const size_t cup = box((vec3){10, 0.25f, 0}, (vec3){0.1f, 0.1f, 0.1f}, 0.4f);
  at(cup)->toughness = 1.5f;
  run(60);
  expect(!at(cup)->broken, "a cup survives a fall of 20 cm", 0);
  throw_at(cup, (vec3){10, 3, 0}, (vec3){0, 0, 0});
  run(90);
  expect(at(cup)->broken, "but not one of 3 m", 0);
  (void)obs_shatter_mend(cup);
  physics_mesh_set_present(at(cup), false);

  /* Weight, handed down through whatever lies in between. */
  const size_t shelf = box((vec3){-10, 1.0f, 0}, (vec3){0.9f, 0.006f, 0.5f}, 0.0f);
  glass(shelf);
  const ObsBody sheet = obs_shatter_body(at(shelf));
  at(shelf)->toughness = obs_body_toughness(&sheet);
  const float carries = obs_body_strength(&sheet, at(shelf)->toughness) / 9.81f;
  int added = 0;
  for (; added < 12 && !at(shelf)->broken; ++added) {
    (void)box((vec3){-10, 1.08f + 0.1005f * (float)added, 0}, (vec3){0.2f, 0.1f, 0.2f}, 20.0f);
    run(20);
  }
  expect(added == (int)floorf(carries / 20.0f) + 1, "20 kg weights a glass shelf breaks under",
         added);
  printf("     it should carry %.0f kg\n", (double)carries);
  expect(!obs_shatter_press(shelf, 1e9f), "what is broken cannot be pressed", 0);

  /* Pressing. */
  const size_t block = box((vec3){-14, 1, 0}, (vec3){0.2f, 0.2f, 0.2f}, 0.0f);
  expect(!obs_shatter_press(block, 1e12f), "no force breaks the invincible", 0);
  const ObsBody lump = obs_shatter_body(at(block));
  at(block)->toughness = obs_body_toughness(&lump);
  const float limit = obs_body_strength(&lump, at(block)->toughness);
  expect(!obs_shatter_press(block, limit * 0.98f), "holds just below its strength (N)", limit);
  expect(obs_shatter_press(block, limit * 1.02f), "gives in just above", 0);

  /* Many at once stay within bounds: the oldest shards make room. */
  for (int i = 0; i < 30; ++i) {
    const size_t b = box((vec3){(float)i - 15.0f, 1, 12}, (vec3){0.3f, 0.3f, 0.3f}, 0.0f);
    if (!obs_shatter(b, NULL, NULL))
      ++s_failed;
  }
  expect(shards(0) <= 384, "shards lying about have a limit", (double)shards(0));
  clock_gettime(CLOCK_MONOTONIC, &from);
  run(60);
  clock_gettime(CLOCK_MONOTONIC, &to);
  printf("     %.2f ms a step with all of them moving\n",
         ((double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6) / 60);

  /* Bad questions. */
  expect(!obs_shatter(SIZE_MAX, NULL, NULL) && !obs_shatter_press(SIZE_MAX, 1) &&
             !obs_shatter_mend(SIZE_MAX) && !obs_shatter_prepare(SIZE_MAX, 4),
         "no such mesh", 0);
  obs_shatter_shutdown();
  physics_cleanup();
  cleanup(&context);
  printf("shatter: %s\n", s_failed ? "FAIL" : "PASS");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
