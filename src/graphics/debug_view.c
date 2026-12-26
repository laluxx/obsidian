/// debug_view — how the engine sees the world, drawn over it: one view at a time, and gently
#include "debug_view.h"
#include "camera.h"
#include "field_gpu.h"
#include "gpu_util.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/// Views

enum { STYLE_WORLD, STYLE_PLAIN, STYLE_NORMALS, STYLE_GAUGE, STYLE_AS_DRAWN }; /* agree with xray.glsl */

static const ObsDebugViewInfo VIEWS[OBS_DEBUG_COUNT] = {
    [OBS_DEBUG_TREE] = {'T', "Tree", "Boxes in boxes: how anything is found. The gold path leads to what you look at", "view-tree", false},
    [OBS_DEBUG_NORMALS] = {'N', "Normals", "Which way every surface faces", "view-normals", false},
    [OBS_DEBUG_GAUGE] = {'G', "Gauge", "How far away it is: a line each metre, a bright one each ten", "view-gauge", false},
    [OBS_DEBUG_BRICKS] = {'B', "Bricks", "The pieces the GPU keeps or throws away, each in a colour of its own", "view-bricks", false},
    [OBS_DEBUG_LEVELS] = {'L', "Levels", "Five grids, each twice as coarse as the one inside it", "view-levels", true},
    [OBS_DEBUG_MARCH] = {'M', "March", "How often a ray had to ask before it met something", "view-march", true},
    [OBS_DEBUG_REFRESH] = {'R', "Refreshed", "What was computed anew just now: dig, and watch it glow", "view-refresh", true},
    [OBS_DEBUG_ISO] = {'I', "Iso lines", "The distances themselves, on a cut that sweeps through", "view-iso", true},
    [OBS_DEBUG_XRAY] = {'X', "X-ray", "Every brick as wire", "view-xray", true},
    [OBS_DEBUG_ONCE] = {'O', "All at once", "Bricks, wires and tree together", "view-once", true},
};

const ObsDebugViewInfo *obs_debug_view_info(ObsDebugView view) {
  return view > OBS_DEBUG_NONE && view < OBS_DEBUG_COUNT ? &VIEWS[view] : NULL;
}
ObsDebugView obs_debug_view_of_key(char key) {
  if (key >= 'a' && key <= 'z')
    key = (char)(key - 'a' + 'A');
  for (int i = 1; key && i < OBS_DEBUG_COUNT; ++i)
    if (VIEWS[i].key == key)
      return (ObsDebugView)i;
  return OBS_DEBUG_NONE;
}

/// State

#define SPREAD_SECONDS 1.6f
#define EVERYWHERE 1e9f
#define MOST_LEAVES 8192
#define PATH_MOST 64

typedef struct { float low[3]; int32_t parent; float high[3], depth; float lit, leaf, item, touch; } Node; /* as debug_tree.vert */
typedef struct { float vp[16], eye[4], size[4], grow[4]; } Head; /* size: pixels, sweep radius, inside */

static struct {
  ObsDebugView from, to;
  float spread, presence, grow, time;
  int follow;
  /* tree */
  Node *nodes;
  int *order, count, leaves, levels, root_world;
  size_t meshes;
  const void *scene;
  uint64_t version;
  bool field;
  ObsDebugTree told;
  /* touch, by item */
  struct Touch { float hover, on, since; bool is_on; } *touch;
  int touches, hover;
  ObsGpuBuffer buffer[MAX_FRAMES_IN_FLIGHT];
} d = {.spread = 1.0f, .follow = -1, .hover = -1, .told = {.item = -1, .depth = -1}};

void obs_debug_view_show(ObsDebugView view) {
  if (view >= OBS_DEBUG_COUNT || view == d.to)
    return;
  d.from = d.to;
  d.to = view;
  d.spread = 0.0f;
}
void obs_debug_view_toggle(ObsDebugView view) { obs_debug_view_show(view == d.to ? OBS_DEBUG_NONE : view); }
ObsDebugView obs_debug_view_current(void) { return d.to; }
float obs_debug_view_presence(void) { return d.presence; }
void obs_debug_view_follow(int mesh) { d.follow = mesh; }
void obs_debug_view_tree(ObsDebugTree *tree) { *tree = d.told; }

static bool boxes_of(ObsDebugView v) { return v == OBS_DEBUG_TREE || v == OBS_DEBUG_ONCE; }

