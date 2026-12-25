/// fields — rows of editable values
#include "editor_internal.h"
#include "widgets.h"

/// State

bool ed_ui_mclicked = false;
void *ed_ui_active_id = NULL;
float ed_ui_dt = 0.0f;

static float s_drag_x; /* where the pointer was when last looked at */
static float s_drag_value;

typedef struct {
  const void *id;
  float t, velocity; /* the thumb, which overshoots a little */
  float shake;       /* counts down after pressing one that is locked */
} Switch;
static Switch s_switches[128];

/// Layout

static float box_height(void) {
  return editor.font->ascent - editor.font->descent + 9.0f;
}
static float box_bottom(float row) {
  return row - (box_height() * 0.5f - 2.0f);
}

bool ui_hovered(float x, float y, float w, float h) {
  return ed_ui_mx >= x && ed_ui_mx <= x + w && ed_ui_my >= y && ed_ui_my <= y + h;
}

static bool can_press(float x, float y, float w, float h) {
  return !ed_ui_active_id && ui_hovered(x, y, w, h);
}

static void draw_label(float cx, float row, float col2_x, const char *label,
                       bool lit, bool locked) {
  const float room = col2_x - cx - 6.0f - (locked ? OBS_ICON_SIZE + 4.0f : 0.0f);
  const float used =
      ed_text_fit(label, cx, row, room, lit ? CT.text : CT.text_dim);
  if (locked)
    obs_icon_draw(OBS_ICON_LOCK, cx + used + 5.0f,
                  row + 2.0f - OBS_ICON_SIZE * 0.5f, OBS_ICON_SIZE,
                  ed_alpha(CT.text_dim, 0.5f));
}

static void draw_box(float x, float y, float w, float h, bool over, bool held) {
  ed_frame(x, y, w, h, 5.0f,
           held   ? CT.accent
           : over ? ed_mix(CT.bg_deep, CT.border, 0.9f)
                  : CT.bg_deep,
           CT.bg_deep);
}

/// Numbers
//
// Dragging sideways changes a number, slower with Shift. Pressing twice asks
// for it instead, which is the only way to an exact value.

typedef struct {
  float speed;
  bool bounded; /* within low and high, and drawn as a slider when sensible */
  float low, high;
  bool whole;
  bool locked;
  const Color *stripe; /* marks an axis */
} Number;

static struct {
  void *id;
  float value;
  bool ready;
} s_typed;
static void *s_pressed_id;
static double s_pressed_at;

static void number_typed(const char *string, void *id) {
  char *end = NULL;
  const float value = strtof(string, &end);
  while (end && *end == ' ')
    ++end;
  if (!end || end == string || *end || !isfinite(value)) {
    message(MSG_WARNING, "That is not a number");
    return;
  }
  s_typed.id = id;
  s_typed.value = value;
  s_typed.ready = true;
}

static void format_number(char *out, size_t size, float value, bool whole,
                          float room) {
  if (whole) {
    snprintf(out, size, "%.0f", (double)value);
    return;
  }
  const float magnitude = fabsf(value);
  if (magnitude < 5e-5f)
    value = 0.0f; /* never "-0.00" */
  int digits = magnitude >= 100.0f                              ? 1
               : magnitude > 0.0f && magnitude < 0.0995f ? 4
                                                         : 3;
  do
    snprintf(out, size, "%.*f", digits, (double)value);
  while (digits-- > 0 && measure_text_width(editor.font, out, 1.0f) > room);
}

