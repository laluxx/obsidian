/// panels — the four sliding panels
#include "editor_internal.h"
#include "add_menu.h"
#include "../monad/ui_api.h"
#include "animation_editor.h"
#include "sdf_property_bridge.h"

/// State

#define PANEL_RADIUS 8.0f // Corner radius of panels

/// Implementation

void editor_get_safe_area(float *out_min_x, float *out_min_y,
                                 float *out_max_x, float *out_max_y) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;

  float min_x = 5.0f;
  float min_y = 5.0f;
  float max_x = sw - 5.0f;
  float max_y = sh - 5.0f;
  float px, py, pw, ph;

  panel_get_rect(&editor.panels[PANEL_LEFT], &px, &py, &pw, &ph);
  if (px + pw + 5.0f > min_x)
    min_x = px + pw + 5.0f;

  panel_get_rect(&editor.panels[PANEL_RIGHT], &px, &py, &pw, &ph);
  if (px - 5.0f < max_x)
    max_x = px - 5.0f;

  panel_get_rect(&editor.panels[PANEL_BOTTOM], &px, &py, &pw, &ph);
  if (py + ph + 5.0f > min_y)
    min_y = py + ph + 5.0f;

  panel_get_rect(&editor.panels[PANEL_TOP], &px, &py, &pw, &ph);
  if (py - 5.0f < max_y)
    max_y = py - 5.0f;

  *out_min_x = min_x;
  *out_min_y = min_y;
  *out_max_x = max_x;
  *out_max_y = max_y;
}

//
//  Coordinate system: (0,0) bottom-left, Y grows up.
//  Panels slide in from their respective edges.
//
//  eased t=0 → fully off-screen
//  eased t=1 → fully on-screen, flush with the viewport edge
//
static float panel_eased(Panel *p) {
  EaseFn fn = p->ease_fn ? p->ease_fn : ease_quart_out;
  return fn(clampf(p->t, 0.0f, 1.0f));
}

void panel_get_rect(Panel *p, float *out_x, float *out_y, float *out_w,
                           float *out_h) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;
  float et = panel_eased(p);

  switch (p->side) {

  case PANEL_BOTTOM: {
    // Centered, width mirrors the Vertico top panel.
    // Slides up from below the screen.
    float h = p->size;
    float w = sw * 0.45f;
    if (g_anim_editor.visible)
      w = (sw * 0.85f) -
          30.0f; // Animation editor gets a slightly less wide panel
    if (w < 450.0f)
      w = 450.0f;
    if (w > sw - 40.0f)
      w = sw - 40.0f;
    *out_x = (sw - w) * 0.5f;
    *out_w = w;
    *out_h = h;
    *out_y = lerpf(-h, 0.0f, et);
    break;
  }

  case PANEL_TOP: {
    float h = p->size;
    float max_w = sw - 40.0f;
    float w = vertico.width;
    if (w < 1.0f)
      w = 640.0f;
    if (w > max_w)
      w = max_w;
    *out_x = (sw - w) * 0.5f; // Centered
    *out_w = w;
    *out_h = h;
    *out_y = vertico.top ? lerpf(sh, sh - h, et) : lerpf(-h, 0.0f, et);
    break;
  }

  case PANEL_RIGHT: {
    // Slides in from the right edge.
    // When t=1: x = sw - size.
    // When t=0: x = sw (completely off-screen right).
    float w = p->size;
    *out_y = 0.0f;
    *out_w = w;
    *out_h = sh;
    *out_x = lerpf(sw, sw - w, et);
    break;
  }

  case PANEL_LEFT: {
    // Slides in from the left edge.
    // When t=1: x = 0.
    // When t=0: x = -size (completely off-screen left).
    float w = p->size;
    *out_y = 0.0f;
    *out_w = w;
    *out_h = sh;
    *out_x = lerpf(-w, 0.0f, et);
    break;
  }

  default:
    *out_x = *out_y = *out_w = *out_h = 0.0f;
    break;
  }
}

