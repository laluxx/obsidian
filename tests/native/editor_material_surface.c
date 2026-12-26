#include "../../src/graphics/renderer.h"
#include "../../src/monad/runtime.h"
#include "../../src/platform/window.h"
#include "add_menu.h"
#include "bindings.h"
#include "camera.h"
#include "easing.h"
#include "editor.h"
#include "editor_frames.h"
#include "gizmo.h"
#include "gltf_loader.h"
#include "gltf_transform_internal.h"
#include "hierarchy_selection_internal.h"
#include "image_editor.h"
#include "input.h"
#include "keychords.h"
#include "live_editor.h"
#include "live_eval.h"
#include "material_browser.h"
#include "obsidian.h"
#include "scene_buffers.h"
#include "text_editor.h"
#include "vertico.h"
#include "vulkan_setup.h"
#include <GLFW/glfw3.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern int g_selected_sdf_index;
extern vec3 orbitPivot;
extern float orbitDistance;
extern bool rightMousePressed;
bool editor_is_grabbing_mesh(int mesh_index);

static ObsMaterialBrowserEntry *preview;
static ObsImageEditor image = {.texture_index = -1};

static void draw_preview(void *unused) {
  (void)unused;
  quad2D((vec2){0, 0}, (vec2){256, 256}, (Color){0.05f, 0.05f, 0.05f, 1});
  obs_material_browser_render(preview, 128, 128, 128);
}

static void draw_editor_surface(void *unused) {
  (void)unused;
  editor.panels[PANEL_TOP].t = 1.0f;
  editor.panels[PANEL_TOP].target_t = 1.0f;
  editor_render();
}

static void draw_image(void *unused) {
  (void)unused;
  obs_image_editor_render(&image);
}

static void draw_editor_frame(ObsWindow *window) {
  ObsEditorFrame *frame = obs_editor_frame_current();
  obs_begin_frame(window);
  if (obs_editor_frame_is_2d_only(frame))
    obs_editor_frame_render_surface(frame);
  else {
    editor_update();
    editor_render();
  }
  obs_end_frame(window);
}

static void draw_headless_editor_frame(void *unused) {
  (void)unused;
  editor_update();
  editor_render();
}

static void draw_split_axes_frame(void *unused) {
  draw_headless_editor_frame(unused);
  line((vec3){-10.0f, 0.0f, 0.0f}, (vec3){10.0f, 0.0f, 0.0f},
       (Color){1.0f, 0.0f, 1.0f, 1.0f});
}

static int find_other_mesh_hit(int selected, double *out_x, double *out_y) {
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  float viewport_x = 0.0f;
  float viewport_y = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&viewport_x, &viewport_y, &width,
                                           &height);
  for (int i = 0; i < (int)scene->meshes.count; ++i) {
    if (i == selected)
      continue;
    Mesh *mesh = &scene->meshes.items[i];
    vec3 local_center;
    glm_vec3_add(mesh->aabbMin, mesh->aabbMax, local_center);
    glm_vec3_scale(local_center, 0.5f, local_center);
    vec4 world = {local_center[0], local_center[1], local_center[2], 1.0f};
    vec4 world_center;
    glm_mat4_mulv(mesh->model, world, world_center);
    vec4 clip;
    glm_mat4_mulv(vp, world_center, clip);
    if (clip[3] <= 0.0f)
      continue;
    const double x = viewport_x + (clip[0] / clip[3] * 0.5f + 0.5f) * width;
    const double y = context.drawExtent.height - viewport_y - height +
                     (0.5f - clip[1] / clip[3] * 0.5f) * height;
    const int hit = gizmo_hit_mesh(x, y);
    if (hit >= 0 && hit != selected) {
      *out_x = x;
      *out_y = y;
      return hit;
    }
  }
  return -1;
}

static bool find_instance_mesh_hit(const GLTFInstance *instance, double *out_x,
                                   double *out_y) {
  if (!instance || !out_x || !out_y)
    return false;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  float viewport_x = 0.0f;
  float viewport_y = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&viewport_x, &viewport_y, &width,
                                           &height);
  for (size_t i = 0; i < instance->mesh_count; ++i) {
    const int mesh_index = (int)(instance->mesh_start_index + i);
    if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
      continue;
    Mesh *mesh = &scene->meshes.items[mesh_index];
    vec3 local_center;
    glm_vec3_add(mesh->aabbMin, mesh->aabbMax, local_center);
    glm_vec3_scale(local_center, 0.5f, local_center);
    vec4 local = {local_center[0], local_center[1], local_center[2], 1.0f};
    vec4 world, clip;
    glm_mat4_mulv(mesh->model, local, world);
    glm_mat4_mulv(vp, world, clip);
    if (clip[3] <= 0.0f)
      continue;
    const double x = viewport_x + (clip[0] / clip[3] * 0.5f + 0.5f) * width;
    const double y = context.drawExtent.height - viewport_y - height +
                     (0.5f - clip[1] / clip[3] * 0.5f) * height;
    if (gizmo_hit_mesh(x, y) >= 0) {
      *out_x = x;
      *out_y = y;
      return true;
    }
  }
  return false;
}

