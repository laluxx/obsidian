/// transform_session — grab, rotate and reset as one cancellable transaction
#include "editor_frames.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "gltf_transform_internal.h"
#include "physics.h"

/// State

void *editor_selected_bone = NULL;
// --- Grab Workflow State ---
bool ed_grab_active = false;
static bool s_grab_restore_selection_on_cancel;
static bool s_grab_select_mesh_on_confirm;
static int s_grab_previous_selection = -1;
bool ed_grab_cursor_moved;
bool ed_grab_exact_axis_pending;
bool ed_grab_exact_axis_apply;
static float s_grab_exact_axis_value;
int ed_transform_mode = 0; // 0=Translate, 1=Rotate
float ed_grab_snap_step_m = 0.0f;
double ed_rot_start_angle = 0.0;
int ed_grab_axis = 0; // 0=View, 1=X, 2=Y, 3=Z
bool ed_grab_custom_axis_active;
float ed_grab_start_mx = 0.0f;
float ed_grab_start_my = 0.0f;
vec3 ed_grab_pivot;
static vec3 s_grab_point; /* on the surface, under the pointer */
static bool s_grab_held;
static mat4 s_grab_initial_local;
static mat4 s_grab_initial_model;
static mat4 s_grab_initial_bone_override;
static mat4 s_grab_initial_root_local;
bool ed_grab_is_bone = false;
static OmdlSceneGraph *s_grab_osg = NULL;
static int32_t s_grab_bnode_idx = -1;
static int s_grab_local_j = -1;
int ed_grab_mesh_index = -1;
typedef struct {
  int mesh_index;
  mat4 initial_model;
  mat4 initial_local;
  mat4 initial_root;
} EditorGroupGrabMember;
static EditorGroupGrabMember s_group_grab_members[SCENE_TREE_MAX_NODES];
static int s_group_grab_member_count;
static bool s_group_grab_active;

static bool editor_gltf_rebuild_instance_transforms(GLTFInstance *instance);
static void editor_start_transform(int mode, int target_mesh_index);

/// Implementation

static bool editor_grab_pointer_blocked(void) {
  /* A notification under the pointer is not an active editor widget. Keep
   * blocking an actual notification drag, but let the global g command target
   * the viewport object behind a passive notification. */
  return editor_wants_mouse_internal(false, false);
}

bool editor_is_grabbing_mesh(int mesh_index) {
  if (!ed_grab_active)
    return false;
  if (s_group_grab_active) {
    for (int i = 0; i < s_group_grab_member_count; ++i)
      if (s_group_grab_members[i].mesh_index == mesh_index)
        return true;
  }
  return ed_grab_mesh_index == mesh_index;
}

static void editor_apply_group_grab_extras(mat4 transform) {
  if (!s_group_grab_active || !scene)
    return;
  for (int i = 1; i < s_group_grab_member_count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    Mesh *mesh = &scene->meshes.items[member->mesh_index];
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    mat4 world;
    glm_mat4_mul(transform, member->initial_model, world);
    if (instance && editor_gltf_group_is_selected(instance)) {
      mat4 root;
      glm_mat4_mul(transform, member->initial_root, root);
      glm_mat4_copy(root, instance->instance_transform);
      (void)editor_gltf_rebuild_instance_transforms(instance);
    } else if (instance) {
      const int32_t node_index =
          editor_gltf_mesh_node(instance, member->mesh_index);
      mat4 parent, inverse_parent, local;
      if (editor_gltf_parent_world(instance, node_index, parent)) {
        glm_mat4_inv(parent, inverse_parent);
        glm_mat4_mul(inverse_parent, world, local);
        editor_gltf_store_node_local(instance, node_index, mesh, local);
        editor_gltf_store_node_world(instance, node_index, world);
      }
      glm_mat4_copy(world, mesh->model);
      physics_set_transform(mesh);
    } else {
      mat4 local;
      glm_mat4_mul(transform, member->initial_local, local);
      glm_mat4_copy(world, mesh->model);
      glm_mat4_copy(local, mesh->local_transform);
      physics_set_transform(mesh);
    }
  }
  for (int i = 0; i < s_group_grab_member_count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    if (!instance || !editor_gltf_group_is_selected(instance))
      continue;
    bool already_rebuilt = false;
    for (int previous = 0; previous < i; ++previous)
      if (find_gltf_instance_for_mesh(
              s_group_grab_members[previous].mesh_index) == instance) {
        already_rebuilt = true;
        break;
      }
    if (already_rebuilt)
      continue;
    mat4 root;
    glm_mat4_mul(transform, member->initial_root, root);
    glm_mat4_copy(root, instance->instance_transform);
    (void)editor_gltf_rebuild_instance_transforms(instance);
  }
  markMeshesSSBODirty(&context);
}

