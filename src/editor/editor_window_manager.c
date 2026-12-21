#include "editor_window_manager.h"

#include <math.h>
#include <stdlib.h>

#define OBS_EDITOR_WINDOW_MIN_SIZE 64.0f
#define OBS_EDITOR_WINDOW_DIVIDER_SIZE 1.0f
#define OBS_EDITOR_WINDOW_SPLIT_RATIO 0.5f
#define OBS_EDITOR_WINDOW_MAX_COUNT 16

typedef struct ObsEditorWindowNode {
  uint64_t foreign_generation;
  struct ObsEditorWindowNode *parent;
  struct ObsEditorWindowNode *first;
  struct ObsEditorWindowNode *second;
  ObsEditorWindowSplit split;
  float split_ratio;
  float x;
  float y;
  float width;
  float height;
  float modeline_active_mix;
  float modeline_start_mix;
  float modeline_transition_elapsed;
  bool modeline_target_active;
  void *buffer;
  Camera camera;
  vec3 orbit_pivot;
  float orbit_distance;
  int selected_mesh;
  int selected_hierarchy;
  int selected_sdf;
  bool camera_initialized;
} ObsEditorWindowNode;

static uint64_t s_next_window_generation = 1;
static bool root_center_modeline(const ObsEditorWindowManager *manager);

static ObsEditorWindowNode *window_node_new(void) {
  if (!s_next_window_generation)
    return NULL;
  ObsEditorWindowNode *node = calloc(1, sizeof(ObsEditorWindowNode));
  if (node)
    node->foreign_generation = s_next_window_generation++;
  return node;
}

static void window_node_destroy(ObsEditorWindowNode *node) {
  if (!node)
    return;
  window_node_destroy(node->first);
  window_node_destroy(node->second);
  free(node);
}

void obs_editor_window_manager_init(ObsEditorWindowManager *manager) {
  if (!manager)
    return;
  *manager = (ObsEditorWindowManager){0};
  manager->root = window_node_new();
  if (manager->root) {
    manager->selected = manager->root;
    manager->window_count = 1;
  }
}

static ObsEditorWindowNode *window_node_clone(const ObsEditorWindowNode *source,
                                              ObsEditorWindowNode *parent,
                                              size_t *leaf_count) {
  if (!source)
    return NULL;
  ObsEditorWindowNode *copy = window_node_new();
  if (!copy)
    return NULL;
  copy->parent = parent;
  copy->split = source->split;
  copy->split_ratio = source->split_ratio;
  copy->x = source->x;
  copy->y = source->y;
  copy->width = source->width;
  copy->height = source->height;
  copy->modeline_active_mix = source->modeline_active_mix;
  copy->modeline_start_mix = source->modeline_start_mix;
  copy->modeline_transition_elapsed = source->modeline_transition_elapsed;
  copy->modeline_target_active = source->modeline_target_active;
  copy->buffer = source->buffer;
  copy->camera = source->camera;
  glm_vec3_copy((float *)source->orbit_pivot, copy->orbit_pivot);
  copy->orbit_distance = source->orbit_distance;
  copy->selected_mesh = source->selected_mesh;
  copy->selected_hierarchy = source->selected_hierarchy;
  copy->selected_sdf = source->selected_sdf;
  copy->camera_initialized = source->camera_initialized;
  if (!source->first && !source->second) {
    ++*leaf_count;
  } else {
    copy->first = window_node_clone(source->first, copy, leaf_count);
    copy->second = window_node_clone(source->second, copy, leaf_count);
    if (!copy->first || !copy->second) {
      window_node_destroy(copy);
      return NULL;
    }
  }
  return copy;
}

static const ObsEditorWindowNode *
find_corresponding_node(const ObsEditorWindowNode *source,
                        const ObsEditorWindowNode *copy,
                        const ObsEditorWindowNode *selected) {
  if (!source || !copy)
    return NULL;
  if (source == selected)
    return copy;
  const ObsEditorWindowNode *found =
      find_corresponding_node(source->first, copy->first, selected);
  return found
             ? found
             : find_corresponding_node(source->second, copy->second, selected);
}

bool obs_editor_window_manager_clone(ObsEditorWindowManager *destination,
                                     const ObsEditorWindowManager *source) {
  if (!destination || !source || !source->root || !source->selected ||
      destination == source)
    return false;
  ObsEditorWindowManager copy = {0};
  size_t leaf_count = 0;
  copy.root = window_node_clone(source->root, NULL, &leaf_count);
  if (!copy.root)
    return false;
  copy.selected = (ObsEditorWindowNode *)find_corresponding_node(
      source->root, copy.root, source->selected);
  if (!copy.selected || leaf_count != source->window_count) {
    window_node_destroy(copy.root);
    return false;
  }
  copy.window_count = leaf_count;
  copy.width = source->width;
  copy.height = source->height;
  obs_editor_window_manager_cleanup(destination);
  *destination = copy;
  return true;
}

