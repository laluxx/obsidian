/// repl_panel.c — Obsidian's own GPU-rendered embedding client
#include "repl_panel.h"
#include "buffer.h"
#include "context.h"
#include "editor.h"
#include "input.h"
#include "keychords.h"
#include "live_editor.h"
#include "renderer.h"
#include "repl_model.h"
#include "repl_service.h"
#include "theme.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

/// Input ownership and keymap layering
static KeyChordMap s_repl_keys;
static TextCallback s_previous_char;
static UIWindow s_window;
static bool s_active;
static bool s_initialized;
static bool s_detached;
static bool s_pointer_capture;
static size_t s_our_stack_depth;
static double s_last_input_time;
static bool s_diagnostic_active;
static ObsBuffer s_diagnostic_buffer;

bool obs_repl_panel_active(void) { return s_active; }
static float dock_height(void) {
  const float height = (float)context.drawExtent.height;
  return height < 320.0f ? height * 0.5f : 240.0f;
}
static float dock_bottom(void) { return 32.0f; }
static void touch_cursor(void) { s_last_input_time = glfwGetTime(); }
static void char_input(unsigned int cp) {
  if (s_active) {
    (void)obs_repl_model_insert(obs_monad_repl_model(), cp);
    touch_cursor();
  }
}
static void erase(void) {
  if (s_active) {
    (void)obs_repl_model_backspace(obs_monad_repl_model());
    touch_cursor();
  }
}
static void delete_char(void) {
  if (s_active) {
    (void)obs_repl_model_delete(obs_monad_repl_model());
    touch_cursor();
  }
}
static void move_left(void) {
  if (s_active) {
    (void)obs_repl_model_move_left(obs_monad_repl_model());
    touch_cursor();
  }
}
static void move_right(void) {
  if (s_active) {
    (void)obs_repl_model_move_right(obs_monad_repl_model());
    touch_cursor();
  }
}
static void move_start(void) {
  if (s_active) {
    obs_repl_model_move_start(obs_monad_repl_model());
    touch_cursor();
  }
}
static void move_end(void) {
  if (s_active) {
    obs_repl_model_move_end(obs_monad_repl_model());
    touch_cursor();
  }
}
static void submit(void) {
  if (s_active) {
    (void)obs_repl_model_submit(obs_monad_repl_model());
    touch_cursor();
  }
}
static void newline(void) {
  if (s_active) {
    (void)obs_repl_model_insert(obs_monad_repl_model(), '\n');
    touch_cursor();
  }
}
static void history_prev(void) {
  if (s_active) {
    (void)obs_repl_model_history(obs_monad_repl_model(), true);
    touch_cursor();
  }
}
static void history_next(void) {
  if (s_active) {
    (void)obs_repl_model_history(obs_monad_repl_model(), false);
    touch_cursor();
  }
}
static void close_repl(void) {
  if (!s_active)
    return;
  /* A different modal owner may have been pushed on top. Never pop it. */
  if (keymap_stack_count != s_our_stack_depth + 1 ||
      keymap_stack[keymap_stack_count - 1] != &s_repl_keys)
    return;
  keymap_stack_pop();
  if (currentTextCallback == char_input)
    registerTextCallback(s_previous_char);
  s_previous_char = NULL;
  s_active = false;
  s_pointer_capture = false;
  s_diagnostic_active = false;
  if (s_window.visible && !s_window.closing)
    ui_window_close(&s_window);
}
static bool activate_repl(void) {
  if (s_active)
    return true;
  /* A modal editor/input owner takes precedence. Never steal its callbacks. */
  if (!s_initialized || !editor.initialized || editor_text_input_is_active() ||
      currentTextCallback || keymap_stack_count >= MAX_KEYMAP_STACK)
    return false;
  s_our_stack_depth = keymap_stack_count;
  s_previous_char = currentTextCallback;
  keymap_stack_push(&s_repl_keys);
  if (keymap_stack_count != s_our_stack_depth + 1)
    return false;
  registerTextCallback(char_input);
  s_active = true;
  touch_cursor();
  const float screen_w = (float)context.drawExtent.width;
  const float screen_h = (float)context.drawExtent.height;
  float content_w = screen_w - 80.0f;
  if (content_w > 900.0f)
    content_w = 900.0f;
  if (content_w < 280.0f)
    content_w = 280.0f;
  float content_h = screen_h - 140.0f;
  if (content_h > 320.0f)
    content_h = 320.0f;
  if (content_h < 110.0f)
    content_h = 110.0f;
  if (s_detached)
    ui_window_open(&s_window, screen_w * 0.5f, screen_h * 0.5f, content_w,
                   content_h, 16.0f, 16.0f, screen_w - 16.0f, screen_h - 16.0f);
  return true;
}

