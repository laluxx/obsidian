#include "editor_internal.h"
#include "widgets.h"
#include "text_editor.h"
#include "context.h"
#include "editor.h"
#include "font.h"
#include "keychords.h"
#include "live_editor.h"
#include "renderer.h"
#include "theme.h"
#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// Globals

TextEditorState g_text_editor = {0};

/* Kill ring — single entry for now (yank / C-y) */
static char *s_kill_ring = NULL;
static size_t s_kill_ring_len = 0;
static TextEditorState *s_te = &g_text_editor; /* the one with the keyboard */
static bool s_te_keys;                         /* whether any has it */

/* Undo stack — lightweight linear history */
#define UNDO_MAX 512

extern KeyChordMap keymap; /* main keymap from keychords.c */
extern void set_active_text_input(void (*cb)(uint32_t));

static KeyChordMap s_te_keymap;

/// Forward declarations

static float te_compute_target_height(const TextEditorState *te);
static bool te_push_undo(bool deleted, size_t char_pos, const char *text,
                         size_t len);
static bool te_push_undo_owned(bool deleted, size_t char_pos, char *text,
                               size_t len);
static void te_redo_clear(void);
static bool te_kill_ring_put_range(size_t char_pos, size_t char_count);
static bool te_is_word_char(uint32_t cp);

static void te_scroll_to_cursor(void);
static void text_run(void);
static void text_quit(void);
static void text_definition(void);
static void text_definition_back(void);

/// Buffer helpers

static void buf_init(TextBuffer *b) {
  memset(b, 0, sizeof *b);
  b->rope = rope_new();
  b->pt = 0;
  b->mark = 0;
  b->mark_active = false;
  b->modified = false;
  b->read_only = false;
}

static void buf_free(TextBuffer *b) {
  if (b->rope) {
    rope_free(b->rope);
    b->rope = NULL;
  }
}

static size_t buf_len(const TextBuffer *b) { return rope_char_length(b->rope); }

/* Clamp point to valid range */
static void buf_clamp_pt(TextBuffer *b) {
  size_t len = buf_len(b);
  if (b->pt > len)
    b->pt = len;
}

/* Insert a UTF-8 string at point, advance point */
static void buf_insert(TextBuffer *b, const char *str, size_t byte_len) {
  if (!str || !byte_len || b->read_only)
    return;
  size_t char_count = 0;
  {
    size_t i = 0;
    while (i < byte_len) {
      size_t cl = utf8_char_len((uint8_t)str[i]);
      if (cl > byte_len - i)
        cl = byte_len - i;
      i += cl;
      char_count++;
    }
  }
  if (!te_push_undo(false, b->pt, str, byte_len))
    return;
  b->rope = rope_insert_chars(b->rope, b->pt, str, byte_len);
  b->pt += char_count;
  b->modified = true;
}

/* Delete `char_count` chars starting at `char_pos` */
static void buf_delete(TextBuffer *b, size_t char_pos, size_t char_count) {
  if (!char_count || b->read_only)
    return;
  size_t len = buf_len(b);
  if (char_pos >= len)
    return;
  if (char_pos + char_count > len)
    char_count = len - char_pos;

  /* Snapshot the exact UTF-8 byte range; deletion length is in characters. */
  size_t byte_start = rope_char_to_byte(b->rope, char_pos);
  size_t byte_end = rope_char_to_byte(b->rope, char_pos + char_count);
  size_t byte_count = byte_end - byte_start;
  char *deleted_text = malloc(byte_count + 1);
  if (!deleted_text)
    return;
  size_t copied = rope_copy_bytes(b->rope, byte_start, byte_count, deleted_text,
                                  byte_count);
  if (copied != byte_count) {
    free(deleted_text);
    return;
  }
  deleted_text[byte_count] = '\0';
  if (!te_push_undo_owned(true, char_pos, deleted_text, byte_count)) {
    free(deleted_text);
    return;
  }

  b->rope = rope_delete_chars(b->rope, char_pos, char_count);
  if (b->pt > char_pos) {
    if (b->pt >= char_pos + char_count)
      b->pt -= char_count;
    else
      b->pt = char_pos;
  }
  b->modified = true;
}

/* Column (0-based chars since last newline) of a given char_pos */
static size_t buf_column_at(const TextBuffer *b, size_t char_pos) {
  if (char_pos == 0)
    return 0;
  size_t col = 0, i = char_pos;
  while (i > 0) {
    uint32_t cp = rope_char_at(b->rope, i - 1);
    if (cp == '\n')
      break;
    col++;
    i--;
  }
  return col;
}

/* Return char_pos of the start of the line containing char_pos */
static size_t buf_line_start(const TextBuffer *b, size_t char_pos) {
  while (char_pos > 0 && rope_char_at(b->rope, char_pos - 1) != '\n')
    char_pos--;
  return char_pos;
}

/* Return char_pos of the end of the line (before newline or at EOF) */
static size_t buf_line_end(const TextBuffer *b, size_t char_pos) {
  size_t len = buf_len(b);
  while (char_pos < len && rope_char_at(b->rope, char_pos) != '\n')
    char_pos++;
  return char_pos;
}

/// Undo

static bool te_push_undo(bool deleted, size_t char_pos, const char *text,
                         size_t len) {
  if (len == SIZE_MAX)
    return false;
  char *snapshot = malloc(len + 1);
  if (!snapshot)
    return false;
  memcpy(snapshot, text, len);
  snapshot[len] = '\0';
  if (!te_push_undo_owned(deleted, char_pos, snapshot, len)) {
    free(snapshot);
    return false;
  }
  return true;
}

static bool te_push_undo_owned(bool deleted, size_t char_pos, char *text,
                               size_t len) {
  if (!text)
    return false;
  if (!s_te->undo) {
    s_te->undo = calloc(2 * UNDO_MAX, sizeof(TextChange));
    if (!s_te->undo)
      return false;
    s_te->redo = s_te->undo + UNDO_MAX;
  }
  ++s_te->changes;
  s_te->bad_line = s_te->glow = s_te->glow_end = 0;
  if (s_te->redo_top) {
    if (s_te->undo_saved > s_te->undo_top)
      s_te->undo_saved = -1;
    te_redo_clear();
  }
  if (s_te->undo_top >= UNDO_MAX) {
    /* Evict oldest record */
    free(s_te->undo[0].text);
    memmove(&s_te->undo[0], &s_te->undo[1],
            (UNDO_MAX - 1) * sizeof(TextChange));
    s_te->undo_top = UNDO_MAX - 1;
    if (s_te->undo_saved > 0)
      s_te->undo_saved--;
    else
      s_te->undo_saved = -1;
  }
  TextChange *rec = &s_te->undo[s_te->undo_top++];
  rec->deleted = deleted;
  rec->char_pos = char_pos;
  rec->text = text;
  rec->text_len = len;
  return true;
}

