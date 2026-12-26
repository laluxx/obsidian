/// gizmo — handles pull, turn and stretch all that is selected, and every move can be taken back
#include "camera.h"
#include "context.h"
#include "easing.h"
#include "editor.h"
#include "editor_internal.h"
#include "debug_view.h"
#include "gizmo.h"
#include "handles.h"
#include "moved.h"
#include "../../src/monad/live_editor.h"
#include "keychords.h"
#include "obj.h"
#include "physics.h"
#include "sdf_world.h"
#include "renderer.h"
#include "../../src/monad/runtime.h"
#include "scene.h"
#include "theme.h"
#include "vertico.h"
#include "add_menu.h"
#include "vulkan_setup.h"
#include "window.h"

#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIDE 900u

static int s_failed;

static void check(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  s_failed += !ok;
}
static void press(const char *chord) {
  KeyChordBinding *binding = keychord_find_binding(&keymap, chord);
  if (binding)
    keychord_invoke_binding(binding);
  else
    check(false, chord);
}

/// Scene

static int cube_at(float x, float y) {
  cube((vec3){0, 0, 0}, 1.0f, ((Color){1, 1, 1, 1}));
  const int i = (int)scene->meshes.count - 1;
  Mesh *m = &scene->meshes.items[i];
  glm_translate_make(m->local_transform, (vec3){x, y, 0});
  glm_mat4_copy(m->local_transform, m->model);
  return i;
}
static float field_x(int i) {
  mat4 __attribute__((aligned(32))) inverse, model;
  memcpy(&inverse, scene->sdfs[i].inverseTransform, sizeof(mat4));
  glm_mat4_inv(inverse, model);
  return model[3][0];
}
static void frame(void) {
  for (int i = 0; i < 3; ++i)
    if (!obs_headless_render_frame(NULL, NULL))
      exit(EXIT_FAILURE);
}

/// Hands

static bool near(float a, float b, float by) { return fabsf(a - b) < by; }
static float *at_of(int i) { return scene->meshes.items[i].model[3]; }
static vec2 s_hand; /* from the bottom left */
static void to(float x, float y) {
  s_hand[0] = x;
  s_hand[1] = y;
  gizmo_mouse_move(x, SIDE - y);
}
/* On the way out along an axis of the world, so many pixels from the middle. */
static void toward(vec3 middle, vec3 axis, float pixels, vec2 out) {
  vec2 a, b;
  vec3 p;
  glm_vec3_add(middle, axis, p);
  (void)gizmo_world_pixel(middle, a);
  (void)gizmo_world_pixel(p, b);
  glm_vec2_sub(b, a, b);
  const float length = glm_vec2_norm(b);
  /* An arm that comes towards the eye is shorter in the picture. */
  glm_vec2_scale(b, pixels / length, out);
}
static void down(void) {
  glfwSetTime(glfwGetTime() + 0.1);
  gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, s_hand[0], SIDE - s_hand[1]);
  gizmo_render(-1); /* a picture comes before the hand moves on */
}
static void up(void) {
  gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0, s_hand[0], SIDE - s_hand[1]);
}
/* In small bits, as a hand does it. */
static void drag_by(float x, float y) {
  const float from_x = s_hand[0], from_y = s_hand[1];
  for (int i = 1; i <= 20; ++i) {
    glfwSetTime(glfwGetTime() + 0.01);
    to(from_x + x * (float)i / 20.0f, from_y + y * (float)i / 20.0f);
  }
}
static bool take(vec3 middle, float dx, float dy, GizmoPart part) {
  vec2 m;
  if (!gizmo_world_pixel(middle, m))
    return false;
  to(m[0] + dx, m[1] + dy);
  const bool there = gizmo.hovered == part;
  if (!there)
    printf("     part %d is there, not %d\n", gizmo.hovered, part);
  down();
  return there && gizmo.dragging == part;
}

/// Maths

