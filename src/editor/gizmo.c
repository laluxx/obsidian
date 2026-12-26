/// gizmo — handles on what is selected: pull it, turn it, stretch it
#include "gizmo.h"
#include "cue.h"
#include "editor.h"
#include "editor_frames.h"
#include "editor_internal.h"
#include "handles.h"
#include "live_editor.h"
#include "moved.h"
#include "sdf_sculpt.h"
#include "sdf_viewport.h"
#include "selection_marks.h"
#include "view_boxes.h"
#include "model_drop.h"
#include "viewport_coordinates.h"
#include "widgets.h"
#include "window.h"
#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/// Shape

/* In parts of an arm, which is so many pixels long. */
#define GIZMO_SCREEN_SIZE 120.0f
#define ARM_FROM 0.13f
#define ARM_TO 0.80f
#define CONE_WIDE 0.062f
#define CUBE_HALF 0.052f
#define PLANE_FROM 0.30f
#define PLANE_TO 0.52f
#define RING_VIEW 1.16f
#define RING_POINTS 72
#define NEAR_PX 9.0f

GizmoState gizmo = {0};

static struct { /* where it is, this frame */
  bool shown;
  vec3 at, eye; /* `eye` points from it to the camera */
  mat3 axes;
  float unit; /* metres an arm is long */
  vec2 middle;
} g;

static struct { /* what is being done */
  float x, y;             /* the pointer, slowed down where Shift is held */
  float last_x, last_y;
  float sides[3];
  float hand_x, hand_y;   /* where it really is */
  float from_x, from_y;
  vec3 pivot, normal, arm, grip; /* where it is held: from the pivot, on the ring */
  mat3 axes;
  float unit, start;
  bool side_on;           /* the ring is seen from its edge: along the picture then */
  vec2 along;
  versor ball;
  float angle;
  vec3 delta, by;
  float drop;             /* how much of the way to the ground */
  bool sits, stepped;
  double at;              /* when it was applied */
  bool late;              /* the pointer went on since */
  int tooth;
} drag;

static float s_glow[GIZMO_PART_COUNT]; /* 0 at rest .. 1 under the pointer */
static float s_busy, s_seat, s_eyes[2];
static vec3 s_seat_at;
static float s_seat_wide[2];

static bool held(int a, int b) {
  return context.window && (glfwGetKey(context.window, a) == GLFW_PRESS || glfwGetKey(context.window, b) == GLFW_PRESS);
}
static bool ctrl(void) { return held(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL); }
static bool steps(void) { return ctrl() != gizmo.snap; }

bool gizmo_should_render(void) {
  return !model_drop_carried() && (gizmo.active || (scene && editor_moved_several())) && !editor_transform_active() && !editor.mesh_edit_mode;
}

bool gizmo_scale_center_hit_test(double mouse_x, double mouse_y, double center_x, double center_y) {
  const double radius = GIZMO_SCREEN_SIZE * 0.08 * 1.5, dx = mouse_x - center_x, dy = mouse_y - center_y;
  return dx * dx + dy * dy < radius * radius;
}

/* An arm is as long on the screen however far away it is. */
static float arm_length(vec3 at) {
  float h = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(NULL, NULL, NULL, &h);
  vec3 to;
  glm_vec3_sub(at, camera.position, to);
  const float deep = fmaxf(glm_vec3_dot(to, camera.front), 0.02f);
  return GIZMO_SCREEN_SIZE * 2.0f * deep / (h * fmaxf(fabsf(camera.projection_matrix[1][1]), 1e-3f));
}

static bool place(void) {
  g.shown = false;
  if (!scene || !gizmo_should_render())
    return false;
  mat3 own;
  if (!editor_moved_look(g.at, own))
    return false;
  if (gizmo.own_axes || gizmo.mode == GIZMO_MODE_SCALE)
    glm_mat3_copy(own, g.axes);
  else
    glm_mat3_identity(g.axes);
  if (gizmo.dragging != GIZMO_PART_NONE) {
    glm_mat3_copy(drag.axes, g.axes);
    glm_vec3_add(drag.pivot, drag.delta, g.at);
  }
  glm_vec3_sub(camera.position, g.at, g.eye);
  glm_vec3_normalize(g.eye);
  g.unit = arm_length(g.at);
  g.shown = gizmo_world_pixel(g.at, g.middle);
  return g.shown;
}

/* From the middle, along two axes. */
static bool spot(int a, float along, int b, float across, vec2 out) {
  vec3 p;
  for (int k = 0; k < 3; ++k)
    p[k] = g.at[k] + g.unit * (along * g.axes[a][k] + across * g.axes[b][k]);
  return gizmo_world_pixel(p, out);
}
static const int PAIR[3][2] = {{0, 1}, {0, 2}, {1, 2}}; /* of XY, XZ and YZ */

/* An arm that points at the eye, and a square seen from its edge, cannot be
 * used: they go, softly. */
static float arm_seen(int a) { return 1.0f - glm_smoothstep(0.955f, 0.99f, fabsf(glm_vec3_dot(g.axes[a], g.eye))); }
static float plane_seen(int p) { return glm_smoothstep(0.10f, 0.24f, fabsf(glm_vec3_dot(g.axes[2 - p], g.eye))); }
/* The squares lie on the side one looks from. */
static float side(int a) {
  if (gizmo.dragging != GIZMO_PART_NONE)
    return drag.sides[a]; /* they do not jump over while one is held */
  return glm_vec3_dot(g.axes[a], g.eye) >= 0.0f ? 1.0f : -1.0f;
}
static bool square(int p, vec2 corner[4]) {
  const int a = PAIR[p][0], b = PAIR[p][1];
  const float u = side(a), v = side(b);
  return spot(a, u * PLANE_FROM, b, v * PLANE_FROM, corner[0]) && spot(a, u * PLANE_TO, b, v * PLANE_FROM, corner[1]) &&
         spot(a, u * PLANE_TO, b, v * PLANE_TO, corner[2]) && spot(a, u * PLANE_FROM, b, v * PLANE_TO, corner[3]);
}
/* A point of a ring, and how much it faces the eye. */
static float ring_point(int a, int i, vec2 out, bool *ok) {
  const int u = (a + 1) % 3, v = (a + 2) % 3;
  const float t = 2.0f * GLM_PIf * (float)i / RING_POINTS;
  *ok = spot(u, cosf(t), v, sinf(t), out);
  return cosf(t) * glm_vec3_dot(g.axes[u], g.eye) + sinf(t) * glm_vec3_dot(g.axes[v], g.eye);
}

