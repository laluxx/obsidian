/// tree_view — indented rows that fold, for scenes, files and bones
#include "tree_view.h"
#include "editor_internal.h"
#include "widgets.h"

/// State

#define INDENT 16.0f
#define PAD_TOP 6.0f
#define MAX_DEPTH 63 /* deeper rows still show, without their own guides */
#define MAX_SHOWN 256

float tree_view_row_height(void) {
  return editor.font->ascent - editor.font->descent + 11.0f;
}

void tree_view_state_init(TreeViewState *state) {
  *state = (TreeViewState){.selected_index = -1, .pressed_index = -1};
  obs_scroll_reset(&state->scroll);
}

void tree_view_reveal(TreeViewState *state, int row, float view_height) {
  const float lh = tree_view_row_height();
  float target = state->scroll.target;
  if (!obs_monad_live_editor_tree_selection_scroll_target(
          (float)row * lh, lh, view_height, target, &target)) {
    /* The language is still loading: the same rule. */
    const float top = (float)row * lh;
    if (top < target || top > target + view_height - lh)
      target = fmaxf(0.0f, top - view_height * 0.5f);
  }
  obs_scroll_to(&state->scroll, target);
}

/// Guides

static int depth_of(const TreeViewItem *item) {
  return item->depth < MAX_DEPTH ? item->depth : MAX_DEPTH;
}

/* Bit d of a row's mask says that a later row still hangs from the guide at
 * depth d. One walk from the end finds it for every row in view. */
static void find_guides(const TreeViewItem *items, int count, int first,
                        int last, uint64_t *guides) {
  uint64_t open = 0;
  for (int i = count - 1; i >= first; --i) {
    const int depth = depth_of(&items[i]);
    if (i <= last)
      guides[i - first] = open;
    open &= (1ull << depth) - 1; /* nothing deeper passes this row */
    if (depth > 0)
      open |= 1ull << (depth - 1);
  }
}

/* The selected row and the ones it sits in, by depth. */
static void find_path(const TreeViewItem *items, int count, int selected,
                      int path[MAX_DEPTH + 2]) {
  for (int d = 0; d < MAX_DEPTH + 2; ++d)
    path[d] = -1;
  if (selected < 0 || selected >= count)
    return;
  int depth = MAX_DEPTH + 1;
  for (int i = selected; i >= 0 && depth > 0; --i)
    if (depth_of(&items[i]) < depth) {
      depth = depth_of(&items[i]);
      path[depth] = i;
    }
}

static void draw_guides(int row, int depth, uint64_t guide, const int *path,
                        float x, float top, float lh, float beam) {
  for (int d = 0; d < depth; ++d) {
    const float line_x = x + (float)d * INDENT + 9.0f;
    const bool own = d == depth - 1; /* the guide this row hangs from */
    const bool goes_on = guide & 1ull << d;
    if (!own && !goes_on)
      continue;
    const float mid = top - floorf(lh * 0.5f);
    const Color dim = CT.fs_tree_dimmed;
    quad2D((vec2){line_x, goes_on ? top - lh : mid},
           (vec2){1.0f, goes_on ? lh : top - mid}, dim);
    if (own)
      quad2D((vec2){line_x, mid}, (vec2){7.0f, 1.0f}, dim);
    /* Lit from the folder down to what is selected in it. While searching
     * the light travels to the next match, down to `beam`. */
    const int from = path[d], to = path[d + 1];
    if (from < 0 || to < 0 || row <= from || row > to)
      continue;
    const Color lit = beam > -1e8f ? CT.accent : CT.fs_tree;
    const float low = fmaxf(row == to ? mid : top - lh, beam);
    if (low < top)
      quad2D((vec2){line_x, low}, (vec2){1.0f, top - low}, lit);
    if (own && row == to && beam <= mid)
      quad2D((vec2){line_x, mid}, (vec2){7.0f, 1.0f}, lit);
  }
}

/// Input

static ObsMonadTreeRowAction row_action(const TreeViewItem *item, float row_x,
                                        float eye_x, float eye_w) {
  const bool folds = item->type != TREE_ITEM_FILE;
  ObsMonadTreeRowAction action;
  if (obs_monad_live_editor_tree_row_action(ed_ui_mdown, ed_ui_mclicked,
                                            item->has_visibility, ed_ui_mx,
                                            row_x, eye_x, eye_w, folds, &action))
    return action;
  /* The language is still loading: the same rule. */
  if (!ed_ui_mclicked)
    return OBS_MONAD_TREE_ROW_DRAG;
  if (item->has_visibility && ed_ui_mx >= eye_x)
    return OBS_MONAD_TREE_ROW_TOGGLE_VISIBILITY;
  return folds && ed_ui_mx < row_x + 18.0f ? OBS_MONAD_TREE_ROW_EXPAND
                                           : OBS_MONAD_TREE_ROW_SELECT;
}

