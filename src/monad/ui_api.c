/// ui_api — the interface, open to Monad: panels, rows, toolbar and guide
//
// Rows are immediate: a panel is a procedure run every frame, each call draws
// one row and answers with the value as it is now. Nothing has to be kept in
// step, so a panel is as short as the list of what it shows.
#include "shatter.h"
#include "look.h"
#include "look_cards.h"
#include "panel_dock.h"
#include "wall_text.h"
#include "ui_api.h"
#include "add_menu.h"
#include "bindings.h"
#include "code_lens.h"
#include "debug_view.h"
#include "field_gpu.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "glass.h"
#include "world_shape.h"
#include "live_editor.h"
#include "live_eval.h"
#include "physics.h"
#include "properties.h"
#include "runtime.h"
#include "types.h"
#include "window.h"
#include <stdatomic.h>
#include <strings.h>

/// Values

typedef RuntimeValue *(*Host)(void *context, int argc, RuntimeValue **argv);

static float number_of(const RuntimeValue *v) {
  return v && v->type == RT_FLOAT ? (float)v->data.float_val
         : v && v->type == RT_INT ? (float)v->data.int_val
                                  : 0.0f;
}
static const char *string_of(const RuntimeValue *v) {
  return v && v->type == RT_STRING && v->data.string_val ? v->data.string_val : "";
}
static RuntimeList *list_of(const RuntimeValue *v) {
  return v && v->type == RT_LIST ? v->data.list_val : NULL;
}
static RuntimeValue *no(void) { return rt_value_bool(0); }
static RuntimeValue *yes(void) { return rt_value_bool(1); }

static RuntimeValue *complain(const char *what) {
  monad_live_evaluator_raise_language_error(what);
  return no();
}

/* Labels outlive the call that brought them: popups keep pointers. There are
 * only as many as the source spells out. */
static const char *keep(const char *string) {
  static char *kept[1024];
  static size_t count;
  for (size_t i = 0; i < count; ++i)
    if (strcmp(kept[i], string) == 0)
      return kept[i];
  if (count == sizeof(kept) / sizeof(kept[0]))
    return "";
  char *copy = strdup(string);
  return copy ? (kept[count++] = copy) : "";
}

#define OPTIONS 16
static int options_of(const RuntimeValue *list, const char *out[OPTIONS]) {
  int count = 0;
  for (RuntimeList *at = list_of(list); at && at->cell && count < OPTIONS;
       at = rt_list_cdr(at))
    out[count++] = keep(string_of(rt_list_car(at)));
  return count;
}

static ObsIcon icon_named(const char *name) {
  const ObsIcon icon = obs_icon_named(name);
  if (icon == OBS_ICON_NONE && *name)
    fprintf(stderr, "There is no icon named %s\n", name);
  return icon;
}

/// Commands and states

static char s_queue[8][96];
static size_t s_queued;

bool obs_monad_ui_command(const char *name) {
  if (!name || !*name || s_queued == sizeof(s_queue) / sizeof(s_queue[0]))
    return false;
  for (size_t i = 0; i < obs_monad_interactive_command_count(); ++i)
    if (strcmp(obs_monad_interactive_command_at(i)->name, name) == 0) {
      snprintf(s_queue[s_queued++], sizeof(s_queue[0]), "%s", name);
      return true;
    }
  return false;
}

void obs_monad_ui_run_commands(void) {
  if (!s_queued || !obs_monad_on_owner_thread())
    return;
  char names[sizeof(s_queue) / sizeof(s_queue[0])][sizeof(s_queue[0])];
  const size_t count = s_queued;
  memcpy(names, s_queue, sizeof(names));
  s_queued = 0; /* a command may ask for another; that one waits a frame */
  for (size_t n = 0; n < count; ++n)
    for (size_t i = 0; i < obs_monad_interactive_command_count(); ++i) {
      const ObsInteractiveCommand *command = obs_monad_interactive_command_at(i);
      if (strcmp(command->name, names[n]) == 0) {
        obs_monad_invoke_interactive_command(command);
        break; /* running it may have changed the catalog */
      }
    }
}

static bool right_shows(const char *name) {
  const size_t shown = obs_monad_ui_panel_shown();
  return editor_panel_is_open(PANEL_RIGHT) && shown < obs_monad_ui_panel_count() &&
         strcmp(obs_monad_ui_panel_name(shown), name) == 0;
}

bool obs_monad_ui_state(const char *name) {
  if (strncmp(name, "panel:", 6) == 0)
    return right_shows(name + 6);
  /* Every switch among the properties is a state too. */
  const ObsProperty *property = obs_property_find(name);
  float value[4];
  if (property)
    return property->kind == OBS_PROPERTY_SWITCH &&
           obs_property_read(property, value) && value[0] != 0.0f;
  if (strncmp(name, "view:", 5) == 0) /* "view:T", or "view:" for any */
    return name[5] ? obs_debug_view_current() != OBS_DEBUG_NONE && obs_debug_view_current() == obs_debug_view_of_key(name[5])
                   : obs_debug_view_current() != OBS_DEBUG_NONE;
  if (strncmp(name, "look:", 5) == 0) /* as with views */
    return name[5] ? obs_look_current() >= 0 && obs_look_current() == obs_look_of_key(name[5]) : obs_look_current() >= 0;
  const struct {
    const char *name;
    bool on;
  } states[] = {
      {"scene-panel", editor_panel_is_open(PANEL_LEFT)},
      {"right-panel", editor_panel_is_open(PANEL_RIGHT)},
      {"object-mode", !editor.mesh_edit_mode},
      {"edit-mode", editor.mesh_edit_mode},
      {"move", gizmo.mode == GIZMO_MODE_TRANSLATE},
      {"rotate", gizmo.mode == GIZMO_MODE_ROTATE},
      {"scale", gizmo.mode == GIZMO_MODE_SCALE},
      {"add-menu", add_menu_is_open()},
      {"files", panel_dock_shows(PANEL_DOCK_FILES)},
      {"text", panel_dock_shows(PANEL_DOCK_TEXT)},
      {"only-picture", panel_dock_shows(PANEL_DOCK_PICTURE)},
      {"guide", editor_guide_shown()},
      {"figures", editor_figures_shown()},
      {"glass", obs_glass_shown()},
      {"playing", obs_playing()},
      {"code", code_lens_on()},
      {"only-skeleton", ed_inspector_show_skeleton_only},
      {"only-collider", ed_inspector_show_collider_only},
      {"only-material", ed_inspector_show_material_only},
  };
  for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); ++i)
    if (strcmp(states[i].name, name) == 0)
      return states[i].on;
  return false;
}

/// Toolbar and guide

static _Atomic(ObsTools *) s_tools;
static _Atomic(ObsGuide *) s_guide;

const ObsTools *obs_monad_ui_tools(void) { return atomic_load(&s_tools); }
const ObsGuide *obs_monad_ui_guide(void) { return atomic_load(&s_guide); }

/* The old one may be on screen from another thread while the language loads,
 * so it goes only when the next but one arrives. */
static void retire(void *old, void **last) {
  if (!obs_editor_booting()) {
    free(*last);
    *last = old;
  }
}

static RuntimeValue *toolbar_set(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  RuntimeList *list = list_of(argv[0]);
  const int64_t count = list ? rt_list_length(list) : 0;
  if (count < 1 || count > 64)
    return complain("toolbar-set! expects 1 to 64 buttons");
  ObsTools *tools = calloc(1, sizeof(*tools) + (size_t)count * sizeof(ObsTool));
  if (!tools)
    return no();
  for (; list && list->cell && tools->count < (size_t)count;
       list = rt_list_cdr(list)) {
    const char *part[4] = {"", "", "", ""};
    int n = 0;
    for (RuntimeList *at = list_of(rt_list_car(list)); at && at->cell && n < 4;
         at = rt_list_cdr(at))
      part[n++] = string_of(rt_list_car(at));
    tools->items[tools->count++] =
        (ObsTool){icon_named(part[0]), (char *)keep(part[1]),
                  (char *)keep(part[2]), (char *)keep(part[3])};
  }
  static void *last;
  retire(atomic_exchange(&s_tools, tools), &last);
  return yes();
}