bool obs_editor_window_manager_copy_selected_content(
    ObsEditorWindowManager *destination, const ObsEditorWindowManager *source) {
  if (!destination || !destination->selected || !source || !source->selected ||
      destination->selected->first || destination->selected->second ||
      source->selected->first || source->selected->second)
    return false;
  ObsEditorWindowNode *target = destination->selected;
  const ObsEditorWindowNode *origin = source->selected;
  target->buffer = origin->buffer;
  target->camera = origin->camera;
  glm_vec3_copy((float *)origin->orbit_pivot, target->orbit_pivot);
  target->orbit_distance = origin->orbit_distance;
  target->selected_mesh = origin->selected_mesh;
  target->selected_hierarchy = origin->selected_hierarchy;
  target->selected_sdf = origin->selected_sdf;
  target->camera_initialized = origin->camera_initialized;
  return true;
}

void obs_editor_window_manager_cleanup(ObsEditorWindowManager *manager) {
  if (!manager)
    return;
  window_node_destroy(manager->root);
  *manager = (ObsEditorWindowManager){0};
}

static void layout_node(ObsEditorWindowNode *node, float x, float y,
                        float width, float height) {
  if (!node)
    return;
  node->x = x;
  node->y = y;
  node->width = width;
  node->height = height;
  if (!node->first || !node->second)
    return;

  if (node->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT) {
    const float usable = fmaxf(0.0f, width - OBS_EDITOR_WINDOW_DIVIDER_SIZE);
    const float ratio = node->split_ratio > 0.0f
                            ? node->split_ratio
                            : OBS_EDITOR_WINDOW_SPLIT_RATIO;
    const float first_width = usable * ratio;
    layout_node(node->first, x, y, first_width, height);
    layout_node(node->second, x + first_width + OBS_EDITOR_WINDOW_DIVIDER_SIZE,
                y, usable - first_width, height);
  } else if (node->split == OBS_EDITOR_WINDOW_SPLIT_BELOW) {
    const float usable = fmaxf(0.0f, height - OBS_EDITOR_WINDOW_DIVIDER_SIZE);
    const float ratio = node->split_ratio > 0.0f
                            ? node->split_ratio
                            : OBS_EDITOR_WINDOW_SPLIT_RATIO;
    const float first_height = usable * ratio;
    layout_node(node->first, x, y, width, first_height);
    layout_node(node->second, x,
                y + first_height + OBS_EDITOR_WINDOW_DIVIDER_SIZE, width,
                usable - first_height);
  }
}

void obs_editor_window_manager_layout(ObsEditorWindowManager *manager,
                                      float width, float height) {
  if (!manager || !manager->root || !isfinite(width) || !isfinite(height) ||
      width < 0.0f || height < 0.0f)
    return;
  manager->width = width;
  manager->height = height;
  layout_node(manager->root, 0.0f, 0.0f, width, height);
}

static bool split_selected(ObsEditorWindowManager *manager,
                           ObsEditorWindowSplit split) {
  if (!manager || !manager->selected || manager->selected->first ||
      manager->selected->second ||
      manager->window_count >= OBS_EDITOR_WINDOW_MAX_COUNT)
    return false;
  ObsEditorWindowNode *selected = manager->selected;
  const float span = split == OBS_EDITOR_WINDOW_SPLIT_RIGHT ? selected->width
                                                            : selected->height;
  if (!isfinite(span) ||
      span < 2.0f * OBS_EDITOR_WINDOW_MIN_SIZE + OBS_EDITOR_WINDOW_DIVIDER_SIZE)
    return false;

  ObsEditorWindowNode *first = window_node_new();
  ObsEditorWindowNode *second = window_node_new();
  if (!first || !second) {
    free(first);
    free(second);
    return false;
  }
  first->parent = selected;
  second->parent = selected;
  first->buffer = selected->buffer;
  second->buffer = selected->buffer;
  first->camera = selected->camera;
  second->camera = selected->camera;
  glm_vec3_copy(selected->orbit_pivot, first->orbit_pivot);
  glm_vec3_copy(selected->orbit_pivot, second->orbit_pivot);
  first->orbit_distance = second->orbit_distance = selected->orbit_distance;
  first->camera_initialized = selected->camera_initialized;
  second->camera_initialized = selected->camera_initialized;
  first->selected_mesh = second->selected_mesh = selected->selected_mesh;
  first->selected_hierarchy = second->selected_hierarchy =
      selected->selected_hierarchy;
  first->selected_sdf = second->selected_sdf = selected->selected_sdf;
  selected->split = split;
  selected->split_ratio = OBS_EDITOR_WINDOW_SPLIT_RATIO;
  selected->first = first;
  selected->second = second;
  manager->selected = first;
  ++manager->window_count;
  layout_node(manager->root, 0.0f, 0.0f, manager->width, manager->height);
  return true;
}