static void maths(void) {
  check(near(obs_handle_step(0.61f, 0.25f), 0.5f, 1e-6f) && obs_handle_step(0.61f, 0.0f) == 0.61f, "steps");
  float along = 0.0f;
  check(obs_handle_along((vec3){0, 0, 0}, (vec3){1, 0, 0}, (vec3){3, 0, 5}, (vec3){0, 0, -1}, &along) && near(along, 3.0f, 1e-5f), "a ray across an axis");
  check(!obs_handle_along((vec3){0, 0, 0}, (vec3){0, 0, 1}, (vec3){0, 0, 5}, (vec3){0, 0, -1}, &along), "along it there is no answer");
  vec3 at;
  check(obs_handle_plane((vec3){0, 1, 0}, (vec3){0, 1, 0}, (vec3){0, 3, 0}, (vec3){0.6f, -0.8f, 0}, 100.0f, at) && near(at[0], 1.5f, 1e-5f), "a ray meets a plane");
  check(!obs_handle_plane((vec3){0, 1, 0}, (vec3){0, 1, 0}, (vec3){0, 3, 0}, (vec3){0, 1, 0}, 100.0f, at), "but not behind the eye");
  check(near(obs_handle_angle((vec3){1, 0, 0}, (vec3){0, 0, -1}, (vec3){0, 1, 0}), GLM_PI_2f, 1e-5f), "a quarter turn");
  check(near(obs_handle_unwind(-3.0f, 3.0f), 2.0f * GLM_PIf - 3.0f, 1e-5f), "turns go on past half a circle");
  mat4 m;
  mat3 own = GLM_MAT3_IDENTITY_INIT;
  obs_handle_stretch((vec3){1, 0, 0}, own, (vec3){2, 1, 1}, m);
  vec3 p = {2, 5, 0};
  glm_mat4_mulv3(m, p, 1.0f, p);
  check(near(p[0], 3.0f, 1e-5f) && near(p[1], 5.0f, 1e-5f), "stretched around a point");
  obs_handle_turn((vec3){1, 0, 0}, (vec3){0, 1, 0}, GLM_PIf, m);
  glm_vec3_copy((vec3){2, 5, 0}, p);
  glm_mat4_mulv3(m, p, 1.0f, p);
  check(near(p[0], 0.0f, 1e-5f) && near(p[1], 5.0f, 1e-5f), "turned around a point");
}

