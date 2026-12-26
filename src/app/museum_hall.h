
/// museum_hall — the hall where things break, and the court before it
#pragma once
#include "mesh_links.h"
#include <stdbool.h>

/// Building

/* The basin in the court: its bed, and how high the water stands. */
#define OBS_HALL_BED -0.60f
#define OBS_HALL_WATER -0.11f

void obs_hall_build(void);
/* Metres outside of everything built here; negative inside. */
float obs_hall_outside(float x, float z);
/* The same for the part with a roof. */
float obs_hall_roofless(float x, float z);

/// Exhibits

typedef enum { OBS_HALL_ARENA, OBS_HALL_BOTTLES, OBS_HALL_PRESS, OBS_HALL_WEIGHTS } ObsHallExhibit;
void obs_hall_exhibit(ObsHallExhibit which);

/* What their buttons do; arguments in the order of the buttons. */
void obs_hall_arena(int what);   /* big ball, whole again, invincible, iron balls */
bool obs_hall_arena_lit(int what);
void obs_hall_bottle(int kind);
void obs_hall_sample(int kind);  /* what lies in the press; 5 presses */
bool obs_hall_sample_lit(int kind);
void obs_hall_weight(int what);  /* 0 one more, 1 new glass, 2 thicker glass */
bool obs_hall_weight_lit(int what);
/* Whether thrown balls are of iron, and come much faster. */
bool obs_hall_iron(void);

/// Every frame

/* Carries what is held, moves the press and lets everything be heard. */
void obs_hall_update(const float eye[3], const float aim[3], float dt);
/* Picks up what is looked at, or throws what is held. False: nothing to do. */
bool obs_hall_click(const float eye[3], const float aim[3]);
/* What a click would do, or NULL. */
const char *obs_hall_hint(void);
/* What the display of the press says, and where. */
const char *obs_hall_sign(float at[3]);
void obs_hall_let_go(void);
void obs_hall_link(ObsMeshLinks *links);
void obs_hall_clear(void);
