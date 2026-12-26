/// scene_select — what is selected, and where it is on screen
#include "editor_internal.h"
#include "editor_frames.h"
#include "gizmo.h"
#include "window.h"
#include "world_shape.h"
#include "hierarchy_selection_internal.h"

/// State

bool ed_selection_box_active;
vec2 ed_selection_box_start;
vec2 ed_selection_box_current;

/// Implementation

bool hierarchy_camera_selected(void) {
  const int index = editor.hierarchy.selected_index;
  return scene && index > 0 && index < scene->tree.count &&
         scene->tree.nodes[index].kind == OBS_SCENE_NODE_CAMERA &&
         scene->tree.nodes[index].selected;
}

int32_t hierarchy_selection_node(const TreeViewItem *item) {
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return -1;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (item->tag == 0 && strcmp(node->name, "Material") == 0 &&
      node->parent >= 0)
    return node->parent;
  return node_idx;
}

static void hierarchy_clear_selection(void) {
  for (int i = 0; i < scene->tree.count; i++) {
    scene->tree.nodes[i].selected = false;
    scene->tree.nodes[i].selected_group = false;
  }
}

bool
hierarchy_apply_selection_effect(ObsMonadHierarchySelectionAction action,
                                 SceneNode *node) {
  if (!node || action == OBS_MONAD_HIERARCHY_SELECT_RANGE)
    return false;
  bool clear_others = false;
  bool next_selected = false;
  bool next_selected_group = false;
  const bool is_group = node->kind != OBS_SCENE_NODE_CAMERA &&
                        node->mesh_index < 0 && node->sdf_index < 0;
  if (!obs_monad_live_editor_hierarchy_node_selection(
          action, node->selected, is_group, &clear_others, &next_selected,
          &next_selected_group))
    return false;
  if (clear_others)
    hierarchy_clear_selection();
  node->selected = next_selected;
  node->selected_group = next_selected_group;
  return true;
}

static bool editor_project_point(const vec3 point, vec2 screen) {
  float x = 0.0f;
  float y = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&x, &y, &width, &height);
  if (width <= 0.0f || height <= 0.0f)
    return false;
  mat4 view_projection;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, view_projection);
  vec4 world = {point[0], point[1], point[2], 1.0f};
  vec4 clip;
  glm_mat4_mulv(view_projection, world, clip);
  if (clip[3] <= 0.00001f)
    return false;
  screen[0] = x + (clip[0] / clip[3] * 0.5f + 0.5f) * width;
  screen[1] = y + (0.5f - clip[1] / clip[3] * 0.5f) * height;
  return true;
}

bool editor_snap_cursor_selected_mesh_for_platform(int platform) {
  if (!scene || !context.window || context.drawExtent.width == 0 ||
      context.drawExtent.height == 0)
    return false;
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[mesh_index];
  vec3 local_center;
  for (int axis = 0; axis < 3; ++axis)
    local_center[axis] = (mesh->aabbMin[axis] + mesh->aabbMax[axis]) * 0.5f;
  vec4 local = {local_center[0], local_center[1], local_center[2], 1.0f};
  vec4 world;
  glm_mat4_mulv(mesh->model, local, world);
  vec3 world_center = {world[0], world[1], world[2]};
  vec2 pixel;
  if (!editor_project_point(world_center, pixel))
    return false;
  int window_width = 0;
  int window_height = 0;
  glfwGetWindowSize(context.window, &window_width, &window_height);
  if (window_width <= 0 || window_height <= 0)
    return false;
  const double window_x =
      pixel[0] * (double)window_width / context.drawExtent.width;
  const double window_y =
      pixel[1] * (double)window_height / context.drawExtent.height;
  if (platform == GLFW_PLATFORM_WAYLAND) {
    if (glfwGetInputMode(context.window, GLFW_CURSOR) != GLFW_CURSOR_NORMAL)
      return false;
    int framebuffer_width = 0;
    int framebuffer_height = 0;
    glfwGetFramebufferSize(context.window, &framebuffer_width,
                           &framebuffer_height);
    if (framebuffer_width <= 0 || framebuffer_height <= 0)
      return false;
    editor_mouse_move(window_x * (double)framebuffer_width / window_width,
                      (window_height - window_y) * (double)framebuffer_height /
                          window_height);
    return true;
  }
  if (!obs_cursor_set_position(window_x, window_height - window_y)) {
    return false;
  }
  return true;
}

bool editor_snap_cursor_selected_mesh(void) {
  return editor_snap_cursor_selected_mesh_for_platform(glfwGetPlatform());
}

