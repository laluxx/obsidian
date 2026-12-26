/// museum_fox — it steps off its plinth and comes along
#pragma once
#include "mesh_links.h"
#include <cglm/cglm.h>
#include <stdbool.h>

/// Public interface

typedef enum { OBS_FOX_LOOKS, OBS_FOX_WALKS, OBS_FOX_RUNS } ObsFoxGait; /* as its clips are ordered */

/* `home` is where it stands, from its file to the world. */
void obs_fox_init(mat4 home);
/* 1 comes along, or stays from now on; 0 goes home. */
void obs_fox_call(int come);
bool obs_fox_out(void);
bool obs_fox_follows(void);
/* Walks where the visitor walked. True while it is not at home: `where` and
 * `gait` are then what to show. */
bool obs_fox_update(const float feet[3], float dt, mat4 where, ObsFoxGait *gait);
void obs_fox_at(float out[3]);