static size_t te_undo_record_char_count(const TextChange *rec) {
  size_t count = 0;
  const char *p = rec->text;
  const char *end = p + rec->text_len;
  while (p < end) {
    size_t char_bytes = utf8_char_len((uint8_t)*p);
    if (char_bytes > (size_t)(end - p))
      char_bytes = (size_t)(end - p);
    p += char_bytes;
    ++count;
  }
  return count;
}

static void te_apply_undo_record(TextBuffer *b, const TextChange *rec) {
  size_t char_count = te_undo_record_char_count(rec);
  if (!rec->deleted) {
    b->rope = rope_delete_chars(b->rope, rec->char_pos, char_count);
    b->pt = rec->char_pos;
  } else {
    b->rope =
        rope_insert_chars(b->rope, rec->char_pos, rec->text, rec->text_len);
    b->pt = rec->char_pos;
  }
}

static void te_apply_redo_record(TextBuffer *b, const TextChange *rec) {
  size_t char_count = te_undo_record_char_count(rec);
  if (!rec->deleted) {
    b->rope =
        rope_insert_chars(b->rope, rec->char_pos, rec->text, rec->text_len);
    b->pt = rec->char_pos + char_count;
  } else {
    b->rope = rope_delete_chars(b->rope, rec->char_pos, char_count);
    b->pt = rec->char_pos;
  }
}

void te_undo(void) {
  if (s_te->undo_top == 0)
    return;
  TextBuffer *b = &s_te->buf;
  if (b->read_only)
    return;

  TextChange rec = s_te->undo[--s_te->undo_top];
  te_apply_undo_record(b, &rec);
  ++s_te->changes;
  s_te->redo[s_te->redo_top++] = rec;
  b->modified = (s_te->undo_top != s_te->undo_saved);
  buf_clamp_pt(b);
  te_scroll_to_cursor();
}

void te_redo(void) {
  if (!s_te->redo_top)
    return;
  TextBuffer *b = &s_te->buf;
  if (b->read_only)
    return;

  TextChange rec = s_te->redo[--s_te->redo_top];
  te_apply_redo_record(b, &rec);
  ++s_te->changes;
  s_te->undo[s_te->undo_top++] = rec;
  b->modified = (s_te->undo_top != s_te->undo_saved);
  buf_clamp_pt(b);
  te_scroll_to_cursor();
}

static void te_redo_clear(void) {
  for (int i = 0; i < s_te->redo_top; ++i)
    free(s_te->redo[i].text);
  s_te->redo_top = 0;
}

/// Kill ring

static bool te_kill_ring_put_range(size_t char_pos, size_t char_count) {
  rope_t *rope = s_te->buf.rope;
  size_t char_len = rope_char_length(rope);
  if (!char_count || char_pos > char_len || char_count > char_len - char_pos)
    return false;
  size_t byte_start = rope_char_to_byte(rope, char_pos);
  size_t byte_end = rope_char_to_byte(rope, char_pos + char_count);
  size_t byte_count = byte_end - byte_start;
  if (byte_count == SIZE_MAX)
    return false;
  char *text = malloc(byte_count + 1);
  if (!text)
    return false;
  if (rope_copy_bytes(rope, byte_start, byte_count, text, byte_count) !=
      byte_count) {
    free(text);
    return false;
  }
  text[byte_count] = '\0';
  free(s_kill_ring);
  s_kill_ring = text;
  s_kill_ring_len = byte_count;
  return true;
}

/// Geometry

/*
 * te_compute_target_height — height in pixels needed to display every line
 * of the current buffer, plus padding and title bar.
 * Clamped to TEXT_EDITOR_MAX_HEIGHT_FRAC of the viewport so the panel
 * never grows taller than 60% of the screen.
 */
static float te_compute_target_height(const TextEditorState *te) {
  Font *font = editor.font;
  if (!font)
    return 200.0f;

  float lh = (float)(font->ascent + font->descent);
  size_t lines = rope_line_count(te->buf.rope);
  float content = (float)lines * lh + TEXT_EDITOR_PAD_Y * 2.0f;
  float total = content + TEXT_EDITOR_TITLE_H;

  float sh = (float)context.drawExtent.height;
  float max_h = sh * TEXT_EDITOR_MAX_HEIGHT_FRAC;

  return fminf(total, max_h);
}

/// Scroll

static void te_scroll_to_cursor(void) {
  TextEditorState *te = s_te;
  Font *font = editor.font;
  if (!font)
    return;

  float lh = (float)(font->ascent + font->descent);
  size_t line = rope_char_to_line(te->buf.rope, te->buf.pt);

  /* Vertical scrolling boundaries */
  float cursor_top_y = (float)line * lh;
  float cursor_bottom_y = cursor_top_y + lh;

  float visible_h = te->text_h;
  if (visible_h < lh)
    visible_h = lh;

  float window_bottom_buffer = te->scroll_target;
  float window_top_buffer = te->scroll_target + visible_h;

  /* Already visible? Do not disrupt the view */
  if (cursor_top_y >= window_bottom_buffer &&
      cursor_bottom_y <= window_top_buffer)
    return;

  /* Emacs style: center cursor when moving out of bounds */
  float half_window_lines = (visible_h / lh) / 2.0f;
  float new_target = cursor_top_y - (half_window_lines * lh);

  /* Snap to line boundary for clean alignment */
  new_target = floorf(new_target / lh) * lh;

  if (new_target < 0.0f)
    new_target = 0.0f;

  te->scroll_start = te->scroll_y;
  te->scroll_target = new_target;
  te->scroll_t = 0.0f;
}

/// Lifecycle

