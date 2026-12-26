/// panel_dock — the panels as one: their edges, what is open together, and how it was left
#include "panel_dock.h"
#include "../monad/ui_api.h"
#include "add_menu.h"
#include "animation_editor.h"
#include "cue.h"
#include "editor_internal.h"
#include "text_editor.h"
#include <errno.h>
#include <sys/stat.h>

#define REACH 5.0f        /* pixels to both sides of an edge */
#define PICTURE 320.0f    /* never less than this between the panels */
#define SLIDE_SECONDS 0.24f
#define SETTLE_SECONDS 1.0f

/// State

static struct {
  int hover, held;       /* a PanelSide, or -1 */
  float from, at;        /* width and pointer when it was taken */
  float glow[PANEL_COUNT];
  double pressed;
  int pressed_side;
  bool open[PANEL_COUNT]; /* before nothing but the picture was left */
  bool picture;
  /* layout */
  bool loaded;
  char tab[64];          /* to show once it is defined */
  float settle;          /* seconds until it is written; 0 for nothing new */
  unsigned kept;         /* what was written last */
} s = {.hover = -1, .held = -1};

static float first_width(PanelSide side) { return side == PANEL_LEFT ? 320.0f : 420.0f; }

/// Edges

static float widest(PanelSide side) {
  const PanelSide other = side == PANEL_LEFT ? PANEL_RIGHT : PANEL_LEFT;
  const float taken = editor.panels[other].open ? editor.panels[other].size : 0.0f;
  return fmaxf((float)context.drawExtent.width - taken - PICTURE, editor.panels[side].min_size);
}
static void set_width(PanelSide side, float width) {
  Panel *p = &editor.panels[side];
  p->size = roundf(clampf(width, p->min_size, widest(side)));
}

static int edge_at(double x, double y) {
  static const PanelSide sides[] = {PANEL_LEFT, PANEL_RIGHT};
  for (int i = 0; i < 2; ++i) {
    Panel *p = &editor.panels[sides[i]];
    if (!p->open || p->t < 0.98f)
      continue;
    float px, py, pw, ph;
    panel_get_rect(p, &px, &py, &pw, &ph);
    const float edge = sides[i] == PANEL_LEFT ? px + pw : px;
    if (fabs(x - edge) <= REACH && y >= py && y <= py + ph)
      return sides[i];
  }
  return -1;
}
/* The one at the bottom lies over the others. */
static bool covered(void) {
  Panel *p = &editor.panels[PANEL_BOTTOM];
  float x, y, w, h;
  panel_get_rect(p, &x, &y, &w, &h);
  return (p->t > 0.01f && ui_hovered(x, y, w, h)) || vertico.is_active || add_menu_is_open() || ed_popup_is_open(NULL);
}

bool panel_dock_holds(void) { return s.held >= 0 || s.hover >= 0; }

bool panel_dock_press(void) {
  const int side = ed_ui_active_id || covered() ? -1 : edge_at(ed_ui_mx, ed_ui_my);
  if (side < 0)
    return false;
  const double now = glfwGetTime();
  if (side == s.pressed_side && now - s.pressed < 0.35) {
    set_width((PanelSide)side, first_width((PanelSide)side));
    s.pressed = 0.0;
    obs_cue_play(OBS_CUE_SEAT, obs_cue_note(4), 0.6f, NULL);
    return true;
  }
  s.pressed = now;
  s.pressed_side = side;
  s.held = side;
  s.from = editor.panels[side].size;
  s.at = (float)ed_ui_mx;
  ed_ui_active_id = &s.held;
  ed_ui_mdown = true;
  return true;
}

static void show_hand(bool wide) {
  static GLFWcursor *hand;
  static bool shown;
  if (!context.window || wide == shown)
    return;
  if (!hand)
    hand = glfwCreateStandardCursor(GLFW_RESIZE_EW_CURSOR);
  glfwSetCursor(context.window, wide ? hand : NULL);
  shown = wide;
}

static void keep_layout(float dt);

void panel_dock_step(float dt) {
  if (s.held >= 0) {
    if (ed_ui_active_id != &s.held || !editor.panels[s.held].open) {
      s.held = -1;
    } else {
      const float by = (float)ed_ui_mx - s.at;
      set_width((PanelSide)s.held, s.from + (s.held == PANEL_LEFT ? by : -by));
    }
  }
  s.hover = s.held >= 0 ? s.held : ed_ui_active_id || covered() ? -1 : edge_at(ed_ui_mx, ed_ui_my);
  show_hand(s.hover >= 0);
  for (int i = 0; i < PANEL_COUNT; ++i) {
    s.glow[i] += ((i == s.hover ? 1.0f : 0.0f) - s.glow[i]) * (1.0f - expf(-dt * 16.0f));
    Panel *p = &editor.panels[i];
    /* In a time of its own, so that it arrives instead of crawling. */
    const float by = dt / SLIDE_SECONDS;
    p->t = p->t < p->target_t ? fminf(p->t + by, p->target_t) : fmaxf(p->t - by, p->target_t);
  }
  /* A smaller window leaves less for them. */
  for (int i = 0; i < 2 && s.held < 0; ++i) {
    const PanelSide side = i ? PANEL_RIGHT : PANEL_LEFT;
    if (editor.panels[side].open && editor.panels[side].size > widest(side))
      set_width(side, editor.panels[side].size);
  }
  if (s.picture && (editor.panels[PANEL_LEFT].open || editor.panels[PANEL_RIGHT].open || editor.panels[PANEL_BOTTOM].open))
    s.picture = false; /* asked for one: then the bar is wanted too */
  keep_layout(dt);
}