void editor_screen_bounds_include(EditorScreenBounds *bounds,
                                         const vec3 local_min,
                                         const vec3 local_max, mat4 model) {
  EditorScreenBounds projected = {0};
  for (int corner = 0; corner < 8; ++corner) {
    vec4 local = {(corner & 1) ? local_max[0] : local_min[0],
                  (corner & 2) ? local_max[1] : local_min[1],
                  (corner & 4) ? local_max[2] : local_min[2], 1.0f};
    vec4 world4;
    glm_mat4_mulv(model, local, world4);
    vec3 world = {world4[0], world4[1], world4[2]};
    vec2 screen;
    if (!editor_project_point(world, screen))
      return;
    if (!projected.valid) {
      projected.min_x = projected.max_x = screen[0];
      projected.min_y = projected.max_y = screen[1];
      projected.valid = true;
    } else {
      projected.min_x = fminf(projected.min_x, screen[0]);
      projected.min_y = fminf(projected.min_y, screen[1]);
      projected.max_x = fmaxf(projected.max_x, screen[0]);
      projected.max_y = fmaxf(projected.max_y, screen[1]);
    }
  }
  if (!projected.valid)
    return;
  if (!bounds->valid) {
    *bounds = projected;
    return;
  }
  bounds->min_x = fminf(bounds->min_x, projected.min_x);
  bounds->min_y = fminf(bounds->min_y, projected.min_y);
  bounds->max_x = fmaxf(bounds->max_x, projected.max_x);
  bounds->max_y = fmaxf(bounds->max_y, projected.max_y);
}

bool editor_scene_node_visible(int32_t index) {
  for (int32_t node = index; node >= 0; node = scene->tree.nodes[node].parent) {
    if (node >= scene->tree.count || !scene->tree.nodes[node].visible)
      return false;
  }
  return true;
}

EditorScreenBounds
editor_scene_node_screen_bounds(const SceneNode *node) {
  EditorScreenBounds bounds = {0};
  if (!node)
    return bounds;
  if (node->mesh_index >= 0 &&
      node->mesh_index < (int32_t)scene->meshes.count) {
    const Mesh *mesh = &scene->meshes.items[node->mesh_index];
    editor_screen_bounds_include(&bounds, mesh->aabbMin, mesh->aabbMax,
                                 mesh->model);
  } else if (node->sdf_index >= 0 &&
             node->sdf_index < (int32_t)scene->sdf_count) {
    const SdfPrimitive *primitive = &scene->sdfs[node->sdf_index];
    vec3 extent = {1.0f, 1.0f, 1.0f};
    if (!obs_world_shape_extent(primitive, extent) && primitive->world)
      return bounds; /* it has no end */
    vec3 minimum = {-extent[0], -extent[1], -extent[2]};
    vec3 maximum = {extent[0], extent[1], extent[2]};
    mat4 model;
    glm_mat4_inv(primitive->inverseTransform, model);
    editor_screen_bounds_include(&bounds, minimum, maximum, model);
  }
  return bounds;
}

static bool editor_selection_box_clamp_to_viewport(float *x, float *y,
                                                   bool require_inside) {
  if (!x || !y)
    return false;
  float left = 0.0f;
  float bottom = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&left, &bottom, &width, &height);
  if (width <= 0.0f || height <= 0.0f ||
      (require_inside &&
       (*x < left || *x > left + width || *y < bottom || *y > bottom + height)))
    return false;
  *x = clampf(*x, left, left + width);
  *y = clampf(*y, bottom, bottom + height);
  return true;
}

void editor_selection_box_begin(float x, float y) {
  if (!editor_selection_box_clamp_to_viewport(&x, &y, true))
    return;
  hierarchy_clear_selection();
  inspector_deselect();
  ed_selection_box_active = true;
  ed_selection_box_start[0] = ed_selection_box_current[0] = x;
  ed_selection_box_start[1] = ed_selection_box_current[1] = y;
}

void editor_selection_box_update(float x, float y) {
  if (!ed_selection_box_active)
    return;
  float clamped_x = x;
  float clamped_y = y;
  if (!editor_selection_box_clamp_to_viewport(&clamped_x, &clamped_y, false))
    return;
  ed_selection_box_current[0] = clamped_x;
  ed_selection_box_current[1] = clamped_y;
}

bool editor_selection_box_active(void) { return ed_selection_box_active; }