void text_editor_init(void) {
  TextEditorState *te = s_te;
  memset(te, 0, sizeof *te);
  s_te = te;
  buf_init(&te->buf);

  te->visible = false;
  te->t = 0.0f;
  te->target_t = 0.0f;
  te->scroll_y = 0.0f;
  te->scroll_t = 1.0f;

  te->keymap = &s_te_keymap;
  keymap_init(&s_te_keymap);
  if (!obs_monad_live_editor_register_map("text", &s_te_keymap))
    fprintf(stderr, "Could not register live text-editor keymap\n");
#define REGISTER_TEXT_ACTION(name, fn)                                         \
  if (!obs_monad_live_editor_register_action(name, fn))                        \
  fprintf(stderr, "Could not register live editor action: %s\n", name)
  REGISTER_TEXT_ACTION("text-next-line", next_line);
  REGISTER_TEXT_ACTION("text-previous-line", previous_line);
  REGISTER_TEXT_ACTION("text-forward-char", forward_char);
  REGISTER_TEXT_ACTION("text-backward-char", backward_char);
  REGISTER_TEXT_ACTION("text-forward-word", forward_word);
  REGISTER_TEXT_ACTION("text-backward-word", backward_word);
  REGISTER_TEXT_ACTION("text-beginning-of-line", beginning_of_line);
  REGISTER_TEXT_ACTION("text-end-of-line", end_of_line);
  REGISTER_TEXT_ACTION("text-beginning-of-buffer", beginning_of_buffer);
  REGISTER_TEXT_ACTION("text-end-of-buffer", end_of_buffer);
  REGISTER_TEXT_ACTION("text-delete-char", delete_char);
  REGISTER_TEXT_ACTION("text-backward-delete-char", backward_delete_char);
  REGISTER_TEXT_ACTION("text-kill-line", kill_line);
  REGISTER_TEXT_ACTION("text-kill-word", kill_word);
  REGISTER_TEXT_ACTION("text-set-mark", set_mark);
  REGISTER_TEXT_ACTION("text-kill-region", kill_region);
  REGISTER_TEXT_ACTION("text-kill-region-save", kill_region_save);
  REGISTER_TEXT_ACTION("text-yank", yank);
  REGISTER_TEXT_ACTION("text-undo", te_undo);
  REGISTER_TEXT_ACTION("text-redo", te_redo);
  REGISTER_TEXT_ACTION("text-newline", text_newline);
  REGISTER_TEXT_ACTION("text-indent", text_indent);
  REGISTER_TEXT_ACTION("text-run", text_run);
  REGISTER_TEXT_ACTION("text-quit", text_quit);
  REGISTER_TEXT_ACTION("text-definition", text_definition);
  REGISTER_TEXT_ACTION("text-definition-back", text_definition_back);
  REGISTER_TEXT_ACTION("text-recenter", recenter);
  REGISTER_TEXT_ACTION("text-scroll-up", scroll_up_command);
  REGISTER_TEXT_ACTION("text-scroll-down", scroll_down_command);
  REGISTER_TEXT_ACTION("text-kill-buffer", kill_buffer);
  REGISTER_TEXT_ACTION("text-save-buffer", save_buffer);
#undef REGISTER_TEXT_ACTION
}

void text_editor_cleanup(void) {
  text_area_free(&g_text_editor);
  free(s_kill_ring);
  s_kill_ring = NULL;
}

/// Areas

float text_area_line_height(void) {
  return editor.font ? (float)(editor.font->ascent + editor.font->descent)
                     : 24.0f;
}

static void forget(TextEditorState *te) {
  for (int i = 0; i < te->undo_top; ++i)
    free(te->undo[i].text);
  for (int i = 0; i < te->redo_top; ++i)
    free(te->redo[i].text);
  te->undo_top = te->redo_top = te->undo_saved = 0;
}

void text_area_set(TextEditorState *te, const char *string, size_t length) {
  const TextBuffer old = te->buf;
  buf_free(&te->buf);
  buf_init(&te->buf);
  memcpy(te->buf.filepath, old.filepath, sizeof(old.filepath));
  memcpy(te->buf.filename, old.filename, sizeof(old.filename));
  te->buf.rope = rope_new_from_str(string, length);
  te->scroll_x = te->scroll_y = te->scroll_target = 0.0f;
  te->scroll_t = 1.0f;
  te->selecting = false;
  te->bad_line = te->glow = te->glow_end = 0;
  forget(te);
  ++te->changes;
}

char *text_area_copy(const TextEditorState *te, size_t *length) {
  size_t unused;
  return te->buf.rope ? rope_to_string(te->buf.rope, length ? length : &unused)
                      : NULL;
}

void text_area_free(TextEditorState *te) {
  text_area_blur(te);
  buf_free(&te->buf);
  forget(te);
  free(te->undo);
  te->undo = te->redo = NULL;
}

static void swap_keys(void) {
  const KeyChordMap other = keymap;
  keymap = s_te_keymap;
  s_te_keymap = other;
  s_te_keys = !s_te_keys;
  set_active_text_input(s_te_keys ? self_insert_char : NULL);
}

bool text_area_focused(const TextEditorState *te) {
  return s_te_keys && s_te == te;
}

void text_area_focus(TextEditorState *te) {
  s_te = te;
  te->last_key_time = glfwGetTime();
  if (!s_te_keys)
    swap_keys();
}

void text_area_blur(TextEditorState *te) {
  if (s_te != te)
    return;
  /* The file below, if there is one, gets its keyboard back. */
  s_te = &g_text_editor;
  if (s_te_keys && (te == &g_text_editor || !g_text_editor.visible))
    swap_keys();
}

void text_area_go(TextEditorState *te, size_t point) {
  TextEditorState *other = s_te;
  s_te = te;
  te->buf.pt = point;
  buf_clamp_pt(&te->buf);
  te->buf.mark_active = false;
  te_scroll_to_cursor();
  s_te = other;
}

/* Everything that is not a bracket, a quote or a space. */
static bool in_symbol(uint32_t c) {
  return c > ' ' && !strchr("()[]\"';`,", c < 128 ? (int)c : 'a');
}

void text_area_symbol(const TextEditorState *te, char *out, size_t capacity) {
  const TextBuffer *b = &te->buf;
  const size_t length = buf_len(b);
  size_t from = b->pt, n = 0;
  while (from > 0 && in_symbol(rope_char_at(b->rope, from - 1)))
    --from;
  for (uint32_t c; from < length && n + 1 < capacity &&
                   in_symbol(c = rope_char_at(b->rope, from)) && c < 128;
       ++from)
    out[n++] = (char)c;
  out[n] = '\0';
}

