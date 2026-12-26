/// toolbar — modes and views as buttons above the scene, and live figures
#include "toolbar.h"
#include "panel_dock.h"
#include "../monad/ui_api.h"
#include "camera.h"
#include "debug_view.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "scene_buffers.h"
#include "theme.h"
#include "vulkan_setup.h"
#include "window.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/// Buttons

static bool s_figures;

void editor_figures_toggle(void) { s_figures = !s_figures; }
bool editor_figures_shown(void) { return s_figures; }

#define SIZE 28.0f
#define PAD 4.0f
#define GAP 8.0f
#define MARGIN 10.0f
#define PLAY_WIDTH 78.0f
#define SEARCH_WIDTH 214.0f
#define FOLDED 46.0f
#define GROUPS 12

/* A group of buttons that belong together: an entry without an icon starts
 * it and names it. Where there is no room for all of them, the last ones fold
 * into one button with a list; nothing ever goes away. */
typedef struct { size_t first, count; const char *name; bool folded; float x, width; } Group;
typedef struct { float x, y, width, search; bool play; int groups; Group group[GROUPS]; } Bar;

static float group_width(const Group *g) { return g->folded ? FOLDED : (float)g->count * SIZE; }
static bool bar_place(Bar *bar) {
  *bar = (Bar){.play = obs_play_mode_available()};
  const ObsTools *tools = obs_monad_ui_tools();
  for (size_t i = 0; tools && i < tools->count; ++i) {
    if (!tools->items[i].icon || !bar->groups) {
      if (bar->groups == GROUPS)
        break;
      bar->group[bar->groups++] = (Group){.first = i + !tools->items[i].icon, .name = tools->items[i].icon ? "" : tools->items[i].tip};
    }
    if (tools->items[i].icon)
      ++bar->group[bar->groups - 1].count;
  }
  const float left = editor_panel_visible_extent(PANEL_LEFT);
  const float right = (float)context.drawExtent.width - editor_panel_visible_extent(PANEL_RIGHT);
  const float room = right - left - 2.0f * MARGIN;
  float width = bar->play ? PLAY_WIDTH + GAP + 2.0f * PAD : 0.0f;
  for (int g = 0; g < bar->groups; ++g)
    width += group_width(&bar->group[g]) + 2.0f * PAD + (g ? GAP : 0.0f);
  for (int g = bar->groups; g-- > 0 && width > room;)
    if (bar->group[g].count > 1) {
      width -= group_width(&bar->group[g]);
      bar->group[g].folded = true;
      width += group_width(&bar->group[g]);
    }
  bar->search = bar->groups && room - width > SEARCH_WIDTH + GAP + 2.0f * PAD ? SEARCH_WIDTH : 0.0f;
  if (bar->search > 0.0f)
    width += bar->search + GAP + 2.0f * PAD;
  bar->x = roundf((left + right - width) / 2);
  bar->y = (float)context.drawExtent.height - MARGIN - SIZE;
  bar->width = width;
  float x = bar->x + (bar->play ? PLAY_WIDTH + GAP + 2.0f * PAD : 0.0f);
  for (int g = 0; g < bar->groups; ++g) {
    bar->group[g].x = x + PAD;
    bar->group[g].width = group_width(&bar->group[g]);
    x += bar->group[g].width + 2.0f * PAD + GAP;
  }
  return width > 0.0f && width <= room + 1.0f;
}

/// Figures

#define HISTORY 120
static float s_times[HISTORY];
static int s_time;

static void draw_figures(Font *font, float x, float top) {
  const ObsSceneBuffer *buffer = obs_scene_buffer_current();
  float mean = 0.0f, worst = 0.0f;
  for (int i = 0; i < HISTORY; ++i) {
    mean += s_times[i] / HISTORY;
    worst = fmaxf(worst, s_times[i]);
  }
  char lines[6][96];
  int n = 0;
  snprintf(lines[n++], sizeof(lines[0]), "%5.2f ms  %4.0f fps  worst %.1f",
           (double)mean * 1e3, mean > 0.0f ? 1.0 / (double)mean : 0.0,
           (double)worst * 1e3);
  snprintf(lines[n++], sizeof(lines[0]), "%zu meshes  %.2f M triangles",
           scene->meshes.count,
           (double)obs_scene_buffer_triangle_count(buffer) / 1e6);
  snprintf(lines[n++], sizeof(lines[0]), "%zu models  %u distance fields",
           scene->gltf_instance_count, scene->sdf_count);
  snprintf(lines[n++], sizeof(lines[0]), "eye %.2f %.2f %.2f",
           (double)camera.position[0], (double)camera.position[1],
           (double)camera.position[2]);
  const int picked = editor.inspector.selected_mesh_index;
  if (picked >= 0 && picked < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[picked];
    vec3 size;
    vec3 box[2] = {{m->aabbMin[0], m->aabbMin[1], m->aabbMin[2]},
                   {m->aabbMax[0], m->aabbMax[1], m->aabbMax[2]}};
    glm_aabb_transform(box, m->model, box);
    glm_vec3_sub(box[1], box[0], size);
    snprintf(lines[n++], sizeof(lines[0]), "%.60s", m->name ? m->name : "Mesh");
    snprintf(lines[n++], sizeof(lines[0]), "%.2f x %.2f x %.2f m",
             (double)size[0], (double)size[1], (double)size[2]);
  }
  const float line = (float)(font->ascent - font->descent) + 6.0f;
  const float width = 320.0f, graph = 34.0f;
  const float height = (float)n * line + graph + 22.0f;
  Color back = CT.bg;
  back.a = 0.82f;
  ed_frame(x, top - height, width, height, 8.0f, ed_line_color(), back);
  /* One bar per frame; the full height is two frames at 60 Hz. */
  const float step = (width - 20.0f) / HISTORY;
  for (int i = 0; i < HISTORY; ++i) {
    const float t = s_times[(s_time + i) % HISTORY];
    const float h = fmaxf(1.0f, fminf(t / 0.0333f, 1.0f) * graph);
    quad2D((vec2){x + 10.0f + (float)i * step, top - 10.0f - graph},
           (vec2){fmaxf(step - 0.5f, 1.0f), h},
           t > 0.0168f ? CT.warning : CT.success);
  }
  for (int i = 0; i < n; ++i)
    text(font, lines[i], x + 10.0f, top - graph - 26.0f - (float)i * line,
         i == 0 ? CT.text : CT.text_dim);
}

