/// code_lens — the Monad behind whatever is under the pointer, to read and change
//
// The text is the definition as its file has it. When it is whole and the
// typing pauses it runs, along with everything that uses it, while the panels
// keep their state. The file changes only when it is saved.
#include "code_lens.h"
#include "../monad/live_editor.h"
#include "../monad/source_index.h"
#include "../monad/ui_api.h"
#include "editor_internal.h"
#include "text_editor.h"
#include "widgets.h"
#include "window.h"

#define PAUSE 0.35 /* seconds without a key before it runs */
#define HEADER 34.0f
#define FOOTER 30.0f
#define INSET 12.0f
#define WAY 8

/// State

typedef struct {
  float x, y, w, h;
  char command[96], panel[96], literal[96];
} Offer;

typedef enum { AS_SAVED, RUNNING, UNFINISHED, TROUBLE } Status;

static struct {
  bool on, open, held;
  Offer offered, last, shown; /* this frame, the one before, in the lens */
  ObsSourceIndex *index;
  char way[WAY][128]; /* from the outermost to the one shown */
  int way_count, at;
  char name[128], path[256];
  size_t line;
  char *saved; /* what the file says */
  TextEditorState area;
  uint64_t seen, ran; /* counts of edits */
  double edited;
  Status status;
  char note[512];
  float x, y, w, h;
} s;

/* Changed but not saved. They stay in effect, so they are shown again. */
static struct {
  char name[128];
  char *text;
} s_drafts[32];

static const char *draft_of(const char *name) {
  for (size_t i = 0; i < sizeof(s_drafts) / sizeof(s_drafts[0]); ++i)
    if (s_drafts[i].text && strcmp(s_drafts[i].name, name) == 0)
      return s_drafts[i].text;
  return NULL;
}

/* NULL takes it away. */
static void set_draft(const char *name, const char *text) {
  size_t spare = SIZE_MAX, at = SIZE_MAX;
  for (size_t i = 0; i < sizeof(s_drafts) / sizeof(s_drafts[0]); ++i)
    if (!s_drafts[i].text)
      spare = spare == SIZE_MAX ? i : spare;
    else if (strcmp(s_drafts[i].name, name) == 0)
      at = i;
  if (at == SIZE_MAX)
    at = spare;
  if (at == SIZE_MAX)
    return;
  free(s_drafts[at].text);
  s_drafts[at].text = text ? strdup(text) : NULL;
  snprintf(s_drafts[at].name, sizeof(s_drafts[at].name), "%s", name);
}

static bool read_index(void) {
  const char *paths[12];
  const size_t count = obs_monad_live_editor_sources(paths);
  if (!count)
    return false;
  obs_source_index_free(s.index);
  s.index = obs_source_index_open(paths, count);
  return s.index != NULL;
}

/// Showing

static void save(void);
static void run(void);
static void go(bool back);

static bool show(int at) {
  const ObsDefinition *d = obs_source_index_find(s.index, s.way[at]);
  if (!d)
    return false;
  s.at = at;
  snprintf(s.name, sizeof(s.name), "%s", d->name);
  snprintf(s.path, sizeof(s.path), "%s", d->path);
  s.line = d->line;
  free(s.saved);
  s.saved = strdup(d->text);
  const char *draft = draft_of(d->name);
  const char *text = draft ? draft : d->text;
  text_area_set(&s.area, text, strlen(text));
  s.area.lisp = true;
  s.area.save = save;
  s.area.run = run;
  s.area.quit = code_lens_close;
  s.area.definition = go;
  s.seen = s.ran = s.area.changes;
  s.status = draft ? RUNNING : AS_SAVED;
  s.note[0] = '\0';
  size_t from, to;
  const char *sought = *s.shown.literal ? s.shown.literal : s.shown.command;
  if (*sought && obs_source_find_string(text, sought, &from, &to)) {
    s.area.glow = rope_byte_to_char(s.area.buf.rope, from);
    s.area.glow_end = rope_byte_to_char(s.area.buf.rope, to);
    text_area_go(&s.area, s.area.glow + 1);
  }
  return true;
}

static void put_way(const ObsDefinition *const *found, size_t count) {
  s.way_count = 0;
  for (size_t i = 0; i < count && i < WAY; ++i)
    snprintf(s.way[s.way_count++], sizeof(s.way[0]), "%s", found[i]->name);
}

