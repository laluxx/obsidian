/// museum_sight — looking behind the picture: keys, sound and labels of the debug views
#include "museum_sight.h"
#include "camera.h"
#include "museum_ambience.h"
#include "museum_rooms.h"
#include "museum_sound.h"
#include "museum_tour.h"
#include "museum_worlds.h"
#include "renderer.h"
#include "window.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/// State

static struct {
  ObsDebugView heard;
  int item, answers;
  float wait, told;
} sight = {.item = -1};

int obs_sight_answers(void) { return sight.answers; }

/// Sound

/* One chord opens downwards when the picture goes, and closes when it is back. */
static void turn_over(ObsDebugView to) {
  static const float under[4] = {73.42f, 110.0f, 220.0f, 329.63f}, home[4] = {146.83f, 220.0f, 293.66f, 440.0f};
  static const float steps[OBS_DEBUG_COUNT] = {0, 293.66f, 329.63f, 369.99f, 440.0f, 493.88f, 587.33f, 659.26f, 739.99f, 880.0f, 987.77f};
  if (to == OBS_DEBUG_NONE)
    obs_museum_sound_passage(home, 4);
  else if (sight.heard == OBS_DEBUG_NONE)
    obs_museum_sound_passage(under, 4);
  if (to != OBS_DEBUG_NONE)
    obs_museum_sound_swell(steps[to]);
  ++sight.answers;
}

/* The end of the gold path rings, higher the deeper it lies. */
static void answer(const float eye[3], float dt) {
  ObsDebugTree tree;
  obs_debug_view_tree(&tree);
  const ObsDebugView now = obs_debug_view_current();
  sight.wait = fmaxf(sight.wait - dt, 0.0f);
  if (obs_editor_enabled() && !obs_playing())
    return; /* there the boxes answer to the hand */
  if ((now != OBS_DEBUG_TREE && now != OBS_DEBUG_ONCE) || tree.item < 0 || sight.wait > 0.0f)
    return;
  if (tree.item == sight.item)
    return;
  sight.item = tree.item;
  sight.wait = 0.16f;
  static const float scale[5] = {1.0f, 1.125f, 1.25f, 1.5f, 1.6667f};
  const float hz = 293.66f * scale[tree.depth % 5] * exp2f((float)(tree.depth / 5));
  float at[3];
  for (int k = 0; k < 3; ++k)
    at[k] = eye[k] + 2.5f * camera.front[k];
  obs_museum_sound_call(OBS_CALL_STRING, hz, 0.10f, at);
  ++sight.answers;
}

/// Public interface

void obs_sight_press(char key) {
  const ObsDebugView view = obs_debug_view_of_key(key);
  if (view != OBS_DEBUG_NONE)
    obs_debug_view_toggle(view);
}

void obs_sight_update(const float eye[3], float dt) {
  obs_debug_view_step(dt);
  const ObsDebugView now = obs_debug_view_current();
  if (now != sight.heard) {
    turn_over(now);
    sight.heard = now;
    sight.told = 7.0f;
  }
  sight.told = fmaxf(sight.told - dt, 0.0f);
  obs_ambience_behind(now != OBS_DEBUG_NONE);
  answer(eye, dt);
}

static void box(float x, float y, float w, float h, float r, Color c) {
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){r, r, r, r}, 0.0f, c, c);
}

