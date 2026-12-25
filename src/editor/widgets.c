/// widgets — the pieces every panel is made of
#include "code_lens.h"
#include "widgets.h"
#include "editor_internal.h"

/// Look

Color ed_alpha(Color color, float alpha) {
  color.a = alpha;
  return color;
}

Color ed_mix(Color a, Color b, float t) { return lerp_color(a, b, t); }

Color ed_line_color(void) { return ed_mix(CT.bg_deep, CT.border, 0.5f); }

/// Shapes and text

void ed_box(float x, float y, float w, float h, float radius, Color fill) {
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){radius, radius, radius, radius},
           0.0f, fill, fill);
}

void ed_frame(float x, float y, float w, float h, float radius, Color line,
              Color fill) {
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){radius, radius, radius, radius},
           1.0f, line, fill);
}

void ed_shadow(float x, float y, float w, float h, float radius) {
  /* A few faint, growing boxes read as one soft edge. */
  for (int i = 3; i > 0; --i) {
    const float grow = (float)i * 3.0f;
    ed_box(x - grow, y - grow - 4.0f, w + 2.0f * grow, h + 2.0f * grow,
           radius + grow, (Color){0.0f, 0.0f, 0.0f, 0.12f});
  }
}

float ed_baseline(float y, float h) { return floorf(y + h * 0.5f) - 2.0f; }

float ed_text_fit(const char *string, float x, float y, float width,
                  Color color) {
  if (!string || width <= 0.0f)
    return 0.0f;
  const float whole = measure_text_width(editor.font, string, 1.0f);
  if (whole <= width) {
    text(editor.font, string, x, y, color);
    return whole;
  }
  const float dots = measure_text_width(editor.font, "…", 1.0f);
  char shown[256];
  size_t used = 0;
  float at = 0.0f;
  for (const char *p = string; *p;) {
    size_t bytes = 1; /* never cut inside a character */
    while (((unsigned char)p[bytes] & 0xC0) == 0x80)
      ++bytes;
    char one[8] = {0};
    if (bytes >= sizeof(one) || used + bytes + sizeof("…") > sizeof(shown))
      break;
    memcpy(one, p, bytes);
    const float next = at + measure_text_width(editor.font, one, 1.0f);
    if (next + dots > width)
      break;
    memcpy(shown + used, p, bytes);
    used += bytes;
    at = next;
    p += bytes;
  }
  if (!used)
    return 0.0f;
  memcpy(shown + used, "…", sizeof("…"));
  text(editor.font, shown, x, y, color);
  return at + dots;
}

#define CLIP_DEPTH 8
static vec4 s_clips[CLIP_DEPTH];
static int s_clip_depth;

void ed_clip_push(float x, float y, float w, float h) {
  if (s_clip_depth < CLIP_DEPTH)
    glm_vec4_copy(renderer2D_clip_rect, s_clips[s_clip_depth]);
  ++s_clip_depth;
  const float *outer = renderer2D_clip_rect;
  if (outer[2] > 0.0f && outer[3] > 0.0f) {
    const float right = fminf(x + w, outer[0] + outer[2]);
    const float top = fminf(y + h, outer[1] + outer[3]);
    x = fmaxf(x, outer[0]);
    y = fmaxf(y, outer[1]);
    w = right - x;
    h = top - y;
  }
  /* No area means no clipping to the shader, so keep a sliver off screen. */
  if (w <= 0.0f || h <= 0.0f)
    renderer2D_set_clip_rect(-10.0f, -10.0f, 1.0f, 1.0f);
  else
    renderer2D_set_clip_rect(x, y, w, h);
}

void ed_clip_pop(void) {
  if (s_clip_depth <= 0)
    return;
  if (--s_clip_depth < CLIP_DEPTH) {
    const float *clip = s_clips[s_clip_depth];
    renderer2D_set_clip_rect(clip[0], clip[1], clip[2], clip[3]);
  }
}

/// Tooltips

static struct {
  char tip[96];
  const char *command;
  float x, y;
  bool wanted;
} s_tip;
static float s_tip_age; /* how long the pointer has rested on something */

