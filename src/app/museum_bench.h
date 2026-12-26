/// museum_bench — an optical bench: a beam, and glass to put in its way
#pragma once
#include "mesh_links.h"
#include "museum_panel.h"
#include <stdbool.h>

/// Public interface

/* A dark table around `center`, whose top is at its height. */
void obs_bench_build(const float center[3]);
void obs_bench_clear(void);

/* What a look lands on, before buttons are picked. */
void obs_bench_aim(const float eye[3], const float aim[3], bool hold);
/* Turns what is held, or what is looked at. False when it is neither. */
bool obs_bench_wheel(float steps);
bool obs_bench_held(void);
const char *obs_bench_hint(const ObsPanelButton *button);
/* 0..3 white, red, green, violet; 4 everything back in its place. */
void obs_bench_press(int what);
bool obs_bench_lit(int what);
/* How far red and violet are apart where they leave the table, metres. */
float obs_bench_spread(void);
void obs_bench_thing(int thing, float at[3]); /* where it is, in the world */
void obs_bench_place(int thing, float x, float z, float turn); /* from the middle */

typedef void (*ObsBenchLight)(const float at[3], float radius, const float color[3], float power);
void obs_bench_update(const float eye[3], float dt, ObsBenchLight light);
void obs_bench_link(ObsMeshLinks *links);
