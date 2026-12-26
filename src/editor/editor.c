/// editor — start, update, draw and route input
#include "../monad/ui_api.h"
#include "editor_internal.h"
#include "model_drop.h"
#include "panel_dock.h"
#include "glass.h"
#include "toolbar.h"
#include "add_menu.h"
#include "animation_editor.h"
#include "editor_frames.h"
#include "gltf_loader.h"
#include "repl_panel.h"
#include "code_lens.h"
#include "text_editor.h"
#include "wall_text.h"
#include "window.h"

/// State

Editor editor = {0};
// UI Input State
double ed_ui_mx = 0.0;
double ed_ui_my = 0.0;
bool ed_ui_mdown = false;
ColorPickerState ed_color_picker;
bool ed_grab_just_finished = false;
KeyChordMap ed_grab_keymap;
static KeyChordMap s_editor_frame_keymap;
static KeyChordMap s_image_editor_keymap;
// Initialize deeply offscreen so the first pop springs in naturally
static EditorMessage s_message = {.x = 20.0f, .y = -200.0f};
ImageViewerState ed_image_viewer = {0};
static double s_bottom_click_time = 0.0;
static float s_bottom_saved_size = 280.0f;
static float s_bottom_anim_t = 1.0f;
static float s_bottom_start_size = 280.0f;
static float s_bottom_target_size = 280.0f;
// --- Drag & Drop State ---
bool ed_file_drag_active = false;
FileItem *ed_file_drag_item = NULL;
float ed_file_drag_start_x = 0.0f;
float ed_file_drag_start_y = 0.0f;
bool ed_file_drag_load_requested = false;
bool ed_gltf_import_pending;
bool ed_asset_preview_pending;
bool ed_search_commit_after_asset_preview;
char ed_asset_preview_path[FILE_MANAGER_MAX_PATH];
float ed_search_anim_t = 0.0f;
KeyChordMap editor_search_keymap;
// Animation constants
#define EDITOR_MAX_DT 0.05f     // cap dt to avoid jumps after focus loss

/// Implementation

/* An icon, the words, and even margins. */
static float message_width(void) {
  return measure_text_width(editor.font, s_message.text, 1.0f) + 58.0f;
}

void message(MessageType type, const char *text) {
  strncpy(s_message.text, text, sizeof(s_message.text) - 1);
  s_message.text[sizeof(s_message.text) - 1] = '\0';
  s_message.type = type;
  s_message.timer = 3.0f; // Stay on screen for 3 seconds
  s_message.active = true;
  s_message.copied_feedback_timer = 0.0f;

  // If it was completely offscreen, snap it to the bottom to prepare for a
  // fresh spring bounce
  if (s_message.y < -100.0f) {
    s_message.x = 20.0f;
    s_message.y = -100.0f;
    s_message.vel_x = 0.0f;
    s_message.vel_y = 0.0f;
  }
}