static void text_run(void) {
  if (s_te->run)
    s_te->run();
}
static void text_quit(void) {
  if (s_te->buf.mark_active)
    s_te->buf.mark_active = false;
  else if (s_te->quit)
    s_te->quit();
  else if (s_te == &g_text_editor)
    text_editor_close(); /* text and all; text_editor_again brings it back */
}
static void text_definition(void) {
  if (s_te->definition)
    s_te->definition(false);
}
static void text_definition_back(void) {
  if (s_te->definition)
    s_te->definition(true);
}

/// Open / close

/* What was written and not saved is shown before it is let go of; asking for
 * the other file once more, with nothing written since, opens it. */
static bool keeps_unsaved(TextEditorState *te, const char *filepath) {
  static char asked[sizeof te->buf.filepath];
  static uint64_t asked_at;
  if (!te->buf.modified || !te->buf.filepath[0])
    return false;
  if (strcmp(te->buf.filepath, filepath)) {
    if (!strcmp(asked, filepath) && asked_at == te->changes)
      return asked[0] = '\0', false;
    snprintf(asked, sizeof asked, "%s", filepath);
    asked_at = te->changes;
    char text[160];
    snprintf(text, sizeof text, "%s is not saved: C-x C-s, or open the other again", te->buf.filename);
    message(MSG_WARNING, text);
  }
  return text_editor_again();
}

bool text_editor_open(const char *filepath) {
  TextEditorState *te = &g_text_editor;
  if (keeps_unsaved(te, filepath))
    return true;

  FILE *f = fopen(filepath, "rb");
  if (!f)
    return false;

  fseek(f, 0, SEEK_END);
  const long fsize = ftell(f);
  rewind(f);
  char *raw = fsize >= 0 ? malloc((size_t)fsize + 1) : NULL;
  const size_t got = raw ? fread(raw, 1, (size_t)fsize, f) : 0;
  fclose(f);
  if (!raw)
    return false;
  text_area_set(te, raw, got);
  free(raw);

  snprintf(te->buf.filepath, sizeof te->buf.filepath, "%s", filepath);
  const char *base = strrchr(filepath, '/');
  snprintf(te->buf.filename, sizeof te->buf.filename, "%s",
           base ? base + 1 : filepath);
  const char *kind = strrchr(te->buf.filename, '.');
  te->lisp = kind && (!strcmp(kind, ".mon") || !strcmp(kind, ".mo"));
  te->visible = true;

  /* Titlebar is rendered dynamically now */
  Panel *p = &editor.panels[PANEL_BOTTOM];
  p->title = "";
  p->render_content = render_text_editor_panel;

  /* Resize the panel to fit the buffer, clamped to dynamic max */
  const float most = (float)context.drawExtent.height - TEXT_EDITOR_TITLE_H;
  p->size = fmaxf(fminf(te_compute_target_height(te), most), p->min_size);
  te->text_h = p->size - TEXT_EDITOR_TITLE_H - TEXT_EDITOR_PAD_Y;

  text_area_focus(te);
  return true;
}

/* The one that was closed last, as it was left. */
bool text_editor_again(void) {
  TextEditorState *te = &g_text_editor;
  if (!te->visible) {
    if (!te->buf.filepath[0])
      return false;
    te->visible = true;
    editor.panels[PANEL_BOTTOM].title = "";
    editor.panels[PANEL_BOTTOM].render_content = render_text_editor_panel;
    text_area_focus(te);
  }
  editor_open_panel(PANEL_BOTTOM);
  return true;
}

void text_editor_close(void) {
  TextEditorState *te = s_te;
  if (!te->visible)
    return;

  te->visible = false;
  editor_close_panel(PANEL_BOTTOM);

  /* Reset the panel title back to the default */
  editor.panels[PANEL_BOTTOM].title = "Text Editor";

  text_area_blur(te);
}

/// Per-frame

static size_t char_at(const TextEditorState *te, float x, float y);

void text_area_update(TextEditorState *te, float dt) {
  if (te->selecting) {
    const float x = (float)ed_ui_mx, y = (float)ed_ui_my;
    const size_t at = char_at(te, x, y);
    if (te->buf.pt != at) {
      te->buf.pt = at;
      te->last_key_time = glfwGetTime();
      TextEditorState *other = s_te;
      s_te = te;
      te_scroll_to_cursor();
      s_te = other;
    }
  }
  if (te->scroll_t < 1.0f) {
    float next_scroll = te->scroll_target;
    float next_scroll_time = 1.0f;
    (void)obs_monad_live_editor_tree_scroll_animation_step(
        te->scroll_start, te->scroll_target, te->scroll_y, te->scroll_t, dt,
        &next_scroll, &next_scroll_time);
    te->scroll_y = next_scroll;
    te->scroll_t = next_scroll_time;
  }
}

void text_editor_update(float dt, double mx, double my) {
  (void)mx, (void)my;
  if (g_text_editor.visible)
    text_area_update(&g_text_editor, dt);
}

/// Render

static void quad(float x, float y, float w, float h, Color color) {
  quad2D((vec2){x, y}, (vec2){w, h}, color);
}

/* A lisp needs very little: what is quoted, what is a remark, what comes right
 * after a bracket, and what is being defined. */
typedef struct {
  bool string, escaped, remark, head, naming;
  size_t token_end;
  Color color;
} Lexer;

/* Not every theme colours code; then it is mixed from what every theme has. */
static Color set_or(Color color, Color other, float mix) {
  return color.a > 0.0f ? color : ed_mix(CT.text, other, mix);
}

