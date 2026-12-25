/// object_duplicate — copies of the selection that follow the pointer until placed
#include "editor_internal.h"
#include "gltf_transform_internal.h"
#include "physics.h"

/// State

bool ed_duplicate_placement_active;
static int s_duplicate_mesh_index = -1;
static int s_duplicate_gltf_instance_index = -1;
static int s_duplicate_tree_start;
static int s_duplicate_source_mesh_index = -1;
static int s_duplicate_source_gltf_instance_index = -1;
static bool s_duplicate_source_whole_gltf;

/// Implementation

void editor_duplicate_snapshot_clear(EditorPendingDuplicate *snapshot) {
  if (!snapshot)
    return;
  if (snapshot->meshes) {
    for (size_t i = 0; i < snapshot->source_mesh_count; ++i) {
      free(snapshot->meshes[i].morph_weights);
      free(snapshot->meshes[i].bone_overrides);
    }
  }
  free(snapshot->meshes);
  free(snapshot->nodes);
  free(snapshot->local_transforms);
  free(snapshot->world_transforms);
  free(snapshot->script_translations);
  *snapshot = (EditorPendingDuplicate){0};
}

static bool
editor_duplicate_snapshot_mesh(EditorDuplicateMeshSnapshot *snapshot,
                               const Mesh *mesh) {
  if (!snapshot || !mesh)
    return false;
  snapshot->values = *mesh;
  snapshot->values.name = NULL;
  snapshot->values.node = NULL;
  snapshot->values.texture = NULL;
  snapshot->values.morph_data = NULL;
  snapshot->values.bone_overrides = NULL;
  snapshot->values.physics_body_id = 0;
  if (mesh->morph_data) {
    snapshot->morph_weight_count = mesh->morph_data->target_count;
    if (snapshot->morph_weight_count) {
      if (!mesh->morph_data->weights ||
          snapshot->morph_weight_count >
              SIZE_MAX / sizeof(*snapshot->morph_weights))
        return false;
      snapshot->morph_weights = malloc(snapshot->morph_weight_count *
                                       sizeof(*snapshot->morph_weights));
      if (!snapshot->morph_weights)
        return false;
      memcpy(snapshot->morph_weights, mesh->morph_data->weights,
             snapshot->morph_weight_count * sizeof(*snapshot->morph_weights));
    }
  }
  snapshot->bone_override_capacity = mesh->bone_override_capacity;
  if (snapshot->bone_override_capacity) {
    if (!mesh->bone_overrides)
      return false;
    snapshot->bone_overrides = malloc(snapshot->bone_override_capacity *
                                      sizeof(*snapshot->bone_overrides));
    if (!snapshot->bone_overrides)
      return false;
    memcpy(snapshot->bone_overrides, mesh->bone_overrides,
           snapshot->bone_override_capacity *
               sizeof(*snapshot->bone_overrides));
  }
  return true;
}

static int32_t editor_duplicate_instance_group(const GLTFInstance *instance) {
  if (!scene || !instance)
    return -1;
  const int32_t start = (int32_t)instance->mesh_start_index;
  const int32_t end = start + (int32_t)instance->mesh_count;
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    const SceneNode *node = &scene->tree.nodes[i];
    if (node->mesh_index >= 0 || node->sdf_index >= 0)
      continue;
    for (int32_t child = node->first_child; child >= 0;
         child = scene->tree.nodes[child].next_sibling) {
      const int32_t mesh = scene->tree.nodes[child].mesh_index;
      if (mesh >= start && mesh < end)
        return i;
    }
  }
  return -1;
}