bool obs_editor_window_manager_split_below(ObsEditorWindowManager *manager) {
  return split_selected(manager, OBS_EDITOR_WINDOW_SPLIT_BELOW);
}

bool obs_editor_window_manager_split_right(ObsEditorWindowManager *manager) {
  return split_selected(manager, OBS_EDITOR_WINDOW_SPLIT_RIGHT);
}

static ObsEditorWindowNode *first_leaf(ObsEditorWindowNode *node) {
  while (node && node->first)
    node = node->first;
  return node;
}

static void collect_leaves(ObsEditorWindowNode *node,
                           ObsEditorWindowNode **leaves, size_t *count) {
  if (!node)
    return;
  if (!node->first && !node->second) {
    leaves[(*count)++] = node;
    return;
  }
  collect_leaves(node->first, leaves, count);
  collect_leaves(node->second, leaves, count);
}

bool obs_editor_window_manager_other(ObsEditorWindowManager *manager,
                                     int64_t count) {
  if (!manager || !manager->selected || manager->window_count < 2)
    return false;
  ObsEditorWindowNode *leaves[OBS_EDITOR_WINDOW_MAX_COUNT];
  size_t leaf_count = 0;
  collect_leaves(manager->root, leaves, &leaf_count);
  if (leaf_count != manager->window_count)
    return false;
  size_t selected = 0;
  while (selected < leaf_count && leaves[selected] != manager->selected)
    ++selected;
  if (selected == leaf_count)
    return false;
  const int64_t steps = count == 0 ? 1 : count;
  const int64_t remainder = steps % (int64_t)leaf_count;
  int64_t destination = ((int64_t)selected + remainder) % (int64_t)leaf_count;
  if (destination < 0)
    destination += (int64_t)leaf_count;
  if ((size_t)destination == selected)
    return false;
  manager->selected = leaves[destination];
  return true;
}

static void swap_leaf_content(ObsEditorWindowNode *first,
                              ObsEditorWindowNode *second) {
  void *buffer = first->buffer;
  first->buffer = second->buffer;
  second->buffer = buffer;
  Camera camera = first->camera;
  first->camera = second->camera;
  second->camera = camera;
  vec3 pivot;
  glm_vec3_copy(first->orbit_pivot, pivot);
  glm_vec3_copy(second->orbit_pivot, first->orbit_pivot);
  glm_vec3_copy(pivot, second->orbit_pivot);
  float distance = first->orbit_distance;
  first->orbit_distance = second->orbit_distance;
  second->orbit_distance = distance;
  int selection = first->selected_mesh;
  first->selected_mesh = second->selected_mesh;
  second->selected_mesh = selection;
  selection = first->selected_hierarchy;
  first->selected_hierarchy = second->selected_hierarchy;
  second->selected_hierarchy = selection;
  selection = first->selected_sdf;
  first->selected_sdf = second->selected_sdf;
  second->selected_sdf = selection;
  bool initialized = first->camera_initialized;
  first->camera_initialized = second->camera_initialized;
  second->camera_initialized = initialized;
}

static bool selected_leaf_destination(ObsEditorWindowManager *manager,
                                      int64_t count,
                                      ObsEditorWindowNode **destination) {
  if (!manager || !manager->selected || manager->window_count < 2 ||
      !destination)
    return false;
  ObsEditorWindowNode *leaves[OBS_EDITOR_WINDOW_MAX_COUNT];
  size_t leaf_count = 0;
  collect_leaves(manager->root, leaves, &leaf_count);
  if (leaf_count != manager->window_count)
    return false;
  size_t selected = 0;
  while (selected < leaf_count && leaves[selected] != manager->selected)
    ++selected;
  if (selected == leaf_count)
    return false;
  const int64_t steps = count == 0 ? 1 : count;
  const int64_t remainder = steps % (int64_t)leaf_count;
  int64_t index = ((int64_t)selected + remainder) % (int64_t)leaf_count;
  if (index < 0)
    index += (int64_t)leaf_count;
  if ((size_t)index == selected)
    return false;
  *destination = leaves[index];
  return true;
}

