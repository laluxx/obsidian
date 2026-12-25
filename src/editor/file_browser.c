/// file_browser — the files panel and its directory cache
#include "editor_internal.h"
#include "text_editor.h"
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

/// State

static double s_last_item_click_time = 0.0;
static int s_last_clicked_item = -1;
#define CACHE_MAX_DIRS 16
static FsCache s_fs_cache[CACHE_MAX_DIRS];
static int s_fs_cache_count = 0;

/// Implementation

static FsCache *find_cached_parent(const char *dir) {
  FsCache *best = NULL;
  size_t max_len = 0;
  size_t dir_len = strlen(dir);
  for (int i = 0; i < s_fs_cache_count; i++) {
    size_t len = strlen(s_fs_cache[i].root);
    if (len > max_len && len < dir_len &&
        strncmp(s_fs_cache[i].root, dir, len) == 0) {
      best = &s_fs_cache[i];
      max_len = len;
    }
  }
  return best;
}

static void populate_cache_recursive(const char *root, FsCache *c,
                                     const char *current_dir) {
  DIR *dir = opendir(current_dir);
  if (!dir)
    return;
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.')
      continue; // skip hidden
    char full[512];
    snprintf(full, sizeof(full), "%s/%s", current_dir, entry->d_name);

    struct stat st;
    if (stat(full, &st) == 0) {
      if (c->count < CACHE_MAX_FILES) {
        const char *rel = full + strlen(root);
        if (rel[0] == '/')
          rel++;
        strncpy(c->paths[c->count], rel, 127);
        c->count++;
      }
      if (S_ISDIR(st.st_mode))
        populate_cache_recursive(root, c, full);
    }
  }
  closedir(dir);
}

FsCache *get_or_build_cache(const char *dir, bool force_refresh) {
  if (!force_refresh) {
    for (int i = 0; i < s_fs_cache_count; i++) {
      if (strcmp(s_fs_cache[i].root, dir) == 0)
        return &s_fs_cache[i];
    }
    FsCache *parent = find_cached_parent(dir);
    if (parent && s_fs_cache_count < CACHE_MAX_DIRS) {
      FsCache *c = &s_fs_cache[s_fs_cache_count++];
      strncpy(c->root, dir, sizeof(c->root) - 1);
      c->count = 0;
      const char *prefix = dir + strlen(parent->root);
      if (prefix[0] == '/')
        prefix++;
      size_t prefix_len = strlen(prefix);
      for (int i = 0; i < parent->count; i++) {
        if (strncmp(parent->paths[i], prefix, prefix_len) == 0 &&
            parent->paths[i][prefix_len] == '/') {
          strncpy(c->paths[c->count], parent->paths[i] + prefix_len + 1, 127);
          c->count++;
        }
      }
      return c; // Incremental build successful!
    }
  }
  if (s_fs_cache_count >= CACHE_MAX_DIRS)
    s_fs_cache_count = 0; // Simple eviction
  FsCache *c = &s_fs_cache[s_fs_cache_count++];
  strncpy(c->root, dir, sizeof(c->root) - 1);
  c->count = 0;
  populate_cache_recursive(dir, c, dir);
  return c;
}

void render_emacs_input_box(float box_x, float box_y, float box_w,
                                   float box_h, const char *query,
                                   int cursor_pos, double last_key_time) {
  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);
  if (!editor.font)
    return;

  float cursor_w = font_width(editor.font);
  float cursor_h = box_h;
  float ty = box_y + (editor.font->descent * 2);

  double time_since_key = glfwGetTime() - last_key_time;
  bool cursor_visible =
      (time_since_key < 0.5) || (fmod(time_since_key, 1.0) < 0.5);

  float cur_draw_x = box_x + 8.0f;
  int len = strlen(query);

  for (int i = 0; i <= len; i++) {
    bool is_cursor_pos = (i == cursor_pos);
    char c = (i < len) ? query[i] : '\0';

    if (is_cursor_pos && cursor_visible) {
      exQuad2D((vec2){cur_draw_x, box_y}, (vec2){cursor_w, cursor_h},
               (vec4){2.0f, 2.0f, 2.0f, 2.0f}, 0.0f, CT.accent, CT.accent);
    }

    if (c != '\0') {
      Color col = (is_cursor_pos && cursor_visible) ? CT.bg_deep : CT.accent;
      float adv = character(editor.font, (uint32_t)c, cur_draw_x, ty, col);
      cur_draw_x += adv > 0.0f ? adv : cursor_w;
    } else if (is_cursor_pos) {
      break;
    }
  }
}

static void fs_on_drag(int index, const TreeViewItem *tree_item) {
  (void)index;
  if (!ed_file_drag_active) {
    ed_file_drag_active = true;
    ed_file_drag_item = (FileItem *)tree_item->user_data;
    ed_file_drag_start_x = (float)ed_ui_mx;
    ed_file_drag_start_y = (float)ed_ui_my;
    ed_file_drag_load_requested = false;
    ed_ui_active_id = &ed_file_drag_active; // Block other UI elements
  }
}