Color lerp_color(Color a, Color b, float t) {
  t = clampf(t, 0.0f, 1.0f);
  return (Color){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                 a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

bool editor_wants_mouse_internal(bool include_message_hover,
                                        bool include_grab_guard) {
  if (include_grab_guard && (ed_grab_active || ed_grab_just_finished))
    return true;
  if (add_menu_is_open())
    return true; // Modal interception

  if (adjust_state.active) {
    float ax, ay, aw, ah;
    editor_adjust_panel_rect(&ax, &ay, &aw, &ah);
    if (ed_ui_mx >= ax && ed_ui_mx <= ax + aw && ed_ui_my >= ay &&
        ed_ui_my <= ay + ah)
      return true;
  }

  float sh = (float)context.drawExtent.height;
  double raw_y = sh - ed_ui_my;
  if (ed_image_viewer.visible &&
      ui_window_wants_mouse(&ed_image_viewer.window, ed_ui_mx, raw_y))
    return true;
  if (ed_color_picker.visible &&
      colorpicker_wants_mouse(&ed_color_picker, ed_ui_mx, raw_y))
    return true;
  if (code_lens_contains(ed_ui_mx, ed_ui_my))
    return true;
  if (ed_popup_is_open(NULL) || editor_guide_contains(ed_ui_mx, ed_ui_my))
    return true;
  if (text_editor_wants_mouse(ed_ui_mx, raw_y))
    return true;
  if (obs_repl_panel_wants_mouse(ed_ui_mx, raw_y))
    return true;

  if (editor.font) {
    float h = editor.font->ascent - editor.font->descent + 32.0f;
    if (s_message.active || s_message.y > -(h + 5.0f)) {
      float w = message_width();
      if (include_message_hover && ui_hovered(s_message.x, s_message.y, w, h))
        return true;
      if (s_message.is_dragging)
        return true;
    }
  }

  if (ed_ui_active_id != NULL && ed_ui_active_id != &ed_file_drag_active)
    return true; // Actively dragging UI
  if (panel_dock_holds() || editor_toolbar_contains(ed_ui_mx, ed_ui_my) || obs_glass_contains(ed_ui_mx, ed_ui_my))
    return true;
  for (int i = 0; i < PANEL_COUNT; i++) {
    Panel *p = &editor.panels[i];
    if (p->t < 0.0005f)
      continue;
    float x, y, w, h;
    panel_get_rect(p, &x, &y, &w, &h);
    if (ui_hovered(x, y, w, h))
      return true; // Hovering an open panel
  }
  return false;
}

bool editor_wants_mouse(void) {
  return editor_wants_mouse_internal(true, true);
}

void editor_mouse_move(double xpos, double ypos) {
  float sh = (float)context.drawExtent.height;
  ed_ui_mx = xpos;
  ed_ui_my = sh - ypos; // Align with panel Y-up coordinates
  if (s_message.is_dragging && !s_message.moved_since_press) {
    float dx = (float)ed_ui_mx - s_message.press_x;
    float dy = (float)ed_ui_my - s_message.press_y;
    s_message.moved_since_press = dx * dx + dy * dy > 25.0f;
  }
  if (model_drop_carried()) {
    ObsViewportPixel pixel;
    const bool there = !editor_wants_mouse() && editor_file_drag_pixel(xpos, ypos, &pixel);
    model_drop_aim(there ? pixel.x : -1.0, there ? pixel.y : -1.0);
  } else if (ed_file_drag_active) {
    ObsViewportPixel pixel;
    if (!editor_wants_mouse() && editor_file_drag_pixel(xpos, ypos, &pixel))
      (void)editor_update_file_texture_preview(pixel.x, pixel.y);
    else
      editor_restore_file_texture_preview();
  }

  if (ed_grab_active && ed_duplicate_placement_active &&
      (fabs((double)ed_grab_start_mx - ed_ui_mx) > 0.01 ||
       fabs((double)ed_grab_start_my - ed_ui_my) > 0.01))
    ed_grab_cursor_moved = true;

  if (vertico_mouse_move(ed_ui_mx, ed_ui_my))
    return;

  if (add_menu_is_open()) {
    add_menu_mouse_move(ed_ui_mx, ed_ui_my);
    return; // Consumed
  }

  // Modal Grab Mouse Interception
  if (ed_grab_active) {
    return;
  }

  if (obs_repl_panel_mouse_move(xpos, ypos))
    return;

  if (ed_image_viewer.visible) {
    ui_window_mouse_move(&ed_image_viewer.window, xpos, ypos);
  }
  if (ed_color_picker.visible) {
    colorpicker_mouse_move(&ed_color_picker, xpos, ypos);
  }
}

/* Escape lets go of a file that is dragged, and puts its model away. */
bool editor_file_drag_key(int key, int action) {
  const bool model = model_drop_key(key, action);
  if (!model && (key != GLFW_KEY_ESCAPE || action != GLFW_PRESS || !ed_file_drag_active))
    return false;
  if (ed_ui_active_id == &ed_file_drag_active)
    ed_ui_active_id = NULL;
  ed_file_drag_active = ed_file_drag_load_requested = false;
  ed_file_drag_item = NULL;
  ed_ui_mdown = false;
  editor_cancel_texture_preview();
  return true;
}

bool editor_scroll(double x, double y, double x_offset, double y_offset) {
  if (!editor.initialized || (x_offset == 0.0 && y_offset == 0.0))
    return false;
  if (model_drop_scroll(y_offset, hierarchy_modifier_down(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT)))
    return true;
  return obs_scroll_wheel(context.window, (float)x,
                          (float)context.drawExtent.height - (float)y, x_offset,
                          y_offset);
}

/// Wheel over what is not a plain list

static void wheel_bottom(double dx, double dy) {
  if (g_anim_editor.visible)
    anim_editor_scroll(dx, dy);
  else
    text_editor_scroll(dy);
}

static void wheel_minibuffer(double dx, double dy) {
  (void)dx;
  vertico_scroll(dy);
}

static void wheel_repl(double dx, double dy) {
  (void)dx;
  obs_repl_panel_scroll(dy);
}

void editor_mouse_button(int button, int action, int mods) {
  float sh = (float)context.drawExtent.height;
  double raw_y = sh - ed_ui_my;

  if (editor.mesh_edit_mode && !ed_grab_active &&
      button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS &&
      !editor_wants_mouse()) {
    /* Activate the pane under the pointer before edit-mode picking queries
     * its camera and viewport. */
    (void)obs_editor_frame_select_window_at((float)ed_ui_mx, (float)ed_ui_my);
    editor_mesh_edit_select_at(ed_ui_mx, raw_y, (mods & GLFW_MOD_SHIFT) != 0);
    return;
  }

  if (vertico_mouse_button(button, action, ed_ui_mx, ed_ui_my))
    return;
  if (!ed_grab_active && code_lens_mouse_button(button, action))
    return;

  if (add_menu_is_open()) {
    if (add_menu_mouse_button(button, action, ed_ui_mx, ed_ui_my))
      return;
  }

  // Modal Grab Input Interception
  if (ed_grab_active) {
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
      grab_confirm();
    } else if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
      grab_cancel();
    }
    return; // Consume all mouse clicks while grabbing
  }

  if (obs_repl_panel_mouse_button(button, action, ed_ui_mx, raw_y))
    return;

  // Highest Z-order popup gets first priority
  if (ed_image_viewer.visible) {
    if (ui_window_mouse_button(&ed_image_viewer.window, button, action, ed_ui_mx,
                               raw_y)) {
      return;
    }
  }
  if (ed_color_picker.visible) {
    if (colorpicker_mouse_button(&ed_color_picker, button, action, ed_ui_mx,
                                 raw_y)) {
      return; // Input consumed by the color picker
    }
  }

  if (action == GLFW_PRESS &&
      (button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_MIDDLE))
    (void)obs_editor_frame_select_window_at((float)ed_ui_mx, (float)ed_ui_my);

  if (adjust_state.active) {
    float ax, ay, aw, ah;
    editor_adjust_panel_rect(&ax, &ay, &aw, &ah);
    if (ed_ui_mx >= ax && ed_ui_mx <= ax + aw && ed_ui_my >= ay &&
        ed_ui_my <= ay + ah) {
      if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
        ed_ui_mdown = true;
        ed_ui_mclicked = true;
      } else if (action == GLFW_RELEASE) {
        ed_ui_mdown = false;
        ed_ui_active_id = NULL;
      }
      return; // Consume input inside panel
    } else if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT) {
      adjust_state.active =
          false; // Dismiss only on left click outside, allowing pan/orbit
    }
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    if (action == GLFW_PRESS) {
      // Check Message Drag
      if (editor.font && (s_message.active || s_message.y > -80.0f)) {
        float w = message_width();
        float h = editor.font->ascent - editor.font->descent + 32.0f;
        if (ed_ui_mx >= s_message.x && ed_ui_mx <= s_message.x + w &&
            ed_ui_my >= s_message.y && ed_ui_my <= s_message.y + h) {
          bool dragging = s_message.is_dragging;
          if (!obs_monad_live_editor_message_drag_transition(
                  s_message.is_dragging, true, false, true, &dragging)) {
            fprintf(stderr, "Monad editor-message drag activation failed\n");
            return;
          }
          s_message.is_dragging = dragging;
          s_message.drag_offset_x = (float)ed_ui_mx - s_message.x;
          s_message.drag_offset_y = (float)ed_ui_my - s_message.y;
          s_message.press_x = (float)ed_ui_mx;
          s_message.press_y = (float)ed_ui_my;
          s_message.moved_since_press = false;
          ed_ui_mdown = true;
          ed_ui_mclicked = true;
          return; // Consumed!
        }
      }

      if (panel_dock_press())
        return;

      if (editor.panels[PANEL_BOTTOM].open &&
          editor.panels[PANEL_BOTTOM].t > 0.01f) {
        float px, py, pw, ph;
        panel_get_rect(&editor.panels[PANEL_BOTTOM], &px, &py, &pw, &ph);
        float bar_y = py + ph - TEXT_EDITOR_TITLE_H;

        float close_size = 16.0f;
        float close_x = px + pw - 14.0f - close_size;
        bool close_hit = ed_ui_mx >= close_x - 8.0f &&
                         ed_ui_mx <= close_x + close_size + 8.0f &&
                         ed_ui_my >= bar_y &&
                         ed_ui_my <= bar_y + TEXT_EDITOR_TITLE_H;

        /* Relaxed bounds so fast or slight-off clicks still capture. */
        float hit_y_min = g_anim_editor.visible ? bar_y : bar_y - 8.0f;
        bool title_hit = ed_ui_mx >= px && ed_ui_mx <= px + pw &&
                         ed_ui_my >= hit_y_min &&
                         ed_ui_my <= bar_y + TEXT_EDITOR_TITLE_H + 8.0f;
        bool transport_hit = false;
        if (title_hit && g_anim_editor.visible) {
          float label_w = 0.0f;
          if (g_anim_editor.selected_track >= 0 &&
              g_anim_editor.selected_track < g_anim_editor.track_count)
            label_w = measure_text_width(
                editor.font,
                g_anim_editor.tracks[g_anim_editor.selected_track].name, 1.0f);
          float btn_start = px + 12.0f + label_w + 12.0f;
          float btn_end = btn_start + 64.0f;
          transport_hit = ed_ui_mx >= btn_start && ed_ui_mx <= btn_end;
        }
        double now = glfwGetTime();
        bool collapsed =
            editor.panels[PANEL_BOTTOM].size <= TEXT_EDITOR_TITLE_H + 2.0f;
        bool double_click = now - s_bottom_click_time < 0.3;
        int title_action = 0;
        if (!obs_monad_live_editor_bottom_panel_title_action(
                close_hit, title_hit, transport_hit, collapsed, double_click,
                &title_action)) {
          fprintf(stderr, "Monad bottom-panel title action policy failed\n");
          title_action = 0;
        }

        if (title_action == 1) {
          if (g_anim_editor.visible) {
            anim_editor_close();
          } else {
            extern void text_editor_close(void);
            text_editor_close();
          }
          ed_ui_mdown = true;
          ed_ui_mclicked = true;
          return; /* Consumed! */
        }

        if (title_action == 2) {
          s_bottom_start_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_target_size =
              s_bottom_saved_size > TEXT_EDITOR_TITLE_H + 20.0f
                  ? s_bottom_saved_size
                  : 280.0f;
          s_bottom_anim_t = 0.0f;
        } else if (title_action == 3) {
          s_bottom_saved_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_start_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_target_size = TEXT_EDITOR_TITLE_H;
          s_bottom_anim_t = 0.0f;
        } else if (title_action == 4) {
          ed_ui_active_id = &editor.panels[PANEL_BOTTOM].size;
          ed_ui_drag_start_y = (float)ed_ui_my;
          ed_ui_drag_start_val = editor.panels[PANEL_BOTTOM].size;
        }
        if (title_action >= 2 && title_action <= 4) {
          s_bottom_click_time = now;
          ed_ui_mdown = true;
          ed_ui_mclicked = true;
          return; /* Consumed! */
        }
      }

      if (g_anim_editor.visible &&
          anim_editor_wants_mouse(ed_ui_mx, sh - ed_ui_my)) {
        anim_editor_mouse_button(button, action, ed_ui_mx, sh - ed_ui_my);
        return; /* Consumed! */
      }
      if (!g_anim_editor.visible &&
          text_editor_wants_mouse(ed_ui_mx, sh - ed_ui_my)) {
        text_editor_mouse_button(button, action, ed_ui_mx, sh - ed_ui_my);
        return; /* Consumed! */
      }

      ed_ui_mdown = true;
      ed_ui_mclicked = true;
    } else if (action == GLFW_RELEASE) {
      if (ed_file_drag_active) {
        ed_file_drag_active = false;
        ed_ui_active_id = NULL;
        model_drop_release();

        if (!ed_file_drag_load_requested && ed_file_drag_item) {
          bool over_panel = false;
          for (int i = 0; i < PANEL_COUNT; i++) {
            Panel *p = &editor.panels[i];
            if (p->t < 0.0005f)
              continue;
            float px, py, pw, ph;
            panel_get_rect(p, &px, &py, &pw, &ph);
            if (ed_ui_mx >= px && ed_ui_mx <= px + pw && ed_ui_my >= py &&
                ed_ui_my <= py + ph) {
              over_panel = true;
              break;
            }
          }
          if (!over_panel && ed_file_drag_item->type == FILE_ITEM_DIR) {
            message(MSG_WARNING, "Cannot load a folder!");
          } else if (!over_panel) {
            const char *ext = strrchr(ed_file_drag_item->name, '.');
            const bool texture_file = editor_texture_extension_supported(ext);
            if (texture_file) {
              ObsViewportPixel pixel;
              const bool has_pixel =
                  editor_file_drag_pixel(ed_ui_mx, (double)sh - ed_ui_my, &pixel);
              if (has_pixel)
                (void)editor_update_file_texture_preview(pixel.x, pixel.y);
              if (ed_file_drag_preview_mesh >= 0) {
                (void)editor_commit_texture_preview();
              } else if (!has_pixel ||
                         !editor_drop_texture_file_at(
                             ed_file_drag_item->full_path, pixel.x, pixel.y)) {
                message(MSG_WARNING, "Drop an image onto a visible mesh");
              }
            } else if (ext && strcasecmp(ext, ".scn") == 0) {
              if (!obs_editor_frame_open_scene(ed_file_drag_item->full_path,
                                               false))
                message(MSG_ERROR, "Could not open dropped scene");
              else {
                ed_file_drag_load_requested = true;
                if (ed_is_searching)
                  search_finish();
              }
            } else if (!ext || (strcasecmp(ext, ".gltf") != 0 &&
                                strcasecmp(ext, ".glb") != 0 &&
                                strcasecmp(ext, ".obj") != 0)) {
              message(MSG_ERROR, "Unsupported format!");
            }
          }
        }

        editor_cancel_texture_preview();
        ed_file_drag_item = NULL;
        ed_file_drag_load_requested = false;
      }

      if (s_message.is_dragging) {
        if (!s_message.moved_since_press) {
          setClipboardString(s_message.text);
          s_message.copied_feedback_timer = 1.2f;
        }
        bool dragging = s_message.is_dragging;
        if (!obs_monad_live_editor_message_drag_transition(
                s_message.is_dragging, false, true, false, &dragging)) {
          fprintf(stderr, "Monad editor-message drag release failed\n");
          dragging = false;
        }
        s_message.is_dragging = dragging;
        return; /* Consumed! */
      }

      /* Forward release to clear selection states */
      anim_editor_mouse_button(button, action, ed_ui_mx, sh - ed_ui_my);
      text_editor_mouse_button(button, action, ed_ui_mx, sh - ed_ui_my);

      ed_ui_mdown = false;
      ed_ui_active_id = NULL; /* Release drag */
    }
  }
}

