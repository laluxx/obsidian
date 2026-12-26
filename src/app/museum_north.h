/// museum_north — a room to listen in, and a stair up to the roof, where the day is
#pragma once
#include "mesh_links.h"
#include <stdbool.h>

/* The way in, through the study's north wall. */
#define OBS_NORTH_DOOR_W -28.1f
#define OBS_NORTH_DOOR_E -26.7f
#define OBS_NORTH_DOOR 2.2f
#define OBS_NORTH_END -45.5f  /* its outermost wall */
#define OBS_NORTH_ROOF 3.66f  /* what one stands on up there */

/* Where the sun shines to, at a time of day: 0 morning, 1 noon, 2 dusk. */
typedef void (*ObsNorthSun)(float time, float direction[3]);
void obs_north_build(ObsNorthSun sun);
/* `hour` is a dial of museum_panel: the shadow is one more way to turn it. */
void obs_north_panels(int hour);
void obs_north_clear(void);

typedef void (*ObsNorthLight)(const float at[3], float radius, const float color[3], float power);
/* `wind` 0..1 rings the chimes. */
void obs_north_update(const float eye[3], float wind, bool hold, float dt, ObsNorthLight light);
/* How much closer everything is through the telescope: 1 without it. */
float obs_north_zoom(void);
/* How strongly sound shakes the air one sees through: 0 none, in the listening
 * room alone. */
float obs_north_waves(void);
int obs_north_rung(void); /* chimes so far; for tests */
void obs_north_link(ObsMeshLinks *links);
