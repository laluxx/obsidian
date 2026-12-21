#include "camera.h"
#include "editor.h"
#include "scene_buffers.h"
#include "vulkan_setup.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

Editor editor;
Scene *scene;
Camera camera;
vec3 orbitPivot;
float orbitDistance;
VulkanContext context;
int g_selected_sdf_index = -1;

void scene_init(Scene *target) { memset(target, 0, sizeof(*target)); }

void scene_cleanup(Scene *target) { (void)target; }

void obs_identity_destroy(ObsIdentityRegistry *registry) { (void)registry; }

bool load_gltf(const char *path, Scene *target) {
  (void)path;
  (void)target;
  return false;
}

bool obs_gltf_last_load_used_cache(void) { return false; }

void camera_init(Camera *target, vec3 position, float yaw, float pitch,
                 float aspect_ratio) {
  (void)yaw;
  (void)pitch;
  memcpy(target->position, position, sizeof(vec3));
  target->aspect_ratio = aspect_ratio;
  target->fov = 45.0f;
  target->near_plane = 0.1f;
  target->far_plane = 100.0f;
}

void camera_update(Camera *target) { (void)target; }

void markMeshesSSBODirty(VulkanContext *target) { (void)target; }

bool megaBufferReadbackRange(VulkanContext *target, VkBuffer source,
                             VkDeviceSize source_offset, VkDeviceSize size,
                             void *out_data) {
  (void)target;
  (void)source;
  (void)source_offset;
  (void)size;
  (void)out_data;
  return false;
}

bool obs_renderer_restore_static_mesh(Scene *owner, const char *name,
                                      const Mesh *metadata,
                                      const Vertex *vertices,
                                      const uint32_t *indices) {
  (void)owner;
  (void)name;
  (void)metadata;
  (void)vertices;
  (void)indices;
  return false;
}

int32_t obs_sdf_add_checked(Scene *owner, const char *name, int type,
                            vec3 position, vec4 size, vec4 color) {
  (void)owner;
  (void)name;
  (void)type;
  (void)position;
  (void)size;
  (void)color;
  return -1;
}

bool obs_atomic_write_bytes(const char *path, const void *data, size_t size) {
  (void)path;
  (void)data;
  (void)size;
  return false;
}

Mesh load_obj(const char *path, char *name, vec4 color) {
  (void)path;
  (void)name;
  (void)color;
  return (Mesh){0};
}