static inline void panel_get_radii(const Panel *panel, vec4 radii) {
  PanelSide side = panel->side;
  if (side == PANEL_TOP && !vertico.top)
    side = PANEL_BOTTOM;
  radii[0] = radii[1] = radii[2] = radii[3] = 0.0f;
  switch (side) {
  case PANEL_BOTTOM:
    radii[0] = radii[1] = PANEL_RADIUS;
    break;
  case PANEL_TOP:
    radii[2] = radii[3] = PANEL_RADIUS;
    break;
  case PANEL_LEFT:
    radii[1] = radii[2] = PANEL_RADIUS;
    break;
  case PANEL_RIGHT:
    radii[0] = radii[3] = PANEL_RADIUS;
    break;
  default:
    break;
  }
}

void panel_draw_bg(Panel *p, float x, float y, float w, float h) {
  vec4 radii;
  panel_get_radii(p, radii);
  if (p->side == PANEL_TOP || p->side == PANEL_BOTTOM)
    ed_shadow(x, y, w, h, PANEL_RADIUS);
  exQuad2D((vec2){x, y}, (vec2){w, h}, radii, 1.0f, ed_line_color(), CT.bg);

  if (p->side == PANEL_TOP) {
    float title_y = vertico.top ? y : y + h - TITLE_H;
    exQuad2D((vec2){x, title_y}, (vec2){w, TITLE_H},
             (vec4){radii[0], radii[1], radii[2], radii[3]}, 0.0f, CT.bg_alt,
             CT.bg_alt);
  }
}

void panel_draw_titlebar(Panel *p, float x, float y, float w, float h) {
  vec4 radii;
  panel_get_radii(p, radii);
  float tx = x + PAD;
  float ty;

  switch (p->side) {
  case PANEL_TOP:
    ty = vertico.top ? y + TITLE_H * 0.5f : y + h - TITLE_H * 0.5f;
    break;
  default:
    exQuad2D((vec2){x, y + h - TITLE_H}, (vec2){w, TITLE_H},
             (vec4){radii[0], radii[1], 0.0f, 0.0f}, 0.0f, CT.bg_alt,
             CT.bg_alt);
    ty = y + h - TITLE_H * 0.5f;
    break;
  }

  if (p->side == PANEL_BOTTOM && p->t > 0.0f) {
    if (g_anim_editor.visible) {
      extern void anim_editor_draw_titlebar(float x, float y, float w, float h,
                                            float mx, float my);
      anim_editor_draw_titlebar(x, y + h - TITLE_H, w, TITLE_H, (float)ed_ui_mx,
                                (float)ed_ui_my);
    } else {
      extern void text_editor_draw_titlebar(float x, float y, float w, float h,
                                            float mx, float my);
      text_editor_draw_titlebar(x, y + h - TITLE_H, w, TITLE_H, (float)ed_ui_mx,
                                (float)ed_ui_my);
    }
  } else if (p->side == PANEL_RIGHT) {
    /* The one shown says its name; the others are a picture and a tip. */
    const float bar = y + h - TITLE_H;
    tx = x + 6.0f;
    for (size_t i = 0; i < obs_monad_ui_panel_count(); ++i) {
      const char *name = obs_monad_ui_panel_name(i);
      const bool shown = obs_monad_ui_panel_shown() == i;
      const float tab_w =
          shown ? measure_text_width(editor.font, name, 1.0f) + 44.0f : 34.0f;
      const bool over = ui_hovered(tx, bar, tab_w, TITLE_H) && !ed_ui_active_id;
      if (shown || over)
        ed_box(tx, bar + 3.0f, tab_w, TITLE_H - 6.0f, ED_RADIUS,
               shown ? CT.bg_deep : ed_alpha(CT.text, 0.05f));
      obs_icon_draw(obs_monad_ui_panel_icon(i), tx + 8.0f, bar + 7.0f,
                    OBS_ICON_SIZE, shown  ? CT.accent
                                   : over ? CT.text
                                          : CT.text_dim);
      if (shown)
        text(editor.font, name, tx + 33.0f, ed_baseline(bar, TITLE_H), CT.text);
      else if (over)
        ed_tooltip(name, NULL, tx + tab_w * 0.5f, bar - 6.0f);
      if (over && ed_ui_mclicked)
        obs_monad_ui_panel_show(i);
      tx += tab_w + 4.0f;
    }
    if (ed_icon_button(OBS_ICON_CLOSE, x + w - 32.0f, bar + 3.0f, 26.0f, false,
                       "Close", "editor-toggle-inspector-command"))
      editor_close_panel(PANEL_RIGHT);
  } else if (p->side == PANEL_LEFT) {
    const float bar = y + h - TITLE_H;
    obs_icon_draw(OBS_ICON_SCENE, tx, bar + 7.0f, OBS_ICON_SIZE, CT.accent);
    text(editor.font, "Scene", tx + 26.0f, ed_baseline(bar, TITLE_H), CT.text);
    if (ed_icon_button(OBS_ICON_CLOSE, x + w - 32.0f, bar + 3.0f, 26.0f, false,
                       "Close", "editor-toggle-hierarchy-command"))
      editor_close_panel(PANEL_LEFT);
    if (ed_icon_button(OBS_ICON_PLUS, x + w - 60.0f, bar + 3.0f, 26.0f, false,
                       "Add something", "editor-open-add-menu-command"))
      add_menu_open(ed_ui_mx, (double)context.drawExtent.height - bar);
  } else if (p->title && p->title[0] != '\0') {
    text(editor.font, p->title, tx, ty, CT.text);
  }
}

