/// frame_selection — bring what is meant into the part of the pane one can see
#include "context.h"
#include "editor_frames.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "view_fit.h"
#include "window.h"

extern int g_selected_sdf_index;
extern bool is_framing;
extern CameraFrameTransition frame_transition;
extern float frame_anim_time;
extern const float FRAME_ANIM_DURATION;
extern vec3 orbitPivot;
extern float orbitDistance;

/// What

typedef struct {
  vec3 (*corners)[8];
  size_t count, room;
} Things;

static vec3 *next_thing(Things *t) {
  if (t->count == t->room) {
    const size_t room = t->room ? t->room * 2 : 16;
    void *more = realloc(t->corners, room * sizeof(*t->corners));
    if (!more)
      return NULL;
    t->corners = more;
    t->room = room;
  }
  return t->corners[t->count++];
}

static void box_corners(mat4 model, const vec3 low, const vec3 high,
                        vec3 out[8]) {
  for (int c = 0; c < 8; ++c) {
    vec3 at = {c & 1 ? high[0] : low[0], c & 2 ? high[1] : low[1],
               c & 4 ? high[2] : low[2]};
    glm_mat4_mulv3(model, at, 1.0f, out[c]);
  }
}

static void add_mesh(Things *t, int index) {
  if (index < 0 || index >= (int)scene->meshes.count)
    return;
  Mesh *m = &scene->meshes.items[index];
  vec3 *corners = next_thing(t);
  if (corners)
    box_corners(m->model, m->aabbMin, m->aabbMax, corners);
}

static void add_sdf(Things *t, int index) {
  if (index < 0 || index >= (int)scene->sdf_count)
    return;
  SdfPrimitive *p = &scene->sdfs[index];
  mat4 model;
  glm_mat4_inv(p->inverseTransform, model);
  vec3 high = {p->size[0], p->size[1], p->size[2]}, low;
  if (p->type == SDF_TYPE_SPHERE)
    high[1] = high[2] = high[0];
  glm_vec3_negate_to(high, low);
  vec3 *corners = next_thing(t);
  if (corners)
    box_corners(model, low, high, corners);
}

static void add_node(Things *t, int32_t index, int depth) {
  const SceneNode *node = &scene->tree.nodes[index];
  add_mesh(t, node->mesh_index);
  add_sdf(t, node->sdf_index);
  if (depth < 64)
    for (int32_t child = node->first_child; child >= 0;
         child = scene->tree.nodes[child].next_sibling)
      add_node(t, child, depth + 1);
}

static void add_selected(Things *t) {
  if (editor.mesh_edit_mode && ed_mesh_edit.selected_vertices &&
      ed_mesh_edit.mesh_index >= 0 &&
      ed_mesh_edit.mesh_index < (int)scene->meshes.count) {
    vec3 low, high;
    glm_vec3_broadcast(INFINITY, low);
    glm_vec3_broadcast(-INFINITY, high);
    for (uint32_t v = 0; v < ed_mesh_edit.vertex_count; ++v)
      if (ed_mesh_edit.selected_vertices[v]) {
        glm_vec3_minv(low, ed_mesh_edit.vertices[v].pos, low);
        glm_vec3_maxv(high, ed_mesh_edit.vertices[v].pos, high);
      }
    vec3 *corners = low[0] <= high[0] ? next_thing(t) : NULL;
    if (corners) {
      box_corners(scene->meshes.items[ed_mesh_edit.mesh_index].model, low, high,
                  corners);
      return;
    }
  }
  /* The one in the inspector counts even where the tree was not told. */
  bool active_in_tree = false;
  for (int32_t i = 0; i < scene->tree.count; ++i) {
    const SceneNode *node = &scene->tree.nodes[i];
    if (!node->selected)
      continue;
    active_in_tree |=
        (editor.inspector.selected_mesh_index >= 0 &&
         node->mesh_index == editor.inspector.selected_mesh_index) ||
        (g_selected_sdf_index >= 0 && node->sdf_index == g_selected_sdf_index) ||
        node->selected_group;
  }
  if (!active_in_tree) {
    if (editor.inspector.selected_mesh_index >= 0)
      add_mesh(t, editor.inspector.selected_mesh_index);
    else
      add_sdf(t, g_selected_sdf_index);
    if (t->count)
      return;
  }
  for (int32_t i = 0; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].selected)
      add_node(t, i, scene->tree.nodes[i].mesh_index >= 0 ? 64 : 0);
}

/// Where

static ObsViewRect selected_pane(void) {
  ObsViewRect pane = {0.0f, 0.0f, (float)context.drawExtent.width,
                      (float)context.drawExtent.height};
  (void)obs_editor_frame_selected_viewport(&pane.x, &pane.y, &pane.w, &pane.h);
  return pane;
}

