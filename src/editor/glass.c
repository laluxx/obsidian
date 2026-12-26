/// glass — a curved pane over the picture, with what the engine is doing on it
#include "glass.h"
#include "camera.h"
#include "context.h"
#include "debug_view.h"
#include "field_gpu.h"
#include "gpu_profile.h"
#include "post.h"
#include "renderer.h"
#include "scene.h"
#include "scroll_area.h"
#include "spatial.h"
#include "window.h"
#include "vk_memory_stats.h"
#include "vulkan_setup.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// State

#define BEND 0.085f
#define PAGES 10
#define HISTORY 150
#define BANDS OBS_SPATIAL_BANDS
#define TRAIL 90
#define KINDS 7

typedef struct { const char *name; ObsGlassDraw draw; } Page;

static void time_page(const ObsGlassPage *p);
static void memory_page(const ObsGlassPage *p);
static void sound_page(const ObsGlassPage *p);
static void world_page(const ObsGlassPage *p);
static void lens_page(const ObsGlassPage *p);

static struct {
  bool open, placed, profiled;
  float shown;                       /* 0..1 */
  float at[2], want[2], speed[2];    /* its middle */
  float size[2], lean[2], clock, slide;
  int page, pages, lens;
  Page page_of[PAGES];
  bool down, clicked, dragging, sizing;
  float pointer[2], grip[2];
  float history[HISTORY][KINDS];     /* milliseconds */
  float cpu[HISTORY];
  int head;
  float level[BANDS], peak[BANDS], trail[TRAIL][BANDS], trail_wait;
  int trail_head;
} g = {.size = {620.0f, 400.0f}, .pages = 5, .lens = 2,
       .page_of = {{"Time", time_page}, {"Memory", memory_page}, {"Sound", sound_page}, {"World", world_page}, {"Lens", lens_page}}};

static float s_margin[3];
void obs_glass_margins(float left, float right, float top) {
  s_margin[0] = left;
  s_margin[1] = right;
  s_margin[2] = top;
}

static float s_line, s_tabs; /* of the font it was last written in, and how wide its tabs are */
static float unit(void) { return fmaxf(fmaxf((float)context.drawExtent.height / 1080.0f, 0.6f), s_line / 23.0f); }

void obs_glass_open(int page) {
  if (page >= 0 && page < g.pages)
    g.page = page;
  g.open = true;
  if (!g.profiled)
    g.profiled = obs_gpu_frame_profile_enable();
}
void obs_glass_close(void) { g.open = g.dragging = g.sizing = false; }
void obs_glass_toggle(void) {
  if (g.open)
    obs_glass_close();
  else
    obs_glass_open(g.page);
}
bool obs_glass_shown(void) { return g.open; }
int obs_glass_page_count(void) { return g.pages; }
bool obs_glass_page_add(const char *name, ObsGlassDraw draw) {
  for (int i = 0; i < g.pages; ++i)
    if (strcmp(g.page_of[i].name, name) == 0) {
      g.page_of[i].draw = draw;
      return true;
    }
  if (g.pages == PAGES)
    return false;
  g.page_of[g.pages++] = (Page){name, draw};
  return true;
}

/// Shape

static void half(float h[2]) {
  h[0] = 0.5f * fminf(fmaxf(g.size[0] * unit(), s_tabs), 0.92f * (float)context.drawExtent.width);
  h[1] = 0.5f * fminf(g.size[1] * unit(), 0.80f * (float)context.drawExtent.height);
}
/* From the screen onto the pane as if it were flat. */
static void flatten(float x, float y, float out[2]) {
  float h[2];
  half(h);
  const float u = (x - g.at[0]) / h[0];
  out[0] = x;
  out[1] = g.at[1] + ((y - g.at[1]) / h[1] - g.lean[0] * u) / (1.0f + BEND * u * u) * h[1];
}
bool obs_glass_contains(double x, double y) {
  if (!g.open && g.shown < 0.5f)
    return false;
  if (g.dragging || g.sizing)
    return true;
  float p[2], h[2];
  half(h);
  flatten((float)x, (float)y, p);
  return fabsf(p[0] - g.at[0]) < h[0] && fabsf(p[1] - g.at[1]) < h[1];
}

