/// museum_fluids — a dark wing behind the hall, with four liquids in tanks
#pragma once
#include "museum_worlds.h"
#include <stdbool.h>

/* The way in, through the hall's west wall. */
#define OBS_FLUIDS_DOOR_N -1.3f
#define OBS_FLUIDS_DOOR_S 0.3f
#define OBS_FLUIDS_DOOR_TOP 2.45f

void obs_fluids_build(void);
void obs_fluids_clear(void);
/* Metres outside of its walls; negative inside. */
float obs_fluids_outside(float x, float z);

/* Where one stands to look at a tank, in the order water, honey, lava, mercury. */
void obs_fluids_spot(int tank, float at[3], float *facing);
/* A button: ten times the tank, plus 0 break the dam, 1 drop steel, 2 rock it,
 * 3 no gravity, 4 pump. */
void obs_fluids_press(int button);
bool obs_fluids_lit(int button);

void obs_fluids_update(const float eye[3], float dt, ObsWorldLight light);
