/// toolbar — modes and views as buttons above the scene, and live figures
#include "toolbar.h"
#include "../monad/ui_api.h"
#include "camera.h"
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
#define GAP 13.0f
#define MARGIN 10.0f
#define PLAY_WIDTH 78.0f

typedef struct { float x, y, width; bool play; } Bar;

/* Centred between the side panels, and gone when they leave no room. */
static bool bar_place(Bar *bar) {
  bar->play = obs_play_mode_available();
  float width = bar->play ? PLAY_WIDTH + GAP : 0.0f;
  const ObsTools *tools = obs_monad_ui_tools();
  for (size_t i = 0; tools && i < tools->count; ++i)
    width += tools->items[i].icon ? SIZE : GAP;
  const float left = editor_panel_visible_extent(PANEL_LEFT);
  const float right = (float)context.drawExtent.width -
                      editor_panel_visible_extent(PANEL_RIGHT);
  bar->x = roundf((left + right - width) / 2);
  bar->y = (float)context.drawExtent.height - MARGIN - SIZE;
  bar->width = width;
  return width > 0.0f && right - left > width + 2 * MARGIN;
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
  return bar_place(&bar) && x >= bar.x - 4 && x <= bar.x + bar.width + 4 &&
         y >= bar.y - 4 && y <= bar.y + SIZE + 4;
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

void editor_toolbar_render(Font *font) {
  s_times[s_time] = ed_ui_dt;
  s_time = (s_time + 1) % HISTORY;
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
  obs_scroll_surface(bar.x - 5, bar.y - 5, bar.width + 10, SIZE + 10, NULL);
  ed_shadow(bar.x - 5, bar.y - 5, bar.width + 10, SIZE + 10, 10.0f);
  ed_frame(bar.x - 5, bar.y - 5, bar.width + 10, SIZE + 10, 10.0f,
           ed_line_color(), ed_alpha(CT.bg, 0.96f));
  float x = bar.x;
  if (bar.play) {
    const bool over = ui_hovered(x, bar.y, PLAY_WIDTH, SIZE) && !ed_ui_active_id;
    ed_box(x, bar.y, PLAY_WIDTH, SIZE, ED_RADIUS,
           over ? ed_mix(CT.success, CT.text, 0.2f) : CT.success);
    obs_icon_draw(OBS_ICON_PLAY, x + 9.0f, bar.y + 5.0f, OBS_ICON_SIZE,
                  CT.bg_deepest);
    text(font, "Play", x + 32.0f, ed_baseline(bar.y, SIZE), CT.bg_deepest);
    if (over)
      ed_tooltip("Walk around in it, Esc comes back", NULL, x + PLAY_WIDTH * 0.5f,
                 bar.y - 10.0f);
    if (over && ed_ui_mclicked)
      obs_set_playing(true);
    x += PLAY_WIDTH + GAP;
  }
  const ObsTools *tools = obs_monad_ui_tools();
  for (size_t i = 0; tools && i < tools->count; ++i) {
    const ObsTool *tool = &tools->items[i];
    if (!tool->icon) {
      quad2D((vec2){x + floorf(GAP / 2), bar.y + 5}, (vec2){1, SIZE - 10},
             ed_line_color());
      x += GAP;
      continue;
    }
    if (ed_icon_button(tool->icon, x + 1, bar.y + 1, SIZE - 2,
                       *tool->state && obs_monad_ui_state(tool->state),
                       tool->tip, tool->command))
      (void)obs_monad_ui_command(tool->command);
    x += SIZE;
  }
}