int main(void) {
  Scene initial = {0};
  Mesh initial_meshes[2] = {0};
  initial_meshes[0].indexCount = 6;
  initial_meshes[1].vertexCount = 6;
  initial.meshes.items = initial_meshes;
  initial.meshes.count = 2;
  initial.meshes.capacity = 2;
  scene = &initial;
  editor.inspector.selected_mesh_index = -1;
  editor.hierarchy.selected_index = -1;
  assert(obs_scene_buffers_init(&initial, "Main", NULL));

  bool needs_load = false;
  ObsSceneBuffer *gltf = obs_scene_buffer_open_async(
      "tests/fixtures/async-triangle.gltf", &needs_load);
  assert(gltf && needs_load);
  assert(obs_scene_buffer_asset_state(gltf) == OBS_SCENE_ASSET_LOADING);
  assert(obs_scene_buffer_count() == 2);
  assert(obs_scene_buffer_for_scene(obs_scene_buffer_scene(gltf)) == gltf);
  assert(obs_scene_buffer_find_name("Main") == obs_scene_buffer_current());
  Scene *preview_scene = obs_scene_buffer_scene(gltf);
  Mesh preview_meshes[1] = {0};
  preview_meshes[0].indexCount = 3;
  preview_scene->meshes.items = preview_meshes;
  preview_scene->meshes.count = 1;
  preview_scene->meshes.capacity = 1;
  int next_mesh = -1;
  assert(obs_scene_buffer_cycle_mesh_index(obs_scene_buffer_first(), 0,
                                           &next_mesh));
  assert(next_mesh == 1);
  assert(obs_scene_buffer_cycle_mesh_index(gltf, 0, &next_mesh));
  assert(next_mesh == 0);
  assert(obs_scene_buffer_mesh_count(obs_scene_buffer_first()) == 2);
  assert(obs_scene_buffer_mesh_count(gltf) == 1);
  assert(obs_scene_buffer_triangle_count(obs_scene_buffer_first()) == 4);
  assert(obs_scene_buffer_triangle_count(gltf) == 1);
  assert(obs_scene_buffer_cycle_mesh_index(gltf, 99, &next_mesh));
  assert(next_mesh == 0);
  assert(!obs_scene_buffer_cycle_mesh_index(NULL, 0, &next_mesh));
  preview_scene->meshes.count = 0;
  assert(!obs_scene_buffer_cycle_mesh_index(gltf, 0, &next_mesh));
  preview_scene->meshes.count = 1;

  ObsSceneBuffer *same = obs_scene_buffer_open_async(
      "tests/fixtures/async-triangle.gltf", &needs_load);
  assert(same == gltf && !needs_load);
  assert(obs_scene_buffer_count() == 2);

  obs_scene_buffer_set_asset_state(gltf, OBS_SCENE_ASSET_FAILED);
  same = obs_scene_buffer_open_async("tests/fixtures/async-triangle.gltf",
                                     &needs_load);
  assert(same == gltf && needs_load);
  assert(obs_scene_buffer_asset_state(gltf) == OBS_SCENE_ASSET_LOADING);
  obs_scene_buffer_set_asset_state(gltf, OBS_SCENE_ASSET_READY);
  same = obs_scene_buffer_open_async("tests/fixtures/async-triangle.gltf",
                                     &needs_load);
  assert(same == gltf && !needs_load);

  ObsSceneBuffer *obj =
      obs_scene_buffer_open_async("missing-preview.obj", &needs_load);
  assert(obj && needs_load);
  assert(obs_scene_buffer_asset_state(obj) == OBS_SCENE_ASSET_LOADING);
  assert(obs_scene_buffer_cache_state(obj) == OBS_SCENE_CACHE_NOT_APPLICABLE);
  assert(obs_scene_buffer_count() == 3);

  assert(!obs_scene_buffer_open_async("unsupported.png", &needs_load));
  assert(!needs_load);
  char too_long[FILE_MANAGER_MAX_PATH + 1];
  memset(too_long, 'x', sizeof(too_long) - 1);
  too_long[sizeof(too_long) - 1] = '\0';
  assert(!obs_scene_buffer_open_async(too_long, &needs_load));

  assert(obs_scene_buffer_activate(gltf));
  assert(scene == obs_scene_buffer_scene(gltf));
  ObsSceneBuffer *main_buffer = obs_scene_buffer_find_name("Main");
  assert(main_buffer);
  ObsSceneBufferScope outer_scope = {0};
  assert(obs_scene_buffer_scope_enter(main_buffer, &outer_scope));
  assert(obs_scene_buffer_current() == main_buffer);
  assert(scene == obs_scene_buffer_scene(main_buffer));
  ObsSceneBufferScope nested_scope = {0};
  assert(obs_scene_buffer_scope_enter(gltf, &nested_scope));
  assert(obs_scene_buffer_current() == gltf);
  assert(scene == preview_scene);
  obs_scene_buffer_scope_leave(&nested_scope);
  assert(obs_scene_buffer_current() == main_buffer);
  assert(scene == obs_scene_buffer_scene(main_buffer));
  obs_scene_buffer_scope_leave(&outer_scope);
  assert(obs_scene_buffer_current() == gltf);
  assert(scene == preview_scene);
  obs_scene_buffers_cleanup();
  assert(scene == &initial);
  puts(
      "async scene buffer admission, deduplication, retry and activation PASS");
  return 0;
}