static RuntimeValue *guide_set(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  RuntimeList *list = list_of(argv[0]);
  const int64_t count = list ? rt_list_length(list) : 0;
  if (count < 1 || count > 16)
    return complain("guide-set! expects 1 to 16 groups");
  /* One block: groups, then their strings. */
  size_t strings = 0;
  for (RuntimeList *g = list; g && g->cell; g = rt_list_cdr(g))
    strings += (size_t)rt_list_length(list_of(rt_list_car(g)));
  ObsGuide *guide = calloc(1, sizeof(*guide) + (size_t)count * sizeof(ObsGuideGroup) +
                                  strings * sizeof(char *));
  if (!guide)
    return no();
  char **text = (char **)(guide->items + count);
  for (; list && list->cell; list = rt_list_cdr(list)) {
    ObsGuideGroup *group = &guide->items[guide->count++];
    group->text = text;
    size_t n = 0;
    for (RuntimeList *at = list_of(rt_list_car(list)); at && at->cell;
         at = rt_list_cdr(at), ++n) {
      const char *string = string_of(rt_list_car(at));
      if (n == 0)
        group->icon = icon_named(string);
      else if (n == 1)
        group->title = (char *)keep(string);
      else
        *text++ = (char *)keep(string);
    }
    if (n < 2)
      group->title = (char *)keep("");
    group->count = (size_t)(text - group->text) / 2;
  }
  static void *last;
  retire(atomic_exchange(&s_guide, guide), &last);
  return yes();
}

/// Panels

typedef struct {
  char name[32];
  ObsIcon icon;
  RuntimeValue *draw; /* only touched on the runtime's own thread */
  char *trouble;      /* why it stopped, until it is defined again */
  char search[64];
} UiPanel;
static UiPanel s_panels[12];
static atomic_size_t s_panel_count;
static size_t s_shown;

size_t obs_monad_ui_panel_count(void) { return atomic_load(&s_panel_count); }
const char *obs_monad_ui_panel_name(size_t i) { return s_panels[i].name; }
ObsIcon obs_monad_ui_panel_icon(size_t i) { return s_panels[i].icon; }
size_t obs_monad_ui_panel_shown(void) { return s_shown; }
void obs_monad_ui_panel_show(size_t i) {
  if (i < obs_monad_ui_panel_count() && i != s_shown) {
    s_shown = i;
    obs_scroll_jump(&ed_inspector_scroll, 0.0f);
  }
}

const char *obs_monad_ui_panel_procedure(size_t i) {
  return s_panels[i].draw ? s_panels[i].draw->data.closure_val->name : NULL;
}
const char *obs_monad_ui_panel_trouble(size_t i) { return s_panels[i].trouble; }

void obs_monad_ui_redefined(const char *name, RuntimeValue *closure) {
  for (size_t i = 0; i < obs_monad_ui_panel_count(); ++i) {
    UiPanel *panel = &s_panels[i];
    const char *drawn_by = obs_monad_ui_panel_procedure(i);
    if (!drawn_by || strcmp(drawn_by, name) != 0 ||
        closure->data.closure_val->arity != 1)
      continue;
    RuntimeValue *draw = rt_value_persist(closure);
    if (!draw)
      continue;
    free(panel->draw);
    free(panel->trouble);
    panel->draw = draw;
    panel->trouble = NULL;
  }
}

static size_t panel_named(const char *name) {
  size_t i = 0;
  while (i < obs_monad_ui_panel_count() && strcmp(s_panels[i].name, name) != 0)
    ++i;
  return i;
}

static RuntimeValue *panel_define(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const char *name = string_of(argv[0]);
  if (!*name || strlen(name) >= sizeof(s_panels[0].name) ||
      argv[2]->type != RT_CLOSURE || argv[2]->data.closure_val->arity != 1)
    return complain("panel-define! expects a short name, an icon and a "
                    "procedure of one argument");
  const size_t i = panel_named(name);
  if (i == sizeof(s_panels) / sizeof(s_panels[0]))
    return complain("There is no room for another panel");
  RuntimeValue *draw = rt_value_persist(argv[2]);
  if (!draw)
    return no();
  UiPanel *panel = &s_panels[i];
  free(panel->draw);
  free(panel->trouble);
  panel->trouble = NULL;
  panel->draw = draw;
  panel->icon = icon_named(string_of(argv[1]));
  snprintf(panel->name, sizeof(panel->name), "%s", name);
  if (i == obs_monad_ui_panel_count())
    atomic_store(&s_panel_count, i + 1);
  return yes();
}

static RuntimeValue *panel_show(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const size_t i = panel_named(string_of(argv[0]));
  if (i == obs_monad_ui_panel_count())
    return no();
  obs_monad_ui_panel_show(i);
  editor_open_panel(PANEL_RIGHT);
  return yes();
}

void obs_monad_ui_discard_live_callbacks(void) {
  for (size_t i = 0; i < obs_monad_ui_panel_count(); ++i) {
    free(s_panels[i].draw);
    free(s_panels[i].trouble);
    s_panels[i] = (UiPanel){0};
  }
  atomic_store(&s_panel_count, 0);
  s_shown = s_queued = 0;
}

/// Rows

static struct {
  bool drawing;
  UiPanel *panel;
  float x, w, row; /* of the next row: left, width, baseline */
  float began;      /* where the row being drawn started */
  char label[96];
  uint64_t section; /* so that two sections may use the same label */
} s_ui;

#define STEP (editor.font->ascent - editor.font->descent + FIELD_EXTRA + 6.0f)
#define LABEL roundf(s_ui.w * 0.45f)
#define NARROW 104.0f

static uint64_t hash(uint64_t h, const char *string) {
  h ^= 14695981039346656037ull;
  for (; *string; ++string)
    h = (h ^ (unsigned char)*string) * 1099511628211ull;
  return h ? h : 1;
}

/* Fields know what is being dragged by its address, and Monad's values have
 * none, so each row has a place of its own that stays put. */
typedef struct {
  uint64_t id;
  float value[4], given[4];
  int whole;
  bool on, seen;
} Cell;

static Cell *cell(const char *label) {
  static Cell cells[512];
  const uint64_t id = hash(s_ui.section, label);
  for (size_t n = 0; n < sizeof(cells) / sizeof(cells[0]); ++n) {
    Cell *at = &cells[(id + n) % (sizeof(cells) / sizeof(cells[0]))];
    if (at->id == id || !at->id) {
      at->id = id;
      return at;
    }
  }
  static Cell spare;
  return &spare;
}

/* A layout splits the width into tracks, as a CSS grid does. Whatever row comes
 * next fills the next cell, and a line is as high as its highest cell. */
typedef struct {
  float x, w, top, low; /* all of it; the line being filled */
  float starts[12], widths[12];
  int tracks, at;
  bool card;
  Cell *height; /* of a card, from the frame before */
} Grid;
static Grid s_grids[8];
static int s_grid_depth;

static void leave_cell(Grid *g) { g->low = fminf(g->low, s_ui.row); }

static void enter_cell(Grid *g) {
  if (g->card)
    return;
  if (g->at >= 0)
    leave_cell(g);
  if (++g->at == g->tracks) {
    g->at = 0;
    g->top = g->low;
  }
  s_ui.row = g->top;
  s_ui.x = g->x + g->starts[g->at];
  s_ui.w = g->widths[g->at];
}

/* What is under the pointer can show its source. A row is known by the string
 * that sets it apart in there. */
static void end_row(void) {
  if (s_ui.label[0])
    ed_lens_offer(s_ui.x, s_ui.row + STEP - 8.0f, s_ui.w,
                  s_ui.began - s_ui.row, NULL,
                  obs_monad_ui_panel_procedure((size_t)(s_ui.panel - s_panels)),
                  s_ui.label);
  s_ui.label[0] = '\0';
}

/* Every row starts here. False outside a panel, where there is nothing to draw
 * on. */