//  Content area helper: shifts area depending on titlebar location
void content_area(Panel *p, float px, float py, float pw, float ph,
                         float *cx, float *cy, float *cw, float *ch) {
  *cx = px + PAD;
  *cw = pw - 2.0f * PAD;
  switch (p->side) {
  case PANEL_BOTTOM:
  case PANEL_LEFT:
  case PANEL_RIGHT:
    *cy = py + PAD;
    *ch = ph - TITLE_H - PAD;
    break;
  case PANEL_TOP:
    *cy = vertico.top ? py + TITLE_H + PAD : py + PAD;
    *ch = ph - TITLE_H - PAD;
    break;
  default:
    *cy = py + PAD;
    *ch = ph - 2.0f * PAD;
    break;
  }
}

void editor_toggle_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  if (side == PANEL_RIGHT && p->open && obs_sdf_property_active()) {
    (void)editor_cancel_sdf_property_gesture();
    if (obs_sdf_property_active())
      return;
  }
  p->open = !p->open;
  p->target_t = p->open ? 1.0f : 0.0f;
}

void editor_open_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  p->open = true;
  p->target_t = 1.0f;
}

void editor_close_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  if (side == PANEL_RIGHT && obs_sdf_property_active()) {
    (void)editor_cancel_sdf_property_gesture();
    if (obs_sdf_property_active())
      return;
  }
  p->open = false;
  p->target_t = 0.0f;
}

bool editor_panel_is_open(PanelSide side) { return editor.panels[side].open; }

float editor_panel_visible_extent(PanelSide side) {
  if (side < 0 || side >= PANEL_COUNT)
    return 0.0f;
  Panel *panel = &editor.panels[side];
  float x, y, width, height;
  panel_get_rect(panel, &x, &y, &width, &height);
  (void)x;
  (void)y;
  (void)height;
  if (side == PANEL_RIGHT)
    return fmaxf(0.0f, fminf(width, (float)context.drawExtent.width - x));
  if (side == PANEL_LEFT)
    return fmaxf(0.0f, fminf(width, x + width));
  if (side == PANEL_TOP)
    return fmaxf(0.0f, fminf(height, (float)context.drawExtent.height - y));
  return fmaxf(0.0f, fminf(height, y + height));
}
