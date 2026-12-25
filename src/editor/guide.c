/// guide — the things one does most, with the keys that do them now
#include "../monad/ui_api.h"
#include "bindings.h"
#include "editor_internal.h"

/// Panel

static bool s_shown;
static float s_t;

#define WIDTH 780.0f
#define HEIGHT 520.0f

void editor_guide_toggle(void) { s_shown = !s_shown; }
bool editor_guide_shown(void) { return s_shown; }

static void place(float *x, float *y, float *w, float *h) {
  const float sw = (float)context.drawExtent.width;
  const float sh = (float)context.drawExtent.height;
  *w = fminf(WIDTH, sw - 40.0f);
  *h = fminf(HEIGHT, sh - 40.0f);
  *x = roundf((sw - *w) * 0.5f);
  *y = roundf((sh - *h) * 0.5f);
}

bool editor_guide_contains(double x, double y) {
  float px, py, w, h;
  place(&px, &py, &w, &h);
  return s_shown && x >= px && x <= px + w && y >= py && y <= py + h;
}

/* A command stands for the key that runs it now; anything else is as it is. */
static const char *key_of(const char *how) {
  const char *key = ed_command_key(how);
  for (size_t i = 0; !key && i < obs_monad_interactive_command_count(); ++i)
    if (strcmp(obs_monad_interactive_command_at(i)->name, how) == 0)
      key = "M-x"; /* there, but on no key */
  return key ? key : how;
}

static float draw_group(const ObsGuideGroup *group, float x, float y, float w) {
  obs_icon_draw(group->icon, x, y - 7.0f, OBS_ICON_SIZE, CT.accent);
  text(editor.font, group->title, x + 26.0f, y, CT.text);
  y -= 30.0f;
  for (size_t i = 0; i < group->count; ++i, y -= 26.0f) {
    const char *key = key_of(group->text[2 * i + 1]);
    const float cap = measure_text_width(editor.font, key, 1.0f) + 12.0f;
    (void)ed_text_fit(group->text[2 * i], x + 26.0f, y, w - cap - 40.0f, CT.text_dim);
    (void)ed_key_cap(key, x + w - cap, y - 8.0f);
  }
  return y - 12.0f;
}

void editor_guide_render(void) {
  s_t = clampf(s_t + (s_shown ? 6.0f : -8.0f) * ed_ui_dt, 0.0f, 1.0f);
  const ObsGuide *guide = obs_monad_ui_guide();
  if (!s_shown || !editor.font || !guide)
    return;
  float x, y, w, h;
  place(&x, &y, &w, &h);
  y -= (1.0f - ease_cubic_out(s_t)) * 24.0f;
  obs_scroll_surface(x, y, w, h, NULL);
  ed_shadow(x, y, w, h, 10.0f);
  ed_frame(x, y, w, h, 10.0f, ed_line_color(), CT.bg);
  const float top = y + h - 24.0f;
  text(editor.font, "Getting around", x + 24.0f, top, CT.text);
  if (ed_icon_button(OBS_ICON_CLOSE, x + w - 40.0f, y + h - 40.0f, 28.0f, false,
                     NULL, NULL))
    s_shown = false;
  quad2D((vec2){x + 24.0f, top - 18.0f}, (vec2){w - 48.0f, 1.0f},
         ed_line_color());
  const float column = (w - 48.0f - 36.0f) * 0.5f;
  float left = top - 44.0f, right = left;
  for (size_t i = 0; i < guide->count; ++i) {
    float *at = i % 2 ? &right : &left;
    *at = draw_group(&guide->items[i], x + 24.0f + (float)(i % 2) * (column + 36.0f),
                     *at, column);
  }
  /* A press anywhere else puts it away. */
  if (ed_ui_mclicked && !ui_hovered(x, y, w, h))
    s_shown = false;
  else if (ed_ui_mclicked)
    ed_ui_mclicked = false;
}
