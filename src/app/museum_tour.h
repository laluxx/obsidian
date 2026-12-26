/// museum_tour — nine places worth finding, a line that leads to them, and home
#pragma once
#include "font.h"
#include "mesh_links.h"
#include "museum_panel.h"
#include <stdbool.h>

/// Public interface

#define OBS_TOUR_PLACES 9
#define OBS_TOUR_HOME 10 /* where one starts */

typedef struct {
  const char *name, *note, *riddle; /* the riddle until it is found */
  float feet[3], yaw, pitch;
  float reach; /* metres from there at which it counts as found */
} ObsTourPlace;
/* 1..OBS_TOUR_PLACES, NULL for any other number. */
const ObsTourPlace *obs_tour_place(int number);

/* The forecourt: paving, basin, lamp posts and the house around the corridors,
 * all at `ground`. After the museum's own pools and worlds. */
void obs_tour_build(float ground);
/* The line on the floors, laid last: it goes around whatever stands there. */
void obs_tour_line(void);
void obs_tour_clear(void);
/* Metres outside the forecourt, negative inside; no grass grows there. */
float obs_tour_outside(float x, float z);
/* The ground under its paving, which must not show through the basin. */
float obs_tour_ground(float x, float z, float height);

/// Time

/* Sets off for a place, or home; it gets dark on the way. */
void obs_tour_go(int number);
/* True in the one frame in which the visitor is to be put there. */
bool obs_tour_arrive(float feet[3], float *yaw, float *pitch);
typedef void (*ObsTourLight)(const float at[3], float radius, const float color[3], float power);
void obs_tour_update(const float feet[3], const float eye[3], float dt, ObsTourLight light);
float obs_tour_darkness(void);

bool obs_tour_found(int number);
/* How bright the lamp of a place is, 0..1: dark until it is found. */
float obs_tour_lamp(int number);
int obs_tour_count(void); /* of those found */

/* What to announce just now; false for nothing. */
bool obs_tour_banner(const char **title, const char **note, float *alpha);
/* What a click on a post says about itself, or NULL when it is none. */
const char *obs_tour_hint(const ObsPanelButton *button);
void obs_tour_draw(Font *font); /* the lettering, in the world */
void obs_tour_link(ObsMeshLinks *links);
