/// file_search — incremental search in the files panel
#include "editor_internal.h"
#include "text_editor.h"
#include <ctype.h>

/// State

// --- Search & Incremental Caching State ---
bool ed_is_searching = false;
ObsBuffer ed_search_input;
int ed_search_matches[256];
int ed_search_match_count = 0;
int ed_search_current_idx = -1;
double ed_search_last_key_time = 0.0;
int ed_search_prev_match_idx = 0;
static int s_saved_selected_index = -1;
static float s_saved_scroll_y = 0.0f;
static float s_saved_scroll_target = 0.0f;
TreeViewState ed_fs_tree_state;

/// Implementation

// Fast, portable case-insensitive substring search
static bool str_contains_ci(const char *haystack, const char *needle) {
  if (!*needle)
    return true;
  char nc = (*needle >= 'A' && *needle <= 'Z') ? *needle + 32 : *needle;
  for (const char *h = haystack; *h; h++) {
    char hc = (*h >= 'A' && *h <= 'Z') ? *h + 32 : *h;
    if (hc == nc) {
      const char *h1 = h + 1;
      const char *n1 = needle + 1;
      while (*n1) {
        char h1c = (*h1 >= 'A' && *h1 <= 'Z') ? *h1 + 32 : *h1;
        char n1c = (*n1 >= 'A' && *n1 <= 'Z') ? *n1 + 32 : *n1;
        if (h1c != n1c)
          break;
        h1++;
        n1++;
      }
      if (!*n1)
        return true;
    }
  }
  return false;
}