/// Public interface

bool editor_toolbar_contains(double x, double y) {
  Bar bar;
  return !panel_dock_shows(PANEL_DOCK_PICTURE) && bar_place(&bar) && x >= bar.x && x <= bar.x + bar.width && y <= bar.y + SIZE + PAD &&
         y >= bar.y - PAD - (obs_debug_view_current() != OBS_DEBUG_NONE ? 36.0f : 0.0f);
}

/* Until the commands are there, keys do nothing: better said than wondered. */
static void draw_loading(const Bar *bar) {
  if (!obs_editor_booting())
    return;
  const char *label = "Loading commands";
  const float w = measure_text_width(editor.font, label, 1.0f) + 44.0f, h = 26.0f;
  const float x = roundf(bar->x + (bar->width - w) * 0.5f);
  const float y = bar->width > 0.0f ? bar->y - h - 12.0f : bar->y;
  const float beat = 0.55f + 0.45f * sinf((float)glfwGetTime() * 5.0f);
  ed_frame(x, y, w, h, h * 0.5f, ed_line_color(), ed_alpha(CT.bg, 0.92f));
  ed_box(x + 14.0f, y + 9.0f, 8.0f, 8.0f, 4.0f, ed_alpha(CT.accent, beat));
  text(editor.font, label, x + 32.0f, ed_baseline(y, h), CT.text_dim);
}

static void capsule(float x, float y, float w) {
  const float h = SIZE + 2.0f * PAD;
  obs_scroll_surface(x, y - PAD, w, h, NULL);
  ed_shadow(x, y - PAD, w, h, 10.0f);
  ed_frame(x, y - PAD, w, h, 10.0f, ed_line_color(), ed_alpha(CT.bg, 0.96f));
}

static bool lit(const ObsTool *tool) { return *tool->state && obs_monad_ui_state(tool->state); }

static void draw_group(Font *font, const ObsTools *tools, Group *g, float y) {
  if (!tools || g->first + g->count > tools->count || !g->count)
    return;
  capsule(g->x - PAD, y, g->width + 2.0f * PAD);
  const ObsTool *tool = &tools->items[g->first];
  if (!g->folded) {
    for (size_t i = 0; i < g->count; ++i)
      if (ed_icon_button(tool[i].icon, g->x + (float)i * SIZE + 1, y + 1, SIZE - 2, lit(&tool[i]), tool[i].tip, tool[i].command))
        (void)obs_monad_ui_command(tool[i].command);
    return;
  }
  /* Folded: the one that is on stands for all of them. */
  static const char owners[GROUPS];
  const void *owner = &owners[g->first % GROUPS];
  size_t shown = 0;
  bool any = false;
  for (size_t i = 0; i < g->count && !any; ++i)
    if (lit(&tool[i])) {
      shown = i;
      any = true;
    }
  const bool over = ui_hovered(g->x, y, g->width, SIZE) && !ed_ui_active_id;
  if (over || ed_popup_is_open(owner))
    ed_box(g->x, y + 1, g->width, SIZE - 2, ED_RADIUS, ed_mix(CT.bg_deep, CT.border, 0.4f));
  obs_icon_center(tool[shown].icon, g->x, y, SIZE, SIZE, any ? ed_mix(CT.accent, CT.text, 0.55f) : over ? CT.text : CT.text_dim);
  obs_icon_center(OBS_ICON_CHEVRON_DOWN, g->x + SIZE - 5.0f, y, FOLDED - SIZE + 5.0f, SIZE, CT.text_dim);
  if (over && !ed_popup_is_open(NULL))
    ed_tooltip(*g->name ? g->name : "More", NULL, g->x + g->width * 0.5f, y - 10.0f);
  if (over && ed_ui_mclicked) {
    const char *labels[16];
    ObsIcon icons[16];
    const int n = g->count < 16 ? (int)g->count : 16;
    float widest = 0.0f;
    for (int i = 0; i < n; ++i) {
      labels[i] = tool[i].tip;
      icons[i] = tool[i].icon;
      widest = fmaxf(widest, measure_text_width(font, labels[i], 1.0f));
    }
    ed_popup_open(owner, g->x - PAD, y - PAD, widest + 62.0f, SIZE + 2.0f * PAD, labels, icons, n, any ? (int)shown : -1);
  }
  int picked;
  if (ed_popup_take(owner, &picked) && picked < (int)g->count)
    (void)obs_monad_ui_command(tool[picked].command);
}