/// Time

/* Stages that belong together; the rest is what is left of the frame. */
static const char *const KIND[KINDS] = {"shadows", "surfaces", "soft world", "water", "glass", "lens and air", "the rest"};
static const Color INK[KINDS] = {{0.45f, 0.52f, 0.95f, 1}, {1.0f, 0.62f, 0.18f, 1}, {0.93f, 0.32f, 0.62f, 1}, {0.20f, 0.72f, 0.92f, 1},
                                 {0.62f, 0.90f, 0.72f, 1}, {0.72f, 0.48f, 0.95f, 1}, {0.55f, 0.58f, 0.64f, 1}};

static void listen(float dt) {
  ObsGpuFrameProfile f;
  while (g.profiled && obs_gpu_frame_profile_take(&f)) {
    const uint64_t *s = f.stage_ns;
    float *to = g.history[g.head = (g.head + 1) % HISTORY];
    const float ms = 1e-6f, all = ms * (float)(s[OBS_GPU_PROFILE_FRAME] ? s[OBS_GPU_PROFILE_FRAME] : f.gpu_ns);
    const float field = ms * (float)s[OBS_GPU_PROFILE_FIELD];
    to[0] = ms * (float)s[OBS_GPU_PROFILE_SHADOWS];
    to[1] = fmaxf(ms * (float)s[OBS_GPU_PROFILE_MAIN_FORWARD] - field, 0.0f);
    to[2] = field;
    to[3] = ms * (float)s[OBS_GPU_PROFILE_WATER];
    to[4] = ms * (float)(s[OBS_GPU_PROFILE_TRANSPARENT_WIREFRAME] + s[OBS_GPU_PROFILE_TRANSMISSION_COPY]);
    to[5] = ms * (float)s[OBS_GPU_PROFILE_POST];
    float known = 0.0f;
    for (int k = 0; k < KINDS - 1; ++k)
      known += to[k];
    to[6] = fmaxf(all - known, 0.0f);
    g.cpu[g.head] = 1e3f * dt;
  }
  float now[BANDS];
  obs_spatial_bands(now);
  for (int i = 0; i < BANDS; ++i) {
    const float db = 20.0f * log10f(now[i] * (1.0f + 0.16f * (float)i) + 1e-6f), want = fminf(fmaxf((db + 64.0f) / 58.0f, 0.0f), 1.0f);
    g.level[i] += (want - g.level[i]) * (1.0f - expf(-dt * (want > g.level[i] ? 30.0f : 6.0f)));
    g.peak[i] = fmaxf(g.peak[i] - 0.35f * dt, g.level[i]);
  }
  g.trail_wait += dt;
  if (g.trail_wait > 1.0f / 30.0f) {
    g.trail_wait = 0.0f;
    memcpy(g.trail[g.trail_head = (g.trail_head + 1) % TRAIL], g.level, sizeof(g.level));
  }
}

