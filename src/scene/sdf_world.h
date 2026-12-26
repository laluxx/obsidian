/// sdf_world — shapes of the scene as edits of a field, so that the editor's tools shape a world
#pragma once
#include "field.h"
#include "renderer.h"

/* What a shape of the scene is in a field. */
ObsEdit obs_sdf_world_edit(const SdfPrimitive *shape);
/* Slot i of the field is shape i of the scene, as far as it belongs to the world
 * and is not hidden; only what differs is touched. How many slots changed. */
#define OBS_SDF_WORLD_SLOTS MAX_SDF_PRIMITIVES
uint32_t obs_sdf_world_sync(ObsField *field);
/* Adds one to the scene; -1 when there is no room. */
int32_t obs_sdf_world_add(const char *name, int type, int operation, const float at[3], const float turn[4],
                          const float size[4], const float color[3], float soft, float roughness);
