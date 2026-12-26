/// object_delete — removing objects from the scene, and bringing them back
#include "editor_internal.h"

/// State

#define EDITOR_SCENE_DELETE_UNDO_CAPACITY 16
typedef struct {
  Scene *owner_scene;
  size_t mesh_index;
  size_t original_mesh_count;
  size_t expected_mesh_count;
  uint64_t previous_mesh_revision;
  uint64_t expected_mesh_revision;
  uint64_t expected_tree_revision;
  int selected_mesh_index;
  double when;
  Mesh deleted_mesh;
  SceneTree *tree_before;
} EditorSceneDeleteUndoEntry;
static EditorSceneDeleteUndoEntry
    s_scene_delete_undo[EDITOR_SCENE_DELETE_UNDO_CAPACITY];
static size_t s_scene_delete_undo_count;
static size_t s_scene_delete_undo_cursor;

/// Implementation

static void
editor_scene_delete_undo_entry_clear(EditorSceneDeleteUndoEntry *entry) {
  if (!entry)
    return;
  mesh_destroy(VK_NULL_HANDLE, &entry->deleted_mesh);
  free(entry->tree_before);
  *entry = (EditorSceneDeleteUndoEntry){0};
}

void editor_scene_delete_history_clear(void) {
  for (size_t i = 0; i < s_scene_delete_undo_count; ++i)
    editor_scene_delete_undo_entry_clear(&s_scene_delete_undo[i]);
  s_scene_delete_undo_count = 0;
  s_scene_delete_undo_cursor = 0;
}

static void editor_scene_delete_history_push(EditorSceneDeleteUndoEntry entry) {
  if (!entry.owner_scene || !entry.tree_before) {
    editor_scene_delete_undo_entry_clear(&entry);
    return;
  }
  if (s_scene_delete_undo_count) {
    const EditorSceneDeleteUndoEntry *previous =
        &s_scene_delete_undo[s_scene_delete_undo_count - 1];
    if (previous->owner_scene != entry.owner_scene ||
        previous->expected_mesh_revision != entry.previous_mesh_revision ||
        previous->expected_tree_revision != entry.tree_before->revision ||
        previous->expected_mesh_count != entry.original_mesh_count)
      editor_scene_delete_history_clear();
  }
  while (s_scene_delete_undo_count > s_scene_delete_undo_cursor)
    editor_scene_delete_undo_entry_clear(
        &s_scene_delete_undo[--s_scene_delete_undo_count]);
  if (s_scene_delete_undo_count == EDITOR_SCENE_DELETE_UNDO_CAPACITY) {
    editor_scene_delete_undo_entry_clear(&s_scene_delete_undo[0]);
    memmove(&s_scene_delete_undo[0], &s_scene_delete_undo[1],
            (EDITOR_SCENE_DELETE_UNDO_CAPACITY - 1) *
                sizeof(s_scene_delete_undo[0]));
    --s_scene_delete_undo_count;
    if (s_scene_delete_undo_cursor)
      --s_scene_delete_undo_cursor;
  }
  entry.when = glfwGetTime();
  s_scene_delete_undo[s_scene_delete_undo_count++] = entry;
  s_scene_delete_undo_cursor = s_scene_delete_undo_count;
}

bool editor_scene_delete_undo_available(void) {
  if (!scene || editor.mesh_edit_mode || !s_scene_delete_undo_cursor)
    return false;
  EditorSceneDeleteUndoEntry *entry =
      &s_scene_delete_undo[s_scene_delete_undo_cursor - 1];
  if (entry->owner_scene == scene &&
      entry->expected_mesh_revision == scene->mesh_revision &&
      entry->expected_tree_revision == scene->tree.revision &&
      entry->expected_mesh_count == scene->meshes.count)
    return true;
  editor_scene_delete_history_clear();
  return false;
}

double editor_scene_delete_when(void) { return editor_scene_delete_undo_available() ? s_scene_delete_undo[s_scene_delete_undo_cursor - 1].when : -1.0; }

