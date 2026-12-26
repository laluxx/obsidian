/// model_drop — a model from a file, carried over the surfaces under the pointer and let go there
#include "model_drop.h"
#include "cue.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "moved.h"
#include "window.h"

/// State

#define MOST 24          /* files dropped at once */
#define LOOK_AGAIN 0.07  /* seconds; asking what a pixel shows waits for the graphics card */
#define IN_THE_AIR 4.0f
#define FAR 400.0f

typedef struct {
  char path[1024];
  double x, y;  /* from the top left, or negative */
  bool free;    /* let go already */
  bool put;     /* exactly at `pose`, as it once was */
  mat4 pose;
} Wish;

static struct {
  Wish wishes[MOST]; /* the first one is being loaded, or carried */
  int count;
  bool asked;  /* its file is on the way */
  bool here;   /* it is in the scene, and held by editor_moved_* */
  bool unwanted; /* put away before it came */
  Scene *scene;
  int mesh;
  /* where to */
  double looked, seen_x, seen_y;
  mat4 seen;
  bool surface;
  vec3 on, off;
  float away;   /* how far the last surface was */
  float yaw, size;
  /* and where it is by now */
  vec3 at;
  float turned, grown;
  bool placed;  /* `at` is worth something */
} s = {.mesh = -1};

/* What was set down, to take it back. */
typedef struct {
  Scene *scene;
  char path[1024];
  int mesh;
  size_t vertices, indices;
  mat4 pose;   /* from how it was loaded */
  mat4 model;  /* of its first mesh */
  double when;
} Placed;
#define KEPT 32
static Placed s_kept[KEPT];
static int s_kept_count, s_kept_at;

/// Files

static bool is_obj(const char *path) {
  const char *dot = path ? strrchr(path, '.') : NULL;
  return dot && strcasecmp(dot, ".obj") == 0;
}
bool model_drop_takes(const char *path) {
  const char *dot = path ? strrchr(path, '.') : NULL;
  return dot && (strcasecmp(dot, ".gltf") == 0 || strcasecmp(dot, ".glb") == 0 || strcasecmp(dot, ".obj") == 0);
}

static void next(void) {
  if (s.count)
    memmove(&s.wishes[0], &s.wishes[1], (size_t)--s.count * sizeof(Wish));
  s.asked = s.here = s.unwanted = s.surface = s.placed = false;
  s.mesh = -1;
  s.yaw = s.turned = 0.0f;
  s.size = 1.0f;
  s.looked = 0.0;
  s.away = 0.0f;
}
static void ask(void) {
  while (s.count && !s.asked) {
    Wish *w = &s.wishes[0];
    s.scene = scene;
    s.asked = is_obj(w->path) ? editor_async_obj_request(w->path) : editor_async_gltf_request(w->path);
    if (s.asked)
      return;
    message(MSG_ERROR, "That model could not be loaded");
    next();
  }
}
static bool wish(const char *path, double x, double y, bool free) {
  if (!scene || !model_drop_takes(path) || strlen(path) >= sizeof(s.wishes[0].path))
    return false;
  if (s.count == MOST) {
    message(MSG_WARNING, "These are too many at once");
    return false;
  }
  if (!s.count)
    next();
  Wish *w = &s.wishes[s.count++];
  *w = (Wish){.x = x, .y = y, .free = free};
  snprintf(w->path, sizeof(w->path), "%s", path);
  ask();
  return s.count > 0;
}
/* The one in the hand is always the last. */
static Wish *held(void) { return s.count && !s.wishes[s.count - 1].free ? &s.wishes[s.count - 1] : NULL; }

bool model_drop_begin(const char *path) { return !held() && !editor_moved_active() && wish(path, -1.0, -1.0, false); }
bool model_drop_place(const char *path, double x, double y) {
  if (!held())
    return wish(path, x, y, true);
  return false;
}
bool model_drop_carried(void) { return held() != NULL; }

/// Where

/* What is carried must not be stood upon. */
static GizmoTarget under(double x, double y) {
  const int most = (int)scene->meshes.count;
  int first = s.here ? s.mesh : 0, count = s.here ? 1 : 0;
  const GLTFInstance *instance = s.here ? find_gltf_instance_for_mesh(s.mesh) : NULL;
  if (instance) {
    first = (int)instance->mesh_start_index;
    count = (int)instance->mesh_count;
  }
  count = first + count > most ? most - first : count;
  bool *shown = count > 0 ? malloc((size_t)count) : NULL;
  for (int i = 0; shown && i < count; ++i) {
    shown[i] = scene->meshes.items[first + i].visible;
    scene->meshes.items[first + i].visible = false;
  }
  const GizmoTarget hit = gizmo_hit_target(x, y);
  for (int i = 0; shown && i < count; ++i)
    scene->meshes.items[first + i].visible = shown[i];
  free(shown);
  return hit;
}

