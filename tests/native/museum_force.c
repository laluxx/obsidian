/// museum_force — the hall where things break, used the way a visitor would
#include "camera.h"
#include "context.h"
#include "editor_frames.h"
#include "museum.h"
#include "physics.h"
#include "scene.h"
#include "scene_buffers.h"
#include "gltf_loader.h"
#include "shatter.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include "window.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int s_failed;
static float s_loudest;
static double s_slowest;
static int s_frame, s_when;

static void expect(bool ok, const char *what, double got) {
  printf("%s %-58s %-9.4g frame %d\n", ok ? "ok  " : "FAIL", what, got, s_frame);
  s_failed += !ok;
}

/// A visitor

static void step(bool click) {
  const ObsMuseumInput input = {.click = click};
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  animate_scene(scene, 0.0f);
  physics_step(1.0f / 60.0f);
  obs_shatter_update();
  obs_museum_update(&input, 1.0f / 60.0f);
  clock_gettime(CLOCK_MONOTONIC, &to);
  const double took = (double)(to.tv_sec - from.tv_sec) * 1e3 +
                      (double)(to.tv_nsec - from.tv_nsec) / 1e6;
  if (took > s_slowest && s_frame) { /* the first one still sets things up */
    s_slowest = took;
    s_when = s_frame;
  }
  ++s_frame;
  float mix[1600] = {0};
  obs_spatial_render(mix, 800);
  for (int i = 0; i < 1600; ++i) {
    if (!isfinite(mix[i]))
      exit(EXIT_FAILURE);
    s_loudest = fmaxf(s_loudest, fabsf(mix[i]));
  }
}

static void run(int frames) {
  while (frames--)
    step(false);
}

static void stand(vec3 feet, vec3 look) {
  const float dx = look[0] - feet[0], dz = look[2] - feet[2];
  obs_museum_place(feet, glm_deg(atan2f(dz, dx)),
                   glm_deg(atan2f(look[1] - feet[1] - 1.68f, hypotf(dx, dz))));
  run(2);
}

/* The button with this label that is nearest to where one stands. */
static void press(const char *label, int which) {
  for (int i = obs_museum_button_count() - 1; i >= 0; --i)
    if (!strcmp(obs_museum_button_label(i), label) && !which--) {
      obs_museum_press(i);
      return;
    }
  printf("FAIL no button is labelled %s\n", label);
  ++s_failed;
}

static int broken(void) {
  int n = 0;
  for (size_t i = 0; i < scene->meshes.count; ++i)
    n += scene->meshes.items[i].broken != 0;
  return n;
}

static const Mesh *near(vec3 at, float reach) {
  const Mesh *best = NULL;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    const float d = glm_vec3_distance((float *)m->model[3], at);
    if (m->visible && m->mass > 0.0f && !m->shard_of && d < reach) {
      reach = d;
      best = m;
    }
  }
  return best;
}

