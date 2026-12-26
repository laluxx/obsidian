/// museum_worlds — places the museum's four dark corridors lead to
#pragma once
#include "grass.h"
#include "mesh_links.h"
#include "post.h"
#include <stdbool.h>
#include <stddef.h>

/// Worlds

/* They share one scene, further apart than one can see. */
typedef enum { OBS_WORLD_MUSEUM, OBS_WORLD_BATHS, OBS_WORLD_TOWN, OBS_WORLD_GLOW, OBS_WORLD_FIELD, OBS_WORLD_COUNT } ObsWorld;
ObsWorld obs_world_at(const float point[3]);

/* An hour of the day: what the sun, the sky and the air are like. */
typedef struct {
  float sun[3], color[4]; /* where it shines to; its colour and strength */
  float shade[3];         /* what is taken from the sky's light */
  float haze[3], look[4]; /* exposure, shafts, density of air and of haze */
  float night;
  float degrees, damp;    /* of the air; sound travels through it */
  float painted;          /* 1 for the rose sky, 2 for the soft world's, 0 for the museum's */
} ObsDaylight;
extern const ObsDaylight OBS_WORLD_DAY[OBS_WORLD_COUNT]; /* the museum has its own */

/* And everything else that is different there. */
typedef struct {
  ObsPostSettings post;
  float sun_width;  /* of the sun's disc, degrees; soft shadows */
  float ambient;    /* how much the sky lights */
  float gravity;    /* m/s2, downwards */
  float wind;       /* at least, 0..1 */
  float walk, jump; /* times what the museum allows */
} ObsWorldLook;
extern const ObsWorldLook OBS_WORLD_LOOK[OBS_WORLD_COUNT];

/* Where the belvedere's floor is, over the sea. */
#define OBS_TOWN_HILL 8.42f

/// Building

/* After the museum's own pools. `floor` is the ground at the corridors. */
void obs_worlds_build(float floor);
void obs_worlds_panels(void); /* what can be clicked there, once the exhibits stand */
void obs_worlds_clear(void);
/* How many paper lanterns are in the air; for tests. */
int obs_worlds_lanterns_up(void);
/* Metres outside of what stands in the museum's meadow; negative inside. */
float obs_worlds_outside(float x, float z);
/* Where one can read what a corridor leads to. */
void obs_worlds_door(ObsWorld world, float at[3]);
/* The open end of its corridor, in the museum or over there. */
void obs_worlds_opening(ObsWorld world, bool there, float at[3]);
/* Boxes in these count for the light; one grid for each world. */
void obs_worlds_light_grid(ObsWorld world, float origin[3], float *cell, unsigned size[3]);
/* The town's meadow; the arrays stay with the worlds. */
bool obs_worlds_grass(ObsGrassField *field);
void obs_worlds_link(ObsMeshLinks *links);

/// Time

/* Moves a visitor deep in a corridor on to its twin: true, and by how much. */
bool obs_worlds_cross(const float feet[3], float shift[3]);
/* 0 clear .. 1 black, for the frame about to be drawn. */
float obs_worlds_darkness(void);
typedef void (*ObsWorldLight)(const float at[3], float radius, const float color[3], float power);
void obs_worlds_update(ObsWorld here, const float eye[3], float dt, ObsWorldLight light);
