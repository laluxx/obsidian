/// transform_parts — a matrix as the position, turn and scale people edit
#pragma once
#include <cglm/cglm.h>

/// Public interface

/* Turns are degrees about x, then y, then z. Splitting what was joined gives
 * the same matrix again; a mirrored one comes back with a negative x scale. */
void obs_transform_split(mat4 m, vec3 position, vec3 degrees, vec3 scale);
void obs_transform_join(const vec3 position, const vec3 degrees,
                        const vec3 scale, mat4 out);