static Color lex(Lexer *l, const rope_t *rope, size_t at, uint32_t c,
                 size_t length) {
  const Color remark = CT.comment.a > 0.0f ? CT.comment : CT.text_dim;
  const Color string = set_or(CT.string, CT.success, 0.6f);
  if (l->remark || l->string) {
    const Color color = l->remark ? remark : string;
    if (c == '\n')
      l->remark = false;
    if (l->string && !l->escaped && c == '"')
      l->string = false;
    l->escaped = l->string && !l->escaped && c == '\\';
    return color;
  }
  if (at < l->token_end)
    return l->color;
  if (c == ';' || c == '"') {
    l->remark = c == ';';
    l->string = c == '"';
    return l->remark ? remark : string;
  }
  if (!in_symbol(c)) {
    if (c == '(')
      l->head = true;
    return c > ' ' ? CT.text_dim : CT.text;
  }
  char word[32];
  size_t n = 0;
  l->token_end = at;
  for (uint32_t next = c; in_symbol(next);
       next = l->token_end < length ? rope_char_at(rope, l->token_end) : 0) {
    if (n + 1 < sizeof(word))
      word[n++] = (char)next;
    ++l->token_end;
  }
  word[n] = '\0';
  static const char *const forms[] = {
      "define", "if",   "let",  "let*", "letrec", "lambda", "begin",  "cond",
      "set!",   "data", "case", "and",  "or",     "when",   "unless", "match",
      "interactive"};
  bool form = false;
  for (size_t i = 0; l->head && i < sizeof(forms) / sizeof(forms[0]); ++i)
    form |= strcmp(word, forms[i]) == 0;
  const bool number =
      (c >= '0' && c <= '9') || (c == '-' && word[1] >= '0' && word[1] <= '9');
  l->color = form          ? set_or(CT.keyword, CT.accent, 0.8f)
             : l->naming   ? set_or(CT.function, CT.warning, 0.7f)
             : number      ? set_or(CT.number, CT.z, 0.6f)
             : l->head     ? ed_mix(CT.text, CT.accent, 0.35f)
                           : CT.text;
  l->naming = form && strcmp(word, "define") == 0;
  l->head = false;
  return l->color;
}

/* The bracket that belongs to the one at point, or -1. */
static size_t partner(const TextBuffer *b, size_t *here) {
  const size_t length = buf_len(b);
  const bool open = b->pt < length && rope_char_at(b->rope, b->pt) == '(';
  if (!open && (!b->pt || rope_char_at(b->rope, b->pt - 1) != ')'))
    return (size_t)-1;
  *here = open ? b->pt : b->pt - 1;
  int depth = 0;
  bool string = false;
  for (size_t at = *here, steps = 0; steps < 8192; ++steps) {
    const uint32_t c = rope_char_at(b->rope, at);
    if (c == '"')
      string = !string;
    else if (!string && (c == '(' || c == ')'))
      depth += (c == '(') == open ? 1 : -1;
    if (!depth)
      return at;
    if (open ? ++at >= length : at-- == 0)
      break;
  }
  return (size_t)-1;
}

void text_area_draw(TextEditorState *te, float x, float y, float w, float h) {
  te->text_x = x, te->text_y = y, te->text_w = w, te->text_h = h;
  Font *font = editor.font;
  if (!font || !te->buf.rope || h < 1.0f)
    return;
  const float lh = text_area_line_height();
  const TextBuffer *b = &te->buf;
  const size_t length = buf_len(b);
  const float space = character_width(font, ' ');

  /* Sideways it only goes as far as the cursor needs. */
  const float cursor = (float)buf_column_at(b, b->pt) * space;
  te->scroll_x = fmaxf(0.0f, fminf(te->scroll_x, cursor));
  if (cursor + 2.0f * space > te->scroll_x + w)
    te->scroll_x = cursor + 2.0f * space - w;

  const bool focused = text_area_focused(te);
  const double since = glfwGetTime() - te->last_key_time;
  const bool lit = focused && (since < 0.5 || fmod(since, 1.0) < 0.5);
  const size_t lo = b->mark_active ? (b->pt < b->mark ? b->pt : b->mark) : 0;
  const size_t hi = b->mark_active ? (b->pt > b->mark ? b->pt : b->mark) : 0;
  size_t here = (size_t)-1;
  const size_t there =
      te->lisp && focused ? partner(b, &here) : (size_t)-1;
  if (there == (size_t)-1)
    here = there;

  ed_clip_push(x - 2.0f, y, w + 4.0f, h);
  const float left = x - te->scroll_x, top = y + h - (float)font->ascent;
  const float under = (float)font->descent * 2.0f;
  Lexer lexer = {0};
  float at_x = left;
  size_t line = 0, at = 0;
  rope_iter_t iter;
  rope_iter_init(&iter, b->rope, 0);
  uint32_t c;
  for (;; ++at) {
    const bool more = rope_iter_next_char(&iter, &c);
    const float at_y = top + te->scroll_y - (float)line * lh;
    if (at_y + (float)font->ascent < y)
      break;
    const Color color =
        more && te->lisp ? lex(&lexer, b->rope, at, c, length) : CT.text;
    if (at_y - under <= y + h) {
      const float box = at_y - under;
      const float advance = !more || c == '\n' ? space
                            : c == '\t'        ? space * 4.0f
                                               : character_width(font, c);
      if (at_x == left && te->bad_line == line + 1)
        quad(x - 2.0f, box, w + 4.0f, lh, ed_alpha(CT.error, 0.16f));
      if (at >= te->glow && at < te->glow_end)
        quad(at_x, box, advance, lh, ed_alpha(CT.accent, 0.22f));
      if (at >= lo && at < hi)
        quad(at_x, box, more && c == '\n' ? x + w - at_x : advance, lh,
                ed_alpha(CT.accent, 0.28f));
      if (at == here || at == there)
        quad(at_x, box, advance, lh, ed_alpha(CT.success, 0.35f));
      const bool on = at == b->pt && lit;
      if (on)
        ed_box(at_x, box, advance, lh, 2.0f, CT.accent);
      if (more && c > ' ')
        character(font, c, at_x, at_y, on ? CT.bg : color);
      at_x += advance;
    }
    if (!more)
      break;
    if (c == '\n') {
      ++line;
      at_x = left;
    }
  }
  rope_iter_destroy(&iter);
  ed_clip_pop();
}

