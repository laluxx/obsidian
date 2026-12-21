#include "scene_variables.h"

#include "runtime.h"
#include "scene_buffers.h"

#include <stdlib.h>
#include <string.h>

#define SCENE_VARIABLE_NAME_MAX 128

typedef struct SceneVariable {
  char name[SCENE_VARIABLE_NAME_MAX];
  monad_value_t *value;
  struct SceneVariable *next;
} SceneVariable;

typedef struct SceneVariableBuffer {
  const ObsSceneBuffer *buffer;
  SceneVariable *variables;
  struct SceneVariableBuffer *next;
} SceneVariableBuffer;

static SceneVariable *s_defaults;
static SceneVariableBuffer *s_buffers;
static SceneVariable *s_automatic;

static const char *symbol_name(const monad_value_t *symbol) {
  const char *bytes = NULL;
  size_t length = 0;
  if (!symbol || monad_value_kind(symbol) != MONAD_VALUE_SYMBOL ||
      monad_value_bytes(symbol, &bytes, &length, NULL) != MONAD_OK || !bytes ||
      length == 0 || length >= SCENE_VARIABLE_NAME_MAX ||
      memchr(bytes, '\0', length))
    return NULL;
  return bytes;
}

static SceneVariable *find_name(SceneVariable *variables, const char *name) {
  for (; variables; variables = variables->next)
    if (strcmp(variables->name, name) == 0)
      return variables;
  return NULL;
}

static SceneVariable *find_variable(SceneVariable *variables,
                                    const monad_value_t *symbol) {
  const char *name = symbol_name(symbol);
  return name ? find_name(variables, name) : NULL;
}

static SceneVariableBuffer *find_buffer(const ObsSceneBuffer *buffer,
                                        bool create) {
  for (SceneVariableBuffer *entry = s_buffers; entry; entry = entry->next)
    if (entry->buffer == buffer)
      return entry;
  if (!create || !buffer)
    return NULL;
  SceneVariableBuffer *entry = calloc(1, sizeof(*entry));
  if (!entry)
    return NULL;
  entry->buffer = buffer;
  entry->next = s_buffers;
  s_buffers = entry;
  return entry;
}

static bool set_value(SceneVariable **variables, const char *name,
                      monad_value_t *value) {
  SceneVariable *entry = find_name(*variables, name);
  if (!entry) {
    entry = calloc(1, sizeof(*entry));
    if (!entry)
      return false;
    memcpy(entry->name, name, strlen(name) + 1);
    entry->next = *variables;
    *variables = entry;
  }
  monad_value_retain(value);
  monad_value_t *previous = entry->value;
  entry->value = value;
  if (previous)
    monad_value_release(previous);
  return true;
}

static void free_variables(SceneVariable *variables) {
  while (variables) {
    SceneVariable *next = variables->next;
    if (variables->value)
      monad_value_release(variables->value);
    free(variables);
    variables = next;
  }
}

bool obs_monad_scene_variables_init(monad_object_space_t *space,
                                    monad_error_t *error) {
  monad_value_t *symbol = NULL;
  monad_value_t *value = monad_value_bool(space, false);
  if (!value || monad_value_intern_symbol(space, "show-selected-mesh-bounds",
                                          &symbol, error) != MONAD_OK) {
    if (value)
      monad_value_release(value);
    return false;
  }
  const bool ok = obs_monad_scene_variable_default_p(symbol) ||
                  obs_monad_scene_variable_default_set(space, symbol, value,
                                                       error) == MONAD_OK;
  const bool local_ok =
      ok && obs_monad_scene_variable_make_auto_local(symbol, error);
  monad_value_release(symbol);
  monad_value_release(value);
  return local_ok;
}

void obs_monad_scene_variables_clear(void) {
  free_variables(s_defaults);
  s_defaults = NULL;
  free_variables(s_automatic);
  s_automatic = NULL;
  SceneVariableBuffer *buffer = s_buffers;
  while (buffer) {
    SceneVariableBuffer *next = buffer->next;
    free_variables(buffer->variables);
    free(buffer);
    buffer = next;
  }
  s_buffers = NULL;
}

void obs_monad_scene_variables_forget_buffer(const ObsSceneBuffer *buffer) {
  SceneVariableBuffer **cursor = &s_buffers;
  while (*cursor) {
    SceneVariableBuffer *entry = *cursor;
    if (entry->buffer != buffer) {
      cursor = &entry->next;
      continue;
    }
    *cursor = entry->next;
    free_variables(entry->variables);
    free(entry);
    return;
  }
}