static void open_animation_editor(void) {
  int idx = editor.inspector.selected_mesh_index;
  if (idx < 0) {
    message(MSG_WARNING, "Select a mesh first");
    return;
  }
  if (!anim_editor_open(idx)) {
    message(MSG_WARNING, "No animations on this mesh");
    return;
  }
  editor_open_panel(PANEL_BOTTOM);
}

void editor_init(void) {
  memset(&editor, 0, sizeof(Editor));

  // ── Bottom — Text Editor ──────────────────────────────────────────────
  editor.panels[PANEL_BOTTOM] = (Panel){
      .side = PANEL_BOTTOM,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 280.0f,
      .min_size = 140.0f,
      .max_size = 600.0f,
      .ease_fn = ease_quart_out,
      .title = "Text Editor",
      .render_content = render_text_editor_panel,
  };

  // ── Right — Inspector ─────────────────────────────────────────────────
  editor.panels[PANEL_RIGHT] = (Panel){
      .side = PANEL_RIGHT,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 420.0f,
      .min_size = 200.0f,
      .max_size = 600.0f,
      .ease_fn = ease_quart_out,
      .title = "Properties",
      .render_content = render_right_panel,
  };

  // ── Top — Vertico ─────────────────────────────────────────────────────
  editor.panels[PANEL_TOP] = (Panel){
      .side = PANEL_TOP,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 380.0f,
      .min_size = 100.0f,
      .max_size = 800.0f,
      .ease_fn = ease_quart_out,
      .title = "Console",
      .render_content = render_vertico_panel,
  };

  // ── Left — Hierarchy ──────────────────────────────────────────────────
  editor.panels[PANEL_LEFT] = (Panel){
      .side = PANEL_LEFT,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 320.0f,
      .min_size = 200.0f,
      .max_size = 500.0f,
      .ease_fn = ease_quart_out,
      .title = "Scene",
      .render_content = render_hierarchy,
  };

  // ── Sub-states ────────────────────────────────────────────────────────
  editor.inspector.selected_mesh_index = -1;
  editor.inspector.show_aabb = false; /* the outline shows what is selected */
  editor.inspector.aabb_full_lines = false;
  editor.inspector.aabb_use_mesh_color = true;
  editor.inspector.aabb_color[0] = CT.bound.r;
  editor.inspector.aabb_color[1] = CT.bound.g;
  editor.inspector.aabb_color[2] = CT.bound.b;
  editor.inspector.aabb_color[3] = CT.bound.a;
  editor.hierarchy.selected_index = -1;
  editor.hierarchy.show_hidden = false;
  editor.inspector_fs_split = 0.66f;
  editor.fs_split_target = 0.66f;
  editor.fs_split_start = 0.5f;
  editor.fs_split_saved = 0.66f;
  editor.fs_anim_t = 1.0f;
  editor.fs_collapsed = false;
  editor.last_tab_click_time = 0.0;

  (void)obs_icons_init();
  obs_scroll_set_policy(obs_monad_live_editor_filesystem_tree_wheel_scroll);

  file_manager_navigate(file_manager_default_root());

  // ── Font ──────────────────────────────────────────────────────────────
  editor.font = load_editor_font(18);
  if (!editor.font) {
    fprintf(stderr,
            "Obsidian: no editor font available. Set OBSIDIAN_EDITOR_FONT "
            "to an accessible TTF/OTF file or install a monospace "
            "font visible to Fontconfig.\n");
    exit(EXIT_FAILURE);
  }

  keymap_init(&ed_grab_keymap);
  keymap_init(&editor_search_keymap);
  keymap_init(&s_editor_frame_keymap);
  keymap_init(&s_image_editor_keymap);
  bool registered =
      obs_monad_live_editor_register_map("global", &keymap) &&
      obs_monad_live_editor_register_map("transform", &ed_grab_keymap) &&
      obs_monad_live_editor_register_map("search", &editor_search_keymap) &&
      obs_monad_live_editor_register_map("frame-local",
                                         &s_editor_frame_keymap) &&
      obs_monad_live_editor_register_map("image-editor",
                                         &s_image_editor_keymap);
#define REGISTER_EDITOR_ACTION(name, action)                                   \
  registered =                                                                 \
      obs_monad_live_editor_register_action((name), (action)) && registered
  REGISTER_EDITOR_ACTION("editor-search-start", search_start);
  REGISTER_EDITOR_ACTION("editor-code-lens", code_lens_toggle);
  REGISTER_EDITOR_ACTION("editor-toggle-figures", editor_figures_toggle);
  REGISTER_EDITOR_ACTION("editor-toggle-guide", editor_guide_toggle);
  REGISTER_EDITOR_ACTION("editor-toggle-glass", obs_glass_toggle);
  REGISTER_EDITOR_ACTION("editor-open-animation-editor", open_animation_editor);
  REGISTER_EDITOR_ACTION("editor-toggle-mesh-edit-mode",
                         editor_toggle_mesh_edit_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-vertex-select",
                         editor_mesh_edit_vertex_select_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-edge-select",
                         editor_mesh_edit_edge_select_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-face-select",
                         editor_mesh_edit_face_select_mode);
  REGISTER_EDITOR_ACTION("editor-extrude-or-scale",
                         editor_extrude_or_scale_action);
  REGISTER_EDITOR_ACTION("editor-grab-cursor-without-selection",
                         editor_grab_cursor_without_selection);
  REGISTER_EDITOR_ACTION("editor-grab-cursor-and-select",
                         editor_grab_cursor_and_select);
  REGISTER_EDITOR_ACTION("editor-grab-selected-mesh",
                         editor_grab_selected_mesh);
  REGISTER_EDITOR_ACTION("editor-open-color-picker", cb_open_color_picker);
  REGISTER_EDITOR_ACTION("editor-rotate-under-cursor", cb_rotate_under_cursor);
  REGISTER_EDITOR_ACTION("repl-toggle-detached",
                         obs_repl_panel_toggle_detached);
  REGISTER_EDITOR_ACTION("editor-close-color-picker", cb_close_color_picker);
  REGISTER_EDITOR_ACTION("editor-toggle-visibility",
                         toggle_selected_visibility);
  REGISTER_EDITOR_ACTION("editor-delete-selected", delete_selected_mesh);
  REGISTER_EDITOR_ACTION("editor-duplicate-selected",
                         editor_duplicate_selected);
  REGISTER_EDITOR_ACTION("editor-search-cancel", search_cancel);
  REGISTER_EDITOR_ACTION("editor-search-commit", search_commit);
  REGISTER_EDITOR_ACTION("editor-search-next", search_next);
  REGISTER_EDITOR_ACTION("editor-search-prev", search_prev);
  REGISTER_EDITOR_ACTION("editor-search-backspace", editor_search_backspace);
  REGISTER_EDITOR_ACTION("editor-search-cursor-left",
                         editor_search_cursor_left);
  REGISTER_EDITOR_ACTION("editor-search-cursor-right",
                         editor_search_cursor_right);
  REGISTER_EDITOR_ACTION("editor-search-cursor-start",
                         editor_search_cursor_start);
  REGISTER_EDITOR_ACTION("editor-search-cursor-end", editor_search_cursor_end);
  REGISTER_EDITOR_ACTION("editor-search-delete-char",
                         editor_search_delete_char);
  REGISTER_EDITOR_ACTION("editor-search-kill-line", editor_search_kill_line);
#undef REGISTER_EDITOR_ACTION
  if (!registered)
    fprintf(stderr,
            "Obsidian Monad: could not register editor keymap commands\n");

  colorpicker_init(&ed_color_picker);
  image_viewer_init(&ed_image_viewer);
  tree_view_state_init(&ed_fs_tree_state);
  tree_view_state_init(&ed_hier_tree_state);
  tree_view_state_init(&ed_bone_tree_state);

  editor.last_time = glfwGetTime();
  editor.initialized = true;

  text_editor_init();
  anim_editor_init();
  obs_repl_panel_init();
}

