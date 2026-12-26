/// museum_storm — lightning, and thunder as much later as it is far away
#pragma once
#include "mesh_links.h"
#include <stdbool.h>

/// Public interface

void obs_storm_build(void);
void obs_storm_clear(void);
void obs_storm_link(ObsMeshLinks *links);
/* `rain` as in museum_rain.h: from 50 on there is lightning now and then, and
 * the more the oftener. `here` is false in other worlds: nothing strikes. */
void obs_storm_update(float rain, bool here, const float eye[3], float dt);
/* One stroke `metres` away; 0 lets chance decide. */
void obs_storm_strike(float metres);
/* How bright it is just now, 0..1, and where it shines to. */
float obs_storm_flash(float direction[3]);
/* No bolt is left standing, e.g. while the scene is edited. */
void obs_storm_rest(void);
int obs_storm_strikes(void);   /* so far; for tests */
int obs_storm_thunders(void);