bool obs_monad_scene_variable_bool(const ObsSceneBuffer *buffer,
                                   const char *name, bool fallback) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  SceneVariable *entry = locals ? find_name(locals->variables, name) : NULL;
  if (!entry)
    entry = find_name(s_defaults, name);
  if (!entry || !entry->value ||
      monad_value_kind(entry->value) != MONAD_VALUE_BOOL)
    return fallback;
  return monad_value_is_true(entry->value) != 0;
}

bool obs_monad_scene_variable_set_bool(const ObsSceneBuffer *buffer,
                                       const char *name, bool value) {
  if (!buffer || !name || !*name || strlen(name) >= SCENE_VARIABLE_NAME_MAX)
    return false;
  SceneVariableBuffer *locals = find_buffer(buffer, true);
  ObsMonadRuntime *host = obs_monad_engine();
  monad_value_t *boolean =
      host && host->space ? monad_value_bool(host->space, value) : NULL;
  if (!locals || !boolean)
    return false;
  const bool ok = set_value(&locals->variables, name, boolean);
  monad_value_release(boolean);
  return ok;
}

monad_status_t obs_monad_scene_variable_default_set(monad_object_space_t *space,
                                                    const monad_value_t *symbol,
                                                    monad_value_t *value,
                                                    monad_error_t *error) {
  const char *name = symbol_name(symbol);
  (void)space;
  (void)error;
  if (!name || !value)
    return MONAD_ERROR_INVALID_ARGUMENT;
  return set_value(&s_defaults, name, value) ? MONAD_OK
                                             : MONAD_ERROR_OUT_OF_MEMORY;
}

monad_value_t *obs_monad_scene_variable_default(monad_object_space_t *space,
                                                const monad_value_t *symbol,
                                                monad_error_t *error) {
  SceneVariable *entry = find_variable(s_defaults, symbol);
  if (entry && entry->value) {
    monad_value_retain(entry->value);
    return entry->value;
  }
  const char *name = symbol_name(symbol);
  monad_dynamic_binding_t *binding = NULL;
  monad_error_t lookup_error = {0};
  if (name &&
      monad_dynamic_find(space, name, &binding, &lookup_error) == MONAD_OK &&
      binding && !monad_dynamic_binding_is_function_bound(binding) &&
      monad_dynamic_binding_is_bound(binding)) {
    monad_value_t *value = NULL;
    if (monad_dynamic_binding_get(binding, &value, error) == MONAD_OK)
      return value;
  }
  return monad_value_nil(space);
}

bool obs_monad_scene_variable_default_p(const monad_value_t *symbol) {
  return find_variable(s_defaults, symbol) != NULL;
}

monad_value_t *
obs_monad_scene_variable_default_names(monad_object_space_t *space,
                                       monad_error_t *error) {
  monad_value_t *result = monad_value_nil(space);
  if (!result)
    return NULL;
  for (SceneVariable *entry = s_defaults; entry; entry = entry->next) {
    monad_value_t *symbol = NULL;
    monad_value_t *next = NULL;
    if (monad_value_intern_symbol(space, entry->name, &symbol, error) !=
            MONAD_OK ||
        monad_value_cons(space, symbol, result, &next, error) != MONAD_OK) {
      if (symbol)
        monad_value_release(symbol);
      monad_value_release(result);
      return NULL;
    }
    monad_value_release(symbol);
    monad_value_release(result);
    result = next;
  }
  return result;
}

monad_value_t *obs_monad_scene_variable_get(monad_object_space_t *space,
                                            const monad_value_t *symbol,
                                            const ObsSceneBuffer *buffer,
                                            monad_error_t *error) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  SceneVariable *entry =
      locals ? find_variable(locals->variables, symbol) : NULL;
  if (entry && entry->value) {
    monad_value_retain(entry->value);
    return entry->value;
  }
  return obs_monad_scene_variable_default(space, symbol, error);
}

monad_status_t obs_monad_scene_variable_set(const monad_value_t *symbol,
                                            monad_value_t *value,
                                            const ObsSceneBuffer *buffer,
                                            monad_error_t *error) {
  const char *name = symbol_name(symbol);
  SceneVariableBuffer *locals = find_buffer(buffer, true);
  (void)error;
  if (!name || !value || !locals)
    return name && value ? MONAD_ERROR_OUT_OF_MEMORY
                         : MONAD_ERROR_INVALID_ARGUMENT;
  return set_value(&locals->variables, name, value) ? MONAD_OK
                                                    : MONAD_ERROR_OUT_OF_MEMORY;
}

