/// museum_suite — three rooms along the west: music, the sky, and a study
#pragma once
#include "mesh_links.h"
#include <stdbool.h>

/* The ways in, through walls that others build: two into the wings, one into
 * the workshop, and one from the liquids. */
#define OBS_SUITE_MUSIC_N -16.2f
#define OBS_SUITE_MUSIC_S -13.9f
#define OBS_SUITE_SKY_N -27.3f
#define OBS_SUITE_SKY_S -25.7f
#define OBS_SUITE_STUDY_N -37.4f
#define OBS_SUITE_STUDY_S -35.2f
#define OBS_SUITE_LIQUIDS_W -26.45f
#define OBS_SUITE_LIQUIDS_E -25.05f
#define OBS_SUITE_DOOR 2.6f

void obs_suite_build(void);
void obs_suite_panels(void); /* its buttons and lamps, once the exhibits stand */
void obs_suite_clear(void);
/* Metres outside of its walls; negative inside. */
float obs_suite_outside(float x, float z);

/* Something came down on the floor: a foot, or a ball. */
void obs_suite_touch(const float at[3], float force);
/* One key of the floor, 0..23 from the west, and the pipes, 0..16. */
void obs_suite_key(int key, float force);
void obs_suite_pipe(int pipe);
int obs_suite_keys_played(void); /* so far; for tests */

typedef void (*ObsSuiteLight)(const float at[3], float radius, const float color[3], float power);
void obs_suite_update(const float eye[3], const float feet[3], bool grounded, float dt, ObsSuiteLight light);
/* What a planet says about itself, or NULL. */
const char *obs_suite_hint(int button);
void obs_suite_link(ObsMeshLinks *links);