static float minimum_extent(const ObsEditorWindowNode *node,
                            ObsEditorWindowSplit axis) {
  if (!node || !node->first || !node->second)
    return OBS_EDITOR_WINDOW_MIN_SIZE;
  const float first = minimum_extent(node->first, axis);
  const float second = minimum_extent(node->second, axis);
  return node->split == axis ? first + OBS_EDITOR_WINDOW_DIVIDER_SIZE + second
                             : fmaxf(first, second);
}

static size_t balance_node(ObsEditorWindowNode *node) {
  if (!node || !node->first || !node->second)
    return node ? 1 : 0;
  const size_t first_count = balance_node(node->first);
  const size_t second_count = balance_node(node->second);
  const size_t total = first_count + second_count;
  if (total == 0)
    return 0;
  const float span =
      node->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT ? node->width : node->height;
  const float usable = span - OBS_EDITOR_WINDOW_DIVIDER_SIZE;
  if (usable > 0.0f) {
    const float minimum_first = minimum_extent(node->first, node->split);
    const float minimum_second = minimum_extent(node->second, node->split);
    if (minimum_first + minimum_second <= usable) {
      const float desired = usable * (float)first_count / (float)total;
      const float first_size =
          fminf(usable - minimum_second, fmaxf(minimum_first, desired));
      node->split_ratio = first_size / usable;
    }
  }
  return total;
}

static void tick_modelines(ObsEditorWindowNode *node,
                           const ObsEditorWindowNode *selected,
                           float delta_seconds, float duration, bool eased) {
  if (!node)
    return;
  if (!node->first && !node->second) {
    const bool target = node == selected;
    if (target != node->modeline_target_active) {
      node->modeline_target_active = target;
      node->modeline_start_mix = node->modeline_active_mix;
      node->modeline_transition_elapsed = 0.0f;
      if (!eased) {
        node->modeline_active_mix = target ? 1.0f : 0.0f;
      }
    }
    if (eased) {
      node->modeline_transition_elapsed += delta_seconds;
      const float t =
          duration > 0.0f
              ? fminf(1.0f, node->modeline_transition_elapsed / duration)
              : 1.0f;
      const float eased_t = t * t * (3.0f - 2.0f * t);
      const float target_mix = target ? 1.0f : 0.0f;
      node->modeline_active_mix =
          node->modeline_start_mix +
          (target_mix - node->modeline_start_mix) * eased_t;
    } else {
      node->modeline_active_mix = target ? 1.0f : 0.0f;
    }
    return;
  }
  tick_modelines(node->first, selected, delta_seconds, duration, eased);
  tick_modelines(node->second, selected, delta_seconds, duration, eased);
}

void obs_editor_window_manager_tick_modelines(ObsEditorWindowManager *manager,
                                              float delta_seconds,
                                              float duration, bool eased) {
  if (!manager || !manager->root || !manager->selected ||
      !isfinite(delta_seconds) || delta_seconds < 0.0f || !isfinite(duration))
    return;
  tick_modelines(manager->root, manager->selected, delta_seconds, duration,
                 eased);
}

bool obs_editor_window_manager_balance(ObsEditorWindowManager *manager) {
  if (!manager || !manager->root || manager->window_count < 2)
    return false;
  balance_node(manager->root);
  layout_node(manager->root, 0.0f, 0.0f, manager->width, manager->height);
  return true;
}

static ObsEditorWindowNode *divider_at(ObsEditorWindowNode *node, float x,
                                       float y, float half_width) {
  if (!node || !node->first || !node->second)
    return NULL;
  bool hit;
  if (node->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT) {
    const float center =
        node->x + node->first->width + OBS_EDITOR_WINDOW_DIVIDER_SIZE * 0.5f;
    hit = fabsf(x - center) <= half_width && y >= node->y &&
          y <= node->y + node->height;
  } else {
    const float center =
        node->y + node->first->height + OBS_EDITOR_WINDOW_DIVIDER_SIZE * 0.5f;
    hit = fabsf(y - center) <= half_width && x >= node->x &&
          x <= node->x + node->width;
  }
  if (hit)
    return node;
  ObsEditorWindowNode *first = divider_at(node->first, x, y, half_width);
  ObsEditorWindowNode *second = divider_at(node->second, x, y, half_width);
  if (!first)
    return second;
  if (!second)
    return first;
  return first;
}