void obs_sight_draw(Font *title, Font *note, float width, float height, float unit) {
  const float seen = obs_debug_view_presence();
  const ObsDebugViewInfo *info = obs_debug_view_info(obs_debug_view_current());
  if (seen < 0.02f || !title || !note)
    return;
  const float cap = 30.0f * unit, gap = 8.0f * unit, wide = (OBS_DEBUG_COUNT - 1) * (cap + gap) - gap;
  float x = (width - wide) * 0.5f;
  const float y = height - 58.0f * unit;
  box(x - 14.0f * unit, y - 10.0f * unit, wide + 28.0f * unit, cap + 20.0f * unit, 12.0f * unit, (Color){0.03f, 0.035f, 0.05f, 0.70f * seen});
  for (int i = 1; i < OBS_DEBUG_COUNT; ++i, x += cap + gap) {
    const ObsDebugViewInfo *v = obs_debug_view_info((ObsDebugView)i);
    const bool on = v == info;
    const Color back = on ? (Color){1.0f, 0.62f, 0.12f, seen} : (Color){1.0f, 1.0f, 1.0f, 0.10f * seen};
    const Color ink = on ? (Color){0.05f, 0.04f, 0.02f, seen} : (Color){1.0f, 1.0f, 1.0f, 0.75f * seen};
    box(x, y, cap, cap, 7.0f * unit, back);
    const char key[2] = {v->key, 0};
    text(note, key, x + 0.5f * (cap - measure_text_width(note, key, 1.0f)), y + 0.36f * cap, ink);
  }
  if (!info || sight.told <= 0.0f)
    return;
  const float a = seen * fminf(sight.told, 1.0f);
  char line[200];
  ObsDebugTree tree;
  obs_debug_view_tree(&tree);
  if (info->key == 'T' && tree.nodes)
    snprintf(line, sizeof(line), "%s    %d boxes, %d deep", info->note, tree.nodes, tree.levels);
  else
    snprintf(line, sizeof(line), "%s", info->note);
  const float tw = measure_text_width(title, info->name, 1.0f), nw = measure_text_width(note, line, 1.0f), w = fmaxf(tw, nw) + 48.0f * unit;
  const float top = y - 98.0f * unit;
  box((width - w) * 0.5f, top, w, 78.0f * unit, 10.0f * unit, (Color){0.03f, 0.035f, 0.05f, 0.66f * a});
  text(title, info->name, (width - tw) * 0.5f, top + 44.0f * unit, (Color){1.0f, 1.0f, 1.0f, a});
  text(note, line, (width - nw) * 0.5f, top + 19.0f * unit, (Color){1.0f, 1.0f, 1.0f, 0.78f * a});
}

/// Map

