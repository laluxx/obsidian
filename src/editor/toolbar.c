/// toolbar — modes and views as buttons above the scene, and live figures
#include "toolbar.h"
#include "camera.h"
#include "editor.h"
#include "editor_fields.h"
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

static void press_play(void) { obs_set_playing(true); }
static void press_object(void) {
  if (editor.mesh_edit_mode)
    editor_toggle_mesh_edit_mode();
}
static void press_edit(void) {
  if (!editor.mesh_edit_mode)
    editor_toggle_mesh_edit_mode();
}
static bool in_object(void) { return !editor.mesh_edit_mode; }
static bool in_edit(void) { return editor.mesh_edit_mode; }
static void press_move(void) { gizmo.mode = GIZMO_MODE_TRANSLATE; }
static void press_turn(void) { gizmo.mode = GIZMO_MODE_ROTATE; }
static void press_scale(void) { gizmo.mode = GIZMO_MODE_SCALE; }
static bool in_move(void) { return gizmo.mode == GIZMO_MODE_TRANSLATE; }
static bool in_turn(void) { return gizmo.mode == GIZMO_MODE_ROTATE; }
static bool in_scale(void) { return gizmo.mode == GIZMO_MODE_SCALE; }
static void press_objects(void) { editor_toggle_panel(PANEL_LEFT); }
static bool in_objects(void) { return editor_panel_is_open(PANEL_LEFT); }
static void press_tab(bool world) {
  if (editor_panel_is_open(PANEL_RIGHT) && editor.inspector.show_world == world) {
    editor_close_panel(PANEL_RIGHT);
    return;
  }
  editor.inspector.show_world = world;
  editor_open_panel(PANEL_RIGHT);
}
static void press_properties(void) { press_tab(false); }
static void press_world(void) { press_tab(true); }
static bool in_properties(void) {
  return editor_panel_is_open(PANEL_RIGHT) && !editor.inspector.show_world;
}
static bool in_world(void) {
  return editor_panel_is_open(PANEL_RIGHT) && editor.inspector.show_world;
}

/* A button either flips a flag or presses something that says if it is on. */
static struct Button {
  const char *icon, *tip;
  void (*press)(void);
  bool (*lit)(void);
  bool *flag;
  int group;
  int32_t texture;
} s_buttons[] = {
    {"play", "Play  Esc", press_play, NULL, NULL, 0, -1},
    {"outliner", "Objects  C-a", press_objects, in_objects, NULL, 1, -1},
    {"object_datamode", "Object mode  Tab", press_object, in_object, NULL, 2, -1},
    {"editmode_hlt", "Edit mode  Tab", press_edit, in_edit, NULL, 2, -1},
    {"empty_arrows", "Move  w", press_move, in_move, NULL, 3, -1},
    {"file_refresh", "Turn  q", press_turn, in_turn, NULL, 3, -1},
    {"fullscreen_enter", "Scale  e", press_scale, in_scale, NULL, 3, -1},
    {"snap_on", "Snap to steps  Ctrl flips", NULL, NULL, &gizmo.snap, 3, -1},
    {"light_sun", "Shadows  l", NULL, NULL, &shadowsEnabled, 4, -1},
    {"mat_sphere_sky", "Sky light  t", NULL, NULL, &iblLightingEnabled, 4, -1},
    {"image_background", "Sky picture  C-c s", NULL, NULL, &skyboxEnabled, 4, -1},
    {"world", "World: sun, air, lens, picture", press_world, in_world, NULL, 5, -1},
    {"preferences", "Properties  C-e", press_properties, in_properties, NULL, 5, -1},
    {"info", "Live figures", NULL, NULL, &s_figures, 5, -1}};
#define BUTTONS (int)(sizeof(s_buttons) / sizeof(s_buttons[0]))

#define SIZE 28.0f
#define GAP 12.0f
#define MARGIN 10.0f
#define ICON 16.0f

typedef struct { float x, y, width; } Bar;

static bool offered(int i) {
  return s_buttons[i].press != press_play || obs_play_mode_available();
}