void apply_grab_update(void) {
  if (!ed_grab_active)
    return;

  mat4 T;
  glm_mat4_identity(T);

  if (ed_transform_mode == 0) { // Translate
    /* How far a pixel reaches at the depth of the point that was taken, so
     * that point stays under the pointer. */
    vec3 diff, ahead;
    glm_vec3_sub(s_grab_held ? s_grab_point : ed_grab_pivot, camera.position,
                 diff);
    glm_vec3_normalize_to(camera.front, ahead);
    const float dist = fmaxf(fabsf(glm_vec3_dot(diff, ahead)), 1.0e-3f);
    const float inv_tan = fabsf(camera.projection_matrix[1][1]);
    float pane_x, pane_y, pane_w, pane_h;
    if (!obs_editor_frame_selected_viewport(&pane_x, &pane_y, &pane_w, &pane_h))
      pane_h = (float)context.drawExtent.height;
    const float px_to_world = (2.0f * dist) / (pane_h * inv_tan);

    const float dx = ((float)ed_ui_mx - ed_grab_start_mx) * px_to_world;
    const float dy = ((float)ed_ui_my - ed_grab_start_my) * px_to_world;

    vec3 delta = {0.0f, 0.0f, 0.0f};
    if (ed_grab_exact_axis_apply && !ed_grab_custom_axis_active &&
        ed_grab_axis > 0 && ed_grab_axis <= 3) {
      delta[ed_grab_axis - 1] = s_grab_exact_axis_value;
    } else if (ed_grab_custom_axis_active || ed_grab_axis > 0) {
      /* Along the axis as it lies on the screen, whichever side it is seen
       * from. */
      vec3 along = {ed_grab_axis == 1, ed_grab_axis == 2, ed_grab_axis == 3};
      if (ed_grab_custom_axis_active)
        glm_vec3_copy(ed_grab_custom_axis, along);
      float distance = 0.0f;
      if (ed_grab_exact_axis_apply) {
        distance = s_grab_exact_axis_value;
      } else {
        vec3 axis_end;
        glm_vec3_add(ed_grab_pivot, along, axis_end);
        vec2 pivot_screen, axis_screen;
        if (world_to_screen(ed_grab_pivot, pivot_screen) &&
            world_to_screen(axis_end, axis_screen)) {
          const float height = (float)context.drawExtent.height;
          pivot_screen[1] = height - pivot_screen[1];
          axis_screen[1] = height - axis_screen[1];
          const float sx = axis_screen[0] - pivot_screen[0];
          const float sy = axis_screen[1] - pivot_screen[1];
          const float projected_length = sqrtf(sx * sx + sy * sy);
          if (projected_length * px_to_world > 0.05f) {
            const float cursor_x = (float)ed_ui_mx - ed_grab_start_mx;
            const float cursor_y = ed_grab_start_my - (float)ed_ui_my;
            distance = (cursor_x * sx + cursor_y * sy) /
                       (projected_length * projected_length);
          } else {
            distance = dy; /* it points at the eye */
          }
        }
      }
      if (ed_grab_snap_step_m > 0.0f)
        distance = roundf(distance / ed_grab_snap_step_m) * ed_grab_snap_step_m;
      glm_vec3_scale(along, distance, delta);
    } else {
      vec3 right, up;
      glm_vec3_cross(camera.front, camera.up, right);
      glm_vec3_normalize(right);
      glm_vec3_copy(camera.up, up);

      glm_vec3_scale(right, dx, right);
      glm_vec3_scale(up, dy, up);
      glm_vec3_add(right, up, delta);
    }
    if (ed_grab_snap_step_m > 0.0f && !ed_grab_custom_axis_active) {
      if (ed_grab_axis == 0) {
        for (int axis = 0; axis < 3; ++axis)
          delta[axis] =
              roundf(delta[axis] / ed_grab_snap_step_m) * ed_grab_snap_step_m;
      } else {
        const int axis = ed_grab_axis - 1;
        delta[axis] =
            roundf(delta[axis] / ed_grab_snap_step_m) * ed_grab_snap_step_m;
      }
    }
    glm_translate(T, delta);
  } else if (ed_transform_mode == 1) { // Rotate
    vec2 pivot_screen;
    float angle = 0.0f;
    if (world_to_screen(ed_grab_pivot, pivot_screen)) {
      double curr_angle =
          atan2(ed_ui_my - pivot_screen[1], ed_ui_mx - pivot_screen[0]);
      angle = (float)(curr_angle - ed_rot_start_angle);
    } else {
      angle = ((float)ed_grab_start_mx - (float)ed_ui_mx) * 0.01f;
    }

    vec3 axis = {0.0f, 0.0f, 0.0f};
    if (ed_grab_axis == 0) {
      glm_vec3_sub(camera.position, ed_grab_pivot, axis);
      glm_vec3_normalize(axis);
    } else if (ed_grab_axis == 1) {
      axis[0] = -1.0f;
    } else if (ed_grab_axis == 2) {
      axis[1] = 1.0f;
    } else if (ed_grab_axis == 3) {
      axis[2] = 1.0f;
    }

    mat4 R;
    glm_mat4_identity(R);
    glm_rotate(R, angle, axis);

    // Revolve the matrix around the pivot point in world space
    mat4 T1, T2;
    glm_mat4_identity(T1);
    glm_translate(T1, ed_grab_pivot);
    glm_mat4_identity(T2);
    vec3 neg_p = {-ed_grab_pivot[0], -ed_grab_pivot[1], -ed_grab_pivot[2]};
    glm_translate(T2, neg_p);

    glm_mat4_mul(T1, R, T);
    glm_mat4_mul(T, T2, T);
  }

  if (editor.mesh_edit_mode && ed_mesh_edit.moving &&
      ed_grab_mesh_index == ed_mesh_edit.mesh_index) {
    if (!editor_mesh_edit_apply_transform(T))
      message(MSG_ERROR, "Could not preview edited mesh geometry");
    return;
  }

  int mi = ed_grab_mesh_index;
  int sdf_i = g_selected_sdf_index;
  if (mi >= 0 && mi < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mi];

    if (ed_grab_is_bone) {
      mat4 new_override;
      glm_mat4_mul(T, s_grab_initial_bone_override, new_override);
      MeshBoneOverride *override =
          mesh_bone_override_get(m, (uint32_t)s_grab_local_j, false);
      if (!override)
        return;
      memcpy(override->world_offset, new_override, sizeof(mat4));
      mat4 new_world;
      glm_mat4_mul(T, s_grab_initial_model, new_world);
      memcpy(s_grab_osg->world_transforms[s_grab_bnode_idx], new_world,
             sizeof(mat4));
    } else {
      GLTFInstance *gltf_inst = find_gltf_instance_for_mesh(mi);

      if (gltf_inst && editor_gltf_group_is_selected(gltf_inst)) {
        mat4 new_world, final_root;
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        glm_mat4_mul(T, s_grab_initial_root_local, final_root);
        memcpy(gltf_inst->instance_transform, final_root, sizeof(mat4));
        memcpy(m->model, new_world, sizeof(mat4));
        for (size_t i = 0; i < gltf_inst->mesh_count; ++i)
          physics_set_transform(
              &scene->meshes.items[gltf_inst->mesh_start_index + i]);
      } else if (gltf_inst) {
        mat4 new_world, parent_world, inv_parent, new_local;
        const int32_t node_idx = editor_gltf_mesh_node(gltf_inst, mi);
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        if (editor_gltf_parent_world(gltf_inst, node_idx, parent_world)) {
          glm_mat4_inv(parent_world, inv_parent);
          glm_mat4_mul(inv_parent, new_world, new_local);
          editor_gltf_store_node_local(gltf_inst, node_idx, m, new_local);
          editor_gltf_store_node_world(gltf_inst, node_idx, new_world);
          for (size_t i = 0; i < gltf_inst->mesh_count; ++i) {
            const int member_idx = (int)(gltf_inst->mesh_start_index + i);
            if (editor_gltf_mesh_node(gltf_inst, member_idx) == node_idx)
              physics_set_transform(&scene->meshes.items[member_idx]);
          }
        }
        memcpy(m->model, new_world, sizeof(mat4));
      } else {
        mat4 new_world, new_local;
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        glm_mat4_mul(T, s_grab_initial_local, new_local);
        memcpy(m->model, new_world, sizeof(mat4));
        memcpy(m->local_transform, new_local, sizeof(mat4));
      }
      physics_set_transform(m);
    }
    markMeshesSSBODirty(&context);
  } else if (sdf_i >= 0 && sdf_i < (int)scene->sdf_count) {
    SdfPrimitive *prim = &scene->sdfs[sdf_i];
    mat4 new_world;
    glm_mat4_mul(T, s_grab_initial_model, new_world);

    // Ensure no scale creeps into the rigid transform
    vec3 sx = {new_world[0][0], new_world[0][1], new_world[0][2]};
    vec3 sy = {new_world[1][0], new_world[1][1], new_world[1][2]};
    vec3 sz = {new_world[2][0], new_world[2][1], new_world[2][2]};
    glm_vec3_normalize(sx);
    glm_vec3_normalize(sy);
    glm_vec3_normalize(sz);
    for (int i = 0; i < 3; i++) {
      new_world[0][i] = sx[i];
      new_world[1][i] = sy[i];
      new_world[2][i] = sz[i];
    }

    mat4 __attribute__((aligned(32))) inv_result;
    glm_mat4_inv(new_world, inv_result);
    memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
    flushSdfSSBO();
  }
  editor_apply_group_grab_extras(T);

  // Draw Axis Guide Lines
  if (ed_grab_axis != 0) {
    float inf = 10000.0f;
    vec3 p1, p2;
    glm_vec3_copy(ed_grab_pivot, p1);
    glm_vec3_copy(ed_grab_pivot, p2);

    Color col;
    if (ed_grab_axis == 1) {
      p1[0] -= inf;
      p2[0] += inf;
      col = CT.x_bright;
    }
    if (ed_grab_axis == 2) {
      p1[1] -= inf;
      p2[1] += inf;
      col = CT.y_bright;
    }
    if (ed_grab_axis == 3) {
      p1[2] -= inf;
      p2[2] += inf;
      col = CT.z_bright;
    }

    line_set_width(2.0f);
    line(p1, p2, col);
  }
}