static bool begin_as(const char *label) {
  if (!s_ui.drawing) {
    (void)complain("ui- rows belong inside a panel's procedure");
    return false;
  }
  end_row();
  if (s_grid_depth)
    enter_cell(&s_grids[s_grid_depth - 1]);
  snprintf(s_ui.label, sizeof(s_ui.label), "%s", label);
  s_ui.began = s_ui.row;
  return true;
}
#define begin() begin_as(argc ? string_of(argv[0]) : "")
static float next(void) {
  const float row = s_ui.row;
  s_ui.row -= STEP;
  return row;
}

static RuntimeValue *ui_heading(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const char *label = string_of(argv[0]);
  if (s_ui.section != hash(0, s_ui.panel->name))
    s_ui.row -= 6.0f;
  s_ui.section = hash(hash(0, s_ui.panel->name), label);
  Cell *state = cell("");
  if (!state->seen)
    state->seen = state->on = true;
  return rt_value_bool(
      begin_section(label, &state->on, s_ui.x, &s_ui.row, s_ui.w, STEP - 6.0f));
}

/* Wrapped at spaces; the size of a paragraph is up to its words. */
static RuntimeValue *ui_text(void *c, int argc, RuntimeValue **argv) {
  (void)argc;
  if (!begin())
    return no();
  char line[256];
  for (const char *p = string_of(argv[0]); *p;) {
    size_t fits = 0;
    for (size_t n = 1; n < sizeof(line); ++n) {
      if (p[n] && p[n] != ' ' && p[n] != '\n')
        continue;
      snprintf(line, sizeof(line), "%.*s", (int)n, p);
      if (fits && measure_text_width(editor.font, line, 1.0f) > s_ui.w)
        break;
      fits = n;
      if (!p[n] || p[n] == '\n')
        break;
    }
    if (!fits)
      fits = strlen(p);
    snprintf(line, sizeof(line), "%.*s", (int)fits, p);
    (void)ed_text_fit(line, s_ui.x, s_ui.row, s_ui.w, c ? CT.text : CT.text_dim);
    s_ui.row -= STEP - 6.0f;
    p += fits;
    p += *p == ' ' || *p == '\n';
  }
  s_ui.row -= 6.0f;
  return yes();
}

static RuntimeValue *ui_space(void *c, int argc, RuntimeValue **argv) {
  (void)c;
  if (!begin())
    return no();
  s_ui.row -= 10.0f;
  return yes();
}

static RuntimeValue *ui_value(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  field_text(s_ui.x, next(), s_ui.x + LABEL, s_ui.w, string_of(argv[0]),
             string_of(argv[1]), -1);
  return yes();
}

static RuntimeValue *ui_number(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_float(number_of(argv[1]));
  const char *label = keep(string_of(argv[0]));
  const float low = number_of(argv[3]), high = number_of(argv[4]);
  Cell *at = cell(label);
  at->value[0] = number_of(argv[1]);
  (void)field_float(s_ui.x, next(), s_ui.x + LABEL, s_ui.w, label, at->value,
                    number_of(argv[2]), high > low, low, high, -1);
  return rt_value_float(at->value[0]);
}

static RuntimeValue *ui_whole(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_int((int64_t)number_of(argv[1]));
  const char *label = keep(string_of(argv[0]));
  Cell *at = cell(label);
  at->whole = (int)number_of(argv[1]);
  (void)field_int(s_ui.x, next(), s_ui.x + LABEL, s_ui.w, label, &at->whole,
                  (int)number_of(argv[2]), (int)number_of(argv[3]), -1);
  return rt_value_int(at->whole);
}

static RuntimeValue *ui_switch(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const bool on = argv[1]->data.int_val != 0;
  if (!begin())
    return rt_value_bool(on);
  Cell *at = cell(string_of(argv[0]));
  at->on = on;
  (void)field_toggle(s_ui.x, next(), s_ui.x + LABEL, s_ui.w, string_of(argv[0]),
                     &at->on, -1);
  return rt_value_bool(at->on);
}

static RuntimeValue *ui_choice(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_int((int64_t)number_of(argv[1]));
  const char *options[OPTIONS];
  const int count = options_of(argv[2], options);
  Cell *at = cell(string_of(argv[0]));
  at->whole = (int)number_of(argv[1]);
  (void)field_dropdown(s_ui.x, next(), s_ui.x + LABEL, s_ui.w,
                       string_of(argv[0]), &at->whole, options, NULL, count);
  return rt_value_int(at->whole);
}

/* Few enough to show side by side. Returns the one pressed, or -1. */
static int segments(float x, float row, float w, const char *const *options,
                    int count, int now) {
  const float h = 22.0f, y = row + 2.0f - h * 0.5f;
  const float each = w / (float)(count > 0 ? count : 1);
  int pressed = -1;
  ed_box(x, y, w, h, 5.0f, CT.bg_deep);
  for (int i = 0; i < count; ++i) {
    const float at = x + (float)i * each;
    const bool over = ui_hovered(at, y, each, h) && !ed_ui_active_id;
    if (i == now || over)
      ed_box(at + 2.0f, y + 2.0f, each - 4.0f, h - 4.0f, 4.0f,
             i == now ? ed_alpha(CT.accent, 0.55f) : ed_alpha(CT.text, 0.08f));
    const float tw = fminf(measure_text_width(editor.font, options[i], 1.0f), each - 8.0f);
    (void)ed_text_fit(options[i], at + (each - tw) * 0.5f, ed_baseline(y, h),
                      each - 6.0f, i == now || over ? CT.text : CT.text_dim);
    if (over && ed_ui_mclicked)
      pressed = i;
  }
  return pressed;
}

static RuntimeValue *ui_segments(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const int now = (int)number_of(argv[1]);
  if (!begin())
    return rt_value_int(now);
  const char *options[OPTIONS];
  const int count = options_of(argv[2], options);
  const char *label = string_of(argv[0]);
  float row = next();
  if (*label) {
    (void)ed_text_fit(label, s_ui.x, row, s_ui.w, CT.text_dim);
    row = next();
  }
  const int pressed = segments(s_ui.x, row, s_ui.w, options, count, now);
  return rt_value_int(pressed >= 0 ? pressed : now);
}

/* Buttons as wide as their words, on as many lines as they take. */
static RuntimeValue *ui_chips(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_int(-1);
  const char *options[OPTIONS];
  const int count = options_of(argv[0], options);
  const float h = 22.0f;
  float x = s_ui.x;
  int pressed = -1;
  for (int i = 0; i < count; ++i) {
    const float w = measure_text_width(editor.font, options[i], 1.0f) + 20.0f;
    if (x > s_ui.x && x + w > s_ui.x + s_ui.w) {
      x = s_ui.x;
      s_ui.row -= h + 6.0f;
    }
    const float y = s_ui.row + 2.0f - h * 0.5f;
    const bool over = ui_hovered(x, y, w, h) && !ed_ui_active_id;
    ed_frame(x, y, w, h, h * 0.5f, over ? CT.accent : ed_line_color(),
             over ? ed_mix(CT.bg_deep, CT.accent, 0.3f) : CT.bg_deep);
    text(editor.font, options[i], x + 10.0f, ed_baseline(y, h),
         over ? CT.text : CT.text_dim);
    if (over)
      snprintf(s_ui.label, sizeof(s_ui.label), "%s", options[i]);
    if (over && ed_ui_mclicked)
      pressed = i;
    x += w + 6.0f;
  }
  s_ui.row -= h + 8.0f;
  return rt_value_int(pressed);
}

static RuntimeValue *ui_button(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const float h = 26.0f, row = next();
  s_ui.row -= 4.0f;
  return rt_value_bool(ed_text_button(string_of(argv[0]),
                                      icon_named(string_of(argv[1])), s_ui.x,
                                      row + 2.0f - h * 0.5f, h, false, NULL));
}

/* A line of icons, each running a command: (icon tip command). */
static RuntimeValue *ui_actions(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const float size = 28.0f, y = s_ui.row + 2.0f - size * 0.5f;
  float x = s_ui.x - 4.0f;
  for (RuntimeList *list = list_of(argv[0]); list && list->cell;
       list = rt_list_cdr(list), x += size + 4.0f) {
    const char *part[3] = {"", "", ""};
    if (options_of(rt_list_car(list), (const char *[OPTIONS]){0}) < 3)
      continue;
    const char *all[OPTIONS];
    (void)options_of(rt_list_car(list), all);
    for (int i = 0; i < 3; ++i)
      part[i] = all[i];
    if (ed_icon_button(icon_named(part[0]), x, y, size, false, part[1], part[2]))
      (void)obs_monad_ui_command(part[2]);
  }
  s_ui.row -= size + 6.0f;
  return yes();
}