bool editor_scene_delete_undo(void) {
  if (!editor_scene_delete_undo_available() || !scene)
    return false;
  EditorSceneDeleteUndoEntry *entry =
      &s_scene_delete_undo[s_scene_delete_undo_cursor - 1];
  if (entry->mesh_index > scene->meshes.count ||
      !meshes_reserve(&scene->meshes, scene->meshes.count + 1)) {
    message(MSG_ERROR, "Could not restore deleted mesh");
    return false;
  }

  scene_put_mesh(scene, entry->mesh_index, entry->deleted_mesh);
  entry->deleted_mesh = (Mesh){0};
  if (entry->tree_before) {
    scene->tree = *entry->tree_before;
    scene_tree_bump_revision(&scene->tree);
  }
  editor.inspector.selected_mesh_index = entry->selected_mesh_index;
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);

  const uint64_t restored_revision = scene->mesh_revision;
  const uint64_t restored_tree_revision = scene->tree.revision;
  for (size_t i = 0; i + 1 < s_scene_delete_undo_cursor; ++i) {
    EditorSceneDeleteUndoEntry *older = &s_scene_delete_undo[i];
    if (older->owner_scene == scene &&
        older->expected_mesh_revision == entry->previous_mesh_revision) {
      older->expected_mesh_revision = restored_revision;
      older->expected_tree_revision = restored_tree_revision;
      older->expected_mesh_count = scene->meshes.count;
    }
  }
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    if (ed_mesh_edit_undo[i].owner_scene == scene &&
        ed_mesh_edit_undo[i].expected_mesh_revision ==
            entry->previous_mesh_revision)
      ed_mesh_edit_undo[i].expected_mesh_revision = restored_revision;

  editor_scene_delete_undo_entry_clear(entry);
  --s_scene_delete_undo_cursor;
  s_scene_delete_undo_count = s_scene_delete_undo_cursor;
  message(MSG_SUCCESS, "Undid mesh deletion");
  return true;
}

// Returns the GLTFInstance that owns mesh index mi, or NULL if none.
GLTFInstance *find_gltf_instance_for_mesh(int mi) {
  for (size_t i = 0; i < scene->gltf_instance_count; i++) {
    GLTFInstance *inst = &scene->gltf_instances[i];
    if (mi >= (int)inst->mesh_start_index &&
        mi < (int)(inst->mesh_start_index + inst->mesh_count))
      return inst;
  }
  return NULL;
}

void scene_tree_remove_node(int node_idx) {
  scene_tree_remove(&scene->tree, node_idx);
}

// Remove a single mesh by index and free what it owns.
void scene_remove_mesh(int mi) {
  if (mi < 0 || mi >= (int)scene->meshes.count)
    return;
  Mesh taken = scene_take_mesh(scene, (size_t)mi);
  mesh_destroy(VK_NULL_HANDLE, &taken);
}

// Remove a GLTFInstance by index and compact the instance array.
static void scene_remove_gltf_instance(int gi) {
  if (gi < 0 || gi >= (int)scene->gltf_instance_count)
    return;
  int last_gi = (int)scene->gltf_instance_count - 1;
  scene_gltf_instance_destroy(&scene->gltf_instances[gi]);
  if (gi != last_gi)
    scene->gltf_instances[gi] = scene->gltf_instances[last_gi];
  scene->gltf_instance_count--;
  scene_bump_gltf_revision(scene);
}

void delete_gltf_instance(GLTFInstance *inst) {
  const int start = (int)inst->mesh_start_index;
  const int count = (int)inst->mesh_count;

  // The whole branch goes, from the file's own row down.
  int32_t row = count ? scene_tree_find_mesh(&scene->tree, start) : -1;
  if (row > 0 && scene->tree.nodes[row].parent > 0)
    row = scene->tree.nodes[row].parent;
  scene_tree_remove_node(row);

  // Remove the instance record first so mesh indices are still valid
  scene_remove_gltf_instance((int)(inst - scene->gltf_instances));
  for (int i = count - 1; i >= 0; --i)
    scene_remove_mesh(start + i);
}