static bool show_offer(const Offer *offer, bool held) {
  if (!s.index && !read_index())
    return false;
  s.shown = *offer;
  const ObsDefinition *found[WAY];
  size_t count = 0;
  if (*offer->command) {
    count = obs_source_index_trace(s.index, "toolbar-set!", offer->command,
                                   found, WAY - 1);
    if (!count && obs_monad_ui_panel_count()) /* or in the panel */
      count = obs_source_index_trace(
          s.index, obs_monad_ui_panel_procedure(obs_monad_ui_panel_shown()),
          offer->command, found, WAY - 1);
    const ObsDefinition *command =
        obs_source_index_find(s.index, offer->command);
    if (command)
      found[count++] = command;
  } else {
    count = obs_source_index_trace(s.index, offer->panel, offer->literal, found,
                                   WAY);
    /* Words made up on the way are in no string; its panel is still known. */
    const ObsDefinition *panel = obs_source_index_find(s.index, offer->panel);
    if (!count && panel)
      found[count++] = panel;
  }
  if (!count)
    return false;
  put_way(found, count);
  if (!show(s.way_count - 1))
    return false;
  s.open = true;
  s.held = held;
  if (held)
    text_area_focus(&s.area);
  else
    text_area_blur(&s.area);
  return true;
}

/* Another definition from here, with a way back. */
static bool show_name(const char *name) {
  if (!obs_source_index_find(s.index, name))
    return false;
  if (s.at + 1 == WAY) {
    memmove(s.way[0], s.way[1], sizeof(s.way[0]) * (WAY - 1));
    --s.at;
  }
  snprintf(s.way[s.at + 1], sizeof(s.way[0]), "%s", name);
  s.way_count = s.at + 2;
  return show(s.at + 1);
}

static void go(bool back) {
  if (back) {
    if (s.at > 0)
      (void)show(s.at - 1);
    return;
  }
  char name[128];
  text_area_symbol(&s.area, name, sizeof(name));
  /* A string may name a command. */
  if (*name && strcmp(name, s.name) != 0 && !show_name(name)) {
    s.status = s.status == AS_SAVED ? AS_SAVED : s.status;
    snprintf(s.note, sizeof(s.note), "%s is not written in Monad here", name);
  }
}

bool code_lens_open(const char *name) {
  if (!s.index && !read_index())
    return false;
  if (!obs_source_index_find(s.index, name))
    return false;
  s.shown = (Offer){.x = (float)ed_ui_mx, .y = (float)ed_ui_my};
  s.way_count = 1;
  snprintf(s.way[0], sizeof(s.way[0]), "%s", name);
  s.open = s.held = show(0);
  if (s.open)
    text_area_focus(&s.area);
  return s.open;
}

void code_lens_close(void) {
  text_area_blur(&s.area);
  s.open = s.held = false;
}

/// Running and saving

static void run_text(const char *text) {
  const double from = glfwGetTime();
  const char *why = NULL;
  size_t count = 0, line = 0;
  char name[128];
  bool procedure;
  s.ran = s.area.changes;
  if (!obs_monad_live_editor_redefine(s.index, text, draft_of, &count, &line,
                                      &why)) {
    s.status = TROUBLE;
    s.area.bad_line = line;
    snprintf(s.note, sizeof(s.note), "%s", why && *why ? why : "It gave no reason");
    return;
  }
  s.area.bad_line = 0;
  if (obs_source_form_name(text, name, sizeof(name), &procedure))
    set_draft(name, strcmp(text, s.saved) == 0 ? NULL : text);
  s.status = strcmp(text, s.saved) == 0 ? AS_SAVED : RUNNING;
  snprintf(s.note, sizeof(s.note), "Ran %zu definition%s in %.0f ms", count,
           count == 1 ? "" : "s", (glfwGetTime() - from) * 1e3);
}

static bool s_run_wanted, s_save_wanted;

/* Not from here: the key that asked is itself a running procedure. */
static void run(void) { s_run_wanted = true; }
static void save(void) { s_run_wanted = s_save_wanted = true; }

