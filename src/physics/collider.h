/// collider — which simple shape a mesh is closest to, and where it sits
#pragma once
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* As stored in Mesh.collider_type, from the cheapest to the most faithful. */
typedef enum {
    OBS_COLLIDER_NONE,
    OBS_COLLIDER_BOX,
    OBS_COLLIDER_BALL,
    OBS_COLLIDER_PILL,
    OBS_COLLIDER_CYLINDER,
    OBS_COLLIDER_HULL,  /* shrink-wrapped: no hollows */
    OBS_COLLIDER_EXACT, /* every triangle; only for what stands still */
    OBS_COLLIDER_COUNT
} ObsColliderKind;

/* Around a mesh's own axes, already scaled: metres, but not yet turned. */
typedef struct {
    float centre[3], half[3];
    float radius, reach; /* reach: from the middle to where the round ends start */
    int axis;            /* the long one of a pill or a cylinder */
} ObsColliderForm;

/* Any of the simple kinds, from the bounds of a mesh and its scale. */
ObsColliderForm obs_collider_form(ObsColliderKind kind, const float low[3], const float high[3],
                                  const float scale[3]);

/* How well each simple kind matches a shape, 0..1. Points are scaled but not
 * turned. `match[OBS_COLLIDER_HULL]` holds the shape's own volume instead, m3,
 * for whoever can wrap it. False for a shape without triangles. */
bool obs_collider_match(const float (*points)[3], uint32_t count, const uint32_t *indices,
                        uint32_t index_count, float match[OBS_COLLIDER_COUNT]);