void obs_glass_step(const ObsGlassPointer *p, float dt) {
  static bool asked;
  if (!asked) { /* for pictures of it */
    asked = true;
    const char *page = getenv("OBSIDIAN_GLASS");
    if (page && *page)
      obs_glass_open(atoi(page));
  }
  dt = fminf(fmaxf(dt, 0.0f), 0.05f);
  g.shown += ((g.open ? 1.0f : 0.0f) - g.shown) * (1.0f - expf(-dt * 11.0f));
  if (!g.open && g.shown < 0.01f) {
    g.shown = 0.0f;
    obs_post_set_glass(NULL);
    g.down = p && p->down;
    return;
  }
  g.clock += dt;
  listen(dt);
  const float W = (float)context.drawExtent.width, H = (float)context.drawExtent.height, k = unit();
  if (!g.placed) { /* until somebody moves it, it keeps to its corner */
    float h[2];
    half(h);
    g.want[0] = W - s_margin[1] - h[0] - 40.0f * k;
    g.want[1] = H - h[1] - 110.0f * k;
    if (g.shown < 0.1f)
      memcpy(g.at, g.want, sizeof(g.at));
  }
  const bool down = p && p->there && p->down;
  g.clicked = down && !g.down;
  g.down = p && p->down;
  if (p) {
    g.pointer[0] = p->x;
    g.pointer[1] = p->y;
  }
  float flat[2], h[2];
  half(h);
  flatten(g.pointer[0], g.pointer[1], flat);
  if (!down)
    g.dragging = g.sizing = false;
  if (g.clicked && obs_glass_contains(g.pointer[0], g.pointer[1])) {
    if (flat[0] > g.at[0] + h[0] - 26.0f * k && flat[1] < g.at[1] - h[1] + 26.0f * k)
      g.sizing = true;
    else if (flat[1] > g.at[1] + h[1] - 44.0f * k && flat[0] < g.at[0] - h[0] + 90.0f * k)
      g.dragging = true; /* by its name; the tabs are beside it */
    else if (flat[1] > g.at[1] + h[1] - 14.0f * k)
      g.dragging = true;
    g.grip[0] = g.want[0] - g.pointer[0];
    g.grip[1] = g.want[1] - g.pointer[1];
  }
  g.placed |= g.dragging || g.sizing;
  if (g.dragging) {
    g.want[0] = g.pointer[0] + g.grip[0];
    g.want[1] = g.pointer[1] + g.grip[1];
  }
  if (g.sizing) { /* the opposite corner stays */
    const float left = g.want[0] - h[0], top = g.want[1] + h[1];
    g.size[0] = fminf(fmaxf((g.pointer[0] - left) / k, 460.0f), 1100.0f);
    g.size[1] = fminf(fmaxf((top - g.pointer[1]) / k, 300.0f), 760.0f);
    half(h);
    g.want[0] = left + h[0];
    g.want[1] = top - h[1];
  }
  /* Partly outside of the window is fine, under a panel is not. */
  const float low = s_margin[0] > 0.0f ? s_margin[0] + 1.02f * h[0] : 0.5f * h[0], high = W - (s_margin[1] > 0.0f ? s_margin[1] + 1.02f * h[0] : 0.5f * h[0]);
  g.want[0] = low < high ? fminf(fmaxf(g.want[0], low), high) : 0.5f * (low + high);
  g.want[1] = fminf(fmaxf(g.want[1], 0.3f * h[1]), H - s_margin[2] - (s_margin[2] > 0.0f ? 1.1f : 0.9f) * h[1]);
  /* It hangs on a spring, and leans into where it goes. */
  for (int a = 0; a < 2; ++a) {
    const float pull = g.sizing ? 4000.0f : 420.0f;
    g.speed[a] += (pull * (g.want[a] - g.at[a]) - 2.0f * 0.72f * sqrtf(pull) * g.speed[a]) * dt;
    g.at[a] += g.speed[a] * dt;
  }
  const float lean = fminf(fmaxf(g.speed[0] / (5200.0f * k), -0.22f), 0.22f);
  g.lean[0] += (lean - g.lean[0]) * (1.0f - expf(-dt * 9.0f));
  g.slide *= expf(-dt * 10.0f);
}

/// Drawing

static Color fade(Color c, float a) { c.a *= a; return c; }
static void fill(float x, float y, float w, float h, Color c) { quad2D((vec2){x, y}, (vec2){w, h}, c); }
static void round_box(float x, float y, float w, float h, float r, Color c) {
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){r, r, r, r}, 0.0f, c, c);
}
static void write(const ObsGlassPage *p, const char *s, float x, float y, float a) {
  text(p->font, s, x, y, (Color){1, 1, 1, a * p->alpha});
}
static void write_right(const ObsGlassPage *p, const char *s, float x, float y, float a) {
  write(p, s, x - measure_text_width(p->font, s, 1.0f), y, a);
}
/* A long line has to bend with the pane: in pieces. */
static void rule(float x, float y, float w, Color c) {
  for (int i = 0; i < 24; ++i)
    fill(x + w * (float)i / 24.0f, y, w / 24.0f + 0.5f, 1.0f, c);
}
static float line_of(const ObsGlassPage *p) { return (float)(p->font->ascent - p->font->descent) + 5.0f * p->unit; }

