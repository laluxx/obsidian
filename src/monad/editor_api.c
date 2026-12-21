#include "editor_api.h"

#include "editor.h"
#include "editor_frames.h"
#include "foreign.h"
#include "scene.h"
#include "scene_buffers.h"
#include "scene_variables.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#define EDITOR_REF "obsidian.editor"
#define SELECTION_REF "obsidian.editor-selection"
#define EDITOR_WINDOW_REF "obsidian.editor-window"
#define EDITOR_SCENE_BUFFER_REF "obsidian.scene-buffer"

static bool editor_ref(monad_value_t *value, ObsMonadRuntime *host,
                       monad_error_t *error) {
  return obs_host_require(value, host, EDITOR_REF, &editor,
                          host ? host->generation : 0, error);
}

static bool selection_ref(monad_value_t *value, ObsMonadRuntime *host,
                          monad_error_t *error) {
  return obs_host_require(value, host, SELECTION_REF, &editor.inspector,
                          host ? host->generation : 0, error);
}

static bool mutation_allowed(monad_error_t *error) {
  return obs_monad_runtime_mutation_allowed() ||
         (obs_host_invalid(
              error, "editor writes are forbidden during Monad publication"),
          false);
}

static monad_status_t current_editor(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *context,
                                     monad_error_t *error) {
  (void)args;
  ObsMonadRuntime *host = context;
  if (argc || !out || !obs_host_owner(host) || !editor.initialized)
    return obs_host_invalid(error,
                            "editor is unavailable outside its owner thread");
  return obs_host_borrow(space, host, EDITOR_REF, &editor, host->generation,
                         out, error)
             ? MONAD_OK
         : error ? error->status
                 : MONAD_ERROR_INVALID_ARGUMENT;
}

static monad_status_t selected_window(monad_object_space_t *space, size_t argc,
                                      monad_value_t *const *args,
                                      monad_value_t **out, void *context,
                                      monad_error_t *error) {
  (void)args;
  ObsMonadRuntime *host = context;
  if (argc || !out || !obs_host_owner(host))
    return obs_host_invalid(error,
                            "selected-window requires the engine owner thread");
  uint64_t generation = 0;
  void *token = obs_editor_frames_selected_window_token(&generation);
  if (!token) {
    *out = monad_value_nil(space);
    return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
  }
  return monad_value_intern_host_ref(space, EDITOR_WINDOW_REF, token,
                                     obs_host_epoch(host, generation), out,
                                     error) == MONAD_OK
             ? MONAD_OK
         : error ? error->status
                 : MONAD_ERROR_INVALID_ARGUMENT;
}

static monad_status_t window_live(monad_object_space_t *space, size_t argc,
                                  monad_value_t *const *args,
                                  monad_value_t **out, void *context,
                                  monad_error_t *error) {
  ObsMonadRuntime *host = context;
  if (argc != 1 || !args || !out || !obs_host_owner(host))
    return obs_host_invalid(error,
                            "window-live? expects an editor window object");
  void *token = NULL;
  uint64_t received_epoch = 0;
  if (monad_value_host_ref(args[0], EDITOR_WINDOW_REF, &token, &received_epoch,
                           error) != MONAD_OK)
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  uint64_t generation = 0;
  const bool live =
      obs_editor_frames_window_token_generation(token, &generation) &&
      received_epoch == obs_host_epoch(host, generation);
  *out = monad_value_bool(space, live);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static bool unwrap_window_ref(monad_value_t *value, ObsMonadRuntime *host,
                              void **token, monad_error_t *error) {
  uint64_t epoch = 0;
  if (monad_value_host_ref(value, EDITOR_WINDOW_REF, token, &epoch, error) !=
      MONAD_OK)
    return false;
  uint64_t generation = 0;
  return obs_editor_frames_window_token_generation(*token, &generation) &&
         epoch == obs_host_epoch(host, generation);
}

static bool unwrap_scene_buffer_ref(monad_value_t *value, ObsMonadRuntime *host,
                                    ObsSceneBuffer **buffer,
                                    monad_error_t *error) {
  void *token = NULL;
  uint64_t epoch = 0;
  if (monad_value_host_ref(value, EDITOR_SCENE_BUFFER_REF, &token, &epoch,
                           error) != MONAD_OK)
    return false;
  uint64_t generation = 0;
  if (!obs_scene_buffer_token_generation(token, &generation) ||
      epoch != obs_host_epoch(host, generation))
    return false;
  *buffer = token;
  return true;
}

static monad_status_t window_buffer(monad_object_space_t *space, size_t argc,
                                    monad_value_t *const *args,
                                    monad_value_t **out, void *context,
                                    monad_error_t *error) {
  ObsMonadRuntime *host = context;
  void *token = NULL;
  ObsSceneBuffer *buffer = NULL;
  if (argc != 1 || !args || !out || !obs_host_owner(host) ||
      !unwrap_window_ref(args[0], host, &token, error) ||
      !obs_editor_frames_window_token_buffer(token, &buffer))
    return obs_host_invalid(error, "window-buffer expects a live window");
  uint64_t generation = 0;
  if (!obs_scene_buffer_token_generation(buffer, &generation))
    return obs_host_invalid(error, "window has no live scene buffer");
  return monad_value_intern_host_ref(space, EDITOR_SCENE_BUFFER_REF, buffer,
                                     obs_host_epoch(host, generation), out,
                                     error);
}

static monad_status_t scene_buffer_live(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  ObsMonadRuntime *host = context;
  void *token = NULL;
  uint64_t epoch = 0, generation = 0;
  if (argc != 1 || !args || !out || !obs_host_owner(host) ||
      monad_value_host_ref(args[0], EDITOR_SCENE_BUFFER_REF, &token, &epoch,
                           error) != MONAD_OK)
    return obs_host_invalid(error, "scene-buffer-live? expects a scene buffer");
  const bool live = obs_scene_buffer_token_generation(token, &generation) &&
                    epoch == obs_host_epoch(host, generation);
  *out = monad_value_bool(space, live);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t scene_buffer_name(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  ObsSceneBuffer *buffer = NULL;
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      !unwrap_scene_buffer_ref(args[0], context, &buffer, error))
    return obs_host_invalid(error, "scene-buffer-name expects a live buffer");
  const char *name = obs_scene_buffer_name(buffer);
  return monad_value_make_string(space, name, strlen(name), out, error);
}

static monad_status_t scene_buffer_path(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  ObsSceneBuffer *buffer = NULL;
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      !unwrap_scene_buffer_ref(args[0], context, &buffer, error))
    return obs_host_invalid(error, "scene-buffer-path expects a live buffer");
  const char *path = obs_scene_buffer_path(buffer);
  if (!path || !*path) {
    *out = monad_value_nil(space);
    return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
  }
  return monad_value_make_string(space, path, strlen(path), out, error);
}