static void fs_on_select(int index, const TreeViewItem *tree_item) {
  FileManagerState *s = &editor.file_manager;
  s->selected_index = index;
  ed_fs_tree_state.selected_index = index;
  int64_t selected = index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);

  FileItem *item = (FileItem *)tree_item->user_data;
  double now = glfwGetTime();
  bool is_double_click = false;
  if (!obs_monad_live_editor_filesystem_double_click(s_last_clicked_item, index,
                                                     s_last_item_click_time,
                                                     now, &is_double_click)) {
    fprintf(stderr, "Monad filesystem double-click policy failed\n");
    s_last_clicked_item = index;
    s_last_item_click_time = now;
    return;
  }
  if (is_double_click) {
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
          ed_search_commit_after_asset_preview = ed_is_searching;
        } else {
          message(MSG_ERROR, "Asset path is too long");
        }
      } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_IMAGE_PREVIEW) {
        float sh = (float)context.drawExtent.height;
        image_viewer_open(&ed_image_viewer, item, ed_ui_mx, sh - ed_ui_my);
        if (ed_image_viewer.visible)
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
    s_last_clicked_item = -1;
  } else {
    s_last_clicked_item = index;
    s_last_item_click_time = now;
  }
}

static void fs_on_toggle_expand(int index, const TreeViewItem *tree_item) {
  FileManagerState *s = &editor.file_manager;
  FileItem *item = (FileItem *)tree_item->user_data;
  s->selected_index = index;
  ed_fs_tree_state.selected_index = index;
  int64_t selected = index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
  bool expanded = item->expanded;
  if (!obs_monad_live_editor_filesystem_tree_command("toggle", item->full_path,
                                                     &expanded))
    return;
  file_manager_refresh();
}