static bool touch_room(int items) {
  if (items <= d.touches)
    return true;
  struct Touch *more = realloc(d.touch, (size_t)(items + 256) * sizeof(*more));
  if (!more)
    return false;
  memset(more + d.touches, 0, (size_t)(items + 256 - d.touches) * sizeof(*more));
  d.touch = more;
  d.touches = items + 256;
  return true;
}

void obs_debug_view_step(float dt) {
  static bool asked;
  if (!asked) { /* for pictures of it */
    asked = true;
    const char *key = getenv("OBSIDIAN_DEBUG_VIEW");
    if (key && *key)
      obs_debug_view_show(obs_debug_view_of_key(*key));
  }
  dt = fminf(fmaxf(dt, 0.0f), 0.1f);
  d.time += dt;
  d.spread = fminf(d.spread + dt / SPREAD_SECONDS, 1.0f);
  if (d.spread >= 1.0f)
    d.from = d.to;
  const float want = d.to != OBS_DEBUG_NONE ? 1.0f : 0.0f;
  d.presence += (want - d.presence) * (1.0f - expf(-dt * 3.2f));
  if (fabsf(want - d.presence) < 0.002f)
    d.presence = want;
  for (int i = 0; i < d.touches; ++i) {
    struct Touch *t = &d.touch[i];
    const float hover = i == d.hover ? 1.0f : 0.0f, on = t->is_on ? 1.0f : 0.0f;
    t->hover += (hover - t->hover) * (1.0f - expf(-dt * (hover > 0.0f ? 22.0f : 7.0f))); /* quick to come, slow to go */
    t->on += (on - t->on) * (1.0f - expf(-dt * 14.0f));
    t->since += dt;
  }
  if (boxes_of(d.to))
    d.grow = fminf(d.grow + dt / 2.6f, 1.0f);
  else if (d.spread >= 1.0f)
    d.grow = 0.0f;
}

static float radius(void) {
  if (d.spread >= 1.0f)
    return EVERYWHERE;
  const float t = d.spread * d.spread * (1.6f - 0.6f * d.spread);
  return 0.5f * (expf(7.6f * t) - 1.0f);
}
static bool in_field(void) {
  ObsFieldGpuStats stats;
  obs_field_gpu_stats(&stats);
  return stats.shown;
}
static int style(ObsDebugView v) {
  switch (v) {
  case OBS_DEBUG_NONE: return STYLE_WORLD;
  case OBS_DEBUG_NORMALS: return STYLE_NORMALS;
  case OBS_DEBUG_GAUGE: return STYLE_GAUGE;
  case OBS_DEBUG_BRICKS: return STYLE_AS_DRAWN;
  case OBS_DEBUG_TREE: return STYLE_PLAIN;
  default: return in_field() ? STYLE_AS_DRAWN : STYLE_PLAIN;
  }
}
bool obs_debug_view_sweep(float sweep[4]) {
  if (d.from == OBS_DEBUG_NONE && d.to == OBS_DEBUG_NONE)
    return false;
  sweep[0] = radius();
  sweep[1] = (float)style(d.from);
  sweep[2] = (float)style(d.to);
  const float t = fminf(fmaxf((d.spread - 0.45f) / 0.55f, 0.0f), 1.0f);
  sweep[3] = t * t * (3.0f - 2.0f * t);
  return true;
}

static ObsFieldView3D grid_view(ObsDebugView v) {
  static const uint8_t of[OBS_DEBUG_COUNT] = {
      [OBS_DEBUG_BRICKS] = OBS_FIELD_VIEW_BRICKS, [OBS_DEBUG_LEVELS] = OBS_FIELD_VIEW_LEVELS, [OBS_DEBUG_MARCH] = OBS_FIELD_VIEW_STEPS,
      [OBS_DEBUG_REFRESH] = OBS_FIELD_VIEW_FRESH, [OBS_DEBUG_ISO] = OBS_FIELD_VIEW_DISTANCE, [OBS_DEBUG_XRAY] = OBS_FIELD_VIEW_LEVELS,
      [OBS_DEBUG_ONCE] = OBS_FIELD_VIEW_BRICKS};
  return (ObsFieldView3D)of[v];
}
void obs_debug_view_prepare(VulkanContext *ctx) {
  const bool wires = d.to == OBS_DEBUG_XRAY || d.to == OBS_DEBUG_ONCE;
  static bool told;
  const bool any = d.from != OBS_DEBUG_NONE || d.to != OBS_DEBUG_NONE;
  if (any || told) {
    obs_field_gpu_look(grid_view(d.to), wires);
    obs_field_gpu_sweep(grid_view(d.from), radius());
  }
  told = any;
  /* Meshlets: a radius for inside, its negative for outside of it. */
  const bool in = d.to == OBS_DEBUG_BRICKS || d.to == OBS_DEBUG_ONCE, out = d.from == OBS_DEBUG_BRICKS || d.from == OBS_DEBUG_ONCE;
  CTX_LIGHTING(ctx)->meshlets = in && out ? EVERYWHERE : in ? radius() : out ? -radius() : 0.0f;
}