static monad_status_t current_scene_buffer(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *context,
                                           monad_error_t *error) {
  (void)args;
  ObsMonadRuntime *host = context;
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (argc || !out || !obs_host_owner(host) || !buffer)
    return obs_host_invalid(error,
                            "current-scene-buffer requires an active scene");
  uint64_t generation = 0;
  if (!obs_scene_buffer_token_generation(buffer, &generation))
    return obs_host_invalid(error, "current scene buffer is no longer live");
  return monad_value_intern_host_ref(space, EDITOR_SCENE_BUFFER_REF, buffer,
                                     obs_host_epoch(host, generation), out,
                                     error);
}

static monad_status_t scene_buffer_list(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  (void)args;
  ObsMonadRuntime *host = context;
  const size_t count = obs_scene_buffer_count();
  if (argc || !out || !obs_host_owner(host))
    return obs_host_invalid(error, "scene-buffer-list expects no arguments");
  if (count > SIZE_MAX / sizeof(ObsSceneBuffer *))
    return obs_host_invalid(error, "scene buffer list exceeds host limits");
  ObsSceneBuffer **buffers = count ? malloc(count * sizeof(*buffers)) : NULL;
  if (count && !buffers)
    return MONAD_ERROR_OUT_OF_MEMORY;
  size_t index = 0;
  for (ObsSceneBuffer *buffer = obs_scene_buffer_first(); buffer;
       buffer = obs_scene_buffer_next(buffer)) {
    if (index == count) {
      free(buffers);
      return obs_host_invalid(error, "scene buffer registry changed");
    }
    buffers[index++] = buffer;
  }
  ObsSceneBuffer *current = obs_scene_buffer_current();
  for (size_t i = 1; i < index; ++i) {
    if (buffers[i] != current)
      continue;
    memmove(&buffers[1], &buffers[0], i * sizeof(*buffers));
    buffers[0] = current;
    break;
  }
  monad_value_t *list = monad_value_nil(space);
  if (!list) {
    free(buffers);
    return MONAD_ERROR_OUT_OF_MEMORY;
  }
  while (index) {
    ObsSceneBuffer *buffer = buffers[--index];
    uint64_t generation = 0;
    monad_value_t *reference = NULL;
    monad_value_t *next = NULL;
    if (!obs_scene_buffer_token_generation(buffer, &generation) ||
        monad_value_intern_host_ref(space, EDITOR_SCENE_BUFFER_REF, buffer,
                                    obs_host_epoch(host, generation),
                                    &reference, error) != MONAD_OK ||
        monad_value_cons(space, reference, list, &next, error) != MONAD_OK) {
      if (reference)
        monad_value_release(reference);
      monad_value_release(list);
      free(buffers);
      return error && error->status ? error->status : MONAD_ERROR_OUT_OF_MEMORY;
    }
    monad_value_release(reference);
    monad_value_release(list);
    list = next;
  }
  free(buffers);
  *out = list;
  return MONAD_OK;
}