void panel_dock_render(void) {
  for (int i = 0; i < 2; ++i) {
    const PanelSide side = i ? PANEL_RIGHT : PANEL_LEFT;
    if (s.glow[side] < 0.01f || editor.panels[side].t < 0.01f)
      continue;
    float x, y, w, h;
    panel_get_rect(&editor.panels[side], &x, &y, &w, &h);
    const float edge = side == PANEL_LEFT ? x + w : x, g = s.glow[side];
    quad2D((vec2){edge - 1.0f, y}, (vec2){2.0f, h}, ed_alpha(CT.accent, 0.8f * g));
    ed_box(edge - 3.0f, y + h * 0.5f - 24.0f * g, 6.0f, 48.0f * g, 3.0f, ed_alpha(CT.accent, g)); /* a grip */
  }
}

/// What is open

static bool files_shown(void) { return editor.panels[PANEL_RIGHT].open && !editor.fs_collapsed; }

static void show_files(bool shown) {
  if (editor.fs_collapsed == shown) { /* its way in and out is the one of a double click */
    const float height = (float)context.drawExtent.height - TITLE_H - PAD;
    editor.fs_collapsed = !shown;
    if (!shown)
      editor.fs_split_saved = editor.inspector_fs_split;
    editor.fs_split_start = editor.inspector_fs_split;
    editor.fs_split_target = !shown ? 1.0f - TITLE_H / height : editor.fs_split_saved > 0.0f ? editor.fs_split_saved : 0.5f;
    editor.fs_anim_t = 0.0f;
  }
}

static bool text_shown(void) { return editor.panels[PANEL_BOTTOM].open; }

static void close_bottom(void) {
  if (g_anim_editor.visible)
    anim_editor_close();
  else
    text_editor_close();
  editor_close_panel(PANEL_BOTTOM);
}

static bool only_picture(void) {
  if (s.picture) {
    s.picture = false;
    if (s.open[PANEL_LEFT])
      editor_open_panel(PANEL_LEFT);
    if (s.open[PANEL_RIGHT])
      editor_open_panel(PANEL_RIGHT);
    if (s.open[PANEL_BOTTOM])
      (void)text_editor_again();
    return true;
  }
  for (int i = 0; i < PANEL_COUNT; ++i)
    s.open[i] = editor.panels[i].open;
  editor_close_panel(PANEL_LEFT);
  editor_close_panel(PANEL_RIGHT);
  if (editor.panels[PANEL_RIGHT].open) /* something in there cannot be let go of */
    return false;
  if (text_shown())
    close_bottom();
  s.picture = true;
  return true;
}

bool panel_dock_toggle(PanelDockPart part) {
  bool ok = true;
  switch (part) {
  case PANEL_DOCK_FILES:
    if (files_shown()) {
      show_files(false);
    } else {
      show_files(true);
      editor_open_panel(PANEL_RIGHT);
    }
    break;
  case PANEL_DOCK_TEXT:
    if (text_shown()) {
      close_bottom();
    } else if (!text_editor_again()) {
      message(MSG_INFO, "Open a file first: they are on the right");
      show_files(true);
      editor_open_panel(PANEL_RIGHT);
    }
    break;
  case PANEL_DOCK_PICTURE:
    ok = only_picture();
    break;
  default:
    return false;
  }
  if (ok)
    obs_cue_play(panel_dock_shows(part) ? OBS_CUE_ON : OBS_CUE_OFF, obs_cue_note(4 + (int)part), 0.35f, NULL);
  return ok;
}
bool panel_dock_shows(PanelDockPart part) {
  return part == PANEL_DOCK_FILES ? files_shown() : part == PANEL_DOCK_TEXT ? text_shown() : part == PANEL_DOCK_PICTURE && s.picture;
}
PanelDockPart panel_dock_part(const char *name) {
  static const char *const names[PANEL_DOCK_COUNT] = {"files", "text", "picture"};
  int i = 0;
  while (i < PANEL_DOCK_COUNT && strcmp(names[i], name))
    ++i;
  return (PanelDockPart)i;
}

/// How it was left