void grab_cancel(void) {
  if (!ed_grab_active)
    return;
  const bool mesh_edit_transform = ed_mesh_edit.moving;
  if (mesh_edit_transform)
    editor_mesh_edit_transform_finish(false);
  ed_grab_active = false;
  ed_grab_just_finished = true;
  keymap_clear_overriding();

  int mi = ed_grab_mesh_index;
  if (!mesh_edit_transform && mi >= 0 && mi < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mi];
    if (ed_grab_is_bone) {
      MeshBoneOverride *override =
          mesh_bone_override_get(m, (uint32_t)s_grab_local_j, false);
      if (override) {
        glm_mat4_copy(s_grab_initial_bone_override, override->world_offset);
        glm_mat4_copy(s_grab_initial_model,
                      s_grab_osg->world_transforms[s_grab_bnode_idx]);
      }
    } else {
      glm_mat4_copy(s_grab_initial_model, m->model);
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_copy(s_grab_initial_root_local, instance->instance_transform);
      } else if (instance) {
        const int32_t node_idx = editor_gltf_mesh_node(instance, mi);
        editor_gltf_store_node_local(instance, node_idx, m,
                                     s_grab_initial_local);
        editor_gltf_store_node_world(instance, node_idx, s_grab_initial_model);
      } else {
        glm_mat4_copy(s_grab_initial_local, m->local_transform);
      }
    }
    markMeshesSSBODirty(&context);
  } else if (!mesh_edit_transform && g_selected_sdf_index >= 0 &&
             g_selected_sdf_index < (int)scene->sdf_count) {
    SdfPrimitive *prim = &scene->sdfs[g_selected_sdf_index];
    mat4 __attribute__((aligned(32))) inv_result;
    glm_mat4_inv(s_grab_initial_model, inv_result);
    memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
    flushSdfSSBO();
  }
  if (!mesh_edit_transform && s_group_grab_active && scene) {
    for (int i = 1; i < s_group_grab_member_count; ++i) {
      EditorGroupGrabMember *member = &s_group_grab_members[i];
      Mesh *mesh = &scene->meshes.items[member->mesh_index];
      glm_mat4_copy(member->initial_model, mesh->model);
      GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_copy(member->initial_root, instance->instance_transform);
        (void)editor_gltf_rebuild_instance_transforms(instance);
      } else if (instance) {
        const int32_t node_index =
            editor_gltf_mesh_node(instance, member->mesh_index);
        editor_gltf_store_node_local(instance, node_index, mesh,
                                     member->initial_local);
        editor_gltf_store_node_world(instance, node_index,
                                     member->initial_model);
        physics_set_transform(mesh);
      } else {
        glm_mat4_copy(member->initial_local, mesh->local_transform);
        physics_set_transform(mesh);
      }
    }
    markMeshesSSBODirty(&context);
  }
  editor_duplicate_cancel_placement();
  if (s_grab_restore_selection_on_cancel && scene &&
      s_grab_previous_selection >= 0 &&
      s_grab_previous_selection < (int)scene->meshes.count &&
      editor.inspector.selected_mesh_index != s_grab_previous_selection)
    inspector_select_mesh(s_grab_previous_selection);
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(false);
  keychord_clear_prefix_arg();
  ed_grab_mesh_index = -1;
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  s_grab_previous_selection = -1;
  s_group_grab_active = false;
  s_group_grab_member_count = 0;
  ed_grab_custom_axis_active = false;
}