static bool number_cell(void *id, float x, float y, float w, const char *name,
                        float *value, const Number *n) {
  const float h = box_height(), before = *value;
  const bool over = !n->locked && can_press(x, y, w, h);
  if (over && ed_ui_mclicked) {
    const double now = glfwGetTime();
    if (s_pressed_id == id && now - s_pressed_at < 0.35) {
      s_pressed_id = NULL;
      vertico_read_text(name, number_typed, id);
    } else {
      ed_ui_active_id = id;
      s_drag_x = (float)ed_ui_mx;
      s_drag_value = *value;
      s_pressed_id = id;
      s_pressed_at = now;
    }
  }
  const bool held = !n->locked && ed_ui_active_id == id;
  if (held && (float)ed_ui_mx != s_drag_x) {
    const bool fine =
        hierarchy_modifier_down(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT);
    s_drag_value +=
        ((float)ed_ui_mx - s_drag_x) * n->speed * (fine ? 0.1f : 1.0f);
    s_drag_x = (float)ed_ui_mx;
    if (n->bounded)
      s_drag_value = clampf(s_drag_value, n->low, n->high);
    *value = n->whole ? roundf(s_drag_value) : s_drag_value;
    s_pressed_id = NULL; /* that was a drag, not half of a double press */
  }
  if (s_typed.ready && s_typed.id == id) {
    s_typed.ready = false;
    *value = n->bounded ? clampf(s_typed.value, n->low, n->high) : s_typed.value;
    if (n->whole)
      *value = roundf(*value);
  }

  draw_box(x, y, w, h, over, held);
  /* Within limits it reads as a slider, filled up to its value. */
  if (n->bounded && n->high > n->low && n->high - n->low <= 1000.0f) {
    const float share = clampf((*value - n->low) / (n->high - n->low), 0.0f, 1.0f);
    if (share * w >= 3.0f)
      ed_box(x + 1.0f, y + 1.0f, share * w - 2.0f, h - 2.0f, 4.0f,
             ed_alpha(CT.accent, held ? 0.6f : over ? 0.44f : 0.32f));
  }
  if (n->stripe)
    ed_box(x + 3.0f, y + 4.0f, 3.0f, h - 8.0f, 1.5f, *n->stripe);
  const float left = n->stripe ? 9.0f : 6.0f;
  char shown[32];
  format_number(shown, sizeof(shown), *value, n->whole, w - left - 6.0f);
  text(editor.font, shown,
       x + w - 6.0f - measure_text_width(editor.font, shown, 1.0f),
       ed_baseline(y, h), n->locked ? CT.text_dim : CT.text);
  if (over && !held)
    ed_tooltip("Drag to change, twice to type", NULL, x + w * 0.5f, y - 8.0f);
  return *value != before;
}

bool field_float(float cx, float row, float col2_x, float cw, const char *label,
                 float *val, float speed, bool clamp_val, float min_v,
                 float max_v, int32_t icon_id) {
  if (!editor.font)
    return false;
  const Number n = {.speed = speed, .bounded = clamp_val, .low = min_v,
                    .high = max_v, .locked = icon_id >= 0};
  const float y = box_bottom(row), w = cx + cw - col2_x;
  draw_label(cx, row, col2_x, label,
             ed_ui_active_id == val || can_press(col2_x, y, w, box_height()),
             n.locked);
  return number_cell(val, col2_x, y, w, label, val, &n);
}

bool field_int(float cx, float row, float col2_x, float cw, const char *label,
               int *val, int min_v, int max_v, int32_t icon_id) {
  if (!editor.font)
    return false;
  const Number n = {.speed = 0.15f, .bounded = true, .low = (float)min_v,
                    .high = (float)max_v, .whole = true, .locked = icon_id >= 0};
  const float y = box_bottom(row), w = cx + cw - col2_x;
  float value = (float)*val;
  draw_label(cx, row, col2_x, label,
             ed_ui_active_id == val || can_press(col2_x, y, w, box_height()),
             n.locked);
  if (!number_cell(val, col2_x, y, w, label, &value, &n))
    return false;
  *val = (int)value;
  return true;
}

/* While an axis is dragged, a line through the object shows where it goes. */
static void draw_axis_guide(int axis) {
  vec3 from = {0.0f, 0.0f, 0.0f}, to;
  const int picked = editor.inspector.selected_mesh_index;
  if (picked >= 0 && picked < (int)scene->meshes.count)
    glm_vec3_copy(scene->meshes.items[picked].model[3], from);
  glm_vec3_copy(from, to);
  from[axis] -= 10000.0f;
  to[axis] += 10000.0f;
  line_set_width(2.0f);
  line(from, to, axis == 0 ? CT.x_bright : axis == 1 ? CT.y_bright : CT.z_bright);
}

bool field_vec3(float cx, float row, float col2_x, float cw, const char *label,
                float *v, const char *unit, float speed, int32_t icon_id) {
  (void)unit; /* the labels say enough, and the digits need the room */
  if (!editor.font)
    return false;
  const Color axes[3] = {CT.x, CT.y, CT.z};
  const float gap = 4.0f, y = box_bottom(row);
  const float w = (cx + cw - col2_x - 2.0f * gap) / 3.0f;
  draw_label(cx, row, col2_x, label,
             can_press(col2_x, y, cx + cw - col2_x, box_height()), icon_id >= 0);
  bool changed = false;
  for (int i = 0; i < 3; ++i) {
    const Number n = {.speed = speed, .locked = icon_id >= 0, .stripe = &axes[i]};
    char name[64];
    snprintf(name, sizeof(name), "%s %c", label, "XYZ"[i]);
    changed |= number_cell(&v[i], col2_x + (float)i * (w + gap), y, w, name,
                           &v[i], &n);
    if (!n.locked && ed_ui_active_id == &v[i])
      draw_axis_guide(i);
  }
  return changed;
}