void obs_repl_panel_toggle(void) {
  if (s_active) {
    close_repl();
    return;
  }
  (void)activate_repl();
}

bool obs_repl_panel_show_diagnostic(const char *path, const char *reason) {
  if (!path || !reason || !activate_repl())
    return false;
  if (!s_diagnostic_buffer.max_bytes)
    obs_buffer_init(&s_diagnostic_buffer, OBS_BUFFER_CAPACITY, false);
  s_diagnostic_buffer.read_only = false;
  char report[OBS_BUFFER_CAPACITY];
  snprintf(report, sizeof(report), "%s\n%s", path, reason);
  if (!obs_buffer_set(&s_diagnostic_buffer, report))
    return false;
  s_diagnostic_buffer.read_only = true;
  s_diagnostic_active = true;
  touch_cursor();
  return true;
}
void obs_repl_panel_init(void) {
  if (s_initialized)
    return;
  keymap_init(&s_repl_keys);
  ui_window_init(&s_window, "Monad REPL");
  if (!obs_monad_live_editor_register_map("repl", &s_repl_keys))
    fprintf(stderr, "Could not register live REPL keymap\n");
#define REGISTER_REPL_ACTION(name, fn)                                         \
  if (!obs_monad_live_editor_register_action(name, fn))                        \
  fprintf(stderr, "Could not register live editor action: %s\n", name)
  REGISTER_REPL_ACTION("repl-submit", submit);
  REGISTER_REPL_ACTION("repl-newline", newline);
  REGISTER_REPL_ACTION("repl-backspace", erase);
  REGISTER_REPL_ACTION("repl-delete", delete_char);
  REGISTER_REPL_ACTION("repl-left", move_left);
  REGISTER_REPL_ACTION("repl-right", move_right);
  REGISTER_REPL_ACTION("repl-start", move_start);
  REGISTER_REPL_ACTION("repl-end", move_end);
  REGISTER_REPL_ACTION("repl-history-previous", history_prev);
  REGISTER_REPL_ACTION("repl-history-next", history_next);
  REGISTER_REPL_ACTION("repl-close", close_repl);
#undef REGISTER_REPL_ACTION
  s_initialized = true;
  (void)obs_monad_repl_model();
}
void obs_repl_panel_cleanup(void) {
  if (!s_initialized)
    return;
  close_repl();
  /* Caller must close the modal input stack before destroying its map. */
  for (size_t i = 0; i < keymap_stack_count; ++i)
    if (keymap_stack[i] == &s_repl_keys)
      return; /* no dangling map */
  keymap_free(&s_repl_keys);
  s_initialized = false;
}

void obs_repl_panel_update(float dt, double mx, double my) {
  if (s_active && s_detached && s_window.visible)
    ui_window_update(&s_window, dt, mx, my);
}

bool obs_repl_panel_mouse_move(double mx, double my) {
  if (!s_active)
    return false;
  if (!s_detached)
    return my >= (double)context.drawExtent.height - dock_bottom() -
                     dock_height() &&
           my <= (double)context.drawExtent.height - dock_bottom();
  if (!s_window.visible)
    return false;
  if (ui_window_mouse_move(&s_window, mx, my))
    return true;
  return ui_window_wants_mouse(&s_window, mx, my);
}

bool obs_repl_panel_mouse_button(int button, int action, double mx, double my) {
  if (!s_active)
    return false;
  if (!s_detached) {
    const double top =
        (double)context.drawExtent.height - dock_bottom() - dock_height();
    const double bottom = (double)context.drawExtent.height - dock_bottom();
    const bool inside = my >= top && my <= bottom;
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && inside)
      s_pointer_capture = true;
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE)
      s_pointer_capture = false;
    return inside || s_pointer_capture;
  }
  if (!s_window.visible)
    return s_pointer_capture;
  const bool consumed =
      ui_window_mouse_button(&s_window, button, action, mx, my);
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && consumed)
    s_pointer_capture = true;
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE)
    s_pointer_capture = false;
  if (s_window.closing)
    close_repl();
  return consumed || s_pointer_capture ||
         ui_window_wants_mouse(&s_window, mx, my);
}

bool obs_repl_panel_wants_mouse(double mx, double my) {
  if (!s_active)
    return false;
  if (s_pointer_capture)
    return true;
  if (!s_detached)
    return my >= (double)context.drawExtent.height - dock_bottom() -
                     dock_height() &&
           my <= (double)context.drawExtent.height - dock_bottom();
  if (s_window.drag != UI_DRAG_NONE)
    return true;
  return s_window.visible && ui_window_wants_mouse(&s_window, mx, my);
}