void grab_confirm(void) {
  if (!ed_grab_active)
    return;
  if (ed_mesh_edit.moving)
    editor_mesh_edit_transform_finish(true);
  const int confirmed_mesh = ed_grab_mesh_index;
  const bool select_confirmed_mesh = s_grab_select_mesh_on_confirm;
  if (ed_duplicate_placement_active) {
    ed_grab_exact_axis_apply = ed_grab_exact_axis_pending && !ed_grab_cursor_moved;
    apply_grab_update();
    ed_grab_exact_axis_apply = false;
  }
  ed_grab_active = false;
  ed_grab_just_finished = true;
  editor_duplicate_finish_placement();
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  keymap_clear_overriding();
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(false);
  keychord_clear_prefix_arg();
  ed_grab_mesh_index = -1;
  if (select_confirmed_mesh && scene && confirmed_mesh >= 0 &&
      confirmed_mesh < (int)scene->meshes.count)
    inspector_select_mesh(confirmed_mesh);
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  s_grab_previous_selection = -1;
  s_group_grab_active = false;
  s_group_grab_member_count = 0;
  ed_grab_custom_axis_active = false;
}

bool editor_transform_active(void) { return ed_grab_active; }

bool editor_transform_set_mode(EditorTransformMode mode) {
  if (!ed_grab_active ||
      (mode != EDITOR_TRANSFORM_TRANSLATE && mode != EDITOR_TRANSFORM_ROTATE))
    return false;
  if (ed_transform_mode == (int)mode)
    return true;
  ed_transform_mode = (int)mode;
  ed_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  ed_grab_start_mx = (float)ed_ui_mx;
  ed_grab_start_my = (float)ed_ui_my;
  if (mode == EDITOR_TRANSFORM_ROTATE) {
    vec2 screen;
    if (world_to_screen(ed_grab_pivot, screen))
      ed_rot_start_angle =
          atan2(ed_ui_my - screen[1], (float)ed_ui_mx - screen[0]);
    else
      ed_rot_start_angle = 0.0;
  }
  apply_grab_update();
  return true;
}

bool editor_transform_set_axis(EditorTransformAxis axis) {
  if (!ed_grab_active || axis < EDITOR_TRANSFORM_AXIS_VIEW ||
      axis > EDITOR_TRANSFORM_AXIS_Z)
    return false;
  ed_grab_axis = (int)axis;
  if (ed_duplicate_placement_active &&
      ed_transform_mode == EDITOR_TRANSFORM_TRANSLATE &&
      keychord_prefix_arg_is_set() && keychord_prefix_arg_has_digits()) {
    const int64_t prefix = keychord_prefix_arg_value();
    if (prefix != 0 && prefix >= -1000000 && prefix <= 1000000) {
      ed_grab_snap_step_m = fabsf((float)prefix);
      s_grab_exact_axis_value = (float)prefix;
      ed_grab_exact_axis_pending = true;
      ed_grab_cursor_moved = false;
    }
  }
  apply_grab_update();
  return true;
}