static void refresh_test_instance_transforms(GLTFInstance *instance) {
  assert(instance && instance->gltf_data);
  OmdlSceneGraph *graph = instance->gltf_data;
  for (uint32_t i = 0; i < graph->node_count; ++i) {
    const uint32_t node_index = graph->topology_order[i];
    OmdlNode *node = &graph->nodes[node_index];
    if (node->parent >= 0)
      glm_mat4_mul(graph->world_transforms[node->parent],
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    else
      glm_mat4_mul(instance->instance_transform,
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    if (node->mesh_idx >= 0) {
      const size_t mesh_index =
          instance->mesh_start_index + (size_t)node->mesh_idx;
      assert(mesh_index < scene->meshes.count);
      glm_mat4_copy(graph->world_transforms[node_index],
                    scene->meshes.items[mesh_index].model);
    }
  }
}

static bool wait_for_headless_scene_mesh_growth(size_t previous_count) {
  for (unsigned attempt = 0; attempt < 500; ++attempt) {
    if (scene->meshes.count > previous_count)
      return true;
    if (!obs_headless_render_frame(draw_headless_editor_frame, NULL))
      return false;
    usleep(10000);
  }
  return scene->meshes.count > previous_count;
}

static int64_t live_window_smoke_integer(const char *name) {
  RuntimeValue *value = NULL;
  assert(monad_live_evaluator_binding_value(obs_monad_engine()->live_evaluator,
                                            name, &value));
  return rt_unbox_int(value);
}

static void invoke_vertico_key(const char *notation) {
  KeyChordBinding *binding =
      keychord_find_binding(&vertico.vertico_keymap, notation);
  assert(binding);
  keychord_invoke_binding(binding);
}

static void select_vertico_candidate(const char *name) {
  for (size_t i = 0; i < vertico.filtered_count; ++i) {
    if (strcmp(vertico.filtered[i].text, name) != 0)
      continue;
    const size_t visible = vertico.count > 0 ? (size_t)vertico.count : 1;
    const size_t offset = i >= visible ? i - visible + 1 : 0;
    assert(vertico_set_position(i, (int32_t)offset));
    return;
  }
  assert(!"Vertico test candidate not found");
}

static bool filtered_has_candidate(const char *name) {
  for (size_t i = 0; i < vertico.filtered_count; ++i)
    if (strcmp(vertico.filtered[i].text, name) == 0)
      return true;
  return false;
}

static void assert_variable_type_search(const char *query,
                                        const char *expected_name) {
  assert(obs_buffer_set(&vertico.input, query));
  vertico.selected_index = 0;
  vertico.scroll_offset = 0;
  vertico_filter_candidates();
  if (!filtered_has_candidate(expected_name)) {
    const char *type = "(missing)";
    for (size_t i = 0; i < vertico.candidate_count; ++i)
      if (strcmp(vertico.candidates[i].text, expected_name) == 0)
        type = vertico.candidates[i].variable_type;
    fprintf(stderr, "type search '%s' missed %s (type %s)\n", query,
            expected_name, type);
  }
  assert(filtered_has_candidate(expected_name));
}

static double live_numeric_value(const char *name) {
  RuntimeValue *value = NULL;
  assert(monad_live_evaluator_binding_value(obs_monad_engine()->live_evaluator,
                                            name, &value));
  assert(value && (value->type == RT_INT || value->type == RT_BOOL ||
                   value->type == RT_FLOAT));
  const double result = value->type == RT_FLOAT ? value->data.float_val
                                                : (double)value->data.int_val;
  rt_value_free(value);
  return result;
}

static void test_scene_camera_roundtrip(void) {
  ObsSceneBuffer *initial = obs_scene_buffer_current();
  assert(initial && scene && scene->tree.count >= 2);
  assert(scene->tree.nodes[1].kind == OBS_SCENE_NODE_CAMERA);
  assert(strcmp(scene->tree.nodes[1].name, "Camera") == 0);

  const char *path = "build/tests/editor-camera-roundtrip.scn";
  const char *reload_path = "build/tests/editor-camera-roundtrip-reload.scn";
  camera_init(&camera, (vec3){4.0f, 5.0f, 6.0f}, -125.0f, -24.0f,
              (float)context.drawExtent.width /
                  (float)context.drawExtent.height);
  camera.fov = 62.0f;
  camera.near_plane = 0.2f;
  camera.far_plane = 240.0f;
  camera.use_look_at = true;
  glm_vec3_copy((vec3){1.0f, 2.0f, 3.0f}, camera.look_at);
  glm_vec3_copy((vec3){1.0f, 2.0f, 3.0f}, orbitPivot);
  orbitDistance = 8.5f;
  camera_update(&camera);
  assert(obs_scene_buffer_capture_camera(initial));
  assert(obs_scene_buffer_save(initial, path));

  assert(link(path, reload_path) == 0);
  ObsSceneBuffer *loaded = obs_scene_buffer_open(reload_path);
  assert(loaded && loaded != initial);
  camera_init(&camera, (vec3){0.0f, 0.0f, 20.0f}, -90.0f, 0.0f,
              (float)context.drawExtent.width /
                  (float)context.drawExtent.height);
  assert(obs_scene_buffer_activate(loaded));
  assert(scene == obs_scene_buffer_scene(loaded));
  assert(fabsf(camera.position[0] - 4.0f) < 0.0001f);
  assert(fabsf(camera.position[1] - 5.0f) < 0.0001f);
  assert(fabsf(camera.position[2] - 6.0f) < 0.0001f);
  assert(fabsf(camera.fov - 62.0f) < 0.0001f);
  assert(fabsf(camera.near_plane - 0.2f) < 0.0001f);
  assert(fabsf(camera.far_plane - 240.0f) < 0.0001f);
  assert(fabsf(orbitPivot[0] - 1.0f) < 0.0001f);
  assert(fabsf(orbitPivot[1] - 2.0f) < 0.0001f);
  assert(fabsf(orbitPivot[2] - 3.0f) < 0.0001f);
  assert(fabsf(orbitDistance - 8.5f) < 0.0001f);
  assert(obs_scene_buffer_scene(loaded)->tree.nodes[1].kind ==
         OBS_SCENE_NODE_CAMERA);

  assert(obs_scene_buffer_activate(initial));
  assert(scene == obs_scene_buffer_scene(initial));
  assert(unlink(reload_path) == 0);
  assert(unlink(path) == 0);
}

static void test_scene_navigation_and_drop(void) {
  ObsEditorFrame *frame = obs_editor_frame_current();
  ObsSceneBuffer *original = frame ? obs_editor_frame_buffer(frame) : NULL;
  assert(frame && original);
  Camera original_camera = camera;
  vec3 original_pivot;
  glm_vec3_copy(orbitPivot, original_pivot);
  const float original_distance = orbitDistance;
  ObsSceneBuffer *first = obs_scene_buffer_create("Navigation first");
  ObsSceneBuffer *second = obs_scene_buffer_create("Navigation second");
  assert(first && second);
  ObsSceneCameraState *first_camera =
      &obs_scene_buffer_scene(first)->editor_camera;
  ObsSceneCameraState *second_camera =
      &obs_scene_buffer_scene(second)->editor_camera;
  first_camera->position[0] = 1.0f;
  first_camera->position[1] = 2.0f;
  first_camera->position[2] = 3.0f;
  first_camera->look_at[0] = 0.0f;
  first_camera->look_at[1] = 0.0f;
  first_camera->look_at[2] = 0.0f;
  first_camera->orbit_pivot[0] = 0.0f;
  first_camera->orbit_pivot[1] = 0.0f;
  first_camera->orbit_pivot[2] = 0.0f;
  first_camera->yaw = -90.0f;
  first_camera->pitch = 0.0f;
  first_camera->orbit_distance = 4.0f;
  first_camera->valid = true;
  second_camera->position[0] = 9.0f;
  second_camera->position[1] = 7.0f;
  second_camera->position[2] = 5.0f;
  second_camera->look_at[0] = 2.0f;
  second_camera->look_at[1] = 3.0f;
  second_camera->look_at[2] = 4.0f;
  second_camera->orbit_pivot[0] = 2.0f;
  second_camera->orbit_pivot[1] = 3.0f;
  second_camera->orbit_pivot[2] = 4.0f;
  second_camera->yaw = 45.0f;
  second_camera->pitch = -20.0f;
  second_camera->orbit_distance = 8.0f;
  second_camera->valid = true;

  assert(obs_editor_frame_set_buffer(frame, first));
  KeyChordBinding *next = keychord_find_binding(&keymap, "C-x <right>");
  KeyChordBinding *previous = keychord_find_binding(&keymap, "C-x <left>");
  assert(next && previous);
  keychord_invoke_binding(next);
  assert(obs_editor_frame_buffer(frame) == second);
  assert(obs_editor_frame_update_camera_transition(&camera, 0.1f));
  assert(camera.position[0] > first_camera->position[0] &&
         camera.position[0] < second_camera->position[0]);
  assert(obs_editor_frame_update_camera_transition(&camera, 0.4f));
  assert(fabsf(camera.position[0] - second_camera->position[0]) < 0.0001f);
  assert(fabsf(camera.yaw - second_camera->yaw) < 0.0001f);
  keychord_invoke_binding(previous);
  assert(obs_editor_frame_buffer(frame) == first);
  assert(obs_editor_frame_update_camera_transition(&camera, 0.5f));
  assert(fabsf(camera.position[0] - first_camera->position[0]) < 0.0001f);

  const char *path = "build/tests/editor-drop-scene.scn";
  assert(obs_scene_buffer_save(second, path));
  const char *paths[] = {path};
  internal_drop_paths_at(-1.0, -1.0, 1, paths);
  assert(obs_editor_frame_buffer(frame) == second);
  assert(obs_scene_buffer_scene(second) == scene);
  assert(obs_editor_frame_set_buffer(frame, original));
  camera = original_camera;
  glm_vec3_copy(original_pivot, orbitPivot);
  orbitDistance = original_distance;
  camera_update(&camera);
  assert(obs_scene_buffer_capture_camera(original));
  assert(unlink(path) == 0);
  puts("Monad scene buffers: next/previous, eased camera, and .scn file drop "
       "PASS");
}

static void test_scene_buffer_key_dispatch(void) {
  Scene *primary_scene = scene;
  ObsSceneBuffer *existing_buffer = obs_scene_buffer_create("NamedExisting");
  assert(existing_buffer);
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(keychord_process_key_with_stack(GLFW_KEY_B, GLFW_PRESS, 0));
  assert(vertico.is_active);
  bool selected_existing = false;
  for (size_t i = 0; i < vertico.filtered_count; ++i) {
    if (vertico.filtered[i].data == existing_buffer) {
      assert(vertico_set_position(i, 0));
      vertico_select();
      selected_existing = true;
      break;
    }
  }
  assert(selected_existing && scene == obs_scene_buffer_scene(existing_buffer));
  assert(obs_editor_frame_set_buffer(obs_editor_frame_current(),
                                     obs_scene_buffer_first()));
  assert(scene == primary_scene);

  const size_t buffer_count_before = obs_scene_buffer_count();
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(keychord_process_key_with_stack(GLFW_KEY_B, GLFW_PRESS, 0));
  assert(vertico.is_active && vertico.text_input_mode);
  for (const char *character = "Scratch"; *character; ++character)
    vertico_insert_char(*character);
  vertico_select();
  ObsSceneBuffer *created_buffer = obs_scene_buffer_current();
  assert(created_buffer &&
         strcmp(obs_scene_buffer_name(created_buffer), "Scratch") == 0);
  assert(obs_scene_buffer_count() == buffer_count_before + 1);
  assert(scene == obs_scene_buffer_scene(created_buffer));
  assert(obs_editor_frame_set_buffer(obs_editor_frame_current(),
                                     obs_scene_buffer_first()));
  assert(scene == primary_scene);
  puts("C-x b selects existing buffers and creates unmatched names PASS");
}

static void test_scene_static_mesh_roundtrip(void) {
  ObsSceneBuffer *previous = obs_scene_buffer_current();
  assert(previous);
  ObsSceneBuffer *source = obs_scene_buffer_create("Static save fixture");
  assert(source && obs_scene_buffer_activate(source));
  assert(obs_scene_buffer_scene(source)->editor_camera.valid);
  assert(fabsf(obs_scene_buffer_scene(source)->editor_camera.position[1] -
               6.0f) < 0.0001f);
  cube((vec3){2.0f, 3.0f, 4.0f}, 2.0f, RED);
  assert(scene->meshes.count == 1);
  Mesh *original = &scene->meshes.items[0];
  original->looseEdges = malloc(2 * sizeof(*original->looseEdges));
  assert(original->looseEdges && original->vertexCount >= 2);
  original->looseEdges[0] = 0;
  original->looseEdges[1] = 1;
  original->looseEdgeCount = 1;
  const char *path = "build/tests/editor-static-roundtrip.scn";
  const char *reload_path = "build/tests/editor-static-roundtrip-reload.scn";
  assert(obs_scene_buffer_save(source, path));
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(keychord_process_key_with_stack(GLFW_KEY_S, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(link(path, reload_path) == 0);
  ObsSceneBuffer *loaded = obs_scene_buffer_open(reload_path);
  assert(loaded && obs_scene_buffer_scene(loaded)->meshes.count == 1);
  Scene *loaded_scene = obs_scene_buffer_scene(loaded);
  Mesh *restored = &loaded_scene->meshes.items[0];
  assert(strcmp(restored->name, original->name) == 0);
  assert(restored->vertexCount == original->vertexCount);
  assert(restored->indexCount == original->indexCount);
  assert(restored->looseEdgeCount == 1);
  assert(restored->looseEdges[0] == 0);
  assert(restored->looseEdges[1] == 1);
  assert(fabsf(restored->model[3][0] - original->model[3][0]) < 0.0001f);
  assert(fabsf(restored->model[3][1] - original->model[3][1]) < 0.0001f);
  assert(fabsf(restored->model[3][2] - original->model[3][2]) < 0.0001f);
  assert(loaded_scene->tree.nodes[1].kind == OBS_SCENE_NODE_CAMERA);
  assert(obs_scene_buffer_activate(previous));
  assert(unlink(reload_path) == 0);
  assert(unlink(path) == 0);
}

static void test_mesh_geometry_is_scene_owned(void) {
  ObsSceneBuffer *previous = obs_scene_buffer_current();
  assert(previous);
  ObsSceneBuffer *first = obs_scene_buffer_create("Scene ownership A");
  ObsSceneBuffer *second = obs_scene_buffer_create("Scene ownership B");
  assert(first && second);

  assert(obs_scene_buffer_activate(first));
  add_menu_open(100.0, 100.0);
  assert(add_menu_is_open());
  assert(add_menu_set_selection_index(0));
  add_menu_enter();
  assert(add_menu_set_selection_index(1));
  add_menu_enter();
  assert(!add_menu_is_open());
  assert(scene == obs_scene_buffer_scene(first));
  assert(scene->meshes.count == 1);
  const uint32_t first_base = scene->meshes.items[0].megaBaseVertex;

  assert(obs_scene_buffer_activate(second));
  for (int i = 0; i < 2; ++i) {
    add_menu_open(100.0, 100.0);
    assert(add_menu_set_selection_index(0));
    add_menu_enter();
    assert(add_menu_set_selection_index(1));
    add_menu_enter();
    assert(!add_menu_is_open());
  }
  assert(scene == obs_scene_buffer_scene(second));
  assert(scene->meshes.count == 2);
  assert(scene->meshes.items[0].megaBaseVertex != first_base);
  const uint32_t second_base = scene->meshes.items[0].megaBaseVertex;
  assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));

  assert(obs_scene_buffer_activate(first));
  assert(scene->meshes.count == 1);
  assert(scene->meshes.items[0].megaBaseVertex == first_base);
  assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
  assert(obs_scene_buffer_activate(second));
  assert(scene->meshes.count == 2);
  assert(scene->meshes.items[0].megaBaseVertex == second_base);
  assert(scene->meshes.items[1].megaBaseVertex >
         scene->meshes.items[0].megaBaseVertex);
  assert(obs_scene_buffer_activate(previous));
}

static void test_scene_gltf_transform_roundtrip(void) {
  ObsSceneBuffer *previous = obs_scene_buffer_current();
  assert(previous);
  ObsSceneBuffer *source = obs_scene_buffer_create("glTF save fixture");
  assert(source && obs_scene_buffer_activate(source));
  assert(load_gltf("assets/gltf/VertexColorTest.glb", scene));
  assert(scene->gltf_instance_count == 1);
  GLTFInstance *instance = &scene->gltf_instances[0];
  assert(instance->gltf_data && instance->gltf_data->node_count > 0);
  instance->instance_transform[3][0] += 4.0f;
  int32_t mesh_node = -1;
  for (uint32_t i = 0; i < instance->gltf_data->node_count; ++i) {
    if (instance->gltf_data->nodes[i].mesh_idx >= 0) {
      mesh_node = (int32_t)i;
      break;
    }
  }
  assert(mesh_node >= 0);
  instance->gltf_data->nodes[mesh_node].base_matrix[3][1] += 2.0f;
  const char *path = "build/tests/editor-gltf-roundtrip.scn";
  const char *reload_path = "build/tests/editor-gltf-roundtrip-reload.scn";
  assert(obs_scene_buffer_save(source, path));
  assert(link(path, reload_path) == 0);
  ObsSceneBuffer *loaded = obs_scene_buffer_open(reload_path);
  assert(loaded);
  Scene *loaded_scene = obs_scene_buffer_scene(loaded);
  assert(loaded_scene->gltf_instance_count == 1);
  GLTFInstance *restored = &loaded_scene->gltf_instances[0];
  assert(fabsf(restored->instance_transform[3][0] -
               instance->instance_transform[3][0]) < 0.0001f);
  assert(restored->gltf_data->node_count == instance->gltf_data->node_count);
  assert(fabsf(restored->gltf_data->nodes[mesh_node].base_matrix[3][1] -
               instance->gltf_data->nodes[mesh_node].base_matrix[3][1]) <
         0.0001f);
  const size_t restored_mesh_index =
      restored->mesh_start_index +
      (size_t)restored->gltf_data->nodes[mesh_node].mesh_idx;
  assert(restored_mesh_index < loaded_scene->meshes.count);
  assert(fabsf(loaded_scene->meshes.items[restored_mesh_index].model[3][0] -
               restored->gltf_data->world_transforms[mesh_node][3][0]) <
         0.0001f);
  assert(obs_scene_buffer_activate(previous));
  assert(unlink(reload_path) == 0);
  assert(unlink(path) == 0);
}

static void test_vertico_variable_controls(void) {
  assert(
      monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                     "(define vertico-test-text \"before\")"));
  assert(monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                        "(define vertico-test-float 1.5)"));

  vertico_clear_candidates();
  vertico_add_candidate("one", NULL, NULL);
  vertico_add_candidate("two", NULL, NULL);
  vertico_add_candidate("three", NULL, NULL);
  vertico_activate("navigation-test", NULL);
  assert(vertico_set_position(1, 0));
  invoke_vertico_key("C-c n");
  assert(vertico_selection_index() == 2);
  assert(vertico_set_position(1, 0));
  invoke_vertico_key("C-c p");
  assert(vertico_selection_index() == 0);
  vertico_quit();

  assert(vertico_show_variables());
  assert_variable_type_search("Bool", "vertico-resize-fixelwise");
  assert_variable_type_search("Int", "vertico-count");
  assert_variable_type_search("String", "vertico-test-text");
  vertico_add_candidate("type-search-polymorphic", NULL, NULL);
  snprintf(vertico.candidates[vertico.candidate_count - 1].variable_type,
           sizeof(vertico.candidates[0].variable_type), "a -> a");
  assert_variable_type_search("(a -> a)", "type-search-polymorphic");
  vertico_clear_input();
  vertico_filter_candidates();

  const double original_width = live_numeric_value("vertico-width");
  select_vertico_candidate("vertico-width");
  invoke_vertico_key("C-f");
  assert(live_numeric_value("vertico-width") == original_width + 1);
  invoke_vertico_key("C-b");
  assert(live_numeric_value("vertico-width") == original_width);

  const int original_visible_count = vertico.count;
  const float row_height = editor.font->ascent - editor.font->descent + 5.0f;
  select_vertico_candidate("vertico-count");
  invoke_vertico_key("C-f");
  assert(vertico.count == original_visible_count + 1);
  assert(fabsf(editor.panels[PANEL_TOP].size -
               (40.0f + row_height * (float)vertico.count)) < 0.01f);
  assert(live_numeric_value("vertico-count") == original_visible_count + 1);
  invoke_vertico_key("C-b");
  assert(vertico.count == original_visible_count);
  assert(live_numeric_value("vertico-count") == original_visible_count);

  const double original_bool = live_numeric_value("vertico-resize-fixelwise");
  select_vertico_candidate("vertico-resize-fixelwise");
  assert(vertico.filtered[vertico_selection_index()].variable_kind ==
         VERTICO_VARIABLE_BOOL);
  invoke_vertico_key("C-f");
  assert(live_numeric_value("vertico-resize-fixelwise") != original_bool);
  invoke_vertico_key("C-b");
  assert(live_numeric_value("vertico-resize-fixelwise") == original_bool);

  select_vertico_candidate("vertico-test-float");
  invoke_vertico_key("C-f");
  RuntimeValue *floating = NULL;
  assert(monad_live_evaluator_binding_value(obs_monad_engine()->live_evaluator,
                                            "vertico-test-float", &floating));
  assert(floating && floating->type == RT_FLOAT &&
         fabs(floating->data.float_val - 2.5) < 0.000001);
  rt_value_free(floating);
  invoke_vertico_key("C-b");
  floating = NULL;
  assert(monad_live_evaluator_binding_value(obs_monad_engine()->live_evaluator,
                                            "vertico-test-float", &floating));
  assert(floating && floating->type == RT_FLOAT &&
         fabs(floating->data.float_val - 1.5) < 0.000001);
  rt_value_free(floating);

  select_vertico_candidate("vertico-test-text");
  vertico_select();
  assert(vertico.variable_edit_mode);
  assert(strcmp(vertico.variable_edit.text, "before") == 0);
  invoke_vertico_key("C-b");
  vertico_insert_char('!');
  vertico_select();
  assert(!vertico.variable_edit_mode);
  char text_value[VERTICO_INPUT_BUFFER_SIZE];
  assert(obs_monad_live_editor_variable_string_read(
      "vertico-test-text", text_value, sizeof(text_value)));
  assert(strcmp(text_value, "befor!e") == 0);

  select_vertico_candidate("vertico-test-text");
  vertico_select();
  assert(vertico.variable_edit_mode);
  vertico_insert_char('?');
  vertico_quit();
  assert(vertico.is_active && !vertico.variable_edit_mode);
  assert(obs_monad_live_editor_variable_string_read(
      "vertico-test-text", text_value, sizeof(text_value)));
  assert(strcmp(text_value, "befor!e") == 0);
  vertico_quit();
  vertico_clear_candidates();
}

static void click_editor_point(GLFWwindow *window, ObsWindow *surface, double x,
                               double y, int mods) {
  if (window) {
    glfwSetCursorPos(window, x, y);
    internal_cursor_position_callback(window, x, y);
    internal_mouse_button_callback(window, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS,
                                   mods);
  } else {
    editor_mouse_move(x, y);
    editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, mods);
  }
  if (window)
    draw_editor_frame(surface);
  if (window)
    internal_mouse_button_callback(window, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE,
                                   mods);
  else
    editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, mods);
}

static bool project_test_vertex(Mesh *mesh, const Vertex *vertex, double *x,
                                double *y) {
  mat4 view_projection;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, view_projection);
  vec4 local = {vertex->pos[0], vertex->pos[1], vertex->pos[2], 1.0f};
  vec4 world, clip;
  glm_mat4_mulv(mesh->model, local, world);
  glm_mat4_mulv(view_projection, world, clip);
  if (clip[3] <= 0.0f)
    return false;
  float viewport_x = 0.0f;
  float viewport_y = 0.0f;
  float viewport_width = (float)context.drawExtent.width;
  float viewport_height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&viewport_x, &viewport_y,
                                           &viewport_width, &viewport_height);
  *x = viewport_x + (clip[0] / clip[3] * 0.5f + 0.5f) * viewport_width;
  *y = context.drawExtent.height - viewport_y - viewport_height +
       (0.5f - clip[1] / clip[3] * 0.5f) * viewport_height;
  return true;
}

static void test_edit_selection_translation(GLFWwindow *window, Mesh *mesh,
                                            double x, double y) {
  (void)window;
  const size_t bytes = (size_t)mesh->vertexCount * sizeof(Vertex);
  Vertex *before = malloc(bytes);
  Vertex *after = malloc(bytes);
  assert(before && after);
  assert(megaBufferReadbackRange(
      &context, context.megaVertexBuffer,
      (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex), bytes, before));
  assert(editor_transform_begin(EDITOR_TRANSFORM_TRANSLATE));
  editor_mouse_move(x + 32.0, y - 7.0);
  editor_update();
  assert(megaBufferReadbackRange(
      &context, context.megaVertexBuffer,
      (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex), bytes, after));
  bool moved = false;
  for (uint32_t i = 0; i < mesh->vertexCount; ++i)
    moved |= memcmp(before[i].pos, after[i].pos, sizeof(vec3)) != 0;
  assert(moved);
  assert(keychord_process_key_with_stack(GLFW_KEY_ESCAPE, GLFW_PRESS, 0));
  editor_update();
  assert(megaBufferReadbackRange(
      &context, context.megaVertexBuffer,
      (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex), bytes, after));
  for (uint32_t i = 0; i < mesh->vertexCount; ++i)
    assert(memcmp(before[i].pos, after[i].pos, sizeof(vec3)) == 0);
  free(before);
  free(after);
}

static void test_repeated_edit_transform_commits(double x, double y) {
  for (int transform = 0; transform < 2; ++transform) {
    const uint64_t revision = scene->mesh_revision;
    assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS, 0));
    assert(editor_transform_active());
    editor_mouse_move(x + 24.0 + transform * 8.0, y - 9.0);
    editor_update();
    assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
    assert(!editor_transform_active() && editor_mesh_edit_mode_active());
    assert(scene->mesh_revision == revision + 1);
  }
}