void editor_selection_box_end(float x, float y) {
  if (!ed_selection_box_active)
    return;
  editor_selection_box_update(x, y);
  ed_selection_box_active = false;
  x = ed_selection_box_current[0];
  y = ed_selection_box_current[1];
  const float x0 = fminf(ed_selection_box_start[0], x);
  const float y0 = fminf(ed_selection_box_start[1], y);
  const float x1 = fmaxf(ed_selection_box_start[0], x);
  const float y1 = fmaxf(ed_selection_box_start[1], y);
  bool drag_active = false;
  if (!obs_monad_live_editor_viewport_marquee_drag_active(
          x - ed_selection_box_start[0], y - ed_selection_box_start[1],
          &drag_active) ||
      !drag_active)
    return;
  bool contain = false;
  if (!obs_monad_live_editor_viewport_marquee_requires_containment(
          x >= ed_selection_box_start[0], &contain))
    return;

  hierarchy_clear_selection();
  int32_t first_node = -1;
  int first_count = 0;
  int first_mesh = -1;
  int first_sdf = -1;
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if ((node->mesh_index < 0 && node->sdf_index < 0) ||
        !editor_scene_node_visible(i))
      continue;
    EditorScreenBounds bounds = editor_scene_node_screen_bounds(node);
    if (!bounds.valid)
      continue;
    bool selected = false;
    if (!obs_monad_live_editor_viewport_marquee_bounds_match(
            bounds.min_x, bounds.min_y, bounds.max_x, bounds.max_y, x0, y0, x1,
            y1, contain, &selected))
      return;
    if (!selected)
      continue;
    node->selected = true;
    node->selected_group = false;
    if (first_node < 0) {
      first_node = i;
      first_mesh = node->mesh_index;
      first_sdf = node->sdf_index;
    }
    ++first_count;
  }
  editor_hierarchy_promote_complete_gltfs(scene);
  editor.hierarchy.selected_index = first_node;
  (void)obs_monad_live_editor_hierarchy_anchor(&first_node, true);
  ObsMonadMarqueeTarget focus_target = OBS_MONAD_MARQUEE_TARGET_NONE;
  int focus_index = -1;
  bool marquee_gizmo_active = false;
  if (!obs_monad_live_editor_viewport_marquee_focus(
          first_count, first_mesh, first_sdf, &focus_target, &focus_index,
          &marquee_gizmo_active))
    return;
  if (focus_target == OBS_MONAD_MARQUEE_TARGET_MESH) {
    editor.inspector.selected_mesh_index = focus_index;
    g_selected_sdf_index = -1;
  } else if (focus_target == OBS_MONAD_MARQUEE_TARGET_SDF) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = focus_index;
  } else {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = -1;
  }
  gizmo.active = marquee_gizmo_active;
  if (focus_target == OBS_MONAD_MARQUEE_TARGET_NONE)
    inspector_deselect();
}

static bool hierarchy_select_mesh_single(int mesh_index) {
  int32_t node_index = -1;
  if (mesh_index >= 0) {
    for (int i = 1; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mesh_index) {
        node_index = i;
        break;
      }
    }
  }
  if (obs_editor_booting()) {
    /* The policy is not there yet, but the first cube is. */
    hierarchy_clear_selection();
    if (node_index >= 0)
      scene->tree.nodes[node_index].selected = true;
    return true;
  }
  ObsMonadHierarchySelectionAction action;
  if (!obs_monad_live_editor_hierarchy_selection(node_index, false, false, -1,
                                                 &action) ||
      action != OBS_MONAD_HIERARCHY_SELECT_SINGLE)
    return false;
  if (node_index >= 0) {
    SceneNode *node = &scene->tree.nodes[node_index];
    if (!hierarchy_apply_selection_effect(action, node))
      return false;
  } else
    hierarchy_clear_selection();
  return obs_monad_live_editor_hierarchy_anchor(&node_index, true);
}

static bool hierarchy_select_additive_node(int32_t node_index) {
  if (node_index < 0 || node_index >= scene->tree.count)
    return false;
  SceneNode *node = &scene->tree.nodes[node_index];
  ObsMonadHierarchySelectionAction action;
  /* A second time takes it out again. */
  const bool there = node->selected;
  if (!obs_monad_live_editor_hierarchy_selection(node_index, there, !there, -1,
                                                 &action) ||
      action != (there ? OBS_MONAD_HIERARCHY_SELECT_TOGGLE : OBS_MONAD_HIERARCHY_SELECT_APPEND) ||
      !hierarchy_apply_selection_effect(action, node))
    return false;
  editor.hierarchy.selected_index = node_index;
  editor_hierarchy_promote_complete_gltfs(scene);
  if (!obs_monad_live_editor_hierarchy_anchor(&node_index, true))
    return false;
  (void)editor_set_inspector_mode("default");
  hierarchy_sync_active_selection(node_index);
  return true;
}