bool editor_transform_set_snap(float step_meters) {
  if (!ed_grab_active || ed_transform_mode != EDITOR_TRANSFORM_TRANSLATE ||
      !isfinite(step_meters) || step_meters < 0.0f || step_meters > 1.0e6f)
    return false;
  ed_grab_snap_step_m = step_meters;
  apply_grab_update();
  return true;
}

bool editor_transform_reset_origin(void) {
  if (!ed_grab_active || ed_transform_mode != EDITOR_TRANSFORM_TRANSLATE)
    return false;

  mat4 translation;
  glm_mat4_identity(translation);
  vec3 offset = {-ed_grab_pivot[0], -ed_grab_pivot[1], -ed_grab_pivot[2]};
  glm_translate(translation, offset);

  const int mi = ed_grab_mesh_index;
  if (mi >= 0 && mi < (int)scene->meshes.count) {
    if (ed_grab_is_bone) {
      mat4 target;
      glm_mat4_mul(translation, s_grab_initial_bone_override, target);
      glm_mat4_copy(target, s_grab_initial_bone_override);
      glm_mat4_mul(translation, s_grab_initial_model, target);
      glm_mat4_copy(target, s_grab_initial_model);
    } else {
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      mat4 target;
      glm_mat4_mul(translation, s_grab_initial_model, target);
      glm_mat4_copy(target, s_grab_initial_model);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_mul(translation, s_grab_initial_root_local, target);
        glm_mat4_copy(target, s_grab_initial_root_local);
      } else {
        glm_mat4_mul(translation, s_grab_initial_local, target);
        glm_mat4_copy(target, s_grab_initial_local);
      }
    }
  } else if (g_selected_sdf_index >= 0 &&
             g_selected_sdf_index < (int)scene->sdf_count) {
    mat4 target;
    glm_mat4_mul(translation, s_grab_initial_model, target);
    glm_mat4_copy(target, s_grab_initial_model);
  } else {
    return false;
  }

  ed_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  ed_grab_snap_step_m = 0.0f;
  ed_grab_start_mx = (float)ed_ui_mx;
  ed_grab_start_my = (float)ed_ui_my;
  apply_grab_update();
  grab_confirm();
  return true;
}

static void editor_rotation_neutral_matrix(mat4 matrix) {
  vec3 scale = {
      glm_vec3_norm(matrix[0]),
      glm_vec3_norm(matrix[1]),
      glm_vec3_norm(matrix[2]),
  };
  if (glm_mat4_det(matrix) < 0.0f)
    scale[2] = -scale[2];
  vec3 translation = {matrix[3][0], matrix[3][1], matrix[3][2]};
  glm_mat4_identity(matrix);
  glm_translate(matrix, translation);
  glm_scale(matrix, scale);
}

