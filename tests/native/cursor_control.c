#include "../../src/core/context.h"
#include "../../src/editor/editor.h"
#include "../../src/editor/editor_cursor_internal.h"
#include "../../src/editor/editor_frames.h"
#include "../../src/monad/live_editor.h"
#include "../../src/monad/runtime.h"
#include "../../src/platform/input.h"
#include "../../src/scene/camera.h"
#include "../../src/scene/scene.h"
#include "live_eval.h"

#include <GLFW/glfw3.h>
#include <monad/embed.h>

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void assert_native_position(GLFWwindow *window, double expected_x,
                                   double expected_y) {
  double x = 0.0;
  double y = 0.0;
  glfwGetCursorPos(window, &x, &y);
  assert(fabs(x - expected_x) < 1.0);
  assert(fabs(y - expected_y) < 1.0);
}

static void test_native_cursor(GLFWwindow *window) {
  context.window = window;
  context.drawExtent.width = 640;
  context.drawExtent.height = 480;
  editor.initialized = true;

  assert(!obs_cursor_set_position(NAN, 0.0));
  assert(obs_cursor_set_position(123.0, 234.0));
  assert(glfwGetInputMode(window, GLFW_CURSOR) == GLFW_CURSOR_NORMAL);
  assert_native_position(window, 123.0, 246.0);
  double logical_x = 0.0;
  double logical_y = 0.0;
  assert(obs_cursor_get_position(&logical_x, &logical_y));
  assert(fabs(logical_x - 123.0) < 1.0);
  assert(fabs(logical_y - 234.0) < 1.0);

  assert(obs_monad_engine_start());
  const char *live_error = NULL;
  assert(obs_monad_live_editor_open(obs_monad_engine(), &live_error));
  monad_error_t error = {0};
  monad_source_result_t *result = NULL;
  if (!obs_monad_load_file(obs_monad_engine(),
                           "tests/monad/cursor-control-smoke.mon", &result,
                           &error)) {
    fprintf(stderr, "Cursor Monad fixture load failed: %s\n",
            error.message ? error.message : "no runtime detail");
    if (result) {
      const size_t count = monad_source_result_diagnostic_count(result);
      for (size_t i = 0; i < count; ++i)
        fprintf(stderr, "  %s: %s\n",
                monad_source_result_diagnostic_code(result, i),
                monad_source_result_diagnostic_message(result, i));
    }
    assert(false);
  }
  assert(result && monad_source_result_is_published(result));
  monad_source_result_destroy(result);

  static Scene test_scene;
  Mesh mesh = {0};
  glm_mat4_identity(mesh.model);
  test_scene.meshes.items = &mesh;
  test_scene.meshes.count = 1;
  scene = &test_scene;
  editor.inspector.selected_mesh_index = 0;
  vec3 camera_position = {0.0f, 0.0f, 5.0f};
  camera_init(&camera, camera_position, -90.0f, 0.0f, 640.0f / 480.0f);
  float viewport_x = 0.0f;
  float viewport_y = 0.0f;
  float viewport_width = (float)context.drawExtent.width;
  float viewport_height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&viewport_x, &viewport_y,
                                           &viewport_width, &viewport_height);
  vec4 world_center = {0.0f, 0.0f, 0.0f, 1.0f};
  vec4 clip;
  mat4 view_projection;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, view_projection);
  glm_mat4_mulv(view_projection, world_center, clip);
  assert(clip[3] > 0.0f);
  const double expected_screen_x =
      viewport_x + (clip[0] / clip[3] * 0.5f + 0.5f) * viewport_width;
  const double expected_screen_y =
      viewport_y + (0.5f - clip[1] / clip[3] * 0.5f) * viewport_height;
  int window_width = 0;
  int window_height = 0;
  glfwGetWindowSize(window, &window_width, &window_height);
  assert(editor_snap_cursor_selected_mesh());
  assert_native_position(
      window,
      expected_screen_x * (double)window_width / context.drawExtent.width,
      window_height - expected_screen_y * (double)window_height /
                          context.drawExtent.height);
  assert(glfwGetInputMode(window, GLFW_CURSOR) == GLFW_CURSOR_NORMAL);
  assert(obs_cursor_set_position(111.0, 222.0));
  assert_native_position(window, 111.0, 258.0);
  assert(editor_snap_cursor_selected_mesh_for_platform(GLFW_PLATFORM_WAYLAND));
  assert_native_position(window, 111.0, 258.0);

  bool cursor_x_ok = monad_live_evaluator_run_quiet(
      obs_monad_engine()->live_evaluator, "(cursor-x! 321.0)");
  if (!cursor_x_ok)
    fprintf(stderr, "cursor-x! failed: %s\n",
            monad_live_evaluator_last_diagnostic(
                obs_monad_engine()->live_evaluator));
  assert(cursor_x_ok);
  bool cursor_y_ok = monad_live_evaluator_run_quiet(
      obs_monad_engine()->live_evaluator, "(cursor-y! 123.0)");
  if (!cursor_y_ok)
    fprintf(stderr, "cursor-y! failed: %s\n",
            monad_live_evaluator_last_diagnostic(
                obs_monad_engine()->live_evaluator));
  assert(cursor_y_ok);
  assert(monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                        "(cursor-x)"));
  assert(monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                        "(cursor-y)"));

  assert_native_position(window, 321.0, 357.0);
  assert(obs_cursor_get_position(&logical_x, &logical_y));
  assert(fabs(logical_x - 321.0) < 1.0);
  assert(fabs(logical_y - 123.0) < 1.0);
  assert(glfwGetInputMode(window, GLFW_CURSOR) == GLFW_CURSOR_NORMAL);

  scene = NULL;
  editor.inspector.selected_mesh_index = -1;
  obs_monad_engine_stop();
}

int main(void) {
  glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
  assert(glfwInit() == GLFW_TRUE);
  assert(glfwGetPlatform() == GLFW_PLATFORM_X11);
  GLFWwindow *window =
      glfwCreateWindow(640, 480, "Native cursor control test", NULL, NULL);
  assert(window);
  glfwShowWindow(window);
  glfwFocusWindow(window);
  glfwWaitEventsTimeout(0.1);
  glfwPollEvents();

  test_native_cursor(window);

  context.window = NULL;
  editor.initialized = false;
  assert(!obs_cursor_set_position(12.0, 24.0));
  glfwDestroyWindow(window);
  glfwTerminate();
  puts("Native cursor warp, M-d snap and Monad X/Y setters PASS");
  return 0;
}