static void save_now(void) {
  s_save_wanted = false;
  if (s.status == TROUBLE || s.status == UNFINISHED) {
    message(MSG_WARNING, "Not saved: it does not run yet");
    return;
  }
  char *text = text_area_copy(&s.area, NULL);
  const ObsDefinition *d = obs_source_index_find(s.index, s.name);
  const char *trouble = !text || !d ? "Its definition is gone"
                                    : obs_source_replace(d, text);
  if (trouble) {
    message(MSG_ERROR, trouble);
  } else {
    char done[320];
    snprintf(done, sizeof(done), "Saved %s to %s", s.name, s.path);
    message(MSG_INFO, done);
    set_draft(s.name, NULL);
    free(s.saved);
    s.saved = text;
    text = NULL;
    s.status = AS_SAVED;
    s.note[0] = '\0';
    (void)read_index();
  }
  free(text);
}

static void put_back(void) {
  char *saved = strdup(s.saved);
  if (saved) {
    text_area_set(&s.area, saved, strlen(saved));
    run_text(saved);
    s.seen = s.ran = s.area.changes;
  }
  free(saved);
}

void code_lens_update(float dt) {
  if (!s.open)
    return;
  text_area_update(&s.area, dt);
  const double now = glfwGetTime();
  if (s.area.changes != s.seen) {
    s.seen = s.area.changes;
    s.edited = now;
    s.note[0] = '\0';
  }
  const bool asked = s_run_wanted;
  if (s.area.changes == s.ran && !asked)
    return;
  if (!asked && now - s.edited < PAUSE)
    return;
  s_run_wanted = false;
  char *text = text_area_copy(&s.area, NULL);
  if (!text)
    return;
  char name[128];
  bool procedure;
  const ObsFormState state = obs_source_form_state(text);
  if (state != OBS_FORM_WHOLE) {
    s.status = UNFINISHED;
    s.ran = s.area.changes;
    snprintf(s.note, sizeof(s.note), "%s",
             state == OBS_FORM_OPEN    ? "Something is not closed yet"
             : state == OBS_FORM_EXTRA ? "There is more than one form here"
                                       : "There is nothing here");
  } else if (!asked && obs_source_form_name(text, name, sizeof(name), &procedure) &&
             strcmp(name, s.name) != 0) {
    /* Half a new name would leave a definition behind for every key. */
    s.status = UNFINISHED;
    s.ran = s.area.changes;
    snprintf(s.note, sizeof(s.note), "Another name: run it when it is done");
  } else {
    run_text(text);
    s.seen = s.area.changes;
  }
  free(text);
  if (s_save_wanted)
    save_now();
}

/// Pointer

bool code_lens_on(void) { return s.on; }

void code_lens_toggle(void) {
  s.on = !s.on;
  if (!s.on)
    code_lens_close();
  else
    message(MSG_INFO, "Point at anything to see its code, click to change it");
}

bool code_lens_contains(double x, double y) {
  return s.open && x >= s.x && x <= s.x + s.w && y >= s.y && y <= s.y + s.h;
}

void ed_lens_offer(float x, float y, float w, float h, const char *command,
                   const char *panel, const char *literal) {
  if (obs_editor_booting() || !ui_hovered(x, y, w, h) || ed_ui_active_id ||
      code_lens_contains(ed_ui_mx, ed_ui_my))
    return;
  if (s.offered.w > 0.0f && s.offered.command[0] && !command)
    return; /* a button is more than the row it is in */
  if (command && strcmp(command, "editor-code-lens-command") == 0)
    return; /* it has to work, to get out again */
  s.offered = (Offer){.x = x, .y = y, .w = w, .h = h};
  snprintf(s.offered.command, sizeof(s.offered.command), "%s", command ? command : "");
  snprintf(s.offered.panel, sizeof(s.offered.panel), "%s", panel ? panel : "");
  snprintf(s.offered.literal, sizeof(s.offered.literal), "%s", literal ? literal : "");
}

static bool same(const Offer *a, const Offer *b) {
  return strcmp(a->command, b->command) == 0 &&
         strcmp(a->panel, b->panel) == 0 && strcmp(a->literal, b->literal) == 0;
}

bool code_lens_hold(void) {
  const Offer at = s.last;
  return at.w > 0.0f && show_offer(&at, true);
}

static bool s_press; /* ours, kept from what lies below */

void code_lens_begin(void) {
  s.offered = (Offer){0};
  s_press = false;
  if (!ed_ui_mclicked)
    return;
  if (code_lens_contains(ed_ui_mx, ed_ui_my)) {
    s_press = true;
    ed_ui_mclicked = false;
  } else if (s.on && s.last.w > 0.0f && code_lens_hold())
    ed_ui_mclicked = false;
}