static void test_edit_extrusion_cancel(Mesh *mesh) {
  const uint32_t vertex_count = mesh->vertexCount;
  const uint32_t index_count = mesh->indexCount;
  const uint32_t loose_edge_count = mesh->looseEdgeCount;
  editor_extrude_or_scale_action();
  assert(editor_transform_active());
  assert(mesh->vertexCount > vertex_count);
  assert(mesh->indexCount > index_count ||
         mesh->looseEdgeCount > loose_edge_count);
  assert(keychord_process_key_with_stack(GLFW_KEY_ESCAPE, GLFW_PRESS, 0));
  editor_update();
  assert(!editor_transform_active());
  assert(mesh->vertexCount == vertex_count);
  assert(mesh->indexCount == index_count);
  assert(mesh->looseEdgeCount == loose_edge_count);
}

static void test_mesh_edit_modes_and_extrusion(GLFWwindow *window,
                                               ObsWindow *surface,
                                               int mesh_index) {
  Mesh *mesh = &scene->meshes.items[mesh_index];
  Vertex *vertices = malloc((size_t)mesh->vertexCount * sizeof(*vertices));
  uint32_t *indices = mesh->indexCount
                          ? malloc((size_t)mesh->indexCount * sizeof(*indices))
                          : NULL;
  assert(vertices && (!mesh->indexCount || indices));
  assert(megaBufferReadbackRange(
      &context, context.megaVertexBuffer,
      (VkDeviceSize)mesh->megaBaseVertex * sizeof(*vertices),
      (VkDeviceSize)mesh->vertexCount * sizeof(*vertices), vertices));
  if (mesh->indexCount)
    assert(megaBufferReadbackRange(
        &context, context.megaIndexBuffer,
        (VkDeviceSize)mesh->megaBaseIndex * sizeof(*indices),
        (VkDeviceSize)mesh->indexCount * sizeof(*indices), indices));
  else
    for (uint32_t i = 0; i < mesh->vertexCount; ++i)
      indices[i] = i;

  editor_toggle_mesh_edit_mode();
  assert(editor_mesh_edit_mode_active());
  assert(editor_mesh_edit_selection_mode() == 0);
  double px = 0.0, py = 0.0;
  uint32_t picked_vertex = 0;
  bool projected = false;
  for (uint32_t i = 0; i < mesh->vertexCount; ++i)
    if (project_test_vertex(mesh, &vertices[i], &px, &py)) {
      picked_vertex = i;
      projected = true;
      break;
    }
  assert(projected);
  click_editor_point(window, surface, px, py, 0);
  assert(editor_mesh_edit_selected_element_count() == 1);
  assert(gizmo_hit_mesh(px, py) == mesh_index);
  bool additive_selection_verified = false;
  for (uint32_t i = 0; i < mesh->vertexCount && !additive_selection_verified;
       ++i) {
    double candidate_x, candidate_y;
    if (!project_test_vertex(mesh, &vertices[i], &candidate_x, &candidate_y))
      continue;
    const double dx = candidate_x - px, dy = candidate_y - py;
    if (dx * dx + dy * dy <= 225.0)
      continue;
    click_editor_point(window, surface, candidate_x, candidate_y,
                       GLFW_MOD_SHIFT);
    if (editor_mesh_edit_selected_element_count() == 2) {
      additive_selection_verified = true;
      click_editor_point(window, surface, candidate_x, candidate_y,
                         GLFW_MOD_SHIFT);
      assert(editor_mesh_edit_selected_element_count() == 1);
      click_editor_point(window, surface, px, py, 0);
      assert(editor_mesh_edit_selected_element_count() == 1);
    } else if (editor_mesh_edit_selected_element_count() != 1) {
      click_editor_point(window, surface, candidate_x, candidate_y,
                         GLFW_MOD_SHIFT);
      assert(editor_mesh_edit_selected_element_count() == 1);
    }
  }
  assert(additive_selection_verified);

  editor_mesh_edit_edge_select_mode();
  assert(editor_mesh_edit_selection_mode() == 1);
  assert(editor_mesh_edit_selected_element_count() == 0);
  double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
  assert(project_test_vertex(mesh, &vertices[indices[0]], &ax, &ay));
  assert(project_test_vertex(mesh, &vertices[indices[1]], &bx, &by));
  click_editor_point(window, surface, (ax + bx) * 0.5, (ay + by) * 0.5, 0);
  assert(editor_mesh_edit_selected_element_count() == 1);

  editor_mesh_edit_face_select_mode();
  assert(editor_mesh_edit_selection_mode() == 2);
  assert(editor_mesh_edit_selected_element_count() == 0);
  const uint32_t ia = indices[0], ib = indices[1], ic = indices[2];
  assert(project_test_vertex(mesh, &vertices[ia], &ax, &ay));
  assert(project_test_vertex(mesh, &vertices[ib], &bx, &by));
  double cx = 0.0, cy = 0.0;
  assert(project_test_vertex(mesh, &vertices[ic], &cx, &cy));
  click_editor_point(window, surface, (ax + bx + cx) / 3.0,
                     (ay + by + cy) / 3.0, 0);
  assert(editor_mesh_edit_selected_element_count() == 1);
  test_edit_extrusion_cancel(mesh);
  test_edit_selection_translation(window, mesh, (ax + bx + cx) / 3.0,
                                  (ay + by + cy) / 3.0);
  editor_mesh_edit_vertex_select_mode();
  assert(editor_mesh_edit_selected_element_count() > 0);
  test_edit_selection_translation(window, mesh, px, py);
  test_repeated_edit_transform_commits(px, py);
  editor_mesh_edit_edge_select_mode();
  assert(editor_mesh_edit_selected_element_count() > 0);
  test_edit_extrusion_cancel(mesh);
  test_edit_selection_translation(window, mesh, (ax + bx) * 0.5,
                                  (ay + by) * 0.5);
  editor_mesh_edit_face_select_mode();
  editor_mesh_edit_vertex_select_mode();

  const uint32_t original_vertex_count = mesh->vertexCount;
  const uint32_t original_index_count = mesh->indexCount;
  const uint32_t original_loose_edge_count = mesh->looseEdgeCount;
  editor_extrude_or_scale_action();
  assert(editor_transform_active());
  assert(mesh->vertexCount == original_vertex_count + 3);
  assert(mesh->indexCount == original_index_count);
  assert(mesh->looseEdgeCount == original_loose_edge_count + 3);
  assert(keychord_process_key_with_stack(GLFW_KEY_ESCAPE, GLFW_PRESS, 0));
  assert(!editor_transform_active());
  assert(mesh->vertexCount == original_vertex_count);
  assert(mesh->indexCount == original_index_count);
  assert(mesh->looseEdgeCount == original_loose_edge_count);
  editor_update();

  editor_mesh_edit_face_select_mode();
  assert(editor_mesh_edit_selected_element_count() == 1);
  editor_mesh_edit_vertex_select_mode();
  assert(editor_mesh_edit_selected_element_count() == 3);
  editor_extrude_or_scale_action();
  assert(editor_transform_active());
  assert(mesh->vertexCount == original_vertex_count + 3);
  assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
  assert(!editor_transform_active());
  assert(mesh->vertexCount == original_vertex_count + 3);
  assert(mesh->looseEdgeCount == original_loose_edge_count + 3);
  editor_toggle_mesh_edit_mode();
  assert(!editor_mesh_edit_mode_active());
  assert(editor_mesh_edit_undo() == EDITOR_MESH_EDIT_UNDO_OK);
  assert(mesh->vertexCount == original_vertex_count);
  assert(mesh->indexCount == original_index_count);
  assert(mesh->looseEdgeCount == original_loose_edge_count);
  free(vertices);
  free(indices);
  (void)picked_vertex;
}

static void test_message_click_copies_text(void) {
  Panel saved_panels[PANEL_COUNT];
  memcpy(saved_panels, editor.panels, sizeof(saved_panels));
  for (int i = 0; i < PANEL_COUNT; ++i) {
    editor.panels[i].open = false;
    editor.panels[i].t = 0.0f;
    editor.panels[i].target_t = 0.0f;
  }

  GLFWwindow *saved_window = context.primary->window;
  bool temporary_window = false;
  if (!saved_window) {
    if (glfwInit() != GLFW_TRUE) {
      memcpy(editor.panels, saved_panels, sizeof(saved_panels));
      puts("Toast clipboard interaction SKIP: GLFW initialization unavailable");
      return;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    saved_window = glfwCreateWindow(32, 32, "clipboard regression", NULL, NULL);
    if (!saved_window) {
      memcpy(editor.panels, saved_panels, sizeof(saved_panels));
      puts("Toast clipboard interaction SKIP: native window unavailable");
      return;
    }
    context.primary->window = saved_window;
    temporary_window = true;
  }

  const char *expected = "Clipboard toast regression payload";
  message(MSG_INFO, expected);
  for (int i = 0; i < 12; ++i) {
    editor.last_time = glfwGetTime() - 0.05;
    editor_update();
  }

  bool clicked = false;
  const int height = (int)context.drawExtent.height;
  for (int y = 0; y < height && !clicked; ++y) {
    editor_mouse_move(24.0, y);
    if (editor_wants_mouse()) {
      editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
      editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
      clicked = true;
    }
  }
  assert(clicked);
  const char *clipboard = getClipboardString();
  if (clipboard) {
    assert(strcmp(clipboard, expected) == 0);
  } else {
    puts("Toast clipboard integration SKIP: native clipboard unavailable");
  }

  if (temporary_window) {
    context.primary->window = NULL;
    glfwDestroyWindow(saved_window);
  }
  memcpy(editor.panels, saved_panels, sizeof(saved_panels));
}

static unsigned char *read_pixels(const char *path) {
  FILE *file = fopen(path, "rb");
  assert(file);
  unsigned char *pixels = malloc(256 * 256 * 4);
  assert(pixels);
  assert(fread(pixels, 4, 256 * 256, file) == 256 * 256);
  assert(fgetc(file) == EOF);
  fclose(file);
  return pixels;
}

static size_t count_magenta_pixels(const unsigned char *pixels, uint32_t width,
                                   uint32_t y_start, uint32_t y_end) {
  size_t count = 0;
  for (uint32_t y = y_start; y < y_end; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const unsigned char *pixel = &pixels[((size_t)y * width + x) * 4];
      if (pixel[0] > 150 && pixel[1] < 100 && pixel[2] > 150)
        ++count;
    }
  }
  return count;
}

static bool has_2d_quad(float x, float y, float width, float height) {
  for (uint32_t first = 0; first + 6 <= vertexCount2D; first += 6) {
    float min_x = vertices2D[first].pos[0];
    float max_x = min_x;
    float min_y = vertices2D[first].pos[1];
    float max_y = min_y;
    for (uint32_t i = 1; i < 6; ++i) {
      const Vertex2D *vertex = &vertices2D[first + i];
      if (vertex->textureIndex != vertices2D[first].textureIndex)
        break;
      min_x = fminf(min_x, vertex->pos[0]);
      max_x = fmaxf(max_x, vertex->pos[0]);
      min_y = fminf(min_y, vertex->pos[1]);
      max_y = fmaxf(max_y, vertex->pos[1]);
    }
    if (fabsf(min_x - x) < 0.01f && fabsf(min_y - y) < 0.01f &&
        fabsf(max_x - (x + width)) < 0.01f &&
        fabsf(max_y - (y + height)) < 0.01f)
      return true;
  }
  return false;
}