static monad_status_t find_scene_buffer(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  ObsMonadRuntime *host = context;
  const char *name = NULL;
  size_t length = 0;
  if (argc != 1 || !args || !out || !obs_host_owner(host) ||
      monad_value_kind(args[0]) != MONAD_VALUE_STRING ||
      monad_value_bytes(args[0], &name, &length, error) != MONAD_OK || !name ||
      memchr(name, '\0', length))
    return obs_host_invalid(error, "find-scene-buffer expects a scene name");
  char *copy = strndup(name, length);
  if (!copy)
    return MONAD_ERROR_OUT_OF_MEMORY;
  ObsSceneBuffer *buffer = obs_scene_buffer_find_name(copy);
  free(copy);
  if (!buffer) {
    *out = monad_value_nil(space);
    return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
  }
  uint64_t generation = 0;
  if (!obs_scene_buffer_token_generation(buffer, &generation))
    return obs_host_invalid(error, "scene buffer is no longer live");
  return monad_value_intern_host_ref(space, EDITOR_SCENE_BUFFER_REF, buffer,
                                     obs_host_epoch(host, generation), out,
                                     error);
}

static monad_status_t create_scene_buffer(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *context,
                                          monad_error_t *error) {
  ObsMonadRuntime *host = context;
  const char *name = NULL;
  size_t length = 0;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !obs_host_owner(host) ||
      monad_value_kind(args[0]) != MONAD_VALUE_STRING ||
      monad_value_bytes(args[0], &name, &length, error) != MONAD_OK || !name ||
      memchr(name, '\0', length))
    return obs_host_invalid(error, "create-scene-buffer expects a scene name");
  char *copy = strndup(name, length);
  if (!copy)
    return MONAD_ERROR_OUT_OF_MEMORY;
  ObsSceneBuffer *buffer = obs_scene_buffer_create(copy);
  free(copy);
  if (!buffer)
    return obs_host_invalid(error, "could not create scene buffer");
  uint64_t generation = 0;
  if (!obs_scene_buffer_token_generation(buffer, &generation))
    return obs_host_invalid(error, "created scene buffer is not live");
  return monad_value_intern_host_ref(space, EDITOR_SCENE_BUFFER_REF, buffer,
                                     obs_host_epoch(host, generation), out,
                                     error);
}

static monad_status_t switch_to_scene_buffer(monad_object_space_t *space,
                                             size_t argc,
                                             monad_value_t *const *args,
                                             monad_value_t **out, void *context,
                                             monad_error_t *error) {
  ObsMonadRuntime *host = context;
  ObsSceneBuffer *buffer = NULL;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !obs_host_owner(host) ||
      !unwrap_scene_buffer_ref(args[0], host, &buffer, error))
    return obs_host_invalid(error,
                            "switch-to-scene expects a live scene buffer");
  ObsEditorFrame *frame = obs_editor_frame_current();
  const bool switched = frame ? obs_editor_frame_set_buffer(frame, buffer)
                              : obs_scene_buffer_activate(buffer);
  *out = monad_value_bool(space, switched);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t call_with_scene(monad_object_space_t *space,
                                      ObsSceneBuffer *buffer,
                                      monad_value_t *procedure,
                                      monad_value_t **out,
                                      monad_error_t *error) {
  const char *name = NULL;
  size_t minimum_arity = 0, maximum_arity = 0;
  if (monad_value_procedure_info(procedure, &name, &minimum_arity,
                                 &maximum_arity, error) != MONAD_OK ||
      minimum_arity > 0)
    return obs_host_invalid(error,
                            "scene scope expects a zero-argument procedure");
  (void)name;
  (void)maximum_arity;
  ObsSceneBufferScope scope = {0};
  if (!obs_scene_buffer_scope_enter(buffer, &scope))
    return obs_host_invalid(error, "could not enter scene context");
  const monad_status_t status =
      monad_value_call(space, procedure, 0, NULL, out, error);
  obs_scene_buffer_scope_leave(&scope);
  return status;
}

static monad_status_t with_scene(monad_object_space_t *space, size_t argc,
                                 monad_value_t *const *args,
                                 monad_value_t **out, void *context,
                                 monad_error_t *error) {
  ObsMonadRuntime *host = context;
  ObsSceneBuffer *buffer = NULL;
  if (argc != 2 || !args || !out || !obs_host_owner(host) ||
      !unwrap_scene_buffer_ref(args[0], host, &buffer, error))
    return obs_host_invalid(
        error, "with-scene expects a live scene buffer and procedure");
  return call_with_scene(space, buffer, args[1], out, error);
}

static monad_status_t with_current_scene(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *context,
                                         monad_error_t *error) {
  if (argc != 1 || !args || !out || !obs_host_owner(context))
    return obs_host_invalid(
        error, "with-current-scene expects a zero-argument procedure");
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (!buffer)
    return obs_host_invalid(error, "there is no current scene buffer");
  return call_with_scene(space, buffer, args[0], out, error);
}