void obs_sight_map(const ObsGlassPage *p) {
  const ObsWorld world = obs_world_at(camera.position);
  const float line = (float)(p->font->ascent - p->font->descent);
  if (world != OBS_WORLD_MUSEUM) {
    static const char *const names[OBS_WORLD_COUNT] = {[OBS_WORLD_BATHS] = "The baths", [OBS_WORLD_TOWN] = "The town", [OBS_WORLD_GLOW] = "The light world", [OBS_WORLD_FIELD] = "The soft world"};
    text(p->font, names[world] ? names[world] : "Somewhere else", p->x, p->y + p->h - 1.2f * line, (Color){1, 1, 1, p->alpha});
    text(p->font, "There is no map of this. Walk.", p->x, p->y + p->h - 2.6f * line, (Color){1, 1, 1, 0.6f * p->alpha});
    return;
  }
  float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
  for (int i = 0; i < obs_room_count(); ++i) {
    const ObsRoom *r = obs_room(i);
    if (fabsf(r->x0) > 200.0f)
      continue;
    low[0] = fminf(low[0], r->x0), high[0] = fmaxf(high[0], r->x1);
    low[1] = fminf(low[1], r->z0), high[1] = fmaxf(high[1], r->z1);
  }
  low[1] = fminf(low[1], -76.0f), high[1] = fmaxf(high[1], 14.0f), high[0] = fmaxf(high[0], 26.0f);
  /* North points to the right: the house is longer than the pane is high. */
  const float k = fminf(p->w / (high[1] - low[1]), p->h / (high[0] - low[0]));
  const float ox = p->x + 0.5f * (p->w - k * (high[1] - low[1])), oy = p->y + 0.5f * (p->h - k * (high[0] - low[0]));
#define AT_X(z) (ox + k * (high[1] - (z)))
#define AT_Y(x) (oy + k * (high[0] - (x)))
  /* The halls have no name of their own; everything else opens off them. */
  static const float halls[][4] = {{-8.0f, 8.0f, -28.0f, 2.0f}, {-21.0f, -8.0f, -28.0f, -9.0f}, {-8.0f, 8.0f, -45.4f, -28.0f}};
  for (int i = 0; i < 3; ++i) {
    const Color edge = {1, 1, 1, 0.22f * p->alpha}, in = {1, 1, 1, 0.035f * p->alpha};
    exQuad2D((vec2){AT_X(halls[i][3]), AT_Y(halls[i][1])}, (vec2){k * (halls[i][3] - halls[i][2]), k * (halls[i][1] - halls[i][0])}, (vec4){2, 2, 2, 2}, 1.0f, edge, in);
  }
  const int here = obs_room_at(camera.position);
  const char *said = here >= 0 ? obs_room(here)->name : "Outside";
  for (int i = 0; i < obs_room_count(); ++i) {
    const ObsRoom *r = obs_room(i);
    if (fabsf(r->x0) > 200.0f)
      continue;
    const float x = AT_X(r->z1), y = AT_Y(r->x1), w = k * (r->z1 - r->z0), h = k * (r->x1 - r->x0);
    const bool over = p->pointer[0] > x && p->pointer[0] < x + w && p->pointer[1] > y && p->pointer[1] < y + h;
    const Color edge = {1.0f, 1.0f, 1.0f, (i == here ? 0.9f : 0.32f) * p->alpha}, in = i == here ? (Color){1.0f, 0.62f, 0.12f, 0.35f * p->alpha} : (Color){1, 1, 1, (over ? 0.20f : 0.06f) * p->alpha};
    exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){2, 2, 2, 2}, 1.0f, edge, in);
    if (over)
      said = r->name;
  }
  for (int n = 1; n <= OBS_TOUR_PLACES; ++n) {
    const ObsTourPlace *place = obs_tour_place(n);
    if (!place || fabsf(place->feet[0]) > 200.0f)
      continue;
    const float x = AT_X(place->feet[2]), y = AT_Y(place->feet[0]), r = 0.62f * line;
    const bool found = obs_tour_found(n), over = hypotf(p->pointer[0] - x, p->pointer[1] - y) < 1.2f * r;
    box(x - r, y - r, 2.0f * r, 2.0f * r, r, found ? (Color){1.0f, 0.62f, 0.12f, p->alpha} : (Color){0.16f, 0.17f, 0.2f, p->alpha});
    const char s[2] = {(char)('0' + n), 0};
    text(p->font, s, x - 0.5f * measure_text_width(p->font, s, 1.0f), y - 0.30f * line, found ? (Color){0.05f, 0.03f, 0, p->alpha} : (Color){1, 1, 1, 0.5f * p->alpha});
    if (over)
      said = found ? place->name : place->riddle;
    if (over && found && p->clicked)
      obs_tour_go(n);
  }
  const float x = AT_X(camera.position[2]), y = AT_Y(camera.position[0]), fx = -camera.front[2], fy = -camera.front[0], flat = fmaxf(hypotf(fx, fy), 1e-3f);
  for (int i = -6; i <= 6; ++i) { /* what is in view */
    const float a = 0.5f * camera.fov * 1.6f * 0.01745f * (float)i / 6.0f, c = cosf(a), s = sinf(a);
    line2D((vec2){x, y}, (vec2){x + 7.0f * k * (fx * c - fy * s) / flat, y + 7.0f * k * (fx * s + fy * c) / flat}, (Color){0.4f, 0.8f, 1.0f, 0.35f * p->alpha});
  }
  box(x - 4.0f * p->unit, y - 4.0f * p->unit, 8.0f * p->unit, 8.0f * p->unit, 4.0f * p->unit, (Color){0.5f, 0.85f, 1.0f, p->alpha});
  text(p->font, said, p->x, p->y, (Color){1, 1, 1, 0.9f * p->alpha});
#undef AT_X
#undef AT_Y
}
