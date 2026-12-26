/// model_drop — a dragged model follows the pointer over surfaces, stays where it is let go, and can be taken back
#include "camera.h"
#include "context.h"
#include "easing.h"
#include "editor.h"
#include "editor_internal.h"
#include "debug_view.h"
#include "gizmo.h"
#include "model_drop.h"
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
#include "scene_buffers.h"
#include "theme.h"
#include "vertico.h"
#include "add_menu.h"
#include "vulkan_setup.h"
#include "window.h"

#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#define SIDE 900u

static int s_failed;

static void check(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  s_failed += !ok;
  if (!ok && scene) {
    printf("     %zu meshes, %zu models", scene->meshes.count, (size_t)scene->gltf_instance_count);
    for (size_t i = 2; i < scene->meshes.count; ++i) {
      const Mesh *m = &scene->meshes.items[i];
      printf("; at %.3f %.3f %.3f, %.4f wide, low %.3f", m->model[3][0], m->model[3][1], m->model[3][2], glm_vec3_norm((float *)m->model[0]) * (m->aabbMax[0] - m->aabbMin[0]), m->aabbMin[1]);
    }
    puts("");
  }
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

static bool near(float a, float b, float by) { return fabsf(a - b) < by; }

/* Something that moves is written anew in every picture, right behind what stays. */
static void restless(void *data) {
  (void)data;
  static vec2 many[3 * 4096];
  for (int i = 0; i < 3 * 4096; ++i)
    glm_vec2_copy((vec2){3.0f * sinf((float)i * 2.4f), 3.0f * cosf((float)i * 1.7f)}, many[i]);
  mat4 at;
  glm_translate_make(at, (vec3){0, 0, -9}); /* behind the wall */
  obs_triangles_flat(many, 3 * 4096, at, (vec4){1, 1, 1, 1});
}

static void frame(void) {
  for (int i = 0; i < 3; ++i)
    if (!obs_headless_render_frame(restless, NULL))
      exit(EXIT_FAILURE);
}

/* Until `meshes` of them are there, or it takes too long. */
static bool wait_for(size_t meshes) {
  for (int i = 0; i < 2000 && scene->meshes.count != meshes; ++i) {
    usleep(2000);
    (void)obs_headless_render_frame(restless, NULL); /* what is uploaded travels with pictures */
    editor_async_gltf_poll();
    editor_async_obj_poll();
  }
  return scene->meshes.count == meshes;
}
static void steps(int count) {
  for (int i = 0; i < count; ++i) {
    glfwSetTime(glfwGetTime() + 0.02);
    model_drop_step(0.02f);
  }
}
static void box_of(size_t first, vec3 low, vec3 high) {
  glm_vec3_fill(low, INFINITY);
  glm_vec3_fill(high, -INFINITY);
  for (size_t i = first; i < scene->meshes.count; ++i) {
    Mesh *m = &scene->meshes.items[i];
    vec3 box[2];
    glm_vec3_copy(m->aabbMin, box[0]);
    glm_vec3_copy(m->aabbMax, box[1]);
    glm_aabb_transform(box, m->model, box);
    glm_vec3_minv(low, box[0], low);
    glm_vec3_maxv(high, box[1], high);
  }
}
static void aim(vec3 world) {
  vec2 p;
  (void)gizmo_world_pixel(world, p);
  model_drop_aim(p[0], SIDE - p[1]);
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
  if (!obs_scene_buffers_init(scene, "Test", NULL)) /* models are cooked into one */
    return EXIT_FAILURE;


  scene->meshes.count = 0;
  camera.use_look_at = false;
  camera.position[0] = 4.0f, camera.position[1] = 4.0f, camera.position[2] = 9.0f;
  camera_set_look_at(&camera, (vec3){0, 1, 0});
  camera_update(&camera);
  const int floor_ = cube_at(0.0f, 0.0f), wall = cube_at(0.0f, 0.0f);
  const float half = scene->meshes.items[floor_].aabbMax[1];
  Mesh *m = &scene->meshes.items[floor_];
  glm_translate_make(m->model, (vec3){0, -half, 0});
  glm_scale(m->model, (vec3){20, 1, 20});
  m = &scene->meshes.items[wall];
  glm_translate_make(m->model, (vec3){0, 0, -3.0f - half});
  glm_scale(m->model, (vec3){20, 20, 1});
  markMeshesSSBODirty(&context);
  frame();
  const size_t before = scene->meshes.count;
  vec3 low, high, spot = {1.0f, 0.0f, 1.5f};

  /* What it is seen to lie on */
  vec2 p;
  (void)gizmo_world_pixel(spot, p);
  GizmoTarget hit = gizmo_hit_target(p[0], SIDE - p[1]);
  check(hit.index == floor_ && hit.normal[1] > 0.999f, "a floor faces up");
  (void)gizmo_world_pixel((vec3){-1, 2, -3}, p);
  hit = gizmo_hit_target(p[0], SIDE - p[1]);
  check(hit.index == wall && hit.normal[2] > 0.999f, "a wall faces forward");

  /* Carried */
  const char *file = "assets/gltf/BoomBox.glb";
  check(model_drop_takes(file) && model_drop_takes("a.OBJ") && !model_drop_takes("a.png") && !model_drop_takes(NULL), "which files are models");
  check(model_drop_begin(file) && model_drop_carried(), "a file is taken along");
  fflush(stdout);
  check(!model_drop_begin(file), "but one at a time");
  aim(spot);
  steps(3);
  const size_t one = before + 1;
  check(wait_for(one), "it is loaded meanwhile");
  steps(60);
  box_of(before, low, high);
  check(near(low[1], 0.0f, 2e-3f) && near(0.5f * (low[0] + high[0]), spot[0], 0.02f) && near(0.5f * (low[2] + high[2]), spot[2], 0.02f), "it stands on the floor, under the pointer");
  steps(60);
  vec3 again_low, again_high;
  box_of(before, again_low, again_high);
  check(near(again_low[1], low[1], 1e-4f), "and does not climb on itself");
  aim((vec3){-1.0f, 2.0f, -3.0f});
  steps(80);
  box_of(before, low, high);
  check(near(low[2], -3.0f, 2e-3f) && near(0.5f * (low[1] + high[1]), 2.0f, 0.03f), "on a wall it touches with its back");
  const float wide = high[0] - low[0];
  check(model_drop_scroll(8.0, true), "Shift and the wheel");
  steps(80);
  box_of(before, low, high);
  check(near((high[0] - low[0]) / wide, powf(1.1f, 8.0f), 0.02f), "make it larger");
  model_drop_aim(-1.0, -1.0);
  steps(2);
  box_of(before, low, high);
  check(high[0] - low[0] < 0.001f, "over a panel it is out of the world");
  aim(spot);
  steps(3);
  model_drop_release(); /* in the middle of its way */
  box_of(before, low, high);
  check(!model_drop_carried() && !editor_moved_active() && near(low[1], 0.0f, 2e-3f) && near(0.5f * (low[0] + high[0]), spot[0], 0.02f), "let go, it is exactly there");
  int many[8];
  check(editor_selected_meshes(many, 8) == 1 && many[0] == (int)before, "and selected");
  frame();
  bool whole = true;
  for (int i = 0; i < 24; ++i) { /* before it and beside it there is only the floor */
    const float a = (float)i * GLM_PIf / 23.0f;
    (void)gizmo_world_pixel((vec3){spot[0] + 0.7f * cosf(a), 0.0f, spot[2] + 0.7f * sinf(a)}, p);
    whole = whole && gizmo_hit_target(p[0], SIDE - p[1]).index == floor_;
  }
  (void)gizmo_world_pixel((vec3){spot[0], 0.1f, spot[2]}, p);
  whole = whole && gizmo_hit_target(p[0], SIDE - p[1]).index == (int)before;
  check(whole, "its shape is not torn by what moved while it came");

  /* Back, and once more */
  press("C-z");
  check(scene->meshes.count == before && scene->gltf_instance_count == 0, "C-z takes it out");
  vec3 back_low, back_high;
  press("C-S-z");
  check(wait_for(one), "C-S-z brings it back");
  box_of(before, back_low, back_high);
  check(near(back_low[0], low[0], 1e-3f) && near(back_high[1], high[1], 1e-3f), "as large and where it was");
  press("C-z");

  /* Thought better of */
  (void)model_drop_begin(file);
  aim(spot);
  steps(1);
  check(model_drop_key(GLFW_KEY_ESCAPE, GLFW_PRESS) && !model_drop_carried(), "Escape while it loads");
  for (int i = 0; i < 100; ++i) {
    usleep(2000);
    frame();
    editor_async_gltf_poll();
  }
  check(scene->meshes.count == before, "leaves nothing behind");
  (void)model_drop_begin(file);
  aim(spot);
  steps(1);
  (void)wait_for(one);
  steps(2);
  model_drop_aim(-1.0, -1.0);
  model_drop_release();
  check(scene->meshes.count == before && !editor_moved_active(), "let go over a panel it is put away");

  /* Several at once, of both kinds */
  vec2 q;
  (void)gizmo_world_pixel(spot, p);
  (void)gizmo_world_pixel((vec3){-2.0f, 0.0f, 1.0f}, q);
  check(model_drop_place(file, p[0], SIDE - p[1]) && model_drop_place("assets/obj/suzanne.obj", q[0], SIDE - q[1]) && model_drop_place(file, q[0], SIDE - q[1] + 60), "three are dropped");
  check(wait_for(before + 3), "and all of them come");
  bool stand = true;
  for (size_t i = before; i < scene->meshes.count; ++i) {
    Mesh *each = &scene->meshes.items[i];
    vec3 box[2];
    glm_vec3_copy(each->aabbMin, box[0]);
    glm_vec3_copy(each->aabbMax, box[1]);
    glm_aabb_transform(box, each->model, box);
    stand = stand && near(box[0][1], 0.0f, 5e-3f);
  }
  check(stand, "each of them on the floor");
  for (int i = 0; i < 3; ++i)
    press("C-z");
  check(scene->meshes.count == before, "and out again, one by one");

  printf("%s\n", s_failed ? "FAILED" : "PASS: models are set down");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
