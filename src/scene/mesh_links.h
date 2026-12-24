/// mesh_links — variables that keep pointing at their mesh while others move
#pragma once
#include "scene.h"

/// Public interface

typedef struct {
  size_t *slot; /* holds a mesh index; must outlive the links */
  const void *token;
  uint32_t generation;
} ObsMeshLink;

typedef struct {
  ObsMeshLink *items;
  size_t count, capacity;
} ObsMeshLinks;

/* Remembers which mesh *slot names now. SIZE_MAX is skipped. */
bool obs_mesh_links_add(ObsMeshLinks *links, Scene *s, size_t *slot);
/* Rewrites every slot after the scene changed; a mesh that is gone becomes
 * `missing`. Returns how many are gone. */
size_t obs_mesh_links_resolve(ObsMeshLinks *links, Scene *s, size_t missing);
void obs_mesh_links_clear(ObsMeshLinks *links);
