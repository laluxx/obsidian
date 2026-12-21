#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "camera.h"

typedef struct ObsEditorWindowNode ObsEditorWindowNode;

typedef enum {
  OBS_EDITOR_WINDOW_SPLIT_NONE,
  OBS_EDITOR_WINDOW_SPLIT_RIGHT,
  OBS_EDITOR_WINDOW_SPLIT_BELOW
} ObsEditorWindowSplit;

typedef struct {
  float x;
  float y;
  float width;
  float height;
  bool selected;
  float modeline_active_mix;
  const void *buffer;
  const Camera *camera;
  int selected_mesh;
  int selected_hierarchy;
  int selected_sdf;
  bool modeline_visible;
  bool modeline_reserved;
  bool modeline_only;
} ObsEditorWindowRect;

typedef struct {
  ObsEditorWindowSplit split;
  float x;
  float y;
  float width;
  float height;
} ObsEditorWindowDivider;

typedef struct {
  ObsEditorWindowNode *root;
  ObsEditorWindowNode *selected;
  size_t window_count;
  float width;
  float height;
  void *dragging_split;
  float drag_start_ratio;
  float drag_start_x;
  float drag_start_y;
  bool drag_from_modeline;
  bool drag_selected_first;
} ObsEditorWindowManager;

typedef void (*ObsEditorWindowRectVisitor)(const ObsEditorWindowRect *rect,
                                           void *userdata);
typedef void (*ObsEditorWindowDividerVisitor)(
    const ObsEditorWindowDivider *divider, void *userdata);

void obs_editor_window_manager_init(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_clone(ObsEditorWindowManager *destination,
                                     const ObsEditorWindowManager *source);
bool obs_editor_window_manager_copy_selected_content(
    ObsEditorWindowManager *destination, const ObsEditorWindowManager *source);
void obs_editor_window_manager_cleanup(ObsEditorWindowManager *manager);
void obs_editor_window_manager_layout(ObsEditorWindowManager *manager,
                                      float width, float height);
bool obs_editor_window_manager_split_below(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_split_right(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_other(ObsEditorWindowManager *manager,
                                     int64_t count);
bool obs_editor_window_manager_swap(ObsEditorWindowManager *manager,
                                    int64_t count);
bool obs_editor_window_manager_resize_selected(ObsEditorWindowManager *manager,
                                               float delta);
bool obs_editor_window_manager_resize_selected_toward(
    ObsEditorWindowManager *manager, int direction, float amount);
bool obs_editor_window_manager_balance(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_begin_divider_drag(
    ObsEditorWindowManager *manager, float x, float y, float hit_width,
    bool show_vertical_dividers);
bool obs_editor_window_manager_begin_modeline_drag(
    ObsEditorWindowManager *manager, float x, float y, float hit_height);
bool obs_editor_window_manager_select_modeline_at(
    ObsEditorWindowManager *manager, float x, float y, float hit_height);
bool obs_editor_window_manager_drag_divider(ObsEditorWindowManager *manager,
                                            float x, float y);
void obs_editor_window_manager_end_divider_drag(
    ObsEditorWindowManager *manager);
void obs_editor_window_manager_tick_modelines(ObsEditorWindowManager *manager,
                                              float delta_seconds,
                                              float duration, bool eased);
bool obs_editor_window_manager_delete(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_delete_others(ObsEditorWindowManager *manager);
bool obs_editor_window_manager_select_at(ObsEditorWindowManager *manager,
                                         float x, float y);
size_t obs_editor_window_manager_count(const ObsEditorWindowManager *manager);
void obs_editor_window_manager_set_buffers(ObsEditorWindowManager *manager,
                                           void *buffer);
void *obs_editor_window_manager_selected_buffer(
    const ObsEditorWindowManager *manager);
bool obs_editor_window_manager_set_selected_view(
    ObsEditorWindowManager *manager, const Camera *camera, const vec3 pivot,
    float distance, int selected_mesh, int selected_hierarchy,
    int selected_sdf);
bool obs_editor_window_manager_selected_view(
    const ObsEditorWindowManager *manager, Camera *camera, vec3 pivot,
    float *distance, int *selected_mesh, int *selected_hierarchy,
    int *selected_sdf);
bool obs_editor_window_manager_selected_size(
    const ObsEditorWindowManager *manager, float *width, float *height);
bool obs_editor_window_manager_selected_rect(
    const ObsEditorWindowManager *manager, ObsEditorWindowRect *rect);
bool obs_editor_window_manager_token_buffer(
    const ObsEditorWindowManager *manager, const void *token, void **buffer);
bool obs_editor_window_manager_set_token_buffer(ObsEditorWindowManager *manager,
                                                const void *token,
                                                void *buffer);
void obs_editor_window_manager_visit(
    const ObsEditorWindowManager *manager,
    ObsEditorWindowRectVisitor rect_visitor,
    ObsEditorWindowDividerVisitor divider_visitor, void *userdata);
void *
obs_editor_window_manager_selected_token(const ObsEditorWindowManager *manager);
bool obs_editor_window_manager_token_generation(
    const ObsEditorWindowManager *manager, const void *token,
    uint64_t *generation);
