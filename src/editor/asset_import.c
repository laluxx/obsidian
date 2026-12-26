/// asset_import — models loaded in the background
#include "editor_internal.h"
#include "editor_frames.h"
#include "gltf_async.h"
#include "gltf_loader.h"
#include "model_drop.h"
#include "obj.h"
#include "repl_panel.h"

/// State

typedef struct EditorAsyncGltfLoad {
  Scene *target;
  ObsAsyncGltf owner;
  uint64_t ticket;
  char *source_path;
  struct EditorAsyncGltfLoad *next;
} EditorAsyncGltfLoad;
static EditorAsyncGltfLoad *s_async_gltf_loads;
EditorPendingDuplicate ed_pending_duplicate;
typedef struct EditorAsyncObjLoad {
  Scene *target;
  ObsObjAsync *owner;
  struct EditorAsyncObjLoad *next;
} EditorAsyncObjLoad;
static EditorAsyncObjLoad *s_async_obj_loads;

/// Implementation

bool editor_async_gltf_request_for_scene(Scene *target,
                                                const char *path) {
  if (!path || !*path || !target)
    return false;
  EditorAsyncGltfLoad *load = s_async_gltf_loads;
  while (load && load->target != target)
    load = load->next;
  if (!load) {
    load = calloc(1, sizeof(*load));
    if (!load)
      return false;
    load->target = target;
    if (!obs_gltf_async_init(&load->owner, target, &context)) {
      free(load);
      return false;
    }
    load->next = s_async_gltf_loads;
    s_async_gltf_loads = load;
  }
  char *source_path = strdup(path);
  if (!source_path)
    return false;
  const uint64_t ticket = obs_gltf_async_request(&load->owner, path);
  if (!ticket) {
    free(source_path);
    return false;
  }
  free(load->source_path);
  load->source_path = source_path;
  load->ticket = ticket;
  return true;
}

bool editor_async_gltf_request(const char *path) {
  return editor_async_gltf_request_for_scene(scene, path);
}

bool editor_async_gltf_shutdown_quiesced(void) {
  EditorAsyncGltfLoad *load = s_async_gltf_loads;
  while (load) {
    EditorAsyncGltfLoad *next = load->next;
    if (!obs_gltf_async_shutdown_quiesced(&load->owner))
      return false;
    free(load->source_path);
    free(load);
    load = next;
  }
  s_async_gltf_loads = NULL;
  return true;
}

bool editor_async_obj_request_for_scene(Scene *target,
                                               const char *path) {
  if (!path || !*path || !target)
    return false;
  EditorAsyncObjLoad *load = s_async_obj_loads;
  while (load && load->target != target)
    load = load->next;
  bool created = false;
  if (!load) {
    load = calloc(1, sizeof(*load));
    if (!load)
      return false;
    load->owner = obs_obj_async_create();
    if (!load->owner) {
      free(load);
      return false;
    }
    load->target = target;
    load->next = s_async_obj_loads;
    s_async_obj_loads = load;
    created = true;
  }
  if (!obs_obj_async_request(load->owner, target, path,
                             (vec4){1.0f, 1.0f, 1.0f, 1.0f})) {
    if (created) {
      s_async_obj_loads = load->next;
      obs_obj_async_destroy(load->owner);
      free(load);
    }
    return false;
  }
  return true;
}

bool editor_async_obj_request(const char *path) {
  return editor_async_obj_request_for_scene(scene, path);
}

bool editor_async_obj_shutdown_quiesced(void) {
  EditorAsyncObjLoad *load = s_async_obj_loads;
  while (load) {
    EditorAsyncObjLoad *next = load->next;
    obs_obj_async_destroy(load->owner);
    free(load);
    load = next;
  }
  s_async_obj_loads = NULL;
  return true;
}

