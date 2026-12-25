/// outliner — the scene tree panel
#include "editor_internal.h"
#include "hierarchy_selection_internal.h"
#include "scene_buffers.h"

/// State

bool editor_show_bones = true;
static bool s_hier_needs_scroll = false;
char ed_gltf_import_path[FILE_MANAGER_MAX_PATH];
TreeViewState ed_hier_tree_state;
static TreeViewItem s_hier_items[SCENE_TREE_MAX_NODES];
static int32_t s_hier_selection_nodes[SCENE_TREE_MAX_NODES];
static int s_hier_item_count;

/// Implementation

// Expands all ancestor SceneTree nodes for a given mesh index so it is visible
// in the hierarchy.
void scene_tree_expand_to_mesh(int mesh_index) {
  for (int i = 0; i < scene->tree.count; i++) {
    if (scene->tree.nodes[i].mesh_index == mesh_index) {
      int p = scene->tree.nodes[i].parent;
      while (p >= 0) {
        scene->tree.nodes[p].expanded = true;
        p = scene->tree.nodes[p].parent;
      }
      break;
    }
  }
  s_hier_needs_scroll = true;
}

static void hier_on_select(int index, const TreeViewItem *item) {
  int32_t clicked_idx = (int32_t)(uintptr_t)item->user_data;
  if (clicked_idx < 0 || clicked_idx >= scene->tree.count)
    return;
  int32_t node_idx = hierarchy_selection_node(item);
  if (node_idx < 0)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  SceneNode *clicked_node = &scene->tree.nodes[clicked_idx];
  SceneNode *material_parent = NULL;
  if (item->tag == 0 && strcmp(clicked_node->name, "Material") == 0 &&
      clicked_node->parent >= 0)
    material_parent = &scene->tree.nodes[clicked_node->parent];

  bool control =
      hierarchy_modifier_down(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL);
  bool shift =
      hierarchy_modifier_down(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT);
  int32_t anchor = -1;
  if (!obs_monad_live_editor_hierarchy_anchor(&anchor, false)) {
    fprintf(stderr, "Monad hierarchy anchor is unavailable\n");
    return;
  }
  int32_t anchor_row = -1;
  for (int i = 0; i < s_hier_item_count; ++i) {
    if (s_hier_selection_nodes[i] == anchor) {
      anchor_row = i;
      break;
    }
  }
  ObsMonadHierarchySelectionAction selection_action;
  if (!obs_monad_live_editor_hierarchy_selection(
          node_idx, control, shift, anchor_row, &selection_action)) {
    fprintf(stderr, "Monad hierarchy selection policy failed\n");
    return;
  }
  if (selection_action == OBS_MONAD_HIERARCHY_SELECT_RANGE) {
    int32_t first_row = -1;
    int32_t last_row = -1;
    if (!obs_monad_live_editor_hierarchy_range_bounds(
            anchor_row, index, s_hier_item_count, &first_row, &last_row) ||
        first_row < 0) {
      fprintf(stderr, "Monad hierarchy range policy failed\n");
      return;
    }
    editor_hierarchy_add_range(&scene->tree, s_hier_selection_nodes,
                               s_hier_item_count, first_row, last_row);
  } else {
    if (!hierarchy_apply_selection_effect(selection_action, node)) {
      fprintf(stderr, "Monad hierarchy node selection policy failed\n");
      return;
    }
  }
  editor_hierarchy_promote_complete_gltfs(scene);
  hierarchy_sync_active_selection(node_idx);

  // Synthetic nodes (Skeleton tag=1, Collider tag=2) store the PARENT mesh
  // node index in user_data. The node itself IS the mesh node.
  if (item->tag == 1) {
    if (node->mesh_index >= 0) {
      hierarchy_sync_active_selection(node_idx);
      (void)editor_set_inspector_mode("skeleton");
    }
    return;
  }
  if (item->tag == 2) {
    if (node->mesh_index >= 0) {
      hierarchy_sync_active_selection(node_idx);
      (void)editor_set_inspector_mode("collider");
    }
    return;
  }

  // Material children map to their mesh for selection, but retain the
  // material-specific inspector mode so Delete removes the material rather
  // than the owning mesh.
  if (material_parent &&
      (material_parent->mesh_index >= 0 || material_parent->sdf_index >= 0)) {
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("material");
    if (material_parent->sdf_index >= 0)
      editor.hierarchy.selected_index = index;
    return;
  }

  // Real scene tree node (tag == 0)
  if (node->mesh_index >= 0) {
    // Regular mesh node
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("default");
  } else if (node->sdf_index >= 0) {
    // SDF node
    editor.hierarchy.selected_index = index;
    (void)editor_set_inspector_mode("default");
    hierarchy_sync_active_selection(node_idx);
  } else {
    // Group nodes remain independently selectable for visibility/deletion.
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("default");
  }
}