bool code_lens_mouse_button(int button, int action) {
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE &&
      s.area.selecting)
    (void)text_area_press(&s.area, false, (float)ed_ui_mx, (float)ed_ui_my);
  if (action != GLFW_PRESS)
    return false;
  const bool inside = code_lens_contains(ed_ui_mx, ed_ui_my);
  if (button == GLFW_MOUSE_BUTTON_RIGHT)
    return inside || code_lens_hold();
  if (!inside) {
    /* The keyboard goes where the click goes. */
    text_area_blur(&s.area);
    return false;
  }
  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    ed_ui_mdown = ed_ui_mclicked = true;
    if (text_area_press(&s.area, true, (float)ed_ui_mx, (float)ed_ui_my))
      s.held = true;
  }
  return true;
}

/// Drawing

static void wheel(double dx, double dy) {
  (void)dx;
  text_area_scroll(&s.area, dy);
}

static void place(void) {
  const float sw = (float)context.drawExtent.width;
  const float sh = (float)context.drawExtent.height;
  const float lh = text_area_line_height();
  char *text = text_area_copy(&s.area, NULL);
  size_t longest = 0, lines = 1;
  for (const char *p = text; p && *p;) {
    const size_t n = strcspn(p, "\n");
    longest = n > longest ? n : longest;
    lines += p[n] == '\n';
    p += n + (p[n] == '\n');
  }
  free(text);
  const float space = character_width(editor.font, ' ');
  float crumbs = 130.0f;
  for (int i = 0; i < s.way_count; ++i)
    crumbs += (float)strlen(s.way[i]) * space + 26.0f;
  s.w = roundf(clampf(fmaxf((float)(longest + 3) * space, crumbs) + 2.0f * INSET, 460.0f,
                      fmaxf(460.0f, fminf(sw * 0.55f, 900.0f))));
  s.h = roundf(HEADER + FOOTER + 14.0f +
               clampf((float)lines * lh, 2.0f * lh, sh * 0.55f));
  const Offer *o = &s.shown;
  if (o->y > sh - 60.0f) { /* a bar at the top: below it */
    s.x = o->x + o->w * 0.5f - s.w * 0.5f;
    s.y = o->y - 14.0f - s.h;
  } else { /* otherwise beside it */
    s.x = o->x - s.w - 26.0f;
    if (s.x < 8.0f)
      s.x = o->x + o->w + 26.0f;
    s.y = o->y + o->h + 30.0f - s.h;
  }
  s.x = roundf(clampf(s.x, 8.0f, fmaxf(8.0f, sw - s.w - 8.0f)));
  s.y = roundf(clampf(s.y, 30.0f, fmaxf(30.0f, sh - s.h - 8.0f)));
}

static float hint(const char *what, const char *command, float x, float y) {
  const char *key = ed_command_key(command);
  if (!key)
    return x;
  x += ed_key_cap(key, x, y - 6.0f) + 6.0f;
  text(editor.font, what, x, y, CT.text_dim);
  return x + measure_text_width(editor.font, what, 1.0f) + 16.0f;
}