static const char *layout_path(void) {
  static char path[1024];
  const char *override = getenv("OBSIDIAN_LAYOUT"), *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
  int length = -1;
  if (override && *override)
    length = snprintf(path, sizeof(path), "%s", override);
  else if (!context.window || glfwGetPlatform() == GLFW_PLATFORM_NULL)
    return NULL;
  else if (config && config[0] == '/')
    length = snprintf(path, sizeof(path), "%s/obsidian/layout", config);
  else if (home && *home)
    length = snprintf(path, sizeof(path), "%s/.config/obsidian/layout", home);
  return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

static int describe(char *text, size_t size) {
  /* Nothing but the picture is a mood, not a layout. */
  const bool left = s.picture ? s.open[PANEL_LEFT] : editor.panels[PANEL_LEFT].open;
  const bool right = s.picture ? s.open[PANEL_RIGHT] : editor.panels[PANEL_RIGHT].open;
  const size_t shown = obs_monad_ui_panel_shown();
  const char *tab = s.tab[0] ? s.tab : shown < obs_monad_ui_panel_count() ? obs_monad_ui_panel_name(shown) : "";
  return snprintf(text, size, "left %d %.0f\nright %d %.0f\nfiles %d %.3f\ntab %s\n", left, (double)editor.panels[PANEL_LEFT].size, right,
                  (double)editor.panels[PANEL_RIGHT].size, !editor.fs_collapsed,
                  (double)(editor.fs_collapsed ? editor.fs_split_saved : editor.fs_split_target), tab);
}

bool panel_dock_save(const char *path) {
  char next[1100], text[256];
  const int length = describe(text, sizeof(text));
  if (!path || length <= 0 || length >= (int)sizeof(text) || snprintf(next, sizeof(next), "%s.new", path) >= (int)sizeof(next))
    return false;
  for (char *slash = next + 1; (slash = strchr(slash, '/')); ++slash) {
    *slash = 0;
    const bool made = mkdir(next, 0755) == 0 || errno == EEXIST;
    *slash = '/';
    if (!made)
      return false;
  }
  FILE *f = fopen(next, "w");
  if (!f)
    return false;
  const bool wrote = fwrite(text, 1, (size_t)length, f) == (size_t)length;
  return fclose(f) == 0 && wrote && rename(next, path) == 0;
}

bool panel_dock_load(const char *path) {
  FILE *f = path ? fopen(path, "r") : NULL;
  if (!f)
    return false;
  int left, right, files;
  float left_size, right_size, split;
  char tab[64] = "";
  const bool ok = fscanf(f, "left %d %f right %d %f files %d %f tab %63[^\n]", &left, &left_size, &right, &right_size, &files, &split, tab) >= 6 &&
                  isfinite(left_size) && isfinite(right_size) && split >= 0.1f && split <= 1.0f;
  fclose(f);
  if (!ok)
    return false;
  editor.panels[PANEL_LEFT].size = clampf(left_size, editor.panels[PANEL_LEFT].min_size, 4096.0f);
  editor.panels[PANEL_RIGHT].size = clampf(right_size, editor.panels[PANEL_RIGHT].min_size, 4096.0f);
  (left ? editor_open_panel : editor_close_panel)(PANEL_LEFT);
  (right ? editor_open_panel : editor_close_panel)(PANEL_RIGHT);
  editor.fs_split_saved = split;
  editor.fs_collapsed = !files;
  editor.fs_split_target = editor.inspector_fs_split = files ? split : 1.0f - TITLE_H / fmaxf((float)context.drawExtent.height - TITLE_H - PAD, 100.0f);
  editor.fs_anim_t = 1.0f;
  snprintf(s.tab, sizeof(s.tab), "%s", tab);
  return true;
}

static unsigned mark(void) {
  char text[256];
  unsigned hash = 2166136261u;
  if (describe(text, sizeof(text)) > 0)
    for (const char *c = text; *c; ++c)
      hash = (hash ^ (unsigned char)*c) * 16777619u;
  return hash;
}

static void keep_layout(float dt) {
  const char *path = layout_path();
  if (!path)
    return;
  if (!s.loaded) {
    s.loaded = true;
    (void)panel_dock_load(path);
    s.kept = mark();
  }
  /* The panels are defined by Monad, a little later. */
  for (size_t i = 0; s.tab[0] && i < obs_monad_ui_panel_count(); ++i)
    if (!strcmp(obs_monad_ui_panel_name(i), s.tab)) {
      obs_monad_ui_panel_show(i);
      s.tab[0] = 0;
    }
  const unsigned now = mark();
  static unsigned seen;
  if (now == s.kept) {
    s.settle = 0.0f;
  } else if (now != seen || s.held >= 0) {
    s.settle = SETTLE_SECONDS;
  } else if ((s.settle -= dt) <= 0.0f) {
    (void)panel_dock_save(path); /* once: a full disk is not asked again and again */
    s.kept = now;
  }
  seen = now;
}