static void update_search_scroll(void) {
  FileManagerState *s = &editor.file_manager;
  if (ed_search_match_count > 0 && ed_search_current_idx >= 0) {
    ed_search_prev_match_idx = s->selected_index > 0 ? s->selected_index : 0;
    s->selected_index = ed_search_matches[ed_search_current_idx];
    ed_fs_tree_state.selected_index = s->selected_index;
    int64_t selected = s->selected_index;
    (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
    float lh = tree_view_row_height();
    float target_y_pos = s->selected_index * lh;
    float ch = ((float)context.drawExtent.height - TITLE_H - PAD) *
                   (1.0f - editor.inspector_fs_split) -
               TITLE_H;
    float scroll_target = ed_fs_tree_state.scroll.target;
    if (!obs_monad_live_editor_tree_scroll_center_target(target_y_pos, ch,
                                                         &scroll_target)) {
      fprintf(stderr, "Monad filesystem search scroll policy failed\n");
      return;
    }
    ed_fs_tree_state.scroll.start = ed_fs_tree_state.scroll.y;
    ed_fs_tree_state.scroll.target = scroll_target;
    ed_fs_tree_state.scroll.t = 0.0f;
    ed_search_anim_t = 0.0f;
  }
}

void search_next(void) {
  if (!ed_is_searching || ed_search_match_count == 0)
    return;
  int next_index = ed_search_current_idx;
  if (!obs_monad_live_editor_filesystem_search_next_index(
          ed_search_current_idx, ed_search_match_count, 1, &next_index)) {
    fprintf(stderr, "Monad filesystem search navigation policy failed\n");
    return;
  }
  ed_search_current_idx = next_index;
  update_search_scroll();
}

void search_prev(void) {
  if (!ed_is_searching || ed_search_match_count == 0)
    return;
  int previous_index = ed_search_current_idx;
  if (!obs_monad_live_editor_filesystem_search_next_index(
          ed_search_current_idx, ed_search_match_count, -1, &previous_index)) {
    fprintf(stderr, "Monad filesystem search navigation policy failed\n");
    return;
  }
  ed_search_current_idx = previous_index;
  update_search_scroll();
}

void search_execute(void) {
  FileManagerState *s = &editor.file_manager;
  ed_search_match_count = 0;
  ed_search_current_idx = -1;
  if (ed_search_input.bytes == 0)
    return;

  FsCache *cache = get_or_build_cache(s->current_path, false);
  char best_matches[256][256];

  for (int i = 0; i < cache->count; i++) {
    const char *filename = strrchr(cache->paths[i], '/');
    filename = filename ? filename + 1 : cache->paths[i];

    if (str_contains_ci(filename, ed_search_input.text)) {
      snprintf(best_matches[ed_search_match_count], 256, "%s/%s",
               s->current_path, cache->paths[i]);
      ed_search_match_count++;
      if (ed_search_match_count >= 256)
        break;
    }
  }

  if (ed_search_match_count > 0) {
    // Expand parents for ALL matches
    for (int m = 0; m < ed_search_match_count; m++) {
      char temp[256];
      strncpy(temp, best_matches[m], sizeof(temp));
      char *last_slash;
      while ((last_slash = strrchr(temp, '/')) != NULL) {
        *last_slash = '\0';
        if (strlen(temp) < strlen(s->current_path))
          break;

        bool expanded = false;
        (void)obs_monad_live_editor_filesystem_tree_command("expand", temp,
                                                            &expanded);
      }
    }
    file_manager_refresh();

    // Map string matches to rendered UI indices
    int mapped_count = 0;
    for (int m = 0; m < ed_search_match_count; m++) {
      for (int i = 0; i < s->item_count; i++) {
        if (strcmp(s->items[i].full_path, best_matches[m]) == 0) {
          ed_search_matches[mapped_count++] = i;
          break;
        }
      }
    }
    ed_search_match_count = mapped_count;

    if (ed_search_match_count > 0) {
      ed_search_current_idx = 0;
      update_search_scroll();
    }
  }
}

ObsEditorSearchState editor_search_state(void) {
  return (ObsEditorSearchState){
      .active = ed_is_searching,
      .query = ed_search_input.text,
      .match_count = ed_search_match_count,
      .current_index = ed_search_current_idx,
  };
}

void editor_search_insert_char(uint32_t codepoint) {
  if (obs_buffer_insert(&ed_search_input, codepoint)) {
    search_execute();
    ed_search_last_key_time = glfwGetTime();
  }
}

void editor_search_backspace(void) {
  if (obs_buffer_backspace(&ed_search_input)) {
    search_execute();
    ed_search_last_key_time = glfwGetTime();
  }
}

void editor_search_cursor_left(void) {
  (void)obs_buffer_move_left(&ed_search_input);
  ed_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_right(void) {
  (void)obs_buffer_move_right(&ed_search_input);
  ed_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_start(void) {
  obs_buffer_move_start(&ed_search_input);
  ed_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_end(void) {
  obs_buffer_move_end(&ed_search_input);
  ed_search_last_key_time = glfwGetTime();
}

void editor_search_delete_char(void) {
  if (obs_buffer_delete(&ed_search_input)) {
    search_execute();
    ed_search_last_key_time = glfwGetTime();
  }
}

void editor_search_kill_line(void) {
  if (obs_buffer_kill_line(&ed_search_input)) {
    search_execute();
    ed_search_last_key_time = glfwGetTime();
  }
}

void search_start(void) {
  FileManagerState *s = &editor.file_manager;
  if (ed_is_searching)
    return;

  if (!editor.panels[PANEL_RIGHT].open) {
    editor_open_panel(PANEL_RIGHT);
  }

  if (editor.fs_collapsed) {
    editor.fs_collapsed = false;
    editor.fs_split_start = editor.inspector_fs_split;
    editor.fs_split_target =
        editor.fs_split_saved > 0.0f ? editor.fs_split_saved : 0.5f;
    editor.fs_anim_t = 0.0f;
  }

  ed_is_searching = true;
  obs_buffer_init(&ed_search_input, 64, true);
  ed_search_anim_t = 0.0f;
  ed_search_match_count = 0;
  ed_search_current_idx = -1;
  ed_search_last_key_time = glfwGetTime();
  ed_search_prev_match_idx = 0;

  bool ignored = false;
  (void)obs_monad_live_editor_filesystem_tree_command("save", "", &ignored);
  s_saved_selected_index = s->selected_index;
  s_saved_scroll_y = ed_fs_tree_state.scroll.y;
  s_saved_scroll_target = ed_fs_tree_state.scroll.target;
  ed_fs_tree_state.scroll.start = ed_fs_tree_state.scroll.y;
  ed_fs_tree_state.scroll.t = 1.0f;

  keymap_set_overriding(&editor_search_keymap);
  set_active_text_input(editor_search_insert_char);
}

void search_cancel(void) {
  if (!ed_is_searching)
    return;
  ed_is_searching = false;
  ed_search_commit_after_asset_preview = false;
  FileManagerState *s = &editor.file_manager;
  bool ignored = false;
  (void)obs_monad_live_editor_filesystem_tree_command("restore", "", &ignored);
  s->selected_index = s_saved_selected_index;
  int64_t selected = s->selected_index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
  ed_search_match_count = 0;
  ed_search_current_idx = -1;

  ed_fs_tree_state.scroll.y = s_saved_scroll_y;
  ed_fs_tree_state.scroll.target = s_saved_scroll_target;
  ed_fs_tree_state.scroll.start = s_saved_scroll_y;
  ed_fs_tree_state.scroll.t = 1.0f;

  file_manager_refresh();

  keymap_clear_overriding();
  set_active_text_input(NULL);
}

void search_commit(void) {
  if (!ed_is_searching)
    return;
  FileManagerState *s = &editor.file_manager;
  if (ed_search_current_idx >= 0 &&
      ed_search_current_idx < ed_search_match_count) {
    const int item_index = ed_search_matches[ed_search_current_idx];
    if (item_index >= 0 && item_index < s->item_count) {
      FileItem *item = &s->items[item_index];
      s->selected_index = item_index;
      ed_fs_tree_state.selected_index = item_index;
      int64_t selected = item_index;
      (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);

      const char *dot = strrchr(item->name, '.');
      char extension[32] = {0};
      if (dot) {
        const size_t length = strlen(dot);
        if (length < sizeof(extension)) {
          for (size_t i = 0; i <= length; ++i)
            extension[i] = (char)tolower((unsigned char)dot[i]);
        } else {
          memcpy(extension, ".unknown", sizeof(".unknown"));
        }
      }
      ObsMonadFilesystemActivation activation;
      if (obs_monad_live_editor_filesystem_activation(
              extension, item->type == FILE_ITEM_FILE, &activation)) {
        if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW) {
          const size_t path_length =
              strnlen(item->full_path, sizeof(ed_asset_preview_path));
          if (path_length && path_length < sizeof(ed_asset_preview_path)) {
            memcpy(ed_asset_preview_path, item->full_path, path_length + 1);
            ed_asset_preview_pending = true;
            ed_search_commit_after_asset_preview = true;
          } else {
            message(MSG_ERROR, "Asset path is too long");
          }
        } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_IMAGE_PREVIEW) {
          float sh = (float)context.drawExtent.height;
          image_viewer_open(&ed_image_viewer, item, ed_ui_mx, sh - ed_ui_my);
          search_finish();
        } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_TEXT) {
          if (!text_editor_open(item->full_path)) {
            message(MSG_ERROR, "Failed to open file in text editor");
          } else {
            editor_open_panel(PANEL_BOTTOM);
            search_finish();
          }
        }
      }
    }
  }
  if (ed_is_searching)
    search_finish();
}

void search_finish(void) {
  if (!ed_is_searching)
    return;
  ed_is_searching = false;

  keymap_clear_overriding();
  set_active_text_input(NULL);
}