static bool editor_duplicate_snapshot_instance(GLTFInstance *instance,
                                               int mesh_index,
                                               bool whole_instance) {
  if (!scene || !instance || !instance->source_path ||
      !*instance->source_path || instance->mesh_count == 0 ||
      instance->mesh_start_index > scene->meshes.count ||
      instance->mesh_count > scene->meshes.count - instance->mesh_start_index ||
      mesh_index < (int)instance->mesh_start_index ||
      mesh_index >= (int)(instance->mesh_start_index + instance->mesh_count) ||
      ed_pending_duplicate.active)
    return false;

  OmdlSceneGraph *graph = instance->gltf_data;
  if (!graph || !graph->nodes || !graph->node_count)
    return false;
  EditorPendingDuplicate pending = {
      .active = true,
      .target = scene,
      .whole_instance = whole_instance,
      .source_mesh_start = instance->mesh_start_index,
      .source_mesh_count = instance->mesh_count,
      .selected_mesh_offset = mesh_index - (int)instance->mesh_start_index,
      .tree_start = scene->tree.count,
      .node_count = graph->node_count,
  };
  glm_mat4_copy(instance->instance_transform, pending.instance_transform);

  pending.meshes = calloc(pending.source_mesh_count, sizeof(*pending.meshes));
  pending.nodes = malloc(pending.node_count * sizeof(*pending.nodes));
  if (!pending.meshes || !pending.nodes) {
    editor_duplicate_snapshot_clear(&pending);
    return false;
  }
  memcpy(pending.nodes, graph->nodes,
         pending.node_count * sizeof(*pending.nodes));
  if (graph->local_transforms) {
    pending.local_transforms =
        malloc(pending.node_count * sizeof(*pending.local_transforms));
    if (!pending.local_transforms) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.local_transforms, graph->local_transforms,
           pending.node_count * sizeof(*pending.local_transforms));
  }
  if (graph->world_transforms) {
    pending.world_transforms =
        malloc(pending.node_count * sizeof(*pending.world_transforms));
    if (!pending.world_transforms) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.world_transforms, graph->world_transforms,
           pending.node_count * sizeof(*pending.world_transforms));
  }
  if (graph->script_translations) {
    pending.script_translations =
        malloc(pending.node_count * sizeof(*pending.script_translations));
    if (!pending.script_translations) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.script_translations, graph->script_translations,
           pending.node_count * sizeof(*pending.script_translations));
  }
  for (size_t i = 0; i < pending.source_mesh_count; ++i) {
    if (!editor_duplicate_snapshot_mesh(
            &pending.meshes[i],
            &scene->meshes.items[pending.source_mesh_start + i])) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
  }

  const int32_t group = editor_duplicate_instance_group(instance);
  if (group >= 0) {
    snprintf(pending.group_name, sizeof(pending.group_name), "%s",
             scene->tree.nodes[group].name);
  } else {
    const char *base = strrchr(instance->source_path, '/');
    base = base ? base + 1 : instance->source_path;
    snprintf(pending.group_name, sizeof(pending.group_name), "%s", base);
  }
  ed_pending_duplicate = pending;
  if (!editor_async_gltf_request(instance->source_path)) {
    editor_duplicate_snapshot_clear(&ed_pending_duplicate);
    return false;
  }
  message(MSG_INFO, "Loading duplicate for placement");
  return true;
}

static void editor_duplicate_remove_mesh_tree(int mesh_index) {
  if (!scene)
    return;
  for (;;) {
    int32_t node_index = -1;
    for (int32_t i = 1; i < scene->tree.count; ++i) {
      if (scene->tree.nodes[i].mesh_index == mesh_index) {
        node_index = i;
        break;
      }
    }
    if (node_index < 0)
      return;
    while (scene->tree.nodes[node_index].first_child >= 0) {
      const int32_t child = scene->tree.nodes[node_index].first_child;
      scene_tree_remove_node(child);
      node_index = -1;
      for (int32_t i = 1; i < scene->tree.count; ++i) {
        if (scene->tree.nodes[i].mesh_index == mesh_index) {
          node_index = i;
          break;
        }
      }
      if (node_index < 0)
        return;
    }
    scene_tree_remove_node(node_index);
  }
}

static void editor_duplicate_remove_gltf_tree(GLTFInstance *instance,
                                              const char *group_name) {
  if (!scene || !instance)
    return;
  const int start = (int)instance->mesh_start_index;
  const int count = (int)instance->mesh_count;
  for (int mesh = start + count - 1; mesh >= start; --mesh)
    editor_duplicate_remove_mesh_tree(mesh);
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if (node->mesh_index < 0 && node->sdf_index < 0 && node->first_child < 0 &&
        group_name && strcmp(node->name, group_name) == 0) {
      scene_tree_remove_node(i);
      return;
    }
  }
}