static void hier_on_toggle_expand(int index, const TreeViewItem *item) {
  (void)index;
  if (item->tag == 1 || item->tag == 2)
    return; // Synthetic nodes never expand
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (!node)
    return;
  bool target_expanded = false;
  if (obs_monad_live_editor_hierarchy_expansion(node->expanded,
                                                &target_expanded))
    node->expanded = target_expanded;
}

static void update_effective_visibility(int32_t node_idx, bool parent_visible) {
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  bool effective = parent_visible && node->visible;

  if (node->mesh_index >= 0 && node->mesh_index < (int)scene->meshes.count) {
    scene->meshes.items[node->mesh_index].visible = effective;
  }

  int32_t child = node->first_child;
  while (child >= 0) {
    update_effective_visibility(child, effective);
    child = scene->tree.nodes[child].next_sibling;
  }
}

static void hier_on_toggle_visibility(int index, const TreeViewItem *item) {
  (void)index;
  if (item->tag == 1) {
    bool target_visible = false;
    if (obs_monad_live_editor_hierarchy_visibility(editor_show_bones,
                                                   &target_visible))
      editor_show_bones = target_visible;
    return;
  }
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (node && node->kind != OBS_SCENE_NODE_CAMERA) {
    bool target_visible = false;
    if (!obs_monad_live_editor_hierarchy_visibility(node->visible,
                                                    &target_visible))
      return;
    node->visible = target_visible;
    update_effective_visibility(0, true);
    flushSdfSSBO();
    markMeshesSSBODirty(&context);
  }
}

void toggle_selected_visibility(void) {
  bool found = false;
  bool any_visible = false;
  for (int i = 1; i < scene->tree.count; i++)
    if (scene->tree.nodes[i].selected &&
        scene->tree.nodes[i].kind != OBS_SCENE_NODE_CAMERA) {
      found = true;
      any_visible |= scene->tree.nodes[i].visible;
    }
  if (!found && editor.inspector.selected_mesh_index >= 0) {
    for (int i = 1; i < scene->tree.count; i++) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->mesh_index == editor.inspector.selected_mesh_index) {
        node->selected = true;
        found = true;
        any_visible = node->visible;
        break;
      }
    }
  }
  if (!found)
    return;
  bool target_visible = false;
  if (!obs_monad_live_editor_hierarchy_visibility(any_visible,
                                                  &target_visible) ||
      !scene_tree_set_selected_visibility(&scene->tree, target_visible))
    return;
  update_effective_visibility(0, true);
  flushSdfSSBO();
  markMeshesSSBODirty(&context);
}

