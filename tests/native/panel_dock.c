/// panel_dock — edges are pulled, parts come and go together, and the layout is kept
#include "camera.h"
#include "context.h"
#include "easing.h"
#include "editor.h"
#include "editor_internal.h"
#include "debug_view.h"
#include "gizmo.h"
#include "panel_dock.h"
#include "text_editor.h"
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

/// Hands

static void steps(int count) {
  for (int i = 0; i < count; ++i) {
    glfwSetTime(glfwGetTime() + 0.02);
    panel_dock_step(0.02f);
  }
}
static bool near(float a, float b, float by) { return fabsf(a - b) < by; }
static void to(double x, double y) {
  editor_mouse_move(x, y);
  panel_dock_step(0.001f);
}
static void click(int action) { editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, action, 0); }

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


  Panel *left = &editor.panels[PANEL_LEFT], *right = &editor.panels[PANEL_RIGHT];
  editor_close_panel(PANEL_LEFT);
  editor_close_panel(PANEL_RIGHT);
  steps(40);
  check(left->t == 0.0f && right->t == 0.0f, "closed, and really at the end of the way");

  /* Edges */
  editor_open_panel(PANEL_LEFT);
  steps(20);
  check(left->t == 1.0f, "a panel arrives in a quarter of a second");
  to(left->size + 2.0, 400.0);
  check(panel_dock_holds() && editor_wants_mouse(), "its edge is under the pointer");
  click(GLFW_PRESS);
  to(left->size + 82.0, 420.0);
  check(near(left->size, 400.0f, 1.5f), "pulled, it is wider");
  to(4000.0, 420.0);
  check(left->size <= SIDE - 320.0f, "but the picture keeps its room");
  to(0.0, 420.0);
  check(left->size == left->min_size, "and it does not vanish");
  to(300.0, 420.0);
  click(GLFW_RELEASE);
  const float width = left->size;
  to(500.0, 420.0);
  check(left->size == width && !panel_dock_holds(), "let go, it stays");
  glfwSetTime(glfwGetTime() + 1.0);
  for (int i = 0; i < 2; ++i) {
    to(left->size, 420.0);
    click(GLFW_PRESS);
    click(GLFW_RELEASE);
  }
  check(left->size == 320.0f, "two presses give it its first width");

  /* Parts, by their keys */
  press("F");
  steps(20);
  check(right->open && panel_dock_shows(PANEL_DOCK_FILES), "F shows the files");
  press("F");
  check(right->open && !panel_dock_shows(PANEL_DOCK_FILES), "and leaves the rest when they go");
  press("F");
  check(panel_dock_shows(PANEL_DOCK_FILES), "and once more");
  press("b");
  check(!panel_dock_shows(PANEL_DOCK_TEXT), "without a file there is no text");
  check(text_editor_open("monad/obsidian/interface.mon"), "a file");
  editor_open_panel(PANEL_BOTTOM);
  press("C-g"); /* a letter belongs to the text while it is written in */
  check(!panel_dock_shows(PANEL_DOCK_TEXT) && !g_text_editor.visible, "C-g leaves it");
  press("b");
  check(panel_dock_shows(PANEL_DOCK_TEXT) && g_text_editor.visible, "and brings the same one back");
  press("C-k"); /* a line less */
  const char *other = "monad/obsidian/editor.mon";
  check(g_text_editor.buf.modified && text_editor_open(other) && !strcmp(g_text_editor.buf.filename, "interface.mon") && g_text_editor.buf.modified,
        "what is not saved is not dropped for another file");
  check(text_editor_open(other) && !strcmp(g_text_editor.buf.filename, "editor.mon") && !g_text_editor.buf.modified, "asked again, the other opens");
  check(panel_dock_toggle(PANEL_DOCK_TEXT) && !panel_dock_shows(PANEL_DOCK_TEXT), "so does its button");

  press("C-SPC");
  check(!left->open && !right->open && panel_dock_shows(PANEL_DOCK_PICTURE), "nothing but the picture");
  press("C-SPC");
  check(left->open && right->open && !panel_dock_shows(PANEL_DOCK_PICTURE), "and all of it back");
  press("C-SPC");
  editor_open_panel(PANEL_LEFT);
  steps(1);
  check(!panel_dock_shows(PANEL_DOCK_PICTURE), "opening one ends it");

  /* As it was left */
  char path[512];
  snprintf(path, sizeof(path), "build/tests/layout-%d/a/layout", (int)getpid());
  left->size = 377.0f;
  editor_open_panel(PANEL_LEFT);
  editor_close_panel(PANEL_RIGHT);
  check(panel_dock_save(path), "it is written, folders and all");
  left->size = 250.0f;
  editor_close_panel(PANEL_LEFT);
  editor_open_panel(PANEL_RIGHT);
  check(panel_dock_load(path) && left->size == 377.0f && left->open && !right->open, "and read again");
  FILE *f = fopen(path, "w");
  check(f && fputs("left 1 nan right", f) >= 0 && fclose(f) == 0 && !panel_dock_load(path) && left->size == 377.0f, "nonsense changes nothing");
  (void)unlink(path);
  for (int i = 0; i < 2; ++i) {
    *strrchr(path, '/') = 0;
    (void)rmdir(path);
  }

  printf("%s\n", s_failed ? "FAILED" : "PASS: panels");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