bool obs_monad_scene_variable_local_p(const monad_value_t *symbol,
                                      const ObsSceneBuffer *buffer) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  return locals && find_variable(locals->variables, symbol);
}

bool obs_monad_scene_variable_local_if_set_p(const monad_value_t *symbol,
                                             const ObsSceneBuffer *buffer) {
  return obs_monad_scene_variable_local_p(symbol, buffer) ||
         obs_monad_scene_variable_auto_local_p(symbol);
}

bool obs_monad_scene_variable_make_local(monad_object_space_t *space,
                                         const monad_value_t *symbol,
                                         const ObsSceneBuffer *buffer,
                                         monad_error_t *error) {
  if (obs_monad_scene_variable_local_p(symbol, buffer))
    return true;
  monad_value_t *value = obs_monad_scene_variable_default(space, symbol, error);
  if (!value)
    return false;
  const bool ok =
      obs_monad_scene_variable_set(symbol, value, buffer, error) == MONAD_OK;
  monad_value_release(value);
  return ok;
}

bool obs_monad_scene_variable_make_auto_local(const monad_value_t *symbol,
                                              monad_error_t *error) {
  const char *name = symbol_name(symbol);
  ObsMonadRuntime *host = obs_monad_engine();
  monad_value_t *marker =
      host && host->space ? monad_value_bool(host->space, true) : NULL;
  if (!name || !marker) {
    if (marker)
      monad_value_release(marker);
    if (error) {
      error->status =
          name ? MONAD_ERROR_OUT_OF_MEMORY : MONAD_ERROR_INVALID_ARGUMENT;
      error->message = name ? "could not allocate scene-local marker"
                            : "scene-local variable name must be a Symbol";
    }
    return false;
  }
  const bool ok = set_value(&s_automatic, name, marker);
  monad_value_release(marker);
  if (!ok && error) {
    error->status = MONAD_ERROR_OUT_OF_MEMORY;
    error->message = "could not store automatically-local variable";
  }
  return ok;
}

bool obs_monad_scene_variable_auto_local_p(const monad_value_t *symbol) {
  return find_variable(s_automatic, symbol) != NULL;
}

void obs_monad_scene_variable_kill_local(const monad_value_t *symbol,
                                         const ObsSceneBuffer *buffer) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  if (!locals)
    return;
  const char *name = symbol_name(symbol);
  if (!name)
    return;
  SceneVariable **cursor = &locals->variables;
  while (*cursor) {
    SceneVariable *entry = *cursor;
    if (strcmp(entry->name, name) != 0) {
      cursor = &entry->next;
      continue;
    }
    *cursor = entry->next;
    if (entry->value)
      monad_value_release(entry->value);
    free(entry);
    return;
  }
}

void obs_monad_scene_variable_kill_all(const ObsSceneBuffer *buffer) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  if (!locals)
    return;
  free_variables(locals->variables);
  locals->variables = NULL;
}

monad_value_t *obs_monad_scene_variables_list(monad_object_space_t *space,
                                              const ObsSceneBuffer *buffer,
                                              monad_error_t *error) {
  SceneVariableBuffer *locals = find_buffer(buffer, false);
  monad_value_t *result = monad_value_nil(space);
  if (!result)
    return NULL;
  for (SceneVariable *entry = locals ? locals->variables : NULL; entry;
       entry = entry->next) {
    monad_value_t *symbol = NULL;
    monad_value_t *pair = NULL;
    monad_value_t *next = NULL;
    if (monad_value_intern_symbol(space, entry->name, &symbol, error) !=
            MONAD_OK ||
        monad_value_cons(space, symbol, entry->value, &pair, error) !=
            MONAD_OK ||
        monad_value_cons(space, pair, result, &next, error) != MONAD_OK) {
      if (symbol)
        monad_value_release(symbol);
      if (pair)
        monad_value_release(pair);
      monad_value_release(result);
      return NULL;
    }
    monad_value_release(symbol);
    monad_value_release(pair);
    monad_value_release(result);
    result = next;
  }
  return result;
}

void obs_monad_scene_variable_release(monad_value_t *value) {
  if (value)
    monad_value_release(value);
}