static bool editor_gltf_rebuild_instance_transforms(GLTFInstance *instance) {
  if (!instance || !instance->gltf_data)
    return false;
  OmdlSceneGraph *graph = instance->gltf_data;
  if (graph->node_count &&
      (!graph->topology_order || !graph->local_transforms ||
       !graph->world_transforms || !graph->nodes))
    return false;

  for (uint32_t i = 0; i < graph->node_count; ++i) {
    const uint32_t node_index = graph->topology_order[i];
    const int32_t parent = graph->nodes[node_index].parent;
    if (parent >= 0)
      glm_mat4_mul(graph->world_transforms[parent],
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    else
      glm_mat4_mul(instance->instance_transform,
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
  }

  if (instance->mesh_start_index > scene->meshes.count ||
      instance->mesh_count > scene->meshes.count - instance->mesh_start_index)
    return false;
  for (uint32_t node_index = 0; node_index < graph->node_count; ++node_index) {
    const int32_t relative_mesh = graph->nodes[node_index].mesh_idx;
    if (relative_mesh < 0 || (size_t)relative_mesh >= instance->mesh_count)
      continue;
    const size_t mesh_index =
        instance->mesh_start_index + (size_t)relative_mesh;
    Mesh *mesh = &scene->meshes.items[mesh_index];
    glm_mat4_copy(graph->world_transforms[node_index], mesh->model);
    physics_set_transform(mesh);
  }
  return true;
}

bool editor_transform_zero(void) {
  const bool started_here = !ed_grab_active;
  if (started_here) {
    const int mode = gizmo.mode == GIZMO_MODE_ROTATE
                         ? EDITOR_TRANSFORM_ROTATE
                         : EDITOR_TRANSFORM_TRANSLATE;
    if (!editor_transform_begin(mode))
      return false;
    if (mode == EDITOR_TRANSFORM_TRANSLATE)
      return editor_transform_reset_origin();
  } else if (ed_transform_mode != EDITOR_TRANSFORM_ROTATE) {
    return editor_transform_reset_origin();
  }

  if (s_group_grab_active && ed_transform_mode == EDITOR_TRANSFORM_ROTATE) {
    bool changed = false;
    for (int i = 0; i < s_group_grab_member_count; ++i) {
      const int mesh_index = s_group_grab_members[i].mesh_index;
      if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
        continue;
      Mesh *mesh = &scene->meshes.items[mesh_index];
      GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
      if (instance && editor_gltf_group_is_selected(instance)) {
        bool handled = false;
        for (int previous = 0; previous < i; ++previous)
          if (find_gltf_instance_for_mesh(
                  s_group_grab_members[previous].mesh_index) == instance) {
            handled = true;
            break;
          }
        if (handled)
          continue;
        editor_rotation_neutral_matrix(instance->instance_transform);
        changed |= editor_gltf_rebuild_instance_transforms(instance);
      } else if (instance) {
        const int32_t node_index = editor_gltf_mesh_node(instance, mesh_index);
        if (node_index < 0 || !instance->gltf_data ||
            (uint32_t)node_index >= instance->gltf_data->node_count ||
            !instance->gltf_data->nodes ||
            !instance->gltf_data->local_transforms)
          continue;
        OmdlNode *node = &instance->gltf_data->nodes[node_index];
        glm_quat_identity(node->rotation);
        glm_mat4_identity(instance->gltf_data->local_transforms[node_index]);
        glm_translate(instance->gltf_data->local_transforms[node_index],
                      node->translation);
        glm_scale(instance->gltf_data->local_transforms[node_index],
                  node->scale);
        glm_mat4_copy(instance->gltf_data->local_transforms[node_index],
                      node->base_matrix);
        glm_mat4_copy(instance->gltf_data->local_transforms[node_index],
                      mesh->local_transform);
        changed |= editor_gltf_rebuild_instance_transforms(instance);
      } else {
        editor_rotation_neutral_matrix(mesh->model);
        editor_rotation_neutral_matrix(mesh->local_transform);
        physics_set_transform(mesh);
        changed = true;
      }
    }
    if (changed) {
      markMeshesSSBODirty(&context);
      grab_confirm();
      return true;
    }
    if (started_here)
      grab_cancel();
    return false;
  }

  const int mesh_index = ed_grab_mesh_index;
  bool changed = false;
  if (mesh_index >= 0 && mesh_index < (int)scene->meshes.count &&
      !ed_grab_is_bone) {
    Mesh *mesh = &scene->meshes.items[mesh_index];
    GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
    if (instance && editor_gltf_group_is_selected(instance)) {
      editor_rotation_neutral_matrix(instance->instance_transform);
      changed = editor_gltf_rebuild_instance_transforms(instance);
    } else if (instance) {
      const int32_t node_index = editor_gltf_mesh_node(instance, mesh_index);
      if (node_index >= 0 && instance->gltf_data) {
        OmdlSceneGraph *graph = instance->gltf_data;
        OmdlNode *node = &graph->nodes[node_index];
        glm_quat_identity(node->rotation);
        glm_mat4_identity(graph->local_transforms[node_index]);
        glm_translate(graph->local_transforms[node_index], node->translation);
        glm_scale(graph->local_transforms[node_index], node->scale);
        glm_mat4_copy(graph->local_transforms[node_index], node->base_matrix);
        glm_mat4_copy(graph->local_transforms[node_index],
                      mesh->local_transform);
        changed = editor_gltf_rebuild_instance_transforms(instance);
      }
    } else {
      editor_rotation_neutral_matrix(mesh->model);
      editor_rotation_neutral_matrix(mesh->local_transform);
      physics_set_transform(mesh);
      changed = true;
    }
  }

  if (changed) {
    markMeshesSSBODirty(&context);
    grab_confirm();
    return true;
  }
  if (started_here)
    grab_cancel();
  return false;
}

bool editor_transform_finish(bool commit) {
  if (!ed_grab_active)
    return false;
  if (commit)
    grab_confirm();
  else
    grab_cancel();
  return true;
}

static bool editor_add_once(int mesh_index, int *indices, int most, int *count) {
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count || *count >= most)
    return false;
  for (int i = 0; i < *count; ++i)
    if (indices[i] == mesh_index)
      return true;
  indices[(*count)++] = mesh_index;
  return true;
}

int editor_selected_meshes(int *indices, int most) {
  if (!scene || !indices)
    return 0;
  int count = 0;
  int32_t stack[SCENE_TREE_MAX_NODES];
  int top = 0;
  for (int32_t i = 0; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if (!node->selected)
      continue;
    if (node->mesh_index >= 0)
      editor_add_once(node->mesh_index, indices, most, &count);
    if (node->selected_group && node->mesh_index < 0 &&
        top < SCENE_TREE_MAX_NODES)
      stack[top++] = i;
  }
  while (top > 0) {
    const int32_t parent = stack[--top];
    for (int32_t child = scene->tree.nodes[parent].first_child; child >= 0;
         child = scene->tree.nodes[child].next_sibling) {
      SceneNode *node = &scene->tree.nodes[child];
      if (node->mesh_index >= 0)
        editor_add_once(node->mesh_index, indices, most, &count);
      else if (node->first_child >= 0 && top < SCENE_TREE_MAX_NODES)
        stack[top++] = child;
    }
  }
  /* Picked in the picture, before the tree has caught up. */
  if (!count)
    editor_add_once(editor.inspector.selected_mesh_index, indices, most, &count);
  return count;
}

/* Moves everything selected when the pointer is on one of them, or on nothing;
 * something else under the pointer is what is meant instead. */
static bool editor_try_start_selection_group_grab(GizmoTarget under) {
  if (ed_grab_active || !scene || editor.mesh_edit_mode ||
      editor_grab_pointer_blocked() ||
      (editor_show_bones && editor_selected_bone))
    return false;

  static int members[SCENE_TREE_MAX_NODES];
  const int count = editor_selected_meshes(members, SCENE_TREE_MAX_NODES);
  for (int i = 0; i < count; ++i)
    s_group_grab_members[i].mesh_index = members[i];
  if (count < 2)
    return false;
  bool bounds_mode = false;
  (void)obs_monad_live_editor_grab_multi_selection_bounds_mode(&bounds_mode);

  EditorScreenBounds screen_bounds = {0};
  vec3 world_min = {INFINITY, INFINITY, INFINITY};
  vec3 world_max = {-INFINITY, -INFINITY, -INFINITY};
  for (int i = 0; i < count; ++i) {
    Mesh *mesh = &scene->meshes.items[s_group_grab_members[i].mesh_index];
    editor_screen_bounds_include(&screen_bounds, mesh->aabbMin, mesh->aabbMax,
                                 mesh->model);
    for (int corner = 0; corner < 8; ++corner) {
      vec4 local = {(corner & 1) ? mesh->aabbMax[0] : mesh->aabbMin[0],
                    (corner & 2) ? mesh->aabbMax[1] : mesh->aabbMin[1],
                    (corner & 4) ? mesh->aabbMax[2] : mesh->aabbMin[2], 1.0f};
      vec4 world;
      glm_mat4_mulv(mesh->model, local, world);
      for (int axis = 0; axis < 3; ++axis) {
        world_min[axis] = fminf(world_min[axis], world[axis]);
        world_max[axis] = fmaxf(world_max[axis], world[axis]);
      }
    }
  }
  const float pointer_y = (float)context.drawExtent.height - (float)ed_ui_my;
  const bool pointer_in_bounds =
      screen_bounds.valid && ed_ui_mx >= screen_bounds.min_x &&
      ed_ui_mx <= screen_bounds.max_x && pointer_y >= screen_bounds.min_y &&
      pointer_y <= screen_bounds.max_y;
  if (under.kind != GIZMO_TARGET_NONE) {
    bool member = false;
    for (int i = 0; i < count && under.kind == GIZMO_TARGET_MESH; ++i)
      member |= s_group_grab_members[i].mesh_index == under.index;
    if (!member)
      return false;
  } else if (bounds_mode && !pointer_in_bounds) {
    return false;
  }

  editor_start_transform(EDITOR_TRANSFORM_TRANSLATE,
                         s_group_grab_members[0].mesh_index);
  if (!ed_grab_active)
    return false;
  s_group_grab_member_count = count;
  s_group_grab_active = true;
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  for (int i = 0; i < count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    Mesh *mesh = &scene->meshes.items[member->mesh_index];
    glm_mat4_copy(mesh->model, member->initial_model);
    glm_mat4_copy(mesh->local_transform, member->initial_local);
    glm_mat4_identity(member->initial_root);
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    if (instance)
      glm_mat4_copy(instance->instance_transform, member->initial_root);
  }
  for (int axis = 0; axis < 3; ++axis)
    ed_grab_pivot[axis] = (world_min[axis] + world_max[axis]) * 0.5f;
  return true;
}

static void hold_point(vec3 point) {
  glm_vec3_copy(point, s_grab_point);
  s_grab_held = ed_grab_active;
}

static void editor_grab_under_cursor(bool select_target) {
  if (editor.mesh_edit_mode) {
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, ed_mesh_edit.mesh_index);
    return;
  }
  if (ed_grab_active || !scene || editor_grab_pointer_blocked())
    return;
  editor_pane_follow_pointer();
  const double framebuffer_x = ed_ui_mx;
  const double framebuffer_y =
      (double)context.drawExtent.height - (double)ed_ui_my;
  if (framebuffer_x < 0.0 || framebuffer_y < 0.0 ||
      framebuffer_x >= context.drawExtent.width ||
      framebuffer_y >= context.drawExtent.height)
    return;
  GizmoTarget target = gizmo_hit_target(framebuffer_x, framebuffer_y);
  if (target.kind == GIZMO_TARGET_MESH &&
      editor_try_start_selection_group_grab(target)) {
    hold_point(target.point);
    return;
  }
  if (target.kind == GIZMO_TARGET_MESH) {
    if (target.index < 0 || target.index >= (int)scene->meshes.count)
      return;
    if (select_target)
      inspector_select_mesh(target.index);
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, target.index);
    hold_point(target.point);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = target.index;
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, -1);
    hold_point(target.point);
  }
}

