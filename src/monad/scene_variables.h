#ifndef OBSIDIAN_MONAD_SCENE_VARIABLES_H
#define OBSIDIAN_MONAD_SCENE_VARIABLES_H

#include <stdbool.h>
#include <stddef.h>

#include <monad/embed.h>

typedef struct ObsSceneBuffer ObsSceneBuffer;

bool obs_monad_scene_variables_init(monad_object_space_t *space,
                                    monad_error_t *error);
void obs_monad_scene_variables_clear(void);
void obs_monad_scene_variables_forget_buffer(const ObsSceneBuffer *buffer);
bool obs_monad_scene_variable_bool(const ObsSceneBuffer *buffer,
                                   const char *name, bool fallback);
bool obs_monad_scene_variable_set_bool(const ObsSceneBuffer *buffer,
                                       const char *name, bool value);

monad_status_t obs_monad_scene_variable_default_set(monad_object_space_t *space,
                                                    const monad_value_t *symbol,
                                                    monad_value_t *value,
                                                    monad_error_t *error);
monad_value_t *obs_monad_scene_variable_default(monad_object_space_t *space,
                                                const monad_value_t *symbol,
                                                monad_error_t *error);
bool obs_monad_scene_variable_default_p(const monad_value_t *symbol);
monad_value_t *
obs_monad_scene_variable_default_names(monad_object_space_t *space,
                                       monad_error_t *error);
monad_value_t *obs_monad_scene_variable_get(monad_object_space_t *space,
                                            const monad_value_t *symbol,
                                            const ObsSceneBuffer *buffer,
                                            monad_error_t *error);
monad_status_t obs_monad_scene_variable_set(const monad_value_t *symbol,
                                            monad_value_t *value,
                                            const ObsSceneBuffer *buffer,
                                            monad_error_t *error);
bool obs_monad_scene_variable_local_p(const monad_value_t *symbol,
                                      const ObsSceneBuffer *buffer);
bool obs_monad_scene_variable_local_if_set_p(const monad_value_t *symbol,
                                             const ObsSceneBuffer *buffer);
bool obs_monad_scene_variable_make_local(monad_object_space_t *space,
                                         const monad_value_t *symbol,
                                         const ObsSceneBuffer *buffer,
                                         monad_error_t *error);
bool obs_monad_scene_variable_make_auto_local(const monad_value_t *symbol,
                                              monad_error_t *error);
bool obs_monad_scene_variable_auto_local_p(const monad_value_t *symbol);
void obs_monad_scene_variable_kill_local(const monad_value_t *symbol,
                                         const ObsSceneBuffer *buffer);
void obs_monad_scene_variable_kill_all(const ObsSceneBuffer *buffer);
monad_value_t *obs_monad_scene_variables_list(monad_object_space_t *space,
                                              const ObsSceneBuffer *buffer,
                                              monad_error_t *error);
void obs_monad_scene_variable_release(monad_value_t *value);

#endif