void obs_repl_panel_toggle_detached(void) {
  if (!s_active)
    return;
  s_detached = !s_detached;
  s_pointer_capture = false;
  if (s_detached) {
    const float screen_w = (float)context.drawExtent.width;
    const float screen_h = (float)context.drawExtent.height;
    float width = screen_w - 80.0f;
    if (width > 900.0f)
      width = 900.0f;
    if (width < 280.0f)
      width = 280.0f;
    ui_window_open(&s_window, screen_w * 0.5f, screen_h * 0.5f, width, 260.0f,
                   16.0f, 16.0f, screen_w - 16.0f, screen_h - 16.0f);
  } else if (s_window.visible && !s_window.closing) {
    ui_window_close(&s_window);
  }
}

/// GPU text submission: uses the existing Vulkan 2D batch and glyph atlas
static void fit_line(char *out, size_t cap, const char *text_value,
                     size_t columns) {
  size_t i = 0, used = 0, input_bytes = strlen(text_value);
  /* Preserve UTF-8 scalar boundaries, and render newlines as spaces. */
  while (i < input_bytes && used < columns && i + 4 < cap) {
    unsigned char c = (unsigned char)text_value[i];
    size_t n = c < 0x80             ? 1
               : (c & 0xe0) == 0xc0 ? 2
               : (c & 0xf0) == 0xe0 ? 3
               : (c & 0xf8) == 0xf0 ? 4
                                    : 1;
    if (i + n >= cap || i + n > input_bytes)
      break;
    if (c == '\n' || c == '\r') {
      out[i++] = ' ';
      ++used;
      continue;
    }
    memcpy(out + i, text_value + i, n);
    i += n;
    ++used;
  }
  out[i] = '\0';
}
static size_t s_back; /* lines scrolled up from the newest */
static size_t s_seen_lines;

void obs_repl_panel_scroll(double steps) {
  static double carried; /* a touchpad sends fractions of a line */
  carried += steps * 3.0;
  const int lines = (int)carried;
  carried -= lines;
  if (lines < 0 && (size_t)-lines > s_back)
    s_back = 0;
  else
    s_back += (size_t)lines; /* drawing stops it at the oldest */
}

bool obs_repl_panel_rect(float *x, float *y, float *width, float *height) {
  if (!s_active || (s_detached && !s_window.visible))
    return false;
  *x = s_detached ? ui_window_panel_x(&s_window) : 0.0f;
  *y = s_detached ? ui_window_panel_y(&s_window) : dock_bottom();
  *width = s_detached ? ui_window_panel_w(&s_window)
                      : (float)context.drawExtent.width;
  *height = s_detached ? ui_window_panel_h(&s_window) : dock_height();
  return true;
}