/// What is under the pointer

static float ring_away(int a, vec2 p) {
  const bool edge = fabsf(glm_vec3_dot(g.axes[a], g.eye)) < 0.12f;
  float best = INFINITY;
  vec2 last = {0.0f, 0.0f};
  bool good = false;
  for (int i = 0; i <= RING_POINTS; ++i) {
    vec2 at;
    bool ok;
    const float facing = ring_point(a, i, at, &ok);
    /* Seen from its edge it is a line through the middle: only its ends count,
     * the rest belongs to the ball. */
    ok = ok && facing > -0.06f && (!edge || glm_vec2_distance(at, g.middle) > 0.55f * GIZMO_SCREEN_SIZE);
    if (ok && good)
      best = fminf(best, obs_handle_segment(p, last, at));
    glm_vec2_copy(at, last);
    good = ok;
  }
  return best;
}

static GizmoPart under(float x, float y) {
  vec2 p = {x, y};
  GizmoPart best = GIZMO_PART_NONE;
  float nearest = NEAR_PX;
  if (gizmo.mode == GIZMO_MODE_ROTATE) {
    for (int a = 0; a < 3; ++a) {
      const float away = ring_away(a, p);
      if (away < nearest) {
        nearest = away;
        best = (GizmoPart)(GIZMO_PART_RX + a);
      }
    }
    const float out = glm_vec2_distance(p, g.middle);
    if (fabsf(out - RING_VIEW * GIZMO_SCREEN_SIZE) < nearest)
      best = GIZMO_PART_RV;
    int part = (int)best;
    if (!obs_monad_live_editor_gizmo_rotation_hover_priority((int)best, out < 0.96f * GIZMO_SCREEN_SIZE, &part) && best == GIZMO_PART_NONE &&
        out < 0.96f * GIZMO_SCREEN_SIZE)
      part = GIZMO_PART_SPHERE;
    return (GizmoPart)part;
  }
  if (gizmo_scale_center_hit_test(x, y, g.middle[0], g.middle[1]))
    return GIZMO_PART_XYZ;
  for (int i = 0; i < 3; ++i) {
    vec2 corner[4];
    if (plane_seen(i) > 0.4f && square(i, corner) && obs_handle_inside(p, corner, 4))
      return (GizmoPart)(GIZMO_PART_XY + i);
  }
  for (int a = 0; a < 3; ++a) {
    vec2 from, to;
    if (arm_seen(a) < 0.4f || !spot(a, ARM_FROM, a, 0.0f, from) || !spot(a, 1.0f, a, 0.0f, to))
      continue;
    const float away = obs_handle_segment(p, from, to);
    if (away < nearest) {
      nearest = away;
      best = (GizmoPart)a;
    }
  }
  return best;
}

static void hover(float x, float y) {
  const GizmoPart before = gizmo.hovered;
  gizmo.hovered = place() ? under(x, y) : GIZMO_PART_NONE;
  if (gizmo.hovered != before && gizmo.hovered != GIZMO_PART_NONE && gizmo.hovered != GIZMO_PART_SPHERE)
    obs_cue_play(OBS_CUE_TOUCH, obs_cue_note(7 + (int)gizmo.hovered % 3), 0.5f, NULL);
  const bool taken = (gizmo.hovered != GIZMO_PART_NONE && gizmo.hovered != GIZMO_PART_SPHERE) || editor_transform_active() || editor.mesh_edit_mode;
  view_boxes_hover(taken ? -1.0f : x, y);
}
static void hover_nothing(void) {
  gizmo.hovered = GIZMO_PART_NONE;
  view_boxes_hover(-1.0f, 0.0f);
}

/// Pulling

static bool on_plane(const vec3 normal, float x, float y, vec3 at) {
  vec3 eye, way;
  gizmo_pixel_ray(x, y, eye, way);
  return obs_handle_plane(drag.pivot, normal, eye, way, 400.0f * drag.unit, at);
}
static bool on_axis(int a, float x, float y, float *along) {
  vec3 eye, way;
  gizmo_pixel_ray(x, y, eye, way);
  if (!obs_handle_along(drag.pivot, drag.axes[a], eye, way, along))
    return false;
  *along = glm_clamp(*along, -400.0f * drag.unit, 400.0f * drag.unit);
  return true;
}
static float across_screen(void) { return drag.x - drag.from_x + drag.y - drag.from_y; }

static bool begin(GizmoPart part, float x, float y) {
  if (!place() || !editor_moved_begin(-1, -1))
    return false;
  memset(&drag, 0, sizeof(drag));
  drag.x = drag.last_x = drag.from_x = drag.hand_x = x;
  drag.y = drag.last_y = drag.from_y = drag.hand_y = y;
  editor_moved_pivot(drag.pivot);
  glm_mat3_copy(g.axes, drag.axes);
  drag.unit = g.unit;
  for (int a = 0; a < 3; ++a)
    drag.sides[a] = side(a);
  glm_vec3_one(drag.by);
  glm_quat_identity(drag.ball);
  if (part <= GIZMO_PART_Z)
    (void)on_axis(part, x, y, &drag.start);
  else if (part <= GIZMO_PART_YZ)
    glm_vec3_copy(drag.axes[2 - (part - GIZMO_PART_XY)], drag.normal);
  else if (part == GIZMO_PART_XYZ)
    glm_vec3_copy(camera.front, drag.normal);
  else if (part == GIZMO_PART_RV)
    glm_vec3_copy(g.eye, drag.normal);
  else if (part != GIZMO_PART_SPHERE)
    glm_vec3_copy(drag.axes[part - GIZMO_PART_RX], drag.normal);
  if ((part >= GIZMO_PART_XY && part <= GIZMO_PART_YZ) || part == GIZMO_PART_XYZ) {
    if (!on_plane(drag.normal, x, y, drag.grip))
      glm_vec3_copy(drag.pivot, drag.grip);
  } else if (part == GIZMO_PART_RV || (part >= GIZMO_PART_RX && part <= GIZMO_PART_RZ)) {
    vec3 at;
    drag.side_on = fabsf(glm_vec3_dot(drag.normal, g.eye)) < 0.20f || !on_plane(drag.normal, x, y, at);
    if (!drag.side_on)
      glm_vec3_sub(at, drag.pivot, drag.arm);
    if (drag.side_on || glm_vec3_norm(drag.arm) < 1e-3f * drag.unit) {
      drag.side_on = true;
      /* Its near side runs across the picture: it follows the hand there. */
      vec3 run, near;
      vec2 a, b;
      glm_vec3_cross(drag.normal, g.eye, run);
      glm_vec3_normalize(run);
      glm_vec3_cross(run, drag.normal, drag.arm);
      glm_vec3_copy(drag.pivot, near);
      glm_vec3_muladds(run, drag.unit, near);
      if (gizmo_world_pixel(drag.pivot, a) && gizmo_world_pixel(near, b)) {
        glm_vec2_sub(b, a, drag.along);
        glm_vec2_scale(drag.along, 1.0f / fmaxf(glm_vec2_norm2(drag.along), 1.0f), drag.along);
      }
    }
    glm_vec3_normalize(drag.arm);
  }
  gizmo.dragging = part;
  gizmo.hovered = GIZMO_PART_NONE;
  editor_hovered_bone = NULL;
  obs_cue_play(OBS_CUE_TOUCH, obs_cue_note(5), 1.0f, NULL);
  return true;
}

