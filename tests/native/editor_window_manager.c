#include "../../src/editor/editor_window_manager.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static ObsEditorWindowRect rects[8];
static ObsEditorWindowDivider dividers[8];
static size_t rect_count;
static size_t divider_count;

static void collect_rect(const ObsEditorWindowRect *rect, void *userdata) {
  (void)userdata;
  assert(rect_count < sizeof(rects) / sizeof(rects[0]));
  rects[rect_count++] = *rect;
}

static void collect_divider(const ObsEditorWindowDivider *divider,
                            void *userdata) {
  (void)userdata;
  assert(divider_count < sizeof(dividers) / sizeof(dividers[0]));
  dividers[divider_count++] = *divider;
}

static void collect(const ObsEditorWindowManager *manager) {
  rect_count = 0;
  divider_count = 0;
  obs_editor_window_manager_visit(manager, collect_rect, collect_divider, NULL);
}

int main(void) {
  ObsEditorWindowManager modeline_manager;
  int upper_buffer = 10;
  int lower_buffer = 11;
  obs_editor_window_manager_init(&modeline_manager);
  obs_editor_window_manager_set_buffers(&modeline_manager, &upper_buffer);
  obs_editor_window_manager_layout(&modeline_manager, 800.0f, 600.0f);
  collect(&modeline_manager);
  assert(rect_count == 1 && rects[0].modeline_visible &&
         rects[0].modeline_reserved && !rects[0].modeline_only);
  assert(obs_editor_window_manager_split_below(&modeline_manager));
  assert(obs_editor_window_manager_set_token_buffer(
      &modeline_manager,
      obs_editor_window_manager_selected_token(&modeline_manager),
      &lower_buffer));
  obs_editor_window_manager_layout(&modeline_manager, 800.0f, 600.0f);
  collect(&modeline_manager);
  assert(rect_count == 3 && divider_count == 0);
  size_t centered_lines = 0;
  size_t reserved_views = 0;
  const ObsEditorWindowRect *centered = NULL;
  for (size_t i = 0; i < rect_count; ++i) {
    if (rects[i].modeline_only) {
      ++centered_lines;
      centered = &rects[i];
    } else {
      reserved_views += rects[i].modeline_reserved;
      assert(!rects[i].modeline_visible);
    }
  }
  assert(centered_lines == 1 && reserved_views == 1 && centered);
  assert(centered->modeline_visible && centered->selected &&
         centered->buffer == &lower_buffer);
  assert(fabsf(centered->y - 300.0f) < 1.0f);
  const float centered_y = centered->y;
  assert(obs_editor_window_manager_begin_modeline_drag(
      &modeline_manager, 400.0f, centered_y + 10.0f, 20.0f));
  assert(obs_editor_window_manager_drag_divider(&modeline_manager, 400.0f,
                                                centered_y + 30.0f));
  collect(&modeline_manager);
  centered = NULL;
  for (size_t i = 0; i < rect_count; ++i)
    if (rects[i].modeline_only)
      centered = &rects[i];
  assert(centered && centered->y > centered_y + 10.0f);
  obs_editor_window_manager_end_divider_drag(&modeline_manager);
  assert(obs_editor_window_manager_other(&modeline_manager, 1));
  collect(&modeline_manager);
  centered = NULL;
  for (size_t i = 0; i < rect_count; ++i)
    if (rects[i].modeline_only)
      centered = &rects[i];
  assert(centered && centered->buffer == &upper_buffer);
  obs_editor_window_manager_cleanup(&modeline_manager);

  ObsEditorWindowManager vertical_manager;
  int bottom_buffer = 21;
  int top_buffer = 22;
  obs_editor_window_manager_init(&vertical_manager);
  obs_editor_window_manager_set_buffers(&vertical_manager, &bottom_buffer);
  obs_editor_window_manager_layout(&vertical_manager, 640.0f, 480.0f);
  assert(obs_editor_window_manager_split_below(&vertical_manager));
  void *bottom_token =
      obs_editor_window_manager_selected_token(&vertical_manager);
  assert(obs_editor_window_manager_set_token_buffer(
      &vertical_manager, bottom_token, &bottom_buffer));
  assert(
      obs_editor_window_manager_select_at(&vertical_manager, 320.0f, 360.0f));
  assert(obs_editor_window_manager_selected_token(&vertical_manager) !=
         bottom_token);
  assert(obs_editor_window_manager_set_token_buffer(
      &vertical_manager,
      obs_editor_window_manager_selected_token(&vertical_manager),
      &top_buffer));
  assert(
      obs_editor_window_manager_select_at(&vertical_manager, 320.0f, 120.0f));
  assert(obs_editor_window_manager_selected_token(&vertical_manager) ==
         bottom_token);
  assert(obs_editor_window_manager_selected_buffer(&vertical_manager) ==
         &bottom_buffer);
  obs_editor_window_manager_cleanup(&vertical_manager);

  ObsEditorWindowManager manager;
  int first_buffer = 1;
  int second_buffer = 2;
  obs_editor_window_manager_init(&manager);
  assert(obs_editor_window_manager_count(&manager) == 1);
  obs_editor_window_manager_set_buffers(&manager, &first_buffer);
  Camera initial_view = {0};
  vec3 initial_pivot = {1.0f, 2.0f, 3.0f};
  initial_view.position[0] = 3.0f;
  assert(obs_editor_window_manager_set_selected_view(
      &manager, &initial_view, initial_pivot, 9.0f, 4, 5, 6));
  void *first_token = obs_editor_window_manager_selected_token(&manager);
  uint64_t first_generation = 0;
  assert(obs_editor_window_manager_token_generation(&manager, first_token,
                                                    &first_generation));
  assert(first_generation != 0);
  obs_editor_window_manager_layout(&manager, 640.0f, 480.0f);
  ObsEditorWindowRect single_rect;
  assert(obs_editor_window_manager_selected_rect(&manager, &single_rect));
  assert(single_rect.modeline_visible && single_rect.modeline_reserved);
  assert(fabsf(single_rect.y) < 0.001f);
  assert(obs_editor_window_manager_split_right(&manager));
  assert(obs_editor_window_manager_count(&manager) == 2);
  assert(!obs_editor_window_manager_token_generation(&manager, first_token,
                                                     &first_generation));
  void *split_token = obs_editor_window_manager_selected_token(&manager);
  void *split_buffer = NULL;
  assert(split_token != first_token);
  assert(obs_editor_window_manager_token_buffer(&manager, split_token,
                                                &split_buffer));
  assert(split_buffer == &first_buffer);
  assert(obs_editor_window_manager_set_token_buffer(&manager, split_token,
                                                    &second_buffer));
  assert(obs_editor_window_manager_selected_buffer(&manager) == &second_buffer);
  collect(&manager);
  assert(rect_count == 2 && divider_count == 1);
  assert(rects[0].modeline_visible && rects[1].modeline_visible);
  assert(rects[0].buffer == &second_buffer && rects[1].buffer == &first_buffer);
  assert(dividers[0].split == OBS_EDITOR_WINDOW_SPLIT_RIGHT);
  assert(fabsf(dividers[0].x - 319.5f) < 1.0f);
  assert(rects[0].selected && !rects[1].selected);
  assert(fabsf(rects[0].width - 319.5f) < 1.0f);
  assert(fabsf(rects[1].x - 320.5f) < 1.0f);

  Camera first_view = {0};
  int selected_mesh = -1;
  int selected_hierarchy = -1;
  int selected_sdf = -1;
  first_view.position[0] = 8.0f;
  assert(obs_editor_window_manager_set_selected_view(
      &manager, &first_view, initial_pivot, 8.0f, 10, 11, 12));
  assert(obs_editor_window_manager_select_at(&manager, 480.0f, 240.0f));
  Camera second_view = {0};
  vec3 second_pivot = {0.0f, 0.0f, 0.0f};
  float second_distance = 0.0f;
  assert(obs_editor_window_manager_selected_view(
      &manager, &second_view, second_pivot, &second_distance, &selected_mesh,
      &selected_hierarchy, &selected_sdf));
  assert(second_view.position[0] == 3.0f);
  assert(second_pivot[0] == 1.0f && second_pivot[1] == 2.0f &&
         second_pivot[2] == 3.0f && second_distance == 9.0f);
  assert(selected_mesh == 4 && selected_hierarchy == 5 && selected_sdf == 6);
  second_view.position[0] = 16.0f;
  second_pivot[0] = 7.0f;
  assert(obs_editor_window_manager_set_selected_view(
      &manager, &second_view, second_pivot, 16.0f, 20, 21, 22));
  assert(obs_editor_window_manager_select_at(&manager, 100.0f, 240.0f));
  Camera restored_first_view = {0};
  float restored_distance = 0.0f;
  assert(obs_editor_window_manager_selected_view(
      &manager, &restored_first_view, NULL, &restored_distance, &selected_mesh,
      &selected_hierarchy, &selected_sdf));
  assert(restored_first_view.position[0] == 8.0f);
  assert(restored_distance == 8.0f);
  assert(selected_mesh == 10 && selected_hierarchy == 11 && selected_sdf == 12);

  assert(!obs_editor_window_manager_select_at(&manager, 100.0f, 240.0f));
  assert(obs_editor_window_manager_swap(&manager, 1));
  assert(obs_editor_window_manager_selected_buffer(&manager) == &second_buffer);
  assert(obs_editor_window_manager_swap(&manager, -1));
  assert(obs_editor_window_manager_selected_buffer(&manager) == &second_buffer);
  assert(obs_editor_window_manager_resize_selected(&manager, 10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 329.5f) < 1.0f);
  assert(obs_editor_window_manager_resize_selected(&manager, -10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 319.5f) < 1.0f);
  assert(obs_editor_window_manager_resize_selected_toward(&manager, -1, 10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 309.5f) < 1.0f);
  assert(!obs_editor_window_manager_resize_selected_toward(&manager, -1, 0.0f));
  assert(!obs_editor_window_manager_resize_selected_toward(&manager, 1, -1.0f));
  assert(!obs_editor_window_manager_resize_selected_toward(&manager, 1, NAN));
  assert(obs_editor_window_manager_resize_selected_toward(&manager, 1, 10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 319.5f) < 1.0f);
  const float divider_x = rects[0].x + rects[0].width;
  assert(!obs_editor_window_manager_begin_divider_drag(&manager, divider_x,
                                                       240.0f, 8.0f, false));
  assert(obs_editor_window_manager_begin_divider_drag(&manager, divider_x,
                                                      240.0f, 8.0f, true));
  assert(obs_editor_window_manager_drag_divider(&manager, divider_x + 25.0f,
                                                240.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 344.5f) < 1.0f);
  assert(obs_editor_window_manager_drag_divider(&manager, divider_x, 240.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 319.5f) < 1.0f);
  obs_editor_window_manager_end_divider_drag(&manager);
  obs_editor_window_manager_tick_modelines(&manager, 0.05f, 0.2f, true);
  collect(&manager);
  assert(fabsf(rects[0].modeline_active_mix - 0.15625f) < 0.001f);
  assert(rects[0].selected);
  obs_editor_window_manager_tick_modelines(&manager, 0.0f, 0.2f, false);
  collect(&manager);
  assert(rects[0].modeline_active_mix == 1.0f);
  assert(obs_editor_window_manager_resize_selected(&manager, 45.0f));
  assert(obs_editor_window_manager_balance(&manager));
  collect(&manager);
  assert(fabsf(rects[0].width - rects[1].width) < 1.0f);

  assert(obs_editor_window_manager_select_at(&manager, 480.0f, 240.0f));
  assert(!obs_editor_window_manager_resize_selected_toward(&manager, 0, 5.0f));
  assert(obs_editor_window_manager_resize_selected_toward(&manager, -1, 10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 309.5f) < 1.0f);
  assert(obs_editor_window_manager_resize_selected_toward(&manager, 1, 10.0f));
  collect(&manager);
  assert(fabsf(rects[0].width - 319.5f) < 1.0f);
  collect(&manager);
  assert(!rects[0].selected && rects[1].selected);
  assert(obs_editor_window_manager_other(&manager, 1));
  collect(&manager);
  assert(rects[0].selected);
  assert(obs_editor_window_manager_other(&manager, 0));
  collect(&manager);
  assert(!rects[0].selected && rects[1].selected);
  assert(obs_editor_window_manager_other(&manager, -1));
  collect(&manager);
  assert(rects[0].selected);

  assert(obs_editor_window_manager_split_below(&manager));
  assert(obs_editor_window_manager_count(&manager) == 3);
  obs_editor_window_manager_layout(&manager, 640.0f, 480.0f);
  assert(obs_editor_window_manager_balance(&manager));
  collect(&manager);
  assert(rect_count == 3 && divider_count == 2);
  const float first_area = rects[0].width * rects[0].height;
  const float second_area = rects[1].width * rects[1].height;
  const float third_area = rects[2].width * rects[2].height;
  assert(fabsf(first_area - second_area) < 500.0f);
  assert(fabsf(first_area - third_area) < 500.0f);
  assert(dividers[1].split == OBS_EDITOR_WINDOW_SPLIT_BELOW);
  assert(rects[0].selected && !rects[1].selected && !rects[2].selected);
  assert(obs_editor_window_manager_select_at(&manager, 480.0f, 240.0f));
  assert(obs_editor_window_manager_resize_selected(&manager, 10000.0f));
  collect(&manager);
  assert(rects[0].width >= 64.0f && rects[1].width >= 64.0f);
  assert(fabsf(rects[2].width - 575.0f) < 1.0f);
  assert(obs_editor_window_manager_resize_selected(&manager, -255.5f));
  assert(obs_editor_window_manager_select_at(&manager, 100.0f, 100.0f));
  collect(&manager);
  assert(rects[0].selected && !rects[1].selected && !rects[2].selected);
  assert(obs_editor_window_manager_other(&manager, 2));
  collect(&manager);
  assert(!rects[0].selected && !rects[1].selected && rects[2].selected);
  assert(obs_editor_window_manager_other(&manager, -2));
  collect(&manager);
  assert(rects[0].selected && !rects[1].selected && !rects[2].selected);
  assert(obs_editor_window_manager_other(&manager, 0));
  collect(&manager);
  assert(!rects[0].selected && rects[1].selected && !rects[2].selected);

  ObsEditorWindowManager cloned = {0};
  assert(obs_editor_window_manager_clone(&cloned, &manager));
  assert(obs_editor_window_manager_count(&cloned) == 3);
  assert(obs_editor_window_manager_selected_buffer(&cloned) ==
         obs_editor_window_manager_selected_buffer(&manager));
  assert(obs_editor_window_manager_selected_token(&cloned) !=
         obs_editor_window_manager_selected_token(&manager));
  assert(obs_editor_window_manager_delete(&cloned));
  assert(obs_editor_window_manager_count(&cloned) == 2);
  assert(obs_editor_window_manager_count(&manager) == 3);
  obs_editor_window_manager_cleanup(&cloned);

  obs_editor_window_manager_layout(&manager, 100.0f, 480.0f);
  assert(!obs_editor_window_manager_split_right(&manager));
  assert(obs_editor_window_manager_count(&manager) == 3);
  assert(!obs_editor_window_manager_select_at(&manager, NAN, 1.0f));
  assert(obs_editor_window_manager_delete(&manager));
  assert(obs_editor_window_manager_count(&manager) == 2);
  assert(obs_editor_window_manager_delete_others(&manager));
  assert(obs_editor_window_manager_count(&manager) == 1);
  assert(!obs_editor_window_manager_delete(&manager));
  assert(!obs_editor_window_manager_delete_others(&manager));
  assert(!obs_editor_window_manager_token_generation(&manager, split_token,
                                                     &first_generation));
  obs_editor_window_manager_cleanup(&manager);
  assert(obs_editor_window_manager_count(&manager) == 0);

  ObsEditorWindowManager nested = {0};
  obs_editor_window_manager_init(&nested);
  obs_editor_window_manager_layout(&nested, 640.0f, 480.0f);
  assert(obs_editor_window_manager_split_right(&nested));
  assert(obs_editor_window_manager_other(&nested, -1));
  assert(obs_editor_window_manager_split_right(&nested));
  collect(&nested);
  assert(rect_count == 3);
  const float nested_first_width = rects[1].width;
  assert(obs_editor_window_manager_resize_selected_toward(&nested, -1, 10.0f));
  collect(&nested);
  assert(rects[1].width < nested_first_width);
  assert(obs_editor_window_manager_resize_selected_toward(&nested, 1, 10.0f));
  collect(&nested);
  assert(fabsf(rects[1].width - nested_first_width) < 1.0f);
  obs_editor_window_manager_cleanup(&nested);

  ObsEditorWindowManager modeline = {0};
  obs_editor_window_manager_init(&modeline);
  obs_editor_window_manager_layout(&modeline, 640.0f, 480.0f);
  assert(obs_editor_window_manager_split_below(&modeline));
  collect(&modeline);
  const float lower_height = rects[0].height;
  assert(rects[0].selected);
  assert(!obs_editor_window_manager_select_modeline_at(&modeline, 100.0f, 30.0f,
                                                       20.0f));
  assert(obs_editor_window_manager_select_modeline_at(&modeline, 100.0f, 245.0f,
                                                      20.0f));
  collect(&modeline);
  assert(!rects[0].selected && rects[1].selected);
  assert(obs_editor_window_manager_select_modeline_at(&modeline, 100.0f, 5.0f,
                                                      20.0f));
  collect(&modeline);
  assert(rects[0].selected && !rects[1].selected);
  assert(obs_editor_window_manager_begin_modeline_drag(&modeline, 100.0f, 5.0f,
                                                       20.0f));
  assert(obs_editor_window_manager_drag_divider(&modeline, 100.0f, 30.0f));
  collect(&modeline);
  assert(fabsf(rects[0].height - (lower_height + 25.0f)) < 1.0f);
  obs_editor_window_manager_end_divider_drag(&modeline);
  obs_editor_window_manager_cleanup(&modeline);

  puts("Split tree, modeline drag/ease, clone, pane swap, resize and selection "
       "PASS");
  return 0;
}