static void straight(vec3 n) { /* what is nearly level, or nearly upright, is */
  if (fabsf(n[1]) > cosf(glm_rad(4.0f)))
    glm_vec3_copy((vec3){0.0f, n[1] < 0.0f ? -1.0f : 1.0f, 0.0f}, n);
  else if (fabsf(n[1]) < sinf(glm_rad(4.0f))) {
    n[1] = 0.0f;
    glm_vec3_normalize(n);
  }
}

static bool lit_by(const Wish *w) { return w->x >= 0.0 && w->y >= 0.0; }

static void look(const Wish *w) {
  const double now = glfwGetTime();
  const bool same = w->x == s.seen_x && w->y == s.seen_y && memcmp(camera.view_matrix, s.seen, sizeof(mat4)) == 0;
  if (s.looked != 0.0 && (same || (!w->free && now - s.looked < LOOK_AGAIN)))
    return;
  s.seen_x = w->x;
  s.seen_y = w->y;
  glm_mat4_copy(camera.view_matrix, s.seen);
  const GizmoTarget hit = under(w->x, w->y);
  s.looked = glfwGetTime(); /* after it: a slow answer is asked for less often */
  const bool was = s.surface;
  vec3 before;
  glm_vec3_copy(s.off, before);
  s.surface = isfinite(hit.distance) && hit.distance < FAR && glm_vec3_norm((float *)hit.point) > 0.0f;
  if (s.surface) {
    glm_vec3_copy((float *)hit.point, s.on);
    if (glm_vec3_norm((float *)hit.normal) > 0.5f)
      glm_vec3_copy((float *)hit.normal, s.off);
    else if (!was)
      glm_vec3_copy((vec3){0.0f, 1.0f, 0.0f}, s.off);
    straight(s.off);
    s.away = glm_vec3_distance(camera.position, s.on);
  }
  if (s.here && !w->free && s.surface && (!was || glm_vec3_dot(before, s.off) < 0.7f))
    obs_cue_play(OBS_CUE_TOUCH, obs_cue_note(3), 0.7f, NULL);
}

/* The point under the pointer: on the surface that was there last, so that
 * between two looks it glides along instead of waiting. */
static void point_at(const Wish *w, vec3 point, vec3 normal) {
  vec3 from, way, to;
  gizmo_pixel_ray(w->x, (double)context.drawExtent.height - w->y, from, way);
  glm_vec3_copy((vec3){0.0f, 1.0f, 0.0f}, normal);
  if (s.surface) {
    glm_vec3_copy(s.off, normal);
    glm_vec3_sub(s.on, from, to);
    const float along = glm_vec3_dot(way, s.off), t = fabsf(along) > 0.02f ? glm_vec3_dot(to, s.off) / along : 0.0f;
    if (t > 0.0f && t < 3.0f * s.away + 5.0f) {
      glm_vec3_copy(from, point);
      glm_vec3_muladds(way, t, point);
      return;
    }
    glm_vec3_copy(s.on, point);
    return;
  }
  /* Nothing is there: the floor of an empty world, or the air. */
  float t = way[1] < -0.02f ? -from[1] / way[1] : -1.0f;
  if (t <= 0.0f || t > 60.0f)
    t = s.away > 0.0f ? fminf(s.away, 30.0f) : IN_THE_AIR;
  glm_vec3_copy(from, point);
  glm_vec3_muladds(way, t, point);
}

static float nearer(float from, float to, float part) {
  return from + remainderf(to - from, 2.0f * GLM_PIf) * part;
}

/* From how it was loaded to where it stands: upright, its side against what
 * it touches, and on a wall with its face away from that. */
static void pose_of(float yaw, float size, vec3 point, vec3 normal, mat4 out) {
  vec3 low, high, middle;
  editor_moved_box(low, high);
  if (!(high[0] >= low[0])) {
    glm_vec3_zero(low);
    glm_vec3_zero(high);
  }
  glm_vec3_center(low, high, middle);
  mat4 turn;
  glm_rotate_make(turn, yaw, (vec3){0.0f, 1.0f, 0.0f});
  /* How deep it reaches against the way the surface faces */
  float deep = 0.0f;
  for (int k = 0; k < 3; ++k)
    deep += fabsf(glm_vec3_dot(turn[k], normal)) * 0.5f * (high[k] - low[k]) * size;
  vec3 to;
  glm_vec3_copy(point, to);
  glm_vec3_muladds(normal, deep, to);
  glm_translate_make(out, to);
  glm_mat4_mul(out, turn, out);
  glm_scale_uni(out, size);
  glm_translate(out, (vec3){-middle[0], -middle[1], -middle[2]});
}

