/// mesh_links — variables that keep pointing at their mesh while others move
#include "mesh_links.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static ObsIdentityView meshes_of(Scene *s) {
  return (ObsIdentityView){.items = s->meshes.items,
                           .stride = sizeof(Mesh),
                           .count = s->meshes.count,
                           .identity_offset = offsetof(Mesh, foreign_identity),
                           .revision = s->mesh_revision,
                           .kind = OBS_ID_MESH};
}

/// Public interface

bool obs_mesh_links_add(ObsMeshLinks *links, Scene *s, size_t *slot) {
  if (!links || !s || !slot || *slot >= s->meshes.count)
    return false;
  if (links->count == links->capacity) {
    const size_t capacity = links->capacity ? 2 * links->capacity : 128;
    ObsMeshLink *grown = realloc(links->items, capacity * sizeof(*grown));
    if (!grown)
      return false;
    links->items = grown;
    links->capacity = capacity;
  }
  ObsMeshLink link = {.slot = slot};
  if (!obs_identity_borrow(&s->foreign_objects, meshes_of(s), *slot, &link.token,
                           &link.generation))
    return false;
  links->items[links->count++] = link;
  return true;
}

size_t obs_mesh_links_resolve(ObsMeshLinks *links, Scene *s, size_t missing) {
  size_t gone = 0;
  for (size_t i = 0; links && s && i < links->count; ++i) {
    const ObsMeshLink *link = &links->items[i];
    size_t index;
    if (obs_identity_resolve(&s->foreign_objects, meshes_of(s), link->token,
                             link->generation, &index)) {
      *link->slot = index;
    } else {
      *link->slot = missing;
      ++gone;
    }
  }
  return gone;
}

void obs_mesh_links_clear(ObsMeshLinks *links) {
  if (!links)
    return;
  free(links->items);
  memset(links, 0, sizeof(*links));
}