void editor_select_sdf(int index) {
  inspector_deselect();
  if (index < 0 || index >= (int)scene->sdf_count)
    return;
  g_selected_sdf_index = index;
  gizmo.active = true;
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].sdf_index == index) {
      scene->tree.nodes[i].selected = true;
      editor.hierarchy.selected_index = i;
      break;
    }
}

bool hierarchy_select_additive_mesh(int mesh_index) {
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].mesh_index == mesh_index)
      return hierarchy_select_additive_node(i);
  return false;
}

bool hierarchy_select_gltf(const GLTFInstance *instance) {
  if (!instance || !instance->mesh_count)
    return false;
  const int first = (int)instance->mesh_start_index, end = first + (int)instance->mesh_count;
  inspector_select_mesh(first);
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].mesh_index >= first && scene->tree.nodes[i].mesh_index < end)
      scene->tree.nodes[i].selected = true;
  editor_hierarchy_promote_complete_gltfs(scene);
  return true;
}

bool hierarchy_select_additive_sdf(int sdf_index) {
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].sdf_index == sdf_index)
      return hierarchy_select_additive_node(i);
  return false;
}

bool hierarchy_modifier_down(int key_a, int key_b) {
  return glfwGetKey(context.window, key_a) == GLFW_PRESS ||
         glfwGetKey(context.window, key_b) == GLFW_PRESS;
}

void hierarchy_sync_active_selection(int preferred) {
  if (preferred >= 0 && preferred < scene->tree.count) {
    SceneNode *node = &scene->tree.nodes[preferred];
    if (node->kind == OBS_SCENE_NODE_CAMERA && node->selected) {
      editor.hierarchy.selected_index = preferred;
      editor.inspector.selected_mesh_index = -1;
      g_selected_sdf_index = -1;
      gizmo.active = false;
      return;
    }
    if (node->selected_group) {
      for (size_t g = 0; g < scene->gltf_instance_count; ++g) {
        GLTFInstance *instance = &scene->gltf_instances[g];
        const int32_t first = (int32_t)instance->mesh_start_index;
        const int32_t end = first + (int32_t)instance->mesh_count;
        for (int32_t c = node->first_child; c >= 0;
             c = scene->tree.nodes[c].next_sibling) {
          const int32_t mesh = scene->tree.nodes[c].mesh_index;
          if (mesh >= first && mesh < end) {
            (void)editor_set_inspector_mode("default");
            inspector_select_mesh_internal(first);
            return;
          }
        }
      }
    }
    if (node->selected && node->mesh_index >= 0) {
      (void)editor_set_inspector_mode("default");
      inspector_select_mesh_internal(node->mesh_index);
      return;
    }
    if (node->selected && node->sdf_index >= 0) {
      editor.inspector.selected_mesh_index = -1;
      g_selected_sdf_index = node->sdf_index;
      gizmo.active = true;
      return;
    }
  }
  for (int i = 0; i < scene->tree.count; ++i) {
    SceneNode *group = &scene->tree.nodes[i];
    if (!group->selected || !group->selected_group)
      continue;
    for (size_t g = 0; g < scene->gltf_instance_count; ++g) {
      GLTFInstance *instance = &scene->gltf_instances[g];
      const int32_t first = (int32_t)instance->mesh_start_index;
      const int32_t end = first + (int32_t)instance->mesh_count;
      for (int32_t c = group->first_child; c >= 0;
           c = scene->tree.nodes[c].next_sibling) {
        const int32_t mesh = scene->tree.nodes[c].mesh_index;
        if (mesh >= first && mesh < end) {
          (void)editor_set_inspector_mode("default");
          inspector_select_mesh_internal(first);
          return;
        }
      }
    }
  }
  for (int i = 0; i < scene->tree.count; i++) {
    SceneNode *node = &scene->tree.nodes[i];
    if (node->selected && node->mesh_index >= 0) {
      (void)editor_set_inspector_mode("default");
      inspector_select_mesh_internal(node->mesh_index);
      return;
    }
  }
  for (int i = 0; i < scene->tree.count; i++) {
    const SceneNode *node = &scene->tree.nodes[i];
    if (node->selected && node->sdf_index >= 0) {
      editor.inspector.selected_mesh_index = -1;
      g_selected_sdf_index = node->sdf_index;
      gizmo.active = true;
      return;
    }
  }
  inspector_deselect();
}

