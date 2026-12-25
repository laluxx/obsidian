/// tree_view — indented rows that fold, for scenes, files and bones
#pragma once
#include "common.h"
#include "icons.h"
#include "scroll_area.h"
#include <stdbool.h>

/// Rows

typedef enum { TREE_ITEM_FILE, TREE_ITEM_DIR, TREE_ITEM_GROUP } TreeItemType;

typedef struct {
  const char *name;
  void *user_data;
  Color icon_tint;
  ObsIcon icon;
  TreeItemType type; /* anything but a file folds */
  int tag;           /* the owner's own meaning */
  int depth;
  bool expanded;
  bool selected;
  bool has_visibility; /* an eye at the end of the row */
  bool is_visible;
  bool effective_visible; /* false too when something above hides it */
} TreeViewItem;

typedef struct {
  void (*on_select)(int item_index, const TreeViewItem *item);
  void (*on_toggle_expand)(int item_index, const TreeViewItem *item);
  void (*on_toggle_visibility)(int item_index, const TreeViewItem *item);
  void (*on_drag)(int item_index, const TreeViewItem *item);
} TreeViewCallbacks;

typedef struct {
  ObsScroll scroll;
  int selected_index;
  int pressed_index; /* where the button went down, -1 when elsewhere */
} TreeViewState;

typedef struct {
  bool active;
  int current_match_index;
  int prev_match_index;
  float anim_t;
} TreeViewSearchOverlay;

/// Drawing

float tree_view_row_height(void);
void tree_view_state_init(TreeViewState *state);
/* Brings a row into view if it is not. */
void tree_view_reveal(TreeViewState *state, int row, float view_height);
/* `x, y` is the bottom left of the view. Only rows in view cost anything
 * beyond a glance at their depth. */
void tree_view_render(TreeViewState *state, const TreeViewItem *items,
                      int count, float x, float y, float w, float h,
                      const TreeViewSearchOverlay *search,
                      const TreeViewCallbacks *cb);
