/// sky_volume — baked sky visibility and one sun bounce for interiors
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// Public interface

/* Image-based ambient light assumes an unobstructed sky. The volume stores,
 * per probe, how much sky each direction sees (L1 spherical harmonics) and the
 * average light reflected by the geometry hiding the rest. */
typedef struct {
  float min[3], max[3];
  float albedo[3];
} ObsSkyBox;

typedef struct {
  float origin[3]; /* world position of the first probe */
  float cell;
  uint32_t size[3];
} ObsSkyGrid;

typedef struct {
  float sun_direction[3]; /* direction the light travels */
  float sun[3];           /* sun radiance: colour times intensity */
  float sky[3];           /* average diffuse sky, in irradiance-map units */
} ObsSkyLight;

/* Pure CPU bake over axis-aligned boxes. visibility and bounce each receive
 * four floats per probe, x fastest. Deterministic. Probes buried in a box are
 * all zero, including the open-weight kept in bounce[3]: divide interpolated
 * values by it and walls thicker than a cell never leak. */
bool obs_sky_volume_bake(const ObsSkyGrid *grid, const ObsSkyBox *boxes,
                         size_t box_count, const ObsSkyLight *light,
                         float *visibility, float *bounce);
/* Decode helper shared with tests; shaders do the same arithmetic. */
float obs_sky_visibility(const float probe[4], const float normal[3]);
