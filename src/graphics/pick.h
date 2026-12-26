/// pick — whose colour a pixel shows
#pragma once
#include "context.h"

typedef enum { OBS_PICK_NOTHING, OBS_PICK_MESH, OBS_PICK_SDF } ObsPickKind;

typedef struct {
  ObsPickKind kind;
  int index;   /* among the scene's meshes or blobs */
  float depth; /* as in the depth buffer */
  bool even;      /* `slope` is known: enough of the same thing is around */
  float slope[2]; /* how depth changes a pixel to the right, and one down */
} ObsPick;

/* Draws the scene once more as the last frame saw it, but only around that
 * pixel, with what has been made or moved since where it is now, and
 * with the same shaders, each writing its name instead of its colour: posed,
 * displaced, cut out and marched shapes, glass and all, are what they are seen
 * to be. Wires are thin, so they count a little beside themselves,
 * and so does anything with nothing at all under the pixel. Grass is
 * looked through, to what it grows on. Pixels from the top left.
 *
 * Waits for the graphics card; for presses, not for every frame. False when it
 * could not be done at all. */
bool obs_pick_at(VulkanContext *ctx, uint32_t x, uint32_t y, ObsPick *out);
void obs_pick_shutdown(VulkanContext *ctx);