static void time_page(const ObsGlassPage *p) {
  float mean[KINDS] = {0}, all = 0.0f, worst = 0.0f, cpu = 0.0f;
  int n = 0;
  for (int i = 0; i < HISTORY; ++i) {
    float sum = 0.0f;
    for (int k = 0; k < KINDS; ++k) {
      mean[k] += g.history[i][k];
      sum += g.history[i][k];
    }
    n += sum > 0.0f;
    all += sum;
    cpu += g.cpu[i];
    worst = fmaxf(worst, sum);
  }
  const float over = 1.0f / (float)(n ? n : 1), line = line_of(p);
  char s[96];
  snprintf(s, sizeof(s), "GPU %.1f ms   worst %.1f   frame %.1f ms, %.0f a second", (double)(all * over), (double)worst, (double)(cpu * over),
           cpu > 0.0f ? 1e3 / (double)(cpu * over) : 0.0);
  float y = p->y + p->h - line;
  write(p, s, p->x, y, 0.95f);
  y -= 0.6f * line;
  const float legend = 175.0f * p->unit, gw = p->w - legend - 14.0f * p->unit, gh = y - p->y, most = fmaxf(16.7f, fminf(worst * 1.1f, 50.0f));
  const float step = gw / HISTORY;
  for (int i = 0; i < HISTORY; ++i) {
    const float *t = g.history[(g.head + 1 + i) % HISTORY], x = p->x + step * (float)i;
    float up = p->y;
    for (int k = 0; k < KINDS; ++k) {
      const float h = fminf(t[k] / most * gh, p->y + gh - up);
      if (h > 0.2f)
        fill(x, up, fmaxf(step - 0.6f, 1.0f), h, fade(INK[k], p->alpha * (0.35f + 0.6f * (float)i / HISTORY)));
      up += fmaxf(h, 0.0f);
    }
  }
  for (float ms = 16.667f; ms < most + 0.1f; ms *= 2.0f) {
    rule(p->x, p->y + fminf(ms / most, 1.0f) * gh - 1.0f, gw, (Color){1, 1, 1, 0.45f * p->alpha});
    snprintf(s, sizeof(s), "%.1f", (double)ms);
    write(p, s, p->x + 4.0f, p->y + fminf(ms / most, 1.0f) * gh - 1.0f * line, 0.6f);
  }
  const float lx = p->x + p->w - legend;
  for (int k = 0; k < KINDS; ++k, y -= line * 1.25f) {
    round_box(lx, y - line * 0.75f - 3.0f * p->unit, 9.0f * p->unit, 9.0f * p->unit, 2.0f, fade(INK[k], p->alpha));
    write(p, KIND[k], lx + 16.0f * p->unit, y - line * 0.75f, 0.8f);
    snprintf(s, sizeof(s), "%.2f", (double)(mean[k] * over));
    write_right(p, s, p->x + p->w, y - line * 0.75f, 0.95f);
  }
}

static void bar(const ObsGlassPage *p, float x, float y, float w, float share, float mark, Color c) {
  const float h = 7.0f * p->unit;
  for (int i = 0; i < 40; ++i) {
    const float a = (float)i / 40.0f;
    fill(x + w * a, y, w / 40.0f - 1.0f, h, a < share ? fade(c, p->alpha) : (Color){1, 1, 1, 0.09f * p->alpha});
  }
  if (mark > 0.0f)
    fill(x + w * fminf(mark, 1.0f) - 1.0f, y - 2.0f, 2.0f, h + 4.0f, (Color){1, 1, 1, 0.8f * p->alpha});
}