static void tooth(int now) {
  if (drag.stepped && now != drag.tooth)
    obs_cue_play(OBS_CUE_STEP, obs_cue_note(8 + (now % 5 + 5) % 5), 1.0f, NULL);
  drag.tooth = now;
}

/* The whole move from where it began, for where the pointer is now. */
static void pull(mat4 T) {
  const GizmoPart part = gizmo.dragging;
  const bool stepping = steps();
  glm_mat4_identity(T);
  if (gizmo.mode == GIZMO_MODE_TRANSLATE) {
    vec3 to;
    float along = drag.start;
    if (part <= GIZMO_PART_Z) {
      if (!on_axis(part, drag.x, drag.y, &along))
        along = drag.start + (drag.y - drag.from_y) * drag.unit / GIZMO_SCREEN_SIZE;
      along = obs_handle_step(along - drag.start, stepping ? GIZMO_STEP : 0.0f);
      glm_vec3_scale(drag.axes[part], along, drag.delta);
      tooth((int)lroundf(along / GIZMO_STEP));
    } else if (on_plane(drag.normal, drag.x, drag.y, to)) {
      glm_vec3_sub(to, drag.grip, to);
      int sum = 0;
      vec3 move = {0.0f, 0.0f, 0.0f};
      for (int a = 0; a < 3; ++a) {
        const float raw = glm_vec3_dot(to, drag.axes[a]), by = obs_handle_step(raw, stepping ? GIZMO_STEP : 0.0f);
        glm_vec3_muladds(drag.axes[a], by, move);
        sum += (int)lroundf(by / GIZMO_STEP);
      }
      glm_vec3_copy(move, drag.delta);
      tooth(sum);
    }
    glm_translate_make(T, drag.delta);
  } else if (gizmo.mode == GIZMO_MODE_ROTATE) {
    if (part == GIZMO_PART_SPHERE) {
      const float dx = (drag.x - drag.last_x) / GIZMO_SCREEN_SIZE, dy = (drag.y - drag.last_y) / GIZMO_SCREEN_SIZE;
      const float far = hypotf(dx, dy);
      if (far > 1e-6f) {
        vec3 right, up, axis;
        glm_vec3_crossn(camera.front, camera.up, right);
        glm_vec3_crossn(right, camera.front, up);
        glm_vec3_scale(up, dx, axis);
        glm_vec3_muladds(right, -dy, axis);
        versor turn;
        glm_quatv(turn, far, axis);
        glm_quat_mul(turn, drag.ball, drag.ball);
        glm_quat_normalize(drag.ball);
      }
      drag.angle = glm_quat_angle(drag.ball);
      if (drag.angle > GLM_PIf)
        drag.angle = 2.0f * GLM_PIf - drag.angle;
      vec3 axis = {0.0f, 1.0f, 0.0f};
      if (drag.angle > 1e-4f)
        glm_quat_axis(drag.ball, axis);
      obs_handle_turn(drag.pivot, axis, glm_quat_angle(drag.ball), T);
      return;
    }
    vec3 at;
    if (drag.side_on) {
      drag.start = (drag.x - drag.from_x) * drag.along[0] + (drag.y - drag.from_y) * drag.along[1];
    } else if (on_plane(drag.normal, drag.x, drag.y, at)) {
      glm_vec3_sub(at, drag.pivot, at);
      drag.start = obs_handle_unwind(obs_handle_angle(drag.arm, at, drag.normal), drag.start);
    }
    drag.angle = obs_handle_step(drag.start, stepping ? GIZMO_STEP_TURN : 0.0f);
    tooth((int)lroundf(drag.angle / GIZMO_STEP_TURN));
    obs_handle_turn(drag.pivot, drag.normal, drag.angle, T);
  } else {
    float by = 1.0f, along;
    if (part <= GIZMO_PART_Z && on_axis(part, drag.x, drag.y, &along))
      by = 1.0f + (along - drag.start) / drag.unit;
    else if (part > GIZMO_PART_Z)
      by = expf(across_screen() / (1.6f * GIZMO_SCREEN_SIZE));
    by = fmaxf(obs_handle_step(by, stepping ? GIZMO_STEP_SIZE : 0.0f), stepping ? GIZMO_STEP_SIZE : 0.01f);
    glm_vec3_one(drag.by);
    for (int a = 0; a < 3; ++a)
      if (part == (GizmoPart)a || part == GIZMO_PART_XYZ ||
          (part >= GIZMO_PART_XY && part <= GIZMO_PART_YZ && (PAIR[part - GIZMO_PART_XY][0] == a || PAIR[part - GIZMO_PART_XY][1] == a)))
        drag.by[a] = by;
    tooth((int)lroundf(by / GIZMO_STEP_SIZE));
    obs_handle_stretch(drag.pivot, drag.axes, drag.by, T);
  }
}