static void editor_duplicate_discard_latest_instance(void) {
  if (!scene || !scene->gltf_instance_count)
    return;
  GLTFInstance *instance =
      &scene->gltf_instances[scene->gltf_instance_count - 1];
  const int32_t group = editor_duplicate_instance_group(instance);
  char group_name[128] = {0};
  if (group >= 0)
    snprintf(group_name, sizeof(group_name), "%s",
             scene->tree.nodes[group].name);
  editor_duplicate_remove_gltf_tree(instance, group >= 0 ? group_name : NULL);
  delete_gltf_instance(instance);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
}

static bool
editor_duplicate_copy_mesh_state(Mesh *destination,
                                 const EditorDuplicateMeshSnapshot *snapshot) {
  Mesh geometry = *destination;
  Mesh state = snapshot->values;
  state.name = geometry.name;
  state.node = geometry.node;
  state.texture = geometry.texture;
  state.morph_data = geometry.morph_data;
  state.bone_overrides = geometry.bone_overrides;
  state.bone_override_capacity = geometry.bone_override_capacity;
  state.foreign_identity = 0;
  state.megaBaseVertex = geometry.megaBaseVertex;
  state.megaBaseIndex = geometry.megaBaseIndex;
  state.dynamicBaseVertex = geometry.dynamicBaseVertex;
  state.vertexCount = geometry.vertexCount;
  state.indexCount = geometry.indexCount;
  state.meshletCount = geometry.meshletCount;
  state.megaBaseMeshlet = geometry.megaBaseMeshlet;
  state.megaBaseMeshletVertex = geometry.megaBaseMeshletVertex;
  state.megaBaseMeshletTriangle = geometry.megaBaseMeshletTriangle;
  glm_vec3_copy(geometry.aabbMin, state.aabbMin);
  glm_vec3_copy(geometry.aabbMax, state.aabbMax);
  state.jointOffset = geometry.jointOffset;
  state.jointCount = geometry.jointCount;
  state.morphDeltaOffset = geometry.morphDeltaOffset;
  state.morphWeightOffset = geometry.morphWeightOffset;
  state.morphCount = geometry.morphCount;
  state.physics_body_id = 0;
  *destination = state;

  if (snapshot->morph_weight_count &&
      (!destination->morph_data ||
       snapshot->morph_weight_count != destination->morph_data->target_count ||
       !snapshot->morph_weights || !destination->morph_data->weights))
    return false;
  if (snapshot->morph_weight_count)
    memcpy(destination->morph_data->weights, snapshot->morph_weights,
           snapshot->morph_weight_count * sizeof(*snapshot->morph_weights));
  if (snapshot->bone_override_capacity) {
    MeshBoneOverride *overrides =
        malloc(snapshot->bone_override_capacity * sizeof(*overrides));
    if (!overrides || !snapshot->bone_overrides) {
      free(overrides);
      return false;
    }
    memcpy(overrides, snapshot->bone_overrides,
           snapshot->bone_override_capacity * sizeof(*overrides));
    free(destination->bone_overrides);
    destination->bone_overrides = overrides;
    destination->bone_override_capacity = snapshot->bone_override_capacity;
  }
  return true;
}

static bool editor_duplicate_select_gltf_group(size_t instance_index) {
  if (!scene || instance_index >= scene->gltf_instance_count)
    return false;
  int32_t group =
      editor_duplicate_instance_group(&scene->gltf_instances[instance_index]);
  if (group < 0)
    return false;
  SceneNode *node = &scene->tree.nodes[group];
  ObsMonadHierarchySelectionAction action;
  if (!obs_monad_live_editor_hierarchy_selection(group, node->selected, false,
                                                 -1, &action) ||
      action != OBS_MONAD_HIERARCHY_SELECT_SINGLE ||
      !hierarchy_apply_selection_effect(action, node))
    return false;
  editor.hierarchy.selected_index = group;
  if (!obs_monad_live_editor_hierarchy_anchor(&group, true))
    return false;
  (void)editor_set_inspector_mode("default");
  hierarchy_sync_active_selection(group);
  return editor.inspector.selected_mesh_index >= 0;
}