bool world_to_screen(vec3 world, vec2 out_screen) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  vec4 clip;
  vec4 w4 = {world[0], world[1], world[2], 1.0f};
  glm_mat4_mulv(vp, w4, clip);
  if (clip[3] <= 0.0f)
    return false;
  float ndcX = clip[0] / clip[3];
  float ndcY = clip[1] / clip[3];
  out_screen[0] = (ndcX * 0.5f + 0.5f) * sw;
  out_screen[1] = (0.5f - ndcY * 0.5f) * sh;
  return true;
}

void inspector_select_mesh_internal(int index) {
  if (editor.mesh_edit_mode && index != ed_mesh_edit.mesh_index) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  editor.inspector.selected_mesh_index = index;
  g_selected_sdf_index = -1;
  editor.hierarchy.selected_index = index;
  gizmo.active = true;
  editor_selected_bone = NULL;
  ed_bone_tree_state.selected_index = -1;

  scene_tree_expand_to_mesh(index);

  if (index < 0 || index >= (int)scene->meshes.count)
    return;

  Mesh *m = &scene->meshes.items[index];
  if (m->jointCount == 0 || !m->node)
    return;

  GLTFInstance *inst = find_gltf_instance_for_mesh(index);
  if (!inst || !inst->gltf_data)
    return;

  OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
  uint32_t node_idx = (uint32_t)(uintptr_t)m->node;
  int32_t skin_idx = osg->nodes[node_idx].skin_idx;
  if (skin_idx < 0)
    return;

  OmdlSkin *skin = &osg->skins[skin_idx];
  static bool is_joint[4096];
  memset(is_joint, 0, sizeof(is_joint));
  for (uint32_t j = 0; j < skin->joints_count; j++) {
    uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
    if (j_node < 4096)
      is_joint[j_node] = true;
  }
  for (uint32_t j = 0; j < skin->joints_count; j++) {
    uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
    int32_t p = osg->nodes[j_node].parent;
    if (p < 0 || !is_joint[p])
      osg->nodes[j_node].expanded = true;
  }
}

void inspector_select_mesh(int index) {
  (void)editor_set_inspector_mode("default");
  if (!hierarchy_select_mesh_single(index))
    return;
  inspector_select_mesh_internal(index);
}

void inspector_select_bone(void *bone) {
  editor_selected_bone = bone;
  (void)editor_set_inspector_mode("skeleton");

  int mesh_idx = editor.inspector.selected_mesh_index;
  if (mesh_idx >= 0) {
    scene_tree_expand_to_mesh(mesh_idx);

    GLTFInstance *inst = find_gltf_instance_for_mesh(mesh_idx);
    if (inst && inst->gltf_data && bone) {
      OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
      OmdlNode *bnode = (OmdlNode *)bone;
      int32_t b_idx = (int32_t)(bnode - osg->nodes);
      if (b_idx >= 0 && b_idx < (int32_t)osg->node_count) {
        int32_t p = osg->nodes[b_idx].parent;
        while (p >= 0) {
          osg->nodes[p].expanded = true;
          p = osg->nodes[p].parent;
        }
      }
    }
  }

  ed_bone_needs_scroll = true;
}

void inspector_deselect(void) {
  if (editor.mesh_edit_mode) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  if (!hierarchy_select_mesh_single(-1))
    return;
  editor.inspector.selected_mesh_index = -1;
  g_selected_sdf_index = -1;

  editor.hierarchy.selected_index = -1;
  (void)editor_set_inspector_mode("default");
  gizmo.active = false;
  editor_selected_bone = NULL;
  ed_bone_tree_state.selected_index = -1;
}

void hierarchy_select(int index) {
  if (editor.mesh_edit_mode && index != ed_mesh_edit.mesh_index) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  (void)editor_set_inspector_mode("default");
  if (index >= 0 && index < (int)scene->meshes.count) {
    if (!hierarchy_select_mesh_single(index))
      return;
    editor.hierarchy.selected_index = index;
    editor.inspector.selected_mesh_index = index;
    gizmo.active = true;

    scene_tree_expand_to_mesh(index);
  } else {
    editor.hierarchy.selected_index = index;
    if (!hierarchy_select_mesh_single(-1))
      return;
    editor.inspector.selected_mesh_index = -1;
    gizmo.active = false;
  }
}
