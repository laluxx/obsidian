/// look_cards — every look as a small live picture: in a panel, and along the bottom while playing
#include "look_cards.h"
#include "editor_internal.h"
#include "look.h"
#include "post.h"
#include "renderer.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// One picture

static void small_picture(int index, float x, float y, float w, float h, float corner, float alpha) {
  obs_look_want(index);
  Texture2D *all = obs_post_small_looks();
  if (!all)
    return;
  /* As much of it as the card has room for, from the middle. */
  const float shape = w / h, own = (float)OBS_LOOK_WIDTH / OBS_LOOK_HEIGHT;
  const float cw = shape < own ? OBS_LOOK_HEIGHT * shape : OBS_LOOK_WIDTH, ch = shape < own ? OBS_LOOK_HEIGHT : OBS_LOOK_WIDTH / shape;
  const float left = (float)(index % OBS_LOOK_COLUMNS * OBS_LOOK_WIDTH) + 0.5f * (OBS_LOOK_WIDTH - cw);
  const float top = (float)(index / OBS_LOOK_COLUMNS * OBS_LOOK_HEIGHT) + 0.5f * (OBS_LOOK_HEIGHT - ch);
  const float part[4] = {(left + 0.5f) / (float)all->width, (top + 0.5f) / (float)all->height, (left + cw - 0.5f) / (float)all->width,
                         (top + ch - 0.5f) / (float)all->height};
  texturePart2D((vec2){x, y}, (vec2){w, h}, all, part, corner, (Color){1, 1, 1, alpha});
}

bool look_card(Font *font, int index, float x, float y, float w, float h, bool pointed) {
  const ObsLookInfo *info = obs_look_info(index);
  if (!info)
    return false;
  const bool on = obs_look_current() == index;
  ed_frame(x, y, w, h, 8.0f, on ? CT.accent : pointed ? ed_mix(CT.border, CT.text, 0.35f) : ed_line_color(),
           on ? ed_mix(CT.bg_deep, CT.accent, 0.22f) : ed_mix(CT.bg_alt, CT.bg_deep, pointed ? 0.1f : 0.5f));
  const float edge = on ? 2.0f : 1.0f;
  small_picture(index, x + edge, y + LOOK_CARD_TEXT, w - 2.0f * edge, h - LOOK_CARD_TEXT - edge, 0.0f, 1.0f);
  const char key[2] = {info->key, 0};
  (void)ed_text_fit(info->name, x + 8.0f, ed_baseline(y, LOOK_CARD_TEXT), w - 34.0f, on || pointed ? CT.text : CT.text_dim);
  (void)ed_key_cap(key, x + w - 9.0f - measure_text_width(font, key, 1.0f) - 4.0f, ed_baseline(y, LOOK_CARD_TEXT));
  if (pointed)
    ed_tooltip(info->note, NULL, x + w * 0.5f, y - 4.0f);
  return pointed && ed_ui_mclicked;
}

/// While playing

static struct {
  bool held, chose;
  float held_for, shown, at, steps, linger;
} s = {.at = -1.0f};

void look_strip_hold(bool held, float wheel, char key, float dt) {
  if (held && !s.held) {
    s.held_for = 0.0f;
    s.chose = false;
    s.steps = 0.0f;
  }
  if (held) {
    s.held_for += dt;
    s.steps -= wheel;
    for (; fabsf(s.steps) >= 1.0f; s.steps -= copysignf(1.0f, s.steps)) {
      obs_look_step_by(s.steps > 0.0f ? 1 : -1);
      s.chose = true;
    }
    if (key && obs_look_of_key(key) >= 0) {
      obs_look_toggle(obs_look_of_key(key));
      s.chose = true;
    }
  } else if (s.held && !s.chose && s.held_for < 0.28f) {
    obs_look_again();
    s.linger = 1.1f; /* long enough to read what that was */
  }
  s.held = held;
  s.linger = fmaxf(s.linger - dt, 0.0f);
  const bool shows = (held && (s.held_for > 0.16f || s.chose)) || s.linger > 0.0f;
  s.shown += ((shows ? 1.0f : 0.0f) - s.shown) * (1.0f - expf(-dt * 13.0f));
  s.at += ((float)obs_look_current() - s.at) * (1.0f - expf(-dt * 12.0f));
}

void look_strip_draw(Font *font, float width, float height, float unit) {
  if (s.shown < 0.01f || !font)
    return;
  const float a = s.shown, w = 208.0f * unit, h = 117.0f * unit, gap = 16.0f * unit;
  const float line = (float)(font->ascent - font->descent), low = (54.0f - 70.0f * (1.0f - a)) * unit;
  const float tall = h + 3.2f * line + 56.0f * unit;
  exQuad2D((vec2){0, low - 40.0f * unit}, (vec2){width, tall}, (vec4){0, 0, 0, 0}, 0.0f, (Color){0, 0, 0, 0.55f * a}, (Color){0, 0, 0, 0.55f * a});
  (void)height;
  for (int i = -1; i < obs_look_count(); ++i) {
    const float off = (float)i - s.at, near = fmaxf(0.0f, 1.0f - fabsf(off)), size = 1.0f + 0.14f * near;
    const float x = 0.5f * width + off * (w + gap) - 0.5f * w * size, y = low + 0.35f * line - 0.5f * h * (size - 1.0f) + line;
    if (x > width || x + w * size < 0.0f)
      continue;
    const bool on = i == obs_look_current();
    const float bright = a * (on ? 1.0f : 0.62f);
    ed_box(x - 2.0f * unit, y - 2.0f * unit, w * size + 4.0f * unit, h * size + 4.0f * unit, 5.0f * unit,
           on ? (Color){1.0f, 0.62f, 0.18f, a} : (Color){1, 1, 1, 0.16f * a});
    const ObsLookInfo *info = obs_look_info(i);
    char name[64];
    if (info) {
      small_picture(i, x, y, w * size, h * size, 0.0f, bright);
      snprintf(name, sizeof(name), "%c   %s", info->key, info->name);
    } else {
      ed_box(x, y, w * size, h * size, 4.0f * unit, (Color){0.05f, 0.05f, 0.06f, bright});
      snprintf(name, sizeof(name), "As it is");
    }
    text(font, name, x + 0.5f * (w * size - measure_text_width(font, name, 1.0f)), low - 0.35f * line, (Color){1, 1, 1, bright});
  }
  const ObsLookInfo *now = obs_look_info(obs_look_current());
  const char *note = now ? now->note : "Hold P: scroll through the looks, or press a letter. A tap takes it off and on";
  text(font, note, 0.5f * (width - measure_text_width(font, note, 1.0f)), low + h + 1.95f * line + 12.0f * unit, (Color){1, 1, 1, 0.8f * a});
}

/// Your own

const char *look_keep_path(void) {
  static char path[1024];
  const char *override = getenv("OBSIDIAN_LOOKS"), *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
  int length = -1;
  if (override && *override)
    length = snprintf(path, sizeof(path), "%s", override);
  else if (config && config[0] == '/')
    length = snprintf(path, sizeof(path), "%s/obsidian/looks", config);
  else if (home && *home)
    length = snprintf(path, sizeof(path), "%s/.config/obsidian/looks", home);
  return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}
void look_keep_load(void) {
  static bool loaded;
  if (!loaded)
    (void)obs_look_load(look_keep_path());
  loaded = true;
}
bool look_keep(int slot) {
  look_keep_load();
  return obs_look_keep(slot) && obs_look_save(look_keep_path());
}