static bool down(int a, int b) {
  return context.window && (glfwGetKey(context.window, a) == GLFW_PRESS || glfwGetKey(context.window, b) == GLFW_PRESS);
}

/* `part` of the way there; 1 to be there. */
static void carry(Wish *w, float part) {
  mat4 pose;
  if (w->put) {
    glm_mat4_copy((vec4 *)w->pose, pose);
    editor_moved_apply(pose);
    return;
  }
  vec3 point, normal;
  point_at(w, point, normal);
  const bool wall = fabsf(normal[1]) < 0.5f, stands = normal[1] >= 0.5f;
  const bool ctrl = down(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL);
  if ((ctrl || gizmo.snap) && stands)
    for (int k = 0; k < 3; k += 2)
      point[k] = roundf(point[k] / GIZMO_STEP) * GIZMO_STEP;
  if (!s.placed) {
    glm_vec3_copy(point, s.at);
    s.turned = s.yaw + (wall ? atan2f(normal[0], normal[2]) : 0.0f);
    s.grown = part < 1.0f ? 0.0f : s.size;
    s.placed = true;
  }
  glm_vec3_lerp(s.at, point, part, s.at);
  s.turned = nearer(s.turned, s.yaw + (wall ? atan2f(normal[0], normal[2]) : 0.0f), part);
  s.grown += (s.size - s.grown) * part;
  pose_of(s.turned, fmaxf(s.grown, 1e-3f), s.at, normal, pose);
  float drop;
  if ((ctrl || gizmo.ground) && wall && editor_moved_ground(pose, &drop)) {
    mat4 lower;
    glm_translate_make(lower, (vec3){0.0f, -drop, 0.0f});
    glm_mat4_mul(lower, pose, pose);
  }
  editor_moved_apply(pose);
  if (part >= 1.0f)
    glm_mat4_copy(pose, w->pose);
}

/// Letting go

static void take_out(int mesh) {
  GLTFInstance *instance = find_gltf_instance_for_mesh(mesh);
  inspector_deselect();
  if (instance) {
    delete_gltf_instance(instance);
  } else if (mesh >= 0 && mesh < (int)scene->meshes.count) {
    scene_tree_remove_node(scene_tree_find_mesh(&scene->tree, mesh));
    scene_remove_mesh(mesh);
  }
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
}

static void remember(const Wish *w) {
  if (w->put && s_kept_at < s_kept_count) { /* once more: those after it can still follow */
    Placed *again = &s_kept[s_kept_at++];
    again->mesh = s.mesh;
    glm_mat4_copy((vec4 *)scene->meshes.items[s.mesh].model, again->model);
    again->when = glfwGetTime();
    return;
  }
  s_kept_count = s_kept_at;
  if (s_kept_count == KEPT) {
    memmove(&s_kept[0], &s_kept[1], (KEPT - 1) * sizeof(Placed));
    --s_kept_count;
  }
  Placed *p = &s_kept[s_kept_count++];
  const Mesh *mesh = &scene->meshes.items[s.mesh];
  *p = (Placed){.scene = scene, .mesh = s.mesh, .vertices = mesh->vertexCount, .indices = mesh->indexCount, .when = glfwGetTime()};
  snprintf(p->path, sizeof(p->path), "%s", w->path);
  glm_mat4_copy((vec4 *)w->pose, p->pose);
  glm_mat4_copy((vec4 *)mesh->model, p->model);
  s_kept_at = s_kept_count;
}

static void seat(void) {
  Wish *w = &s.wishes[0];
  if (lit_by(w)) {
    s.looked = 0.0; /* exactly there, however quickly one was */
    look(w);
  }
  carry(w, 1.0f);
  editor_moved_keep(NULL);
  remember(w);
  obs_cue_play(OBS_CUE_SEAT, obs_cue_note(4), 1.0f, NULL);
  const char *name = strrchr(w->path, '/');
  char text[96];
  snprintf(text, sizeof(text), "%.60s is there", name ? name + 1 : w->path);
  message(MSG_SUCCESS, text);
  next();
  ask();
}