void text_editor_draw_titlebar(float x, float y, float w, float h, float mx,
                               float my) {
  TextEditorState *te = s_te;
  Font *font = editor.font;
  if (!font || !te->visible)
    return;

  float cx = x + TEXT_EDITOR_PAD_X;
  float cy = y + h * 0.5f;

  const float icon_draw_size = OBS_ICON_SIZE;
  const float icon_y = cy - icon_draw_size * 0.5f;
  obs_icon_draw(obs_icon_for_file(te->buf.filename), cx, icon_y, icon_draw_size,
                CT.text_dim);
  cx += icon_draw_size + 8.0f;
  if (te->buf.modified) {
    obs_icon_draw(OBS_ICON_SAVE, cx, icon_y, icon_draw_size, CT.warning);
    cx += icon_draw_size + 8.0f;
  }

  char dir_buf[256] = "";
  strncpy(dir_buf, te->buf.filepath, sizeof(dir_buf) - 1);
  char *last_slash = strrchr(dir_buf, '/');
  if (last_slash) {
    *last_slash = '\0';
    char *second_last_slash = strrchr(dir_buf, '/');
    if (second_last_slash) {
      memmove(dir_buf, second_last_slash + 1,
              strlen(second_last_slash + 1) + 1);
    }
  } else {
    dir_buf[0] = '\0';
  }

  float ty = cy - 2.0f;
  Color dir_col = te->buf.modified ? CT.warning : CT.text_dim;
  Color file_col = te->buf.modified ? CT.warning : CT.text;

  if (dir_buf[0] != '\0') {
    text(font, dir_buf, cx, ty, dir_col);
    cx += measure_text_width(font, dir_buf, 1.0f);

    text(font, "/", cx, ty, dir_col);
    cx += character_width(font, '/');
  }

  text(font, te->buf.filename, cx, ty, file_col);
  cx += measure_text_width(font, te->buf.filename, 1.0f);

  cx += character_width(font, ' ') * 2.0f;

  size_t line = rope_char_to_line(te->buf.rope, te->buf.pt) + 1;
  char line_buf[32];
  snprintf(line_buf, sizeof(line_buf), "L%zu", line);
  text(font, line_buf, cx, ty, CT.text_dim);
  cx += measure_text_width(font, line_buf, 1.0f) + character_width(font, ' ');

  float lh = (float)(font->ascent + font->descent);
  size_t total_lines = rope_line_count(te->buf.rope);
  float visible_h = te->text_h;
  if (visible_h < lh)
    visible_h = lh;

  int top_line = (int)(te->scroll_y / lh);
  int bot_line = (int)((te->scroll_y + visible_h) / lh);

  char pct_buf[16];
  if (top_line <= 0 && bot_line >= (int)total_lines) {
    strcpy(pct_buf, "All");
  } else if (top_line <= 0) {
    strcpy(pct_buf, "Top");
  } else if (bot_line >= (int)total_lines) {
    strcpy(pct_buf, "Bot");
  } else {
    float pct = ((float)top_line / (float)total_lines) * 100.0f;
    snprintf(pct_buf, sizeof(pct_buf), "%d%%", (int)pct);
  }
  text(font, pct_buf, cx, ty, CT.text_dim);

  float close_x = x + w - TEXT_EDITOR_PAD_X - icon_draw_size;
  bool hovered =
      (mx >= close_x - 8.0f && mx <= close_x + icon_draw_size + 8.0f &&
       my >= y && my <= y + h);
  if (hovered)
    ed_box(close_x - 4.0f, y + 3.0f, icon_draw_size + 8.0f, h - 6.0f, ED_RADIUS,
           CT.bg_deep);
  obs_icon_center(OBS_ICON_CLOSE, close_x, y, icon_draw_size, h,
                  hovered ? CT.text : CT.text_dim);
}

void text_editor_render(Font *font) {
  (void)font;
  /* Drawing now happens through render_text_editor_panel */
}

void render_text_editor_panel(Panel *panel, float px, float py, float pw,
                              float ph) {
  if (!editor.font)
    return;
  TextEditorState *te = s_te;
  if (!te->visible)
    return;

  te->panel_x = px;
  te->panel_y = py;
  te->panel_w = pw;
  te->panel_h = ph;

  float cx, cy, cw, ch;
  /* Reuse content_area from editor.c — declared extern here */
  /* content_area is static in editor.c so we replicate the math inline */
  cx = px + TEXT_EDITOR_PAD_X;
  cw = pw - TEXT_EDITOR_PAD_X * 2.0f;
  cy = py + TEXT_EDITOR_PAD_Y;
  ch = ph - TEXT_EDITOR_TITLE_H - TEXT_EDITOR_PAD_Y;

  text_area_draw(te, cx, cy, cw, ch);
}

/// Input routing

bool text_editor_wants_mouse(double mx, double my) {
  TextEditorState *te = s_te;
  if (!te->visible)
    return false;
  float sh = (float)context.drawExtent.height;
  float ry = sh - (float)my; /* Y-up */
  return ((float)mx >= te->panel_x && (float)mx <= te->panel_x + te->panel_w &&
          ry >= te->panel_y && ry <= te->panel_y + te->panel_h);
}

void text_area_scroll(TextEditorState *te, double dy) {
  const float lh = text_area_line_height();
  float target = te->scroll_target;
  if (!obs_monad_live_editor_text_editor_wheel_scroll_target(
          te->scroll_target, (float)dy, lh, &target))
    target = te->scroll_target - (float)dy * lh * 3.0f;
  /* The last line may come up to the top, but no further. */
  const float end = (float)(rope_line_count(te->buf.rope) - 1) * lh;
  te->scroll_start = te->scroll_y;
  te->scroll_target = fmaxf(0.0f, fminf(target, end));
  te->scroll_t = 0.0f;
}

void text_editor_scroll(double dy) {
  if (g_text_editor.visible)
    text_area_scroll(&g_text_editor, dy);
}

/* The character under a point, or the nearest on its line. */
static size_t char_at(const TextEditorState *te, float x, float y) {
  const TextBuffer *b = &te->buf;
  const float down = te->text_y + te->text_h + te->scroll_y - y;
  const size_t lines = rope_line_count(b->rope);
  size_t line = down > 0.0f ? (size_t)(down / text_area_line_height()) : 0;
  if (line >= lines)
    line = lines ? lines - 1 : 0;
  size_t at = rope_line_to_char(b->rope, line);
  const size_t end = buf_line_end(b, at);
  float from = te->text_x - te->scroll_x;
  for (; at < end; ++at) {
    const uint32_t c = rope_char_at(b->rope, at);
    const float advance = c == '\t' ? character_width(editor.font, ' ') * 4.0f
                                    : character_width(editor.font, c);
    if (x < from + advance * 0.5f)
      break;
    from += advance;
  }
  return at;
}

bool text_area_press(TextEditorState *te, bool down, float x, float y) {
  const bool inside = editor.font && x >= te->text_x - 6.0f &&
                      x <= te->text_x + te->text_w + 6.0f &&
                      y >= te->text_y && y <= te->text_y + te->text_h;
  if (down && !inside)
    return false;
  int action = 0;
  bool selecting = te->selecting;
  if (!obs_monad_live_editor_text_pointer_transition(
          te->selecting, down, !down, inside, &action, &selecting)) {
    /* Without its policy a press still puts the cursor somewhere. */
    action = down;
    selecting = down;
  }
  if (action == 1) {
    const size_t at = char_at(te, x, y);
    text_area_focus(te);
    te->buf.pt = te->buf.mark = at;
    te->buf.mark_active = true;
  }
  te->selecting = selecting;
  /* A plain click selects nothing. */
  if (!selecting && te->buf.mark == te->buf.pt)
    te->buf.mark_active = false;
  return true;
}

