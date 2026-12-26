/// museum_nave — the great hall at the end of the line: height, slow light, and things that swing
#pragma once
#include "mesh_links.h"
#include <stdbool.h>
#include <stddef.h>

/// Public interface

/* The way in, through the north wall of the last rooms. */
#define OBS_NAVE_DOOR_W 5.0f
#define OBS_NAVE_DOOR_E 7.8f
#define OBS_NAVE_DOOR_TALL 2.6f
#define OBS_NAVE_SOUTH -45.32f /* where it begins */

void obs_nave_build(void);
void obs_nave_panels(void);
void obs_nave_clear(void);
/* Metres outside of it, negative inside. */
float obs_nave_outside(float x, float z);
/* A grid of light for it alone, coarser than the house's: it is large. */
void obs_nave_light_grid(float origin[3], float *cell, unsigned int size[3]);

/// Time

typedef void (*ObsNaveLight)(const float at[3], float radius, const float color[3], float power);
void obs_nave_update(const float eye[3], float dt, ObsNaveLight light);
/* Something struck something at `at`; true when it was one of the tubes. */
bool obs_nave_touch(const float at[3], float force);

/// What it is doing, for tests

#define OBS_NAVE_BALLS 15
#define OBS_NAVE_TUBES 9
#define OBS_NAVE_ROUND 60.0f /* seconds until all the balls are together again */
float obs_nave_swing(int ball);   /* radians from rest */
int obs_nave_rung(void);          /* tubes so far */
int obs_nave_figure(void);        /* what the sand shows, -1 while it lies anyhow */
float obs_nave_kelvin(int rod, int cell);
void obs_nave_link(ObsMeshLinks *links);