static monad_status_t set_window_buffer(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *context,
                                        monad_error_t *error) {
  ObsMonadRuntime *host = context;
  void *token = NULL;
  ObsSceneBuffer *buffer = NULL;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !obs_host_owner(host) ||
      !unwrap_window_ref(args[0], host, &token, error) ||
      !unwrap_scene_buffer_ref(args[1], host, &buffer, error))
    return obs_host_invalid(
        error, "set-window-buffer! expects a live window and scene buffer");
  *out = monad_value_bool(
      space, obs_editor_frames_set_window_token_buffer(token, buffer));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t
selected_mesh_bounds_mode(monad_object_space_t *space, size_t argc,
                          monad_value_t *const *args, monad_value_t **out,
                          void *context, monad_error_t *error) {
  (void)args;
  if (argc || !out || !obs_host_owner(context))
    return obs_host_invalid(
        error, "selected-mesh-bounds-mode? requires the engine thread");
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (!buffer)
    return obs_host_invalid(error, "there is no current scene buffer");
  *out = monad_value_bool(space,
                          obs_scene_buffer_selected_mesh_bounds_mode(buffer));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t
set_selected_mesh_bounds_mode(monad_object_space_t *space, size_t argc,
                              monad_value_t *const *args, monad_value_t **out,
                              void *context, monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      monad_value_kind(args[0]) != MONAD_VALUE_BOOL)
    return obs_host_invalid(error,
                            "selected-mesh-bounds-mode! expects a Boolean");
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (!buffer)
    return obs_host_invalid(error, "there is no current scene buffer");
  obs_scene_buffer_set_selected_mesh_bounds_mode(buffer,
                                                 monad_value_is_true(args[0]));
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t variable_symbol(const monad_value_t *value,
                                      monad_error_t *error) {
  if (value && monad_value_kind(value) == MONAD_VALUE_SYMBOL)
    return MONAD_OK;
  return obs_host_invalid(error, "scene variable name must be a Symbol");
}

static monad_status_t variable_global_set(monad_object_space_t *space,
                                          const monad_value_t *symbol,
                                          monad_value_t *value,
                                          monad_error_t *error) {
  const char *name = NULL;
  size_t length = 0;
  monad_dynamic_binding_t *binding = NULL;
  monad_error_t lookup_error = {0};
  if (monad_value_bytes(symbol, &name, &length, error) != MONAD_OK || !name ||
      !length || memchr(name, '\0', length))
    return obs_host_invalid(error, "invalid Monad variable symbol");
  if (monad_dynamic_find(space, name, &binding, &lookup_error) != MONAD_OK ||
      !binding || monad_dynamic_binding_is_function_bound(binding))
    return obs_host_invalid(error, "Monad variable has no mutable global cell");
  return monad_dynamic_binding_set(binding, value, error);
}

static monad_status_t set_default_variable(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *context,
                                           monad_error_t *error) {
  ObsMonadRuntime *host = context;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !obs_host_owner(host) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error, "set-default! expects a Symbol and value");
  monad_status_t status =
      obs_monad_scene_variable_default_set(space, args[0], args[1], error);
  if (status != MONAD_OK)
    return status;
  const char *name = NULL;
  size_t name_length = 0;
  monad_dynamic_binding_t *binding = NULL;
  monad_error_t lookup_error = {0};
  if (monad_value_bytes(args[0], &name, &name_length, &lookup_error) ==
          MONAD_OK &&
      name && name_length && !memchr(name, '\0', name_length) &&
      monad_dynamic_find(space, name, &binding, &lookup_error) == MONAD_OK &&
      binding && !monad_dynamic_binding_is_function_bound(binding))
    status = monad_dynamic_binding_set(binding, args[1], error);
  if (status != MONAD_OK)
    return status;
  monad_value_retain(args[1]);
  *out = args[1];
  return MONAD_OK;
}

static monad_status_t default_variable(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error, "default-value expects a Symbol");
  *out = obs_monad_scene_variable_default(space, args[0], error);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t default_variable_p(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *context,
                                         monad_error_t *error) {
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error, "default-variable? expects a Symbol");
  *out = monad_value_bool(space, obs_monad_scene_variable_default_p(args[0]));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t default_variable_names(monad_object_space_t *space,
                                             size_t argc,
                                             monad_value_t *const *args,
                                             monad_value_t **out, void *context,
                                             monad_error_t *error) {
  (void)args;
  if (argc || !out || !obs_host_owner(context))
    return obs_host_invalid(error, "buffer-default-variables expects no args");
  *out = obs_monad_scene_variable_default_names(space, error);
  return *out ? MONAD_OK : error ? error->status : MONAD_ERROR_OUT_OF_MEMORY;
}

