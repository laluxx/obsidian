/// surface — ground material identity shared by physics and audio
#pragma once

/* Stored as Jolt body user data, so untagged bodies read back as STONE. */
typedef enum {
    OBS_SURFACE_STONE = 0,
    OBS_SURFACE_WOOD,
    OBS_SURFACE_GRASS,
    OBS_SURFACE_METAL,
    OBS_SURFACE_GLASS,
    OBS_SURFACE_CARPET,
    OBS_SURFACE_GRAVEL,
    OBS_SURFACE_WATER,
    OBS_SURFACE_COUNT
} ObsSurface;