/* Whatever has no button has a name. */
static void draw_search(Font *font, float x, float y, float w) {
  capsule(x, y, w);
  const bool over = ui_hovered(x, y - PAD, w, SIZE + 2.0f * PAD) && !ed_ui_active_id;
  obs_icon_center(OBS_ICON_SEARCH, x + 4.0f, y, SIZE, SIZE, over ? CT.text : CT.text_dim);
  (void)ed_text_fit("Do anything", x + 34.0f, ed_baseline(y, SIZE), w - 76.0f, over ? CT.text : CT.text_dim);
  const char *key = ed_command_key("editor-show-commands-command");
  if (key)
    (void)ed_key_cap(key, x + w - 14.0f - measure_text_width(font, key, 1.0f) - 6.0f, ed_baseline(y, SIZE));
  if (over && ed_ui_mclicked)
    (void)obs_monad_ui_command("editor-show-commands-command");
}

/* While one looks behind the picture: what that is, and how to leave. */
static void draw_view(Font *font, const Bar *bar) {
  const ObsDebugViewInfo *view = obs_debug_view_info(obs_debug_view_current());
  const float seen = obs_debug_view_presence();
  if (!view || seen < 0.05f)
    return;
  char line[160];
  ObsDebugTree tree;
  obs_debug_view_tree(&tree);
  if (view->key == 'T' && tree.nodes)
    snprintf(line, sizeof(line), "%s:  %d boxes, %d deep", view->name, tree.nodes, tree.levels);
  else
    snprintf(line, sizeof(line), "%s:  %s", view->name, view->note);
  const float w = fminf(measure_text_width(font, line, 1.0f) + 78.0f, bar->width), h = 28.0f;
  const float x = roundf(bar->x + (bar->width - w) * 0.5f), y = bar->y - PAD - h - 8.0f;
  ed_frame(x, y, w, h, h * 0.5f, ed_alpha(CT.accent, 0.6f * seen), ed_alpha(CT.bg, 0.92f * seen));
  obs_icon_center(obs_icon_named(view->icon), x + 6.0f, y, h, h, ed_alpha(CT.accent, seen));
  (void)ed_text_fit(line, x + 38.0f, ed_baseline(y, h), w - 74.0f, ed_alpha(CT.text, seen));
  if (ed_icon_button(OBS_ICON_CLOSE, x + w - h, y + 3.0f, h - 6.0f, false, "Back to the picture", NULL))
    obs_debug_view_show(OBS_DEBUG_NONE);
}

void editor_toolbar_render(Font *font) {
  s_times[s_time] = ed_ui_dt;
  s_time = (s_time + 1) % HISTORY;
  obs_debug_view_follow(editor.inspector.selected_mesh_index);
  if (!font)
    return;
  const float top = (float)context.drawExtent.height - MARGIN;
  if (s_figures)
    draw_figures(font, editor_panel_visible_extent(PANEL_LEFT) + MARGIN,
                 top - SIZE - 10.0f);
  Bar bar;
  const bool fits = bar_place(&bar);
  draw_loading(&bar);
  if (!fits)
    return;
  float x = bar.x;
  if (bar.play) {
    const float w = PLAY_WIDTH + 2.0f * PAD, h = SIZE + 2.0f * PAD, y = bar.y - PAD;
    const bool over = ui_hovered(x, y, w, h) && !ed_ui_active_id;
    ed_shadow(x, y, w, h, 10.0f);
    ed_box(x, y, w, h, 10.0f, over ? ed_mix(CT.success, CT.text, 0.2f) : CT.success);
    obs_icon_draw(OBS_ICON_PLAY, x + 9.0f + PAD, bar.y + 5.0f, OBS_ICON_SIZE, CT.bg_deepest);
    text(font, "Play", x + 32.0f + PAD, ed_baseline(bar.y, SIZE), CT.bg_deepest);
    if (over)
      ed_tooltip("Walk around in it, Esc comes back", NULL, x + w * 0.5f, y - 6.0f);
    if (over && ed_ui_mclicked)
      obs_set_playing(true);
    x += w + GAP;
  }
  const ObsTools *tools = obs_monad_ui_tools();
  for (int g = 0; g < bar.groups; ++g)
    draw_group(font, tools, &bar.group[g], bar.y);
  if (bar.search > 0.0f)
    draw_search(font, bar.x + bar.width - bar.search - 2.0f * PAD, bar.y, bar.search + 2.0f * PAD);
  draw_view(font, &bar);
}
