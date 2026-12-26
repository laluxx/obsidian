/// select_many — Shift and a click add; g and r move all of it, or what is under the pointer when there is none
#include "camera.h"
#include "context.h"
#include "easing.h"
#include "editor.h"
#include "editor_internal.h"
#include "gizmo.h"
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

#define SIDE 512u

bool editor_is_grabbing_mesh(int mesh_index);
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

static int cube_at(float x) {
  cube((vec3){0, 0, 0}, 1.0f, ((Color){1, 1, 1, 1}));
  const int i = (int)scene->meshes.count - 1;
  Mesh *m = &scene->meshes.items[i];
  glm_translate_make(m->local_transform, (vec3){x, 0, 0});
  glm_mat4_copy(m->local_transform, m->model);
  return i;
}
static float mesh_x(int i) { return scene->meshes.items[i].model[3][0]; }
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
/* Over what stands at x; pixels from the top left. */
static void over(float x, double at[2]) {
  mat4 vp;
  vec4 p = {x, 0, 0, 1};
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  glm_mat4_mulv(vp, p, p);
  at[0] = (0.5 + 0.5 * (double)(p[0] / p[3])) * SIDE;
  at[1] = (0.5 + 0.5 * (double)(p[1] / p[3])) * SIDE;
}
static void click(float x, bool shift) {
  double at[2];
  over(x, at);
  (void)(shift ? gizmo_pick_mesh_additive(at[0], at[1]) : gizmo_pick_mesh(at[0], at[1]));
}
static void point(float x) {
  double at[2];
  over(x, at);
  editor_mouse_move(at[0], SIDE - at[1]);
}
/* Takes with a key at one place and lets go two metres further right. */
static void carry(const char *key, float from) {
  point(from);
  press(key);
  point(from + 2.0f);
  apply_grab_update();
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


  scene->meshes.count = 0;
  camera.use_look_at = false;
  glm_vec3_copy((vec3){0, 0, 14}, camera.position);
  camera.yaw = -90.0f;
  camera.pitch = 0.0f;
  camera_update(&camera);
  const int a = cube_at(-4.0f), b = cube_at(-1.5f), c = cube_at(1.0f);
  const int f = (int)obs_sdf_world_add("Blob", SDF_TYPE_SPHERE, 0, (float[]){3.5f, 0, 0}, (float[]){0, 0, 0, 1},
                                      (float[]){0.6f, 0.6f, 0.6f, 0}, (float[]){1, 1, 1}, 0.0f, 0.5f);
  check(f >= 0, "a blob");
  scene->sdfs[f].world = 0;
  flushSdfSSBO();
  for (int i = 0; i < PANEL_COUNT; ++i) {
    editor.panels[i].open = false;
    editor.panels[i].t = editor.panels[i].target_t = 0.0f;
  }
  frame();
  int m[8];

  /* Clicks */
  click(-4.0f, false);
  check(editor_selected_meshes(m, 8) == 1 && m[0] == a, "a click selects one");
  click(-1.5f, true);
  check(editor_selected_meshes(m, 8) == 2, "Shift and a click add another");
  click(9.0f, true);
  check(editor_selected_meshes(m, 8) == 2, "a miss with Shift loses nothing");
  click(-1.5f, true);
  check(editor_selected_meshes(m, 8) == 1 && m[0] == a, "the same again takes it out");
  click(-1.5f, true);

  /* g, over something that is not selected */
  carry("g", 1.0f);
  check(editor_is_grabbing_mesh(a) && editor_is_grabbing_mesh(b) && !editor_is_grabbing_mesh(c), "g takes all that is selected and nothing else");
  check(mesh_x(a) > -3.5f && fabsf(mesh_x(a) + 4.0f - (mesh_x(b) + 1.5f)) < 1e-3f && mesh_x(c) == 1.0f, "they move together");
  grab_cancel();
  check(fabsf(mesh_x(a) + 4.0f) < 1e-4f && fabsf(mesh_x(b) + 1.5f) < 1e-4f, "and back when it is called off");
  carry("g", -4.0f);
  check(fabsf(mesh_x(a) + 2.0f) < 0.08f && fabsf(mesh_x(b) - 0.5f) < 0.08f, "taken by one of them, that one stays under the pointer");
  grab_cancel();
  check(editor_selected_meshes(m, 8) == 2, "both are still selected");

  /* Meshes and blobs */
  click(3.5f, false);
  check(g_selected_sdf_index == f && editor.inspector.selected_mesh_index < 0, "a blob is selected by a click");
  click(1.0f, true);
  carry("g", -4.0f);
  check(fabsf(field_x(f) - 3.5f - (mesh_x(c) - 1.0f)) < 1e-3f && mesh_x(c) > 1.5f && mesh_x(a) == -4.0f, "a blob and a cube go together");
  grab_cancel();
  check(fabsf(field_x(f) - 3.5f) < 1e-3f && fabsf(mesh_x(c) - 1.0f) < 1e-3f, "and come back together");
  press("g");
  check(editor_transform_reset_origin(), "to the middle of the world");
  check(fabsf(field_x(f) - 2.5f - mesh_x(c)) < 2e-2f && fabsf(field_x(f)) < 1.6f, "goes the group, not its first");
  frame();
  scene->meshes.items[c].model[3][0] = scene->meshes.items[c].local_transform[3][0] = 1.0f;
  mat4 __attribute__((aligned(32))) home;
  glm_translate_make(home, (vec3){-3.5f, 0, 0});
  memcpy(scene->sdfs[f].inverseTransform, &home, sizeof(mat4));
  flushSdfSSBO();
  markMeshesSSBODirty(&context);

  /* r, all around their middle */
  click(-4.0f, false);
  click(1.0f, true);
  frame();
  point(1.0f);
  press("r");
  double at[2];
  over(-1.5f, at);
  editor_mouse_move(at[0], SIDE - at[1] + 90.0);
  apply_grab_update();
  check(editor_is_grabbing_mesh(a) && editor_is_grabbing_mesh(c) && !editor_is_grabbing_mesh(b), "r turns all that is selected");
  check(fabsf(mesh_x(a) + mesh_x(c) + 3.0f) < 1e-2f && fabsf(mesh_x(a) + 1.5f) < 0.3f, "around the middle of it");
  grab_cancel();

  /* Nothing selected: the pixel decides */
  click(9.0f, false);
  check(editor_selected_meshes(m, 8) == 0 && g_selected_sdf_index < 0, "a click on nothing clears it");
  frame();
  carry("g", -1.5f);
  check(editor_is_grabbing_mesh(b) && !editor_is_grabbing_mesh(a), "then g takes what is under the pointer");
  grab_confirm();
  check(mesh_x(b) > 0.3f && editor_selected_meshes(m, 8) == 0, "without selecting it");
  carry("g", 3.5f);
  check(field_x(f) > 5.0f, "a blob too");
  grab_confirm();
  check(g_selected_sdf_index == f, "and a blob, unlike a mesh, is selected by it");
  carry("g", -1.5f);
  check(!editor_is_grabbing_mesh(b), "so that the next g carries the blob on");
  grab_cancel();
  check(g_selected_sdf_index == f, "and calling it off leaves it selected");
  click(9.0f, false);
  frame();
  point(9.0f);
  press("g");
  check(!editor_transform_active(), "over nothing it does nothing");

  printf("%s\n", s_failed ? "FAILED" : "PASS: many at once");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