static bool optional_scene_buffer(ObsMonadRuntime *host, size_t argc,
                                  monad_value_t *const *args, size_t index,
                                  ObsSceneBuffer **buffer,
                                  monad_error_t *error) {
  if (argc <= index) {
    *buffer = obs_scene_buffer_current();
    return *buffer != NULL;
  }
  return unwrap_scene_buffer_ref(args[index], host, buffer, error);
}

static monad_status_t buffer_local_value(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *context,
                                         monad_error_t *error) {
  if ((argc != 1 && argc != 2) || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "buffer-local-value expects a Symbol and optional "
                            "scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 1, &buffer, error))
    return obs_host_invalid(error, "buffer-local-value expects a live buffer");
  *out = obs_monad_scene_variable_get(space, args[0], buffer, error);
  return *out ? MONAD_OK : error ? error->status : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t set_buffer_variable(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *context,
                                          monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error, "buffer-set! expects a Symbol and value");
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (!buffer)
    return obs_host_invalid(error, "there is no current scene buffer");
  const monad_status_t status =
      obs_monad_scene_variable_set(args[0], args[1], buffer, error);
  if (status != MONAD_OK)
    return status;
  (void)space;
  monad_value_retain(args[1]);
  *out = args[1];
  return MONAD_OK;
}

static monad_status_t set_variable(monad_object_space_t *space, size_t argc,
                                   monad_value_t *const *args,
                                   monad_value_t **out, void *context,
                                   monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error, "set expects a Symbol and value");
  ObsSceneBuffer *buffer = obs_scene_buffer_current();
  if (!buffer)
    return obs_host_invalid(error, "there is no current scene buffer");
  monad_status_t status = MONAD_OK;
  if (obs_monad_scene_variable_local_if_set_p(args[0], buffer))
    status = obs_monad_scene_variable_set(args[0], args[1], buffer, error);
  else
    status = variable_global_set(space, args[0], args[1], error);
  if (status != MONAD_OK)
    return status;
  monad_value_retain(args[1]);
  *out = args[1];
  return MONAD_OK;
}

