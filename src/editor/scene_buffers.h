#pragma once

#include "scene.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ObsSceneBuffer ObsSceneBuffer;

typedef struct {
  ObsSceneBuffer *previous_buffer;
  Scene *previous_scene;
  bool active;
} ObsSceneBufferScope;

typedef enum {
  OBS_SCENE_CACHE_NOT_APPLICABLE,
  OBS_SCENE_CACHE_MISS,
  OBS_SCENE_CACHE_HIT
} ObsSceneCacheState;

typedef enum {
  OBS_SCENE_ASSET_READY,
  OBS_SCENE_ASSET_LOADING,
  OBS_SCENE_ASSET_FAILED
} ObsSceneAssetState;

bool obs_scene_buffers_init(Scene *initial_scene, const char *name,
                            const char *source_path);
ObsSceneBuffer *obs_scene_buffer_open(const char *path);
bool obs_scene_buffer_save(ObsSceneBuffer *buffer, const char *path);
ObsSceneBuffer *obs_scene_buffer_open_async(const char *path,
                                            bool *out_needs_load);
ObsSceneBuffer *obs_scene_buffer_create(const char *name);
void obs_scene_buffers_cleanup(void);

size_t obs_scene_buffer_count(void);
ObsSceneBuffer *obs_scene_buffer_first(void);
ObsSceneBuffer *obs_scene_buffer_next(const ObsSceneBuffer *buffer);
bool obs_scene_buffer_token_generation(const void *token, uint64_t *generation);
bool obs_scene_buffer_is_live(const void *token, uint64_t generation);
ObsSceneBuffer *obs_scene_buffer_at(size_t index);
ObsSceneBuffer *obs_scene_buffer_current(void);
ObsSceneBuffer *obs_scene_buffer_find_name(const char *name);
bool obs_scene_buffer_activate(ObsSceneBuffer *buffer);
bool obs_scene_buffer_scope_enter(ObsSceneBuffer *buffer,
                                  ObsSceneBufferScope *scope);
void obs_scene_buffer_scope_leave(ObsSceneBufferScope *scope);
bool obs_scene_buffer_should_animate(ObsSceneBuffer *buffer, uint64_t tick);
bool obs_scene_buffer_needs_alpha_sort(ObsSceneBuffer *buffer,
                                       vec3 camera_position);

Scene *obs_scene_buffer_scene(const ObsSceneBuffer *buffer);
const char *obs_scene_buffer_name(const ObsSceneBuffer *buffer);
const char *obs_scene_buffer_path(const ObsSceneBuffer *buffer);
int obs_scene_buffer_selected_mesh_index(const ObsSceneBuffer *buffer);
ObsSceneCacheState obs_scene_buffer_cache_state(const ObsSceneBuffer *buffer);
ObsSceneAssetState obs_scene_buffer_asset_state(const ObsSceneBuffer *buffer);
void obs_scene_buffer_set_asset_state(ObsSceneBuffer *buffer,
                                      ObsSceneAssetState state);
ObsSceneBuffer *obs_scene_buffer_for_scene(const Scene *target);
size_t obs_scene_buffer_mesh_count(const ObsSceneBuffer *buffer);
size_t obs_scene_buffer_instance_count(const ObsSceneBuffer *buffer);
size_t obs_scene_buffer_triangle_count(const ObsSceneBuffer *buffer);
bool obs_scene_buffer_cycle_mesh_index(const ObsSceneBuffer *buffer,
                                       int current_index, int *next_index);
bool obs_scene_buffer_selected_mesh_bounds_mode(const ObsSceneBuffer *buffer);
void obs_scene_buffer_set_selected_mesh_bounds_mode(ObsSceneBuffer *buffer,
                                                    bool enabled);
bool obs_scene_buffer_capture_camera(ObsSceneBuffer *buffer);
bool obs_scene_buffer_restore_camera(const ObsSceneBuffer *buffer);
void obs_scene_buffer_store_selection(ObsSceneBuffer *buffer, int mesh_index,
                                      int hierarchy_index, int sdf_index);
void obs_scene_buffer_load_selection(const ObsSceneBuffer *buffer,
                                     int *mesh_index, int *hierarchy_index,
                                     int *sdf_index);