static void editor_rotate_under_cursor(void) {
  if (ed_grab_active || !scene || editor_grab_pointer_blocked())
    return;
  editor_pane_follow_pointer();
  const double x = ed_ui_mx;
  const double y = (double)context.drawExtent.height - ed_ui_my;
  const GizmoTarget target = gizmo_hit_target(x, y);
  if (target.kind == GIZMO_TARGET_MESH && target.index >= 0 &&
      target.index < (int)scene->meshes.count) {
    inspector_select_mesh(target.index);
    editor_start_transform(EDITOR_TRANSFORM_ROTATE, target.index);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = target.index;
    editor_start_transform(EDITOR_TRANSFORM_ROTATE, -1);
  }
}

void editor_grab_cursor_without_selection(void) {
  editor_grab_under_cursor(false);
}

void editor_grab_cursor_and_select(void) {
  editor_grab_under_cursor(true);
}

void editor_grab_selected_mesh(void) {
  if (!editor.mesh_edit_mode && scene && !editor_grab_pointer_blocked()) {
    const double framebuffer_x = ed_ui_mx;
    const double framebuffer_y =
        (double)context.drawExtent.height - (double)ed_ui_my;
    if (framebuffer_x >= 0.0 && framebuffer_y >= 0.0 &&
        framebuffer_x < context.drawExtent.width &&
        framebuffer_y < context.drawExtent.height) {
      /* Only what is selected counts here, whatever the pointer is on. */
      if (editor_try_start_selection_group_grab(
              (GizmoTarget){.index = -1, .distance = INFINITY}))
        return;
    }
  }
  editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, -1);
}