void code_lens_render(void) {
  s.last = s.offered;
  if (!editor.font)
    return;
  if (s.on && !s.held && s.last.w > 0.0f &&
      (!s.open || !same(&s.last, &s.shown)))
    if (!show_offer(&s.last, false))
      s.open = false;
  if (s.on && s.last.w > 0.0f) /* what a click would take */
    ed_frame(s.last.x - 2.0f, s.last.y - 2.0f, s.last.w + 4.0f, s.last.h + 4.0f,
             ED_RADIUS, CT.accent, ed_alpha(CT.accent, 0.10f));
  if (!s.open)
    return;
  ed_ui_mclicked |= s_press;
  place();
  obs_scroll_surface(s.x, s.y, s.w, s.h, wheel);
  ed_shadow(s.x, s.y, s.w, s.h, ED_RADIUS + 2.0f);
  ed_frame(s.x, s.y, s.w, s.h, ED_RADIUS + 2.0f,
           text_area_focused(&s.area) ? CT.accent : ed_line_color(), CT.bg_alt);

  /* The way here; any step of it can be gone to. */
  const float top = s.y + s.h - HEADER;
  float right = s.x + s.w - 8.0f;
#define BUTTON(icon, tip, command)                                             \
  ed_icon_button(icon, right -= 28.0f, top + 3.0f, 28.0f, false, tip, command)
  if (s.held && BUTTON(OBS_ICON_CLOSE, "Close", NULL)) {
    code_lens_close();
    return;
  }
  if (s.held && s.status != AS_SAVED) {
    if (BUTTON(OBS_ICON_SAVE, "Save it to its file", NULL))
      save();
    if (BUTTON(OBS_ICON_UNDO, "Back to what is saved", NULL))
      put_back();
  }
#undef BUTTON
  float x = s.x + INSET;
  obs_icon_draw(OBS_ICON_FILE_CODE, x, top + 7.0f, OBS_ICON_SIZE, CT.accent);
  x += OBS_ICON_SIZE + 8.0f;
  /* When they do not all fit the outer ones go. */
  int first = 0;
  float all = 0.0f;
  for (int i = s.way_count - 1; i >= 0; --i) {
    all += measure_text_width(editor.font, s.way[i], 1.0f) + 26.0f;
    if (x + all > right && i < s.at) {
      first = i + 1;
      break;
    }
  }
  for (int i = first; i < s.way_count && x < right - 20.0f; ++i) {
    const float w =
        fminf(measure_text_width(editor.font, s.way[i], 1.0f), right - x);
    const bool over = ui_hovered(x, top, w, HEADER);
    (void)ed_text_fit(s.way[i], x, ed_baseline(top, HEADER), w,
                      i == s.at || over ? CT.text : CT.text_dim);
    if (over && ed_ui_mclicked && i != s.at) {
      s.held = true;
      if (show(i))
        text_area_focus(&s.area);
      return;
    }
    x += w + 5.0f;
    if (i + 1 < s.way_count)
      obs_icon_draw(OBS_ICON_CHEVRON_RIGHT, x, top + 9.0f, 16.0f, CT.text_dim);
    x += 21.0f;
  }
  quad2D((vec2){s.x + 1.0f, top}, (vec2){s.w - 2.0f, 1.0f}, ed_line_color());

  text_area_draw(&s.area, s.x + INSET, s.y + FOOTER + 4.0f, s.w - 2.0f * INSET,
                 s.h - HEADER - FOOTER - 10.0f);

  /* How it is going, or else what can be done. */
  const float base = s.y + 10.0f;
  const char *stopped = NULL;
  const size_t panel = obs_monad_ui_panel_shown();
  if (panel < obs_monad_ui_panel_count())
    stopped = obs_monad_ui_panel_trouble(panel);
  const char *said = s.status != AS_SAVED && stopped ? stopped : s.note;
  x = s.x + INSET;
  if (*said) {
    const bool bad = s.status == TROUBLE || said == stopped;
    char one[256]; /* only what fits on a line */
    snprintf(one, sizeof(one), "%.*s", (int)strcspn(said, "\n"), said);
    obs_icon_draw(bad ? OBS_ICON_ERROR
                  : s.status == UNFINISHED ? OBS_ICON_EDIT_MODE
                                           : OBS_ICON_SUCCESS,
                  x, s.y + 5.0f, OBS_ICON_SIZE,
                  bad                      ? CT.error
                  : s.status == UNFINISHED ? CT.warning
                                           : CT.success);
    (void)ed_text_fit(one, x + 28.0f, base, s.w - 2.0f * INSET - 28.0f,
                      bad ? CT.error : CT.text_dim);
  } else if (text_area_focused(&s.area)) {
    x = hint("save", "text-save-buffer-command", x, base);
    x = hint("definition", "text-definition-command", x, base);
    (void)hint("leave", "text-quit-command", x, base);
  } else {
    char where[320];
    const char *file = strrchr(s.path, '/');
    snprintf(where, sizeof(where), "%s:%zu   %s", file ? file + 1 : s.path,
             s.line, "Click to change it");
    (void)ed_text_fit(where, x, base, s.w - 2.0f * INSET, CT.text_dim);
  }
  if (s_press)
    ed_ui_mclicked = false;
}

void code_lens_cleanup(void) {
  text_area_free(&s.area);
  obs_source_index_free(s.index);
  free(s.saved);
  for (size_t i = 0; i < sizeof(s_drafts) / sizeof(s_drafts[0]); ++i)
    free(s_drafts[i].text);
  memset(s_drafts, 0, sizeof(s_drafts));
  memset(&s, 0, sizeof(s));
}