static monad_status_t local_variable_p(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  if ((argc != 1 && argc != 2) || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "local-variable? expects a Symbol and optional "
                            "scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 1, &buffer, error))
    return obs_host_invalid(error, "local-variable? expects a live buffer");
  *out = monad_value_bool(space,
                          obs_monad_scene_variable_local_p(args[0], buffer));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t
local_variable_if_set_p(monad_object_space_t *space, size_t argc,
                        monad_value_t *const *args, monad_value_t **out,
                        void *context, monad_error_t *error) {
  if ((argc != 1 && argc != 2) || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "local-variable-if-set? expects a Symbol and "
                            "optional scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 1, &buffer, error))
    return obs_host_invalid(error,
                            "local-variable-if-set? expects a live buffer");
  *out = monad_value_bool(
      space, obs_monad_scene_variable_local_if_set_p(args[0], buffer));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t make_local_variable(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *context,
                                          monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if ((argc != 1 && argc != 2) || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "make-local-variable expects a Symbol and optional "
                            "scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 1, &buffer, error))
    return obs_host_invalid(error, "make-local-variable expects a live buffer");
  if (!obs_monad_scene_variable_make_local(space, args[0], buffer, error))
    return error && error->status != MONAD_OK ? error->status
                                              : MONAD_ERROR_OUT_OF_MEMORY;
  monad_value_retain(args[0]);
  *out = args[0];
  return MONAD_OK;
}

static monad_status_t
make_variable_buffer_local(monad_object_space_t *space, size_t argc,
                           monad_value_t *const *args, monad_value_t **out,
                           void *context, monad_error_t *error) {
  (void)space;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "make-variable-buffer-local expects a Symbol");
  if (!obs_monad_scene_variable_make_auto_local(args[0], error))
    return error && error->status != MONAD_OK ? error->status
                                              : MONAD_ERROR_OUT_OF_MEMORY;
  monad_value_retain(args[0]);
  *out = args[0];
  return MONAD_OK;
}

static monad_status_t
automatically_buffer_local_p(monad_object_space_t *space, size_t argc,
                             monad_value_t *const *args, monad_value_t **out,
                             void *context, monad_error_t *error) {
  if (argc != 1 || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "automatically-buffer-local? expects a Symbol");
  *out =
      monad_value_bool(space, obs_monad_scene_variable_auto_local_p(args[0]));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t kill_local_variable(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *context,
                                          monad_error_t *error) {
  (void)space;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if ((argc != 1 && argc != 2) || !args || !out || !obs_host_owner(context) ||
      variable_symbol(args[0], error) != MONAD_OK)
    return obs_host_invalid(error,
                            "kill-local-variable expects a Symbol and optional "
                            "scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 1, &buffer, error))
    return obs_host_invalid(error, "kill-local-variable expects a live buffer");
  obs_monad_scene_variable_kill_local(args[0], buffer);
  monad_value_retain(args[0]);
  *out = args[0];
  return MONAD_OK;
}

static monad_status_t
kill_all_local_variables(monad_object_space_t *space, size_t argc,
                         monad_value_t *const *args, monad_value_t **out,
                         void *context, monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc > 1 || (argc && !args) || !out || !obs_host_owner(context))
    return obs_host_invalid(
        error, "kill-all-local-variables expects an optional scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 0, &buffer, error))
    return obs_host_invalid(error,
                            "kill-all-local-variables expects a live buffer");
  obs_monad_scene_variable_kill_all(buffer);
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t buffer_local_variables(monad_object_space_t *space,
                                             size_t argc,
                                             monad_value_t *const *args,
                                             monad_value_t **out, void *context,
                                             monad_error_t *error) {
  if (argc > 1 || (argc && !args) || !out || !obs_host_owner(context))
    return obs_host_invalid(
        error, "buffer-local-variables expects an optional scene buffer");
  ObsSceneBuffer *buffer = NULL;
  if (!optional_scene_buffer(context, argc, args, 0, &buffer, error))
    return obs_host_invalid(error,
                            "buffer-local-variables expects a live buffer");
  *out = obs_monad_scene_variables_list(space, buffer, error);
  return *out ? MONAD_OK : error ? error->status : MONAD_ERROR_OUT_OF_MEMORY;
}

static bool
register_scene_variable_arity(ObsMonadRuntime *host, const char *name,
                              size_t minimum_arity, size_t maximum_arity,
                              ObsHostCallback callback, monad_error_t *error) {
  monad_dynamic_procedure_descriptor_t descriptor;
  monad_dynamic_procedure_descriptor_init(&descriptor);
  descriptor.name = name;
  descriptor.docstring = "Scene-buffer-local variable operation.";
  descriptor.minimum_arity = minimum_arity;
  descriptor.maximum_arity = maximum_arity;
  descriptor.function = callback;
  descriptor.context = host;
  monad_dynamic_binding_t *binding = NULL;
  return monad_dynamic_define_procedure(host->space, &descriptor, &binding,
                                        error) == MONAD_OK;
}

static bool register_optional_scene_variable_api(ObsMonadRuntime *host,
                                                 monad_error_t *error) {
  return register_scene_variable_arity(host, "buffer-local-value", 1, 2,
                                       buffer_local_value, error) &&
         register_scene_variable_arity(host, "local-variable?", 1, 2,
                                       local_variable_p, error) &&
         register_scene_variable_arity(host, "local-variable-if-set?", 1, 2,
                                       local_variable_if_set_p, error) &&
         register_scene_variable_arity(host, "make-local-variable", 1, 2,
                                       make_local_variable, error) &&
         register_scene_variable_arity(host, "kill-local-variable", 1, 2,
                                       kill_local_variable, error) &&
         register_scene_variable_arity(host, "kill-all-local-variables", 0, 1,
                                       kill_all_local_variables, error) &&
         register_scene_variable_arity(host, "buffer-local-variables", 0, 1,
                                       buffer_local_variables, error);
}

static monad_status_t editor_selection(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  ObsMonadRuntime *host = context;
  if (argc != 1 || !args || !out || !editor_ref(args[0], host, error))
    return obs_host_invalid(error, "editor-selection expects a live editor");
  return obs_host_borrow(space, host, SELECTION_REF, &editor.inspector,
                         host->generation, out, error)
             ? MONAD_OK
         : error ? error->status
                 : MONAD_ERROR_INVALID_ARGUMENT;
}

static monad_status_t selection_mesh_index(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *context,
                                           monad_error_t *error) {
  if (argc != 1 || !args || !out || !selection_ref(args[0], context, error))
    return obs_host_invalid(error,
                            "selection-mesh-index expects a live selection");
  return monad_value_make_i64(space, editor.inspector.selected_mesh_index, out,
                              error);
}

static monad_status_t selection_set_mesh(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *context,
                                         monad_error_t *error) {
  int64_t index = -1;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !selection_ref(args[0], context, error) ||
      monad_value_as_i64(args[1], &index, error) != MONAD_OK || index < -1 ||
      index > INT_MAX || (index >= 0 && (uint64_t)index >= scene->meshes.count))
    return obs_host_invalid(error,
                            "selection-mesh! expects -1 or a live mesh index");
  if (index < 0)
    inspector_deselect();
  else
    inspector_select_mesh((int)index);
  *out = monad_value_bool(space, true);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t selection_node_count(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *context,
                                           monad_error_t *error) {
  if (argc != 1 || !args || !out || !selection_ref(args[0], context, error) ||
      scene->tree.count < 0 || scene->tree.count > SCENE_TREE_MAX_NODES)
    return obs_host_invalid(error,
                            "selection-node-count expects a valid selection");
  int64_t count = 0;
  for (int32_t i = 0; i < scene->tree.count; ++i)
    count += scene->tree.nodes[i].selected;
  return monad_value_make_i64(space, count, out, error);
}

static monad_status_t selection_node_index(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *context,
                                           monad_error_t *error) {
  int64_t ordinal = -1;
  if (argc != 2 || !args || !out || !selection_ref(args[0], context, error) ||
      monad_value_as_i64(args[1], &ordinal, error) != MONAD_OK || ordinal < 0 ||
      scene->tree.count < 0 || scene->tree.count > SCENE_TREE_MAX_NODES)
    return obs_host_invalid(
        error,
        "selection-node-index expects a nonnegative selected-node ordinal");
  for (int32_t i = 0; i < scene->tree.count; ++i) {
    if (!scene->tree.nodes[i].selected)
      continue;
    if (ordinal-- == 0)
      return monad_value_make_i64(space, i, out, error);
  }
  return obs_host_invalid(error, "selected-node ordinal is out of range");
}

static monad_status_t transform_begin(monad_object_space_t *space, size_t argc,
                                      monad_value_t *const *args,
                                      monad_value_t **out, void *context,
                                      monad_error_t *error) {
  int64_t mode = -1;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !editor_ref(args[0], context, error) ||
      monad_value_as_i64(args[1], &mode, error) != MONAD_OK ||
      mode < EDITOR_TRANSFORM_TRANSLATE || mode > EDITOR_TRANSFORM_ROTATE)
    return obs_host_invalid(
        error, "editor-transform-begin! expects a live editor and mode 0 or 1");
  *out = monad_value_bool(space,
                          editor_transform_begin((EditorTransformMode)mode));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_mode(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *context,
                                     monad_error_t *error) {
  int64_t mode = -1;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !editor_ref(args[0], context, error) ||
      monad_value_as_i64(args[1], &mode, error) != MONAD_OK ||
      mode < EDITOR_TRANSFORM_TRANSLATE || mode > EDITOR_TRANSFORM_ROTATE)
    return obs_host_invalid(error,
                            "editor-transform-mode! expects mode 0 or 1");
  *out = monad_value_bool(space,
                          editor_transform_set_mode((EditorTransformMode)mode));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_axis(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *context,
                                     monad_error_t *error) {
  int64_t axis = -1;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !editor_ref(args[0], context, error) ||
      monad_value_as_i64(args[1], &axis, error) != MONAD_OK ||
      axis < EDITOR_TRANSFORM_AXIS_VIEW || axis > EDITOR_TRANSFORM_AXIS_Z)
    return obs_host_invalid(error,
                            "editor-transform-axis! expects axis 0 through 3");
  *out = monad_value_bool(space,
                          editor_transform_set_axis((EditorTransformAxis)axis));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_snap(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *context,
                                     monad_error_t *error) {
  double step = 0.0;
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !editor_ref(args[0], context, error) ||
      monad_value_as_f64(args[1], &step, error) != MONAD_OK ||
      !isfinite(step) || step < 0.0 || step > 1.0e6)
    return obs_host_invalid(
        error, "editor-transform-snap! expects a finite step in [0, 1000000]");
  *out = monad_value_bool(space, editor_transform_set_snap((float)step));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_origin(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !editor_ref(args[0], context, error))
    return obs_host_invalid(error,
                            "editor-transform-origin! expects a live editor");
  *out = monad_value_bool(space, editor_transform_reset_origin());
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_zero(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *context,
                                     monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 1 || !args || !out || !editor_ref(args[0], context, error))
    return obs_host_invalid(error,
                            "editor-transform-zero! expects a live editor");
  *out = monad_value_bool(space, editor_transform_zero());
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_finish(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  if (!mutation_allowed(error))
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  if (argc != 2 || !args || !out || !editor_ref(args[0], context, error) ||
      monad_value_kind(args[1]) != MONAD_VALUE_BOOL)
    return obs_host_invalid(
        error, "editor-transform-finish! expects an editor and Boolean");
  *out = monad_value_bool(
      space, editor_transform_finish(monad_value_is_true(args[1])));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t transform_active(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *context,
                                       monad_error_t *error) {
  if (argc != 1 || !args || !out || !editor_ref(args[0], context, error))
    return obs_host_invalid(error,
                            "editor-transform-active? expects a live editor");
  *out = monad_value_bool(space, editor_transform_active());
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

bool obs_monad_register_editor_api(ObsMonadRuntime *host,
                                   monad_error_t *error) {
  if (!obs_monad_scene_variables_init(host->space, error))
    return false;
  static const ObsHostBinding entries[] = {
      {"editor", "Borrow the live editor capability.", 0, current_editor, NULL},
      {"obs-current-editor", "Borrow the live editor capability.", 0,
       current_editor, NULL},
      {"selected-window", "Borrow the selected per-frame editor window.", 0,
       selected_window, NULL},
      {"window-live?",
       "Test whether a generation-checked editor window is live.", 1,
       window_live, NULL},
      {"window-buffer", "Read the scene buffer displayed in a window.", 1,
       window_buffer, NULL},
      {"scene-buffer-live?",
       "Test whether a generation-checked scene buffer is live.", 1,
       scene_buffer_live, NULL},
      {"scene-buffer-name", "Read a live scene buffer's name.", 1,
       scene_buffer_name, NULL},
      {"scene-buffer-path", "Read a scene buffer's source path or nil.", 1,
       scene_buffer_path, NULL},
      {"current-scene-buffer", "Read the dynamically current scene buffer.", 0,
       current_scene_buffer, NULL},
      {"scene-buffer-list", "List live scene buffers, current buffer first.", 0,
       scene_buffer_list, NULL},
      {"find-scene-buffer", "Find a live scene buffer by name.", 1,
       find_scene_buffer, NULL},
      {"create-scene-buffer", "Create an empty, unsaved scene buffer.", 1,
       create_scene_buffer, NULL},
      {"switch-to-scene", "Display a scene buffer in the selected pane.", 1,
       switch_to_scene_buffer, NULL},
      {"with-scene",
       "Call a zero-argument procedure with a dynamically current scene "
       "buffer.",
       2, with_scene, NULL},
      {"with-current-scene",
       "Call a zero-argument procedure with the current scene buffer.", 1,
       with_current_scene, NULL},
      {"set-window-buffer!", "Set the scene buffer displayed in a window.", 2,
       set_window_buffer, NULL},
      {"selected-mesh-bounds-mode?",
       "Read the current scene buffer's bounds minor-mode state.", 0,
       selected_mesh_bounds_mode, NULL},
      {"selected-mesh-bounds-mode!",
       "Set the current scene buffer's bounds minor-mode state.", 1,
       set_selected_mesh_bounds_mode, NULL},
      {"set-default!",
       "Set a variable's default and update its global binding when present.",
       2, set_default_variable, NULL},
      {"setq-default", "Set a variable's default value.", 2,
       set_default_variable, NULL},
      {"default-value", "Read a scene-variable default.", 1, default_variable,
       NULL},
      {"default-variable?", "Test whether a variable has a default.", 1,
       default_variable_p, NULL},
      {"buffer-default-variables", "List variables with scene defaults.", 0,
       default_variable_names, NULL},
      {"buffer-set!", "Set a variable in the current scene buffer.", 2,
       set_buffer_variable, NULL},
      {"set", "Set a local or global variable using buffer-local rules.", 2,
       set_variable, NULL},
      {"setq-impl", "Set a variable using buffer-local rules.", 2, set_variable,
       NULL},
      {"make-variable-buffer-local",
       "Mark a variable automatically scene-local on assignment.", 1,
       make_variable_buffer_local, NULL},
      {"automatically-buffer-local?",
       "Test whether a variable is automatically scene-local.", 1,
       automatically_buffer_local_p, NULL},
      {"editor-selection", "Borrow the editor's live selection view.", 1,
       editor_selection, NULL},
      {"selection-mesh-index", "Active inspector mesh index, or -1.", 1,
       selection_mesh_index, NULL},
      {"selection-mesh!", "Select a mesh by index; -1 clears selection.", 2,
       selection_set_mesh, NULL},
      {"selection-node-count", "Number of selected hierarchy nodes.", 1,
       selection_node_count, NULL},
      {"selection-node-index",
       "Hierarchy node index at a selected-node ordinal.", 2,
       selection_node_index, NULL},
      {"editor-transform-begin!",
       "Begin translate (0) or rotate (1) on the current selection.", 2,
       transform_begin, NULL},
      {"editor-transform-mode!", "Set active translate (0) or rotate (1) mode.",
       2, transform_mode, NULL},
      {"editor-transform-axis!",
       "Constrain the active transform: view=0, X=1, Y=2, Z=3.", 2,
       transform_axis, NULL},
      {"editor-transform-snap!",
       "Set translation grid spacing in meters; zero disables snapping.", 2,
       transform_snap, NULL},
      {"editor-transform-origin!",
       "Commit a translation that moves the active object's origin to world "
       "zero.",
       1, transform_origin, NULL},
      {"editor-transform-zero!",
       "Reset selected rotation; in translation mode reset the active origin.",
       1, transform_zero, NULL},
      {"editor-transform-finish!",
       "Commit (True) or cancel (False) the active transform.", 2,
       transform_finish, NULL},
      {"editor-transform-active?",
       "Whether an editor transform transaction is active.", 1,
       transform_active, NULL},
  };
  return obs_host_register(host, entries, sizeof(entries) / sizeof(entries[0]),
                           error) &&
         register_optional_scene_variable_api(host, error);
}