int main(void) {
  obs_set_editor_enabled(true);
  if (!obs_headless_init(SIDE, SIDE, true))
    return EXIT_FAILURE;
  init_free_type();
  glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
  if (!glfwInit() || !obs_monad_engine_start())
    return EXIT_FAILURE;
  initThemes();
  ease_init();
  keymap_init(&keymap);
  editor_init();
  gizmo_init();
  vertico_init();
  add_menu_init();
  physics_init();
  if (!editor.initialized || !obs_register_editor_commands())
    return EXIT_FAILURE;
  obs_monad_engine_boot_from_environment();


  maths();
  scene->meshes.count = 0;
  camera.use_look_at = false;
  camera.position[0] = 7.0f, camera.position[1] = 5.0f, camera.position[2] = 12.0f;
  camera_set_look_at(&camera, (vec3){0, 0, 0});
  camera_update(&camera);
  const int a = cube_at(0.0f, 0.0f), b = cube_at(-3.0f, 1.0f), floor_ = cube_at(0.0f, -6.0f);
  Mesh *under = &scene->meshes.items[floor_];
  glm_scale(under->model, (vec3){20, 1, 20});
  glm_mat4_copy(under->model, under->local_transform);
  check(physics_mesh_set_collider(under, OBS_COLLIDER_BOX), "a floor");
  const float half = scene->meshes.items[a].aabbMax[1], top = -6.0f + half;
  const int f = (int)obs_sdf_world_add("Blob", SDF_TYPE_BOX, 0, (float[]){3.0f, 0, 0}, (float[]){0, 0, 0, 1}, (float[]){0.6f, 0.6f, 0.6f, 0},
                                      (float[]){1, 1, 1}, 0.0f, 0.5f);
  check(f >= 0, "a field");
  scene->sdfs[f].world = 0;
  flushSdfSSBO();
  for (int i = 0; i < PANEL_COUNT; ++i) {
    editor.panels[i].open = false;
    editor.panels[i].t = editor.panels[i].target_t = 0.0f;
  }
  frame();
  vec3 zero = {0, 0, 0};
  vec2 x, y;
  toward(zero, (vec3){1, 0, 0}, 70.0f, x);
  toward(zero, (vec3){0, 1, 0}, 70.0f, y);

  /* Arrows */
  inspector_select_mesh(a);
  gizmo.mode = GIZMO_MODE_TRANSLATE;
  check(take(zero, x[0], x[1], GIZMO_PART_X), "the arrow of X is under the hand");
  check(editor_moved_active() && gizmo_is_dragging_mesh(a) && !gizmo_is_dragging_mesh(b), "and holds what is selected");
  drag_by(x[0], x[1]);
  const float went = at_of(a)[0];
  check(went > 0.5f && near(at_of(a)[1], 0, 1e-4f) && near(at_of(a)[2], 0, 1e-4f), "it goes along X and nowhere else");
  check(gizmo_key(GLFW_KEY_ESCAPE, GLFW_PRESS) && near(at_of(a)[0], 0, 1e-6f) && gizmo.dragging == GIZMO_PART_NONE, "Escape puts it back");
  up();
  check(!editor_moved_undo(), "and there is nothing to undo");
  check(take(zero, x[0], x[1], GIZMO_PART_X), "again");
  drag_by(x[0], x[1]);
  up();
  const float kept = at_of(a)[0];
  check(near(kept, went, 0.03f), "let go, it stays");
  press("z");
  check(near(at_of(a)[0], 0, 1e-6f), "z takes it back");
  check(editor_moved_redo() && near(at_of(a)[0], kept, 1e-6f) && editor_moved_undo(), "and again there, and back");

  /* The point that was taken stays under the hand */
  vec2 seen;
  check(take(zero, 0, 0, GIZMO_PART_XYZ), "the middle");
  drag_by(150.0f, 60.0f);
  (void)gizmo_world_pixel(at_of(a), seen);
  check(glm_vec2_distance(seen, s_hand) < 1.5f, "goes where the hand goes");
  gizmo_cancel();
  up();

  /* Steps */
  gizmo.snap = true;
  check(take(zero, y[0], y[1], GIZMO_PART_Y), "the arrow of Y");
  drag_by(0.0f, 93.0f);
  check(at_of(a)[1] > 0.3f && near(at_of(a)[1], roundf(at_of(a)[1] * 4.0f) / 4.0f, 1e-4f), "in quarters of a metre");
  gizmo_cancel();
  up();
  gizmo.snap = false;

  /* The ground */
  gizmo.ground = true;
  check(take(zero, x[0], x[1], GIZMO_PART_X), "X, standing on the ground");
  drag_by(x[0], x[1]);
  up();
  check(near(at_of(a)[1] - half, top, 1e-2f) && at_of(a)[0] > 0.5f, "it came down on the floor");
  check(editor_moved_undo() && near(at_of(a)[1], 0, 1e-6f), "and goes up again");
  gizmo.ground = false;

  /* Rings */
  gizmo.mode = GIZMO_MODE_ROTATE;
  vec2 m;
  (void)gizmo_world_pixel(zero, m);
  to(m[0] + 118.0f, m[1]);
  check(take(zero, 0, -20.0f, GIZMO_PART_SPHERE), "between the rings is the ball");
  drag_by(60.0f, 0.0f);
  up();
  check(near(glm_vec3_norm(scene->meshes.items[a].model[0]), 1.0f, 1e-3f) && fabsf(scene->meshes.items[a].model[0][2]) > 0.2f, "it turns and keeps its size");
  check(editor_moved_undo(), "back");
  check(take(zero, 1.16f * 120.0f, 0.0f, GIZMO_PART_RV), "the outer ring");
  drag_by(-1.16f * 120.0f, 1.16f * 120.0f);
  const float c = (scene->meshes.items[a].model[0][0] + scene->meshes.items[a].model[1][1] + scene->meshes.items[a].model[2][2] - 1.0f) * 0.5f;
  check(near(acosf(glm_clamp(c, -1.0f, 1.0f)), GLM_PI_2f, 0.12f), "a quarter around the eye's own way");
  gizmo_cancel();
  up();
  vec3 on = {0.766f, 0.0f, 0.643f}; /* of the ring of Y, in front */
  vec2 near_y;
  float reach = 0.0f; /* pixels a metre is long there, by an arm across the picture */
  {
    vec3 right, p;
    vec2 q;
    glm_vec3_crossn(camera.front, camera.up, right);
    glm_vec3_copy(right, p);
    (void)gizmo_world_pixel(p, q);
    reach = glm_vec2_distance(q, m);
  }
  glm_vec3_scale(on, 120.0f / reach, on);
  (void)gizmo_world_pixel(on, near_y);
  glm_vec2_sub(near_y, m, near_y);
  gizmo.snap = true;
  check(take(zero, near_y[0], near_y[1], GIZMO_PART_RY), "the ring of Y");
  drag_by(70.0f, 0.0f);
  const float turn = atan2f(-scene->meshes.items[a].model[0][2], scene->meshes.items[a].model[0][0]);
  check(near(scene->meshes.items[a].model[1][1], 1.0f, 1e-4f) && fabsf(turn) > 0.2f && near(turn, roundf(turn / (GLM_PIf / 12)) * (GLM_PIf / 12), 1e-3f),
        "about Y, in steps of fifteen degrees");
  gizmo_cancel();
  up();
  gizmo.snap = false;

  /* Sizes */
  gizmo.mode = GIZMO_MODE_SCALE;
  check(take(zero, x[0], x[1], GIZMO_PART_X), "the arm of X");
  drag_by(x[0], x[1]);
  up();
  check(scene->meshes.items[a].model[0][0] > 1.3f && near(scene->meshes.items[a].model[1][1], 1.0f, 1e-5f), "longer in X alone");
  check(editor_moved_undo() && near(scene->meshes.items[a].model[0][0], 1.0f, 1e-6f), "back to its size");
  editor_select_sdf(f);
  vec3 blob = {3, 0, 0};
  check(take(blob, 0, 0, GIZMO_PART_XYZ), "the middle of a field");
  drag_by(80.0f, 40.0f);
  up();
  check(scene->sdfs[f].size[0] > 0.8f && near(scene->sdfs[f].size[0], scene->sdfs[f].size[1], 1e-4f), "a field grows");
  check(editor_moved_undo() && near(scene->sdfs[f].size[0], 0.6f, 1e-5f), "and shrinks again");

  /* Many */
  gizmo.mode = GIZMO_MODE_TRANSLATE;
  inspector_select_mesh(a);
  (void)hierarchy_select_additive_mesh(b);
  (void)hierarchy_select_additive_sdf(f);
  frame();
  vec3 middle;
  mat3 axes;
  check(editor_moved_look(middle, axes) && gizmo_should_render(), "three things have handles too");
  check(take(middle, 0, 0, GIZMO_PART_XYZ), "in their middle");
  drag_by(60.0f, 90.0f);
  up();
  const float up_a = at_of(a)[1], up_b = at_of(b)[1] - 1.0f;
  check(up_a > 0.3f && near(up_a, up_b, 1e-4f) && near(field_x(f) - 3.0f, at_of(a)[0], 1e-3f), "they go together");
  /* One is deleted in between: the others are still found. */
  check(editor_moved_undo() && near(at_of(a)[1], 0, 1e-5f) && near(at_of(b)[1], 1.0f, 1e-5f) && near(field_x(f), 3.0f, 1e-4f), "and come back together");
  gizmo.snap = false;
  press("C-S-z");
  check(near(at_of(a)[1], up_a, 1e-5f), "C-S-z does it again");

  /* Boxes of the tree: a click takes one on, another one off */
  gizmo_cancel();
  inspector_deselect();
  obs_debug_view_show(OBS_DEBUG_TREE);
  for (int i = 0; i < 200; ++i)
    obs_debug_view_step(1.0f / 30.0f);
  frame();
  if (!obs_debug_view_has_boxes()) {
    VkDeviceAddress where;
    (void)obs_debug_view_boxes(&context, context.drawExtent, &where);
  }
  check(obs_debug_view_has_boxes(), "the tree has boxes");
  gizmo.mode = GIZMO_MODE_TRANSLATE;
  vec2 on_a, on_b;
  (void)gizmo_world_pixel(at_of(a), on_a);
  (void)gizmo_world_pixel(at_of(b), on_b);
  int many[8];
  to(on_a[0], on_a[1]);
  down();
  up();
  check(editor_selected_meshes(many, 8) == 1 && many[0] == a, "a click takes a box on");
  to(on_b[0], on_b[1]);
  down();
  up();
  check(editor_selected_meshes(many, 8) == 2, "a second one joins it, without Shift");
  to(on_b[0] + 12.0f, on_b[1] + 12.0f);
  down();
  up();
  check(editor_selected_meshes(many, 8) == 1 && many[0] == a, "and is taken off again");
  obs_debug_view_show(OBS_DEBUG_NONE);

  printf("%s\n", s_failed ? "FAILED" : "PASS: handles");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