static void row_input(TreeViewState *state, int index, const TreeViewItem *item,
                      float row_x, float eye_x, float eye_w,
                      const TreeViewCallbacks *cb) {
  if (!cb)
    return;
  if (ed_ui_mclicked)
    state->pressed_index = index;
  /* A drag starts on the row that was pressed, not on any it passes. */
  const bool dragging = ed_ui_mdown && !ed_ui_mclicked && cb->on_drag &&
                        state->pressed_index == index;
  if (!ed_ui_mclicked && !dragging)
    return;
  switch (row_action(item, row_x, eye_x, eye_w)) {
  case OBS_MONAD_TREE_ROW_DRAG:
    if (cb->on_drag)
      cb->on_drag(index, item);
    break;
  case OBS_MONAD_TREE_ROW_TOGGLE_VISIBILITY:
    if (cb->on_toggle_visibility)
      cb->on_toggle_visibility(index, item);
    break;
  case OBS_MONAD_TREE_ROW_EXPAND:
    if (cb->on_toggle_expand)
      cb->on_toggle_expand(index, item);
    break;
  case OBS_MONAD_TREE_ROW_SELECT:
    if (cb->on_select)
      cb->on_select(index, item);
    break;
  default:
    break;
  }
}

/// Drawing

void tree_view_render(TreeViewState *state, const TreeViewItem *items,
                      int count, float x, float y, float w, float h,
                      const TreeViewSearchOverlay *search,
                      const TreeViewCallbacks *cb) {
  if (!editor.font || count <= 0 || w <= 0.0f || h <= 0.0f)
    return;
  const float lh = tree_view_row_height();
  if (!ed_ui_mdown)
    state->pressed_index = -1;
  ed_scroll_begin(&state->scroll, x, y, w, h, (float)count * lh + 2 * PAD_TOP,
                  lh);
  const float origin = y + h - PAD_TOP + state->scroll.y; /* top of row 0 */
  int first = (int)floorf((origin - (y + h)) / lh);
  int last = (int)floorf((origin - y) / lh);
  first = first < 0 ? 0 : first;
  last = last >= count ? count - 1 : last;
  if (last - first >= MAX_SHOWN)
    last = first + MAX_SHOWN - 1;

  uint64_t guides[MAX_SHOWN];
  int path[MAX_DEPTH + 2];
  find_guides(items, count, first, last, guides);
  find_path(items, count, state->selected_index, path);

  float beam = -1e9f;
  if (search && search->active && search->current_match_index >= 0) {
    float beam_row = (float)search->current_match_index;
    (void)obs_monad_live_editor_tree_search_beam_row(
        (float)search->prev_match_index, (float)search->current_match_index,
        search->anim_t, &beam_row);
    beam = origin - (beam_row + 0.5f) * lh;
  }

  const bool pointer_here = ui_hovered(x, y, w - ED_SCROLLBAR - 4.0f, h) &&
                            (!ed_ui_active_id || ed_file_drag_active);
  int acted = -1;
  for (int i = first; i <= last; ++i) {
    const TreeViewItem *item = &items[i];
    const int depth = depth_of(item);
    const float top = roundf(origin - (float)i * lh), low = top - lh;
    const float row_x = x + (float)depth * INDENT;
    const float eye_x = x + w - lh - ED_SCROLLBAR - 4.0f;
    const bool over = pointer_here && ed_ui_my < top && ed_ui_my >= low;
    const bool selected = item->selected || state->selected_index == i;
    if (selected || over)
      ed_box(x, low + 1.0f, w - ED_SCROLLBAR - 4.0f, lh - 2.0f, 5.0f,
             selected ? ed_alpha(CT.accent, over ? 0.34f : 0.26f)
                      : ed_alpha(CT.text, 0.06f));
    draw_guides(i, depth, guides[i - first], path, x, top, lh, beam);

    const float icon_y = low + (lh - OBS_ICON_SIZE) * 0.5f;
    const bool hidden = item->has_visibility && !item->effective_visible;
    if (item->type != TREE_ITEM_FILE)
      obs_icon_draw(item->expanded ? OBS_ICON_CHEVRON_DOWN
                                   : OBS_ICON_CHEVRON_RIGHT,
                    row_x, icon_y, OBS_ICON_SIZE,
                    over ? CT.text : ed_alpha(CT.text_dim, 0.6f));
    obs_icon_draw(item->icon, row_x + 19.0f, icon_y, OBS_ICON_SIZE,
                  ed_alpha(item->icon_tint, hidden ? 0.35f : 1.0f));
    const float label_x = row_x + 43.0f;
    const float label_end = item->has_visibility ? eye_x : x + w - 14.0f;
    (void)ed_text_fit(item->name, label_x, ed_baseline(low, lh),
                      label_end - label_x - 4.0f,
                      hidden      ? ed_alpha(CT.text_dim, 0.45f)
                      : selected || over ? CT.text
                                         : CT.text_dim);
    /* The eye shows on the row in hand and where something is hidden. */
    if (item->has_visibility && (over || !item->is_visible)) {
      const bool on_eye = over && ed_ui_mx >= eye_x;
      obs_icon_center(item->is_visible ? OBS_ICON_EYE : OBS_ICON_EYE_OFF, eye_x,
                      low, lh, lh, on_eye ? CT.text : ed_alpha(CT.text_dim, 0.7f));
    }
    if (over)
      acted = i;
  }
  ed_scroll_end();
  if (acted >= 0) /* last: it may change the rows themselves */
    row_input(state, acted, &items[acted], x + (float)depth_of(&items[acted]) * INDENT,
              x + w - lh - ED_SCROLLBAR - 4.0f, lh, cb);
}