static int by_size(const void *a, const void *b) {
  const uint64_t x = ((const ObsAllocationOwner *)a)->live_bytes, y = ((const ObsAllocationOwner *)b)->live_bytes;
  return (x < y) - (x > y);
}
static void memory_page(const ObsGlassPage *p) {
  static ObsVkMemoryStats m;
  static VkPhysicalDeviceMemoryProperties card;
  if (!card.memoryHeapCount)
    vkGetPhysicalDeviceMemoryProperties(context.physicalDevice, &card);
  const float line = line_of(p);
  float y = p->y + p->h - line;
  if (!obs_vk_memory_tracker_snapshot(context.device, &m)) {
    write(p, "Memory is not being counted", p->x, y, 0.8f);
    return;
  }
  char s[96];
  for (uint32_t i = 0; i < m.heap_count && i < card.memoryHeapCount; ++i) {
    if (!m.live_bytes[i])
      continue;
    const bool local = card.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    const double all = (double)card.memoryHeaps[i].size;
    write(p, local ? "On the card" : "Shared with it", p->x, y, 0.9f);
    snprintf(s, sizeof(s), "%.0f of %.0f MB, most %.0f", (double)m.live_bytes[i] / 1e6, all / 1e6, (double)m.peak_bytes[i] / 1e6);
    write_right(p, s, p->x + p->w, y, 0.75f);
    bar(p, p->x, y - 0.85f * line, p->w, (float)((double)m.live_bytes[i] / all), (float)((double)m.peak_bytes[i] / all), local ? INK[1] : INK[3]);
    y -= 1.9f * line;
  }
  y -= 0.4f * line;
  qsort(m.owners, m.owner_count, sizeof(m.owners[0]), by_size);
  const double top = m.owner_count ? fmax((double)m.owners[0].live_bytes, 1.0) : 1.0;
  char name[40];
  float names = 0.0f; /* the bars begin behind the longest */
  for (uint32_t i = 0; i < m.owner_count && y - 1.15f * line * (float)i > p->y && m.owners[i].live_bytes; ++i) {
    snprintf(name, sizeof(name), "%.32s", m.owners[i].name);
    names = fmaxf(names, measure_text_width(p->font, name, 1.0f) + 14.0f * p->unit);
  }
  const float room = p->w - names - measure_text_width(p->font, "0000.0 MB", 1.0f) - 14.0f * p->unit;
  for (uint32_t i = 0; i < m.owner_count && y > p->y && m.owners[i].live_bytes; ++i, y -= 1.15f * line) {
    snprintf(name, sizeof(name), "%.32s", m.owners[i].name);
    write(p, name, p->x, y, 0.75f);
    snprintf(s, sizeof(s), "%.1f MB", (double)m.owners[i].live_bytes / 1e6);
    write_right(p, s, p->x + p->w, y, 0.95f);
    if (room > 20.0f * p->unit)
      bar(p, p->x + names, y + 1.0f, room, (float)((double)m.owners[i].live_bytes / top), 0.0f, INK[i % KINDS]);
  }
}

static Color heat(float v) { /* black, violet, orange, white */
  return (Color){fminf(1.9f * v, 1.0f), fminf(fmaxf(1.7f * v - 0.55f, 0.0f), 1.0f), fminf(0.9f * sinf(3.1f * fminf(v, 0.62f)) + fmaxf(3.0f * v - 2.2f, 0.0f), 1.0f), 1.0f};
}
static void sound_page(const ObsGlassPage *p) {
  const float line = line_of(p), top = p->y + p->h - line, bars = 0.46f * (top - p->y), step = p->w / (float)BANDS;
  write(p, "From forty hertz to twelve thousand", p->x, top, 0.7f);
  for (int i = 0; i < BANDS; ++i) {
    const float x = p->x + step * (float)i, h = g.level[i] * (bars - line);
    const float hue = 6.2832f * (0.02f + 0.72f * (float)i / (float)BANDS);
    const Color c = {0.55f + 0.45f * cosf(hue), 0.55f + 0.45f * cosf(hue - 2.09f), 0.55f + 0.45f * cosf(hue + 2.09f), p->alpha};
    for (float up = 0.0f; up < h; up += 6.0f * p->unit)
      fill(x + 1.5f, top - bars + up, step - 3.0f, 4.5f * p->unit, fade(c, 0.45f + 0.55f * up / fmaxf(bars, 1.0f)));
    fill(x + 1.5f, top - bars + g.peak[i] * (bars - line), step - 3.0f, 2.0f, (Color){1, 1, 1, 0.85f * p->alpha});
  }
  /* What was heard until now, upwards in pitch, the newest on the right. */
  const float h = top - bars - 0.5f * line - p->y, cw = p->w / TRAIL, ch = h / (float)BANDS;
  for (int t = 0; t < TRAIL; ++t)
    for (int i = 0; i < BANDS; ++i) {
      const float v = g.trail[(g.trail_head + 1 + t) % TRAIL][i];
      if (v > 0.03f)
        fill(p->x + cw * (float)t, p->y + ch * (float)i, cw + 0.4f, ch + 0.4f, fade(heat(v), p->alpha * 0.92f));
    }
}