void render_filesystem_content(float cx, float cy, float cw, float ch) {
  FileManagerState *s = &editor.file_manager;
  int64_t selected = -1;
  if (obs_monad_live_editor_filesystem_tree_selection(&selected, false) &&
      selected >= -1 && selected < FILE_MANAGER_MAX_ITEMS)
    s->selected_index = (int)selected;

  exQuad2D((vec2){cx - PAD, cy}, (vec2){cw + PAD * 2.0f, ch},
           (vec4){0, 0, 0, 0}, 0.0f, CT.bg, CT.bg);

  float tab_h = TITLE_H;
  float tab_y = cy + ch - tab_h;

  if (!editor.fs_collapsed || editor.fs_anim_t < 1.0f) {
    static TreeViewItem tv_items[FILE_MANAGER_MAX_ITEMS];
    for (int i = 0; i < s->item_count; i++) {
      FileItem *fi = &s->items[i];
      TreeViewItem *tv = &tv_items[i];
      tv->name = fi->name;
      tv->type = (fi->type == FILE_ITEM_DIR) ? TREE_ITEM_DIR : TREE_ITEM_FILE;
      tv->tag = 0;
      tv->depth = fi->depth;
      tv->expanded = fi->expanded;
      tv->selected = (s->selected_index == i);
      const bool folder = fi->type == FILE_ITEM_DIR;
      tv->icon = !folder        ? obs_icon_for_file(fi->name)
                 : fi->expanded ? OBS_ICON_FOLDER_OPEN
                                : OBS_ICON_FOLDER;
      tv->icon_tint = folder ? CT.accent
                      : tv->icon == OBS_ICON_FILE_MODEL || tv->icon == OBS_ICON_SCENE
                          ? CT.success
                      : tv->icon == OBS_ICON_FILE_IMAGE || tv->icon == OBS_ICON_WORLD
                          ? CT.blue
                          : CT.text_dim;
      tv->user_data = fi;
    }

    ed_fs_tree_state.selected_index = s->selected_index;

    int beam_current = (ed_is_searching && ed_search_current_idx >= 0)
                           ? ed_search_matches[ed_search_current_idx]
                           : -1;
    TreeViewSearchOverlay search_overlay = {
        .active = ed_is_searching,
        .current_match_index = beam_current,
        .prev_match_index = ed_search_prev_match_idx,
        .anim_t = ed_search_anim_t,
    };

    static const TreeViewCallbacks fs_cb = {
        .on_select = fs_on_select,
        .on_toggle_expand = fs_on_toggle_expand,
        .on_drag = fs_on_drag,
    };

    if (s->item_count == 0)
      ed_empty(OBS_ICON_FOLDER_OPEN, "Nothing in this folder", "", cx, cy, cw,
               tab_y - cy);
    tree_view_render(&ed_fs_tree_state, tv_items, s->item_count, cx - 6.0f, cy,
                     cw + 12.0f, tab_y - cy, &search_overlay, &fs_cb);
  }

  exQuad2D((vec2){cx - PAD, tab_y}, (vec2){cw + PAD * 2.0f, tab_h},
           (vec4){0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, CT.bg_alt, CT.bg_alt);
  quad2D((vec2){cx - PAD, tab_y + tab_h - 1.0f}, (vec2){cw + PAD * 2.0f, 1.0f},
         ed_line_color());
  obs_icon_draw(OBS_ICON_FOLDER, cx, tab_y + 7.0f, OBS_ICON_SIZE, CT.text_dim);
  const float label_x = cx + 26.0f;
  text(editor.font, "Files", label_x, ed_baseline(tab_y, tab_h), CT.text);
  if (!ed_is_searching &&
      ed_icon_button(OBS_ICON_SEARCH, cx + cw - 22.0f, tab_y + 3.0f, 26.0f, false,
                     "Search files", "editor-search-start-command"))
    search_start();

  if (ed_is_searching) {
    char counter_str[32] = "0/0";
    if (ed_search_match_count > 0)
      snprintf(counter_str, sizeof(counter_str), "%d/%d",
               ed_search_current_idx + 1, ed_search_match_count);
    float counter_text_w = measure_text_width(editor.font, counter_str, 1.0f);
    float mc_w = counter_text_w + 16.0f;
    float sb_x =
        label_x + measure_text_width(editor.font, "Files", 1.0f) + 14.0f;
    float sb_w = cw - (sb_x - cx) - PAD - mc_w - 8.0f;
    float sb_h = editor.font->ascent - editor.font->descent + 8.0f;
    float sb_y = tab_y + (tab_h - sb_h) * 0.5f;
    render_emacs_input_box(sb_x, sb_y, sb_w, sb_h, ed_search_input.text,
                           ed_search_input.point, ed_search_last_key_time);
    float mc_h = tab_h - 8.0f;
    float mc_x = sb_x + sb_w + 8.0f;
    float mc_y = tab_y + 4.0f;
    exQuad2D((vec2){mc_x, mc_y}, (vec2){mc_w, mc_h},
             (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 0.0f, CT.accent, CT.accent);
    text(editor.font, counter_str, mc_x + 8.0f, mc_y + mc_h * 0.5f - 2.0f,
         CT.bg);
  }
}

// Native POSIX case-insensitive sort, prioritizing folders
static int compare_file_items(const void *a, const void *b) {
  const FileItem *fa = (const FileItem *)a;
  const FileItem *fb = (const FileItem *)b;
  if (fa->type != fb->type)
    return fa->type == FILE_ITEM_DIR ? -1 : 1;
  return strcasecmp(fa->name, fb->name);
}

// Deep recursive scanner matching the Godot Tree topology
static void scan_dir_recursive(FileManagerState *s, const char *path,
                               int depth) {
  DIR *dir = opendir(path);
  if (!dir)
    return;

  FileItem *local_items = malloc(256 * sizeof(FileItem));
  int local_count = 0;

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL && local_count < 256) {
    if (entry->d_name[0] == '.')
      continue; // skip hidden

    FileItem *item = &local_items[local_count++];
    strncpy(item->name, entry->d_name, sizeof(item->name) - 1);
    item->name[sizeof(item->name) - 1] = '\0';
    snprintf(item->full_path, sizeof(item->full_path), "%s/%s", path,
             entry->d_name);
    item->depth = depth;

    struct stat st;
    if (stat(item->full_path, &st) == 0) {
      item->type = S_ISDIR(st.st_mode) ? FILE_ITEM_DIR : FILE_ITEM_FILE;
      item->size_bytes = (size_t)st.st_size;
    } else {
      item->type = FILE_ITEM_FILE;
      item->size_bytes = 0;
    }

    item->expanded = false;
    if (item->type == FILE_ITEM_DIR) {
      bool expanded = false;
      if (obs_monad_live_editor_filesystem_tree_command(
              "contains", item->full_path, &expanded))
        item->expanded = expanded;
    }
  }
  closedir(dir);

  if (local_count > 1) {
    qsort(local_items, local_count, sizeof(FileItem), compare_file_items);
  }

  // Append sorted items to master list, and immediately recurse if expanded!
  for (int i = 0; i < local_count; i++) {
    if (s->item_count >= FILE_MANAGER_MAX_ITEMS)
      break;
    s->items[s->item_count] = local_items[i];
    s->item_count++;

    if (local_items[i].expanded) {
      scan_dir_recursive(s, local_items[i].full_path, depth + 1);
    }
  }
  free(local_items);
}

bool file_manager_navigate(const char *path) {
  FileManagerState *s = &editor.file_manager;
  if (strcmp(s->current_path, path) != 0) {
    bool ignored = false;
    (void)obs_monad_live_editor_filesystem_tree_command("clear", "", &ignored);
  }
  s->item_count = 0;
  strncpy(s->current_path, path, sizeof(s->current_path) - 1);
  s->current_path[sizeof(s->current_path) - 1] = '\0';
  scan_dir_recursive(s, s->current_path, 0);
  return true;
}

const char *file_manager_default_root(void) {
  DIR *assets = opendir("./assets");
  if (assets) {
    closedir(assets);
    return "./assets";
  }
  return ".";
}

void file_manager_refresh(void) {
  FileManagerState *s = &editor.file_manager;
  s->item_count = 0;
  // Prefer project assets; source-only checkouts can use the working tree.
  if (s->current_path[0] == '\0') {
    strncpy(s->current_path, file_manager_default_root(),
            sizeof(s->current_path) - 1);
  }
  scan_dir_recursive(s, s->current_path, 0);
}