void ed_tooltip(const char *tip, const char *command, float x, float y) {
  if (!tip)
    return;
  snprintf(s_tip.tip, sizeof(s_tip.tip), "%s", tip);
  s_tip.command = command;
  s_tip.x = x;
  s_tip.y = y;
  s_tip.wanted = true;
}

const char *ed_command_key(const char *command) {
  for (size_t i = 0; command && i < keymap.count; ++i) {
    const char *name = keychord_binding_command_name(&keymap.bindings[i]);
    if (name && strcmp(name, command) == 0)
      return keymap.bindings[i].notation;
  }
  return NULL;
}

float ed_key_cap(const char *key, float x, float y) {
  const float w = measure_text_width(editor.font, key, 1.0f) + 12.0f;
  ed_frame(x, y, w, 20.0f, 4.0f, ed_line_color(), CT.bg_deep);
  text(editor.font, key, x + 6.0f, ed_baseline(y, 20.0f), CT.text_dim);
  return w;
}

static void draw_tooltip(void) {
  s_tip_age = s_tip.wanted ? s_tip_age + ed_ui_dt : 0.0f;
  if (!s_tip.wanted || s_tip_age < 0.25f) {
    s_tip.wanted = false;
    return;
  }
  s_tip.wanted = false;
  const char *key = ed_command_key(s_tip.command);
  const float label = measure_text_width(editor.font, s_tip.tip, 1.0f);
  const float cap =
      key ? measure_text_width(editor.font, key, 1.0f) + 22.0f : 0.0f;
  const float w = label + cap + 20.0f, h = 30.0f;
  const float x = clampf(s_tip.x - w * 0.5f, 6.0f,
                         fmaxf(6.0f, (float)context.drawExtent.width - w - 6.0f));
  const float y = s_tip.y - h > 6.0f ? s_tip.y - h : s_tip.y + 44.0f;
  ed_shadow(x, y, w, h, ED_RADIUS);
  ed_frame(x, y, w, h, ED_RADIUS, ed_line_color(), CT.bg_alt);
  text(editor.font, s_tip.tip, x + 10.0f, ed_baseline(y, h), CT.text);
  if (key)
    (void)ed_key_cap(key, x + 20.0f + label, y + 5.0f);
}

/// Controls

bool ed_icon_button(ObsIcon icon, float x, float y, float size, bool lit,
                    const char *tip, const char *command) {
  const bool over = ui_hovered(x, y, size, size) && !ed_ui_active_id;
  if (lit)
    ed_box(x, y, size, size, ED_RADIUS,
           ed_alpha(CT.accent, over ? 0.34f : 0.24f));
  else if (over)
    ed_box(x, y, size, size, ED_RADIUS, ed_mix(CT.bg_deep, CT.border, 0.4f));
  obs_icon_center(icon, x, y, size, size,
                  lit    ? ed_mix(CT.accent, CT.text, 0.55f)
                  : over ? CT.text
                         : CT.text_dim);
  if (over && !code_lens_on()) /* there the code says it */
    ed_tooltip(tip, command, x + size * 0.5f, y - 8.0f);
  if (command)
    ed_lens_offer(x, y, size, size, command, NULL, NULL);
  return over && ed_ui_mclicked;
}

