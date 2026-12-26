/// museum_water — the museum's pools and falls, and whoever wades in them
#pragma once
#include "character.h"
#include "water.h"
#include <stdbool.h>

/* The building around them is museum_hall's and museum_town's; here is what is
 * wet. Call after physics exists. */
void obs_museum_water_build(void);
void obs_museum_water_clear(void);

/* A basin the museum looks after: it is stepped, heard and drawn. NULL when
 * there are too many. */
typedef struct {
  float min[2], max[2], level, depth;
  float ripples;
  float murk;    /* 0 is clear */
  float look[3]; /* how fast it swallows each colour, 1/m; 0 is a pond */
} ObsMuseumBasin;
ObsPool *obs_museum_water_basin(const ObsMuseumBasin *basin);
/* Water falling steadily into a pool, seen and heard; NULL stops it. */
void obs_museum_water_fall(int slot, const ObsWaterFall *fall);
/* One drop, onto whatever pool is there, from so high. */
void obs_museum_water_drop(const float at[3], float height);
/* The surface over or under a point, -INFINITY where there is no water. */
float obs_museum_water_surface(const float point[3]);
/* Of the voices that never stop, the one for whoever looks after a sea. */
#define OBS_FLOW_SHORE 7

void obs_museum_water_update(const ObsCharacterView *visitor, float dt);
/* 0 with dry feet .. 1 with the water over one's head. */
float obs_museum_water_wading(void);

/* Buttons at the court. */
void obs_museum_water_press(int what);
bool obs_museum_water_lit(int what);
