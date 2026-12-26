/// museum_lights — every lamp has a switch: itself
#include "museum_lights.h"
#include "context.h"
#include "museum_sound.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <math.h>
#include <string.h>

/// State

#define MOST 128

typedef struct {
  ObsLightKind kind;
  bool on;
  float at[3], heat, since; /* seconds since it was switched */
  float level, shown;
  size_t mesh;
  float strength; /* of the mesh, fully lit */
  int target;
  void (*instead)(int argument); /* locked: what a click does then */
  int argument;
} Light;

static struct {
  Light lights[MOST];
  int count;
} lit;

static Light *light_at(int i) { return i >= 0 && i < lit.count ? &lit.lights[i] : NULL; }

/// Switches

static void press(int i) {
  Light *l = light_at(i);
  if (!l)
    return;
  if (l->instead) {
    l->instead(l->argument);
    return;
  }
  obs_light_set(i, !l->on);
  obs_museum_sound_switch(l->on, l->kind == OBS_LIGHT_TUBE, l->at);
}
static bool is_lit(int i) { return obs_light_on(i); }

int obs_light_add(ObsLightKind kind, const float at[3], float radius, size_t mesh) {
  if (lit.count == MOST)
    return -1;
  Light *l = &lit.lights[lit.count];
  *l = (Light){.kind = kind, .on = true, .heat = 1.0f, .since = 9.0f, .level = 1.0f,
               .shown = 1.0f, .mesh = mesh, .target = obs_panel_count()};
  memcpy(l->at, at, sizeof(l->at));
  if (mesh < scene->meshes.count)
    l->strength = scene->meshes.items[mesh].emissiveStrength;
  obs_light_reach(lit.count, at, radius);
  return lit.count++;
}

void obs_light_reach(int light, const float at[3], float radius) {
  (void)obs_panel_add_target(at, radius, &(ObsPanelButton){"Light", press, is_lit, light});
}

void obs_light_move(int light, const float at[3]) {
  Light *l = light_at(light);
  if (!l)
    return;
  memcpy(l->at, at, sizeof(l->at));
  obs_panel_move(l->target, at);
}

float obs_light_level(int light) {
  const Light *l = light_at(light);
  return l ? l->level : 1.0f;
}
bool obs_light_on(int light) {
  const Light *l = light_at(light);
  return l && l->on;
}
void obs_light_set(int light, bool on) {
  Light *l = light_at(light);
  if (l && l->on != on) {
    l->on = on;
    l->since = 0.0f;
  }
}
void obs_light_lock(int light, void (*instead)(int argument), int argument) {
  Light *l = light_at(light);
  if (l) {
    l->instead = instead;
    l->argument = argument;
    if (instead && !l->on)
      l->heat = l->level = 0.0f; /* it never burned */
  }
}
int obs_light_count(void) { return lit.count; }

const char *obs_light_hint(const ObsPanelButton *button) {
  if (!button || button->press != press)
    return NULL;
  const Light *l = light_at(button->argument);
  if (l && l->instead)
    return "Dark until its place is found";
  return obs_light_on(button->argument) ? "Switch off" : "Switch on";
}

/// Time

/* A starter tries a few times before the gas catches. */
static float ignition(float t) {
  static const float tries[][2] = {{0.06f, 0.10f}, {0.22f, 0.25f}, {0.31f, 0.37f}, {0.52f, INFINITY}};
  for (int i = 0; i < 4; ++i)
    if (t >= tries[i][0] && t < tries[i][1])
      return i == 3 ? 0.75f + 0.25f * fminf((t - 0.52f) / 0.9f, 1.0f) : 0.45f + 0.15f * (float)i;
  return 0.0f;
}

void obs_lights_update(float dt) {
  static const float up[] = {11.0f, 40.0f, 3.5f}, down[] = {8.0f, 30.0f, 5.0f};
  for (int i = 0; i < lit.count; ++i) {
    Light *l = &lit.lights[i];
    l->since += dt;
    l->heat += ((l->on ? 1.0f : 0.0f) - l->heat) *
               (1.0f - expf(-dt * (l->on ? up : down)[l->kind]));
    if (fabsf(l->heat - (l->on ? 1.0f : 0.0f)) < 0.002f)
      l->heat = l->on ? 1.0f : 0.0f;
    /* What a filament gives falls much faster than its heat. */
    l->level = l->kind == OBS_LIGHT_TUBE ? (l->on ? ignition(l->since) : l->heat)
                                         : l->heat * l->heat;
    if (l->mesh >= scene->meshes.count || l->level == l->shown)
      continue;
    l->shown = l->level;
    scene->meshes.items[l->mesh].emissiveStrength = l->strength * l->level;
    markMeshDirty(&context, (uint32_t)l->mesh);
  }
}

void obs_lights_link(ObsMeshLinks *links) {
  for (int i = 0; i < lit.count; ++i)
    (void)obs_mesh_links_add(links, scene, &lit.lights[i].mesh);
}

void obs_lights_clear(void) { memset(&lit, 0, sizeof(lit)); }