void text_editor_mouse_button(int button, int action, double mx, double my) {
  if (g_text_editor.visible && button == GLFW_MOUSE_BUTTON_LEFT &&
      (action == GLFW_PRESS || g_text_editor.selecting))
    (void)text_area_press(&g_text_editor, action == GLFW_PRESS, (float)mx,
                          (float)context.drawExtent.height - (float)my);
}

static bool in_string(const TextBuffer *b) {
  Lexer l = {0};
  const size_t length = buf_len(b);
  for (size_t at = 0; at < b->pt; ++at)
    (void)lex(&l, b->rope, at, rope_char_at(b->rope, at), length);
  return l.string || l.remark;
}

/// Self-insert (called by keychords text-input callback)

void self_insert_char(uint32_t codepoint) {
  TextBuffer *b = &s_te->buf;
  char utf8[4];
  size_t byte_count;
  if (codepoint <= 0x7f) {
    utf8[0] = (char)codepoint;
    byte_count = 1;
  } else if (codepoint <= 0x7ff) {
    utf8[0] = (char)(0xc0 | (codepoint >> 6));
    utf8[1] = (char)(0x80 | (codepoint & 0x3f));
    byte_count = 2;
  } else if (codepoint <= 0xffff &&
             (codepoint < 0xd800 || codepoint > 0xdfff)) {
    utf8[0] = (char)(0xe0 | (codepoint >> 12));
    utf8[1] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    utf8[2] = (char)(0x80 | (codepoint & 0x3f));
    byte_count = 3;
  } else if (codepoint <= 0x10ffff) {
    utf8[0] = (char)(0xf0 | (codepoint >> 18));
    utf8[1] = (char)(0x80 | ((codepoint >> 12) & 0x3f));
    utf8[2] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    utf8[3] = (char)(0x80 | (codepoint & 0x3f));
    byte_count = 4;
  } else {
    return;
  }
  /* Brackets and quotes come in pairs, so what is being typed stays whole and
   * can run at any moment. */
  if (s_te->lisp && !b->mark_active) {
    const uint32_t next =
        b->pt < buf_len(b) ? rope_char_at(b->rope, b->pt) : 0;
    if ((codepoint == ')' || codepoint == '"') && next == codepoint) {
      ++b->pt;
      byte_count = 0;
    } else if ((codepoint == '(' || codepoint == '"') && !in_string(b)) {
      buf_insert(b, codepoint == '(' ? "()" : "\"\"", 2);
      --b->pt;
      byte_count = 0;
    }
  }
  buf_insert(b, utf8, byte_count);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

/// Movement

void forward_char(void) {
  TextBuffer *b = &s_te->buf;
  if (b->pt < buf_len(b))
    b->pt++;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void backward_char(void) {
  TextBuffer *b = &s_te->buf;
  if (b->pt > 0)
    b->pt--;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

/// te_is_word_char — implementation group
static bool te_is_word_char(uint32_t cp) {
  return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
         (cp >= '0' && cp <= '9') || cp == '_' || cp > 127;
}

void forward_word(void) {
  TextBuffer *b = &s_te->buf;
  size_t len = buf_len(b);
  /* Skip non-word */
  while (b->pt < len && !te_is_word_char(rope_char_at(b->rope, b->pt)))
    b->pt++;
  /* Skip word */
  while (b->pt < len && te_is_word_char(rope_char_at(b->rope, b->pt)))
    b->pt++;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void backward_word(void) {
  TextBuffer *b = &s_te->buf;
  if (b->pt == 0)
    return;
  b->pt--;
  while (b->pt > 0 && !te_is_word_char(rope_char_at(b->rope, b->pt)))
    b->pt--;
  while (b->pt > 0 && te_is_word_char(rope_char_at(b->rope, b->pt - 1)))
    b->pt--;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void beginning_of_line(void) {
  TextBuffer *b = &s_te->buf;
  b->pt = buf_line_start(b, b->pt);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void end_of_line(void) {
  TextBuffer *b = &s_te->buf;
  b->pt = buf_line_end(b, b->pt);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void next_line(void) {
  TextBuffer *b = &s_te->buf;
  size_t col = buf_column_at(b, b->pt);
  size_t eol = buf_line_end(b, b->pt);
  size_t len = buf_len(b);
  if (eol >= len)
    return;
  size_t next_start = eol + 1; /* skip newline */
  size_t next_end = buf_line_end(b, next_start);
  size_t next_len = next_end - next_start;
  b->pt = next_start + (col < next_len ? col : next_len);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void previous_line(void) {
  TextBuffer *b = &s_te->buf;
  size_t col = buf_column_at(b, b->pt);
  size_t sol = buf_line_start(b, b->pt);
  if (sol == 0)
    return;
  size_t prev_end = sol - 1; /* position of newline ending previous line */
  size_t prev_start = buf_line_start(b, prev_end);
  size_t prev_len = prev_end - prev_start;
  b->pt = prev_start + (col < prev_len ? col : prev_len);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void beginning_of_buffer(void) {
  s_te->buf.pt = 0;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void end_of_buffer(void) {
  s_te->buf.pt = buf_len(&s_te->buf);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

/// Deletion

void delete_char(void) {
  TextBuffer *b = &s_te->buf;
  if (b->pt < buf_len(b))
    buf_delete(b, b->pt, 1);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void backward_delete_char(void) {
  TextBuffer *b = &s_te->buf;
  if (b->pt > 0) {
    b->pt--;
    const uint32_t c = rope_char_at(b->rope, b->pt);
    const uint32_t next =
        b->pt + 1 < buf_len(b) ? rope_char_at(b->rope, b->pt + 1) : 0;
    const bool pair = s_te->lisp && ((c == '(' && next == ')') ||
                                     (c == '"' && next == '"'));
    buf_delete(b, b->pt, pair ? 2 : 1);
  }
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void kill_line(void) {
  TextBuffer *b = &s_te->buf;
  size_t eol = buf_line_end(b, b->pt);
  size_t len = buf_len(b);

  if (eol == b->pt) {
    /* At end of line: kill the newline itself */
    if (b->pt < len)
      buf_delete(b, b->pt, 1);
  } else {
    size_t count = eol - b->pt;
    if (!te_kill_ring_put_range(b->pt, count))
      return;
    buf_delete(b, b->pt, count);
  }
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void kill_word(void) {
  TextBuffer *b = &s_te->buf;
  size_t start = b->pt;
  forward_word();
  size_t count = b->pt - start;
  if (count == 0)
    return;
  if (!te_kill_ring_put_range(start, count)) {
    b->pt = start;
    return;
  }
  b->pt = start;
  buf_delete(b, start, count);
  te_scroll_to_cursor();
}

void backward_kill_word(void) {
  TextBuffer *b = &s_te->buf;
  size_t end = b->pt;
  backward_word();
  size_t count = end - b->pt;
  if (count == 0)
    return;
  if (!te_kill_ring_put_range(b->pt, count))
    return;
  buf_delete(b, b->pt, count);
  te_scroll_to_cursor();
}

void yank(void) {
  if (!s_kill_ring || s_kill_ring_len == 0)
    return;
  TextBuffer *b = &s_te->buf;
  buf_insert(b, s_kill_ring, s_kill_ring_len);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

/// Lines

/* Two in from the bracket a line is inside of. */
static size_t indent_of(const TextBuffer *b, size_t line_start) {
  bool string = false;
  int depth = 0;
  for (size_t at = line_start; at-- > 0;) {
    const uint32_t c = rope_char_at(b->rope, at);
    if (c == '"')
      string = !string;
    else if (!string && c == ')')
      ++depth;
    else if (!string && c == '(' && depth-- == 0)
      return buf_column_at(b, at) + 2;
  }
  return 0;
}

static void insert_spaces(TextBuffer *b, size_t count) {
  static const char spaces[] = "                                "
                               "                                ";
  if (count > sizeof(spaces) - 1)
    count = sizeof(spaces) - 1;
  buf_insert(b, spaces, count);
}

void text_newline(void) {
  TextBuffer *b = &s_te->buf;
  const size_t indent = s_te->lisp ? indent_of(b, b->pt) : 0;
  buf_insert(b, "\n", 1);
  insert_spaces(b, indent);
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void text_indent(void) {
  TextBuffer *b = &s_te->buf;
  if (!s_te->lisp) {
    insert_spaces(b, 4);
    return;
  }
  const size_t start = buf_line_start(b, b->pt), length = buf_len(b);
  size_t text = start;
  while (text < length && rope_char_at(b->rope, text) == ' ')
    ++text;
  const size_t want = indent_of(b, start), have = text - start;
  if (want != have) {
    const size_t into = b->pt > text ? b->pt - text : 0;
    buf_delete(b, start, have);
    b->pt = start;
    insert_spaces(b, want);
    b->pt += into;
  } else if (b->pt < text)
    b->pt = text;
  s_te->last_key_time = glfwGetTime();
}

/// Mark / region

void set_mark(void) {
  TextBuffer *b = &s_te->buf;
  b->mark = b->pt;
  b->mark_active = true;
  s_te->last_key_time = glfwGetTime();
}

void exchange_point_and_mark(void) {
  TextBuffer *b = &s_te->buf;
  if (!b->mark_active)
    return;
  size_t tmp = b->pt;
  b->pt = b->mark;
  b->mark = tmp;
  s_te->last_key_time = glfwGetTime();
  te_scroll_to_cursor();
}

void kill_region(void) {
  TextBuffer *b = &s_te->buf;
  if (!b->mark_active)
    return;
  size_t lo = b->pt < b->mark ? b->pt : b->mark;
  size_t hi = b->pt > b->mark ? b->pt : b->mark;
  size_t count = hi - lo;
  if (!count) {
    b->mark_active = false;
    return;
  }
  if (!te_kill_ring_put_range(lo, count))
    return;
  buf_delete(b, lo, count);
  b->mark_active = false;
  te_scroll_to_cursor();
}

void kill_region_save(void) {
  TextBuffer *b = &s_te->buf;
  if (!b->mark_active)
    return;
  size_t lo = b->pt < b->mark ? b->pt : b->mark;
  size_t hi = b->pt > b->mark ? b->pt : b->mark;
  size_t count = hi - lo;
  if (!count) {
    b->mark_active = false;
    return;
  }
  if (!te_kill_ring_put_range(lo, count))
    return;
  b->mark_active = false;
}

/// Misc

void recenter(void) {
  TextEditorState *te = s_te;
  Font *font = editor.font;
  if (!font)
    return;

  float lh = (float)(font->ascent + font->descent);
  size_t line = rope_char_to_line(te->buf.rope, te->buf.pt);
  float cursor_py = (float)line * lh;

  float visible_h = te->text_h;
  if (visible_h < lh)
    visible_h = lh;

  float new_target = cursor_py - visible_h * 0.5f + lh * 0.5f;
  if (new_target < 0.0f)
    new_target = 0.0f;

  te->scroll_start = te->scroll_y;
  te->scroll_target = new_target;
  te->scroll_t = 0.0f;
}

void scroll_up_command(void) {
  TextEditorState *te = s_te;
  Font *font = editor.font;
  if (!font)
    return;
  float page = te->text_h;
  te->scroll_start = te->scroll_y;
  te->scroll_target = te->scroll_y + page;
  te->scroll_t = 0.0f;
}

void scroll_down_command(void) {
  TextEditorState *te = s_te;
  Font *font = editor.font;
  if (!font)
    return;
  float page = te->text_h;
  te->scroll_start = te->scroll_y;
  te->scroll_target = te->scroll_y - page;
  if (te->scroll_target < 0.0f)
    te->scroll_target = 0.0f;
  te->scroll_t = 0.0f;
}

void save_buffer(void) {
  if (s_te->save) {
    s_te->save();
    return;
  }
  TextBuffer *b = &s_te->buf;
  if (!b->filepath[0] || b->read_only)
    return;
  FILE *f = fopen(b->filepath, "wb");
  if (!f)
    return;
  size_t len;
  char *str = rope_to_string(b->rope, &len);
  if (str) {
    fwrite(str, 1, len, f);
    free(str);
  }
  fclose(f);
  b->modified = false;
  s_te->undo_saved = s_te->undo_top;
}

void kill_buffer(void) {
  if (s_te->quit)
    s_te->quit();
  else
    text_editor_close();
}