void render_hierarchy(Panel *panel, float px, float py, float pw,
                             float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  const char *asset_path = obs_scene_buffer_path(obs_scene_buffer_current());
  const char *asset_ext = asset_path ? strrchr(asset_path, '.') : NULL;
  const bool gltf_preview = asset_ext && (strcasecmp(asset_ext, ".gltf") == 0 ||
                                          strcasecmp(asset_ext, ".glb") == 0);
  float tree_top = cy + ch;
  if (gltf_preview) {
    const float button_h = 26.0f;
    tree_top = cy + ch - button_h - 14.0f;
    if (ed_text_button("Import into scene", OBS_ICON_PLUS, cx, tree_top + 8.0f,
                       button_h, true, NULL)) {
      const size_t path_length =
          strnlen(asset_path, sizeof(ed_gltf_import_path));
      if (path_length && path_length < sizeof(ed_gltf_import_path)) {
        memcpy(ed_gltf_import_path, asset_path, path_length + 1);
        ed_gltf_import_pending = true;
      } else {
        message(MSG_ERROR, "glTF path is too long to import");
      }
    }
  }

  if (scene->tree.count <= 1) {
    ObsSceneBuffer *buffer = obs_scene_buffer_current();
    const ObsSceneAssetState asset_state = obs_scene_buffer_asset_state(buffer);
    const char *key = ed_command_key("editor-open-add-menu-command");
    char hint[128];
    snprintf(hint, sizeof(hint), "Press %s to add something\nor drag a model in from Files",
             key ? key : "a");
    if (asset_state == OBS_SCENE_ASSET_LOADING)
      ed_empty(OBS_ICON_LOADING, "Loading", "", cx, cy, cw, ch);
    else if (asset_state == OBS_SCENE_ASSET_FAILED)
      ed_empty(OBS_ICON_ERROR, "Could not load this", asset_path, cx, cy, cw, ch);
    else
      ed_empty(OBS_ICON_SCENE, "The scene is empty", hint, cx, cy, cw, ch);
    return;
  }

  // ── Build flat display list via iterative DFS from root's children ───
  // We store (node_index, depth) pairs on the stack. The root node (index 0)
  // is virtual and never displayed — we start from its children.
  int item_count = 0;

  typedef struct {
    int32_t idx;
    int32_t depth;
    bool eff_vis;
    bool is_skel;
    bool is_collider;
  } StackEntry;
  static StackEntry stack[SCENE_TREE_MAX_NODES];
  int top = 0;

  // Push root's children in reverse sibling order so first child renders first
  {
    // Collect siblings of root's first_child into a temp array
    static int32_t rev[SCENE_TREE_MAX_NODES];
    int rev_count = 0;
    int32_t c = scene->tree.nodes[0].first_child;
    while (c >= 0 && rev_count < SCENE_TREE_MAX_NODES) {
      rev[rev_count++] = c;
      c = scene->tree.nodes[c].next_sibling;
    }
    // Push in reverse so first child is popped first
    for (int i = rev_count - 1; i >= 0; i--) {
      if (top < SCENE_TREE_MAX_NODES) {
        stack[top].idx = rev[i];
        stack[top].depth = 0;
        stack[top].eff_vis = true;
        stack[top].is_skel = false;
        stack[top].is_collider = false;
        top++;
      }
    }
  }

  while (top > 0 && item_count < SCENE_TREE_MAX_NODES) {
    StackEntry e = stack[--top]; // pop — read BEFORE any push
    int32_t node_idx = e.idx;
    int32_t d = e.depth;
    bool parent_eff_vis = e.eff_vis;
    bool is_skel_node = e.is_skel;

    SceneNode *node = &scene->tree.nodes[node_idx];
    bool is_collider_node = e.is_collider;
    bool is_sdf_node = (node->sdf_index >= 0 && node->mesh_index == -1 &&
                        strcmp(node->name, "Material") != 0 &&
                        strcmp(node->name, "Scene") != 0);
    bool is_camera_node = node->kind == OBS_SCENE_NODE_CAMERA;
    bool is_group = (node->mesh_index < 0 && !is_sdf_node && !is_camera_node);
    bool has_skel = false;
    bool has_collider = false;

    if (!is_group && node->mesh_index >= 0 &&
        node->mesh_index < (int)scene->meshes.count) {
      Mesh *m = &scene->meshes.items[node->mesh_index];
      if (m->jointCount > 0 || m->morphCount > 0)
        has_skel = true;
      if (m->collider_type > 0)
        has_collider = true;
    }

    bool has_tree_children = (node->first_child >= 0);
    bool curr_eff_vis = parent_eff_vis && node->visible;

    TreeViewItem *tv = &s_hier_items[item_count++];

    if (is_collider_node) {
      tv->name = "Collider";
      tv->type = TREE_ITEM_FILE;
      tv->tag = 2;
      tv->depth = d;
      tv->expanded = false;
      tv->selected =
          (node->mesh_index == editor.inspector.selected_mesh_index &&
           ed_inspector_show_collider_only);
      tv->selected |= node->selected;
      tv->icon = OBS_ICON_COLLIDER;
      tv->icon_tint = CT.collision;
      tv->has_visibility = false;
      tv->user_data = (void *)(uintptr_t)node_idx;
    } else if (is_skel_node) {
      tv->name = "Skeleton";
      tv->type = TREE_ITEM_FILE;
      tv->tag = 1; // 1 = Skeleton
      tv->depth = d;
      tv->expanded = false;
      tv->selected =
          (node->mesh_index == editor.inspector.selected_mesh_index &&
           ed_inspector_show_skeleton_only);
      tv->selected |= node->selected;
      tv->icon = OBS_ICON_SKELETON;
      tv->icon_tint = CT.bone;
      tv->has_visibility = true;
      tv->is_visible = editor_show_bones;
      tv->effective_visible = curr_eff_vis && editor_show_bones;
      tv->user_data = (void *)(uintptr_t)node_idx;
    } else {
      tv->name = node->name;
      tv->type = (is_group || is_sdf_node || has_skel || has_collider ||
                  has_tree_children)
                     ? TREE_ITEM_GROUP
                     : TREE_ITEM_FILE;
      if (is_group && strcmp(node->name, "Material") == 0)
        tv->type = TREE_ITEM_FILE;
      tv->tag = 0; // 0 = Standard Node
      tv->depth = d;
      tv->expanded = node->expanded;
      tv->selected =
          is_camera_node
              ? (editor.hierarchy.selected_index == node_idx && node->selected)
              : (!is_group && !is_sdf_node &&
                 node->mesh_index == editor.inspector.selected_mesh_index &&
                 !ed_inspector_show_skeleton_only &&
                 !ed_inspector_show_material_only &&
                 !ed_inspector_show_collider_only);
      tv->selected |= node->selected;
      if (is_sdf_node && node->sdf_index == g_selected_sdf_index &&
          !ed_inspector_show_material_only) {
        tv->selected = true;
      }
      if (is_group && strcmp(node->name, "Material") == 0 &&
          node->parent >= 0) {
        SceneNode *parent_node = &scene->tree.nodes[node->parent];
        if (parent_node->mesh_index == editor.inspector.selected_mesh_index &&
            ed_inspector_show_material_only) {
          tv->selected = true;
        } else if (parent_node->sdf_index == g_selected_sdf_index &&
                   ed_inspector_show_material_only) {
          tv->selected = true;
        }
      }

      bool is_gltf_root =
          is_group && node->parent == 0 && strcmp(node->name, "Material") != 0;
      if (is_camera_node) {
        tv->icon = OBS_ICON_CAMERA;
      } else if (is_group) {
        if (strcmp(node->name, "Material") == 0) {
          tv->icon = OBS_ICON_MATERIAL;
        } else {
          tv->icon = is_gltf_root ? OBS_ICON_MODEL : OBS_ICON_GROUP;
        }
      } else if (is_sdf_node) {
        if (scene->sdfs[node->sdf_index].type == SDF_TYPE_TERRAIN) {
          tv->icon = OBS_ICON_TERRAIN;
        } else {
          tv->icon = OBS_ICON_BLOB;
        }
      } else {
        tv->icon = node->mesh_index >= 0 &&
                           node->mesh_index < (int)scene->meshes.count &&
                           scene->meshes.items[node->mesh_index].is_text
                       ? OBS_ICON_TEXT
                       : OBS_ICON_CUBE;
      }

      tv->icon_tint =
          is_camera_node ? CT.accent
          : is_group
              ? (is_gltf_root ? CT.gltf : CT.accent)
              : (is_sdf_node ? CT.success : CT.blue);
      if (is_group && strcmp(node->name, "Material") == 0)
        tv->icon_tint = CT.red;
      tv->has_visibility = !is_camera_node;
      tv->is_visible = node->visible;
      tv->effective_visible = curr_eff_vis;
      tv->user_data = (void *)(uintptr_t)node_idx;

    }

    // Push children in reverse sibling order when this node is expanded
    if (!is_skel_node && !is_collider_node && node->expanded) {
      // Push synthetic collider node (popped before skeleton, so it appears
      // above it)
      if (!is_group && node->mesh_index >= 0 &&
          node->mesh_index < (int)scene->meshes.count) {
        Mesh *m = &scene->meshes.items[node->mesh_index];
        if (m->collider_type > 0) {
          if (top < SCENE_TREE_MAX_NODES) {
            stack[top].idx = node_idx;
            stack[top].depth = d + 1;
            stack[top].eff_vis = curr_eff_vis;
            stack[top].is_skel = false;
            stack[top].is_collider = true;
            top++;
          }
        }
      }
      // Push synthetic skeleton node first (so it gets popped last, appearing
      // below children)
      if (!is_group && node->mesh_index >= 0 &&
          node->mesh_index < (int)scene->meshes.count) {
        Mesh *m = &scene->meshes.items[node->mesh_index];
        if (m->jointCount > 0 || m->morphCount > 0) {
          if (top < SCENE_TREE_MAX_NODES) {
            stack[top].idx = node_idx;
            stack[top].depth = d + 1;
            stack[top].eff_vis = curr_eff_vis;
            stack[top].is_skel = true;
            stack[top].is_collider = false;
            top++;
          }
        }
      }

      int32_t children[256];
      int child_count = 0;
      int32_t cc = node->first_child;
      while (cc >= 0 && child_count < 256) {
        children[child_count++] = cc;
        cc = scene->tree.nodes[cc].next_sibling;
      }
      for (int i = child_count - 1; i >= 0; i--) {
        if (top < SCENE_TREE_MAX_NODES) {
          stack[top].idx = children[i];
          stack[top].depth = d + 1;
          stack[top].eff_vis = curr_eff_vis;
          stack[top].is_skel = false;
          top++;
        }
      }
    }
  }

  // Sync selected index into hier state
  s_hier_item_count = item_count;
  for (int i = 0; i < item_count; ++i)
    s_hier_selection_nodes[i] = hierarchy_selection_node(&s_hier_items[i]);
  ed_hier_tree_state.selected_index = -1;
  for (int i = 0; i < item_count; i++) {
    if (s_hier_items[i].selected) {
      ed_hier_tree_state.selected_index = i;
      break;
    }
  }

  static const TreeViewCallbacks hier_cb = {
      .on_select = hier_on_select,
      .on_toggle_expand = hier_on_toggle_expand,
      .on_toggle_visibility = hier_on_toggle_visibility,
  };

  if (s_hier_needs_scroll) {
    s_hier_needs_scroll = false;
    if (ed_hier_tree_state.selected_index >= 0)
      tree_view_reveal(&ed_hier_tree_state, ed_hier_tree_state.selected_index,
                       tree_top - cy);
  }
  tree_view_render(&ed_hier_tree_state, s_hier_items, item_count, cx - 6.0f, cy,
                   cw + 12.0f, tree_top - cy, NULL, &hier_cb);
}
