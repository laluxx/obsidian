/// wall_text — writing on whatever is under the pointer
#include "wall_text.h"
#include "bindings.h"
#include "context.h"
#include "editor_frames.h"
#include "editor_internal.h"
#include "font_utf8.h"
#include "gizmo.h"
#include "pick.h"
#include "text_shape.h"

extern float orbitDistance;
extern double vertico_last_key_time;

/// State

static struct {
  ObsWallTextStyle style;
  bool aimed;   /* `pose` says where */
  bool reading; /* the minibuffer is asking */
  mat4 pose;    /* x along the line, y up it, z off the wall; capitals of 1 */
  vec4 ink;
  int existing; /* the text being changed, or -1 */
  char shown[OBS_BUFFER_CAPACITY];
  ObsTextShape shape;
} s_text = {.existing = -1};

/// Where

/* The way a surface faces, from how far off its pixels around this one are. */
static bool facing(double x, double y, const GizmoTarget *here, vec3 normal) {
  static const int around[4][2] = {{7, 0}, {0, -7}, {-7, 0}, {0, 7}};
  vec3 to[4];
  bool known[4];
  for (int i = 0; i < 4; ++i) {
    const GizmoTarget t = gizmo_hit_target(x + around[i][0], y + around[i][1]);
    known[i] = t.kind == here->kind && t.index == here->index;
    glm_vec3_sub((float *)t.point, (float *)here->point, to[i]);
  }
  glm_vec3_zero(normal);
  for (int i = 0; i < 4; ++i) { /* counterclockwise as seen */
    const int next = (i + 1) % 4;
    vec3 n;
    if (!known[i] || !known[next])
      continue;
    glm_vec3_crossn(to[i], to[next], n);
    glm_vec3_add(normal, n, normal);
  }
  if (glm_vec3_norm(normal) < 0.5f)
    return false;
  glm_vec3_normalize(normal);
  if (glm_vec3_dot(normal, camera.front) > 0.0f)
    glm_vec3_negate(normal);

  /* What is nearly straight is straight: a wall, or a side of the thing. */
  const float straight = cosf(glm_rad(4.0f));
  for (int set = 0; set < 2; ++set)
    for (int axis = 0; axis < 3; ++axis) {
      vec3 side = {axis == 0, axis == 1, axis == 2};
      if (set && here->kind == GIZMO_TARGET_MESH)
        glm_vec3_copy(scene->meshes.items[here->index].model[axis], side);
      glm_vec3_normalize(side);
      const float along = glm_vec3_dot(side, normal);
      if (fabsf(along) > straight) {
        glm_vec3_scale(side, along < 0.0f ? -1.0f : 1.0f, normal);
        return true;
      }
    }
  return true;
}

static void pose_on(vec3 point, vec3 normal, float height) {
  /* Upright on walls; on floors and ceilings, upright for who looks. */
  vec3 up = {0.0f, 1.0f, 0.0f}, right;
  if (fabsf(normal[1]) > 0.85f)
    glm_vec3_copy(camera.up, up);
  if (fabsf(normal[1]) > 0.85f && fabsf(glm_vec3_dot(up, normal)) > 0.99f)
    glm_vec3_copy(camera.front, up);
  glm_vec3_crossn(up, normal, right);
  glm_vec3_cross(normal, right, up);
  glm_mat4_identity(s_text.pose);
  glm_vec3_scale(right, height, s_text.pose[0]);
  glm_vec3_scale(up, height, s_text.pose[1]);
  glm_vec3_scale(normal, height, s_text.pose[2]);
  glm_vec3_copy(point, s_text.pose[3]);
  /* Clear of the wall, so that they do not fight over pixels. */
  glm_vec3_muladds(normal, fmaxf(0.012f * height, 0.0015f), s_text.pose[3]);
}