/// Shapes that melt

/* SDF_TYPE_* and SDF_OP_*; its number, or -1. */
static RuntimeValue *world_shape_add(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_int(obs_world_shape_add((int)argv[0]->data.int_val, (int)argv[1]->data.int_val));
}

/// Looks

/* (dock-toggle! "files"), "text", or "picture" for nothing else. */
static RuntimeValue *dock_toggle(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const PanelDockPart part = panel_dock_part(string_of(argv[0]));
  if (part == PANEL_DOCK_COUNT)
    return complain("dock-toggle! expects \"files\", \"text\" or \"picture\"");
  return rt_value_bool(panel_dock_toggle(part));
}
/* (look-show! "n") puts it on or takes it off; "" is the picture as it is, "+"
 * and "-" go to the next and the one before, "~" to the last one and back. */
static RuntimeValue *look_show(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const char *key = string_of(argv[0]);
  look_keep_load();
  if (*key == '+' || *key == '-')
    obs_look_step_by(*key == '+' ? 1 : -1);
  else if (*key == '~')
    obs_look_again();
  else if (*key && obs_look_of_key(*key) < 0)
    return complain("look-show! expects the key of a look, or nothing");
  else if (*key)
    obs_look_toggle(obs_look_of_key(*key));
  else
    obs_look_show(-1);
  return rt_value_bool(obs_look_current() >= 0);
}
static RuntimeValue *look_name(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  const ObsLookInfo *info = obs_look_info(obs_look_current());
  return rt_value_string(info ? info->name : "");
}
static RuntimeValue *look_keep_value(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_bool(look_keep((int)argv[0]->data.int_val));
}
/* All of one group, as many beside each other as fit. */
static RuntimeValue *ui_looks(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  look_keep_load();
  const char *group = string_of(argv[0]);
  const float gap = 6.0f;
  const int columns = (int)fmaxf(2.0f, floorf((s_ui.w + gap) / (168.0f + gap)));
  const float w = floorf((s_ui.w - gap * (float)(columns - 1)) / (float)columns), h = LOOK_CARD_TEXT + floorf((w - 2.0f) * 0.5f);
  int n = 0;
  float y = s_ui.row + STEP - 12.0f - h;
  for (int i = 0; i < obs_look_count(); ++i) {
    if (strcmp(obs_look_info(i)->group, group) != 0)
      continue;
    if (n && n % columns == 0)
      y -= h + gap;
    const float x = s_ui.x + (float)(n++ % columns) * (w + gap);
    if (look_card(editor.font, i, x, y, w, h, ui_hovered(x, y, w, h) && !ed_ui_active_id))
      obs_look_toggle(i);
  }
  if (!n)
    return complain("ui-looks expects the name of a group");
  s_ui.row = y - 6.0f - STEP + 12.0f;
  return rt_value_bool(obs_look_current() >= 0);
}

/// Debug views

static RuntimeValue *debug_view_toggle(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const char *key = string_of(argv[0]);
  if (*key && obs_debug_view_of_key(*key) == OBS_DEBUG_NONE)
    return complain("debug-view! expects the key of a view, or nothing");
  if (*key)
    obs_debug_view_toggle(obs_debug_view_of_key(*key));
  else
    obs_debug_view_show(OBS_DEBUG_NONE);
  return rt_value_bool(obs_debug_view_current() != OBS_DEBUG_NONE);
}
static RuntimeValue *debug_view_keys(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  char keys[OBS_DEBUG_COUNT] = "";
  for (int i = 1; i < OBS_DEBUG_COUNT; ++i)
    keys[i - 1] = obs_debug_view_info((ObsDebugView)i)->key;
  return rt_value_string(keys);
}

/* A small drawing of what it will look like. */
static void sketch(ObsDebugView view, float x, float y, float w, float h, bool on) {
  ed_box(x, y, w, h, ED_RADIUS, (Color){0.02f, 0.022f, 0.03f, 1.0f});
  const float t = (float)glfwGetTime() * (on ? 1.0f : 0.0f);
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) {
      const float a = (float)(r * 4 + k), far = hypotf((float)k - 1.5f, (float)r - 1.5f);
      Color ink = {0, 0, 0, 1};
      const float hue = view == OBS_DEBUG_BRICKS || view == OBS_DEBUG_ONCE ? a * 0.381f : view == OBS_DEBUG_NORMALS ? 0.5f + 0.12f * (float)k + 0.06f * (float)r
                        : view == OBS_DEBUG_LEVELS || view == OBS_DEBUG_XRAY ? 0.05f + 0.2f * floorf(far) : view == OBS_DEBUG_GAUGE ? 0.03f + 0.17f * (float)r : 0.08f;
      float bright = view == OBS_DEBUG_REFRESH ? (fmodf(a * 7.0f + floorf(t * 3.0f), 5.0f) < 1.0f ? 1.0f : 0.12f)
                     : view == OBS_DEBUG_MARCH ? 0.2f + 0.8f * fabsf(sinf(far * 1.9f - t)) : view == OBS_DEBUG_ISO ? 0.25f + 0.7f * fabsf(sinf(far * 3.1f - t * 1.5f)) : 0.85f;
      ink.r = bright * (0.55f + 0.45f * cosf(6.2832f * hue));
      ink.g = bright * (0.55f + 0.45f * cosf(6.2832f * (hue + 0.33f)));
      ink.b = bright * (0.55f + 0.45f * cosf(6.2832f * (hue + 0.67f)));
      const float cw = (w - 10.0f) / 4.0f, ch = (h - 10.0f) / 4.0f;
      if (view == OBS_DEBUG_TREE)
        continue;
      if (view == OBS_DEBUG_XRAY)
        ed_frame(x + 5.0f + (float)k * cw, y + 5.0f + (float)r * ch, cw - 1.0f, ch - 1.0f, 1.0f, ink, (Color){0.02f, 0.022f, 0.03f, 1.0f});
      else
        quad2D((vec2){x + 5.0f + (float)k * cw, y + 5.0f + (float)r * ch}, (vec2){cw - 1.0f, ch - 1.0f}, ink);
    }
  if (view != OBS_DEBUG_TREE && view != OBS_DEBUG_ONCE)
    return;
  const Color dark = {0.02f, 0.022f, 0.03f, view == OBS_DEBUG_TREE ? 1.0f : 0.0f}, line = {0.9f, 0.92f, 1.0f, 0.9f}, gold = {1.0f, 0.62f, 0.12f, 1.0f};
  ed_frame(x + 4.0f, y + 4.0f, w - 8.0f, h - 8.0f, 1.0f, line, dark);
  ed_frame(x + 7.0f, y + h * 0.48f, w * 0.36f, h * 0.38f, 1.0f, line, dark);
  ed_frame(x + w * 0.52f, y + 7.0f, w * 0.36f, h * 0.42f, 1.0f, gold, dark);
  line2D((vec2){x + w * 0.5f, y + h * 0.5f}, (vec2){x + w * 0.70f, y + h * 0.28f}, gold);
}

