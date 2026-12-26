/// surf — waves that feel the beach: they rise, lean over, break and run up it
#pragma once

/* Agrees with surf() in shaders/water_surf.glsl. */
#define OBS_SURF_DEEP 9.0f    /* metres; further out there is only the open sea */
#define OBS_SURF_BREAKS 0.72f /* of the depth: no wave stands higher */
#define OBS_SURF_RUN 0.20f    /* metres it climbs up the sand, at most */

typedef struct {
    float height; /* above the still level; on dry sand, how far the sheet reached */
    float foam;   /* 0..1 */
    float roll;   /* 1 on the face of a wave that is just falling over */
} ObsSurf;
/* `deep` is metres of still water at x, z; negative on the beach. */
ObsSurf obs_surf(float deep, float x, float z, float seconds);