static ObsEditorWindowNode *leaf_at(ObsEditorWindowNode *node, float x,
                                    float y);

bool obs_editor_window_manager_select_modeline_at(
    ObsEditorWindowManager *manager, float x, float y, float hit_height) {
  if (!manager || !manager->root || !isfinite(x) || !isfinite(y) ||
      !isfinite(hit_height) || hit_height <= 0.0f)
    return false;
  ObsEditorWindowNode *leaf = leaf_at(manager->root, x, y);
  if (!leaf || y > leaf->y + hit_height)
    return false;
  manager->selected = leaf;
  return true;
}

bool obs_editor_window_manager_begin_modeline_drag(
    ObsEditorWindowManager *manager, float x, float y, float hit_height) {
  if (!manager || !manager->root || !isfinite(x) || !isfinite(y) ||
      !isfinite(hit_height) || hit_height <= 0.0f)
    return false;
  ObsEditorWindowNode *leaf = leaf_at(manager->root, x, y);
  if (!leaf || y > leaf->y + hit_height)
    return false;
  if (root_center_modeline(manager) && leaf == manager->root->second) {
    manager->dragging_split = manager->root;
    manager->drag_start_ratio = manager->root->split_ratio;
    manager->drag_start_x = x;
    manager->drag_start_y = y;
    manager->drag_from_modeline = false;
    return true;
  }
  ObsEditorWindowNode *child = leaf;
  ObsEditorWindowNode *parent = leaf->parent;
  while (parent && parent->split != OBS_EDITOR_WINDOW_SPLIT_BELOW) {
    child = parent;
    parent = parent->parent;
  }
  if (!parent)
    return false;
  manager->dragging_split = parent;
  manager->drag_start_ratio = parent->split_ratio;
  manager->drag_start_x = x;
  manager->drag_start_y = y;
  manager->drag_from_modeline = true;
  manager->drag_selected_first = child == parent->first;
  return true;
}

bool obs_editor_window_manager_begin_divider_drag(
    ObsEditorWindowManager *manager, float x, float y, float hit_width,
    bool show_vertical_dividers) {
  if (!manager || !manager->root || !isfinite(x) || !isfinite(y) ||
      !isfinite(hit_width) || hit_width <= 0.0f)
    return false;
  manager->dragging_split = divider_at(manager->root, x, y, hit_width * 0.5f);
  if (!manager->dragging_split)
    return false;
  ObsEditorWindowNode *split = manager->dragging_split;
  if (split->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT &&
      !show_vertical_dividers) {
    manager->dragging_split = NULL;
    return false;
  }
  manager->drag_start_ratio = split->split_ratio;
  manager->drag_start_x = x;
  manager->drag_start_y = y;
  manager->drag_from_modeline = false;
  return true;
}

bool obs_editor_window_manager_drag_divider(ObsEditorWindowManager *manager,
                                            float x, float y) {
  if (!manager || !manager->dragging_split || !isfinite(x) || !isfinite(y))
    return false;
  ObsEditorWindowNode *split = manager->dragging_split;
  const float span = split->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT
                         ? split->width
                         : split->height;
  const float usable = span - OBS_EDITOR_WINDOW_DIVIDER_SIZE;
  const float minimum_first = minimum_extent(split->first, split->split);
  const float minimum_second = minimum_extent(split->second, split->split);
  if (!isfinite(usable) || minimum_first + minimum_second > usable)
    return false;
  float delta = split->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT
                    ? x - manager->drag_start_x
                    : y - manager->drag_start_y;
  if (manager->drag_from_modeline && !manager->drag_selected_first)
    delta = -delta;
  const float start_first = manager->drag_start_ratio * usable;
  const float first =
      fminf(usable - minimum_second, fmaxf(minimum_first, start_first + delta));
  split->split_ratio = first / usable;
  layout_node(manager->root, 0.0f, 0.0f, manager->width, manager->height);
  return true;
}

void obs_editor_window_manager_end_divider_drag(
    ObsEditorWindowManager *manager) {
  if (manager) {
    manager->dragging_split = NULL;
    manager->drag_from_modeline = false;
  }
}

bool obs_editor_window_manager_swap(ObsEditorWindowManager *manager,
                                    int64_t count) {
  ObsEditorWindowNode *destination = NULL;
  if (!selected_leaf_destination(manager, count, &destination))
    return false;
  swap_leaf_content(manager->selected, destination);
  manager->selected = destination;
  return true;
}