void editor_async_gltf_poll(void) {
  for (EditorAsyncGltfLoad *load = s_async_gltf_loads; load;
       load = load->next) {
    if (!load->ticket)
      continue;
    ObsGltfAsyncStatus status =
        obs_gltf_async_poll(&load->owner, load->ticket);
    if (status == OBS_GLTF_ASYNC_NEEDS_COOK) {
      ObsSceneBuffer *buffer = obs_scene_buffer_for_scene(load->target);
      ObsSceneBufferScope scope = {0};
      if (buffer && load->source_path &&
          obs_scene_buffer_scope_enter(buffer, &scope)) {
        // The worker has joined without publishing. Cook on the owner thread
        // in the destination buffer, including previews in another frame.
        const bool loaded = load_gltf(load->source_path, load->target);
        obs_scene_buffer_scope_leave(&scope);
        status = loaded ? OBS_GLTF_ASYNC_PUBLISHED : OBS_GLTF_ASYNC_FAILED;
      }
    }
    if (status == OBS_GLTF_ASYNC_PUBLISHED) {
      load->ticket = 0; /* whoever waited for it may ask for the next one */
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      const bool is_preview =
          preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING;
      const bool is_duplicate = ed_pending_duplicate.active &&
                                ed_pending_duplicate.target == load->target;
      bool placed = false;
      if (load->target->gltf_instance_count > 0) {
        GLTFInstance *instance =
            &load->target
                 ->gltf_instances[load->target->gltf_instance_count - 1];
        free(instance->source_path);
        instance->source_path =
            load->source_path ? strdup(load->source_path) : NULL;
        const int first = instance->mesh_count > 0 ? (int)instance->mesh_start_index : -1;
        placed = !is_preview && !is_duplicate && model_drop_arrived(load->target, first);
        if (!placed && !is_preview && !is_duplicate && scene == load->target &&
            first >= 0)
          (void)hierarchy_select_gltf(instance);
        if (is_preview && instance->mesh_count > 0)
          obs_scene_buffer_store_selection(
              preview_buffer, (int)instance->mesh_start_index, -1, -1);
      }
      if (is_preview) {
        obs_scene_buffer_set_asset_state(preview_buffer, OBS_SCENE_ASSET_READY);
        obs_editor_frames_model_loaded(preview_buffer);
      }
      if (is_duplicate) {
        if (editor_duplicate_complete_async())
          message(MSG_SUCCESS, "Duplicate ready; position and confirm");
        else
          message(MSG_ERROR, "Could not duplicate selected glTF object");
      } else if (!placed) {
        message(MSG_SUCCESS, "Model loaded");
      }
    } else if (status == OBS_GLTF_ASYNC_NEEDS_COOK) {
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      if (preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(preview_buffer,
                                         OBS_SCENE_ASSET_FAILED);
      if (ed_pending_duplicate.active &&
          ed_pending_duplicate.target == load->target)
        editor_duplicate_snapshot_clear(&ed_pending_duplicate);
      message(MSG_ERROR,
              "glTF needs unsupported async cooking; scene unchanged");
      const char *reason =
          load->owner.source_plan_error == OBS_GLTF_PLAN_OK
              ? "This asset needs the synchronous cook path; async preview "
                "does not run it."
              : obs_gltf_plan_error_name(load->owner.source_plan_error);
      (void)obs_repl_panel_show_diagnostic(load->source_path, reason);
      load->ticket = 0;
      (void)model_drop_arrived(load->target, -1);
    } else if (status == OBS_GLTF_ASYNC_FAILED ||
               status == OBS_GLTF_ASYNC_CANCELLED ||
               status == OBS_GLTF_ASYNC_QUARANTINED) {
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      if (preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(preview_buffer,
                                         OBS_SCENE_ASSET_FAILED);
      if (ed_pending_duplicate.active &&
          ed_pending_duplicate.target == load->target)
        editor_duplicate_snapshot_clear(&ed_pending_duplicate);
      message(MSG_ERROR, "That model could not be loaded");
      load->ticket = 0;
      if (status != OBS_GLTF_ASYNC_CANCELLED) {
        const char *reason =
            load->owner.source_plan_error == OBS_GLTF_PLAN_OK
                ? "Parsing succeeded; asynchronous upload or publication "
                  "failed."
                : obs_gltf_plan_error_name(load->owner.source_plan_error);
        (void)obs_repl_panel_show_diagnostic(load->source_path, reason);
      }
      (void)model_drop_arrived(load->target, -1);
    }
  }
}

void editor_async_obj_poll(void) {
  EditorAsyncObjLoad **link = &s_async_obj_loads;
  while (*link) {
    EditorAsyncObjLoad *load = *link;
    int32_t mesh_index = -1;
    ObsObjAsyncStatus status = obs_obj_async_poll(load->owner, &mesh_index);
    if (status == OBS_OBJ_ASYNC_PENDING) {
      link = &load->next;
      continue;
    }
    ObsSceneBuffer *buffer = obs_scene_buffer_for_scene(load->target);
    Scene *target = load->target;
    bool preview = false;
    if (status == OBS_OBJ_ASYNC_PUBLISHED) {
      if (buffer &&
          obs_scene_buffer_asset_state(buffer) == OBS_SCENE_ASSET_LOADING) {
        preview = true;
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_READY);
        obs_scene_buffer_store_selection(buffer, mesh_index, -1, -1);
        if (scene == load->target)
          inspector_select_mesh(mesh_index);
      }

    } else {
      if (buffer &&
          obs_scene_buffer_asset_state(buffer) == OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
      mesh_index = -1;
      message(MSG_ERROR, "That model could not be loaded");
      (void)obs_repl_panel_show_diagnostic(
          obs_scene_buffer_path(buffer),
          "OBJ staging or publication failed; the scene was not updated.");
    }
    *link = load->next;
    obs_obj_async_destroy(load->owner);
    free(load);
    /* Last: the next one may be asked for in there, at the head of the list. */
    if (!preview && !model_drop_arrived(target, mesh_index) && mesh_index >= 0) {
      if (scene == target)
        inspector_select_mesh(mesh_index);
      message(MSG_SUCCESS, "Model loaded");
    }
    return; /* the list may have changed; the others are asked in the next frame */
  }
}