/// Tree of the meshes

static void unite(Node *n, const Node *a, const Node *b) {
  for (int k = 0; k < 3; ++k) {
    n->low[k] = fminf(a->low[k], b->low[k]);
    n->high[k] = fmaxf(a->high[k], b->high[k]);
  }
}
static bool mesh_box(size_t index, Node *n) {
  Mesh *m = &scene->meshes.items[index];
  if (!m->visible || !(m->aabbMax[0] >= m->aabbMin[0]))
    return false;
  vec3 box[2] = {{m->aabbMin[0], m->aabbMin[1], m->aabbMin[2]}, {m->aabbMax[0], m->aabbMax[1], m->aabbMax[2]}};
  glm_aabb_transform(box, m->model, box);
  memcpy(n->low, box[0], sizeof(n->low));
  memcpy(n->high, box[1], sizeof(n->high));
  return isfinite(n->low[0] + n->low[1] + n->low[2] + n->high[0] + n->high[1] + n->high[2]);
}

static const Node *s_sorting;
static int s_axis;
static int by_middle(const void *a, const void *b) {
  const Node *m = &s_sorting[*(const int *)a], *n = &s_sorting[*(const int *)b];
  const float x = m->low[s_axis] + m->high[s_axis], y = n->low[s_axis] + n->high[s_axis];
  return (x > y) - (x < y);
}
/* Leaves are sorted into halves; parents come before their children. */
static int split(const Node *leaves, int *order, int count, int parent, int depth) {
  const int at = d.count++;
  Node *n = &d.nodes[at];
  d.levels = depth > d.levels ? depth : d.levels;
  if (count == 1) {
    *n = leaves[order[0]];
    n->parent = parent;
    n->depth = (float)depth;
    return at;
  }
  float low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
  for (int i = 0; i < count; ++i)
    for (int k = 0; k < 3; ++k) {
      const float c = leaves[order[i]].low[k] + leaves[order[i]].high[k];
      low[k] = fminf(low[k], c);
      high[k] = fmaxf(high[k], c);
    }
  s_axis = 0;
  for (int k = 1; k < 3; ++k)
    if (high[k] - low[k] > high[s_axis] - low[s_axis])
      s_axis = k;
  s_sorting = leaves;
  qsort(order, (size_t)count, sizeof(*order), by_middle);
  const int half = count / 2;
  const int a = split(leaves, order, half, at, depth + 1), b = split(leaves, order + half, count - half, at, depth + 1);
  *n = (Node){.parent = parent, .depth = (float)depth, .item = -1.0f};
  unite(n, &d.nodes[a], &d.nodes[b]);
  return at;
}
static bool room(void) {
  if (!d.nodes)
    d.nodes = calloc(2 * MOST_LEAVES, sizeof(*d.nodes));
  if (!d.order)
    d.order = malloc(MOST_LEAVES * sizeof(*d.order));
  return d.nodes && d.order;
}
/* Which parts of the building stand together changes seldom: where they are
 * is looked up each frame, and what holds what only when some come or go. */