bool obs_editor_window_manager_resize_selected(ObsEditorWindowManager *manager,
                                               float delta) {
  if (!manager || !manager->selected || !manager->selected->parent ||
      !isfinite(delta))
    return false;
  ObsEditorWindowNode *selected = manager->selected;
  ObsEditorWindowNode *parent = selected->parent;
  const float span = parent->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT
                         ? parent->width
                         : parent->height;
  const float usable = span - OBS_EDITOR_WINDOW_DIVIDER_SIZE;
  if (!isfinite(usable) || usable < 2.0f * OBS_EDITOR_WINDOW_MIN_SIZE)
    return false;
  const float ratio = parent->split_ratio > 0.0f
                          ? parent->split_ratio
                          : OBS_EDITOR_WINDOW_SPLIT_RATIO;
  const float first_size = usable * ratio;
  const float minimum_first = minimum_extent(parent->first, parent->split);
  const float minimum_second = minimum_extent(parent->second, parent->split);
  if (minimum_first + minimum_second > usable)
    return false;
  const float desired_first =
      parent->first == selected ? first_size + delta : first_size - delta;
  const float next_first =
      fminf(usable - minimum_second, fmaxf(minimum_first, desired_first));
  if (fabsf(next_first - first_size) < 0.001f)
    return false;
  parent->split_ratio = next_first / usable;
  layout_node(manager->root, 0.0f, 0.0f, manager->width, manager->height);
  return true;
}

bool obs_editor_window_manager_resize_selected_toward(
    ObsEditorWindowManager *manager, int direction, float amount) {
  if (!manager || !manager->selected || !manager->selected->parent ||
      (direction != -1 && direction != 1) || !isfinite(amount) ||
      amount <= 0.0f)
    return false;
  const bool selected_at_far_edge =
      manager->selected->parent->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT
          ? manager->selected->x + manager->selected->width >=
                manager->width - 0.01f
          : manager->selected->y + manager->selected->height >=
                manager->height - 0.01f;
  const float delta =
      (direction < 0) == selected_at_far_edge ? amount : -amount;
  return obs_editor_window_manager_resize_selected(manager, delta);
}

bool obs_editor_window_manager_delete(ObsEditorWindowManager *manager) {
  if (!manager || !manager->selected || manager->window_count < 2)
    return false;
  ObsEditorWindowNode *selected = manager->selected;
  ObsEditorWindowNode *parent = selected->parent;
  if (!parent)
    return false;
  ObsEditorWindowNode *sibling =
      parent->first == selected ? parent->second : parent->first;
  ObsEditorWindowNode *grandparent = parent->parent;
  if (grandparent) {
    if (grandparent->first == parent)
      grandparent->first = sibling;
    else
      grandparent->second = sibling;
  } else {
    manager->root = sibling;
  }
  sibling->parent = grandparent;
  selected->parent = NULL;
  window_node_destroy(selected);
  free(parent);
  manager->window_count--;
  manager->selected = first_leaf(sibling);
  return true;
}

static void destroy_except(ObsEditorWindowNode *node,
                           const ObsEditorWindowNode *keep) {
  if (!node || node == keep)
    return;
  destroy_except(node->first, keep);
  destroy_except(node->second, keep);
  free(node);
}

bool obs_editor_window_manager_delete_others(ObsEditorWindowManager *manager) {
  if (!manager || !manager->root || !manager->selected ||
      manager->window_count < 2)
    return false;
  ObsEditorWindowNode *keep = manager->selected;
  destroy_except(manager->root, keep);
  keep->parent = NULL;
  manager->root = keep;
  manager->window_count = 1;
  return true;
}

static bool node_contains(const ObsEditorWindowNode *node, float x, float y) {
  return node && x >= node->x && y >= node->y && x < node->x + node->width &&
         y < node->y + node->height;
}

static ObsEditorWindowNode *leaf_at(ObsEditorWindowNode *node, float x,
                                    float y) {
  if (!node || !node_contains(node, x, y))
    return NULL;
  if (!node->first || !node->second)
    return node;
  ObsEditorWindowNode *found = leaf_at(node->first, x, y);
  return found ? found : leaf_at(node->second, x, y);
}

bool obs_editor_window_manager_select_at(ObsEditorWindowManager *manager,
                                         float x, float y) {
  if (!manager || !manager->root || !isfinite(x) || !isfinite(y))
    return false;
  ObsEditorWindowNode *selected = leaf_at(manager->root, x, y);
  if (!selected)
    return false;
  const bool changed = selected != manager->selected;
  manager->selected = selected;
  return changed;
}

size_t obs_editor_window_manager_count(const ObsEditorWindowManager *manager) {
  return manager ? manager->window_count : 0;
}

