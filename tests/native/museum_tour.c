/// museum_tour — nine keys, nine places: each can be stood in, counts once, and
/// lights its lamp; and every lamp of the museum can be turned off and on
#include "camera.h"
#include "context.h"
#include "grass.h"
#include "museum.h"
#include "museum_lights.h"
#include "museum_panel.h"
#include "museum_tour.h"
#include "museum_worlds.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include "window.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failed;
static float s_loudest;

static void expect(bool ok, const char *what, double got) {
  printf("%s %s (%g)\n", ok ? "ok  " : "FAIL", what, got);
  s_failed += !ok;
}

static void step(int place) {
  static float mix[1600];
  physics_step(1.0f / 60.0f);
  obs_museum_update(&(ObsMuseumInput){.place = place}, 1.0f / 60.0f);
  memset(mix, 0, sizeof(mix));
  obs_spatial_render(mix, 800);
  for (int i = 0; i < 1600; ++i)
    s_loudest = fmaxf(s_loudest, isfinite(mix[i]) ? fabsf(mix[i]) : 99.0f);
}
static void run(int frames) {
  while (frames-- > 0)
    step(0);
}

static void places(void) {
  for (int n = 1; n <= OBS_TOUR_PLACES; ++n) {
    const ObsTourPlace *p = obs_tour_place(n);
    char text[160];
    float darkest = 0.0f;
    expect(!obs_tour_found(n), "not found before one was there", n);
    step(n);
    for (int i = 0; i < 30; ++i) {
      step(0);
      darkest = fmaxf(darkest, obs_tour_darkness());
    }
    run(60);
    const float away = hypotf(camera.position[0] - p->feet[0], camera.position[2] - p->feet[2]);
    snprintf(text, sizeof(text), "%d takes one to: %s", n, p->name);
    expect(away < 0.7f, text, away);
    const float eyes = camera.position[1] - p->feet[1];
    expect(eyes > 1.0f && eyes < 2.1f, "  with firm ground underfoot", eyes);
    expect(darkest > 0.95f && obs_tour_darkness() < 0.05f, "  through the dark, into the light", darkest);
    expect(obs_tour_found(n) && obs_tour_count() == n, "  it counts, once", obs_tour_count());
    /* One can see from there, not into a wall. */
    float clear;
    if (!physics_raycast(camera.position, camera.front, 30.0f, &clear, (float[3]){0}))
      clear = 30.0f;
    expect(clear > 2.0f, "  and there is something to look at", clear);
  }
  expect(obs_world_at(camera.position) == OBS_WORLD_TOWN, "the last is in another world", 0);
  step(10);
  run(90);
  expect(obs_world_at(camera.position) == OBS_WORLD_MUSEUM && hypotf(camera.position[0] - 0.5f, camera.position[2] - 8.0f) < 0.7f,
         "0 brings one home", camera.position[2]);
  step(11);
  step(-1);
  run(40);
  expect(fabsf(camera.position[0] - 0.5f) < 0.7f, "no other number goes anywhere", camera.position[0]);
}

static bool is_light(int button) { return obs_light_hint(obs_panel_button(button)) != NULL; } /* one of the soft world is only called so */

static void lights(void) {
  const int count = obs_light_count();
  expect(count > 25, "lamps with a switch", count);
  int targets = 0, wrong = 0, unlit = 0;
  for (int b = 0; b < obs_museum_button_count(); ++b) {
    if (!is_light(b))
      continue;
    ++targets;
    const int light = obs_panel_button(b)->argument;
    const bool before = obs_light_on(light);
    obs_museum_press(b);
    wrong += obs_light_on(light) == before || !obs_light_hint(obs_panel_button(b));
    obs_museum_press(b);
    wrong += obs_light_on(light) != before;
  }
  expect(targets >= count && !wrong, "every place one can click a lamp turns it over", wrong);
  for (int i = 0; i < count; ++i)
    obs_light_set(i, false);
  run(120);
  for (int i = 0; i < count; ++i)
    unlit += obs_light_level(i) < 0.02f;
  expect(unlit == count, "all go out", unlit);
  for (int i = 0; i < count; ++i)
    obs_light_set(i, true);
  run(660); /* long enough for a tube that gives up by itself */
  int bright = 0;
  for (int i = 0; i < count; ++i)
    bright += obs_light_level(i) > 0.97f;
  expect(bright == count, "all come on, and stay on", bright);
}

int main(void) {
  setenv("OBSIDIAN_AUDIO", "off", 1);
  obs_set_editor_enabled(false);
  if (!obs_headless_init(160, 90, true))
    return EXIT_FAILURE;
  init_free_type();
  if (!obs_museum_init())
    return EXIT_FAILURE;
  run(30);
  expect(obs_tour_count() == 0, "nothing is found where one starts", obs_tour_count());
  places();
  lights();
  /* The forecourt grows no grass, and its basin has no meadow in it. */
  expect(obs_tour_outside(18.0f, 12.8f) < -1.0f && obs_tour_outside(18.0f, 25.0f) > 1.0f, "the paving is where it is drawn",
         obs_tour_outside(18.0f, 12.8f));
  expect(s_loudest > 0.01f && s_loudest <= 1.01f, "it is heard and never too loud", s_loudest);
  obs_museum_shutdown();
  printf("%s\n", s_failed ? "FAILED" : "PASS: museum tour and lights");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