/* With Ctrl it stands on whatever is below it, and glides there. */
static void seat(mat4 T, float dt) {
  const bool upward = gizmo.dragging <= GIZMO_PART_Z && fabsf(drag.axes[gizmo.dragging][1]) > 0.7f;
  float drop = 0.0f;
  const bool sits = (ctrl() || gizmo.ground) && gizmo.mode != GIZMO_MODE_ROTATE && !(gizmo.mode == GIZMO_MODE_TRANSLATE && upward) && editor_moved_ground(T, &drop);
  if (sits && !drag.sits)
    obs_cue_play(OBS_CUE_SEAT, obs_cue_note(2), 1.0f, NULL);
  drag.sits = sits;
  drag.drop += ((sits ? drop : 0.0f) - drag.drop) * (dt > 0.0f ? 1.0f - expf(-dt * 26.0f) : 0.0f);
  if (fabsf((sits ? drop : 0.0f) - drag.drop) < 5e-4f || dt < 0.0f)
    drag.drop = sits ? drop : 0.0f;
  mat4 down;
  glm_translate_make(down, (vec3){0.0f, -drag.drop, 0.0f});
  glm_mat4_mul(down, T, T);
  if (gizmo.mode == GIZMO_MODE_TRANSLATE)
    drag.delta[1] -= drag.drop;
  if (!sits)
    return;
  vec3 box[2], now[2];
  editor_moved_box(box[0], box[1]);
  glm_aabb_transform(box, T, now);
  glm_vec3_center(now[0], now[1], s_seat_at);
  s_seat_at[1] = now[0][1];
  s_seat_wide[0] = 0.5f * (now[1][0] - now[0][0]);
  s_seat_wide[1] = 0.5f * (now[1][2] - now[0][2]);
}

/* dt < 0 ends it: nothing glides any more. */
static void apply(float dt) {
  mat4 T;
  pull(T);
  seat(T, dt);
  editor_moved_apply(T);
  drag.stepped = steps();
  drag.last_x = drag.x;
  drag.last_y = drag.y;
  drag.at = glfwGetTime();
  drag.late = false;
}

static void end(void) {
  static const char *const DONE[GIZMO_MODE_COUNT] = {"a move", "a turn", "a stretch"};
  apply(-1.0f);
  editor_moved_keep(DONE[gizmo.mode]);
  gizmo.dragging = GIZMO_PART_NONE;
  obs_cue_play(OBS_CUE_TOUCH, obs_cue_note(3), 1.0f, NULL);
}

void gizmo_cancel(void) {
  if (gizmo.dragging == GIZMO_PART_NONE)
    return;
  editor_moved_cancel();
  gizmo.dragging = GIZMO_PART_NONE;
  obs_cue_play(OBS_CUE_OFF, obs_cue_note(2), 0.5f, NULL);
}

bool gizmo_key(int key, int action) {
  if (gizmo.dragging == GIZMO_PART_NONE || key != GLFW_KEY_ESCAPE)
    return false;
  if (action == GLFW_PRESS)
    gizmo_cancel();
  return true;
}

bool gizmo_is_dragging_mesh(int mesh_index) { return gizmo.dragging != GIZMO_PART_NONE && editor_moved_has_mesh(mesh_index); }

void gizmo_init(void) {
  gizmo = (GizmoState){.mode = GIZMO_MODE_TRANSLATE, .hovered = GIZMO_PART_NONE, .dragging = GIZMO_PART_NONE, .ground = gizmo.ground, .own_axes = gizmo.own_axes, .plain = gizmo.plain};
}

/// Drawing

/* The theme's, but strong enough to be read at once over anything. */
static Color axis_color(int a) {
  static const Color STRONG[3] = {{1.0f, 0.22f, 0.27f, 1.0f}, {0.45f, 0.86f, 0.16f, 1.0f}, {0.16f, 0.50f, 1.0f, 1.0f}};
  return ed_mix(a == 0 ? CT.x_bright : a == 1 ? CT.y_bright : CT.z_bright, STRONG[a], 0.68f);
}
static const Color LIGHT = {1.0f, 1.0f, 1.0f, 1.0f}, SHADE = {0.0f, 0.0f, 0.0f, 0.34f};

/* How strong a part is now: under the pointer, or while another is held. */
static float strength(int part) { return gizmo.dragging == GIZMO_PART_NONE ? 1.0f : gizmo.dragging == (GizmoPart)part ? 1.0f : 1.0f - s_busy; }
static Color lit(Color c, int part) { return ed_alpha(ed_mix(c, LIGHT, 0.32f * s_glow[part]), c.a); }

static void stroke(const vec2 a, const vec2 b, float wide, Color from, Color to) {
  const vec2 p[2] = {{a[0], a[1]}, {b[0], b[1]}};
  stroke2D(p, 2, wide, (Color[]){from, to});
}
static void disc(const vec2 at, float r, Color c) {
  exQuad2D((vec2){at[0] - r, at[1] - r}, (vec2){2.0f * r, 2.0f * r}, (vec4){r, r, r, r}, 0.0f, c, c);
}
static void hoop(const vec2 at, float r, float wide, Color c) {
  exQuad2D((vec2){at[0] - r, at[1] - r}, (vec2){2.0f * r, 2.0f * r}, (vec4){r, r, r, r}, wide, c, ed_alpha(c, 0.0f));
}

/* Light falls on it from above the left shoulder. */
static Color shaded(Color c, vec3 normal) {
  vec3 right, light;
  glm_vec3_crossn(camera.front, camera.up, right);
  for (int k = 0; k < 3; ++k)
    light[k] = 0.62f * camera.up[k] - 0.42f * right[k] - 0.66f * camera.front[k];
  const float l = 0.66f + 0.40f * fmaxf(glm_vec3_dot(normal, light), 0.0f);
  return (Color){fminf(c.r * l, 1.0f), fminf(c.g * l, 1.0f), fminf(c.b * l, 1.0f), c.a};
}

static void arrow_head(int a, Color c) {
  enum { SIDES = 20 };
  vec2 tip, rim[SIDES + 1];
  vec3 normal[SIDES + 1];
  const int u = (a + 1) % 3, v = (a + 2) % 3;
  const float wide = CONE_WIDE * (1.0f + 0.22f * s_glow[a]);
  if (!spot(a, 1.0f, a, 0.0f, tip))
    return;
  for (int i = 0; i <= SIDES; ++i) {
    const float t = 2.0f * GLM_PIf * (float)i / SIDES;
    vec3 p;
    for (int k = 0; k < 3; ++k) {
      const float out = cosf(t) * g.axes[u][k] + sinf(t) * g.axes[v][k];
      p[k] = g.at[k] + g.unit * (ARM_TO * g.axes[a][k] + wide * out);
      normal[i][k] = 0.95f * out + 0.31f * g.axes[a][k];
    }
    if (!gizmo_world_pixel(p, rim[i]))
      return;
  }
  for (int i = 0; i < SIDES; ++i)
    if (glm_vec3_dot(normal[i], g.eye) + glm_vec3_dot(normal[i + 1], g.eye) > 0.0f) {
      const vec2 face[3] = {{tip[0], tip[1]}, {rim[i][0], rim[i][1]}, {rim[i + 1][0], rim[i + 1][1]}};
      fill2D(face, 3, shaded(c, normal[i]));
    }
  if (glm_vec3_dot(g.axes[a], g.eye) < 0.0f) { /* its foot */
    vec3 back;
    glm_vec3_negate_to(g.axes[a], back);
    fill2D((const vec2 *)rim, SIDES, shaded(ed_mix(c, SHADE, 0.12f), back));
  }
  /* Its outline, so that nothing is jagged. */
  for (int i = 0; i < SIDES; ++i) {
    const bool here = glm_vec3_dot(normal[i], g.eye) > 0.0f, there = glm_vec3_dot(normal[(i + 1) % SIDES], g.eye) > 0.0f;
    const Color rim_color = shaded(c, normal[i]);
    if (here != there)
      stroke(tip, rim[here ? i : i + 1], 1.2f, rim_color, rim_color);
    if (here)
      stroke(rim[i], rim[i + 1], 1.2f, rim_color, rim_color);
  }
}