static void set_leaf_buffers(ObsEditorWindowNode *node, void *buffer) {
  if (!node)
    return;
  if (!node->first && !node->second) {
    node->buffer = buffer;
    return;
  }
  set_leaf_buffers(node->first, buffer);
  set_leaf_buffers(node->second, buffer);
}

void obs_editor_window_manager_set_buffers(ObsEditorWindowManager *manager,
                                           void *buffer) {
  if (manager)
    set_leaf_buffers(manager->root, buffer);
}

void *obs_editor_window_manager_selected_buffer(
    const ObsEditorWindowManager *manager) {
  return manager && manager->selected ? manager->selected->buffer : NULL;
}

bool obs_editor_window_manager_set_selected_view(
    ObsEditorWindowManager *manager, const Camera *view, const vec3 pivot,
    float distance, int selected_mesh, int selected_hierarchy,
    int selected_sdf) {
  if (!manager || !manager->selected || !view)
    return false;
  manager->selected->camera = *view;
  if (pivot)
    glm_vec3_copy((float *)pivot, manager->selected->orbit_pivot);
  manager->selected->orbit_distance = distance;
  manager->selected->camera_initialized = true;
  manager->selected->selected_mesh = selected_mesh;
  manager->selected->selected_hierarchy = selected_hierarchy;
  manager->selected->selected_sdf = selected_sdf;
  return true;
}

bool obs_editor_window_manager_selected_view(
    const ObsEditorWindowManager *manager, Camera *view, vec3 pivot,
    float *distance, int *selected_mesh, int *selected_hierarchy,
    int *selected_sdf) {
  if (!manager || !manager->selected || !manager->selected->camera_initialized)
    return false;
  const ObsEditorWindowNode *selected = manager->selected;
  if (view)
    *view = selected->camera;
  if (pivot)
    glm_vec3_copy((float *)selected->orbit_pivot, pivot);
  if (distance)
    *distance = selected->orbit_distance;
  if (selected_mesh)
    *selected_mesh = selected->selected_mesh;
  if (selected_hierarchy)
    *selected_hierarchy = selected->selected_hierarchy;
  if (selected_sdf)
    *selected_sdf = selected->selected_sdf;
  return true;
}

bool obs_editor_window_manager_selected_size(
    const ObsEditorWindowManager *manager, float *width, float *height) {
  if (!manager || !manager->selected)
    return false;
  if (width)
    *width = manager->selected->width;
  if (height)
    *height = manager->selected->height;
  return true;
}

static bool root_center_modeline(const ObsEditorWindowManager *manager) {
  const ObsEditorWindowNode *root = manager ? manager->root : NULL;
  return root && root->split == OBS_EDITOR_WINDOW_SPLIT_BELOW && root->first &&
         root->second && !root->first->first && !root->first->second &&
         !root->second->first && !root->second->second;
}

bool obs_editor_window_manager_selected_rect(
    const ObsEditorWindowManager *manager, ObsEditorWindowRect *rect) {
  if (!manager || !manager->selected || !rect)
    return false;
  const ObsEditorWindowNode *node = manager->selected;
  const bool center_modeline = root_center_modeline(manager);
  const bool reserve_modeline =
      !center_modeline || node == manager->root->second;
  *rect = (ObsEditorWindowRect){
      .x = node->x,
      .y = node->y,
      .width = node->width,
      .height = node->height,
      .selected = true,
      .modeline_active_mix = node->modeline_active_mix,
      .buffer = node->buffer,
      .camera = node->camera_initialized ? &node->camera : NULL,
      .selected_mesh = node->selected_mesh,
      .selected_hierarchy = node->selected_hierarchy,
      .selected_sdf = node->selected_sdf,
      .modeline_visible = !center_modeline,
      .modeline_reserved = reserve_modeline,
  };
  return true;
}