/* One view as a card: a drawing, its name, what it shows, and its key. */
static RuntimeValue *ui_debug_view(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const ObsDebugView view = obs_debug_view_of_key(*string_of(argv[0]));
  const ObsDebugViewInfo *info = obs_debug_view_info(view);
  if (!info)
    return complain("ui-debug-view expects the key of a view");
  const float h = 82.0f, y = s_ui.row + STEP - 12.0f - h, x = s_ui.x, w = s_ui.w;
  const bool on = obs_debug_view_current() == view, over = ui_hovered(x, y, w, h) && !ed_ui_active_id;
  ed_frame(x, y, w, h, 8.0f, on ? CT.accent : ed_line_color(), on ? ed_mix(CT.bg_deep, CT.accent, 0.16f) : ed_mix(CT.bg_alt, CT.bg_deep, over ? 0.1f : 0.5f));
  sketch(view, x + 7.0f, y + 7.0f, 64.0f, h - 14.0f, on || over);
  const float from = x + 82.0f, line = STEP - 5.0f;
  obs_icon_center(icon_named(info->icon), from - 3.0f, y + h - 30.0f, OBS_ICON_SIZE + 6.0f, OBS_ICON_SIZE + 6.0f, on ? CT.accent : CT.text);
  (void)ed_text_fit(info->name, from + 26.0f, y + h - 23.0f, w - 160.0f, CT.text);
  const char key[2] = {info->key, 0};
  (void)ed_key_cap(key, x + w - 26.0f, y + h - 23.0f);
  /* Two lines of it, broken between words. */
  char first[128];
  size_t cut = 0;
  for (size_t i = 0; info->note[i] && i + 1 < sizeof(first); ++i) {
    first[i] = info->note[i];
    first[i + 1] = 0;
    if (measure_text_width(editor.font, first, 1.0f) > w - 92.0f)
      break;
    if (info->note[i + 1] == ' ' || !info->note[i + 1])
      cut = i + 1;
  }
  first[cut] = 0;
  (void)ed_text_fit(first, from, y + h - 23.0f - line, w - 90.0f, CT.text_dim);
  if (info->note[cut])
    (void)ed_text_fit(info->note + cut + 1, from, y + h - 23.0f - 1.85f * line, w - 90.0f, CT.text_dim);
  if (over)
    ed_tooltip(info->note, NULL, x + w * 0.5f, y - 4.0f);
  s_ui.row -= h + 6.0f;
  if (over && ed_ui_mclicked)
    obs_debug_view_toggle(view);
  return rt_value_bool(obs_debug_view_current() == view);
}

/* How it is doing: a number of the engine by name. */
static RuntimeValue *engine_number(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const char *name = string_of(argv[0]);
  ObsFieldGpuStats f;
  obs_field_gpu_stats(&f);
  ObsDebugTree t;
  obs_debug_view_tree(&t);
  const struct { const char *name; double value; } all[] = {
      {"bricks", f.bricks}, {"bricks-room", f.room}, {"bricks-fresh", f.blocks}, {"bricks-lost", f.lost}, {"bricks-megabytes", (double)f.bytes / 1e6},
      {"tree-boxes", t.nodes}, {"tree-leaves", t.leaves}, {"tree-levels", t.levels}, {"tree-depth", t.depth},
      {"bricks-share", f.room ? (double)f.bricks / f.room : 0.0}, {"tree-path-share", t.levels ? fmax(t.depth, 0) / t.levels : 0.0}};
  for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i)
    if (strcmp(all[i].name, name) == 0)
      return rt_value_float(all[i].value);
  return complain("engine-number knows no such name");
}

static RuntimeValue *ui_meter(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const float row = next(), share = clampf(number_of(argv[1]), 0.0f, 1.0f);
  const float x = s_ui.x + LABEL, w = s_ui.w - LABEL;
  const char *shown = string_of(argv[2]);
  const float tw = measure_text_width(editor.font, shown, 1.0f);
  (void)ed_text_fit(string_of(argv[0]), s_ui.x, row, LABEL - 6.0f, CT.text_dim);
  const float bar = fmaxf(w - tw - 10.0f, 0.0f);
  ed_box(x, row, bar, 5.0f, 2.5f, CT.bg_deep);
  if (share * bar >= 5.0f)
    ed_box(x, row, share * bar, 5.0f, 2.5f, CT.accent);
  text(editor.font, shown, x + w - tw, row, CT.text);
  return yes();
}

static RuntimeValue *ui_empty(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const float h = 220.0f;
  ed_empty(icon_named(string_of(argv[0])), string_of(argv[1]),
           string_of(argv[2]), s_ui.x, s_ui.row - h, s_ui.w, h);
  s_ui.row -= h;
  return yes();
}

/* Colours and vectors are lists of numbers, and come back as such. The picker
 * writes between frames, so its word counts until the script gives a new one. */
static RuntimeValue *ui_three(void *c, int argc, RuntimeValue **argv) {
  (void)argc;
  if (!begin())
    return argv[1];
  const char *label = string_of(argv[0]);
  Cell *at = cell(label);
  float given[3] = {0};
  int n = 0;
  for (RuntimeList *list = list_of(argv[1]); list && list->cell && n < 3;
       list = rt_list_cdr(list))
    given[n++] = number_of(rt_list_car(list));
  if (!at->seen || memcmp(given, at->given, sizeof(given)) != 0) {
    memcpy(at->value, given, sizeof(given));
    memcpy(at->given, given, sizeof(given));
    at->value[3] = 1.0f;
    at->seen = true;
  }
  if (c)
    (void)field_vec4_color(s_ui.x, next(), s_ui.x + LABEL, s_ui.w, label,
                           at->value, -1);
  else
    (void)field_vec3(s_ui.x, next(), s_ui.x + NARROW, s_ui.w, keep(label),
                     at->value, NULL, 0.02f, -1);
  if (memcmp(at->value, at->given, sizeof(given)) == 0)
    return argv[1];
  memcpy(at->given, at->value, sizeof(given));
  RuntimeList *out = rt_list_empty();
  for (int i = 3; i-- > 0;)
    out = rt_list_cons(rt_value_float(at->value[i]), out);
  return rt_value_list(out);
}

/// Layout

/* "1fr 2fr" shares the width, "80px" is that wide, "3x" is three alike, and
 * "fit 120px" is as many as fit without getting narrower than that. */
static int read_tracks(const char *spec, float w, float gap, float widths[12]) {
  float shares[12] = {0}, taken = 0.0f, shared = 0.0f, number;
  int count = 0, used = 0, times;
  char unit[4];
  if (sscanf(spec, " fit %f", &number) == 1 && number > 0.0f) {
    count = (int)clampf(floorf((w + gap) / (number + gap)), 1.0f, 12.0f);
    for (int i = 0; i < count; ++i)
      shared += shares[i] = 1.0f;
  } else if (sscanf(spec, " %dx %n", &times, &used) == 1 && used && !spec[used]) {
    count = times < 1 ? 1 : times > 12 ? 12 : times;
    for (int i = 0; i < count; ++i)
      shared += shares[i] = 1.0f;
  } else
    for (; count < 12 && sscanf(spec, " %f%3[a-z]%n", &number, unit, &used) == 2;
         spec += used, ++count) {
      number = fmaxf(number, 0.0f);
      if (strcmp(unit, "fr") == 0)
        shared += shares[count] = number;
      else
        taken += widths[count] = number;
    }
  const float left = fmaxf(w - taken - gap * (float)(count - 1), 0.0f);
  for (int i = 0; i < count; ++i)
    if (shares[i] > 0.0f)
      widths[i] = left * shares[i] / shared;
  return count;
}

static Grid *push_grid(void) {
  if (s_grid_depth == sizeof(s_grids) / sizeof(s_grids[0])) {
    (void)complain("Layouts are nested too deeply");
    return NULL;
  }
  Grid *g = &s_grids[s_grid_depth++];
  *g = (Grid){.x = s_ui.x, .w = s_ui.w, .top = s_ui.row, .low = s_ui.row};
  return g;
}

static RuntimeValue *ui_grid(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin_as(""))
    return no();
  const float gap = 10.0f;
  float widths[12] = {0}, x = 0.0f;
  const int tracks = read_tracks(string_of(argv[0]), s_ui.w, gap, widths);
  if (!tracks)
    return complain("ui-grid expects tracks such as \"1fr 2fr 80px\", \"3x\" "
                    "or \"fit 120px\"");
  Grid *g = push_grid();
  if (!g)
    return no();
  g->tracks = tracks;
  g->at = -1;
  for (int i = 0; i < tracks; x += widths[i++] + gap) {
    g->starts[i] = x;
    g->widths[i] = widths[i];
  }
  return yes();
}

/* A box around rows. Its height is only known after them, so it is drawn with
 * that of the last frame; nothing else depends on it. */