static void put_away(void) {
  if (s.here && scene == s.scene) {
    editor_moved_keep(NULL);
    take_out(s.mesh);
  }
  next();
  ask();
}

void model_drop_aim(double x, double y) {
  Wish *w = held();
  if (w) {
    w->x = x;
    w->y = y;
  }
}

void model_drop_release(void) {
  Wish *w = held();
  if (!w)
    return;
  if (!lit_by(w)) {
    model_drop_cancel();
    return;
  }
  w->free = true;
  if (w == &s.wishes[0] && s.here)
    seat();
}

void model_drop_cancel(void) {
  Wish *w = held();
  if (!w)
    return;
  obs_cue_play(OBS_CUE_OFF, obs_cue_note(3), 0.7f, NULL);
  if (w != &s.wishes[0]) {
    --s.count;
  } else if (s.here) {
    put_away();
  } else { /* it cannot be called back, but it need not stay */
    s.unwanted = true;
    w->free = true;
  }
}

/// While it is held

bool model_drop_scroll(double teeth, bool size) {
  if (!held() || held() != &s.wishes[0])
    return false;
  if (size)
    s.size = glm_clamp(s.size * powf(1.1f, (float)teeth), 1e-6f, 1e6f);
  else
    s.yaw += (float)teeth * GIZMO_STEP_TURN;
  obs_cue_play(OBS_CUE_STEP, obs_cue_note(size ? 7 : 5), 0.6f, NULL);
  return true;
}

bool model_drop_key(int key, int action) {
  if (key != GLFW_KEY_ESCAPE || action != GLFW_PRESS || !held())
    return false;
  model_drop_cancel();
  message(MSG_INFO, "It was put away");
  return true;
}

/* Files are made in metres, centimetres or anything else. What would be a
 * speck, or would swallow the one who looks, begins a few tens smaller or
 * larger; the wheel says better. */
static void fit(const Wish *w) {
  vec3 low, high;
  editor_moved_box(low, high);
  float most = 0.0f;
  for (int k = 0; k < 3; ++k)
    most = fmaxf(most, high[k] - low[k]);
  if (!(most > 0.0f) || !isfinite(most))
    return;
  if (lit_by(w))
    look(w);
  const float room = fmaxf(4.0f * (s.away > 0.0f ? s.away : IN_THE_AIR), 10.0f);
  while (most * s.size < 0.03f && s.size < 1e6f)
    s.size *= 10.0f;
  while (most * s.size > room && s.size > 1e-6f)
    s.size *= 0.1f;
}

bool model_drop_arrived(Scene *target, int mesh) {
  if (!s.count || !s.asked || s.here || target != s.scene)
    return false;
  Wish *w = &s.wishes[0];
  if (mesh < 0 || target != scene) { /* gone wrong, or gone elsewhere */
    next();
    ask();
    return true;
  }
  s.mesh = mesh;
  if (s.unwanted) {
    take_out(mesh);
    next();
    ask();
    return true;
  }
  /* Something else is being moved: then this one stays where it came. */
  if (editor_moved_active() || editor_transform_active()) {
    next();
    ask();
    return true;
  }
  const GLTFInstance *instance = find_gltf_instance_for_mesh(mesh);
  if (!instance || !hierarchy_select_gltf(instance))
    inspector_select_mesh(mesh);
  if (!editor_moved_begin(-1, -1)) {
    next();
    ask();
    return true;
  }
  s.here = true;
  if (!w->put)
    fit(w);
  if (w->free)
    seat();
  return true;
}

void model_drop_step(float dt) {
  if (!s.count)
    return;
  if (s.scene != scene || !obs_editor_enabled()) { /* the ground was pulled away */
    if (s.here) {
      editor_moved_keep(NULL);
      next();
      s.count = 0;
    }
    return;
  }
  Wish *w = &s.wishes[0];
  if (w->put || w->free)
    return;
  if (!lit_by(w)) {
    if (s.here && s.placed) { /* back over the panel, it is not in the world */
      mat4 none;
      glm_scale_make(none, (vec3){1e-4f, 1e-4f, 1e-4f});
      glm_vec3_copy(s.at, none[3]);
      editor_moved_apply(none);
      s.placed = false;
    }
    return;
  }
  look(w);
  if (s.here)
    carry(w, 1.0f - expf(-dt * 24.0f));
}

/// Showing it