static void plant_meshes(void) {
  const int world = (int)floorf(camera.position[0] / 350.0f + 0.5f);
  bool same = !d.field && d.scene == scene && d.meshes == scene->meshes.count && d.root_world == world && d.count > 0;
  for (int i = d.count; same && i-- > 0;) {
    Node *n = &d.nodes[i];
    if (n->leaf > 0.0f && !mesh_box((size_t)n->item, n))
      same = false;
    if (n->leaf == 0.0f)
      for (int k = 0; k < 3; ++k) {
        n->low[k] = INFINITY;
        n->high[k] = -INFINITY;
      }
  }
  if (same) {
    for (int i = d.count; i-- > 1;) /* children behind parents */
      unite(&d.nodes[d.nodes[i].parent], &d.nodes[d.nodes[i].parent], &d.nodes[i]);
    return;
  }
  Node *leaves = malloc(MOST_LEAVES * sizeof(*leaves));
  if (!leaves)
    return;
  int count = 0;
  for (size_t i = 0; i < scene->meshes.count && count < MOST_LEAVES; ++i) {
    Node n = {.leaf = 1.0f, .item = (float)i};
    if (!mesh_box(i, &n) || fabsf(0.5f * (n.low[0] + n.high[0]) - camera.position[0]) > 350.0f || n.high[0] - n.low[0] > 300.0f)
      continue;
    d.order[count] = count;
    leaves[count++] = n;
  }
  d.count = d.levels = 0;
  if (count)
    split(leaves, d.order, count, -1, 0);
  free(leaves);
  d.leaves = count;
  d.meshes = scene->meshes.count;
  d.scene = scene;
  d.root_world = world;
  d.field = false;
}

/// Tree of the soft world

static void copy_field(const ObsFieldView *v, int32_t from, int parent, int depth) {
  if (d.count >= 2 * MOST_LEAVES || depth > PATH_MOST)
    return;
  const ObsFieldNode *f = &v->nodes[from];
  const int at = d.count++;
  Node *n = &d.nodes[at];
  *n = (Node){.parent = parent, .depth = (float)depth, .item = -1.0f};
  memcpy(n->low, f->low, sizeof(n->low));
  memcpy(n->high, f->high, sizeof(n->high));
  d.levels = depth > d.levels ? depth : d.levels;
  if (f->left < 0) {
    n->leaf = 1.0f;
    n->item = (float)(-1 - f->left);
    ++d.leaves;
    return;
  }
  copy_field(v, f->left, at, depth + 1);
  copy_field(v, f->right, at, depth + 1);
}
static void plant_field(const ObsField *field) {
  ObsFieldView v;
  obs_field_view(field, &v);
  if (d.field && d.version == v.version && d.count)
    return;
  d.count = d.leaves = d.levels = 0;
  if (v.root >= 0)
    copy_field(&v, v.root, -1, 0);
  d.version = v.version;
  d.field = true;
}

/// Touch

/* The nearest box a ray enters; one stands inside of the others. */
static int box_on_ray(const float eye[3], const float ray[3]) {
  int best = -1;
  float nearest = 60.0f;
  for (int i = 0; i < d.count; ++i) {
    const Node *n = &d.nodes[i];
    if (n->leaf == 0.0f)
      continue;
    float in = -INFINITY, out = INFINITY;
    for (int k = 0; k < 3; ++k) {
      const float way = fabsf(ray[k]) > 1e-6f ? ray[k] : 1e-6f;
      const float a = (n->low[k] - eye[k]) / way, b = (n->high[k] - eye[k]) / way;
      in = fmaxf(in, fminf(a, b));
      out = fminf(out, fmaxf(a, b));
    }
    if (in > 0.0f && in <= out && in < nearest) {
      nearest = in;
      best = i;
    }
  }
  return best;
}

bool obs_debug_view_has_boxes(void) { return boxes_of(d.to) && d.count > 0 && d.grow > 0.3f; }

bool obs_debug_view_point(const float eye[3], const float way[3], ObsDebugBox *box) {
  d.hover = -1;
  if (!eye || !obs_debug_view_has_boxes())
    return false;
  const int i = box_on_ray(eye, way);
  if (i < 0 || d.nodes[i].item < 0.0f || !touch_room((int)d.nodes[i].item + 1))
    return false;
  const Node *n = &d.nodes[i];
  d.hover = (int)n->item;
  *box = (ObsDebugBox){.item = d.hover, .field = d.field};
  float size = 0.0f;
  for (int k = 0; k < 3; ++k) {
    box->middle[k] = 0.5f * (n->low[k] + n->high[k]);
    size += (n->high[k] - n->low[k]) * (n->high[k] - n->low[k]);
  }
  box->size = sqrtf(size);
  return true;
}