void obs_repl_panel_render(Font *font) {
  if (!s_active || !font)
    return;
  if (s_detached) {
    if (!s_window.visible || !ui_window_begin_render(&s_window))
      return;
  }
  const float x = s_detached ? ui_window_content_x(&s_window) : 18.0f;
  const float y = s_detached ? ui_window_content_y(&s_window) : dock_bottom();
  const float width =
      s_detached ? s_window.content_w : (float)context.drawExtent.width - 36.0f;
  const float height = s_detached ? s_window.content_h : dock_height();
  UIWindow draw_window = s_window;
  if (!s_detached) {
    draw_window._scale = 1.0f;
    draw_window._cx = 0.0f;
    draw_window._cy = 0.0f;
    draw_window._alpha = 1.0f;
  }
  const float row_height = 22.0f;
  float cw = character_width(font, 'M');
  if (cw < 6.0f)
    cw = 10.0f;
  size_t columns = width > 16.0f ? (size_t)((width - 16.0f) / cw) : 0;
  if (columns > 245)
    columns = 245;
  char help[OBS_REPL_LINE_CAP];
  fit_line(
      help, sizeof(help),
      s_diagnostic_active
          ? "Asset failure details  |  C-g close  |  C-c r toggle"
          : "RET evaluate  |  C-j newline  |  C-p/C-n history  |  C-g close",
      columns);
  if (s_detached) {
    ui_window_render_chrome(&s_window, font);
    ui_draw_text(&draw_window, font, help, x, y + height - 18.0f, CT.accent);
  } else {
    exQuad2D((vec2){0.0f, dock_bottom()},
             (vec2){(float)context.drawExtent.width, height},
             (vec4){0, 0, 0, 0}, 1.0f,
             s_diagnostic_active ? CT.modeline_border : CT.border,
             s_diagnostic_active ? CT.mode_line_active_bg : CT.bg_alt);
    ui_draw_text(&draw_window, font,
                 s_diagnostic_active ? "Asset Preview Debug Buffer"
                                     : "Monad REPL  (C-c R detach)",
                 x, y + height - 20.0f, CT.accent);
    const float help_width = measure_text_width(font, help, 1.0f);
    const float help_x = x + width - help_width;
    ui_draw_text(&draw_window, font, help, help_x, y + height - 20.0f,
                 CT.accent);
  }
  if (s_diagnostic_active) {
    const char *separator = strchr(s_diagnostic_buffer.text, '\n');
    char path_source[OBS_BUFFER_CAPACITY];
    char path_line[OBS_REPL_LINE_CAP];
    char reason_line[OBS_REPL_LINE_CAP];
    const size_t path_bytes =
        separator ? (size_t)(separator - s_diagnostic_buffer.text)
                  : s_diagnostic_buffer.bytes;
    memcpy(path_source, s_diagnostic_buffer.text, path_bytes);
    path_source[path_bytes] = '\0';
    fit_line(path_line, sizeof(path_line), path_source, columns);
    fit_line(reason_line, sizeof(reason_line), separator ? separator + 1 : "",
             columns);
    ui_draw_text(&draw_window, font, "Asynchronous asset preview failed", x,
                 y + height - 48.0f, CT.error);
    ui_draw_text(&draw_window, font, path_line, x, y + height - 72.0f, CT.text);
    ui_draw_text(&draw_window, font, reason_line, x, y + height - 96.0f,
                 CT.warning);
  }
  ObsReplModel *model = obs_monad_repl_model();
  size_t visible = height > 62.0f ? (size_t)((height - 62.0f) / row_height) : 0;
  if (s_diagnostic_active && visible > 3)
    visible = 3;
  if (visible > model->count)
    visible = model->count;
  if (model->count != s_seen_lines) { /* something new is worth seeing */
    s_seen_lines = model->count;
    s_back = 0;
  }
  if (s_back > model->count - visible)
    s_back = model->count - visible;
  char truncated[OBS_REPL_LINE_CAP];
  if (!s_diagnostic_active)
    for (size_t index = 0; index < visible; ++index) {
      const ObsReplLine *line =
          obs_repl_model_recent(model, s_back + visible - index - 1);
      if (!line)
        continue;
      fit_line(truncated, sizeof(truncated), line->text, columns);
      Color fg = line->tone == OBS_REPL_ERROR     ? CT.error
                 : line->tone == OBS_REPL_SUCCESS ? CT.success
                 : line->tone == OBS_REPL_COMMAND ? CT.prompt
                                                  : CT.text_dim;
      ui_draw_text(&draw_window, font, truncated, x,
                   y + height - 42.0f - (float)index * row_height, fg);
    }
  char prompt[OBS_REPL_LINE_CAP];
  char input_before_cursor[OBS_REPL_LINE_CAP];
  const char *status =
      model->has_pending || model->executing ? "[compiling] " : "> ";
  size_t prefix = strlen(status);
  memcpy(prompt, status, prefix);
  fit_line(prompt + prefix, sizeof(prompt) - prefix, model->input.text,
           columns > prefix ? columns - prefix : 0);
  const size_t cursor_point = model->input.point < model->input.bytes
                                  ? model->input.point
                                  : model->input.bytes;
  memcpy(input_before_cursor, model->input.text, cursor_point);
  input_before_cursor[cursor_point] = '\0';
  char cursor_prefix[OBS_REPL_LINE_CAP];
  memcpy(cursor_prefix, status, prefix);
  fit_line(cursor_prefix + prefix, sizeof(cursor_prefix) - prefix,
           input_before_cursor, columns > prefix ? columns - prefix : 0);
  ui_draw_line(&draw_window, x, y + 34.0f, x + width, y + 34.0f,
               s_diagnostic_active ? CT.modeline_border : CT.border);
  ui_draw_text(&draw_window, font, prompt, x, y + 12.0f, CT.text);
  const double elapsed = glfwGetTime();
  const double since_input = elapsed - s_last_input_time;
  const bool cursor_visible = since_input < 0.5 || fmod(since_input, 1.0) < 0.5;
  const float cursor_x = x + measure_text_width(font, cursor_prefix, 1.0f);
  if (cursor_visible)
    exQuad2D((vec2){cursor_x, y + 9.0f},
             (vec2){cw, (float)font->ascent + font->descent},
             (vec4){1, 1, 1, 1}, 0.0f, CT.accent, CT.accent);
  if (s_detached)
    ui_window_end_render(&s_window);
}