static RuntimeValue *ui_card(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin_as(""))
    return no();
  char id[80];
  snprintf(id, sizeof(id), "card %s", string_of(argv[0]));
  Grid *g = push_grid();
  if (!g)
    return no();
  g->card = true;
  g->height = cell(id);
  const float pad = 10.0f, h = g->height->value[0];
  const float top = s_ui.row + STEP - 10.0f;
  if (h > 0.0f)
    ed_frame(s_ui.x, top - h, s_ui.w, h, ED_RADIUS, ed_line_color(),
             ed_mix(CT.bg_alt, CT.bg_deep, 0.5f));
  s_ui.x += pad;
  s_ui.w -= 2.0f * pad;
  s_ui.row -= pad - 4.0f;
  if (*string_of(argv[0])) {
    (void)ed_text_fit(string_of(argv[0]), s_ui.x, s_ui.row, s_ui.w, CT.accent);
    s_ui.row -= STEP;
  }
  return yes();
}

static RuntimeValue *ui_end(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  if (!s_ui.drawing || !s_grid_depth)
    return complain("ui-end without a ui-grid or ui-card");
  end_row();
  Grid *g = &s_grids[--s_grid_depth];
  leave_cell(g);
  s_ui.x = g->x;
  s_ui.w = g->w;
  s_ui.row = g->low;
  if (g->card) {
    s_ui.row -= 8.0f;
    g->height->value[0] = g->top - s_ui.row - 4.0f;
    s_ui.row -= 4.0f;
  }
  s_ui.began = s_ui.row;
  return yes();
}

/* What a panel remembers between frames, by section and name. It is not part
 * of the code, so changing the code leaves it as it was. */
static RuntimeValue *ui_state(void *set, int argc, RuntimeValue **argv) {
  (void)argc;
  if (!s_ui.drawing)
    return complain("ui-state belongs inside a panel's procedure");
  char id[128];
  snprintf(id, sizeof(id), "state %s", string_of(argv[0]));
  const uint64_t section = s_ui.section;
  s_ui.section = hash(0, s_ui.panel->name);
  Cell *at = cell(id);
  s_ui.section = section;
  if (set || !at->seen)
    at->value[0] = number_of(argv[1]);
  at->seen = true;
  return argv[1]->type == RT_INT ? rt_value_int((int64_t)at->value[0])
                                 : rt_value_float(at->value[0]);
}

/// Rows about properties

static Cell s_property_cells[256];

/* What is selected may change under an open picker, which must then not go on
 * to colour the next thing. */
static void follow_selection(void) {
  static const void *of;
  static int index = -1;
  if (of == scene && index == editor.inspector.selected_mesh_index)
    return;
  of = scene;
  index = editor.inspector.selected_mesh_index;
  const char *target = (const char *)ed_color_picker.target_color;
  if (ed_color_picker.visible && target >= (const char *)s_property_cells &&
      target < (const char *)(s_property_cells + 256))
    colorpicker_close(&ed_color_picker);
}

static bool property_row(const ObsProperty *p) {
  const float row = s_ui.row, x = s_ui.x, w = s_ui.w;
  if (p->kind == OBS_PROPERTY_TEXT) {
    char shown[128];
    if (!obs_property_text(p, shown, sizeof(shown)))
      return false;
    field_text(x, next(), x + LABEL, w, p->label, shown, -1);
    return false;
  }
  Cell *at = &s_property_cells[(size_t)(p - obs_property_at(0)) % 256];
  float now[4];
  if (!obs_property_read(p, now))
    return false;
  if (p->kind != OBS_PROPERTY_COLOR || !field_color_pending(at->value))
    memcpy(at->value, now, sizeof(now));
  (void)next();
  bool changed = false;
  switch (p->kind) {
  case OBS_PROPERTY_SWITCH:
    at->on = now[0] != 0.0f;
    changed = field_toggle(x, row, x + LABEL, w, p->label, &at->on, -1);
    at->value[0] = at->on;
    break;
  case OBS_PROPERTY_WHOLE:
    at->whole = (int)now[0];
    changed = field_int(x, row, x + LABEL, w, p->label, &at->whole, (int)p->low,
                        (int)p->high, -1);
    at->value[0] = (float)at->whole;
    break;
  case OBS_PROPERTY_CHOICE: {
    char all[128];
    const char *options[OPTIONS];
    int count = 0;
    snprintf(all, sizeof(all), "%s", p->choices);
    for (char *rest = all, *one; count < OPTIONS && (one = strsep(&rest, "|"));)
      options[count++] = keep(one);
    (void)ed_text_fit(p->label, x, row, NARROW - 6.0f, CT.text_dim);
    const int pressed = segments(x + NARROW, row, w - NARROW, options, count, (int)now[0]);
    changed = pressed >= 0 && pressed != (int)now[0];
    if (changed)
      at->value[0] = (float)pressed;
    break;
  }
  case OBS_PROPERTY_COLOR:
    changed = field_vec4_color(x, row, x + LABEL, w, p->label, at->value, -1);
    break;
  case OBS_PROPERTY_VECTOR:
    changed = field_vec3(x, row, x + NARROW, w, p->label, at->value, NULL,
                         p->speed, -1);
    break;
  default:
    changed = field_float(x, row, x + LABEL, w, p->label, at->value, p->speed,
                          p->high > p->low, p->low, p->high, -1);
  }
  if (changed)
    changed = obs_property_write(p, at->value);
  if (obs_property_changed(p) && !ed_ui_active_id) {
    /* A way back, only where there is something to go back from. */
    const float size = 20.0f;
    const float at_x = x + (p->kind == OBS_PROPERTY_VECTOR || p->kind == OBS_PROPERTY_CHOICE
                                ? NARROW : LABEL) - size - 3.0f;
    if (ed_icon_button(OBS_ICON_UNDO, at_x, row + 2.0f - size * 0.5f, size,
                       false, "Put back", NULL))
      obs_property_reset(p);
  }
  return changed;
}

static const ObsProperty *property_of(RuntimeValue *name) {
  const ObsProperty *p = obs_property_find(string_of(name));
  if (!p)
    (void)complain("There is no property of that name");
  return p;
}

static RuntimeValue *ui_property(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const ObsProperty *p;
  if (!begin() || !(p = property_of(argv[0])))
    return no();
  return rt_value_bool(property_row(p));
}

static RuntimeValue *ui_properties(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  bool changed = false;
  if (!begin())
    return no();
  for (RuntimeList *at = list_of(argv[0]); at && at->cell; at = rt_list_cdr(at)) {
    const ObsProperty *p = property_of(rt_list_car(at));
    if (!p)
      continue;
    end_row();
    snprintf(s_ui.label, sizeof(s_ui.label), "%s", p->name);
    s_ui.began = s_ui.row;
    changed |= property_row(p);
  }
  return rt_value_bool(changed);
}

static void searched(const char *string, void *panel) {
  UiPanel *p = panel;
  snprintf(p->search, sizeof(p->search), "%s", string);
}

static RuntimeValue *ui_search(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_string("");
  UiPanel *panel = s_ui.panel;
  const float h = 26.0f, row = next(), y = row + 2.0f - h * 0.5f, w = s_ui.w;
  s_ui.row -= 6.0f;
  const bool some = panel->search[0] != '\0';
  if (some && ed_icon_button(OBS_ICON_CLOSE, s_ui.x + w - 24.0f, y + 2.0f, 22.0f,
                             false, "Show everything", NULL))
    panel->search[0] = '\0';
  const bool over = ui_hovered(s_ui.x, y, w - (some ? 26.0f : 0.0f), h) && !ed_ui_active_id;
  ed_frame(s_ui.x, y, w, h, ED_RADIUS, some || over ? CT.accent : ed_line_color(),
           CT.bg_deep);
  obs_icon_center(OBS_ICON_SEARCH, s_ui.x + 4.0f, y, 24.0f, h, CT.text_dim);
  (void)ed_text_fit(some ? panel->search : string_of(argv[0]), s_ui.x + 32.0f,
                    ed_baseline(y, h), w - 60.0f, some ? CT.text : CT.text_dim);
  if (some)
    obs_icon_center(OBS_ICON_CLOSE, s_ui.x + w - 24.0f, y, 22.0f, h, CT.text_dim);
  if (over && ed_ui_mclicked)
    vertico_read_text(keep(string_of(argv[0])), searched, panel);
  return rt_value_string(panel->search);
}