static void visit_node(const ObsEditorWindowNode *node,
                       const ObsEditorWindowManager *manager,
                       ObsEditorWindowRectVisitor rect_visitor,
                       ObsEditorWindowDividerVisitor divider_visitor,
                       void *userdata, bool center_modeline) {
  if (!node)
    return;
  if (!node->first || !node->second) {
    if (rect_visitor) {
      const bool reserve_modeline =
          !center_modeline || node == manager->root->second;
      const ObsEditorWindowRect rect = {
          .x = node->x,
          .y = node->y,
          .width = node->width,
          .height = node->height,
          .selected = node == manager->selected,
          .modeline_active_mix = node->modeline_active_mix,
          .buffer = node->buffer,
          .camera = node->camera_initialized ? &node->camera : NULL,
          .selected_mesh = node->selected_mesh,
          .selected_hierarchy = node->selected_hierarchy,
          .selected_sdf = node->selected_sdf,
          .modeline_visible = !center_modeline,
          .modeline_reserved = reserve_modeline,
      };
      rect_visitor(&rect, userdata);
    }
    return;
  }
  /* In the simple two-pane horizontal layout, the full-width modeline
   * replaces the divider. Drawing both leaves a heavy dark stripe through
   * the modeline. The modeline drag path still resizes this split. */
  if (divider_visitor && !(center_modeline && node == manager->root)) {
    ObsEditorWindowDivider divider;
    if (node->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT) {
      divider = (ObsEditorWindowDivider){
          node->split, node->x + node->first->width, node->y,
          OBS_EDITOR_WINDOW_DIVIDER_SIZE, node->height};
    } else {
      divider = (ObsEditorWindowDivider){
          node->split, node->x, node->y + node->first->height, node->width,
          OBS_EDITOR_WINDOW_DIVIDER_SIZE};
    }
    divider_visitor(&divider, userdata);
  }
  visit_node(node->first, manager, rect_visitor, divider_visitor, userdata,
             center_modeline);
  visit_node(node->second, manager, rect_visitor, divider_visitor, userdata,
             center_modeline);
}

void obs_editor_window_manager_visit(
    const ObsEditorWindowManager *manager,
    ObsEditorWindowRectVisitor rect_visitor,
    ObsEditorWindowDividerVisitor divider_visitor, void *userdata) {
  if (!manager || !manager->root)
    return;
  const bool center_modeline = root_center_modeline(manager);
  visit_node(manager->root, manager, rect_visitor, divider_visitor, userdata,
             center_modeline);
  if (center_modeline && rect_visitor) {
    const ObsEditorWindowNode *selected = manager->selected;
    const ObsEditorWindowNode *anchor = manager->root->second;
    const ObsEditorWindowRect modeline = {
        .x = manager->root->x,
        .y = anchor->y,
        .width = manager->root->width,
        .height = manager->root->height,
        .selected = true,
        .modeline_active_mix = selected->modeline_active_mix,
        .buffer = selected->buffer,
        .camera = selected->camera_initialized ? &selected->camera : NULL,
        .selected_mesh = selected->selected_mesh,
        .selected_hierarchy = selected->selected_hierarchy,
        .selected_sdf = selected->selected_sdf,
        .modeline_visible = true,
        .modeline_only = true,
    };
    rect_visitor(&modeline, userdata);
  }
}

void *obs_editor_window_manager_selected_token(
    const ObsEditorWindowManager *manager) {
  return manager ? manager->selected : NULL;
}

static const ObsEditorWindowNode *find_token(const ObsEditorWindowNode *node,
                                             const void *token) {
  if (!node || !token)
    return NULL;
  if ((const void *)node == token)
    return !node->first && !node->second ? node : NULL;
  const ObsEditorWindowNode *found = find_token(node->first, token);
  return found ? found : find_token(node->second, token);
}

static ObsEditorWindowNode *find_token_mutable(ObsEditorWindowNode *node,
                                               const void *token) {
  if (!node || !token)
    return NULL;
  if ((void *)node == token)
    return !node->first && !node->second ? node : NULL;
  ObsEditorWindowNode *found = find_token_mutable(node->first, token);
  return found ? found : find_token_mutable(node->second, token);
}

bool obs_editor_window_manager_token_buffer(
    const ObsEditorWindowManager *manager, const void *token, void **buffer) {
  if (!manager || !manager->root || !buffer)
    return false;
  const ObsEditorWindowNode *node = find_token(manager->root, token);
  if (!node)
    return false;
  *buffer = node->buffer;
  return true;
}

bool obs_editor_window_manager_set_token_buffer(ObsEditorWindowManager *manager,
                                                const void *token,
                                                void *buffer) {
  if (!manager || !manager->root)
    return false;
  ObsEditorWindowNode *node = find_token_mutable(manager->root, token);
  if (!node || node->first || node->second)
    return false;
  node->buffer = buffer;
  return true;
}

bool obs_editor_window_manager_token_generation(
    const ObsEditorWindowManager *manager, const void *token,
    uint64_t *generation) {
  if (!manager || !manager->root || !generation)
    return false;
  const ObsEditorWindowNode *node = find_token(manager->root, token);
  if (!node)
    return false;
  *generation = node->foreign_generation;
  return true;
}