void obs_debug_view_on(const int *items, int count) {
  int most = 0;
  for (int i = 0; i < count; ++i)
    most = items[i] >= most ? items[i] + 1 : most;
  if (!touch_room(most))
    return;
  /* The mark is put on first, so that what stays on does not notice. */
  for (int i = 0; i < count; ++i)
    if (items[i] >= 0) {
      struct Touch *t = &d.touch[items[i]];
      if (!t->is_on)
        t->since = 0.0f;
      t->is_on = true;
      t->on = fmaxf(t->on, 1e-4f);
      d.touch[items[i]].hover += 4.0f;
    }
  for (int i = 0; i < d.touches; ++i) {
    struct Touch *t = &d.touch[i];
    if (t->hover >= 4.0f)
      t->hover -= 4.0f;
    else if (t->is_on) {
      t->is_on = false;
      t->since = 0.0f;
    }
  }
}

/* What was touched, on its way to the GPU: a box that is taken on or off
 * swells and settles again. */
static void warm(Node *nodes) {
  for (int i = 0; i < d.count; ++i) {
    Node *n = &nodes[i];
    if (n->leaf <= 0.0f || n->item < 0.0f || (int)n->item >= d.touches)
      continue;
    const struct Touch *t = &d.touch[(int)n->item];
    if (t->hover < 0.004f && t->on < 0.004f)
      continue;
    n->touch = fminf(t->hover, 1.0f);
    n->leaf = 1.0f + t->on;
    const float give = 0.012f * t->hover + 0.075f * expf(-7.0f * t->since) * sinf(24.0f * t->since) * (t->since < 1.2f ? 1.0f : 0.0f);
    for (int k = 0; k < 3; ++k) {
      const float more = give * fminf(n->high[k] - n->low[k], 1.5f) + 0.006f * t->hover;
      n->low[k] -= more;
      n->high[k] += more;
    }
  }
}

/// Path

static void light_path(void) {
  int end = -1;
  for (int i = 0; d.follow >= 0 && !d.field && end < 0 && i < d.count; ++i)
    if (d.nodes[i].leaf > 0.0f && (int)d.nodes[i].item == d.follow)
      end = i;
  if (end < 0)
    end = box_on_ray(camera.position, camera.front);
  for (int i = 0; i < d.count; ++i)
    d.nodes[i].lit = 0.0f;
  for (int i = end; i >= 0; i = d.nodes[i].parent)
    d.nodes[i].lit = 1.0f;
  d.told = (ObsDebugTree){d.count, d.leaves, d.levels, end >= 0 ? (int)d.nodes[end].depth : -1, end >= 0 ? (int)d.nodes[end].item : -1};
}

uint32_t obs_debug_view_boxes(VulkanContext *ctx, VkExtent2D extent, VkDeviceAddress *address) {
  if ((!boxes_of(d.to) && !boxes_of(d.from)) || d.grow <= 0.0f || !scene || !room())
    return 0;
  const ObsField *field = obs_field_gpu_shown();
  if (field)
    plant_field(field);
  else
    plant_meshes();
  light_path();
  if (!d.count)
    return 0;
  ObsGpuBuffer *b = &d.buffer[ctx->currentFrame];
  if (!b->mapped && !obs_gpu_buffer_create(ctx, sizeof(Head) + 2 * MOST_LEAVES * sizeof(Node), b))
    return 0;
  Head *head = b->mapped;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  memcpy(head->vp, vp, sizeof(head->vp));
  memcpy(head->eye, camera.position, 3 * sizeof(float));
  head->eye[3] = d.time;
  head->size[0] = (float)extent.width;
  head->size[1] = (float)extent.height;
  head->size[2] = radius();
  head->size[3] = boxes_of(d.to) && boxes_of(d.from) ? 0.0f : boxes_of(d.to) ? 1.0f : -1.0f;
  head->grow[0] = d.grow * ((float)d.levels + 2.0f);
  head->grow[1] = (float)d.levels;
  head->grow[2] = head->grow[3] = 0.0f;
  memcpy(head + 1, d.nodes, (size_t)d.count * sizeof(Node));
  warm((Node *)(head + 1));
  *address = b->address;
  return (uint32_t)d.count;
}

void obs_debug_view_shutdown(VulkanContext *ctx) {
  for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f)
    if (d.buffer[f].buffer)
      obs_gpu_buffer_destroy(ctx, &d.buffer[f]);
  free(d.nodes);
  free(d.touch);
  free(d.order);
  memset(&d, 0, sizeof(d));
  d.spread = 1.0f;
  d.follow = d.hover = -1;
}