void editor_cleanup(void) {
  if (!editor.initialized)
    return;
  if (ed_mesh_edit.moving)
    grab_cancel();
  editor.mesh_edit_mode = false;
  editor_mesh_edit_release();
  editor_mesh_edit_history_clear();
  editor_scene_delete_history_clear();
  if (keymap_get_overriding() == &ed_grab_keymap ||
      keymap_get_overriding() == &editor_search_keymap)
    keymap_clear_overriding();
  obs_repl_panel_cleanup();
  code_lens_cleanup();
  wall_text_cleanup();
  text_editor_cleanup();
  anim_editor_cleanup();
  if (editor.font) {
    destroy_font(editor.font);
    editor.font = NULL;
  }
  editor.initialized = false;
}

void editor_update(void) {
  if (!editor.initialized)
    return;
  if (editor.mesh_edit_mode &&
      (!scene || scene != ed_mesh_edit.owner_scene ||
       ed_mesh_edit.mesh_index < 0 ||
       ed_mesh_edit.mesh_index >= (int)scene->meshes.count ||
       scene->mesh_revision != ed_mesh_edit.owner_mesh_revision)) {
    if (ed_mesh_edit.moving)
      grab_cancel();
    editor.mesh_edit_mode = false;
    editor_mesh_edit_release();
    message(MSG_WARNING, "Edit Mode closed because its mesh changed");
  }

  double now = glfwGetTime();
  float dt = obs_editor_frames_iteration_active()
                 ? delta_time
                 : (float)(now - editor.last_time);
  editor.last_time = now;
  if (dt > EDITOR_MAX_DT)
    dt = EDITOR_MAX_DT;
  if (s_message.copied_feedback_timer > 0.0f) {
    s_message.copied_feedback_timer -= dt;
    if (s_message.copied_feedback_timer < 0.0f)
      s_message.copied_feedback_timer = 0.0f;
  }
  ed_ui_dt = dt;
  editor_async_gltf_poll();
  editor_async_obj_poll();
  if (ed_asset_preview_pending) {
    ed_asset_preview_pending = false;
    bool needs_load = false;
    const char *extension = strrchr(ed_asset_preview_path, '.');
    const bool model_only = extension && (strcasecmp(extension, ".gltf") == 0 ||
                                          strcasecmp(extension, ".glb") == 0);
    ObsSceneBuffer *buffer =
        obs_scene_buffer_open_async(ed_asset_preview_path, &needs_load);
    const bool frame_created =
        buffer && (model_only ? obs_editor_frame_create_model(buffer, true)
                              : obs_editor_frame_create(buffer, true));
    if (!frame_created) {
      if (buffer && needs_load)
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
      message(MSG_ERROR, "Could not open asset preview");
    } else {
      if (!model_only) {
        editor_open_panel(PANEL_LEFT);
        editor_open_panel(PANEL_RIGHT);
      }
      if (needs_load) {
        Scene *target = obs_scene_buffer_scene(buffer);
        const bool queued = extension && strcasecmp(extension, ".obj") == 0
                                ? editor_async_obj_request_for_scene(
                                      target, ed_asset_preview_path)
                                : editor_async_gltf_request_for_scene(
                                      target, ed_asset_preview_path);
        if (!queued) {
          obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
          message(MSG_ERROR, "Could not queue asynchronous asset load");
        } else {
          message(MSG_INFO, "Loading asset asynchronously");
        }
      } else if (obs_scene_buffer_asset_state(buffer) ==
                     OBS_SCENE_ASSET_READY &&
                 obs_scene_buffer_mesh_count(buffer) > 0) {
        if (model_only)
          obs_editor_frames_model_loaded(buffer);
        else
          inspector_select_mesh(0);
      }
      if (ed_search_commit_after_asset_preview)
        search_finish();
    }
    ed_search_commit_after_asset_preview = false;
  }
  if (ed_gltf_import_pending) {
    ed_gltf_import_pending = false;
    ObsSceneBuffer *destination = obs_scene_buffer_at(0);
    Scene *destination_scene = obs_scene_buffer_scene(destination);
    Scene *preview_scene = scene;
    if (!destination_scene || destination_scene == preview_scene) {
      message(MSG_WARNING, "No separate scene to import into");
    } else {
      scene = destination_scene;
      const bool imported = load_gltf(ed_gltf_import_path, destination_scene);
      scene = preview_scene;
      if (imported)
        message(MSG_SUCCESS, "glTF imported into the main scene");
      else
        message(MSG_ERROR, "Could not import glTF");
    }
  }

  if (ed_file_drag_active && ed_file_drag_item) {
    bool over_panel = false;
    for (int i = 0; i < PANEL_COUNT; i++) {
      Panel *p = &editor.panels[i];
      if (p->t < 0.0005f)
        continue;
      float px, py, pw, ph;
      panel_get_rect(p, &px, &py, &pw, &ph);
      if (ed_ui_mx >= px && ed_ui_mx <= px + pw && ed_ui_my >= py &&
          ed_ui_my <= py + ph) {
        over_panel = true;
        break;
      }
    }

    if (!over_panel && !ed_file_drag_load_requested) {
      if (model_drop_takes(ed_file_drag_item->full_path)) {
        ed_file_drag_load_requested = model_drop_begin(ed_file_drag_item->full_path);
        editor_mouse_move(ed_ui_mx, (double)context.drawExtent.height - ed_ui_my);
      }
    }
  }

  model_drop_step(dt);
  if (ed_grab_active) {
    apply_grab_update();
  }

  if (ed_ui_active_id == &editor.panels[PANEL_BOTTOM].size) {
    float sh = (float)context.drawExtent.height;
    float delta = (float)ed_ui_my - ed_ui_drag_start_y;
    float new_size = ed_ui_drag_start_val + delta;
    if (new_size < TEXT_EDITOR_TITLE_H)
      new_size = TEXT_EDITOR_TITLE_H;
    if (new_size > sh - TITLE_H)
      new_size = sh - TITLE_H;
    editor.panels[PANEL_BOTTOM].size = new_size;
  } else if (s_bottom_anim_t < 1.0f) {
    s_bottom_anim_t += 5.0f * dt;
    if (s_bottom_anim_t >= 1.0f) {
      s_bottom_anim_t = 1.0f;
      editor.panels[PANEL_BOTTOM].size = s_bottom_target_size;
    } else {
      editor.panels[PANEL_BOTTOM].size =
          s_bottom_start_size + (s_bottom_target_size - s_bottom_start_size) *
                                    ease_quart_in_out(s_bottom_anim_t);
    }
  }

  if (ed_color_picker.visible)
    colorpicker_update(&ed_color_picker, dt, ed_ui_mx,
                       (double)context.drawExtent.height - ed_ui_my);

  if (ed_image_viewer.visible)
    image_viewer_update(&ed_image_viewer, dt, ed_ui_mx, ed_ui_my);

  float sh = (float)context.drawExtent.height;
  code_lens_update(dt);
  text_editor_update(dt, ed_ui_mx, sh - ed_ui_my);

  if (ed_is_searching && ed_search_anim_t < 1.0f)
    ed_search_anim_t += 3.0f * dt;

  obs_scroll_step(&ed_fs_tree_state.scroll, dt);
  obs_scroll_step(&ed_hier_tree_state.scroll, dt);
  obs_scroll_step(&ed_bone_tree_state.scroll, dt);
  obs_scroll_step(&ed_inspector_scroll, dt);
  anim_editor_update(dt, ed_ui_mx, ed_ui_my);

  float msg_h = editor.font
                    ? (editor.font->ascent - editor.font->descent + 32.0f)
                    : 50.0f;

  if (s_message.active || s_message.y > -(msg_h + 5.0f)) {
    float w = message_width();

    s_message.hovered =
        (ed_ui_mx >= s_message.x && ed_ui_mx <= s_message.x + w &&
         ed_ui_my >= s_message.y && ed_ui_my <= s_message.y + msg_h);

    // Pause timer and lerp color on hover/drag
    if (s_message.hovered || s_message.is_dragging) {
      s_message.timer = 3.0f;
      s_message.hover_t += 10.0f * dt;
      if (s_message.hover_t > 1.0f)
        s_message.hover_t = 1.0f;
    } else {
      s_message.hover_t -= 10.0f * dt;
      if (s_message.hover_t < 0.0f)
        s_message.hover_t = 0.0f;

      if (s_message.active) {
        s_message.timer -= dt;
        if (s_message.timer <= 0.0f)
          s_message.active = false;
      }
    }

    float target_x = editor_panel_visible_extent(PANEL_LEFT) + 20.0f;
    float target_y = s_message.active ? 20.0f : -(msg_h + 20.0f);

    if (s_message.is_dragging) {
      float raw_x = (float)ed_ui_mx - s_message.drag_offset_x;
      float raw_y = (float)ed_ui_my - s_message.drag_offset_y;

      float dx = raw_x - target_x;
      float dy = raw_y - target_y;
      float dist = sqrtf(dx * dx + dy * dy);

      // Radial rubber-band physics: pure circular clamping
      // Multiplying the previous 250.0 radius by sqrt(2) gives exactly double
      // the area!
      float limit = 353.5f;
      float pull_dist = dist / (1.0f + dist / limit);

      if (dist > 0.0001f) {
        s_message.x = target_x + (dx / dist) * pull_dist;
        s_message.y = target_y + (dy / dist) * pull_dist;
      } else {
        s_message.x = target_x;
        s_message.y = target_y;
      }
      s_message.vel_x = 0.0f;
      s_message.vel_y = 0.0f;
    } else {
      // Hooke's Law spring physics!
      float tension = 800.0f;
      float damp = 24.0f;

      float ax = (target_x - s_message.x) * tension - s_message.vel_x * damp;
      float ay = (target_y - s_message.y) * tension - s_message.vel_y * damp;

      s_message.vel_x += ax * dt;
      s_message.vel_y += ay * dt;
      s_message.x += s_message.vel_x * dt;
      s_message.y += s_message.vel_y * dt;
    }
  }

  // Animate FileSystem Splitter
  if (editor.fs_anim_t < 1.0f) {
    editor.fs_anim_t += 4.0f * dt; // 250ms duration
    if (editor.fs_anim_t >= 1.0f) {
      editor.fs_anim_t = 1.0f;
      editor.inspector_fs_split = editor.fs_split_target;
    } else {
      float e = ease_quart_in_out(editor.fs_anim_t);
      editor.inspector_fs_split =
          editor.fs_split_start +
          (editor.fs_split_target - editor.fs_split_start) * e;
    }
  }

  panel_dock_step(dt);

  obs_repl_panel_update(dt, ed_ui_mx,
                        (double)context.drawExtent.height - ed_ui_my);
}