/* `along` arms out on axis `a`; -1 is the middle one. */
static void cube_at(int a, float along, float half, Color c) {
  vec2 corner[8];
  for (int i = 0; i < 8; ++i) {
    vec3 p;
    for (int k = 0; k < 3; ++k)
      p[k] = g.at[k] + g.unit * ((a >= 0 ? along * g.axes[a][k] : 0.0f) + half * ((i & 1 ? 1.0f : -1.0f) * g.axes[0][k] + (i & 2 ? 1.0f : -1.0f) * g.axes[1][k] +
                                                                              (i & 4 ? 1.0f : -1.0f) * g.axes[2][k]));
    if (!gizmo_world_pixel(p, corner[i]))
      return;
  }
  for (int f = 0; f < 3; ++f) {
    const float s = glm_vec3_dot(g.axes[f], g.eye) >= 0.0f ? 1.0f : -1.0f;
    vec3 normal;
    glm_vec3_scale(g.axes[f], s, normal);
    const int base = s > 0.0f ? 1 << f : 0, u = 1 << (f + 1) % 3, v = 1 << (f + 2) % 3;
    const int at[4] = {base, base | u, base | u | v, base | v};
    vec2 face[5];
    Color edge[5];
    const Color tone = shaded(c, normal);
    for (int i = 0; i < 5; ++i) {
      glm_vec2_copy(corner[at[i & 3]], face[i]);
      edge[i] = tone;
    }
    fill2D((const vec2 *)face, 4, tone);
    stroke2D((const vec2 *)face, 5, 1.2f, edge);
  }
}

static void arms(void) {
  int order[3] = {0, 1, 2}; /* what is behind is drawn first */
  for (int i = 0; i < 2; ++i)
    for (int k = 0; k < 2 - i; ++k)
      if (glm_vec3_dot(g.axes[order[k]], g.eye) > glm_vec3_dot(g.axes[order[k + 1]], g.eye)) {
        const int swap = order[k];
        order[k] = order[k + 1];
        order[k + 1] = swap;
      }
  for (int i = 0; i < 3; ++i) {
    const int a = order[i];
    const float seen = arm_seen(a) * strength(a), reach = gizmo.mode == GIZMO_MODE_SCALE ? drag.by[a] : 1.0f;
    vec2 from, to;
    if (seen < 0.01f || !spot(a, ARM_FROM, a, 0.0f, from) || !spot(a, ARM_TO * (gizmo.dragging == GIZMO_PART_NONE ? 1.0f : reach), a, 0.0f, to))
      continue;
    const Color c = ed_alpha(lit(axis_color(a), a), seen);
    const float wide = 3.0f + 1.4f * s_glow[a];
    if (!gizmo.plain)
      stroke(from, to, wide + 3.0f, ed_alpha(SHADE, SHADE.a * seen), ed_alpha(SHADE, SHADE.a * seen));
    stroke(from, to, wide, c, c);
    if (gizmo.mode == GIZMO_MODE_SCALE)
      cube_at(a, ARM_TO * (gizmo.dragging == GIZMO_PART_NONE ? 1.0f : reach), CUBE_HALF * (1.0f + 0.25f * s_glow[a]), c);
    else
      arrow_head(a, c);
  }
}

static void squares(void) {
  for (int i = 0; i < 3; ++i) {
    const int part = GIZMO_PART_XY + i;
    const float seen = plane_seen(i) * strength(part);
    vec2 corner[5];
    if (seen < 0.01f || !square(i, corner))
      continue;
    glm_vec2_copy(corner[0], corner[4]);
    const Color c = lit(axis_color(2 - i), part); /* of the axis it does not move along */
    Color edge[5];
    for (int k = 0; k < 5; ++k)
      edge[k] = ed_alpha(c, (0.75f + 0.25f * s_glow[part]) * seen);
    fill2D((const vec2 *)corner, 4, ed_alpha(c, (0.24f + 0.34f * s_glow[part]) * seen));
    stroke2D((const vec2 *)corner, 5, 1.6f + 0.8f * s_glow[part], edge);
  }
}

static void ring(int a) {
  const int part = GIZMO_PART_RX + a;
  const float seen = strength(part);
  if (seen < 0.01f)
    return;
  vec2 p[RING_POINTS + 1];
  Color c[RING_POINTS + 1], dark[RING_POINTS + 1];
  const Color base = lit(axis_color(a), part);
  const bool whole = gizmo.dragging == (GizmoPart)part;
  for (int i = 0; i <= RING_POINTS; ++i) {
    bool ok;
    const float facing = ring_point(a, i, p[i], &ok);
    if (!ok)
      return;
    const float front = whole ? 1.0f : glm_smoothstep(-0.14f, 0.10f, facing);
    c[i] = ed_alpha(base, seen * (gizmo.plain ? front : 0.10f + 0.90f * front));
    dark[i] = ed_alpha(SHADE, SHADE.a * seen * front);
  }
  const float wide = 3.0f + 1.6f * s_glow[part];
  if (!gizmo.plain)
    stroke2D((const vec2 *)p, RING_POINTS + 1, wide + 3.0f, dark);
  stroke2D((const vec2 *)p, RING_POINTS + 1, wide, c);
}