static void editor_start_transform(int mode, int target_mesh_index) {
  if (editor.mesh_edit_mode) {
    (void)editor_mesh_edit_transform_begin(mode);
    return;
  }
  int mi = target_mesh_index >= 0 ? target_mesh_index
                                  : editor.inspector.selected_mesh_index;
  int sdf_i = g_selected_sdf_index;
  if (ed_grab_active || ((mi < 0 || mi >= (int)scene->meshes.count) &&
                        (sdf_i < 0 || sdf_i >= (int)scene->sdf_count)))
    return;

  const int previous_selection = editor.inspector.selected_mesh_index;
  bool selection_policy = false;
  (void)obs_monad_live_editor_grab_selection_policy(&selection_policy);
  s_grab_previous_selection = previous_selection;
  s_grab_restore_selection_on_cancel =
      selection_policy && previous_selection >= 0 && previous_selection != mi;
  s_grab_select_mesh_on_confirm = s_grab_restore_selection_on_cancel &&
                                  mi >= 0 && mi < (int)scene->meshes.count;

  ed_grab_active = true;
  s_grab_held = false;
  ed_grab_mesh_index = mi >= 0 && mi < (int)scene->meshes.count ? mi : -1;
  ed_transform_mode = mode;
  ed_grab_axis = 0; // Free transform mode
  ed_grab_snap_step_m = 0.0f;
  ed_grab_cursor_moved = false;
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  ed_grab_start_mx = (float)ed_ui_mx;
  ed_grab_start_my = (float)ed_ui_my;
  ed_grab_is_bone = false;
  s_grab_osg = NULL;
  s_grab_local_j = -1;
  memset(s_grab_initial_root_local, 0, sizeof(mat4));

  if (mi >= 0) {
    Mesh *m = &scene->meshes.items[mi];
    glm_mat4_copy(m->model, s_grab_initial_model);
    glm_mat4_copy(m->local_transform, s_grab_initial_local);
    glm_vec3_copy(m->model[3], ed_grab_pivot);

    if (editor_show_bones && editor_selected_bone && m->jointCount > 0) {
      GLTFInstance *inst = find_gltf_instance_for_mesh(mi);
      if (inst && inst->gltf_data) {
        OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
        OmdlNode *bnode = (OmdlNode *)editor_selected_bone;
        int32_t bnode_idx = (int32_t)(bnode - osg->nodes);
        if (bnode_idx >= 0 && bnode_idx < (int32_t)osg->node_count) {
          ed_grab_is_bone = true;
          s_grab_osg = osg;
          s_grab_bnode_idx = bnode_idx;
          uint32_t mesh_node_idx = (uint32_t)(uintptr_t)m->node;
          int32_t skin_idx = osg->nodes[mesh_node_idx].skin_idx;
          if (skin_idx >= 0) {
            OmdlSkin *skin = &osg->skins[skin_idx];
            for (uint32_t j = 0; j < skin->joints_count; j++) {
              if (osg->skin_joints[skin->joints_offset + j] ==
                  (uint32_t)bnode_idx) {
                s_grab_local_j = j;
                break;
              }
            }
          }
          if (s_grab_local_j >= 0) {
            MeshBoneOverride *override =
                mesh_bone_override_get(m, (uint32_t)s_grab_local_j, true);
            if (!override) {
              ed_grab_active = false;
              return;
            }
            if (!override->active) {
              glm_mat4_identity(override->world_offset);
              override->active = true;
            }
            glm_mat4_copy(override->world_offset, s_grab_initial_bone_override);
          } else {
            glm_mat4_identity(s_grab_initial_bone_override);
          }
          glm_mat4_copy(osg->world_transforms[bnode_idx], s_grab_initial_model);
          glm_vec3_copy(s_grab_initial_model[3], ed_grab_pivot);
        }
      }
    }

    if (!ed_grab_is_bone) {
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      if (instance)
        glm_mat4_copy(instance->instance_transform, s_grab_initial_root_local);
    }
  } else if (sdf_i >= 0) {
    SdfPrimitive *prim = &scene->sdfs[sdf_i];
    mat4 __attribute__((aligned(32))) tmp;
    glm_mat4_inv(prim->inverseTransform, tmp);
    glm_mat4_copy(tmp, s_grab_initial_model);
    glm_mat4_copy(tmp, s_grab_initial_local);
    glm_vec3_copy(tmp[3], ed_grab_pivot);
  }

  if (mode == 1) {
    vec2 sc;
    if (world_to_screen(ed_grab_pivot, sc)) {
      ed_rot_start_angle = atan2(ed_ui_my - sc[1], (float)ed_ui_mx - sc[0]);
    } else {
      ed_rot_start_angle = 0.0;
    }
  }

  if (ed_grab_active)
    keychord_set_prefix_capture_enabled(ed_duplicate_placement_active);
  if (ed_grab_active)
    keymap_set_overriding(&ed_grab_keymap);
}

bool editor_transform_begin(EditorTransformMode mode) {
  if (mode != EDITOR_TRANSFORM_TRANSLATE && mode != EDITOR_TRANSFORM_ROTATE)
    return false;
  editor_start_transform((int)mode, -1);
  return ed_grab_active;
}

void cb_rotate_under_cursor(void) { editor_rotate_under_cursor(); }