bool model_drop_told(char *text, size_t size) {
  const Wish *w = held();
  if (!w)
    return false;
  if (w != &s.wishes[0] || !s.here) {
    snprintf(text, size, "Loading");
    return true;
  }
  if (!lit_by(w)) {
    snprintf(text, size, "Let go here to put it away");
    return true;
  }
  vec3 low, high;
  editor_moved_box(low, high);
  float most = 0.0f;
  for (int k = 0; k < 3; ++k)
    most = fmaxf(most, (high[k] - low[k]) * s.size);
  char large[24];
  if (most < 1.0f)
    snprintf(large, sizeof(large), "%.3g cm", (double)most * 100.0);
  else
    snprintf(large, sizeof(large), "%.3g m", (double)most);
  char times[24] = "";
  if (fabsf(s.size - 1.0f) > 1e-3f)
    snprintf(times, sizeof(times), "  \u00d7%.3g", (double)s.size);
  snprintf(text, size, "%s%s   wheel turns, Shift sizes", large, times);
  return true;
}

void model_drop_render(void) {
  const Wish *w = held();
  if (!w || !lit_by(w) || w != &s.wishes[0])
    return;
  /* A ring lies on what it will stand on, and runs around while it loads. */
  vec3 point, normal, side, up;
  point_at(w, point, normal);
  glm_vec3_ortho(normal, side);
  glm_vec3_normalize(side);
  glm_vec3_cross(normal, side, up);
  float radius = 0.045f * glm_vec3_distance(camera.position, point);
  if (s.here) {
    vec3 low, high;
    editor_moved_box(low, high);
    if (high[0] >= low[0])
      radius = fmaxf(radius, 0.55f * s.grown * hypotf(high[0] - low[0], high[2] - low[2]));
  }
  enum { AROUND = 64 };
  vec2 line[AROUND + 1];
  Color colors[AROUND + 1];
  const float round = (float)fmod(glfwGetTime() * 1.1, 1.0);
  for (int i = 0; i <= AROUND; ++i) {
    const float a = 2.0f * GLM_PIf * (float)i / AROUND;
    vec3 p;
    glm_vec3_copy(point, p);
    glm_vec3_muladds(side, radius * cosf(a), p);
    glm_vec3_muladds(up, radius * sinf(a), p);
    vec2 pixel;
    if (!gizmo_world_pixel(p, pixel))
      return;
    glm_vec2_copy(pixel, line[i]);
    colors[i] = CT.accent;
    float bright = 0.75f;
    if (!s.here) {
      const float behind = fmodf(round - (float)i / AROUND + 1.0f, 1.0f);
      bright = 0.15f + 0.85f * powf(1.0f - behind, 3.0f);
    }
    colors[i].a = bright * (s.surface ? 1.0f : 0.5f);
  }
  stroke2D(line, AROUND + 1, 2.5f, colors);
}

/// Taking it back

static int whose(const Placed *p) {
  for (size_t i = 0; i < scene->meshes.count + 1; ++i) {
    const size_t at = i == 0 ? (size_t)p->mesh : i - 1;
    if (at >= scene->meshes.count)
      continue;
    const Mesh *mesh = &scene->meshes.items[at];
    if (mesh->vertexCount == p->vertices && mesh->indexCount == p->indices && memcmp(mesh->model, p->model, sizeof(mat4)) == 0)
      return (int)at;
  }
  return -1;
}
bool model_drop_undo_available(double *when) {
  if (!scene || s.count || !s_kept_at || s_kept[s_kept_at - 1].scene != scene)
    return false;
  if (whose(&s_kept[s_kept_at - 1]) < 0) { /* moved for good, or deleted */
    model_drop_forget();
    return false;
  }
  if (when)
    *when = s_kept[s_kept_at - 1].when;
  return true;
}
bool model_drop_undo(void) {
  if (!model_drop_undo_available(NULL))
    return false;
  Placed *p = &s_kept[--s_kept_at];
  take_out(whose(p));
  p->when = glfwGetTime();
  message(MSG_INFO, "Took the model out again");
  return true;
}
bool model_drop_redo_available(double *when) {
  if (!scene || s.count || s_kept_at == s_kept_count || s_kept[s_kept_at].scene != scene)
    return false;
  if (when)
    *when = s_kept[s_kept_at].when;
  return true;
}
bool model_drop_redo(void) {
  if (!model_drop_redo_available(NULL))
    return false;
  const Placed p = s_kept[s_kept_at];
  if (!wish(p.path, -1.0, -1.0, true))
    return false;
  s.wishes[0].put = true;
  glm_mat4_copy((vec4 *)p.pose, s.wishes[0].pose);
  return true;
}
void model_drop_forget(void) { s_kept_count = s_kept_at = 0; }