/* A floating window keeps the wheel from what it floats over. */
static void cover_window(const UIWindow *w) {
  obs_scroll_surface(ui_window_panel_x(w), ui_window_panel_y(w),
                     ui_window_panel_w(w), ui_window_panel_h(w), NULL);
}

void editor_render(void) {
  if (!editor.initialized)
    return;
  ObsWindow *render_window = obs_window_from_glfw(context.window);
  if (render_window && render_window->window) {
    int window_width = 0, window_height = 0;
    int framebuffer_width = 0, framebuffer_height = 0;
    glfwGetWindowSize(render_window->window, &window_width, &window_height);
    glfwGetFramebufferSize(render_window->window, &framebuffer_width,
                           &framebuffer_height);
    if (render_window->pointerPositionKnown && window_width > 0 &&
        window_height > 0) {
      ed_ui_mx =
          render_window->pointerX * (double)framebuffer_width / window_width;
      ed_ui_my =
          (double)context.drawExtent.height -
          render_window->pointerY * (double)framebuffer_height / window_height;
    } else if (render_window != context.primary) {
      /* A secondary frame has its own pointer. Never reuse another frame's
       * last coordinates to drive hover or click rendering here. */
      ed_ui_mx = -100000.0;
      ed_ui_my = -100000.0;
    }
    ed_ui_mdown = render_window->editorMouseLeftDown;
    ed_ui_mclicked = render_window->editorMouseLeftClicked;
  }

  typedef struct {
    int32_t node;
    bool selected_ancestor;
    bool visible_ancestor;
  } SelectionDrawNode;
  static SelectionDrawNode selection_stack[SCENE_TREE_MAX_NODES];
  int top = 0;
  int32_t root_child =
      scene->tree.count > 0 ? scene->tree.nodes[0].first_child : -1;
  while (root_child >= 0 && top < SCENE_TREE_MAX_NODES) {
    selection_stack[top++] = (SelectionDrawNode){root_child, false, true};
    root_child = scene->tree.nodes[root_child].next_sibling;
  }
  for (size_t i = 0; i < scene->meshes.count; ++i)
    scene->meshes.items[i].outlined =
        (int)i == editor.inspector.selected_mesh_index;
  Color selection_border = {1.0f, 0.38f, 0.04f, 1.0f};
  Color selection_fill = {1.0f, 0.38f, 0.04f, 0.16f};
  EditorScreenBounds selection_bounds = {0};
  bool selected_sdf_in_bounds = false;
  while (top > 0) {
    SelectionDrawNode entry = selection_stack[--top];
    if (entry.node < 0 || entry.node >= scene->tree.count)
      continue;
    SceneNode *node = &scene->tree.nodes[entry.node];
    bool selected = entry.selected_ancestor || node->selected;
    bool visible = entry.visible_ancestor && node->visible;
    if (selected && visible &&
        (node->mesh_index >= 0 || node->sdf_index >= 0)) {
      if (node->mesh_index >= 0 && node->mesh_index < (int)scene->meshes.count)
        scene->meshes.items[node->mesh_index].outlined = true;
      EditorScreenBounds item_bounds = editor_scene_node_screen_bounds(node);
      if (item_bounds.valid) {
        if (!selection_bounds.valid) {
          selection_bounds = item_bounds;
        } else {
          selection_bounds.min_x =
              fminf(selection_bounds.min_x, item_bounds.min_x);
          selection_bounds.min_y =
              fminf(selection_bounds.min_y, item_bounds.min_y);
          selection_bounds.max_x =
              fmaxf(selection_bounds.max_x, item_bounds.max_x);
          selection_bounds.max_y =
              fmaxf(selection_bounds.max_y, item_bounds.max_y);
        }
        selected_sdf_in_bounds |= node->sdf_index == g_selected_sdf_index;
      }
    }
    int32_t child = node->first_child;
    while (child >= 0 && top < SCENE_TREE_MAX_NODES) {
      selection_stack[top++] = (SelectionDrawNode){child, selected, visible};
      child = scene->tree.nodes[child].next_sibling;
    }
  }
  if (!selected_sdf_in_bounds && g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count) {
    for (int32_t i = 1; i < scene->tree.count; ++i) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->sdf_index != g_selected_sdf_index ||
          !editor_scene_node_visible(i))
        continue;
      EditorScreenBounds item_bounds = editor_scene_node_screen_bounds(node);
      if (item_bounds.valid) {
        if (!selection_bounds.valid) {
          selection_bounds = item_bounds;
        } else {
          selection_bounds.min_x =
              fminf(selection_bounds.min_x, item_bounds.min_x);
          selection_bounds.min_y =
              fminf(selection_bounds.min_y, item_bounds.min_y);
          selection_bounds.max_x =
              fmaxf(selection_bounds.max_x, item_bounds.max_x);
          selection_bounds.max_y =
              fmaxf(selection_bounds.max_y, item_bounds.max_y);
        }
      }
      break;
    }
  }
  const ObsSceneBuffer *active_scene_buffer = obs_scene_buffer_current();
  if (selection_bounds.valid &&
      obs_scene_buffer_selected_mesh_bounds_mode(active_scene_buffer)) {
    float width = (float)context.drawExtent.width;
    float height = (float)context.drawExtent.height;
    float min_x = clampf(selection_bounds.min_x, 0.0f, width);
    float min_y = clampf(selection_bounds.min_y, 0.0f, height);
    float max_x = clampf(selection_bounds.max_x, 0.0f, width);
    float max_y = clampf(selection_bounds.max_y, 0.0f, height);
    if (max_x > min_x && max_y > min_y)
      exQuad2D((vec2){min_x, min_y}, (vec2){max_x - min_x, max_y - min_y},
               (vec4){2, 2, 2, 2}, 2.0f, selection_border, selection_fill);
  }
  if (ed_selection_box_active) {
    float min_x = fminf(ed_selection_box_start[0], ed_selection_box_current[0]);
    float min_y = fminf(ed_selection_box_start[1], ed_selection_box_current[1]);
    float width = fabsf(ed_selection_box_current[0] - ed_selection_box_start[0]);
    float height = fabsf(ed_selection_box_current[1] - ed_selection_box_start[1]);
    if (width > 0.0f && height > 0.0f)
      exQuad2D((vec2){min_x, min_y}, (vec2){width, height}, (vec4){1, 1, 1, 1},
               1.0f, (Color){0.20f, 0.62f, 1.0f, 1.0f},
               (Color){0.20f, 0.62f, 1.0f, 0.18f});
  }

  obs_scroll_begin_window(context.window);
  ed_overlay_begin();
  /* The guide is drawn over the panels, so it has the first say on a press. */
  const bool guide_pressed = editor_guide_shown() && ed_ui_mclicked;
  if (guide_pressed)
    ed_ui_mclicked = false;
  /* The glass lies on top of all of it: nothing under it hears a press. */
  obs_glass_margins(editor_panel_visible_extent(PANEL_LEFT), editor_panel_visible_extent(PANEL_RIGHT), 56.0f);
  if (context.window)
    obs_glass_step(&(ObsGlassPointer){(float)ed_ui_mx, (float)ed_ui_my,
                                      glfwGetMouseButton(context.window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS, true}, ed_ui_dt);
  else
    obs_glass_step(NULL, ed_ui_dt);
  const bool on_glass = obs_glass_contains(ed_ui_mx, ed_ui_my), glass_pressed = on_glass && ed_ui_mclicked;
  if (glass_pressed)
    ed_ui_mclicked = false;
  code_lens_begin();
  if (!panel_dock_shows(PANEL_DOCK_PICTURE))
    editor_toolbar_render(editor.font);

  // Explicit Z-order: render BOTTOM panel last so it sits on top of the side
  // panels
  int render_order[] = {PANEL_TOP, PANEL_LEFT, PANEL_RIGHT, PANEL_BOTTOM};
  for (int i = 0; i < PANEL_COUNT; i++) {
    Panel *p = &editor.panels[render_order[i]];

    // Skip fully-closed, non-animating panels
    if (p->t < 0.0005f && p->target_t <= 0.0f)
      continue;

    float x, y, w, h;
    panel_get_rect(p, &x, &y, &w, &h);

    /* What scrolls inside is declared after, and so goes first. */
    obs_scroll_surface(x, y, w, h,
                       p->side == PANEL_BOTTOM ? wheel_bottom
                       : p->side == PANEL_TOP  ? wheel_minibuffer
                                               : NULL);
    panel_draw_bg(p, x, y, w, h);

    if (p->render_content)
      p->render_content(p, x, y, w, h);

    panel_draw_titlebar(p, x, y, w, h);
  }
  panel_dock_render();

  colorpicker_render(&ed_color_picker, editor.font);
  if (ed_color_picker.visible)
    cover_window(&ed_color_picker.window);
  image_viewer_render(&ed_image_viewer, editor.font);
  if (ed_image_viewer.visible)
    cover_window(&ed_image_viewer.window);
  text_editor_render(editor.font);
  obs_repl_panel_render(editor.font);
  float repl_x, repl_y, repl_w, repl_h;
  if (obs_repl_panel_rect(&repl_x, &repl_y, &repl_w, &repl_h))
    obs_scroll_surface(repl_x, repl_y, repl_w, repl_h, wheel_repl);

  if (adjust_state.active || ed_adjust_visible) {
    render_adjust_panel();
    float ax, ay, aw, ah;
    editor_adjust_panel_rect(&ax, &ay, &aw, &ah);
    if (adjust_state.active)
      obs_scroll_surface(ax, ay, aw, ah, NULL);
  }
  code_lens_render();
  ed_ui_mclicked |= guide_pressed;
  editor_guide_render();

  // Render the active notification popup
  float msg_h = editor.font
                    ? (editor.font->ascent - editor.font->descent + 32.0f)
                    : 50.0f;
  if (s_message.active || s_message.y > -(msg_h + 5.0f)) {
    float copied_w = s_message.copied_feedback_timer > 0.0f ? 26.0f : 0.0f;
    float w = message_width() + copied_w;
    float h = msg_h;
    float x = s_message.x;
    float y = s_message.y;
    static const ObsIcon icons[] = {
        [MSG_INFO] = OBS_ICON_INFO,
        [MSG_SUCCESS] = OBS_ICON_SUCCESS,
        [MSG_WARNING] = OBS_ICON_WARNING,
        [MSG_ERROR] = OBS_ICON_ERROR,
    };
    const Color tone = s_message.type == MSG_ERROR     ? CT.error
                       : s_message.type == MSG_WARNING ? CT.warning
                       : s_message.type == MSG_SUCCESS ? CT.success
                                                       : CT.blue;
    obs_scroll_surface(x, y, w, h, NULL);
    ed_shadow(x, y, w, h, 8.0f);
    ed_frame(x, y, w, h, 8.0f,
             lerp_color(ed_mix(CT.bg_alt, tone, 0.45f), tone, s_message.hover_t),
             CT.bg_alt);
    obs_icon_draw(icons[s_message.type], x + 14.0f,
                  y + (h - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE, tone);
    text(editor.font, s_message.text, x + 42.0f, ed_baseline(y, h), CT.text);
    if (s_message.hovered && copied_w == 0.0f)
      ed_tooltip("Press to copy", NULL, x + w * 0.5f, y + h + 34.0f);
    if (copied_w > 0.0f)
      obs_icon_draw(OBS_ICON_CHECK, x + w - 32.0f,
                    y + (h - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE, CT.success);
  }

  // Render active file drag
  if (ed_file_drag_active && ed_file_drag_item) {
    float dist = sqrtf(powf((float)ed_ui_mx - ed_file_drag_start_x, 2.0f) +
                       powf((float)ed_ui_my - ed_file_drag_start_y, 2.0f));
    if (dist > 5.0f && editor.font) {
      float tw = measure_text_width(editor.font, ed_file_drag_item->name, 1.0f);
      char told[96];
      const bool telling = model_drop_told(told, sizeof(told));
      if (telling)
        tw = fmaxf(tw, measure_text_width(editor.font, told, 1.0f));
      float pad = 8.0f;
      float lh = editor.font->ascent - editor.font->descent;

      float draw_x = (float)ed_ui_mx + 15.0f;
      float draw_y = (float)ed_ui_my - 15.0f - lh - pad * 2.0f;
      const float more = telling ? lh + 3.0f : 0.0f;
      ed_shadow(draw_x, draw_y - more, tw + 20.0f + pad * 2.0f, lh + pad * 2.0f + more, 6.0f);

      exQuad2D((vec2){draw_x, draw_y - more},
               (vec2){tw + 20.0f + pad * 2.0f, lh + pad * 2.0f + more},
               (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_alt, CT.bg_alt);

      obs_icon_draw(ed_file_drag_item->type == FILE_ITEM_DIR
                        ? OBS_ICON_FOLDER
                        : obs_icon_for_file(ed_file_drag_item->name),
                    draw_x + pad - 2.0f, draw_y + pad - 2.0f, OBS_ICON_SIZE,
                    CT.accent);

      text(editor.font, ed_file_drag_item->name, draw_x + pad + 20.0f,
           draw_y + pad + lh * 0.5f - 2.0f, CT.text);
      if (telling)
        text(editor.font, told, draw_x + pad + 20.0f,
             draw_y - more + pad + lh * 0.5f - 2.0f, CT.text_dim);
    }
  }

  if (editor.mesh_edit_mode)
    editor_mesh_edit_render_overlay();

  obs_editor_frames_render_window_layout();
  obs_glass_draw(editor.font);
  ed_overlay_end();
  obs_monad_ui_run_commands();
  ed_ui_mclicked = false; // Reset one-frame click flag
  if (render_window)
    render_window->editorMouseLeftClicked = false;
  ed_grab_just_finished = false; // Clear the click-blocker
}