static void rings(void) {
  const float r = GIZMO_SCREEN_SIZE, ball = strength(GIZMO_PART_SPHERE);
  if (!gizmo.plain && ball > 0.01f) {
    disc(g.middle, r, (Color){1.0f, 1.0f, 1.0f, (0.035f + 0.075f * s_glow[GIZMO_PART_SPHERE]) * ball});
    hoop(g.middle, r, 1.2f, (Color){1.0f, 1.0f, 1.0f, (0.16f + 0.24f * s_glow[GIZMO_PART_SPHERE]) * ball});
  }
  const float outer = strength(GIZMO_PART_RV), glow = s_glow[GIZMO_PART_RV];
  if (outer > 0.01f) {
    if (!gizmo.plain)
      hoop(g.middle, RING_VIEW * r + 1.5f, 5.0f + glow, ed_alpha(SHADE, 0.24f * outer));
    hoop(g.middle, RING_VIEW * r, 2.0f + 1.5f * glow, (Color){0.94f, 0.95f, 0.98f, (0.62f + 0.38f * glow) * outer});
  }
  for (int a = 0; a < 3; ++a)
    ring(a);
}

static void middle(void) {
  const float seen = strength(GIZMO_PART_XYZ), glow = s_glow[GIZMO_PART_XYZ];
  if (seen < 0.01f)
    return;
  if (gizmo.mode == GIZMO_MODE_SCALE) {
    cube_at(-1, 0.0f, 0.072f * (1.0f + 0.22f * glow), (Color){0.90f, 0.91f, 0.94f, seen});
    return;
  }
  if (!gizmo.plain)
    disc(g.middle, 8.5f + 2.0f * glow, ed_alpha(SHADE, 0.30f * seen));
  hoop(g.middle, 7.0f + 2.0f * glow, 2.0f + glow, (Color){0.96f, 0.97f, 1.0f, seen});
  disc(g.middle, 2.0f + 1.5f * glow, (Color){1.0f, 1.0f, 1.0f, seen});
}

/// While something is held

/* The way it goes, as far as one can see, with a dot at every step. */
static void rail(int a) {
  const Color c = axis_color(a);
  for (int way = -1; way <= 1; way += 2) {
    vec2 last;
    glm_vec2_copy(g.middle, last);
    float before = 0.62f;
    for (int i = 1; i <= 24; ++i) {
      const float t = (float)i / 24.0f, now = 0.62f * (1.0f - t) * (1.0f - t);
      vec3 p;
      vec2 at;
      glm_vec3_copy(g.at, p);
      glm_vec3_muladds(drag.axes[a], (float)way * 90.0f * g.unit * t * t * t, p);
      if (!gizmo_world_pixel(p, at))
        break;
      stroke(last, at, 1.4f, ed_alpha(c, before * s_busy), ed_alpha(c, now * s_busy));
      glm_vec2_copy(at, last);
      before = now;
    }
  }
  if (!steps() || gizmo.mode != GIZMO_MODE_TRANSLATE || GIZMO_STEP * GIZMO_SCREEN_SIZE / g.unit < 5.0f)
    return;
  for (int i = -16; i <= 16; ++i) {
    vec3 p;
    vec2 at;
    glm_vec3_copy(g.at, p);
    glm_vec3_muladds(drag.axes[a], (float)i * GIZMO_STEP, p);
    const bool metre = (drag.tooth + i) % 4 == 0;
    if (i && gizmo_world_pixel(p, at))
      disc(at, metre ? 3.0f : 1.8f, ed_alpha(ed_mix(c, LIGHT, 0.4f), (1.0f - fabsf((float)i) / 17.0f) * s_busy));
  }
}

static void trail(void) {
  vec2 from;
  if (!gizmo_world_pixel(drag.pivot, from) || glm_vec2_distance(from, g.middle) < 12.0f)
    return;
  const Color c = {1.0f, 1.0f, 1.0f, 0.55f * s_busy};
  hoop(from, 4.5f, 1.6f, c);
  vec2 way;
  glm_vec2_sub(g.middle, from, way);
  const float far = glm_vec2_norm(way);
  glm_vec2_scale(way, 1.0f / far, way);
  for (float t = 9.0f; t < far - 12.0f && t < 4000.0f; t += 9.0f)
    stroke((vec2){from[0] + way[0] * t, from[1] + way[1] * t}, (vec2){from[0] + way[0] * (t + 3.5f), from[1] + way[1] * (t + 3.5f)}, 1.4f, c, c);
}

static void slice(void) {
  const int part = gizmo.dragging;
  const Color c = part == GIZMO_PART_RV ? LIGHT : axis_color(part - GIZMO_PART_RX);
  const float r = part == GIZMO_PART_RV ? RING_VIEW : 1.0f, shown = glm_clamp(drag.angle, -2.0f * GLM_PIf, 2.0f * GLM_PIf);
  vec3 across;
  glm_vec3_cross(drag.normal, drag.arm, across);
  enum { MOST = 72 };
  const int n = 2 + (int)(fabsf(shown) / (2.0f * GLM_PIf) * (MOST - 4));
  vec2 last, first, at;
  glm_vec2_copy(g.middle, last);
  glm_vec2_copy(g.middle, first);
  for (int i = 0; i <= n; ++i) {
    const float t = shown * (float)i / (float)n;
    vec3 p;
    for (int k = 0; k < 3; ++k)
      p[k] = g.at[k] + r * g.unit * (cosf(t) * drag.arm[k] + sinf(t) * across[k]);
    if (!gizmo_world_pixel(p, at))
      return;
    if (i) {
      const vec2 face[3] = {{g.middle[0], g.middle[1]}, {last[0], last[1]}, {at[0], at[1]}};
      fill2D(face, 3, ed_alpha(c, 0.20f * s_busy));
    } else {
      glm_vec2_copy(at, first);
    }
    glm_vec2_copy(at, last);
  }
  stroke(g.middle, first, 1.6f, ed_alpha(c, 0.55f * s_busy), ed_alpha(c, 0.55f * s_busy));
  stroke(g.middle, last, 2.4f, ed_alpha(LIGHT, s_busy), ed_alpha(LIGHT, s_busy));
  if (!steps())
    return;
  for (int i = 0; i < 24; ++i) {
    const float t = (float)i * GIZMO_STEP_TURN;
    vec2 in, out;
    vec3 p, q;
    for (int k = 0; k < 3; ++k) {
      const float arm = cosf(t) * drag.arm[k] + sinf(t) * across[k];
      p[k] = g.at[k] + (r + 0.04f) * g.unit * arm;
      q[k] = g.at[k] + (r + (i % 6 ? 0.08f : 0.13f)) * g.unit * arm;
    }
    if (gizmo_world_pixel(p, in) && gizmo_world_pixel(q, out))
      stroke(in, out, 1.6f, ed_alpha(c, 0.8f * s_busy), ed_alpha(c, 0.8f * s_busy));
  }
}

