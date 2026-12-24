/// museum_matter — what things in the scene are made of, as far as ears can tell
#pragma once
#include "foley.h"
#include "renderer.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* Reads the mesh as it is drawn now, so repainting something changes how it
 * sounds. Parts of a building count as panels, not as solid slabs. */
ObsBody obs_matter_of_mesh(const Mesh *mesh, ObsSurface hint);

/* A model whose simple collider stands in for its meshes. Its textures are
 * averaged, and `feels` says what they cannot, on a worker once obs_matter_measure() has been called. */
void obs_matter_add_model(uint32_t body_id, const char *path, const float size[3],
                          ObsSurface feels);
void obs_matter_measure(void);
void obs_matter_shutdown(void);

/* Whatever a short ray meets first; a stone floor when it meets nothing. */
ObsGround obs_matter_touched(const float from[3], const float toward[3], float reach);