static ObsViewRect free_part(ObsViewRect pane) {
  if (!obs_monad_live_editor_frame_fit_right_panel())
    return pane;
  ObsViewRect seen = pane;
  for (int i = 0; i < PANEL_COUNT; ++i) {
    if (!editor_panel_is_open((PanelSide)i))
      continue;
    /* Where it is going to be, should it still be sliding in. */
    Panel panel = editor.panels[i];
    panel.t = 1.0f;
    ObsViewRect cover;
    panel_get_rect(&panel, &cover.x, &cover.y, &cover.w, &cover.h);
    seen = obs_view_uncovered(seen, cover);
  }
  /* A sliver is worse than looking past the panels. */
  return seen.w < 0.2f * pane.w || seen.h < 0.2f * pane.h || seen.w < 48.0f ||
                 seen.h < 48.0f
             ? pane
             : seen;
}

bool editor_pane_is_covered(void) {
  const ObsViewRect pane = selected_pane(), seen = free_part(pane);
  return seen.w < pane.w || seen.h < pane.h;
}

void editor_pane_follow_pointer(void) {
  if (!ed_grab_active && !editor_wants_mouse())
    (void)obs_editor_frame_follow_pointer((float)ed_ui_mx, (float)ed_ui_my);
}

/// Going there

/* Of something one is inside of, or that is larger than the view, only the
 * place pointed at can be meant. */
static bool near_pointer(Things *t, vec3 place) {
  if (editor_wants_mouse())
    return false;
  const GizmoTarget under =
      gizmo_hit_target(ed_ui_mx, context.drawExtent.height - ed_ui_my);
  if (under.kind == GIZMO_TARGET_NONE)
    return false;
  if (under.kind == GIZMO_TARGET_MESH)
    add_mesh(t, under.index);
  else
    add_sdf(t, under.index);
  if (!t->count)
    return false;
  const float across = glm_vec3_distance(t->corners[0][0], t->corners[0][7]);
  if (across <= 1.5f * under.distance)
    return false;
  glm_vec3_copy((float *)under.point, place);
  return true;
}

static void go(vec3 position, vec3 middle, bool covered) {
  vec3 along;
  glm_vec3_sub(middle, position, along);
  const float distance = fmaxf(glm_vec3_dot(along, camera.front), 0.01f);
  vec3 look_at;
  glm_vec3_copy(position, look_at);
  glm_vec3_muladds(camera.front, distance, look_at);
  if (covered)
    obs_editor_frame_panel_recenter_set(true, middle);
  else
    obs_editor_frame_panel_recenter_clear();

  CameraFrameTransition transition;
  camera_frame_transition_begin(&camera, look_at, distance, &transition);
  if (obs_editor_frame_current()) {
    obs_editor_frame_start_camera_transition(&transition, FRAME_ANIM_DURATION);
  } else {
    frame_transition = transition;
    is_framing = true;
    frame_anim_time = 0.0f;
  }
  glm_vec3_copy(look_at, orbitPivot);
  orbitDistance = distance;
}

void editor_frame_selected(void) {
  if (camera.active || !scene)
    return;
  editor_pane_follow_pointer();
  camera_update(&camera);
  const ObsViewRect pane = selected_pane(), seen = free_part(pane);
  const bool covered = seen.w < pane.w || seen.h < pane.h;

  Things things = {0};
  add_selected(&things);
  vec3 place;
  if (!things.count && near_pointer(&things, place)) {
    /* Come halfway, with that in the middle. */
    const float reach = 0.5f * glm_vec3_distance(camera.position, place);
    const float pixel = 2.0f * tanf(glm_rad(camera.fov) * 0.5f) / pane.h;
    vec3 right, up, position;
    glm_vec3_crossn(camera.front, camera.up, right);
    glm_vec3_cross(right, camera.front, up);
    glm_vec3_copy(place, position);
    glm_vec3_muladds(camera.front, -reach, position);
    glm_vec3_muladds(right,
                     -(seen.x + seen.w * 0.5f - pane.x - pane.w * 0.5f) *
                         pixel * reach, position);
    glm_vec3_muladds(up,
                     -(seen.y + seen.h * 0.5f - pane.y - pane.h * 0.5f) *
                         pixel * reach, position);
    go(position, place, covered);
    free(things.corners);
    return;
  }
  if (!things.count) { /* nothing chosen, nothing pointed at: everything */
    for (size_t i = 0; i < scene->meshes.count; ++i)
      if (scene->meshes.items[i].visible)
        add_mesh(&things, (int)i);
    for (size_t i = 0; i < scene->sdf_count; ++i)
      add_sdf(&things, (int)i);
  }

  vec3 low, high, middle;
  glm_vec3_broadcast(INFINITY, low);
  glm_vec3_broadcast(-INFINITY, high);
  for (size_t i = 0; i < things.count * 8; ++i) {
    glm_vec3_minv(low, things.corners[0][i], low);
    glm_vec3_maxv(high, things.corners[0][i], high);
  }
  glm_vec3_center(low, high, middle);
  /* Something without a size still needs air around it. */
  const float nearest =
      fmaxf(2.0f * camera.near_plane, 0.25f * glm_vec3_distance(low, high));
  vec3 position;
  if (things.count &&
      obs_view_fit(camera.front, camera.up, camera.fov, pane, seen, 0.8f,
                   fmaxf(nearest, 0.1f), (vec3 const *)things.corners,
                   things.count * 8, position))
    go(position, middle, covered);
  free(things.corners);
}