static float squared(float x) { return copysignf(powf(fabsf(x), 0.42f), x); }
/* A line on the ground around where it stands, square with round corners. */
static void footprint(void) {
  if (s_seat < 0.01f)
    return;
  enum { SIDES = 64 };
  vec2 p[SIDES + 1];
  Color c[SIDES + 1];
  const float wide = 0.05f * hypotf(s_seat_wide[0], s_seat_wide[1]) + 0.3f * (1.0f - s_seat) * s_seat_wide[0] + 0.03f;
  for (int i = 0; i <= SIDES; ++i) {
    const float t = 2.0f * GLM_PIf * (float)i / SIDES;
    if (!gizmo_world_pixel((vec3){s_seat_at[0] + (s_seat_wide[0] + wide) * squared(cosf(t)), s_seat_at[1] + 0.01f, s_seat_at[2] + (s_seat_wide[1] + wide) * squared(sinf(t))}, p[i]))
      return;
    c[i] = ed_alpha(CT.accent, 0.9f * s_seat);
  }
  stroke2D((const vec2 *)p, SIDES + 1, 2.0f, c);
}

static void told(void) {
  char line[96];
  int n = 0;
  const GizmoPart part = gizmo.dragging;
  if (gizmo.mode == GIZMO_MODE_TRANSLATE) {
    for (int a = 0; a < 3 && n < (int)sizeof(line); ++a) {
      const float by = glm_vec3_dot(drag.delta, drag.axes[a]);
      const bool named = part == (GizmoPart)a || part == GIZMO_PART_XYZ ||
                         (part >= GIZMO_PART_XY && part <= GIZMO_PART_YZ && (PAIR[part - GIZMO_PART_XY][0] == a || PAIR[part - GIZMO_PART_XY][1] == a));
      if (named)
        n += snprintf(line + n, sizeof(line) - (size_t)n, "%s%c %+.2f", n ? "   " : "", "XYZ"[a], fabsf(by) < 0.005f ? 0.0f : by);
    }
    if (n < (int)sizeof(line))
      n += snprintf(line + n, sizeof(line) - (size_t)n, " m");
  } else if (gizmo.mode == GIZMO_MODE_ROTATE) {
    n = snprintf(line, sizeof(line), "%.1f°", glm_deg(drag.angle));
  } else {
    n = snprintf(line, sizeof(line), "× %.2f", part <= GIZMO_PART_Z ? drag.by[part] : part == GIZMO_PART_XYZ ? drag.by[0] : drag.by[PAIR[part - GIZMO_PART_XY][0]]);
  }
  if (editor_moved_count() > 1 && n < (int)sizeof(line))
    n += snprintf(line + n, sizeof(line) - (size_t)n, "   %d things", editor_moved_count());
  if (drag.sits && n < (int)sizeof(line))
    (void)snprintf(line + n, sizeof(line) - (size_t)n, "   on the ground");
  const float w = measure_text_width(editor.font, line, 1.0f) + 20.0f, h = 24.0f;
  /* It follows the hand a little late, so that it does not jitter. */
  const float x = glm_clamp(s_eyes[0] + 20.0f, 6.0f, (float)context.drawExtent.width - w - 6.0f), y = glm_clamp(s_eyes[1] - h - 16.0f, 6.0f, (float)context.drawExtent.height - h - 6.0f);
  ed_frame(x, y, w, h, 7.0f, ed_alpha(drag.sits ? CT.accent : CT.border, 0.9f * s_busy), ed_alpha(CT.bg_deep, 0.92f * s_busy));
  text(editor.font, line, x + 10.0f, ed_baseline(y, h), ed_alpha(CT.text, s_busy));
}

/// Frame

static bool pointer_pixel(double x, double y, bool outside, ObsViewportPixel *pixel) {
  int w = (int)context.drawExtent.width, h = (int)context.drawExtent.height;
  if (context.window)
    glfwGetWindowSize(context.window, &w, &h);
  return obs_viewport_cursor_pixel(x, y, w, h, context.drawExtent.width, context.drawExtent.height, outside, pixel);
}

static void ease(float dt) {
  const float fast = 1.0f - expf(-dt * 20.0f);
  for (int i = 0; i < GIZMO_PART_COUNT; ++i) {
    const bool on = gizmo.hovered == (GizmoPart)i || gizmo.dragging == (GizmoPart)i;
    s_glow[i] += ((on ? 1.0f : 0.0f) - s_glow[i]) * fast;
  }
  const bool busy = gizmo.dragging != GIZMO_PART_NONE;
  s_busy += ((busy ? 1.0f : 0.0f) - s_busy) * fast;
  s_seat += ((busy && drag.sits ? 1.0f : 0.0f) - s_seat) * (1.0f - expf(-dt * 12.0f));
  const float x = (float)ed_ui_mx, y = (float)ed_ui_my, follow = s_busy < 0.05f ? 1.0f : 1.0f - expf(-dt * 32.0f);
  s_eyes[0] += (x - s_eyes[0]) * follow;
  s_eyes[1] += (y - s_eyes[1]) * follow;
}

