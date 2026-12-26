/// transform_session — grab and turn from the keyboard, as one move that can be cancelled
#include "editor_frames.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "handles.h"
#include "moved.h"

/// State

void *editor_selected_bone = NULL;
bool ed_grab_active = false;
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
bool ed_grab_is_bone = false;
int ed_grab_mesh_index = -1;

static void start(int mode, int mesh, int field);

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
  return editor_moved_has_mesh(mesh_index) || (mesh_index >= 0 && ed_grab_mesh_index == mesh_index);
}

static bool ctrl_held(void) {
  return context.window && (glfwGetKey(context.window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                            glfwGetKey(context.window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS);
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
    if ((ctrl_held() || gizmo.ground) && !editor.mesh_edit_mode && ed_grab_axis != 2) {
      if (ctrl_held() && ed_grab_axis == 0)
        for (int axis = 0; axis < 3; ++axis)
          delta[axis] = obs_handle_step(delta[axis], GIZMO_STEP);
      else if (ctrl_held() && !ed_grab_custom_axis_active)
        delta[ed_grab_axis - 1] = obs_handle_step(delta[ed_grab_axis - 1], GIZMO_STEP);
      mat4 there;
      glm_translate_make(there, delta);
      float drop;
      if (editor_moved_ground(there, &drop))
        delta[1] -= drop;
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

    if (ctrl_held() && !editor.mesh_edit_mode)
      angle = obs_handle_step(angle, GIZMO_STEP_TURN);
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
  editor_moved_apply(T);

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

static void ended(void) {
  ed_grab_active = false;
  ed_grab_just_finished = true;
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  keymap_clear_overriding();
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(false);
  keychord_clear_prefix_arg();
  ed_grab_mesh_index = -1;
  ed_grab_custom_axis_active = false;
}

void grab_cancel(void) {
  if (!ed_grab_active)
    return;
  if (ed_mesh_edit.moving)
    editor_mesh_edit_transform_finish(false);
  editor_moved_cancel();
  editor_duplicate_cancel_placement();
  ended();
}

/* A copy that is set down is new: taking its way back would hide it in what it
 * was copied from. */
static void keep(void) {
  editor_moved_keep(ed_duplicate_placement_active ? NULL : ed_transform_mode == EDITOR_TRANSFORM_ROTATE ? "a turn" : "a move");
}

void grab_confirm(void) {
  if (!ed_grab_active)
    return;
  if (ed_mesh_edit.moving)
    editor_mesh_edit_transform_finish(true);
  if (ed_duplicate_placement_active) {
    ed_grab_exact_axis_apply = ed_grab_exact_axis_pending && !ed_grab_cursor_moved;
    apply_grab_update();
  }
  keep();
  editor_duplicate_finish_placement();
  ended();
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

/* Where it was put is where it stays, wherever the pointer is. */
static void settle(void) {
  keep();
  editor_duplicate_finish_placement();
  ended();
}

bool editor_transform_reset_origin(void) {
  if (!ed_grab_active || ed_transform_mode != EDITOR_TRANSFORM_TRANSLATE || !editor_moved_active())
    return false;
  vec3 home;
  editor_moved_home(home);
  glm_vec3_negate(home);
  mat4 there;
  glm_translate_make(there, home);
  editor_moved_apply(there);
  settle();
  return true;
}

bool editor_transform_zero(void) {
  const bool started_here = !ed_grab_active;
  if (started_here && !editor_transform_begin(gizmo.mode == GIZMO_MODE_ROTATE ? EDITOR_TRANSFORM_ROTATE : EDITOR_TRANSFORM_TRANSLATE))
    return false;
  if (ed_transform_mode != EDITOR_TRANSFORM_ROTATE)
    return editor_transform_reset_origin();
  if (editor_moved_straighten()) {
    settle();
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

/* Distance fields that are selected, on their own or inside a selected group. */
int editor_selected_fields(int *indices, int most) {
  int count = 0;
  for (int32_t i = 1; scene && i < scene->tree.count && count < most; ++i) {
    const SceneNode *node = &scene->tree.nodes[i];
    if (node->sdf_index < 0 || node->sdf_index >= (int)scene->sdf_count)
      continue;
    bool selected = node->selected;
    for (int32_t up = node->parent; !selected && up >= 0; up = scene->tree.nodes[up].parent)
      selected = scene->tree.nodes[up].selected && scene->tree.nodes[up].selected_group;
    if (selected)
      indices[count++] = node->sdf_index;
  }
  if (!count && editor.inspector.selected_mesh_index < 0 && g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count)
    indices[count++] = g_selected_sdf_index;
  return count;
}

static void hold_point(vec3 point) {
  glm_vec3_copy(point, s_grab_point);
  s_grab_held = ed_grab_active;
}

/* Starts on everything that is selected, wherever the pointer is. False when
 * nothing is: only then does the picture under the pointer decide. */
static bool editor_start_selected(int mode) {
  if (ed_grab_active || !scene || editor.mesh_edit_mode)
    return false;
  start(mode, -1, -1);
  if (!ed_grab_active)
    return false;
  if (editor_grab_pointer_blocked())
    return true;
  /* Taken by a point of its own, that point stays under the pointer. */
  editor_pane_follow_pointer();
  const GizmoTarget under = gizmo_hit_target(ed_ui_mx, (double)context.drawExtent.height - ed_ui_my);
  if (under.kind == GIZMO_TARGET_MESH ? editor_moved_has_mesh(under.index) : under.kind == GIZMO_TARGET_SDF && editor_moved_has_field(under.index))
    hold_point((float *)under.point);
  return true;
}

static void editor_grab_under_cursor(bool select_target) {
  if (editor.mesh_edit_mode) {
    (void)editor_mesh_edit_transform_begin(EDITOR_TRANSFORM_TRANSLATE);
    return;
  }
  if (editor_start_selected(EDITOR_TRANSFORM_TRANSLATE) || ed_grab_active || !scene || editor_grab_pointer_blocked())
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
  if (target.kind == GIZMO_TARGET_MESH) {
    if (target.index < 0 || target.index >= (int)scene->meshes.count)
      return;
    if (select_target)
      inspector_select_mesh(target.index);
    start(EDITOR_TRANSFORM_TRANSLATE, target.index, -1);
    hold_point(target.point);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    /* A shape has no outline to say what was taken: grabbing one selects it. */
    editor_select_sdf(target.index);
    start(EDITOR_TRANSFORM_TRANSLATE, -1, target.index);
    hold_point(target.point);
  }
}

static void editor_rotate_under_cursor(void) {
  if (editor_start_selected(EDITOR_TRANSFORM_ROTATE) || ed_grab_active || !scene || editor_grab_pointer_blocked())
    return;
  editor_pane_follow_pointer();
  const double x = ed_ui_mx;
  const double y = (double)context.drawExtent.height - ed_ui_my;
  const GizmoTarget target = gizmo_hit_target(x, y);
  if (target.kind == GIZMO_TARGET_MESH && target.index >= 0 &&
      target.index < (int)scene->meshes.count) {
    inspector_select_mesh(target.index);
    start(EDITOR_TRANSFORM_ROTATE, target.index, -1);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    editor_select_sdf(target.index);
    start(EDITOR_TRANSFORM_ROTATE, -1, target.index);
  }
}

void editor_grab_cursor_without_selection(void) {
  editor_grab_under_cursor(false);
}

void editor_grab_cursor_and_select(void) {
  editor_grab_under_cursor(true);
}

void editor_grab_selected_mesh(void) {
  if (editor.mesh_edit_mode)
    (void)editor_mesh_edit_transform_begin(EDITOR_TRANSFORM_TRANSLATE);
  else
    (void)editor_start_selected(EDITOR_TRANSFORM_TRANSLATE);
}

/* A mesh, or a field, or with -1 for both all that is selected. */
static void start(int mode, int mesh, int field) {
  if (ed_grab_active || gizmo.dragging != GIZMO_PART_NONE || !editor_moved_begin(mesh, field))
    return;
  ed_grab_active = true;
  s_grab_held = false;
  ed_grab_mesh_index = editor_moved_mesh();
  ed_grab_is_bone = editor_moved_bone();
  ed_transform_mode = mode;
  ed_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  ed_grab_snap_step_m = 0.0f;
  ed_grab_cursor_moved = false;
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  ed_grab_start_mx = (float)ed_ui_mx;
  ed_grab_start_my = (float)ed_ui_my;
  editor_moved_pivot(ed_grab_pivot);
  vec2 screen;
  ed_rot_start_angle = mode == EDITOR_TRANSFORM_ROTATE && world_to_screen(ed_grab_pivot, screen)
                           ? atan2(ed_ui_my - screen[1], (float)ed_ui_mx - screen[0])
                           : 0.0;
  keychord_set_prefix_capture_enabled(ed_duplicate_placement_active);
  keymap_set_overriding(&ed_grab_keymap);
}

bool editor_transform_begin(EditorTransformMode mode) {
  if (mode != EDITOR_TRANSFORM_TRANSLATE && mode != EDITOR_TRANSFORM_ROTATE)
    return false;
  if (editor.mesh_edit_mode) {
    (void)editor_mesh_edit_transform_begin(mode);
    return ed_grab_active;
  }
  start((int)mode, -1, -1);
  /* The tree may not have caught up with what is selected. */
  const int selected = editor.inspector.selected_mesh_index;
  if (ed_grab_active && selected >= 0 && !ed_grab_is_bone && !editor_moved_has_mesh(selected)) {
    editor_moved_cancel();
    ed_grab_active = false;
    start((int)mode, selected, -1);
  }
  return ed_grab_active;
}

void cb_rotate_under_cursor(void) { editor_rotate_under_cursor(); }