int main(void) {
  setenv("OBSIDIAN_AUDIO", "off", 1);
  obs_set_editor_enabled(false);
  if (!obs_headless_init(320, 180, true))
    return EXIT_FAILURE;
  init_free_type();
  if (!obs_museum_init())
    return EXIT_FAILURE;
  run(90);
  expect(broken() == 0, "everything is whole when one arrives, and stays so", broken());

  /* The arena: a soft ball, an iron one, and nothing gets through gold. */
  stand((vec3){-12.9f, -0.6f, 3.1f}, (vec3){-12.9f, 0.55f, 7.0f});
  s_loudest = 0.0f;
  step(true);
  run(40);
  expect(broken() == 1, "a ball thrown by hand breaks one pane", broken());
  expect(s_loudest > 0.02f, "and it is heard", s_loudest);
  press("Whole again", 0);
  expect(broken() == 0, "whole again", broken());
  press("Throw iron, fast", 0);
  step(true);
  run(40);
  expect(broken() == 4, "an iron one goes through all four", broken());
  press("Whole again", 0);
  press("Invincible", 1);
  step(true);
  run(40);
  expect(broken() == 0, "but through none that is invincible", broken());
  press("Invincible", 1);
  static const float row[5] = {3.62f, 4.61f, 5.60f, 6.59f, 7.58f};
  for (int i = 0; i < 5; ++i) {
    stand((vec3){-13.6f, -0.6f, row[i]}, (vec3){-17.05f, 0.75f, row[i]});
    step(true);
    run(50);
  }
  expect(broken() == 4, "iron breaks glass, china, timber and stone, not gold", broken());
  press("Whole again", 0);
  run(10);
  press("Let the big ball go", 0);
  run(110);
  expect(broken() >= 1, "the big ball breaks the slab under it", broken());
  press("Whole again", 0);
  press("Throw iron, fast", 0);
  run(30);
  expect(broken() == 0, "and all is mended", broken());

  /* A bottle: out of the machine, carried off, dropped. */
  stand((vec3){-18.45f, 0, -0.35f}, (vec3){-18.45f, 0.6f, -1.46f});
  press("Amber", 0);
  run(60);
  const Mesh *bottle = near((vec3){-18.75f, 0.62f, -1.46f}, 0.35f);
  expect(bottle && broken() == 0, "a bottle comes out, whole", bottle ? bottle->model[3][1] : -1);
  if (bottle) {
    const size_t which = (size_t)(bottle - scene->meshes.items);
    vec3 at;
    glm_vec3_copy((float *)bottle->model[3], at);
    stand((vec3){at[0], 0, -0.35f}, at);
    step(true); /* take it */
    run(30);
    for (int i = 0; i <= 60; ++i) { /* walk away with it */
      const float t = (float)i / 60.0f;
      const vec3 feet = {at[0] + (-15.0f - at[0]) * t, 0, -0.35f + 0.55f * t};
      stand((float *)feet, (vec3){feet[0] + 2.0f * (1 - t), 1.5f, feet[2] + 7.0f});
    }
    run(20);
    bottle = &scene->meshes.items[which];
    expect(glm_vec3_distance((float *)bottle->model[3], (vec3){-15.0f, 1.4f, 0.9f}) < 0.7f,
           "it comes along in one's hand", glm_vec3_distance((float *)bottle->model[3],
                                                          (vec3){-15.0f, 1.4f, 0.9f}));
    expect(!bottle->broken, "carefully", 0);
    step(true); /* throw it */
    run(90);
    expect(scene->meshes.items[which].broken, "and breaks when it is thrown", 0);
  }
  press("Steel", 0);
  run(5);
  const int before = broken();

  /* Glass under more and more weight. */
  int weights = 0;
  while (weights < 10 && broken() == before) {
    press("Add 20 kg", 0);
    run(25);
    ++weights;
  }
  expect(weights >= 3 && weights <= 6, "weights that six millimetres of glass do not bear", weights);
  press("Twice as thick", 0);
  run(5);
  const int thin = weights;
  for (weights = 0; weights < 10 && broken() == before; ++weights) {
    press("Add 20 kg", 0);
    run(25);
  }
  expect(weights > thin, "twice as thick bears more", weights);

  /* The press: glass gives in, gold does not, and the press comes up again. */
  press("Glass", 0);
  run(130);
  const int rest = broken();
  press("Press", 0);
  int frames = 0;
  for (; frames < 900 && broken() == rest; ++frames)
    step(false);
  expect(broken() == rest + 1, "the press breaks glass (seconds)", frames / 60.0);
  run(200);
  press("Invincible", 0);
  run(130);
  const int left = broken();
  press("Press", 0);
  run(900);
  expect(broken() == left, "but not what is invincible", broken() - left);

  /* What is edited is what is played. */
  if (!obs_scene_buffers_init(scene, "Scene", NULL) || !obs_editor_frames_init(context.primary))
    return EXIT_FAILURE;
  obs_museum_play(false);
  size_t button = SIZE_MAX, lamp = SIZE_MAX, moved = SIZE_MAX;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    vec3 at;
    glm_vec3_copy((float *)m->model[3], at);
    if (button == SIZE_MAX && glm_vec3_distance(at, (vec3){-15.1f, 0.98f, 1.62f}) < 0.16f &&
        m->aabbMax[0] - m->aabbMin[0] < 0.09f)
      button = i;
    if (lamp == SIZE_MAX && glm_vec3_distance(at, (vec3){-14.6f, 2.35f, -0.4f}) < 0.01f)
      lamp = i;
    if (moved == SIZE_MAX && m->mass > 0.0f && !m->shard_of && m->visible &&
        fabsf(at[0] - 1.6f) < 0.6f && fabsf(at[2] + 22.2f) < 1.0f)
      moved = i;
  }
  expect(button != SIZE_MAX && lamp != SIZE_MAX && moved != SIZE_MAX, "found what to edit", 0);
  if (button != SIZE_MAX && lamp != SIZE_MAX) {
    Mesh *b = &scene->meshes.items[button], *l = &scene->meshes.items[lamp];
    glm_vec3_copy((vec3){0.1f, 0.9f, 0.3f}, b->emissiveFactor);
    b->emissiveStrength = 3.0f;
    l->emissiveStrength = 0.125f;
    camera.fov = 48.0f;
    obs_museum_play(true);
    run(40);
    b = &scene->meshes.items[button], l = &scene->meshes.items[lamp];
    expect(fabsf(b->emissiveFactor[1] - 0.9f) < 0.02f && fabsf(b->emissiveStrength - 3.0f) < 0.02f,
           "the glow of a button stays as edited", b->emissiveStrength);
    expect(fabsf(l->emissiveStrength - 0.125f) < 0.01f, "that of a lamp too", l->emissiveStrength);
    expect(fabsf(camera.fov - 48.0f) < 0.01f, "and the lens", camera.fov);
    obs_museum_play(false);
    obs_museum_play(true);
    run(10);
    expect(fabsf(scene->meshes.items[button].emissiveStrength - 3.0f) < 0.02f,
           "also after editing nothing more", scene->meshes.items[button].emissiveStrength);
  }
  printf("     slowest frame of all: %.1f ms of processor time, number %d\n", s_slowest, s_when);
  obs_museum_shutdown();
  obs_editor_frames_shutdown();
  cleanup(&context);
  printf("museum force: %s\n", s_failed ? "FAIL" : "PASS");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
