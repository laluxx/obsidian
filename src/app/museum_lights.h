/// museum_lights — every lamp has a switch: itself
#pragma once
#include "mesh_links.h"
#include "museum_panel.h"
#include <stdbool.h>
#include <stddef.h>

/// Public interface

/* How it comes on and goes out. */
typedef enum {
  OBS_LIGHT_BULB,  /* glows up, cools down */
  OBS_LIGHT_TUBE,  /* stutters before it catches */
  OBS_LIGHT_FLAME  /* takes its time */
} ObsLightKind;

/* Something that shines, lit from the start, that a click `radius` metres
 * around `at` turns off and on. `mesh` glows along with it, or SIZE_MAX when
 * whoever added it sees to that. Returns its number, or -1. */
int obs_light_add(ObsLightKind kind, const float at[3], float radius, size_t mesh);
/* One more place to click it, for long ones. */
void obs_light_reach(int light, const float at[3], float radius);
void obs_light_move(int light, const float at[3]);

/* 0 dark .. 1 as bright as it gets; 1 for a number that is none. */
float obs_light_level(int light);
bool obs_light_on(int light);
void obs_light_set(int light, bool on);
/* While locked, a click does `instead` of switching it; NULL gives it back. */
void obs_light_lock(int light, void (*instead)(int argument), int argument);
int obs_light_count(void);

/* What a click on this button would do to a light, or NULL when it is none. */
const char *obs_light_hint(const ObsPanelButton *button);
void obs_lights_update(float dt);
void obs_lights_link(ObsMeshLinks *links);
void obs_lights_clear(void);