bool field_vec3_expanded(float cx, float *row, float col2_x, float cw,
                         const char *label, float *v, float speed) {
  const bool changed =
      field_vec3(cx, *row, cx + fminf(col2_x - cx, 90.0f), cw, label, v, NULL,
                 speed, -1);
  *row -= box_height() + 8.0f;
  return changed;
}

/// Colours

static const float *s_swatch_changed;

static void swatch_picked(float r, float g, float b, float a, void *target) {
  (void)r, (void)g, (void)b, (void)a; /* the picker already wrote them */
  s_swatch_changed = target;
}

bool field_color_pending(const float *color) {
  return s_swatch_changed == color ||
         (ed_color_picker.visible && ed_color_picker.target_color == color);
}

/* The colour itself, and its code: easier to compare than three numbers. */
static bool swatch(float x, float y, float w, const float *rgb, bool locked) {
  const float h = box_height();
  const float peak = fmaxf(1.0f, fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])));
  const Color shown = {rgb[0] / peak, rgb[1] / peak, rgb[2] / peak, 1.0f};
  const bool over = !locked && can_press(x, y, w, h);
  draw_box(x, y, w, h, over, false);
  ed_frame(x + 3.0f, y + 3.0f, 34.0f, h - 6.0f, 3.0f,
           ed_mix(shown, CT.text, 0.25f), shown);
  char code[32];
  int c[3];
  for (int i = 0; i < 3; ++i) { /* as it looks, the way others write it */
    const float v = rgb[i] / peak;
    c[i] = (int)lroundf(255.0f * (v <= 0.0031308f
                                      ? 12.92f * v
                                      : 1.055f * powf(v, 1.0f / 2.4f) - 0.055f));
  }
  if (peak > 1.0f)
    snprintf(code, sizeof(code), "#%02X%02X%02X x%.1f", c[0], c[1], c[2],
             (double)peak);
  else
    snprintf(code, sizeof(code), "#%02X%02X%02X", c[0], c[1], c[2]);
  (void)ed_text_fit(code, x + 46.0f, ed_baseline(y, h), w - 52.0f,
                    locked ? CT.text_dim : CT.text);
  return over && ed_ui_mclicked;
}

bool field_vec4_color(float cx, float row, float col2_x, float cw,
                      const char *label, float *c, int32_t icon_id) {
  if (!editor.font)
    return false;
  const float y = box_bottom(row), w = cx + cw - col2_x;
  draw_label(cx, row, col2_x, label, can_press(col2_x, y, w, box_height()),
             icon_id >= 0);
  if (swatch(col2_x, y, w, c, icon_id >= 0))
    colorpicker_open(&ed_color_picker, col2_x - 10.0f,
                     (float)context.drawExtent.height - y - box_height() * 0.5f,
                     c, c, swatch_picked, c);
  if (s_swatch_changed != c)
    return false;
  s_swatch_changed = NULL;
  return true;
}

/// Switches

static Switch *find_switch(const void *id, bool on) {
  for (size_t i = 0; i < sizeof(s_switches) / sizeof(s_switches[0]); ++i) {
    if (s_switches[i].id == id)
      return &s_switches[i];
    if (!s_switches[i].id) {
      s_switches[i] = (Switch){.id = id, .t = on ? 1.0f : 0.0f};
      return &s_switches[i];
    }
  }
  return NULL;
}