void gizmo_render(int mesh_index) {
  static double last;
  const double now = glfwGetTime();
  const float dt = (float)glm_clamp((float)(now - last), 0.0f, 0.05f);
  last = now;
  if (gizmo.dragging != GIZMO_PART_NONE) {
    if (!gizmo_should_render())
      gizmo_cancel();
    else
      apply(dt); /* Ctrl may have come or gone, and it may still be gliding */
  }
  if (gizmo_should_render())
    selection_marks_draw(mesh_index);
  /* The camera moves without the pointer too. */
  if (gizmo.dragging == GIZMO_PART_NONE && context.window) {
    double x, y;
    ObsViewportPixel pixel;
    glfwGetCursorPos(context.window, &x, &y);
    if (camera.active || model_drop_carried() || editor_wants_mouse() || !pointer_pixel(x, y, false, &pixel))
      hover_nothing();
    else
      hover((float)pixel.x, (float)context.drawExtent.height - (float)pixel.y);
  }
  view_boxes_step();
  model_drop_render();
  ease(dt);
  if (!place())
    return;
  if (gizmo.dragging == GIZMO_PART_NONE)
    glm_vec3_one(drag.by);
  float x, y, w, h;
  const bool pane = obs_editor_frame_selected_viewport(&x, &y, &w, &h);
  if (pane)
    ed_clip_push(x, y, w, h);
  const GizmoPart part = gizmo.dragging;
  if (part != GIZMO_PART_NONE && !gizmo.plain) {
    footprint();
    if (gizmo.mode == GIZMO_MODE_ROTATE) {
      if (part != GIZMO_PART_SPHERE)
        slice();
    } else {
      for (int a = 0; a < 3; ++a)
        if (part == (GizmoPart)a || (part >= GIZMO_PART_XY && part <= GIZMO_PART_YZ && (PAIR[part - GIZMO_PART_XY][0] == a || PAIR[part - GIZMO_PART_XY][1] == a)))
          rail(a);
      if (gizmo.mode == GIZMO_MODE_TRANSLATE)
        trail();
    }
  }
  if (gizmo.mode == GIZMO_MODE_ROTATE) {
    rings();
  } else {
    squares();
    arms();
    middle();
  }
  if (part != GIZMO_PART_NONE)
    told();
  if (pane)
    ed_clip_pop();
}

/// Pointer

extern void editor_mouse_move(double xpos, double ypos);
extern void inspector_select_bone(void *bone);

void gizmo_mouse_move(double xpos, double ypos) {
  if (obs_sdf_viewport_dragging()) {
    vec3 ro, rd;
    if (gizmo_cursor_ray(xpos, ypos, true, ro, rd))
      (void)obs_sdf_viewport_motion((double[]){ro[0], ro[1], ro[2]}, (double[]){rd[0], rd[1], rd[2]});
    return;
  }
  ObsViewportPixel pixel;
  if (!pointer_pixel(xpos, ypos, gizmo.dragging != GIZMO_PART_NONE, &pixel))
    return;
  editor_mouse_move(pixel.x, pixel.y);
  const float x = (float)pixel.x, y = (float)context.drawExtent.height - (float)pixel.y;
  if (gizmo.dragging != GIZMO_PART_NONE) {
    /* Shift is for the last millimetre. */
    const float slow = held(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT) ? 0.12f : 1.0f;
    drag.x += (x - drag.hand_x) * slow;
    drag.y += (y - drag.hand_y) * slow;
    drag.hand_x = x;
    drag.hand_y = y;
    /* A mouse says so more often than there are pictures. */
    if (glfwGetTime() - drag.at > 0.004)
      apply(0.0f);
    return;
  }
  hover(x, y);
  if (gizmo.hovered == GIZMO_PART_NONE)
    selection_marks_hover(editor.inspector.selected_mesh_index, x, y);
  else
    editor_hovered_bone = NULL;
}

/* A field that is edited where it stands takes the press before anything. */
static bool press_field(double x, double y) {
  vec3 ro, rd;
  if (!obs_sdf_viewport_enabled() || !gizmo_screen_ray(x, y, ro, rd))
    return false;
  const double origin[3] = {ro[0], ro[1], ro[2]}, way[3] = {rd[0], rd[1], rd[2]}, normal[3] = {camera.front[0], camera.front[1], camera.front[2]};
  if (!obs_sdf_viewport_press(origin, way, normal, camera.far_plane > 0 ? camera.far_plane : 10000.0))
    return false;
  uint32_t index = 0;
  if (obs_sculpt_index_any(obs_sdf_viewport_drag_ticket(), &index)) {
    g_selected_sdf_index = (int)index;
    editor.inspector.selected_mesh_index = -1;
    gizmo.active = true;
    gizmo.hovered = GIZMO_PART_NONE;
  }
  return true;
}

void gizmo_mouse_button(int button, int action, int mods, double xpos, double ypos) {
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE && obs_sdf_viewport_dragging()) {
    (void)obs_sdf_viewport_release();
    if (obs_sdf_viewport_error() != OBS_SDF_EDIT_OK)
      message(MSG_ERROR, "SDF drag commit refused; Escape to cancel");
    return;
  }
  if (editor_mesh_edit_mode_active() || button != GLFW_MOUSE_BUTTON_LEFT)
    return;
  ObsViewportPixel pixel = {0};
  const bool inside = pointer_pixel(xpos, ypos, action == GLFW_RELEASE, &pixel);
  if (!inside && action == GLFW_PRESS)
    return;
  const float x = (float)pixel.x, top = (float)pixel.y, y = (float)context.drawExtent.height - top;
  if (action == GLFW_RELEASE && editor_selection_box_active()) {
    if (inside)
      editor_selection_box_end(x, y);
    return;
  }
  int next = (int)gizmo.dragging;
  if (!obs_monad_live_editor_gizmo_pointer_transition((int)gizmo.dragging, (int)gizmo.hovered, action == GLFW_PRESS, action == GLFW_RELEASE,
                                                      gizmo_should_render(), &next)) {
    if (!obs_editor_booting())
      fprintf(stderr, "Monad gizmo pointer transition policy failed\n");
    next = action == GLFW_RELEASE ? GIZMO_PART_NONE : (int)gizmo.dragging;
  }
  if (action == GLFW_RELEASE) {
    if (gizmo.dragging != GIZMO_PART_NONE && next == GIZMO_PART_NONE)
      end();
    return;
  }
  if (action != GLFW_PRESS || editor_wants_mouse() || (gizmo.dragging == GIZMO_PART_NONE && press_field(xpos, ypos)))
    return;
  /* Monad says what comes first: a handle, a bone, or what is in the picture. */
  int first = 0;
  if (!obs_monad_live_editor_gizmo_press_action(next, editor_hovered_bone != NULL, &first)) {
    if (!obs_editor_booting()) {
      fprintf(stderr, "Monad gizmo press precedence policy failed\n");
      return;
    }
    first = 3; /* there is already something to click */
  }
  const bool additive = (mods & GLFW_MOD_SHIFT) != 0;
  if (additive)
    first = 3; /* it adds what is there, handles in front of it or not */
  if (first == 1 && begin((GizmoPart)next, x, y))
    return;
  if (first == 2) {
    inspector_select_bone(editor_hovered_bone);
  } else if (first == 3) {
    if (view_boxes_press())
      return;
    const int picked = additive ? gizmo_pick_mesh_additive(x, top) : gizmo_pick_mesh(x, top);
    if (picked < 0 && !additive && !obs_sdf_viewport_enabled())
      editor_selection_box_begin(x, y);
  }
}