static void world_page(const ObsGlassPage *p) {
  ObsFieldGpuStats f;
  obs_field_gpu_stats(&f);
  size_t triangles = 0, seen = 0;
  for (size_t i = 0; scene && i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    seen += m->visible;
    triangles += m->indexCount / 3;
  }
  const LightingData *l = CTX_LIGHTING(&context);
  char s[14][2][64];
  int n = 0;
#define FACT(what, ...) (snprintf(s[n][0], 64, what), snprintf(s[n++][1], 64, __VA_ARGS__))
  FACT("Things", "%zu, %zu shown", scene ? scene->meshes.count : 0, seen);
  FACT("Triangles", "%.2f million", (double)triangles / 1e6);
  FACT("Lamps near", "%d of 8", l->pointLightCount);
  FACT("Models", "%zu", scene ? scene->gltf_instance_count : 0);
  FACT("Soft shapes", "%u in the scene", scene ? scene->sdf_count : 0);
  FACT("Bricks", "%u of %u", f.bricks, f.room);
  FACT("Made anew", "%u blocks", f.blocks);
  FACT("Eye", "%.1f  %.1f  %.1f", (double)camera.position[0], (double)camera.position[1], (double)camera.position[2]);
  FACT("Looks to", "%.0f degrees, %.0f up", (double)(fmodf(camera.yaw + 450.0f, 360.0f)), (double)camera.pitch);
  FACT("Field of view", "%.0f degrees", (double)camera.fov);
#undef FACT
  const float cw = p->w / 2.0f, ch = (p->h - 6.0f * p->unit) / (float)((n + 1) / 2), line = line_of(p);
  for (int i = 0; i < n; ++i) {
    const float x = p->x + (float)(i % 2) * cw, y = p->y + p->h - ch * (float)(i / 2 + 1);
    round_box(x + 3.0f, y + 3.0f, cw - 6.0f, ch - 6.0f, 7.0f * p->unit, (Color){1, 1, 1, 0.055f * p->alpha});
    write(p, s[i][0], x + 14.0f * p->unit, y + 0.5f * ch + 0.12f * line, 0.55f);
    write(p, s[i][1], x + 14.0f * p->unit, y + 0.5f * ch - 0.78f * line, 0.95f);
  }
}

/* The pane is clear, and what is behind it is drawn as the engine sees it. */
static void lens_page(const ObsGlassPage *p) {
  static const char *const names[3] = {"Plain", "Normals", "Gauge"};
  const float w = 96.0f * p->unit, h = 28.0f * p->unit;
  for (int i = 0; i < 3; ++i) {
    const float x = p->x + (float)i * (w + 8.0f * p->unit), y = p->y;
    const bool over = p->pointer[0] > x && p->pointer[0] < x + w && p->pointer[1] > y && p->pointer[1] < y + h, on = g.lens == i + 1;
    round_box(x, y, w, h, 7.0f * p->unit, on ? (Color){1.0f, 0.62f, 0.12f, 0.95f * p->alpha} : (Color){0.05f, 0.055f, 0.07f, (over ? 0.85f : 0.65f) * p->alpha});
    const Color ink = on ? (Color){0.06f, 0.04f, 0.01f, p->alpha} : (Color){1, 1, 1, 0.9f * p->alpha};
    text(p->font, names[i], x + 0.5f * (w - measure_text_width(p->font, names[i], 1.0f)), y + 0.34f * h, ink);
    if (over && p->clicked)
      g.lens = i + 1;
  }
}

