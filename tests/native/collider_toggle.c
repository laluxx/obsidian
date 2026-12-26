/// collider_toggle — C gives what is selected a collider that fits, G moves it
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

static int last(void) { return (int)scene->meshes.count - 1; }
static Mesh *thing(int i) { return &scene->meshes.items[i]; }
static int place(vec3 at, vec3 size) {
  Mesh *m = thing(last());
  glm_translate_make(m->local_transform, at);
  glm_rotate_y(m->local_transform, 0.6f, m->local_transform);
  glm_scale(m->local_transform, size);
  glm_mat4_copy(m->local_transform, m->model);
  return last();
}

static void expect(const char *what, int index, ObsColliderKind kind) {
  char text[128];
  inspector_select_mesh(index);
  float m[OBS_COLLIDER_COUNT];
  physics_mesh_match(thing(index), m);
  printf("     %s: box %.2f ball %.2f pill %.2f drum %.2f hull %.2f\n", what, m[1], m[2], m[3], m[4], m[5]);
  press("C");
  snprintf(text, sizeof(text), "%s: wanted %d, got %d", what, kind, thing(index)->collider_type);
  check(thing(index)->collider_type == (int)kind && physics_mesh_has_body(thing(index)), text);
  float segments[2][2][3];
  const bool wrapped = physics_mesh_wire(thing(index), segments, 2) > 0;
  check(wrapped == (kind == OBS_COLLIDER_HULL), "  and it can be drawn");
  if (!obs_headless_render_frame(NULL, NULL))
    exit(EXIT_FAILURE);
  press("C");
  check(!thing(index)->collider_type && !physics_mesh_has_body(thing(index)), "  pressed again, it is gone");
}

/* How low a small ball comes to rest over the middle of it. */
static float rests_on(int index, float from) {
  inspector_select_mesh(index);
  press("C");
  vec3 at;
  glm_vec3_copy(thing(index)->model[3], at);
  void *drop = physics_body_create(1, (float[]){at[0], from, at[2]}, (float[]){0.1f, 0.1f, 0.1f}, 1.0f, 0.9f, 0.0f);
  float p[3] = {0, NAN, 0};
  for (int i = 0; i < 120; ++i)
    physics_step(1.0f / 60.0f);
  if (drop) {
    (void)physics_body_get_position(drop, p);
    physics_body_destroy(drop);
  }
  press("C");
  return p[1];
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

  press("C"); /* with nothing selected it only says so */
  cube((vec3){0, 0, 0}, 1.0f, ((Color){1, 1, 1, 1}));
  const int box = place((vec3){0, 1, 0}, (vec3){2, 0.3f, 4});
  uv_sphere((vec3){0, 0, 0}, 1.0f, 24, 32, ((Color){1, 1, 1, 1}));
  const int ball = place((vec3){10, 1, 0}, (vec3){0.5f, 0.5f, 0.5f});
  cylinder((vec3){0, 0, 0}, 2.0f, 1.0f, ((Color){1, 1, 1, 1}));
  const int drum = place((vec3){20, 1, 0}, (vec3){1, 1, 1});
  cone((vec3){0, 0, 0}, 2.0f, 1.0f, ((Color){1, 1, 1, 1}));
  const int spike = place((vec3){30, 1, 0}, (vec3){1, 1, 1});
  (void)load_obj("assets/mesh/Monkey.obj", "Monkey", (vec4){1, 1, 1, 1});
  const int monkey = place((vec3){40, 1, 0}, (vec3){1, 1, 1});
  cube((vec3){0, 0, 0}, 1.0f, ((Color){1, 1, 1, 1})); /* its shape is not round its own origin */
  const int aside = place((vec3){60, 1, 0}, (vec3){1, 1, 1});
  markMeshesSSBODirty(&context);
  flushSdfSSBO();

  expect("a slab", box, OBS_COLLIDER_BOX);
  expect("a ball", ball, OBS_COLLIDER_BALL);
  expect("a drum", drum, OBS_COLLIDER_CYLINDER);
  expect("a cone", spike, OBS_COLLIDER_HULL);
  expect("a head that stands", monkey, OBS_COLLIDER_EXACT);
  thing(monkey)->mass = 5.0f;
  expect("a head that falls", monkey, OBS_COLLIDER_HULL);
  thing(monkey)->mass = 0.0f;

  check(fabsf(rests_on(box, 2.0f) - 1.25f) < 0.03f, "something lies on the slab, not in it");
  check(fabsf(rests_on(drum, 3.0f) - 2.1f) < 0.04f, "and on the drum");
  Mesh *m = thing(aside);
  m->aabbMin[1] += 3.0f, m->aabbMax[1] += 3.0f;
  m->collider_type = 0;
  check(physics_mesh_set_collider(m, OBS_COLLIDER_BOX) &&
            physics_point_overlap_count((float[]){60, 4, 0}, &(uint64_t){0}),
        "a collider sits where the shape is");
  uint64_t there = 0, origin = 0;
  (void)physics_point_overlap_count((float[]){60, 4, 0}, &there);
  (void)physics_point_overlap_count((float[]){60, 1, 0}, &origin);
  check(there == 1 && origin == 0, "  and not at its origin");
  (void)physics_mesh_set_collider(m, OBS_COLLIDER_NONE);

  /* Two at once: each its own; one that has some takes all away. */
  inspector_deselect();
  for (int i = 0; i < scene->tree.count; ++i)
    scene->tree.nodes[i].selected = scene->tree.nodes[i].mesh_index == ball ||
                                    scene->tree.nodes[i].mesh_index == drum;
  press("C");
  check(thing(ball)->collider_type == OBS_COLLIDER_BALL &&
            thing(drum)->collider_type == OBS_COLLIDER_CYLINDER && !thing(box)->collider_type,
        "both of two, each its own");
  (void)physics_mesh_set_collider(thing(ball), OBS_COLLIDER_NONE);
  press("C");
  check(!thing(ball)->collider_type && !thing(drum)->collider_type, "a half set is taken away");

  /* G takes the selected one, though the pointer is on another. */
  camera.position[0] = 5.0f, camera.position[1] = 1.0f, camera.position[2] = 14.0f;
  camera_set_look_at(&camera, (vec3){10, 1, 0});
  camera_update(&camera);
  inspector_select_mesh(box);
  markMeshesSSBODirty(&context);
  for (int i = 0; i < 4; ++i)
    if (!obs_headless_render_frame(NULL, NULL))
      return EXIT_FAILURE;
  editor_mouse_move(SIDE / 2.0, SIDE / 2.0);
  const GizmoTarget under = gizmo_hit_target(SIDE / 2.0f, SIDE / 2.0f);
  check(under.kind == GIZMO_TARGET_MESH && under.index == ball, "the pointer is on the ball");
  press("G");
  check(ed_grab_active && ed_grab_mesh_index == box && editor.inspector.selected_mesh_index == box,
        "G takes the slab that is selected");

  printf("%s\n", s_failed ? "FAILED" : "PASS: colliders fit, G keeps to the selection");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