/* Centred between the side panels, and gone when they leave no room. */
static bool bar_place(Bar *bar) {
  float width = 0.0f;
  int last = -1;
  for (int i = 0; i < BUTTONS; ++i) {
    if (!offered(i))
      continue;
    width += SIZE + (last >= 0 && s_buttons[i].group != last ? GAP : 0.0f);
    last = s_buttons[i].group;
  }
  const float left = editor_panel_visible_extent(PANEL_LEFT);
  const float right = (float)context.drawExtent.width -
                      editor_panel_visible_extent(PANEL_RIGHT);
  *bar = (Bar){roundf((left + right - width) / 2),
               (float)context.drawExtent.height - MARGIN - SIZE, width};
  return right - left > width + 2 * MARGIN;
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
  exQuad2D((vec2){x, top - height}, (vec2){width, height}, (vec4){8, 8, 8, 8},
           0.0f, back, back);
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

void editor_toolbar_init(void) {
  for (int i = 0; i < BUTTONS; ++i) {
    char path[128];
    snprintf(path, sizeof(path), "./assets/blender-icons/%s.svg",
             s_buttons[i].icon);
    s_buttons[i].texture =
        texture_pool_add_svg(&context, path, (int)ICON, (int)ICON);
  }
}

bool editor_toolbar_contains(double x, double y) {
  Bar bar;
  return bar_place(&bar) && x >= bar.x - 4 && x <= bar.x + bar.width + 4 &&
         y >= bar.y - 4 && y <= bar.y + SIZE + 4;
}

void editor_toolbar_render(Font *font) {
  const EditorPointer pointer = editor_pointer();
  s_times[s_time] = pointer.dt;
  s_time = (s_time + 1) % HISTORY;
  if (!font)
    return;
  const float top = (float)context.drawExtent.height - MARGIN;
  if (s_figures)
    draw_figures(font, editor_panel_visible_extent(PANEL_LEFT) + MARGIN,
                 top - SIZE - 10.0f);
  Bar bar;
  if (!bar_place(&bar))
    return;
  Color back = CT.bg;
  back.a = 0.88f;
  exQuad2D((vec2){bar.x - 4, bar.y - 4}, (vec2){bar.width + 8, SIZE + 8},
           (vec4){9, 9, 9, 9}, 0.0f, back, back);

  float x = bar.x;
  int last = -1;
  const struct Button *over = NULL;
  float over_x = 0.0f;
  for (int i = 0; i < BUTTONS; ++i) {
    const struct Button *b = &s_buttons[i];
    if (!offered(i))
      continue;
    if (last >= 0 && b->group != last) {
      quad2D((vec2){x + GAP / 2 - 0.5f, bar.y + 5}, (vec2){1, SIZE - 10}, CT.border);
      x += GAP;
    }
    last = b->group;
    const bool lit = b->flag ? *b->flag : b->lit && b->lit();
    const bool hovered = pointer.x >= x && pointer.x < x + SIZE &&
                         pointer.y >= bar.y && pointer.y < bar.y + SIZE;
    const bool play = b->press == press_play;
    if (lit || hovered || play) {
      Color fill = play ? CT.success : lit ? CT.accent : CT.bg_alt;
      if (play || lit)
        fill.a = hovered ? 1.0f : 0.8f;
      exQuad2D((vec2){x + 1, bar.y + 1}, (vec2){SIZE - 2, SIZE - 2},
               (vec4){6, 6, 6, 6}, 0.0f, fill, fill);
    }
    Texture2D *icon = texture_pool_get(b->texture);
    if (icon && icon->loaded)
      texture2D((vec2){x + (SIZE - ICON) / 2, bar.y + (SIZE - ICON) / 2},
                (vec2){ICON, ICON}, icon,
                play ? CT.bg_deepest : lit || hovered ? CT.text : CT.text_dim);
    if (hovered) {
      over = b;
      over_x = x;
      if (pointer.clicked) {
        if (b->flag)
          *b->flag = !*b->flag;
        else
          b->press();
      }
    }
    x += SIZE;
  }
  if (over) {
    const float w = (float)strlen(over->tip) * font_width(font) + 20.0f;
    const float tip_x = fminf(over_x, bar.x + bar.width - w * 0.5f);
    exQuad2D((vec2){tip_x, bar.y - 36.0f}, (vec2){w, 26.0f}, (vec4){6, 6, 6, 6},
             1.0f, CT.border, CT.bg);
    text(font, over->tip, tip_x + 10.0f, bar.y - 25.0f, CT.text);
  }
}