bool wall_text_aim(const ObsWallTextStyle *style) {
  if (!scene || camera.active || editor.mesh_edit_mode || ed_grab_active)
    return false;
  editor_pane_follow_pointer();
  s_text.style = *style;
  s_text.existing = -1;
  s_text.shown[0] = '\0';
  camera_update(&camera);

  double x = ed_ui_mx, y = (double)context.drawExtent.height - ed_ui_my;
  float px = 0.0f, py = 0.0f, pw = (float)context.drawExtent.width,
        ph = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&px, &py, &pw, &ph);
  if (editor_wants_mouse() || x < px || x >= px + pw || ed_ui_my < py ||
      ed_ui_my >= py + ph) {
    x = px + pw * 0.5f;
    y = context.drawExtent.height - (py + ph * 0.5f);
  }
  const GizmoTarget here = gizmo_hit_target(x, y);
  const bool hit = here.kind != GIZMO_TARGET_NONE;

  vec4 under = {0.0f, 0.0f, 0.0f, 1.0f};
  if (here.kind == GIZMO_TARGET_MESH) {
    Mesh *m = &scene->meshes.items[here.index];
    if (m->is_text) {
      s_text.existing = here.index;
      glm_mat4_copy(m->model, s_text.pose);
      glm_vec4_copy(m->baseColorFactor, s_text.ink);
      s_text.aimed = true;
      return true;
    }
    glm_vec4_copy(m->baseColorFactor, under);
  } else if (hit) {
    glm_vec4_copy(scene->sdfs[here.index].color, under);
  }

  vec3 point, normal;
  if (hit) {
    glm_vec3_copy((float *)here.point, point);
  } else { /* into the air, facing whoever writes */
    glm_vec3_copy(camera.position, point);
    glm_vec3_muladds(camera.front, glm_clamp(orbitDistance, 1.0f, 20.0f), point);
  }
  if (!hit || !facing(x, y, &here, normal))
    glm_vec3_negate_to(camera.front, normal);

  float height = style->height;
  if (height <= 0.0f)
    height = 0.12f * tanf(glm_rad(camera.fov) * 0.5f) *
             glm_vec3_distance(camera.position, point);
  pose_on(point, normal, height);

  if (style->color[0] >= 0.0f) {
    glm_vec4((float *)style->color, 1.0f, s_text.ink);
  } else {
    const float light = 0.2126f * under[0] + 0.7152f * under[1] + 0.0722f * under[2];
    const float ink = light > 0.3f ? 0.015f : 0.9f;
    glm_vec4_copy((vec4){ink, ink, ink, 1.0f}, s_text.ink);
  }
  s_text.aimed = true;
  return true;
}

/// What

bool wall_text_read(const char *name) {
  for (size_t i = 0; i < obs_monad_interactive_command_count(); ++i) {
    const ObsInteractiveCommand *command = obs_monad_interactive_command_at(i);
    if (strcmp(command->name, name))
      continue;
    vertico_read_interactive_command(command);
    if (!vertico.is_active)
      return false;
    s_text.reading = true;
    if (s_text.existing >= 0) { /* go on from what is there */
      const char *was = scene->meshes.items[s_text.existing].name;
      const unsigned char *at = (const unsigned char *)(was ? was : "");
      while (*at)
        vertico_insert_char(obs_font_utf8_next(&at));
    }
    return true;
  }
  return false;
}

static void drop(void) {
  s_text.aimed = s_text.reading = false;
  s_text.existing = -1;
}

bool wall_text_put(const char *string) {
  if (!scene || !string || !*string) {
    drop();
    return false;
  }
  if (!s_text.aimed && !wall_text_aim(&s_text.style))
    return false;
  if (!obs_text_shape(s_text.style.font, string, &s_text.shape) ||
      !s_text.shape.count) {
    drop();
    message(MSG_WARNING, "The font has nothing to show for that");
    return false;
  }
  const int index = obs_mesh_flat(string, s_text.shape.points, s_text.shape.count,
                                  s_text.pose, s_text.ink, s_text.existing);
  const bool changed = s_text.existing >= 0;
  drop();
  if (index < 0) {
    message(MSG_ERROR, "There is no room for that text");
    return false;
  }
  if (!changed)
    inspector_select_mesh(index);
  return true;
}

/// Showing it

void wall_text_render(void) {
  if (!s_text.reading)
    return;
  if (!vertico.is_active || !vertico.text_input_mode) {
    drop(); /* sent, or thought better of */
    return;
  }
  const char *typed = vertico.input.bytes ? vertico.input.text : "";
  if (!s_text.shape.high[1] || strcmp(typed, s_text.shown)) {
    snprintf(s_text.shown, sizeof(s_text.shown), "%s", typed);
    if (!obs_text_shape(s_text.style.font, typed, &s_text.shape))
      return;
  }
  obs_triangles_flat(s_text.shape.points, s_text.shape.count, s_text.pose,
                     s_text.ink);
  if (fmod(glfwGetTime() - vertico_last_key_time, 1.0) < 0.6) {
    const float x = s_text.shape.caret[0] + 0.08f, y = s_text.shape.caret[1];
    const float w = 0.07f, low = y - 0.2f, high = y + 1.15f;
    vec2 caret[6] = {{x, low}, {x + w, low}, {x + w, high},
                     {x, low}, {x + w, high}, {x, high}};
    vec4 color = {0.25f, 0.55f, 1.0f, 1.0f};
    obs_triangles_flat(caret, 6, s_text.pose, color);
  }
}

void wall_text_cleanup(void) {
  drop();
  obs_text_shape_free(&s_text.shape);
  obs_text_shape_shutdown();
}