static bool matches(const ObsProperty *p, const char *query) {
  return strcasestr(p->name, query) || strcasestr(p->label, query);
}

/* Everything a word finds, under what it belongs to. */
static RuntimeValue *ui_matches(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return rt_value_int(0);
  const char *query = string_of(argv[0]);
  char group[24] = "";
  int64_t found = 0;
  for (size_t i = 0; i < obs_property_count(); ++i) {
    const ObsProperty *p = obs_property_at(i);
    float value[4];
    char shown[128];
    if (!matches(p, query) ||
        !(p->text ? p->text(p, shown, sizeof(shown)) : obs_property_read(p, value)))
      continue;
    const size_t length = strcspn(p->name, ".");
    if (strncmp(group, p->name, length) != 0 || group[length]) {
      snprintf(group, sizeof(group), "%.*s", (int)length, p->name);
      char title[24];
      snprintf(title, sizeof(title), "%s", group);
      title[0] = (char)(title[0] >= 'a' && title[0] <= 'z' ? title[0] - 32 : title[0]);
      text(editor.font, title, s_ui.x, next(), CT.accent);
    }
    (void)property_row(p);
    ++found;
  }
  return rt_value_int(found);
}

/* What is painted on the selected mesh, as pictures. */
static RuntimeValue *ui_textures(void *c, int argc, RuntimeValue **argv) {
  (void)c;
  const int index = editor.inspector.selected_mesh_index;
  if (!begin() || !scene || index < 0 || index >= (int)scene->meshes.count)
    return no();
  const Mesh *m = &scene->meshes.items[index];
  const struct {
    const char *name;
    int32_t index;
  } maps[] = {{"Colour", m->textureIndex},      {"Normal", m->normalMapIndex},
              {"Metal/rough", m->metallicRoughIndex}, {"Crevices", m->aoIndex},
              {"Glow", m->emissiveIndex}};
  const int count = sizeof(maps) / sizeof(maps[0]);
  const float gap = 6.0f, size = floorf((s_ui.w - gap * (float)(count - 1)) / (float)count);
  const float y = s_ui.row + 8.0f - size;
  const char *pointed = NULL;
  for (int i = 0; i < count; ++i) {
    const float x = s_ui.x + (float)i * (size + gap);
    const bool over = ui_hovered(x, y, size, size);
    ed_frame(x, y, size, size, 5.0f, over ? CT.accent : ed_line_color(), CT.bg_deep);
    Texture2D *map = maps[i].index >= 0 ? texture_pool_get(maps[i].index) : NULL;
    if (map && map->loaded)
      texture2D((vec2){x + 3.0f, y + 3.0f}, (vec2){size - 6.0f, size - 6.0f}, map,
                (Color){1, 1, 1, 1});
    else
      obs_icon_center(OBS_ICON_FILE_IMAGE, x, y, size, size, ed_alpha(CT.text_dim, 0.35f));
    if (over)
      pointed = maps[i].name;
  }
  s_ui.row = y - 18.0f;
  (void)ed_text_fit(pointed ? pointed : "Drop a picture on the mesh to paint it",
                    s_ui.x, s_ui.row, s_ui.w,
                    pointed ? CT.text : ed_alpha(CT.text_dim, 0.7f));
  s_ui.row -= STEP;
  return yes();
}

static RuntimeValue *ui_native(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  if (!begin())
    return no();
  const float before = s_ui.row;
  s_ui.row = editor_native_rows(string_of(argv[0]), s_ui.x, s_ui.row, s_ui.w);
  return rt_value_bool(s_ui.row != before);
}

/* Which kind of thing the panel is about. */
static RuntimeValue *ui_selection(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  const int index = editor.inspector.selected_mesh_index;
  return rt_value_string(
      ed_image_viewer.visible && !ed_image_viewer.window.closing ? "image"
      : hierarchy_camera_selected()                              ? "camera"
      : scene && g_selected_sdf_index >= 0 &&
              g_selected_sdf_index < (int)scene->sdf_count
          ? "blob"
      : scene && index >= 0 && index < (int)scene->meshes.count ? "mesh"
                                                                 : "none");
}

/// Properties, for any script

static RuntimeValue *property_number(void *c, int argc, RuntimeValue **argv) {
  (void)c;
  const ObsProperty *p = property_of(argv[0]);
  float v[4] = {0};
  const int part = argc > 1 ? (int)number_of(argv[1]) : 0;
  if (p)
    (void)obs_property_read(p, v);
  return rt_value_float(part >= 0 && part < 3 ? v[part] : 0.0f);
}
static RuntimeValue *property_text(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  char shown[128] = "";
  const ObsProperty *p = property_of(argv[0]);
  if (p)
    (void)obs_property_text(p, shown, sizeof(shown));
  return rt_value_string(shown);
}
static RuntimeValue *property_here(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  char shown[128];
  return rt_value_bool(obs_property_text(obs_property_find(string_of(argv[0])),
                                         shown, sizeof(shown)));
}
static RuntimeValue *property_set(void *c, int argc, RuntimeValue **argv) {
  (void)c;
  float v[4] = {0, 0, 0, 1};
  const ObsProperty *p = property_of(argv[0]);
  for (int i = 1; i < argc; ++i)
    v[i - 1] = number_of(argv[i]);
  return rt_value_bool(p && obs_property_write(p, v));
}
static RuntimeValue *property_reset(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const ObsProperty *p = property_of(argv[0]);
  obs_property_reset(p);
  return rt_value_bool(p != NULL);
}
static RuntimeValue *property_count(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  return rt_value_int((int64_t)obs_property_count());
}
static RuntimeValue *property_name(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const ObsProperty *p = obs_property_at((size_t)number_of(argv[0]));
  return rt_value_string(p ? p->name : "");
}

static RuntimeValue *state_value(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_bool(obs_monad_ui_state(string_of(argv[0])));
}
static RuntimeValue *command_value(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_bool(obs_monad_ui_command(string_of(argv[0])));
}
static RuntimeValue *notify(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  message(MSG_INFO, string_of(argv[0]));
  return yes();
}

/// Writing on walls

/* (text-aim! font height red green blue) */
static RuntimeValue *text_aim(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  ObsWallTextStyle style = {.height = (float)number_of(argv[1])};
  snprintf(style.font, sizeof(style.font), "%s", string_of(argv[0]));
  for (int i = 0; i < 3; ++i)
    style.color[i] = (float)number_of(argv[2 + i]);
  return rt_value_bool(wall_text_aim(&style));
}
static RuntimeValue *text_read(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_bool(wall_text_read(string_of(argv[0])));
}
static RuntimeValue *text_put(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  return rt_value_bool(wall_text_put(string_of(argv[0])));
}

/// Breaking the selection

static size_t chosen_mesh(void) {
  const int i = editor.inspector.selected_mesh_index;
  return scene && i >= 0 && i < (int)scene->meshes.count ? (size_t)i : SIZE_MAX;
}
static RuntimeValue *object_break(void *mend, int argc, RuntimeValue **argv) {
  (void)argc, (void)argv;
  const size_t i = chosen_mesh();
  return rt_value_bool(mend ? obs_shatter_mend(i) : obs_shatter(i, NULL, NULL));
}
/* What a thing of this size and material takes, in joules. */
static RuntimeValue *object_natural(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  const size_t i = chosen_mesh();
  if (i == SIZE_MAX)
    return rt_value_float(0.0);
  const ObsBody body = obs_shatter_body(&scene->meshes.items[i]);
  return rt_value_float((double)obs_body_toughness(&body));
}

/// Colliders of what is selected, by its place among the selected