void obs_glass_draw(Font *font) {
  if (g.shown <= 0.0f || !font)
    return;
  s_line = (float)(font->ascent - font->descent);
  const float first = measure_text_width(font, "Glass", 1.0f) + 48.0f * unit();
  s_tabs = first + 46.0f * unit(); /* the dot and the name before them, the cross behind */
  for (int i = 0; i < g.pages; ++i)
    s_tabs += measure_text_width(font, g.page_of[i].name, 1.0f) + 21.0f * unit();
  float h[2];
  half(h);
  const float k = unit(), a = g.shown * g.shown * (3.0f - 2.0f * g.shown), left = g.at[0] - h[0], top = g.at[1] + h[1];
  const bool lens = g.page_of[g.page].draw == lens_page;
  obs_post_set_glass(&(ObsGlassPane){.middle = {g.at[0], g.at[1]}, .half = {h[0], h[1]}, .bend = BEND, .lean = g.lean[0], .shown = a,
                                     .clock = g.clock, .corner = 18.0f * k, .style = lens ? g.lens : 0});
  obs_scroll_surface(left, g.at[1] - h[1], 2.0f * h[0], 2.0f * h[1], NULL);
  const uint32_t mark = renderer2D_mark();
  float flat[2];
  flatten(g.pointer[0], g.pointer[1], flat);
  ObsGlassPage p = {.font = font, .unit = k, .alpha = a, .clicked = g.clicked, .pointer = {flat[0], flat[1]}};
  /* Tabs */
  const float bar_h = 44.0f * k, base = top - 0.62f * bar_h;
  round_box(left + 18.0f * k, base - 3.0f * k, 9.0f * k, 9.0f * k, 4.5f * k, (Color){1.0f, 0.62f, 0.12f, a * (0.65f + 0.35f * sinf(3.0f * g.clock))});
  text(font, "Glass", left + 34.0f * k, base, (Color){1, 1, 1, 0.55f * a});
  float x = left + first;
  for (int i = 0; i < g.pages; ++i) {
    const float w = measure_text_width(font, g.page_of[i].name, 1.0f) + 18.0f * k;
    const bool over = flat[0] > x && flat[0] < x + w && flat[1] > top - bar_h && flat[1] < top - 8.0f * k;
    if (i == g.page || over)
      round_box(x, base - 12.0f * k, w, 28.0f * k, 7.0f * k, (Color){1, 1, 1, (i == g.page ? 0.17f : 0.08f) * a});
    text(font, g.page_of[i].name, x + 9.0f * k, base, (Color){1, 1, 1, (i == g.page ? 1.0f : 0.6f) * a});
    if (over && g.clicked && i != g.page) {
      g.slide = i > g.page ? 1.0f : -1.0f;
      g.page = i;
      g.clicked = p.clicked = false;
    }
    x += w + 3.0f * k;
  }
  const float cx = left + 2.0f * h[0] - 26.0f * k, cy = base + 1.0f * k;
  const bool closes = fabsf(flat[0] - cx) < 14.0f * k && fabsf(flat[1] - cy) < 14.0f * k;
  if (closes)
    round_box(cx - 13.0f * k, cy - 13.0f * k, 26.0f * k, 26.0f * k, 7.0f * k, (Color){1.0f, 0.3f, 0.2f, 0.7f * a});
  for (int i = -1; i <= 1; i += 2)
    line2D((vec2){cx - 5.0f * k, cy - 5.0f * k * (float)i}, (vec2){cx + 5.0f * k, cy + 5.0f * k * (float)i}, (Color){1, 1, 1, 0.85f * a});
  if (closes && g.clicked)
    obs_glass_close();
  if (!lens)
    rule(left + 18.0f * k, top - bar_h, 2.0f * h[0] - 36.0f * k, (Color){1, 1, 1, 0.13f * a});
  /* Page, which comes in from the side one went to */
  p.w = 2.0f * h[0] - 40.0f * k;
  p.h = 2.0f * h[1] - bar_h - 34.0f * k;
  p.x = left + 20.0f * k + 40.0f * k * g.slide;
  p.y = g.at[1] - h[1] + 18.0f * k;
  p.alpha = a * (1.0f - fabsf(g.slide));
  g.page_of[g.page].draw(&p);
  for (int i = 1; i <= 3; ++i) { /* the corner to pull */
    const float r = 5.0f * k * (float)i, ex = left + 2.0f * h[0] - 7.0f * k, ey = g.at[1] - h[1] + 7.0f * k;
    line2D((vec2){ex - r, ey}, (vec2){ex, ey + r}, (Color){1, 1, 1, 0.4f * a});
  }
  /* Everything on it bends with it, and it unrolls when it comes. */
  renderer2D_bend(mark, g.at, h, BEND, g.lean[0], 0.86f + 0.14f * a);
  g.clicked = false;
}
