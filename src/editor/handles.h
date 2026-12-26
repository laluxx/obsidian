/// handles — what pulling at a handle means: rays, axes, planes and steps, and nothing else
#pragma once
#include <cglm/cglm.h>
#include <stdbool.h>

/* The nearest whole number of steps; the value itself without a step. */
float obs_handle_step(float value, float step);

/* How far along an axis through `from` a ray passes closest to it, in lengths
 * of the axis. False when the ray runs along it: then nothing can be said. */
bool obs_handle_along(const vec3 from, const vec3 axis, const vec3 eye, const vec3 way, float *along);
/* Where a ray meets a plane, in front of the eye and no further than `most`. */
bool obs_handle_plane(const vec3 from, const vec3 normal, const vec3 eye, const vec3 way, float most, vec3 at);
/* The angle about `normal` from one arm to another, -pi .. pi. */
float obs_handle_angle(const vec3 from, const vec3 to, const vec3 normal);
/* `angle` with whole turns added so that it goes on from `last`. */
float obs_handle_unwind(float angle, float last);

/* Around or out of `pivot`, along the axes given. */
void obs_handle_turn(const vec3 pivot, const vec3 axis, float angle, mat4 out);
void obs_handle_stretch(const vec3 pivot, mat3 axes, const vec3 by, mat4 out);

float obs_handle_segment(const vec2 p, const vec2 a, const vec2 b); /* distance to it */
bool obs_handle_inside(const vec2 p, const vec2 *corners, int count); /* of a convex shape */