bool ed_text_button(const char *label, ObsIcon icon, float x, float y, float h,
                    bool primary, float *width) {
  const float icon_w = icon ? OBS_ICON_SIZE + 6.0f : 0.0f;
  const float w = measure_text_width(editor.font, label, 1.0f) + icon_w + 20.0f;
  const bool over = ui_hovered(x, y, w, h) && !ed_ui_active_id;
  Color fill = primary ? CT.accent : CT.bg_deep;
  if (over)
    fill = ed_mix(fill, CT.text, 0.12f);
  ed_box(x, y, w, h, ED_RADIUS, fill);
  if (icon)
    obs_icon_draw(icon, x + 9.0f, y + (h - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE,
                  CT.text);
  text(editor.font, label, x + 10.0f + icon_w, ed_baseline(y, h), CT.text);
  if (width)
    *width = w;
  return over && ed_ui_mclicked;
}

void ed_empty(ObsIcon icon, const char *title, const char *hint, float x,
              float y, float w, float h) {
  if (h < 40.0f)
    return;
  const float line = 22.0f;
  int hints = hint && *hint ? 1 : 0;
  for (const char *p = hint; p && *p; ++p)
    hints += *p == '\n';
  const bool large = h > 150.0f;
  const float tall = (large ? OBS_ICON_LARGE + 14.0f : 0.0f) +
                     line * (float)(1 + hints);
  float at = y + (h + tall) * 0.5f;
  if (large) {
    at -= OBS_ICON_LARGE;
    obs_icon_draw(icon, x + (w - OBS_ICON_LARGE) * 0.5f, at, OBS_ICON_LARGE,
                  ed_mix(CT.bg_deep, CT.text_dim, 0.45f));
    at -= 14.0f;
  }
  at -= line * 0.5f;
  const float title_w = measure_text_width(editor.font, title, 1.0f);
  text(editor.font, title, x + fmaxf(0.0f, (w - title_w) * 0.5f), at, CT.text);
  for (const char *p = hint; p && *p;) {
    char row[128];
    const size_t length = strcspn(p, "\n");
    snprintf(row, sizeof(row), "%.*s", (int)length, p);
    at -= line;
    const float row_w = measure_text_width(editor.font, row, 1.0f);
    (void)ed_text_fit(row, x + fmaxf(0.0f, (w - row_w) * 0.5f), at, w,
                      ed_mix(CT.bg_deep, CT.text_dim, 0.7f));
    p += length + (p[length] == '\n');
  }
}

/// Scrolling

static struct {
  ObsScroll *scroll;
  float x, y, w, h, content;
} s_views[4];
static int s_view_depth;
static float s_bar_grab;

void ed_scroll_begin(ObsScroll *scroll, float x, float y, float w, float h,
                     float content, float row) {
  obs_scroll_view(scroll, x, y, w, h, content, row);
  float top, length;
  if (obs_scroll_handle(scroll, content, h, &top, &length)) {
    const float handle_y = y + h - top - length;
    const float end = content - h, travel = fmaxf(h - length, 1.0f);
    if (ed_ui_mclicked && !ed_ui_active_id &&
        ui_hovered(x + w - ED_SCROLLBAR - 6.0f, y, ED_SCROLLBAR + 6.0f, h)) {
      /* On the handle it is held where it was taken; beside it, it comes. */
      const bool on = ui_hovered(x, handle_y, w, length);
      s_bar_grab = on ? (float)ed_ui_my - handle_y : length * 0.5f;
      ed_ui_active_id = scroll;
      ed_ui_mclicked = false;
    }
    if (ed_ui_active_id == scroll)
      obs_scroll_jump(scroll,
                      clampf((y + h - length - ((float)ed_ui_my - s_bar_grab)) /
                                 travel * end,
                             0.0f, end));
  }
  if (s_view_depth < 4) {
    s_views[s_view_depth].scroll = scroll;
    s_views[s_view_depth].x = x;
    s_views[s_view_depth].y = y;
    s_views[s_view_depth].w = w;
    s_views[s_view_depth].h = h;
    s_views[s_view_depth].content = content;
  }
  ++s_view_depth;
  ed_clip_push(x, y, w, h);
}

void ed_scroll_end(void) {
  if (--s_view_depth < 4) {
    const typeof(s_views[0]) *v = &s_views[s_view_depth];
    float top, length;
    if (obs_scroll_handle(v->scroll, v->content, v->h, &top, &length)) {
      const bool held = ed_ui_active_id == v->scroll;
      const bool near =
          held || ui_hovered(v->x + v->w - 14.0f, v->y, 14.0f, v->h);
      const bool inside = ui_hovered(v->x, v->y, v->w, v->h);
      ed_box(v->x + v->w - ED_SCROLLBAR, v->y + v->h - top - length + 1.0f,
             ED_SCROLLBAR - 1.0f, length - 2.0f, (ED_SCROLLBAR - 1.0f) * 0.5f,
             ed_alpha(CT.text_dim, near ? 0.65f : inside ? 0.35f : 0.18f));
    }
  }
  ed_clip_pop();
}

/// Popup list

#define POPUP_ROWS 32
static struct {
  const void *owner, *window;
  float x, y, w, h;
  char labels[POPUP_ROWS][48];
  ObsIcon icons[POPUP_ROWS];
  int count, current, picked;
  bool open, clicked;
  int seen; /* drawn frames since its owner last asked */
} s_popup;

void ed_popup_open(const void *owner, float x, float y, float w, float h,
                   const char *const *labels, const ObsIcon *icons, int count,
                   int current) {
  s_popup.owner = owner;
  s_popup.window = context.window;
  s_popup.count = count < POPUP_ROWS ? count : POPUP_ROWS;
  s_popup.current = current;
  s_popup.picked = -1;
  for (int i = 0; i < s_popup.count; ++i) {
    snprintf(s_popup.labels[i], sizeof(s_popup.labels[i]), "%s", labels[i]);
    s_popup.icons[i] = icons ? icons[i] : OBS_ICON_NONE;
  }
  s_popup.w = w;
  s_popup.h = (float)s_popup.count * ED_ROW_H + 8.0f;
  s_popup.x = x;
  s_popup.y = y - s_popup.h - 4.0f;
  if (s_popup.y < 6.0f) /* no room below the control */
    s_popup.y = y + h + 4.0f;
  s_popup.open = true;
  s_popup.seen = 0;
}

bool ed_popup_is_open(const void *owner) {
  if (owner && s_popup.owner == owner)
    s_popup.seen = 0;
  return s_popup.open && (!owner || s_popup.owner == owner);
}

bool ed_popup_take(const void *owner, int *picked) {
  if (s_popup.owner != owner || s_popup.open || s_popup.picked < 0)
    return false;
  *picked = s_popup.picked;
  s_popup.picked = -1;
  s_popup.owner = NULL;
  return true;
}

void ed_overlay_begin(void) {
  s_clip_depth = 0;
  s_view_depth = 0;
  renderer2D_clear_clip_rect();
  s_popup.clicked = false;
  /* While a list is open every click is about the list. */
  if (s_popup.open && s_popup.window == context.window && ed_ui_mclicked) {
    s_popup.clicked = true;
    ed_ui_mclicked = false;
  }
}

static void draw_popup(void) {
  if (!s_popup.open || s_popup.window != context.window)
    return;
  if (++s_popup.seen > 2) { /* its panel closed or scrolled it away */
    s_popup.open = false;
    s_popup.owner = NULL;
    return;
  }
  const float x = s_popup.x, y = s_popup.y, w = s_popup.w, h = s_popup.h;
  obs_scroll_surface(x, y, w, h, NULL);
  ed_shadow(x, y, w, h, ED_RADIUS);
  ed_frame(x, y, w, h, ED_RADIUS, ed_line_color(), CT.bg_alt);
  for (int i = 0; i < s_popup.count; ++i) {
    const float row = y + h - 4.0f - (float)(i + 1) * ED_ROW_H;
    const bool over = ui_hovered(x, row, w, ED_ROW_H - 0.5f);
    const bool now = i == s_popup.current;
    if (over)
      ed_box(x + 4.0f, row, w - 8.0f, ED_ROW_H, 4.0f,
             ed_mix(CT.bg_deep, CT.border, 0.4f));
    float at = x + 12.0f;
    if (s_popup.icons[i]) {
      obs_icon_draw(s_popup.icons[i], at, row + 3.0f, OBS_ICON_SIZE, CT.text_dim);
      at += OBS_ICON_SIZE + 6.0f;
    }
    (void)ed_text_fit(s_popup.labels[i], at, ed_baseline(row, ED_ROW_H),
                      x + w - at - (now ? 28.0f : 8.0f),
                      now || over ? CT.text : CT.text_dim);
    if (now)
      obs_icon_draw(OBS_ICON_CHECK, x + w - 26.0f, row + 3.0f, OBS_ICON_SIZE,
                    CT.accent);
    if (over && s_popup.clicked)
      s_popup.picked = i;
  }
  if (s_popup.clicked)
    s_popup.open = false;
}

void ed_overlay_end(void) {
  draw_popup();
  draw_tooltip();
}
