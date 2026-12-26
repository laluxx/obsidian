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
#include "window.h"

#define IN_THE_AIR 3.0f /* metres before the eye, with nothing behind it */

extern float orbitDistance;
extern double vertico_last_key_time;

/// State

static struct {
  ObsWallTextStyle style;
  bool aimed;   /* `pose` says where */
  bool reading; /* the minibuffer is asking */
  bool carried; /* written, and on the way to its place */
  double x, y;  /* where on the screen it stays, from the top left */
  float size;   /* times what suits the distance */
  bool surface; /* there is something behind it: a plane */
  vec3 on, off; /* a point of that and where it faces */
  double closed; /* when the minibuffer went away; 0 while it is there */
  double looked; /* when it was last asked for */
  mat4 seen;    /* the view it was asked with */
  mat4 pose;    /* x along the line, y up it, z off the wall; capitals of 1 */
  vec4 ink;
  int existing; /* the text being changed, or -1 */
  char shown[OBS_BUFFER_CAPACITY];
  ObsTextShape shape;
} s_text = {.existing = -1};

/// Where

/* The way a surface faces. */
static bool facing(const GizmoTarget *here, vec3 normal) {
  glm_vec3_copy((float *)here->normal, normal);
  if (glm_vec3_norm(normal) < 0.5f)
    return false;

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

static float height_at(vec3 point) {
  if (s_text.style.height > 0.0f)
    return s_text.style.height * s_text.size;
  return 0.12f * s_text.size * tanf(glm_rad(camera.fov) * 0.5f) *
         glm_vec3_distance(camera.position, point);
}

/* From the eye through the place on the screen where it stays. */
static void sight(vec3 way) {
  vec3 from;
  gizmo_pixel_ray(s_text.x, s_text.y, from, way);
  glm_vec3_normalize(way);
}

static bool look_behind(bool may_change);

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
  s_text.x = x;
  s_text.y = y;
  s_text.size = 1.0f;
  return look_behind(true);
}

/* What is behind it now, and how one writes on that. */
static bool look_behind(bool may_change) {
  const ObsWallTextStyle *style = &s_text.style;
  const double x = s_text.x, y = s_text.y;
  const GizmoTarget here = gizmo_hit_target(x, y);
  const bool hit = here.kind != GIZMO_TARGET_NONE;
  s_text.looked = glfwGetTime();
  glm_mat4_copy(camera.view_matrix, s_text.seen);

  vec4 under = {0.0f, 0.0f, 0.0f, 1.0f};
  if (here.kind == GIZMO_TARGET_MESH) {
    Mesh *m = &scene->meshes.items[here.index];
    if (m->is_text && may_change) {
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
    vec3 way;
    sight(way);
    glm_vec3_copy(camera.position, point);
    glm_vec3_muladds(way, may_change ? glm_clamp(orbitDistance, 1.0f, 20.0f) : IN_THE_AIR, point);
  }
  if (!hit || !facing(&here, normal))
    glm_vec3_negate_to(camera.front, normal);
  s_text.surface = hit;
  glm_vec3_copy(point, s_text.on);
  glm_vec3_copy(normal, s_text.off);
  pose_on(point, normal, height_at(point));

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
    s_text.closed = 0.0;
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
  s_text.aimed = s_text.reading = s_text.carried = false;
  s_text.existing = -1;
}

static bool set_down(const char *string);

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
  if (s_text.reading && s_text.existing < 0) {
    s_text.reading = false;
    s_text.carried = true;
    snprintf(s_text.shown, sizeof(s_text.shown), "%s", string);
    message(MSG_INFO, "Look and fly: it comes along. RET sets it down, + - size it, ESC lets it go");
    return true;
  }
  return set_down(string);
}

static bool set_down(const char *string) {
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

/// Carrying it

bool wall_text_carried(void) { return s_text.carried; }

bool wall_text_key(int key, int action) {
  if (!s_text.carried || action == GLFW_RELEASE)
    return false;
  if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
    (void)look_behind(false); /* exactly there, however quickly one looked */
    char text[sizeof(s_text.shown)];
    memcpy(text, s_text.shown, sizeof(text));
    if (set_down(text))
      message(MSG_INFO, "There it stays");
    return true;
  }
  if (key == GLFW_KEY_ESCAPE) {
    drop();
    message(MSG_INFO, "Nothing was written");
    return true;
  }
  if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD || key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
    const bool more = key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD;
    s_text.size = glm_clamp(s_text.size * (more ? 1.12f : 1.0f / 1.12f), 0.1f, 20.0f);
    return true;
  }
  return false;
}

/* It stays where it is on the screen. Asking what a pixel shows waits for the
 * graphics card, so in between it slides over the plane that was there last. */
static void follow(void) {
  if (glfwGetTime() - s_text.looked > 0.08 && memcmp(camera.view_matrix, s_text.seen, sizeof(mat4))) {
    (void)look_behind(false);
    return;
  }
  vec3 way, to, point;
  sight(way);
  glm_vec3_sub(s_text.on, camera.position, to);
  const float along = glm_vec3_dot(way, s_text.off);
  float t = s_text.surface && fabsf(along) > 0.02f ? glm_vec3_dot(to, s_text.off) / along : 0.0f;
  if (t <= 0.05f || t > 400.0f) {
    t = IN_THE_AIR;
    if (!s_text.surface)
      glm_vec3_negate_to(camera.front, s_text.off);
  }
  glm_vec3_copy(camera.position, point);
  glm_vec3_muladds(way, t, point);
  pose_on(point, s_text.off, height_at(point));
}

/// Showing it

void wall_text_render(void) {
  if (s_text.carried) {
    if (!obs_editor_enabled() || editor.mesh_edit_mode) {
      drop();
      return;
    }
    follow();
    obs_triangles_flat(s_text.shape.points, s_text.shape.count, s_text.pose,
                       s_text.ink);
    return;
  }
  if (!s_text.reading)
    return;
  if (!vertico.is_active || !vertico.text_input_mode) {
    /* Sent, or thought better of: what was sent arrives a moment later. */
    if (s_text.closed == 0.0)
      s_text.closed = glfwGetTime();
    if (glfwGetTime() - s_text.closed > 0.5)
      drop();
    return;
  }
  if (s_text.existing < 0)
    follow();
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