static Mesh *selected(const RuntimeValue *nth) {
  static int meshes[SCENE_TREE_MAX_NODES];
  const int count = editor_selected_meshes(meshes, SCENE_TREE_MAX_NODES);
  const int n = (int)number_of(nth);
  return n >= 0 && n < count ? &scene->meshes.items[meshes[n]] : NULL;
}
static RuntimeValue *selected_count(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc, (void)argv;
  static int meshes[SCENE_TREE_MAX_NODES];
  return rt_value_int(editor_selected_meshes(meshes, SCENE_TREE_MAX_NODES));
}
static RuntimeValue *selected_moves(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const Mesh *m = selected(argv[0]);
  return rt_value_bool(m && m->mass > 0.0f);
}
static RuntimeValue *selected_collides(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  const Mesh *m = selected(argv[0]);
  return rt_value_bool(m && (m->collider_type || physics_mesh_has_body(m)));
}
static RuntimeValue *collider_match(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  /* Asked for one kind after the other: measured on the first. */
  static const Mesh *of;
  static float match[OBS_COLLIDER_COUNT];
  const Mesh *m = selected(argv[0]);
  const int kind = (int)number_of(argv[1]);
  if (!m || kind < 0 || kind >= OBS_COLLIDER_COUNT)
    return rt_value_float(0.0);
  if (kind <= OBS_COLLIDER_BOX || of != m)
    (void)physics_mesh_match(m, match);
  of = m;
  return rt_value_float((double)match[kind]);
}
static RuntimeValue *collider_set(void *c, int argc, RuntimeValue **argv) {
  (void)c, (void)argc;
  Mesh *m = selected(argv[0]);
  const int kind = (int)number_of(argv[1]);
  if (!m || kind < 0 || kind >= OBS_COLLIDER_COUNT ||
      !physics_mesh_set_collider(m, (ObsColliderKind)kind))
    return no();
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  return yes();
}

/// Drawing a panel

float obs_monad_ui_render_panel(float x, float row, float w) {
  if (!obs_monad_ui_panel_count() || !obs_monad_on_owner_thread()) {
    ed_empty(OBS_ICON_LOADING, "Loading", "Panels are written in Monad,\nwhich is still starting",
             x, row - 260.0f, w, 260.0f);
    return row - 260.0f;
  }
  UiPanel *panel = &s_panels[s_shown < obs_monad_ui_panel_count() ? s_shown : 0];
  if (panel->trouble || !panel->draw) {
    ed_empty(OBS_ICON_WARNING, "This panel stopped",
             panel->trouble ? panel->trouble : "", x, row - 240.0f, w, 240.0f);
    float button;
    if (ed_text_button("Try again", OBS_ICON_ROTATE, x, row - 270.0f, 26.0f, true, &button)) {
      free(panel->trouble);
      panel->trouble = NULL;
    }
    return row - 290.0f;
  }
  follow_selection();
  s_grid_depth = 0;
  s_ui = (typeof(s_ui)){.drawing = true, .panel = panel, .x = x, .w = w,
                        .row = row, .section = hash(0, panel->name)};
  MonadLiveEvaluator *evaluator = obs_monad_engine()->live_evaluator;
  RuntimeValue *result = NULL, *name = rt_value_string(panel->name);
  const bool drawn = name && monad_live_evaluator_call_closure_guarded(
                                 evaluator, panel->draw, 1, &name, &result);
  arena_reset(&g_eval_arena);
  end_row();
  while (s_grid_depth) /* one was left open; the rest is as if it were not */
    s_ui.row = fminf(s_ui.row, s_grids[--s_grid_depth].low);
  s_ui.drawing = false;
  if (!drawn) { /* once, not sixty times a second */
    const char *why = monad_live_evaluator_last_diagnostic(evaluator);
    panel->trouble = strdup(why && *why ? why : "It gave no reason");
  }
  return s_ui.row;
}

/// Runtime hooks


bool obs_monad_ui_register_live_api(MonadLiveEvaluator *evaluator) {
  (void)evaluator;
  /* s string, f number, i whole, b truth, a anything; after > the answer. */
  static const struct {
    const char *name, *signature;
    Host host;
    void *context;
  } functions[] = {
      {"panel-define!", "ssa>b", panel_define, NULL},
      {"panel-show!", "s>b", panel_show, NULL},
      {"toolbar-set!", "a>b", toolbar_set, NULL},
      {"guide-set!", "a>b", guide_set, NULL},
      {"editor-state?", "s>b", state_value, NULL},
      {"editor-command!", "s>b", command_value, NULL},
      {"editor-notify!", "s>b", notify, NULL},
      {"text-aim!", "sffff>b", text_aim, NULL},
      {"text-read!", "s>b", text_read, NULL},
      {"text-put!", "s>b", text_put, NULL},
      {"object-shatter!", ">b", object_break, NULL},
      {"object-mend!", ">b", object_break, (void *)1},
      {"object-natural-toughness", ">f", object_natural, NULL},
      {"selected-meshes", ">i", selected_count, NULL},
      {"selected-moves?", "i>b", selected_moves, NULL},
      {"selected-collides?", "i>b", selected_collides, NULL},
      {"selected-collider-match", "ii>f", collider_match, NULL},
      {"selected-collider!", "ii>b", collider_set, NULL},
      {"world-shape!", "ii>i", world_shape_add, NULL},
      {"dock-toggle!", "s>b", dock_toggle, NULL},
      {"look-show!", "s>b", look_show, NULL},
      {"look-name", ">s", look_name, NULL},
      {"look-keep!", "i>b", look_keep_value, NULL},
      {"ui-looks", "s>b", ui_looks, NULL},
      {"debug-view!", "s>b", debug_view_toggle, NULL},
      {"debug-view-keys", ">s", debug_view_keys, NULL},
      {"ui-debug-view", "s>b", ui_debug_view, NULL},
      {"engine-number", "s>f", engine_number, NULL},
      {"ui-heading", "s>b", ui_heading, NULL},
      {"ui-text", "s>b", ui_text, NULL},
      {"ui-title", "s>b", ui_text, (void *)1},
      {"ui-space", ">b", ui_space, NULL},
      {"ui-grid", "s>b", ui_grid, NULL},
      {"ui-card", "s>b", ui_card, NULL},
      {"ui-end", ">b", ui_end, NULL},
      {"ui-state", "si>i", ui_state, NULL},
      {"ui-state!", "si>i", ui_state, (void *)1},
      {"ui-state-number", "sf>f", ui_state, NULL},
      {"ui-state-number!", "sf>f", ui_state, (void *)1},
      {"ui-value", "ss>b", ui_value, NULL},
      {"ui-number", "sffff>f", ui_number, NULL},
      {"ui-whole", "siii>i", ui_whole, NULL},
      {"ui-switch", "sb>b", ui_switch, NULL},
      {"ui-choice", "sia>i", ui_choice, NULL},
      {"ui-segments", "sia>i", ui_segments, NULL},
      {"ui-chips", "a>i", ui_chips, NULL},
      {"ui-button", "ss>b", ui_button, NULL},
      {"ui-actions", "a>b", ui_actions, NULL},
      {"ui-meter", "sfs>b", ui_meter, NULL},
      {"ui-empty", "sss>b", ui_empty, NULL},
      {"ui-color", "sa>a", ui_three, (void *)1},
      {"ui-vector", "sa>a", ui_three, NULL},
      {"ui-property", "s>b", ui_property, NULL},
      {"ui-properties", "a>b", ui_properties, NULL},
      {"ui-search", "s>s", ui_search, NULL},
      {"ui-matches", "s>i", ui_matches, NULL},
      {"ui-textures", ">b", ui_textures, NULL},
      {"ui-native", "s>b", ui_native, NULL},
      {"ui-selection", ">s", ui_selection, NULL},
      {"property", "s>f", property_number, NULL},
      {"property-part", "si>f", property_number, NULL},
      {"property-text", "s>s", property_text, NULL},
      {"property-here?", "s>b", property_here, NULL},
      {"property!", "sf>b", property_set, NULL},
      {"property-three!", "sfff>b", property_set, NULL},
      {"property-reset!", "s>b", property_reset, NULL},
      {"property-count", ">i", property_count, NULL},
      {"property-name", "i>s", property_name, NULL},
  };
  for (size_t i = 0; i < sizeof(functions) / sizeof(functions[0]); ++i)
    if (!obs_monad_live_editor_publish(functions[i].name, functions[i].signature,
                                       (void *)functions[i].host,
                                       functions[i].context))
      return false;
  return true;
}