int main(int argc, char **argv) {
  bool windows = argc == 2 && strcmp(argv[1], "--windows") == 0;
  if (windows) {
    /* X11 supports deterministic pointer warps; Wayland deliberately
     * forbids them, so synthetic native mouse tests use Xwayland. */
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    assert(setenv("OBSIDIAN_MONAD_INIT", "tests/native/monad-window-smoke.mon",
                  1) == 0);
    assert(initWindow(640, 480, "Obsidian frame regression"));
  } else {
    obs_set_editor_enabled(true);
    assert(obs_headless_init(256, 256, true));
    init_free_type();
    keymap_init(&keymap);
    initThemes();
    ease_init();
    editor_init();
    gizmo_init();
    vertico_init();
    add_menu_init();
    assert(obs_register_editor_commands());
    assert(obs_monad_engine_start());
    obs_monad_engine_boot_from_environment();
  }
  ObsMonadReloadReport report = {0};
  obs_monad_engine_reload_report(&report);
  if (report.state != OBS_MONAD_RELOAD_SUCCEEDED)
    fprintf(stderr, "Monad smoke boot failed: %s\n", report.message);
  assert(report.state == OBS_MONAD_RELOAD_SUCCEEDED);
  bool other_window_is_interactive = false;
  for (size_t i = 0; i < obs_monad_interactive_command_count(); ++i) {
    const ObsInteractiveCommand *command = obs_monad_interactive_command_at(i);
    if (command && strcmp(command->name, "other-window") == 0) {
      assert(strcmp(command->interactive_spec, "p") == 0);
      other_window_is_interactive = true;
      break;
    }
  }
  assert(other_window_is_interactive);
  if (access("./assets", R_OK | X_OK) != 0) {
    assert(strcmp(editor.file_manager.current_path, ".") == 0);
    assert(editor.file_manager.item_count > 0);
  }
  if (!windows) {
    ObsMonadCompletionContext completion = {0};
    float before = 0.0f, after = 0.0f, other_context = 0.0f;
    float cancelled = 0.0f;
    assert(obs_monad_live_editor_completion_begin("history-contract", "alpha",
                                                  &completion));
    assert(
        obs_monad_live_editor_completion_score(&completion, "alpha", &before));
    obs_monad_live_editor_completion_end(&completion);
    assert(obs_monad_live_editor_completion_begin("history-contract", "alpha",
                                                  &completion));
    assert(obs_monad_live_editor_completion_score(&completion, "alpha",
                                                  &cancelled));
    obs_monad_live_editor_completion_end(&completion);
    assert(cancelled == before);
    assert(
        obs_monad_live_editor_completion_record("history-contract", "alpha"));
    assert(obs_monad_live_editor_completion_begin("history-contract", "alpha",
                                                  &completion));
    assert(
        obs_monad_live_editor_completion_score(&completion, "alpha", &after));
    obs_monad_live_editor_completion_end(&completion);
    assert(after > before);
    assert(obs_monad_live_editor_completion_begin("other-contract", "alpha",
                                                  &completion));
    assert(obs_monad_live_editor_completion_score(&completion, "alpha",
                                                  &other_context));
    obs_monad_live_editor_completion_end(&completion);
    assert(other_context == before);
    float older_pick = 0.0f, newer_pick = 0.0f, unmatched = 0.0f;
    assert(obs_monad_live_editor_completion_record("history-order-contract",
                                                   "alpha"));
    assert(obs_monad_live_editor_completion_record("history-order-contract",
                                                   "alphabet"));
    assert(obs_monad_live_editor_completion_begin("history-order-contract",
                                                  "alpha", &completion));
    assert(obs_monad_live_editor_completion_score(&completion, "alpha",
                                                  &older_pick));
    assert(obs_monad_live_editor_completion_score(&completion, "alphabet",
                                                  &newer_pick));
    assert(obs_monad_live_editor_completion_score(&completion, "omega",
                                                  &unmatched));
    obs_monad_live_editor_completion_end(&completion);
    assert(newer_pick > older_pick);
    assert(unmatched <= 0.0f);
    assert(obs_monad_live_editor_completion_record("history-order-contract",
                                                   "alpha"));
    assert(obs_monad_live_editor_completion_begin("history-order-contract",
                                                  "alpha", &completion));
    assert(obs_monad_live_editor_completion_score(&completion, "alpha",
                                                  &older_pick));
    assert(obs_monad_live_editor_completion_score(&completion, "alphabet",
                                                  &newer_pick));
    obs_monad_live_editor_completion_end(&completion);
    assert(older_pick > newer_pick);
    puts(
        "Monad Vertico accepted completion history and context isolation PASS");
  }
  if (!windows)
    test_vertico_variable_controls();
  {
    ObsMonadFilesystemActivation activation;
    assert(
        obs_monad_live_editor_filesystem_activation(".obj", true, &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW);
    assert(obs_monad_live_editor_filesystem_activation(".gltf", true,
                                                       &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW);
    assert(
        obs_monad_live_editor_filesystem_activation(".scn", true, &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW);
    assert(
        obs_monad_live_editor_filesystem_activation(".glb", true, &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW);
    static const char *const image_extensions[] = {
        ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".hdr", ".exr"};
    for (size_t i = 0;
         i < sizeof(image_extensions) / sizeof(image_extensions[0]); ++i) {
      assert(obs_monad_live_editor_filesystem_activation(image_extensions[i],
                                                         true, &activation));
      assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_IMAGE_PREVIEW);
    }
    assert(
        obs_monad_live_editor_filesystem_activation(".mon", true, &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_TEXT);
    assert(obs_monad_live_editor_filesystem_activation(".obj", false,
                                                       &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_NONE);
    assert(obs_monad_live_editor_filesystem_activation("", true, &activation));
    assert(activation == OBS_MONAD_FILESYSTEM_ACTIVATE_NONE);
    bool is_double_click = false;
    assert(obs_monad_live_editor_filesystem_double_click(4, 4, 1.0, 1.299,
                                                         &is_double_click));
    assert(is_double_click);
    assert(obs_monad_live_editor_filesystem_double_click(4, 4, 1.0, 1.301,
                                                         &is_double_click));
    assert(!is_double_click);
    assert(obs_monad_live_editor_filesystem_double_click(4, 5, 1.0, 1.1,
                                                         &is_double_click));
    assert(!is_double_click);
    puts("Monad filesystem activation and double-click policies PASS");
  }
  assert(obs_scene_buffers_init(scene, "Primary", NULL));
  if (!windows)
    test_scene_camera_roundtrip();
  assert(obs_editor_frames_init(context.primary));
  test_scene_navigation_and_drop();
  if (!windows)
    test_scene_buffer_key_dispatch();
  if (!windows) {
    Panel original_left_panel = editor.panels[PANEL_LEFT];
    editor.panels[PANEL_LEFT].open = true;
    editor.panels[PANEL_LEFT].t = 1.0f;
    editor.panels[PANEL_LEFT].target_t = 1.0f;
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(has_2d_quad(0.0f, 0.0f, editor.panels[PANEL_LEFT].size,
                       (float)context.drawExtent.height));
    assert(obs_editor_frame_split_window_below());
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(context.renderViewCount == 2);
    assert(context.renderViews[0].selected && !context.renderViews[1].selected);
    assert(context.renderViews[0].width == context.drawExtent.width);
    assert(context.renderViews[1].width == context.drawExtent.width);
    ObsMonadModelineSettings modeline_settings;
    obs_monad_live_editor_modeline_settings(&modeline_settings);
    assert(context.renderViews[0].y > context.renderViews[1].y);
    assert(fabsf(context.renderViews[0].height - context.renderViews[1].height -
                 (float)modeline_settings.height) < 0.01f);
    assert(context.renderViews[0].height > 0.0f &&
           context.renderViews[1].height > 0.0f);
    assert(has_2d_quad(0.0f, 0.0f, editor.panels[PANEL_LEFT].size,
                       (float)context.drawExtent.height));
    assert(obs_editor_frame_workspace_current() == 1);
    assert(!obs_editor_frame_workspace_switch(0));
    assert(!obs_editor_frame_workspace_switch(10));
    assert(obs_editor_frame_workspace_switch(2));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_editor_frame_delete_window());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_workspace_switch(1));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_editor_frame_workspace_last());
    assert(obs_editor_frame_workspace_current() == 2);
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_workspace_switch(1));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_editor_frame_monocle_toggle());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_monocle_cycle(1));
    assert(obs_editor_frame_workspace_switch(3));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_monocle_toggle());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_editor_frame_delete_window());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_split_window_right());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_editor_frame_monocle_toggle());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_workspace_switch(1));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_monocle_toggle());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(context.renderViewCount == 2);
    assert(context.renderViews[0].x == 0.0f);
    assert(context.renderViews[1].x == 0.0f);
    assert(context.renderViews[0].y > context.renderViews[1].y);
    assert(obs_editor_frame_workspace_switch(3));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_editor_frame_monocle_toggle());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(context.renderViewCount == 2);
    assert(context.renderViews[0].y == context.renderViews[1].y);
    assert(context.renderViews[1].x > context.renderViews[0].x);
    assert(obs_editor_frame_workspace_switch(1));
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 2);
    editor.panels[PANEL_LEFT].open = false;
    editor.panels[PANEL_LEFT].t = 0.0f;
    editor.panels[PANEL_LEFT].target_t = 0.0f;
    assert(obs_headless_render_raw("build/tests/split-lines-before.rgba",
                                   draw_headless_editor_frame, NULL));
    unsigned char *split_before =
        read_pixels("build/tests/split-lines-before.rgba");
    assert(obs_headless_render_raw("build/tests/split-lines-after.rgba",
                                   draw_split_axes_frame, NULL));
    unsigned char *split_after =
        read_pixels("build/tests/split-lines-after.rgba");
    for (size_t view = 0; view < 2; ++view) {
      const uint32_t y_start = (uint32_t)context.renderViews[view].y;
      const uint32_t y_end = (uint32_t)(context.renderViews[view].y +
                                        context.renderViews[view].height);
      assert(count_magenta_pixels(split_after, context.drawExtent.width,
                                  y_start, y_end) >
             count_magenta_pixels(split_before, context.drawExtent.width,
                                  y_start, y_end));
    }
    free(split_before);
    free(split_after);
    puts("Headless split view: world-space line overlays render in every "
         "scene viewport PASS");
    editor.panels[PANEL_LEFT].open = true;
    editor.panels[PANEL_LEFT].t = 1.0f;
    editor.panels[PANEL_LEFT].target_t = 1.0f;
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(has_2d_quad(0.0f, 0.0f, editor.panels[PANEL_LEFT].size,
                       (float)context.drawExtent.height));
    const size_t selected_view = context.renderViews[0].selected ? 0u : 1u;
    assert(fabsf(camera.aspect_ratio -
                 context.renderViews[selected_view].width /
                     context.renderViews[selected_view].height) < 0.0001f);
    assert(obs_editor_frame_delete_other_windows());
    assert(obs_editor_frame_window_count(obs_editor_frame_current()) == 1);
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(context.renderViewCount == 1);
    const float single_view_aspect =
        context.renderViews[0].width / context.renderViews[0].height;
    assert(fabsf(camera.aspect_ratio - single_view_aspect) < 0.0001f);
    assert(has_2d_quad(0.0f, 0.0f, editor.panels[PANEL_LEFT].size,
                       (float)context.drawExtent.height));
    editor.panels[PANEL_LEFT] = original_left_panel;
    const int previous_hierarchy_selection = editor.hierarchy.selected_index;
    editor.hierarchy.selected_index = 1;
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(fabsf(camera.aspect_ratio -
                 context.renderViews[0].width / context.renderViews[0].height) <
           0.0001f);
    editor.hierarchy.selected_index = previous_hierarchy_selection;
    obs_editor_frames_shutdown();
  }
  if (windows) {
    const double center_x = context.drawExtent.width * 0.5;
    const double top_y = context.drawExtent.height * 0.2;
    const double bottom_y = context.drawExtent.height * 0.8;
    vec3 top_origin, top_direction, bottom_origin, bottom_direction;
    assert(gizmo_screen_ray(center_x, top_y, top_origin, top_direction));
    assert(
        gizmo_screen_ray(center_x, bottom_y, bottom_origin, bottom_direction));
    assert(glm_vec3_dot(top_direction, camera.up) >
           glm_vec3_dot(bottom_direction, camera.up));
    ObsEditorFrame *primary = obs_editor_frame_current();
    cube((vec3){0, 0, 0}, 2, RED);
    inspector_select_mesh(0);
    assert(obs_editor_frame_window_count(primary) == 1);
    ObsFrameProfile unsplit_profile = {0};
    ObsFrameProfile split_profile = {0};
    obs_frame_profile_enable(true);
    draw_editor_frame(obs_editor_frame_window(primary));
    obs_frame_profile_get(&unsplit_profile);
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_2, GLFW_PRESS, 0));
    assert(obs_editor_frame_window_count(primary) == 2);
    draw_editor_frame(obs_editor_frame_window(primary));
    assert(context.renderViewCount == 2);
    assert(context.renderViews[0].selected && !context.renderViews[1].selected);
    assert(context.renderViews[0].width > 0.0f &&
           context.renderViews[1].width > 0.0f);
    const float first_x = camera.position[0];
    const float first_y = camera.position[1];
    camera.position[0] += 2.0f;
    camera_update(&camera);
    assert(obs_editor_frame_select_window_at(
        (float)context.drawExtent.width * 0.5f,
        (float)context.drawExtent.height * 0.8f));
    assert(fabsf(camera.position[0] - first_x) < 0.0001f);
    camera.position[1] += 3.0f;
    camera_update(&camera);
    assert(obs_editor_frame_select_window_at(
        (float)context.drawExtent.width * 0.5f,
        (float)context.drawExtent.height * 0.2f));
    assert(fabsf(camera.position[0] - (first_x + 2.0f)) < 0.0001f);
    assert(fabsf(camera.position[1] - first_y) < 0.0001f);
    draw_editor_frame(obs_editor_frame_window(primary));
    assert(context.renderViews[0].selected && !context.renderViews[1].selected);
    assert(fabsf(context.renderViews[0].position[0] -
                 context.renderViews[1].position[0]) > 1.0f);
    obs_frame_profile_get(&split_profile);
    obs_frame_profile_enable(false);
    assert(split_profile.vertex2d_count > unsplit_profile.vertex2d_count);
    assert(
        keychord_process_key_with_stack(GLFW_KEY_2, GLFW_PRESS, GLFW_MOD_ALT));
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_O, GLFW_PRESS, 0));
    draw_editor_frame(obs_editor_frame_window(primary));
    assert(context.renderViews[0].selected);
    assert(keychord_process_key_with_stack(GLFW_KEY_MINUS, GLFW_PRESS,
                                           GLFW_MOD_ALT));
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_O, GLFW_PRESS, 0));
    draw_editor_frame(obs_editor_frame_window(primary));
    assert(!context.renderViews[0].selected);
    assert(
        keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, GLFW_MOD_ALT));
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_O, GLFW_PRESS, 0));
    draw_editor_frame(obs_editor_frame_window(primary));
    assert(context.renderViews[0].selected);
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_O, GLFW_PRESS, 0));
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
    assert(obs_editor_frame_window_count(primary) == 1);
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_3, GLFW_PRESS, 0));
    assert(obs_editor_frame_window_count(primary) == 2);
    assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS,
                                           GLFW_MOD_CONTROL));
    assert(keychord_process_key_with_stack(GLFW_KEY_1, GLFW_PRESS, 0));
    assert(obs_editor_frame_window_count(primary) == 1);
    draw_editor_frame(obs_editor_frame_window(primary));
    ObsRenderView collapsed_view;
    assert(obs_editor_frames_collect_render_views(&collapsed_view, 1) == 1);
    assert(collapsed_view.selected &&
           fabsf(collapsed_view.width - context.drawExtent.width) < 0.0001f);
    assert(fabsf(camera.aspect_ratio -
                 collapsed_view.width / collapsed_view.height) < 0.0001f);
    puts("C-x 2/3 split, C-x o selection, C-x 0/1 collapse and split modelines "
         "PASS");
    GLFWwindow *native = context.window;
    int logical_width = context.drawExtent.width;
    int logical_height = context.drawExtent.height;
    if (native)
      glfwGetWindowSize(native, &logical_width, &logical_height);
    KeyChordBinding *snap_cursor = keychord_find_binding(&keymap, "M-d");
    assert(snap_cursor && snap_cursor->managed_monad);
    if (native) {
      Mesh *selected_mesh = &scene->meshes.items[0];
      vec4 local_center = {
          (selected_mesh->aabbMin[0] + selected_mesh->aabbMax[0]) * 0.5f,
          (selected_mesh->aabbMin[1] + selected_mesh->aabbMax[1]) * 0.5f,
          (selected_mesh->aabbMin[2] + selected_mesh->aabbMax[2]) * 0.5f, 1.0f};
      vec4 world_center;
      glm_mat4_mulv(selected_mesh->model, local_center, world_center);
      mat4 view_projection;
      glm_mat4_mul(camera.projection_matrix, camera.view_matrix,
                   view_projection);
      vec4 clip;
      glm_mat4_mulv(view_projection, world_center, clip);
      assert(clip[3] > 0.0f);
      float viewport_x = 0.0f;
      float viewport_y = 0.0f;
      float viewport_width = (float)context.drawExtent.width;
      float viewport_height = (float)context.drawExtent.height;
      (void)obs_editor_frame_selected_viewport(
          &viewport_x, &viewport_y, &viewport_width, &viewport_height);
      const double expected_x =
          (viewport_x + (clip[0] / clip[3] * 0.5 + 0.5) * viewport_width) *
          (double)logical_width / context.drawExtent.width;
      const double expected_y =
          (viewport_y + (0.5 - clip[1] / clip[3] * 0.5) * viewport_height) *
          (double)logical_height / context.drawExtent.height;
      assert(keychord_process_key_with_stack(GLFW_KEY_D, GLFW_PRESS,
                                             GLFW_MOD_ALT));
      double snapped_x = 0.0, snapped_y = 0.0;
      glfwGetCursorPos(native, &snapped_x, &snapped_y);
      assert(fabs(snapped_x - expected_x) < 1.0);
      assert(fabs(snapped_y - expected_y) < 1.0);
    } else {
      puts("SKIP M-d cursor warping: no GLFW window in headless editor test");
    }
    const double pointer_x = logical_width * 0.5;
    const double pointer_y = logical_height * 0.5;
    if (native) {
      glfwSetCursorPos(native, pointer_x, pointer_y);
      internal_cursor_position_callback(native, pointer_x, pointer_y);
    }
    draw_editor_frame(obs_editor_frame_window(primary));
    gizmo.mode = GIZMO_MODE_ROTATE;
    const double logical_center_x = logical_width * 0.5;
    const double logical_center_y = logical_height * 0.5;
    const double framebuffer_scale_y =
        context.drawExtent.height / (double)logical_height;
    const double rotation_hover_offset = 36.0 / framebuffer_scale_y;
    gizmo_mouse_move(logical_center_x,
                     logical_center_y - rotation_hover_offset);
    assert(gizmo.hovered == GIZMO_PART_SPHERE);
    gizmo_mouse_move(logical_center_x,
                     logical_center_y + rotation_hover_offset);
    assert(gizmo.hovered == GIZMO_PART_SPHERE);
    gizmo.mode = GIZMO_MODE_TRANSLATE;
    if (native) {
      glfwPollEvents();
      glfwFocusWindow(native);
      usleep(50000);
      glfwPollEvents();
      glfwSetCursorPos(native, 420, 240);
      internal_cursor_position_callback(native, 420, 240);
      KeyChordBinding *open_color = keychord_find_binding(&keymap, "c");
      assert(open_color && open_color->managed_monad);
      keychord_invoke_binding(open_color);
      ColorPickerState *picker = editor_color_picker();
      assert(picker->visible);
      float cx = ui_window_content_x(&picker->window) + picker->radius;
      float cy = ui_window_content_y(&picker->window) +
                 picker->window.content_h - picker->radius;
      double px = cx;
      double py = context.drawExtent.height - (cy + picker->radius * 0.88f);
      glfwSetCursorPos(native, px, py);
      internal_cursor_position_callback(native, px, py);
      internal_mouse_button_callback(native, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS,
                                     0);
      assert(picker->drag == CP_DRAG_HUE);
      assert(scene->meshes.items[0].baseColorFactor[1] > 0.8f);
      internal_mouse_button_callback(native, GLFW_MOUSE_BUTTON_LEFT,
                                     GLFW_RELEASE, 0);
      assert(picker->drag == CP_DRAG_NONE);
      float close_x = ui_window_panel_x(&picker->window) +
                      ui_window_panel_w(&picker->window) - UI_PANEL_PAD - 6;
      float close_y = context.drawExtent.height -
                      (ui_window_panel_y(&picker->window) +
                       ui_window_panel_h(&picker->window) - UI_TITLE_H * 0.5f);
      glfwSetCursorPos(native, close_x, close_y);
      internal_cursor_position_callback(native, close_x, close_y);
      internal_mouse_button_callback(native, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS,
                                     0);
      assert(picker->window.closing);
      keychord_invoke_binding(open_color);
      KeyChordBinding *cancel = keychord_find_binding(&keymap, "C-g");
      assert(cancel && cancel->managed_monad);
      keychord_invoke_binding(cancel);
      assert(picker->window.closing && picker->target_color == NULL);
      puts("Actual GLFW color-picker hue click/release, close button and Monad "
           "C-g PASS");
      for (unsigned i = 0; i < 30 && picker->visible; ++i) {
        draw_editor_frame(obs_editor_frame_window(primary));
        usleep(20000);
      }
      assert(!picker->visible);
    } else {
      puts("SKIP GLFW color-picker mouse path: no GLFW window in headless "
           "editor "
           "test");
    }
    assert(obs_monad_engine_start());
    bool tree_expanded = false;
    assert(obs_monad_live_editor_filesystem_tree_command("clear", "",
                                                         &tree_expanded));

    char tree_root[] = "/tmp/obsidian-tree-XXXXXX";
    assert(mkdtemp(tree_root));
    assert(obs_monad_live_editor_filesystem_tree_command("toggle", tree_root,
                                                         &tree_expanded));
    assert(tree_expanded);
    assert(obs_monad_live_editor_filesystem_tree_command("contains", tree_root,
                                                         &tree_expanded));
    assert(tree_expanded);
    assert(obs_monad_live_editor_filesystem_tree_command("toggle", tree_root,
                                                         &tree_expanded));
    assert(!tree_expanded);
    assert(obs_monad_live_editor_filesystem_tree_command("contains", tree_root,
                                                         &tree_expanded));
    assert(!tree_expanded);
    char child_dir[256], child_file[256];
    snprintf(child_dir, sizeof(child_dir), "%s/child", tree_root);
    snprintf(child_file, sizeof(child_file), "%s/child/item.txt", tree_root);
    assert(mkdir(child_dir, 0700) == 0);
    FILE *tree_file = fopen(child_file, "wb");
    assert(tree_file);
    assert(fputs("tree activation\n", tree_file) >= 0);
    assert(fclose(tree_file) == 0);
    assert(file_manager_navigate(tree_root));
    assert(editor.file_manager.item_count == 1);
    assert(editor.file_manager.items[0].type == FILE_ITEM_DIR);
    editor.panels[PANEL_RIGHT].open = true;
    editor.panels[PANEL_RIGHT].t = 1.0f;
    editor.panels[PANEL_RIGHT].target_t = 1.0f;
    editor.fs_collapsed = false;
    editor.inspector_fs_split = 0.5f;
    ObsWindow *primary_surface = obs_editor_frame_window(primary);
    draw_editor_frame(primary_surface);
    const float panel_cx = (float)context.drawExtent.width -
                           editor.panels[PANEL_RIGHT].size + 14.0f;
    const float content_height =
        (float)context.drawExtent.height - 32.0f - 14.0f;
    const float first_row_y =
        14.0f + content_height * 0.5f - 32.0f - 14.0f -
        (editor.font->ascent - editor.font->descent + 11.0f) * 0.5f;
    click_editor_point(native, primary_surface, panel_cx + 2.0f,
                       context.drawExtent.height - first_row_y, 0);
    assert(editor.file_manager.item_count == 2);
    assert(editor.file_manager.items[0].expanded);
    const float child_row_y =
        first_row_y - (editor.font->ascent - editor.font->descent + 11.0f);
    internal_key_callback(primary_surface->window, GLFW_KEY_S, 0, GLFW_PRESS,
                          GLFW_MOD_CONTROL);
    assert(editor_text_input_is_active());
    click_editor_point(native, primary_surface, panel_cx + 64.0f,
                       context.drawExtent.height - child_row_y, 0);
    assert(editor.file_manager.selected_index == 1);
    int64_t monad_selected = -1;
    assert(obs_monad_live_editor_filesystem_tree_selection(&monad_selected,
                                                           false));
    assert(monad_selected == 1);
    click_editor_point(native, primary_surface, panel_cx + 64.0f,
                       context.drawExtent.height - child_row_y, 0);
    assert(editor.panels[PANEL_BOTTOM].open);
    assert(!editor_text_input_is_active());
    text_editor_close();
    assert(unlink(child_file) == 0);
    assert(rmdir(child_dir) == 0);
    assert(rmdir(tree_root) == 0);
    puts("Actual GLFW filesystem tree expansion, selection and double-click "
         "activation PASS");

    assert(file_manager_navigate("tests/native"));
    assert(editor.file_manager.item_count > 0);
    editor.fs_collapsed = true;
    editor.fs_anim_t = 1.0f;
    GLFWwindow *primary_native = obs_editor_frame_window(primary)->window;
    internal_key_callback(primary_native, GLFW_KEY_S, 0, GLFW_PRESS,
                          GLFW_MOD_CONTROL);
    assert(editor_text_input_is_active());
    assert(!editor.fs_collapsed);
    internal_key_callback(primary_native, GLFW_KEY_Z, 0, GLFW_PRESS, 0);
    internal_key_callback(primary_native, GLFW_KEY_Z, 0, GLFW_PRESS, 0);
    assert(editor_text_input_is_active());
    assert(editor.file_manager.item_count > 0);
    obs_frame_profile_enable(true);
    draw_editor_frame(primary_surface);
    ObsFrameProfile search_tree_profile = {0};
    obs_frame_profile_get(&search_tree_profile);
    obs_frame_profile_enable(false);
    assert(search_tree_profile.vertex2d_count > 0);
    internal_key_callback(primary_native, GLFW_KEY_G, 0, GLFW_PRESS,
                          GLFW_MOD_CONTROL);
    assert(!editor_text_input_is_active());
    puts("Actual GLFW C-s search expands/renders file tree, "
         "typing and C-g cancellation PASS");

    assert(monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                          "(obsidian_window_smoke_open 0)"));
    ObsEditorFrame *monad_tool = obs_editor_frame_current();
    assert(monad_tool != primary);
    assert(obs_editor_frame_is_monad_window(monad_tool));
    assert(obs_editor_frame_is_2d_only(monad_tool));
    context.profileWorkCountersEnabled = true;
    obs_frame_profile_enable(true);
    draw_editor_frame(obs_editor_frame_window(monad_tool));
    ObsFrameProfile window_profile = {0};
    obs_frame_profile_get(&window_profile);
    assert(window_profile.vertex2d_count > 0);
    assert(live_window_smoke_integer("obsidian-window-smoke-draw-count") > 0);
    GLFWwindow *monad_native = obs_editor_frame_window(monad_tool)->window;
    internal_key_callback(monad_native, GLFW_KEY_A, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian-window-smoke-key-count") == 1);
    internal_mouse_button_callback(monad_native, GLFW_MOUSE_BUTTON_LEFT,
                                   GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian-window-smoke-mouse-count") == 1);
    internal_key_callback(obs_editor_frame_window(primary)->window,
                          GLFW_KEY_F13, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian-window-smoke-key-count") == 1);
    internal_key_callback(monad_native, GLFW_KEY_ESCAPE, 0, GLFW_PRESS, 0);
    assert(obs_editor_frame_is_closing(monad_tool));
    obs_frame_profile_enable(false);
    for (unsigned i = 0; i < 20 && obs_editor_frame_next(primary); ++i) {
      glfwPollEvents();
      obs_editor_frames_begin_iteration();
      obs_editor_frames_end_iteration();
      usleep(20000);
    }
    assert(obs_editor_frame_next(primary) == NULL);
    puts("Monad window API draw, focused keyboard/mouse input and close PASS");

    assert(monad_live_evaluator_run_quiet(obs_monad_engine()->live_evaluator,
                                          "(obsidian_widget_smoke_open 0)"));
    ObsEditorFrame *widget_frame = obs_editor_frame_current();
    assert(widget_frame != primary &&
           obs_editor_frame_is_monad_window(widget_frame));
    draw_editor_frame(obs_editor_frame_window(widget_frame));
    GLFWwindow *widget_native = obs_editor_frame_window(widget_frame)->window;
    internal_key_callback(widget_native, GLFW_KEY_UP, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_key_count") == 1);
    assert(live_window_smoke_integer("obsidian_widget_smoke_last_key") ==
           GLFW_KEY_UP);
    assert(live_window_smoke_integer("obsidian_widget_smoke_selected") == 0);
    internal_key_callback(widget_native, GLFW_KEY_UP, 0, GLFW_REPEAT, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_key_count") == 1);
    internal_key_callback(widget_native, GLFW_KEY_DOWN, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_key_count") == 2);
    assert(live_window_smoke_integer("obsidian_widget_smoke_selected") == 1);
    internal_key_callback(widget_native, GLFW_KEY_DOWN, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_selected") == 1);
    internal_key_callback(widget_native, GLFW_KEY_ENTER, 0, GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_key_count") == 4);
    assert(live_window_smoke_integer("obsidian_widget_smoke_last_key") ==
           GLFW_KEY_ENTER);
    assert(live_window_smoke_integer("obsidian_widget_smoke_candidate") == 42);
    assert(live_window_smoke_integer(
               "obsidian_widget_smoke_activation_count") == 1);
    assert(live_window_smoke_integer("obsidian_widget_smoke_last_action") ==
           42);
    glfwSetCursorPos(widget_native, 20.0, 20.0);
    internal_cursor_position_callback(widget_native, 20.0, 20.0);
    internal_mouse_button_callback(widget_native, GLFW_MOUSE_BUTTON_LEFT,
                                   GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_count") == 1);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_hit") == -1);
    assert(live_window_smoke_integer(
               "obsidian_widget_smoke_activation_count") == 1);
    glfwSetCursorPos(widget_native, 308.0, 56.0);
    internal_cursor_position_callback(widget_native, 308.0, 56.0);
    internal_mouse_button_callback(widget_native, GLFW_MOUSE_BUTTON_LEFT,
                                   GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_count") == 2);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_hit") == -1);
    glfwSetCursorPos(widget_native, 20.0, 56.0);
    internal_cursor_position_callback(widget_native, 20.0, 56.0);
    internal_mouse_button_callback(widget_native, GLFW_MOUSE_BUTTON_LEFT,
                                   GLFW_PRESS, 0);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_count") == 3);
    assert(live_window_smoke_integer("obsidian_widget_smoke_mouse_hit") == 0);
    assert(live_window_smoke_integer(
               "obsidian_widget_smoke_activation_count") == 2);
    assert(live_window_smoke_integer("obsidian_widget_smoke_last_action") ==
           41);
    internal_key_callback(widget_native, GLFW_KEY_ESCAPE, 0, GLFW_PRESS, 0);
    assert(obs_editor_frame_is_closing(widget_frame));
    for (unsigned i = 0; i < 20 && obs_editor_frame_next(primary); ++i) {
      glfwPollEvents();
      obs_editor_frames_begin_iteration();
      obs_editor_frames_end_iteration();
      usleep(20000);
    }
    assert(obs_editor_frame_next(primary) == NULL);
    puts("Monad widget vbox focus, keyboard activation and mouse hit-testing "
         "PASS");

    assert(obs_editor_frame_create_image("assets/textures/pengu.png", true));
    ObsEditorFrame *tool = obs_editor_frame_current();
    assert(tool != primary && obs_editor_frame_is_2d_only(tool));
    context.profileWorkCountersEnabled = true;
    texture_pool_wait_for_uploads(&context);
    for (unsigned i = 0; i < 12; ++i) {
      glfwPollEvents();
      obs_editor_frames_begin_iteration();
      obs_editor_frame_activate(tool);
      ObsWindow *window = obs_editor_frame_window(tool);
      obs_begin_frame(window);
      obs_editor_frame_render_surface(tool);
      obs_end_frame(window);
      assert(context.profileComputeDispatches == 0);
      assert(context.profileIndirectDraws == 0);
      obs_editor_frames_end_iteration();
      usleep(20000);
    }
    obs_editor_frame_activate(tool);
    KeyChordMap *map = keychord_get_frame_local_map();
    KeyChordBinding *close = keychord_find_binding(map, "C-g");
    assert(close && close->managed_monad);
    keychord_invoke_binding(close);
    assert(obs_editor_frame_is_closing(tool));
    for (unsigned i = 0; i < 20; ++i) {
      glfwPollEvents();
      obs_editor_frames_begin_iteration();
      obs_editor_frames_end_iteration();
      usleep(20000);
    }
    assert(obs_editor_frame_next(primary) == NULL);
    assert(keychord_get_frame_local_map() == NULL);
    obs_editor_frame_activate(primary);
    assert(load_gltf("tests/fixtures/async-static-hierarchy.gltf", scene));
    assert(scene->gltf_instance_count > 0);
    GLTFInstance *instance =
        &scene->gltf_instances[scene->gltf_instance_count - 1];
    assert(instance->mesh_count >= 3);
    OmdlSceneGraph *graph = instance->gltf_data;
    int32_t group_idx = -1;
    int32_t instance_nodes[SCENE_TREE_MAX_NODES];
    int instance_node_count = 0;
    int32_t unrelated_node = -1;
    for (int32_t i = 0; i < scene->tree.count; ++i) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->mesh_index == 0)
        unrelated_node = i;
      if (node->mesh_index >= (int32_t)instance->mesh_start_index &&
          node->mesh_index <
              (int32_t)(instance->mesh_start_index + instance->mesh_count))
        instance_nodes[instance_node_count++] = i;
      for (int32_t c = node->first_child; c >= 0;
           c = scene->tree.nodes[c].next_sibling) {
        if (scene->tree.nodes[c].mesh_index ==
            (int32_t)instance->mesh_start_index)
          group_idx = i;
      }
    }
    assert(unrelated_node >= 0 && group_idx >= 0);
    assert(instance_node_count == (int)instance->mesh_count);
    scene->tree.nodes[unrelated_node].selected = true;
    editor_hierarchy_add_range(&scene->tree, instance_nodes,
                               instance_node_count, 0, 1);
    assert(scene->tree.nodes[unrelated_node].selected);
    assert(scene->tree.nodes[instance_nodes[0]].selected);
    assert(scene->tree.nodes[instance_nodes[1]].selected);
    assert(!scene->tree.nodes[instance_nodes[2]].selected);
    for (int i = 0; i < instance_node_count; ++i)
      scene->tree.nodes[instance_nodes[i]].selected = true;
    editor_hierarchy_promote_complete_gltfs(scene);
    assert(scene->tree.nodes[group_idx].selected &&
           scene->tree.nodes[group_idx].selected_group);
    for (int i = 0; i < instance_node_count; ++i)
      assert(!scene->tree.nodes[instance_nodes[i]].selected);

    const int child_mesh = (int)instance->mesh_start_index + 2;
    Mesh *child = &scene->meshes.items[child_mesh];
    const int32_t child_node = (int32_t)(uintptr_t)child->node;
    assert(child_node >= 0 && child_node < (int32_t)graph->node_count);
    mat4 original_node_local, original_instance_transform;
    glm_mat4_copy(graph->nodes[child_node].base_matrix, original_node_local);
    glm_mat4_copy(instance->instance_transform, original_instance_transform);
    inspector_select_mesh(child_mesh);
    editor_mouse_move(320.0, 240.0);
    assert(editor_transform_begin(EDITOR_TRANSFORM_ROTATE));
    editor_mouse_move(350.0, 240.0);
    editor_update();
    assert(memcmp(graph->nodes[child_node].base_matrix, original_node_local,
                  sizeof(mat4)) != 0);
    assert(memcmp(instance->instance_transform, original_instance_transform,
                  sizeof(mat4)) == 0);
    assert(editor_transform_finish(false));
    assert(memcmp(graph->nodes[child_node].base_matrix, original_node_local,
                  sizeof(mat4)) == 0);

    for (int32_t i = 0; i < scene->tree.count; ++i)
      scene->tree.nodes[i].selected = false;
    scene->tree.nodes[group_idx].selected = true;
    scene->tree.nodes[group_idx].selected_group = true;
    inspector_select_mesh_internal((int)instance->mesh_start_index);
    editor_mouse_move(320.0, 240.0);
    assert(editor_transform_begin(EDITOR_TRANSFORM_ROTATE));
    editor_mouse_move(350.0, 240.0);
    editor_update();
    assert(memcmp(instance->instance_transform, original_instance_transform,
                  sizeof(mat4)) != 0);
    assert(editor_transform_finish(false));
    assert(memcmp(instance->instance_transform, original_instance_transform,
                  sizeof(mat4)) == 0);
    puts("GLFW trackball halves, additive hierarchy range/promotion and glTF "
         "child/group transforms PASS");
    obs_editor_frames_shutdown();
    obs_scene_buffers_cleanup();
    obs_monad_engine_stop();
    add_menu_cleanup();
    vertico_cleanup();
    editor_cleanup();
    keymap_free(&keymap);
    cleanup(&context);
    puts("Actual image window, 2D-only submissions, Monad C-g and owned keymap "
         "teardown PASS");
    return 0;
  }

  Mesh mesh = {.name = "Red cube",
               .materialIndex = -1,
               .textureIndex = -1,
               .normalMapIndex = -1,
               .metallicRoughIndex = -1,
               .aoIndex = -1,
               .emissiveIndex = -1,
               .roughnessFactor = 0.5f,
               .baseColorFactor = {1, 0, 0, 1}};
  glm_mat4_identity(mesh.model);
  glm_mat4_identity(mesh.local_transform);
  meshes_add(&scene->meshes, mesh);
  meshes_add(&scene->meshes, mesh);
  assert(scene->meshes.count == 2);
  KeyChordBinding *duplicate = keychord_find_binding(&keymap, "C-c d");
  assert(duplicate && duplicate->managed_monad);
  KeyChordBinding *delete_control = keychord_find_binding(&keymap, "C-d");
  KeyChordBinding *delete_plain = keychord_find_binding(&keymap, "d");
  assert(delete_control && delete_plain && delete_control->managed_monad &&
         delete_plain->managed_monad);
  assert(strcmp(delete_control->command_name, delete_plain->command_name) == 0);
  const int delete_test_selection = editor.inspector.selected_mesh_index;
  inspector_select_mesh(0);
  const size_t delete_test_mesh_count = scene->meshes.count;
  rightMousePressed = true;
  internal_key_callback(context.window, GLFW_KEY_D, 0, GLFW_PRESS, 0);
  rightMousePressed = false;
  assert(scene->meshes.count == delete_test_mesh_count);
  if (delete_test_selection >= 0)
    inspector_select_mesh(delete_test_selection);
  else
    inspector_deselect();
  puts("Right-mouse WASD input bypasses editor delete bindings PASS");
  KeyChordBinding *undo_plain = keychord_find_binding(&keymap, "z");
  KeyChordBinding *undo_control = keychord_find_binding(&keymap, "C-z");
  assert(undo_plain && undo_control && undo_plain->managed_monad &&
         undo_control->managed_monad);
  assert(strcmp(undo_plain->command_name, undo_control->command_name) == 0);
  KeyChordBinding *snap_cursor = keychord_find_binding(&keymap, "M-d");
  assert(snap_cursor && snap_cursor->managed_monad);

  const int32_t sdf_index = obs_sdf_add_checked(
      scene, "Blue SDF", SDF_TYPE_SPHERE, (vec3){0, 0, 0}, (vec4){1, 0, 0, 0},
      (vec4){0.05f, 0.15f, 0.95f, 1.0f});
  assert(sdf_index == 0);
  obs_material_browser_begin();
  preview = (ObsMaterialBrowserEntry *)obs_material_browser_add_mesh(0);
  assert(preview);
  assert(!obs_material_browser_add_mesh(1));
  assert(!obs_material_browser_add_mesh(2));
  const ObsMaterialBrowserEntry *sdf_preview =
      obs_material_browser_add_sdf((size_t)sdf_index);
  assert(sdf_preview);
  assert(strcmp(obs_material_browser_kind(sdf_preview), "sdf") == 0);
  assert(strstr(obs_material_browser_name(sdf_preview), "Blue SDF"));
  assert(!obs_material_browser_add_sdf((size_t)sdf_index));

  KeyChordBinding *binding = keychord_find_binding(&keymap, "C-h C-f");
  assert(binding && binding->managed_monad);
  keychord_invoke_binding(binding);
  assert(vertico.is_active && vertico.material_preview_mode);
  assert(vertico.candidate_count == 2);
  assert(strstr(vertico.candidates[0].annotation, "#FF0000"));
  assert(strstr(vertico.candidates[1].annotation, "#0D26F2"));
  assert(vertico.scroll_margin == 4);
  preview = vertico.candidates[0].data;
  sdf_preview = vertico.candidates[1].data;
  vertico_quit();
  g_selected_sdf_index = -1;
  obs_material_browser_select(sdf_preview);
  assert(g_selected_sdf_index == sdf_index);
  g_selected_sdf_index = -1;

  vertico_clear_candidates();
  for (int i = 0; i < 24; ++i) {
    char name[32];
    snprintf(name, sizeof(name), "candidate-%02d", i);
    vertico_add_candidate(name, NULL, NULL);
  }
  vertico_activate("scroll smoke", NULL);
  assert(vertico.count > 5);
  KeyChordBinding *next = keychord_find_binding(&vertico.vertico_keymap, "C-n");
  assert(next);
  for (int i = 0; i < 6; ++i)
    keychord_invoke_binding(next);
  assert(vertico_selection_index() == 6);
  assert(vertico_scroll_offset() == 1);

  const float header_x = (float)context.drawExtent.width * 0.5f;
  const float row_height = editor.font->ascent - editor.font->descent + 5.0f;
  const int original_count = vertico.count;
  assert(original_count > 1);
  vertico.count = original_count - 1;
  editor.panels[PANEL_TOP].size = 40.0f + row_height * (float)vertico.count;
  const float header_y = editor.panels[PANEL_TOP].size - 16.0f;
  assert(vertico_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, header_x,
                              header_y));
  assert(vertico_mouse_move(header_x, header_y + row_height - 1.0f));
  assert(vertico.count == original_count - 1);
  assert(vertico_mouse_move(header_x, header_y + row_height + 1.0f));
  assert(vertico.count == original_count);
  assert(vertico_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, header_x,
                              header_y + row_height + 1.0f));

  vertico.resize_pixelwise = true;
  vertico.count = original_count - 1;
  editor.panels[PANEL_TOP].size = 40.0f + row_height * (float)vertico.count;
  const float pixel_height = editor.panels[PANEL_TOP].size;
  const float pixel_header_y = editor.panels[PANEL_TOP].size - 16.0f;
  assert(vertico_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, header_x,
                              pixel_header_y));
  assert(vertico_mouse_move(header_x, pixel_header_y + 3.5f));
  assert(editor.panels[PANEL_TOP].size > pixel_height + 2.0f);
  assert(vertico_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, header_x,
                              pixel_header_y + 3.5f));
  assert(obs_headless_render_raw("build/tests/vertico-bottom-row.rgba",
                                 draw_editor_surface, NULL));
  assert(vertico.row_bottom >= 7.0f);
  unsigned char *vertico_pixels =
      read_pixels("build/tests/vertico-bottom-row.rgba");
  size_t bottom_row_ink = 0;
  const size_t bottom_y =
      (size_t)((float)context.drawExtent.height -
               (vertico.row_bottom + vertico.row_height * 0.5f));
  const size_t y0 = bottom_y > 4 ? bottom_y - 4 : 0;
  const size_t y1 = bottom_y + 4 < 256 ? bottom_y + 4 : 255;
  for (size_t y = y0; y <= y1; ++y)
    for (size_t x = 12; x < 244; ++x) {
      const unsigned char *pixel = &vertico_pixels[4 * (y * 256 + x)];
      if (pixel[0] > 80 || pixel[1] > 80 || pixel[2] > 80)
        ++bottom_row_ink;
    }
  assert(bottom_row_ink > 5);
  free(vertico_pixels);
  vertico_quit();

  context.primary->render2DOnly = true;
  context.profileWorkCountersEnabled = true;
  assert(obs_headless_render_raw("build/tests/material-before.rgba",
                                 draw_preview, NULL));
  unsigned char *before = read_pixels("build/tests/material-before.rgba");
  obs_material_browser_drag(preview, 50, 20);
  assert(obs_headless_render_raw("build/tests/material-after.rgba",
                                 draw_preview, NULL));
  unsigned char *after = read_pixels("build/tests/material-after.rgba");
  assert(memcmp(before, after, 256 * 256 * 4) != 0);
  size_t red_pixels = 0;
  size_t min_red_x = 256, max_red_x = 0;
  size_t min_red_y = 256, max_red_y = 0;
  for (size_t i = 0; i < 256 * 256; ++i) {
    if (after[4 * i] > after[4 * i + 1] + 30 &&
        after[4 * i] > after[4 * i + 2] + 30) {
      ++red_pixels;
      const size_t x = i % 256, y = i / 256;
      if (x < min_red_x)
        min_red_x = x;
      if (x > max_red_x)
        max_red_x = x;
      if (y < min_red_y)
        min_red_y = y;
      if (y > max_red_y)
        max_red_y = y;
    }
  }
  assert(red_pixels > 1000);
  assert(max_red_x - min_red_x < 130 && max_red_y - min_red_y < 130);
  assert(max_red_x - min_red_x > max_red_y - min_red_y + 5);
  assert(after[4 * (128 * 256 + 140)] > after[4 * (128 * 256 + 140) + 1] + 30);
  assert(
      !(after[4 * (176 * 256 + 176)] > after[4 * (176 * 256 + 176) + 1] + 30));
  assert(context.profileComputeDispatches == 0);
  assert(context.profileIndirectDraws == 0);
  assert(context.profileMeshTaskWorkgroups == 0);
  free(before);
  free(after);

  assert(obs_image_editor_open(&image, "assets/textures/pengu.png"));
  texture_pool_wait_for_uploads(&context);
  assert(
      obs_headless_render_raw("build/tests/image-fit.rgba", draw_image, NULL));
  before = read_pixels("build/tests/image-fit.rgba");
  obs_image_editor_zoom(&image, 2);
  assert(
      obs_headless_render_raw("build/tests/image-zoom.rgba", draw_image, NULL));
  after = read_pixels("build/tests/image-zoom.rgba");
  assert(memcmp(before, after, 256 * 256 * 4) != 0);
  assert(context.profileComputeDispatches == 0);
  assert(context.profileIndirectDraws == 0);
  assert(context.profileMeshTaskWorkgroups == 0);
  free(before);
  free(after);
  obs_image_editor_close(&image);
  scene->meshes.count = 0;
  /* A blob left over from above would touch the face that is clicked. */
  scene->sdf_count = 0;
  flushSdfSSBO();
  if (!windows) {
    context.primary->render2DOnly = false;
    camera_init(&camera, (vec3){0.0f, 0.0f, 5.0f}, -90.0f, 0.0f,
                (float)context.drawExtent.width /
                    (float)context.drawExtent.height);
    cube((vec3){0, 0, 0}, 2, RED);
    const int mesh_index = (int)scene->meshes.count - 1;
    inspector_select_mesh(mesh_index);
    int32_t hierarchy_anchor = -1;
    assert(obs_monad_live_editor_hierarchy_anchor(&hierarchy_anchor, false));
    assert(hierarchy_anchor >= 0 && hierarchy_anchor < scene->tree.count);
    assert(scene->tree.nodes[hierarchy_anchor].mesh_index == mesh_index);
    assert(scene->tree.nodes[hierarchy_anchor].selected);
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    const double center_x = context.drawExtent.width * 0.5;
    const double center_y = context.drawExtent.height * 0.5;
    inspector_deselect();
    gizmo.active = false;
    gizmo.hovered = GIZMO_PART_NONE;
    int logical_width = (int)context.drawExtent.width;
    int logical_height = (int)context.drawExtent.height;
    if (context.window)
      glfwGetWindowSize(context.window, &logical_width, &logical_height);
    assert(logical_width > 0 && logical_height > 0);
    const double logical_center_x = logical_width * 0.5;
    const double logical_center_y = logical_height * 0.5;
    Panel saved_panels[PANEL_COUNT];
    memcpy(saved_panels, editor.panels, sizeof(saved_panels));
    for (int i = 0; i < PANEL_COUNT; ++i) {
      editor.panels[i].open = false;
      editor.panels[i].t = 0.0f;
      editor.panels[i].target_t = 0.0f;
    }
    editor_mouse_move(center_x, center_y);
    assert(!editor_wants_mouse());
    inspector_select_mesh(mesh_index);
    test_mesh_edit_modes_and_extrusion(context.window, context.primary,
                                       mesh_index);
    gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, logical_center_x,
                       logical_center_y);
    assert(editor.inspector.selected_mesh_index == mesh_index);
    gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0,
                       logical_center_x, logical_center_y);
    memcpy(editor.panels, saved_panels, sizeof(saved_panels));
    assert(gizmo_pick_mesh(center_x, center_y) == mesh_index);

    const char *jpg_drop[] = {"assets/textures/puta.jpg"};
    internal_drop_paths_at(center_x, center_y, 1, jpg_drop);
    assert(scene->meshes.items[mesh_index].textureIndex >= 0);
    assert(scene->meshes.items[mesh_index].texture ==
           texture_pool_get(scene->meshes.items[mesh_index].textureIndex));
    const int32_t jpg_texture_index =
        scene->meshes.items[mesh_index].textureIndex;
    const char *png_drop[] = {"assets/textures/prototype/Red/texture_01.png"};
    internal_drop_paths_at(center_x, center_y, 1, png_drop);
    assert(scene->meshes.items[mesh_index].textureIndex >= 0);
    assert(scene->meshes.items[mesh_index].textureIndex != jpg_texture_index);
    assert(scene->meshes.items[mesh_index].texture ==
           texture_pool_get(scene->meshes.items[mesh_index].textureIndex));
    const int32_t png_texture_index =
        scene->meshes.items[mesh_index].textureIndex;
    const int32_t preview_original_texture =
        scene->meshes.items[mesh_index].textureIndex;
    const int preview_original_selection = editor.inspector.selected_mesh_index;
    assert(editor_preview_texture_at(png_drop[0], center_x, center_y));
    assert(scene->meshes.items[mesh_index].textureIndex !=
           preview_original_texture);
    assert(editor.inspector.selected_mesh_index == preview_original_selection);
    const int32_t preview_texture =
        scene->meshes.items[mesh_index].textureIndex;
    if (context.meshDirtyBits && context.meshDirtyCapacity >= 64) {
      const size_t dirty_bytes = (size_t)(context.meshDirtyCapacity / 64) *
                                 MAX_FRAMES_IN_FLIGHT *
                                 sizeof(*context.meshDirtyBits);
      uint64_t *saved_dirty_bits = malloc(dirty_bytes);
      assert(saved_dirty_bits);
      memcpy(saved_dirty_bits, context.meshDirtyBits, dirty_bytes);
      memset(context.meshDirtyBits, 0, dirty_bytes);
      assert(editor_preview_texture_at(png_drop[0], center_x, center_y));
      for (size_t i = 0; i < dirty_bytes / sizeof(*context.meshDirtyBits); ++i)
        assert(context.meshDirtyBits[i] == 0);
      memcpy(context.meshDirtyBits, saved_dirty_bits, dirty_bytes);
      free(saved_dirty_bits);
    } else {
      assert(editor_preview_texture_at(png_drop[0], center_x, center_y));
    }
    assert(scene->meshes.items[mesh_index].textureIndex == preview_texture);
    Scene *preview_owner = scene;
    Scene other_preview_scene = {0};
    scene = &other_preview_scene;
    assert(!editor_preview_texture_at(png_drop[0], 0.0, 0.0));
    scene = preview_owner;
    assert(scene->meshes.items[mesh_index].textureIndex ==
           preview_original_texture);
    assert(editor_preview_texture_at(png_drop[0], center_x, center_y));
    assert(scene->meshes.items[mesh_index].textureIndex == preview_texture);
    assert(!editor_preview_texture_at(png_drop[0], 0.0, 0.0));
    assert(scene->meshes.items[mesh_index].textureIndex ==
           preview_original_texture);
    assert(editor_preview_texture_at(png_drop[0], center_x, center_y));
    assert(scene->meshes.items[mesh_index].textureIndex == preview_texture);
    assert(editor_commit_texture_preview());
    assert(scene->meshes.items[mesh_index].textureIndex !=
           preview_original_texture);
    editor_cancel_texture_preview();
    puts("Headless filesystem texture preview applies once per target entry, "
         "restores on leave, preserves scene ownership, and commits on release "
         "PASS");
    assert(editor_drop_texture_file_at(png_drop[0], center_x, center_y));
    assert(scene->meshes.items[mesh_index].textureIndex >= 0);
    assert(scene->meshes.items[mesh_index].textureIndex != png_texture_index);
    assert(scene->meshes.items[mesh_index].texture ==
           texture_pool_get(scene->meshes.items[mesh_index].textureIndex));
    assert(!editor_drop_texture_file_at("tests/fixtures/async-triangle.obj",
                                        center_x, center_y));
    puts("Headless filesystem PNG/JPG texture assignment targets the mesh "
         "under the drop point PASS");
    Mesh *missing_material = &scene->meshes.items[mesh_index];
    missing_material->materialIndex = -1;
    missing_material->textureIndex = -1;
    missing_material->normalMapIndex = -1;
    missing_material->metallicRoughIndex = -1;
    missing_material->aoIndex = -1;
    missing_material->emissiveIndex = -1;
    missing_material->transmissionIndex = -1;
    missing_material->thicknessIndex = -1;
    missing_material->wireframe = true;
    markMeshesSSBODirty(&context);
    assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    assert(gizmo_pick_mesh(center_x, center_y) == mesh_index);

    const char *glb_drop[] = {"assets/gltf/Box.glb"};
    size_t before_drop = scene->meshes.count;
    internal_drop_paths_at(-1.0, -1.0, 1, glb_drop);
    assert(wait_for_headless_scene_mesh_growth(before_drop));
    const char *gltf_drop[] = {"tests/fixtures/async-meshlet-growth.gltf"};
    before_drop = scene->meshes.count;
    internal_drop_paths_at(-1.0, -1.0, 1, gltf_drop);
    assert(wait_for_headless_scene_mesh_growth(before_drop));
    const char *obj_drop[] = {"tests/fixtures/async_triangle.obj"};
    before_drop = scene->meshes.count;
    internal_drop_paths_at(-1.0, -1.0, 1, obj_drop);
    assert(wait_for_headless_scene_mesh_growth(before_drop));
    assert(load_gltf("tests/fixtures/async-static-hierarchy.gltf", scene));
    GLTFInstance *group_instance =
        &scene->gltf_instances[scene->gltf_instance_count - 1];
    const size_t group_instance_index = scene->gltf_instance_count - 1;
    assert(group_instance->mesh_count >= 3);
    const int32_t group_first = (int32_t)group_instance->mesh_start_index;
    const int32_t group_end = group_first + (int32_t)group_instance->mesh_count;
    int32_t group_idx = -1;
    int32_t instance_nodes[SCENE_TREE_MAX_NODES];
    int instance_node_count = 0;
    for (int32_t i = 0; i < scene->tree.count; ++i) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->mesh_index >= group_first && node->mesh_index < group_end)
        instance_nodes[instance_node_count++] = i;
      for (int32_t child = node->first_child; child >= 0;
           child = scene->tree.nodes[child].next_sibling) {
        if (scene->tree.nodes[child].mesh_index == group_first)
          group_idx = i;
      }
    }
    assert(group_idx >= 0);
    assert(instance_node_count == (int)group_instance->mesh_count);
    for (int i = 0; i < instance_node_count; ++i)
      scene->tree.nodes[instance_nodes[i]].selected = false;
    scene->tree.nodes[instance_nodes[0]].selected = true;
    scene->tree.nodes[instance_nodes[1]].selected = true;
    editor_hierarchy_promote_complete_gltfs(scene);
    assert(!scene->tree.nodes[group_idx].selected_group);
    assert(scene->tree.nodes[instance_nodes[0]].selected);
    assert(scene->tree.nodes[instance_nodes[1]].selected);
    for (int i = 0; i < instance_node_count; ++i)
      scene->tree.nodes[instance_nodes[i]].selected = true;
    editor_hierarchy_promote_complete_gltfs(scene);
    assert(scene->tree.nodes[group_idx].selected);
    assert(scene->tree.nodes[group_idx].selected_group);
    for (int i = 0; i < instance_node_count; ++i)
      assert(!scene->tree.nodes[instance_nodes[i]].selected);
    scene->tree.nodes[group_idx].selected = true;
    scene->tree.nodes[group_idx].selected_group = true;
    scene->tree.nodes[instance_nodes[0]].selected = true;
    editor_hierarchy_promote_complete_gltfs(scene);
    assert(scene->tree.nodes[group_idx].selected);
    assert(scene->tree.nodes[group_idx].selected_group);
    for (int i = 0; i < instance_node_count; ++i)
      assert(!scene->tree.nodes[instance_nodes[i]].selected);
    puts("Headless glTF complete-group promotion and group-selection demotion "
         "PASS");

    const size_t source_group_mesh_count = group_instance->mesh_count;
    mat4 source_instance_transform, source_first_mesh_transform;
    glm_mat4_copy(group_instance->instance_transform,
                  source_instance_transform);
    glm_mat4_copy(scene->meshes.items[group_first].model,
                  source_first_mesh_transform);
    const size_t gltf_count_before_copy = scene->gltf_instance_count;
    const size_t meshes_before_copy = scene->meshes.count;
    editor.inspector.selected_mesh_index = group_first;
    scene->tree.nodes[group_idx].selected = true;
    scene->tree.nodes[group_idx].selected_group = true;
    keychord_invoke_binding(duplicate);
    assert(wait_for_headless_scene_mesh_growth(meshes_before_copy));
    assert(scene->gltf_instance_count == gltf_count_before_copy + 1);
    GLTFInstance *group_copy =
        &scene->gltf_instances[scene->gltf_instance_count - 1];
    assert(group_copy->mesh_count == source_group_mesh_count);
    assert(group_copy->source_path &&
           strcmp(group_copy->source_path,
                  "tests/fixtures/async-static-hierarchy.gltf") == 0);
    assert(memcmp(group_copy->instance_transform, source_instance_transform,
                  sizeof(source_instance_transform)) == 0);
    assert(memcmp(scene->meshes.items[group_copy->mesh_start_index].model,
                  source_first_mesh_transform,
                  sizeof(source_first_mesh_transform)) == 0);
    assert(editor_transform_active());
    assert(!gizmo_should_render());
    assert(editor_transform_finish(true));
    assert(gizmo_should_render());
    puts("Headless M-d duplicates and places complete glTF instances PASS");

    const size_t one_mesh_source_index = scene->gltf_instance_count - 2;
    const size_t one_mesh_instance_count = scene->gltf_instance_count;
    const size_t one_mesh_scene_count = scene->meshes.count;
    mat4 selected_mesh_transform;
    glm_mat4_copy(scene->meshes.items[group_first].model,
                  selected_mesh_transform);
    inspector_select_mesh(group_first);
    assert(!scene->tree.nodes[group_idx].selected_group);
    keychord_invoke_binding(duplicate);
    assert(wait_for_headless_scene_mesh_growth(one_mesh_scene_count));
    assert(scene->gltf_instance_count == one_mesh_instance_count + 1);
    GLTFInstance *one_mesh_copy =
        &scene->gltf_instances[scene->gltf_instance_count - 1];
    assert(one_mesh_copy->mesh_count == 1);
    assert(scene->meshes.count == one_mesh_scene_count + 1);
    assert(memcmp(scene->meshes.items[one_mesh_copy->mesh_start_index].model,
                  selected_mesh_transform,
                  sizeof(selected_mesh_transform)) == 0);
    assert(scene->gltf_instances[one_mesh_source_index].mesh_count ==
           source_group_mesh_count);
    assert(editor_transform_active());
    assert(editor_transform_finish(true));
    puts("Headless M-d duplicates only a selected glTF mesh PASS");

    group_instance = &scene->gltf_instances[group_instance_index];
    OmdlSceneGraph *reset_graph = group_instance->gltf_data;
    const int32_t reset_mesh_index = group_first + 2;
    const int32_t reset_node_index =
        (int32_t)(uintptr_t)scene->meshes.items[reset_mesh_index].node;
    assert(reset_graph && reset_node_index >= 0);
    OmdlNode *reset_node = &reset_graph->nodes[reset_node_index];
    vec3 reset_translation = {2.0f, 3.0f, 4.0f};
    vec3 reset_scale = {1.5f, 2.0f, 2.5f};
    vec3 reset_axis = {0.0f, 0.0f, 1.0f};
    glm_vec3_copy(reset_translation, reset_node->translation);
    glm_vec3_copy(reset_scale, reset_node->scale);
    glm_quatv(reset_node->rotation, glm_rad(37.0f), reset_axis);
    mat4 reset_local;
    glm_mat4_identity(reset_local);
    glm_translate(reset_local, reset_translation);
    mat4 reset_rotation;
    glm_quat_mat4(reset_node->rotation, reset_rotation);
    glm_mat4_mul(reset_local, reset_rotation, reset_local);
    glm_scale(reset_local, reset_scale);
    glm_mat4_copy(reset_local, reset_node->base_matrix);
    glm_mat4_copy(reset_local, reset_graph->local_transforms[reset_node_index]);
    glm_mat4_copy(reset_local,
                  scene->meshes.items[reset_mesh_index].local_transform);
    const int32_t reset_parent = reset_node->parent;
    if (reset_parent >= 0)
      glm_mat4_mul(reset_graph->world_transforms[reset_parent], reset_local,
                   reset_graph->world_transforms[reset_node_index]);
    else
      glm_mat4_mul(group_instance->instance_transform, reset_local,
                   reset_graph->world_transforms[reset_node_index]);
    glm_mat4_copy(reset_graph->world_transforms[reset_node_index],
                  scene->meshes.items[reset_mesh_index].model);
    mat4 root_before_rotation_reset;
    glm_mat4_copy(group_instance->instance_transform,
                  root_before_rotation_reset);
    inspector_select_mesh(reset_mesh_index);
    gizmo.mode = GIZMO_MODE_ROTATE;
    assert(editor_transform_begin(EDITOR_TRANSFORM_ROTATE));
    assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
    assert(!editor_transform_active());
    assert(fabsf(reset_node->rotation[0]) < 0.0001f);
    assert(fabsf(reset_node->rotation[1]) < 0.0001f);
    assert(fabsf(reset_node->rotation[2]) < 0.0001f);
    assert(fabsf(fabsf(reset_node->rotation[3]) - 1.0f) < 0.0001f);
    for (int axis = 0; axis < 3; ++axis) {
      assert(fabsf(reset_node->translation[axis] - reset_translation[axis]) <
             0.0001f);
      assert(fabsf(reset_node->scale[axis] - reset_scale[axis]) < 0.0001f);
    }
    assert(memcmp(group_instance->instance_transform,
                  root_before_rotation_reset, sizeof(mat4)) == 0);
    puts("Headless r 0 resets glTF child rotation locally and preserves "
         "translation/scale PASS");

    inspector_select_mesh_internal(group_first);
    for (int32_t i = 0; i < scene->tree.count; ++i) {
      scene->tree.nodes[i].selected = false;
      scene->tree.nodes[i].selected_group = false;
    }
    scene->tree.nodes[group_idx].selected = true;
    scene->tree.nodes[group_idx].selected_group = true;
    mat4 rotated_root;
    glm_mat4_identity(rotated_root);
    vec3 root_translation = {5.0f, -1.0f, 2.0f};
    vec3 root_scale = {1.25f, 1.5f, 2.0f};
    glm_translate(rotated_root, root_translation);
    glm_rotate_z(rotated_root, glm_rad(28.0f), rotated_root);
    glm_scale(rotated_root, root_scale);
    glm_mat4_copy(rotated_root, group_instance->instance_transform);
    assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
    assert(!editor_transform_active());
    assert(fabsf(group_instance->instance_transform[3][0] -
                 root_translation[0]) < 0.0001f);
    assert(fabsf(group_instance->instance_transform[3][1] -
                 root_translation[1]) < 0.0001f);
    assert(fabsf(group_instance->instance_transform[3][2] -
                 root_translation[2]) < 0.0001f);
    assert(fabsf(group_instance->instance_transform[0][0] - root_scale[0]) <
           0.0001f);
    assert(fabsf(group_instance->instance_transform[1][1] - root_scale[1]) <
           0.0001f);
    assert(fabsf(group_instance->instance_transform[2][2] - root_scale[2]) <
           0.0001f);
    assert(fabsf(group_instance->instance_transform[0][1]) < 0.0001f);
    assert(fabsf(group_instance->instance_transform[1][0]) < 0.0001f);
    puts("Headless q 0 resets selected glTF group root rotation PASS");

    for (int i = 0; i < PANEL_COUNT; ++i) {
      editor.panels[i].open = false;
      editor.panels[i].t = 0.0f;
      editor.panels[i].target_t = 0.0f;
    }
    mat4 group_modal_transform;
    vec3 modal_group_translation = {-0.5f, -2.5f, -1.0f};
    glm_mat4_identity(group_modal_transform);
    glm_translate(group_modal_transform, modal_group_translation);
    glm_rotate_z(group_modal_transform, glm_rad(28.0f), group_modal_transform);
    glm_scale(group_modal_transform, root_scale);
    glm_mat4_copy(group_modal_transform, group_instance->instance_transform);
    refresh_test_instance_transforms(group_instance);
    /* Every primitive owns a node, so none stays behind when a group moves. */
    for (size_t i = 0; i < group_instance->mesh_count; ++i) {
      uint32_t owners = 0;
      for (uint32_t n = 0; n < group_instance->gltf_data->node_count; ++n)
        owners += group_instance->gltf_data->nodes[n].mesh_idx == (int32_t)i;
      assert(owners == 1);
    }
    double group_grab_x = 0.0, group_grab_y = 0.0;
    assert(
        find_instance_mesh_hit(group_instance, &group_grab_x, &group_grab_y));
    editor_mouse_move(group_grab_x, group_grab_y);
    assert(monad_live_evaluator_binding_set(obs_monad_engine()->live_evaluator,
                                            "editor-grab-selected-only",
                                            rt_value_bool(1)));
    assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS, 0));
    assert(monad_live_evaluator_binding_set(obs_monad_engine()->live_evaluator,
                                            "editor-grab-selected-only",
                                            rt_value_bool(0)));
    assert(editor_transform_active());
    for (size_t i = 0; i < group_instance->mesh_count; ++i)
      assert(
          editor_is_grabbing_mesh((int)(group_instance->mesh_start_index + i)));
    assert(keychord_process_key_with_stack(GLFW_KEY_R, GLFW_PRESS, 0));
    assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
    assert(!editor_transform_active());
    assert(fabsf(group_instance->instance_transform[0][1]) < 0.0001f);
    assert(fabsf(group_instance->instance_transform[1][0]) < 0.0001f);
    for (int axis = 0; axis < 3; ++axis) {
      assert(fabsf(group_instance->instance_transform[3][axis] -
                   modal_group_translation[axis]) < 0.0001f);
      assert(fabsf(group_instance->instance_transform[axis][axis] -
                   root_scale[axis]) < 0.0001f);
    }
    for (uint32_t node_index = 0;
         node_index < group_instance->gltf_data->node_count; ++node_index) {
      const int32_t relative_mesh =
          group_instance->gltf_data->nodes[node_index].mesh_idx;
      if (relative_mesh < 0)
        continue;
      assert((size_t)relative_mesh < group_instance->mesh_count);
      Mesh *mesh =
          &scene->meshes
               .items[group_instance->mesh_start_index + relative_mesh];
      for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
          assert(fabsf(mesh->model[column][row] -
                       group_instance->gltf_data
                           ->world_transforms[node_index][column][row]) <
                 0.0001f);
    }
    puts("Headless modal G/R/0 resets selected glTF group root rotation PASS");

    inspector_deselect();
    hierarchy_anchor = 0;
    assert(obs_monad_live_editor_hierarchy_anchor(&hierarchy_anchor, false));
    assert(hierarchy_anchor == -1);
    for (int32_t i = 1; i < scene->tree.count; ++i)
      assert(!scene->tree.nodes[i].selected);
    puts("Headless JPG/PNG texture drops and GLB/glTF/OBJ scene drops PASS");

    ObsSceneBuffer *main_buffer = obs_scene_buffer_current();
    ObsSceneBuffer *selection_preview = obs_scene_buffer_open(
        "assets/gltf/ABeautifulGame/glTF/ABeautifulGame.gltf");
    assert(selection_preview);
    assert(obs_scene_buffer_activate(selection_preview));
    Scene *preview_scene = scene;
    GLTFInstance *selection_instance =
        &preview_scene->gltf_instances[preview_scene->gltf_instance_count - 1];
    assert(selection_instance->mesh_count == 49);
    for (size_t i = 0; i < selection_instance->mesh_count; ++i) {
      const int mesh_index = (int)(selection_instance->mesh_start_index + i);
      inspector_select_mesh(mesh_index);
      assert(editor.inspector.selected_mesh_index == mesh_index);
      assert(obs_headless_render_frame(draw_headless_editor_frame, NULL));
    }
    assert(obs_scene_buffer_activate(main_buffer));
    puts("Headless 49-mesh glTF preview-buffer selection and rendered-frame "
         "smoke PASS");
  }

  inspector_select_mesh(0);
  editor_mouse_move(128.0, 128.0);
  const size_t standalone_base_count = scene->meshes.count;
  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 1 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_3, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS, 0));
  editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
  assert(!editor_transform_active());
  assert(fabsf(scene->meshes.items[standalone_base_count].model[3][0] - 3.0f) <
         0.001f);

  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 2 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_MINUS, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_3, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS, 0));
  editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
  assert(!editor_transform_active());
  assert(fabsf(scene->meshes.items[standalone_base_count + 1].model[3][0]) <
         0.001f);

  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 3 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_4, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_Y, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
  assert(fabsf(scene->meshes.items[standalone_base_count + 2].model[3][1] -
               4.0f) < 0.001f);

  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 4 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_MINUS, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_2, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_Z, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
  assert(fabsf(scene->meshes.items[standalone_base_count + 3].model[3][2] +
               2.0f) < 0.001f);

  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 5 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_3, GLFW_PRESS, 0));
  assert(keychord_process_key_with_stack(GLFW_KEY_X, GLFW_PRESS, 0));
  /* Facing -z, X runs to the right: a drag of about 3.5 m snaps to +3. */
  const Camera original_camera = camera;
  camera.use_look_at = false;
  glm_vec3_copy((vec3){0.0f, 0.0f, 10.0f}, camera.position);
  camera.yaw = -90.0f;
  camera.pitch = 0.0f;
  camera_update(&camera);
  const float meters_per_pixel =
      2.0f * (10.0f - scene->meshes.items[standalone_base_count + 4].model[3][2]) /
      ((float)context.drawExtent.height * fabsf(camera.projection_matrix[1][1]));
  assert(meters_per_pixel > 0.0f);
  const double drag_x = 128.0 + ceil(3.5f / meters_per_pixel);
  editor_mouse_move(drag_x, 128.0);
  editor_update();
  const float snapped_delta =
      scene->meshes.items[standalone_base_count + 4].model[3][0] -
      scene->meshes.items[standalone_base_count + 3].model[3][0];
  assert(fabsf(snapped_delta - 3.0f) < 0.001f);
  editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
  assert(!editor_transform_active());
  camera = original_camera;

  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 6 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(!editor_transform_active() &&
         scene->meshes.count == standalone_base_count + 5);
  assert(editor.inspector.selected_mesh_index ==
         (int)standalone_base_count + 4);
  keychord_invoke_binding(duplicate);
  assert(scene->meshes.count == standalone_base_count + 6 &&
         editor_transform_active());
  assert(keychord_process_key_with_stack(GLFW_KEY_ESCAPE, GLFW_PRESS, 0));
  assert(!editor_transform_active() &&
         scene->meshes.count == standalone_base_count + 5);
  assert(editor.inspector.selected_mesh_index ==
         (int)standalone_base_count + 4);
  assert(gizmo_should_render());
  editor_render();
  assert(monad_live_evaluator_binding_set(obs_monad_engine()->live_evaluator,
                                          "editor-grab-selected-only",
                                          rt_value_bool(1)));
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS, 0));
  assert(monad_live_evaluator_binding_set(obs_monad_engine()->live_evaluator,
                                          "editor-grab-selected-only",
                                          rt_value_bool(0)));
  assert(editor_transform_active() && !gizmo_should_render());
  KeyChordMap *transform_map = keymap_get_overriding();
  assert(transform_map);
  KeyChordBinding *confirm_transform =
      keychord_find_binding(transform_map, "RET");
  assert(confirm_transform && confirm_transform->managed_monad);
  assert(keychord_process_key_with_stack(GLFW_KEY_R, GLFW_PRESS, 0));
  assert(editor_transform_active() && !gizmo_should_render());
  for (int i = 0; i < PANEL_COUNT; ++i) {
    editor.panels[i].t = 0.0f;
    editor.panels[i].target_t = 0.0f;
    editor.panels[i].open = false;
  }
  const int previous_selection = editor.inspector.selected_mesh_index;
  double target_mouse_x = 0.0, target_mouse_y = 0.0;
  const int grabbed_mesh =
      find_other_mesh_hit(previous_selection, &target_mouse_x, &target_mouse_y);
  assert(grabbed_mesh >= 0);
  editor_mouse_move(target_mouse_x, target_mouse_y);
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  assert(!editor_transform_active() && gizmo_should_render());
  assert(editor.inspector.selected_mesh_index == previous_selection);
  editor_render();
  /* Something selected: that moves, whatever the pointer is on. */
  editor_mouse_move(target_mouse_x, target_mouse_y);
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS, 0));
  assert(editor_is_grabbing_mesh(previous_selection) &&
         !editor_is_grabbing_mesh(grabbed_mesh));
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS,
                                         GLFW_MOD_CONTROL));
  /* Nothing selected: the pixel decides. */
  inspector_deselect();
  editor_render();
  editor_mouse_move(target_mouse_x, target_mouse_y);
  assert(keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS, 0));
  assert(editor_transform_active() && editor_is_grabbing_mesh(grabbed_mesh));
  /* What is grabbed goes where the pointer goes, on a locked axis too. */
  for (int axis = EDITOR_TRANSFORM_AXIS_VIEW; axis <= EDITOR_TRANSFORM_AXIS_Z;
       ++axis) {
    assert(editor_transform_set_axis((EditorTransformAxis)axis));
    for (int way = 0; way < 4; ++way) {
      const float px = way == 0 ? 20.0f : way == 1 ? -20.0f : 0.0f;
      const float up_px = way == 2 ? 20.0f : way == 3 ? -20.0f : 0.0f;
      editor_mouse_move(target_mouse_x, target_mouse_y);
      editor_update();
      vec3 before, moved, right;
      glm_vec3_copy(scene->meshes.items[grabbed_mesh].model[3], before);
      editor_mouse_move(target_mouse_x + px, target_mouse_y - up_px);
      editor_update();
      glm_vec3_sub(scene->meshes.items[grabbed_mesh].model[3], before, moved);
      glm_vec3_crossn(camera.front, camera.up, right);
      const float follows = px * glm_vec3_dot(moved, right) +
                            up_px * glm_vec3_dot(moved, camera.up);
      if (axis == EDITOR_TRANSFORM_AXIS_VIEW)
        assert(follows > 1.0e-5f);
      else
        assert(follows > -1.0e-3f);
    }
  }
  assert(editor_transform_set_axis(EDITOR_TRANSFORM_AXIS_VIEW));
  editor_mouse_move(target_mouse_x, target_mouse_y);
  editor_update();
  assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
  assert(!editor_transform_active());
  assert(editor.inspector.selected_mesh_index == -1);
  inspector_select_mesh(previous_selection);
  assert(keychord_process_key_with_stack(GLFW_KEY_R, GLFW_PRESS, 0));
  assert(editor_transform_active() && !gizmo_should_render());
  assert(keychord_process_key_with_stack(GLFW_KEY_ENTER, GLFW_PRESS, 0));
  assert(!editor_transform_active() && gizmo_should_render());
  const int rotation_reset_mesh_index = (int)standalone_base_count;
  inspector_select_mesh(rotation_reset_mesh_index);
  Mesh *rotation_reset_mesh = &scene->meshes.items[rotation_reset_mesh_index];
  mat4 rotated_model;
  glm_mat4_identity(rotated_model);
  vec3 object_translation = {4.0f, -2.0f, 7.0f};
  vec3 object_scale = {2.0f, 3.0f, 4.0f};
  glm_translate(rotated_model, object_translation);
  glm_rotate_z(rotated_model, glm_rad(45.0f), rotated_model);
  glm_scale(rotated_model, object_scale);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->model);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->local_transform);
  gizmo.mode = GIZMO_MODE_TRANSLATE;
  assert(keychord_process_key_with_stack(GLFW_KEY_Q, GLFW_PRESS, 0));
  assert(gizmo.mode == GIZMO_MODE_ROTATE);
  assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
  assert(fabsf(rotation_reset_mesh->model[3][0] - object_translation[0]) <
         0.0001f);
  assert(fabsf(rotation_reset_mesh->model[3][1] - object_translation[1]) <
         0.0001f);
  assert(fabsf(rotation_reset_mesh->model[3][2] - object_translation[2]) <
         0.0001f);
  assert(fabsf(rotation_reset_mesh->model[0][0] - object_scale[0]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[1][1] - object_scale[1]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[2][2] - object_scale[2]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[0][1]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[1][0]) < 0.0001f);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->model);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->local_transform);
  gizmo.mode = GIZMO_MODE_ROTATE;
  assert(editor_transform_begin(EDITOR_TRANSFORM_ROTATE));
  assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
  assert(!editor_transform_active());
  assert(fabsf(rotation_reset_mesh->model[0][0] - object_scale[0]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[1][1] - object_scale[1]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[2][2] - object_scale[2]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[0][1]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[1][0]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[3][0] - object_translation[0]) <
         0.0001f);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->model);
  glm_mat4_copy(rotated_model, rotation_reset_mesh->local_transform);
  gizmo.mode = GIZMO_MODE_TRANSLATE;
  assert(keychord_process_key_with_stack(GLFW_KEY_0, GLFW_PRESS, 0));
  assert(fabsf(rotation_reset_mesh->model[3][0]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[3][1]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[3][2]) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[0][0] -
               object_scale[0] * cosf(glm_rad(45.0f))) < 0.0001f);
  assert(fabsf(rotation_reset_mesh->model[0][1] -
               object_scale[0] * sinf(glm_rad(45.0f))) < 0.0001f);
  puts("Headless 0 moves selected mesh to world origin preserving "
       "rotation/scale PASS");
  puts("Headless q/0 and r/0 reset rotation while preserving mesh "
       "translation/scale PASS");
  puts("Monad transient G/R transform map and gizmo hide/restore on "
       "confirm/cancel PASS");
  puts(
      "Monad C-c d standalone clone, signed XYZ, cursor-step, click commit and "
      "cancellation PASS");

  float tree_scroll = 0.0f;
  assert(obs_monad_live_editor_filesystem_tree_wheel_scroll(
      200.0f, 1.0f, 100.0f, 10.0f, 10.0f, &tree_scroll));

  assert(fabsf(tree_scroll - 180.0f) < 0.001f);
  assert(obs_monad_live_editor_filesystem_tree_wheel_scroll(
      200.0f, -1.0f, 100.0f, 10.0f, 10.0f, &tree_scroll));
  assert(fabsf(tree_scroll - 220.0f) < 0.001f);
  assert(obs_monad_live_editor_filesystem_tree_wheel_scroll(
      0.0f, -1.0f, 100.0f, 10.0f, 10.0f, &tree_scroll));
  assert(fabsf(tree_scroll - 20.0f) < 0.001f);
  assert(obs_monad_live_editor_filesystem_tree_wheel_scroll(
      900.0f, -1.0f, 100.0f, 10.0f, 10.0f, &tree_scroll));
  assert(fabsf(tree_scroll - 900.0f) < 0.001f);
  assert(obs_monad_live_editor_filesystem_tree_wheel_scroll(
      0.0f, 1.0f, 100.0f, 10.0f, 10.0f, &tree_scroll));
  assert(fabsf(tree_scroll) < 0.001f);

  test_message_click_copies_text();
  obs_editor_frames_shutdown();
  test_scene_static_mesh_roundtrip();
  test_mesh_geometry_is_scene_owned();
  test_scene_gltf_transform_roundtrip();
  obs_scene_buffers_cleanup();
  obs_monad_engine_stop();
  add_menu_cleanup();
  vertico_cleanup();
  editor_cleanup();
  keymap_free(&keymap);
  cleanup(&context);
  puts("Material discovery, Monad command, drag pixels, image zoom and "
       "2D-only GPU work PASS");
  return 0;
}