static bool editor_duplicate_start_placement(int mesh_index,
                                             int gltf_instance_index,
                                             bool whole_instance,
                                             int tree_start) {
  s_duplicate_mesh_index = mesh_index;
  s_duplicate_gltf_instance_index = gltf_instance_index;
  s_duplicate_tree_start = tree_start;
  ed_duplicate_placement_active = true;
  if (whole_instance) {
    if (!editor_duplicate_select_gltf_group((size_t)gltf_instance_index)) {
      editor_duplicate_cancel_placement();
      return false;
    }
  } else {
    hierarchy_select(mesh_index);
    if (editor.inspector.selected_mesh_index != mesh_index) {
      editor_duplicate_cancel_placement();
      return false;
    }
  }
  if (!editor_transform_begin(EDITOR_TRANSFORM_TRANSLATE)) {
    editor_duplicate_cancel_placement();
    return false;
  }
  keychord_clear_prefix_arg();
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(true);
  return true;
}

bool editor_duplicate_complete_async(void) {
  EditorPendingDuplicate *pending = &ed_pending_duplicate;
  if (!pending->active || !pending->target) {
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  if (pending->target != scene) {
    Scene *active_scene = scene;
    scene = pending->target;
    editor_duplicate_discard_latest_instance();
    scene = active_scene;
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  if (!scene->gltf_instance_count) {
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  const size_t instance_index = scene->gltf_instance_count - 1;
  GLTFInstance *instance = &scene->gltf_instances[instance_index];
  if (!instance->mesh_count ||
      instance->mesh_count != pending->source_mesh_count ||
      scene->tree.count <= pending->tree_start ||
      instance->mesh_start_index + instance->mesh_count > scene->meshes.count) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  OmdlSceneGraph *graph = instance->gltf_data;
  if (!graph || graph->node_count != pending->node_count) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }

  glm_mat4_copy(pending->instance_transform, instance->instance_transform);
  for (size_t i = 0; i < pending->node_count; ++i) {
    OmdlNode *target = &graph->nodes[i];
    const OmdlNode *source = &pending->nodes[i];
    memcpy(target->translation, source->translation, sizeof(vec3));
    memcpy(target->rotation, source->rotation, sizeof(versor));
    memcpy(target->scale, source->scale, sizeof(vec3));
    memcpy(target->base_matrix, source->base_matrix, sizeof(mat4));
  }
  if (pending->local_transforms && graph->local_transforms)
    memcpy(graph->local_transforms, pending->local_transforms,
           pending->node_count * sizeof(mat4));
  if (pending->world_transforms && graph->world_transforms)
    memcpy(graph->world_transforms, pending->world_transforms,
           pending->node_count * sizeof(mat4));
  if (pending->script_translations && graph->script_translations)
    memcpy(graph->script_translations, pending->script_translations,
           pending->node_count * sizeof(vec3));
  for (size_t i = 0; i < pending->source_mesh_count; ++i) {
    Mesh *target = &scene->meshes.items[instance->mesh_start_index + i];
    if (!editor_duplicate_copy_mesh_state(target, &pending->meshes[i])) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    if (target->collider_type)
      physics_rebuild_mesh(target);
  }

  const int start = (int)instance->mesh_start_index;
  const int tree_start = pending->tree_start;
  const bool whole_instance = pending->whole_instance;
  const int selected_offset = pending->selected_mesh_offset;
  char unique_group[128];
  snprintf(unique_group, sizeof(unique_group), "Copy of %.112s",
           pending->group_name);
  for (unsigned suffix = 2;; ++suffix) {
    bool collision = false;
    for (int32_t i = 1; i < scene->tree.count; ++i)
      collision |= strcmp(scene->tree.nodes[i].name, unique_group) == 0;
    if (!collision)
      break;
    snprintf(unique_group, sizeof(unique_group), "Copy of %.100s (%u)",
             pending->group_name, suffix);
  }
  const int32_t old_group = editor_duplicate_instance_group(instance);
  if (old_group < 0) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  snprintf(scene->tree.nodes[old_group].name,
           sizeof(scene->tree.nodes[old_group].name), "%s", unique_group);

  int selected_mesh = start;
  if (!whole_instance) {
    const int remove_target = start + selected_offset;
    editor_duplicate_remove_gltf_tree(instance, unique_group);
    for (int mesh = start + (int)instance->mesh_count - 1; mesh >= start;
         --mesh) {
      if (mesh != remove_target)
        scene_remove_mesh(mesh);
    }
    instance = &scene->gltf_instances[instance_index];
    instance->mesh_start_index = (size_t)start;
    instance->mesh_count = 1;
    selected_mesh = start;
    for (uint32_t node = 0; node < graph->node_count; ++node) {
      const int32_t mesh_idx = graph->nodes[node].mesh_idx;
      graph->nodes[node].mesh_idx = mesh_idx == selected_offset ? 0 : -1;
    }
    if (!instance->source_path) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    scene_tree_register_gltf(scene, instance, instance->source_path);
    const int32_t group = editor_duplicate_instance_group(instance);
    if (group < 0) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    snprintf(scene->tree.nodes[group].name,
             sizeof(scene->tree.nodes[group].name), "%s", unique_group);
  }

  scene_bump_gltf_revision(scene);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
  const bool started = editor_duplicate_start_placement(
      selected_mesh, (int)instance_index, whole_instance, tree_start);
  editor_duplicate_snapshot_clear(pending);
  return started;
}

void editor_duplicate_cancel_placement(void) {
  if (!ed_duplicate_placement_active)
    return;
  ed_duplicate_placement_active = false;
  if (s_duplicate_gltf_instance_index >= 0 &&
      s_duplicate_gltf_instance_index < (int)scene->gltf_instance_count) {
    GLTFInstance *instance =
        &scene->gltf_instances[s_duplicate_gltf_instance_index];
    char group_name[sizeof(scene->tree.nodes[0].name)] = {0};
    const int32_t group = editor_duplicate_instance_group(instance);
    if (group >= 0)
      snprintf(group_name, sizeof(group_name), "%s",
               scene->tree.nodes[group].name);
    editor_duplicate_remove_gltf_tree(instance, group >= 0 ? group_name : NULL);
    delete_gltf_instance(instance);
  } else if (s_duplicate_mesh_index >= 0 &&
             s_duplicate_mesh_index < (int)scene->meshes.count) {
    editor_duplicate_remove_mesh_tree(s_duplicate_mesh_index);
    scene_remove_mesh(s_duplicate_mesh_index);
  }
  s_duplicate_mesh_index = -1;
  s_duplicate_gltf_instance_index = -1;
  bool restored = false;
  if (s_duplicate_source_whole_gltf &&
      s_duplicate_source_gltf_instance_index >= 0 &&
      s_duplicate_source_gltf_instance_index < (int)scene->gltf_instance_count)
    restored = editor_duplicate_select_gltf_group(
        (size_t)s_duplicate_source_gltf_instance_index);
  else if (s_duplicate_source_mesh_index >= 0 &&
           s_duplicate_source_mesh_index < (int)scene->meshes.count) {
    hierarchy_select(s_duplicate_source_mesh_index);
    restored =
        editor.inspector.selected_mesh_index == s_duplicate_source_mesh_index;
    if (!restored) {
      inspector_select_mesh(s_duplicate_source_mesh_index);
      restored =
          editor.inspector.selected_mesh_index == s_duplicate_source_mesh_index;
    }
  }
  if (!restored)
    inspector_deselect();
  s_duplicate_source_mesh_index = -1;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
}

void editor_duplicate_finish_placement(void) {
  if (!ed_duplicate_placement_active)
    return;
  ed_duplicate_placement_active = false;
  s_duplicate_mesh_index = -1;
  s_duplicate_gltf_instance_index = -1;
  s_duplicate_source_mesh_index = -1;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
}

static bool editor_duplicate_standalone_mesh(int source_index) {
  if (!scene || source_index < 0 || source_index >= (int)scene->meshes.count ||
      scene->tree.count > SCENE_TREE_MAX_NODES - 3)
    return false;
  const Mesh source = scene->meshes.items[source_index];
  if (source.jointCount > 0 || source.megaBaseVertex == UINT32_MAX) {
    message(MSG_ERROR,
            "Dynamic or skinned mesh duplication requires a glTF instance");
    return false;
  }
  Mesh duplicate = source;
  char name[256];
  snprintf(name, sizeof(name), "Copy of %.240s",
           source.name ? source.name : "Mesh");
  duplicate.name = strdup(name);
  duplicate.node = NULL;
  duplicate.morph_data = NULL;
  duplicate.bone_overrides = NULL;
  duplicate.looseEdges = NULL;
  duplicate.physics_body_id = 0;
  duplicate.foreign_identity = 0;
  if (!duplicate.name)
    return false;
  if (source.looseEdgeCount) {
    if (!source.looseEdges ||
        source.looseEdgeCount > SIZE_MAX / (2 * sizeof(*source.looseEdges))) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    const size_t edge_index_count = (size_t)source.looseEdgeCount * 2;
    duplicate.looseEdges =
        malloc(edge_index_count * sizeof(*duplicate.looseEdges));
    if (!duplicate.looseEdges) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    memcpy(duplicate.looseEdges, source.looseEdges,
           edge_index_count * sizeof(*duplicate.looseEdges));
  }
  if (source.morph_data) {
    duplicate.morph_data = calloc(1, sizeof(*duplicate.morph_data));
    if (!duplicate.morph_data) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    duplicate.morph_data->target_count = source.morph_data->target_count;
    if (source.morph_data->target_count) {
      if (!source.morph_data->weights ||
          source.morph_data->target_count > SIZE_MAX / sizeof(float)) {
        mesh_destroy(VK_NULL_HANDLE, &duplicate);
        return false;
      }
      duplicate.morph_data->weights =
          malloc(source.morph_data->target_count * sizeof(float));
      if (!duplicate.morph_data->weights) {
        mesh_destroy(VK_NULL_HANDLE, &duplicate);
        return false;
      }
      memcpy(duplicate.morph_data->weights, source.morph_data->weights,
             source.morph_data->target_count * sizeof(float));
    }
  }
  if (source.bone_override_capacity) {
    if (!source.bone_overrides) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    duplicate.bone_overrides = malloc(source.bone_override_capacity *
                                      sizeof(*duplicate.bone_overrides));
    if (!duplicate.bone_overrides) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    memcpy(duplicate.bone_overrides, source.bone_overrides,
           source.bone_override_capacity * sizeof(*duplicate.bone_overrides));
  }
  if (!meshes_reserve(&scene->meshes, scene->meshes.count + 1) ||
      !meshes_append_prepared(&scene->meshes, &duplicate, 1)) {
    mesh_destroy(VK_NULL_HANDLE, &duplicate);
    return false;
  }
  const int index = (int)scene->meshes.count - 1;
  const int32_t node = scene_tree_add_node(&scene->tree, name, 0, index);
  if (node < 0) {
    scene_remove_mesh(index);
    return false;
  }
  scene->meshes.items[index].node = (void *)(uintptr_t)node;
  scene_tree_add_node(&scene->tree, "Material", node, -1);
  if (scene->meshes.items[index].collider_type)
    physics_rebuild_mesh(&scene->meshes.items[index]);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
  return editor_duplicate_start_placement(index, -1, false,
                                          scene->tree.count - 2);
}

void editor_duplicate_selected(void) {
  if (ed_duplicate_placement_active || ed_pending_duplicate.active ||
      ed_grab_active) {
    message(MSG_WARNING, "Finish the current duplicate placement first");
    return;
  }
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (!scene || mesh_index < 0 || mesh_index >= (int)scene->meshes.count) {
    message(MSG_WARNING, "Select a mesh or glTF hierarchy group to duplicate");
    return;
  }
  s_duplicate_source_mesh_index = mesh_index;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
  GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
  if (!instance) {
    if (!editor_duplicate_standalone_mesh(mesh_index)) {
      s_duplicate_source_mesh_index = -1;
      message(MSG_ERROR, "Could not duplicate selected mesh");
    }
    return;
  }
  s_duplicate_source_gltf_instance_index =
      (int)(instance - scene->gltf_instances);
  const bool whole_instance = editor_gltf_group_is_selected(instance);
  s_duplicate_source_whole_gltf = whole_instance;
  if (!editor_duplicate_snapshot_instance(instance, mesh_index,
                                          whole_instance)) {
    s_duplicate_source_mesh_index = -1;
    s_duplicate_source_gltf_instance_index = -1;
    s_duplicate_source_whole_gltf = false;
    message(MSG_ERROR, "Could not prepare the selected glTF duplicate");
  }
}