static bool draw_switch(float cx, float row, float col2_x, const char *label,
                        bool *val, bool locked) {
  Switch *s = find_switch(val, *val);
  float slip = 0.0f;
  if (s && s->shake > 0.0f) {
    s->shake = fmaxf(0.0f, s->shake - ed_ui_dt * 5.0f);
    slip = sinf(s->shake * 28.0f) * 5.0f * s->shake;
  }
  const float w = 36.0f, h = 18.0f, x = col2_x, y = row + 2.0f - h * 0.5f;
  /* The label belongs to the switch, so it answers too. */
  const bool over = can_press(cx, box_bottom(row), x + w - cx, box_height());
  draw_label(cx + slip, row, col2_x + slip, label, over, locked);
  bool changed = false;
  if (over && ed_ui_mclicked) {
    if (locked && s)
      s->shake = 1.0f;
    else if (!locked) {
      *val = !*val;
      changed = true;
    }
  }
  const float goal = *val ? 1.0f : 0.0f;
  float at = goal;
  if (s) {
    s->velocity += ((goal - s->t) * 600.0f - s->velocity * 34.0f) * ed_ui_dt;
    s->t += s->velocity * ed_ui_dt;
    if (!isfinite(s->t) || fabsf(s->t - goal) > 1.5f)
      s->t = goal, s->velocity = 0.0f;
    at = s->t;
  }
  Color track = ed_mix(ed_mix(CT.bg_deep, CT.border, 0.7f), CT.accent, at);
  if (over && !locked)
    track = ed_mix(track, CT.text, 0.12f);
  if (locked)
    track.a = 0.5f;
  ed_box(x, y, w, h, h * 0.5f, track);
  const float thumb = h - 6.0f;
  ed_box(x + 3.0f + (w - 6.0f - thumb) * clampf(at, -0.05f, 1.05f), y + 3.0f,
         thumb, thumb, thumb * 0.5f, locked ? CT.text_dim : CT.text);
  return changed;
}

bool field_toggle(float cx, float row, float col2_x, float cw,
                  const char *label, bool *val, int32_t icon_id) {
  (void)cw;
  return editor.font && draw_switch(cx, row, col2_x, label, val, icon_id >= 0);
}

void field_toggle_locked(float cx, float row, float col2_x, float cw,
                         const char *label, bool *val) {
  (void)cw;
  if (editor.font)
    (void)draw_switch(cx, row, col2_x, label, val, true);
}

/// Choices

bool field_dropdown(float cx, float row, float col2_x, float cw,
                    const char *label, int *val, const char **options,
                    const ObsIcon *icons, int count) {
  if (!editor.font || count <= 0)
    return false;
  const float x = col2_x, y = box_bottom(row), w = cx + cw - x, h = box_height();
  const bool open = ed_popup_is_open(val), over = can_press(x, y, w, h);
  const int now = *val >= 0 && *val < count ? *val : 0;
  draw_label(cx, row, col2_x, label, over || open, false);
  draw_box(x, y, w, h, over, open);
  float at = x + 8.0f;
  if (icons && icons[now]) {
    obs_icon_draw(icons[now], at, y + (h - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE,
                  CT.text_dim);
    at += OBS_ICON_SIZE + 5.0f;
  }
  (void)ed_text_fit(options[now], at, ed_baseline(y, h), x + w - at - 26.0f,
                    CT.text);
  obs_icon_draw(OBS_ICON_CHEVRON_DOWN, x + w - 22.0f,
                y + (h - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE,
                over || open ? CT.text : CT.text_dim);
  if (over && ed_ui_mclicked)
    ed_popup_open(val, x, y, w, h, options, icons, count, now);
  int picked;
  if (!ed_popup_take(val, &picked) || picked == *val)
    return false;
  *val = picked;
  return true;
}

/// Text and sections

void field_text(float cx, float row, float col2_x, float cw, const char *label,
                const char *value, int32_t icon_id) {
  if (!editor.font)
    return;
  draw_label(cx, row, col2_x, label, false, icon_id >= 0);
  (void)ed_text_fit(value, col2_x + 2.0f, row, cx + cw - col2_x - 2.0f, CT.text);
}

bool begin_section(const char *label, bool *is_open, float cx, float *row,
                   float cw, float lh) {
  const float x = cx - 6.0f, w = cw + 12.0f;
  const float y = *row + 2.0f - ED_BAR_H * 0.5f;
  const bool over = can_press(x, y, w, ED_BAR_H);
  if (over && ed_ui_mclicked)
    *is_open = !*is_open;
  ed_box(x, y, w, ED_BAR_H, ED_RADIUS,
         over ? ed_mix(CT.bg_alt, CT.border, 0.45f) : CT.bg_alt);
  obs_icon_draw(*is_open ? OBS_ICON_CHEVRON_DOWN : OBS_ICON_CHEVRON_RIGHT,
                x + 5.0f, y + (ED_BAR_H - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE,
                over ? CT.text : CT.text_dim);
  (void)ed_text_fit(label, x + 27.0f, ed_baseline(y, ED_BAR_H), w - 34.0f, CT.text);
  *row -= lh + 11.0f;
  return *is_open;
}