void delete_selected_mesh(void) {
  int mi = editor.inspector.selected_mesh_index;
  const bool has_mesh = mi >= 0 && mi < (int)scene->meshes.count;
  ObsMonadInspectorDeleteAction delete_action;
  if (!obs_monad_live_editor_inspector_delete_action(has_mesh, &delete_action))
    return;

  // ── Delete only the collider ──────────────────────────────────────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_COLLIDER) {
    Mesh *m = &scene->meshes.items[mi];
    m->collider_type = 0;
    m->mass = 0.0f;
    m->friction = 0.0f;
    m->restitution = 0.0f;
    extern void physics_destroy_body(Mesh * m);
    physics_destroy_body(m);
    (void)editor_set_inspector_mode("default");
    extern bool scene_topology_dirty;
    scene_topology_dirty = true;
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Collider removed");
    return;
  }

  // ── Delete only the material (mark as no-material / wireframe) ────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_MATERIAL) {
    Mesh *m = &scene->meshes.items[mi];
    m->textureIndex = -1;
    m->normalMapIndex = -1;
    m->metallicRoughIndex = -1;
    m->aoIndex = -1;
    m->emissiveIndex = -1;
    m->transmissionIndex = -1;
    m->thicknessIndex = -1;
    m->materialIndex = -1;
    m->baseColorFactor[0] = CT.wireframe.r;
    m->baseColorFactor[1] = CT.wireframe.g;
    m->baseColorFactor[2] = CT.wireframe.b;
    m->baseColorFactor[3] = CT.wireframe.a;
    m->metallicFactor = 0.0f;
    m->roughnessFactor = 1.0f;
    m->emissiveStrength = 0.0f;
    m->wireframe = true;
    // Remove the Material child node from the scene tree
    const int32_t mesh_node_idx = scene_tree_find_mesh(&scene->tree, mi);
    if (mesh_node_idx >= 0) {
      int32_t c = scene->tree.nodes[mesh_node_idx].first_child;
      while (c >= 0) {
        if (strcmp(scene->tree.nodes[c].name, "Material") == 0) {
          scene_tree_remove_node(c);
          break;
        }
        c = scene->tree.nodes[c].next_sibling;
      }
    }
    (void)editor_set_inspector_mode("default");
    extern bool scene_topology_dirty;
    scene_topology_dirty = true;
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Material removed");
    return;
  }

  // ── Delete only the skeleton override (bone poses) ────────────────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_SKELETON) {
    Mesh *m = &scene->meshes.items[mi];
    mesh_bone_overrides_clear(m);
    editor_selected_bone = NULL;
    ed_bone_tree_state.selected_index = -1;
    (void)editor_set_inspector_mode("default");
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Skeleton poses reset");
    return;
  }

  // ── Delete whole mesh / GLTF instance ────────────────────────────────
  if (mi < 0) {
    for (int i = 0; i < scene->tree.count; i++) {
      SceneNode *n = &scene->tree.nodes[i];
      if (n->mesh_index >= 0)
        continue;
      if (!n->selected_group)
        continue;
      int32_t c = n->first_child;
      if (c >= 0 && scene->tree.nodes[c].mesh_index >= 0) {
        int child_mi = scene->tree.nodes[c].mesh_index;
        GLTFInstance *inst = find_gltf_instance_for_mesh(child_mi);
        if (inst) {
          delete_gltf_instance(inst);
          extern bool scene_topology_dirty;
          scene_topology_dirty = true;
          inspector_deselect();
          markMeshesSSBODirty(&context);
          message(MSG_SUCCESS, "GLTF deleted");
          return;
        }
      }
    }
    return;
  }

  if (mi >= (int)scene->meshes.count)
    return;

  GLTFInstance *inst = find_gltf_instance_for_mesh(mi);
  EditorSceneDeleteUndoEntry deletion = {0};
  if (!inst) {
    deletion.tree_before = malloc(sizeof(*deletion.tree_before));
    if (!deletion.tree_before) {
      message(MSG_ERROR, "Could not prepare mesh deletion undo");
      return;
    }
    *deletion.tree_before = scene->tree;
    deletion.owner_scene = scene;
    deletion.mesh_index = (size_t)mi;
    deletion.original_mesh_count = scene->meshes.count;
    deletion.previous_mesh_revision = scene->mesh_revision;
    deletion.selected_mesh_index = mi;
  }

  if (inst && inst->mesh_count == 1) {
    delete_gltf_instance(inst);
    message(MSG_SUCCESS, "GLTF deleted");
  } else if (inst && inst->mesh_count > 1) {
    for (int i = 0; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mi) {
        scene_tree_remove_node(i);
        break;
      }
    }
    scene_remove_mesh(mi);
    message(MSG_SUCCESS, "Mesh deleted");
  } else {
    for (int i = 0; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mi) {
        scene_tree_remove_node(i);
        break;
      }
    }
    if (deletion.tree_before)
      deletion.deleted_mesh = scene_take_mesh(scene, (size_t)mi);
    else
      scene_remove_mesh(mi);
    message(MSG_SUCCESS, "Mesh deleted");
  }

  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  inspector_deselect();
  markMeshesSSBODirty(&context);
  if (deletion.tree_before) {
    deletion.expected_mesh_count = scene->meshes.count;
    deletion.expected_mesh_revision = scene->mesh_revision;
    deletion.expected_tree_revision = scene->tree.revision;
    editor_scene_delete_history_push(deletion);
  }
}
