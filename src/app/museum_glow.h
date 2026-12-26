/// museum_glow — a world that is made of light: a harp, gates, lamps, colour, sky
#pragma once
#include "mesh_links.h"
#include <stdbool.h>

#define OBS_GLOW_X 1400.0f

typedef void (*ObsGlowLight)(const float at[3], float radius, const float color[3], float power);

void obs_glow_build(void);
void obs_glow_panels(void); /* its buttons, once the exhibits stand */
void obs_glow_clear(void);
void obs_glow_update(const float eye[3], const float feet[3], float dt, ObsGlowLight light);
/* Something moves through the room of the harp; it may touch a beam. */
void obs_glow_pass(const float at[3], float radius);
int obs_glow_plucked(void); /* so far; for tests */
/* What red, green and blue add up to right now. */
void obs_glow_mix(float color[3]);
void obs_glow_link(ObsMeshLinks *links);
