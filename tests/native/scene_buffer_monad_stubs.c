#include "../../src/monad/scene_variables.h"

void obs_monad_scene_variables_forget_buffer(const ObsSceneBuffer *buffer) {
  (void)buffer;
}

bool obs_monad_scene_variable_bool(const ObsSceneBuffer *buffer,
                                   const char *name, bool fallback) {
  (void)buffer;
  (void)name;
  return fallback;
}

bool obs_monad_scene_variable_set_bool(const ObsSceneBuffer *buffer,
                                       const char *name, bool value) {
  (void)buffer;
  (void)name;
  (void)value;
  return false;
}
