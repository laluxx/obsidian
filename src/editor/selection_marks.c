/// selection_marks — bounds, colliders and bones of what is selected, drawn over it
#include "selection_marks.h"
#include "camera.h"
#include "context.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "handles.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include <math.h>
#include <string.h>

void *editor_hovered_bone = NULL;

/// Bounds

static void draw_bounds(const Mesh *m) {
  vec3 bmin_l, bmax_l;
  glm_vec3_copy((float *)m->aabbMin, bmin_l);
  glm_vec3_copy((float *)m->aabbMax, bmax_l);
  line_set_width(2.0f);

  Color aabb_col;
  if (editor.inspector.aabb_use_mesh_color) {
    bool use_attenuation =
        (m->attenuationColor[0] < 0.999f || m->attenuationColor[1] < 0.999f ||
         m->attenuationColor[2] < 0.999f);
    if (use_attenuation) {
      aabb_col.r = m->attenuationColor[0] * 0.6f;
      aabb_col.g = m->attenuationColor[1] * 0.6f;
      aabb_col.b = m->attenuationColor[2] * 0.6f;
    } else {
      aabb_col.r = m->baseColorFactor[0] * 0.6f;
      aabb_col.g = m->baseColorFactor[1] * 0.6f;
      aabb_col.b = m->baseColorFactor[2] * 0.6f;
    }
    aabb_col.a = 1.0f;
  } else {
    aabb_col.r = editor.inspector.aabb_color[0];
    aabb_col.g = editor.inspector.aabb_color[1];
    aabb_col.b = editor.inspector.aabb_color[2];
    aabb_col.a = editor.inspector.aabb_color[3];
  }
  float frac = editor.inspector.aabb_full_lines ? 1.0f : 0.25f;
  for (int c = 0; c < 8; c++) {
    vec4 lp0 = {(c & 1) ? bmax_l[0] : bmin_l[0],
                (c & 2) ? bmax_l[1] : bmin_l[1],
                (c & 4) ? bmax_l[2] : bmin_l[2], 1.0f};
    vec4 wp0;
    glm_mat4_mulv((vec4 *)m->model, lp0, wp0);
    vec3 pt0 = {wp0[0], wp0[1], wp0[2]};

    for (int axis = 0; axis < 3; axis++) {
      int neighbor = c ^ (1 << axis);
      if (editor.inspector.aabb_full_lines && neighbor < c)
        continue; // Prevent double-drawing lines!

      vec4 lp1 = {(neighbor & 1) ? bmax_l[0] : bmin_l[0],
                  (neighbor & 2) ? bmax_l[1] : bmin_l[1],
                  (neighbor & 4) ? bmax_l[2] : bmin_l[2], 1.0f};
      vec4 wp1;
      glm_mat4_mulv((vec4 *)m->model, lp1, wp1);

      vec3 pt1 = {wp1[0], wp1[1], wp1[2]};
      vec3 end;
      for (int k = 0; k < 3; k++)
        end[k] = pt0[k] + (pt1[k] - pt0[k]) * frac;
      line(pt0, end, aabb_col);
    }
  }
}

/// Colliders

typedef struct { mat4 place; const ObsColliderForm *form; } ColliderFrame;

/* A point told by its distances across, up and across the long axis. */
static void collider_line(const ColliderFrame *c, const vec3 from, const vec3 to) {
  vec3 end[2];
  for (int i = 0; i < 2; ++i) {
    const float *p = i ? to : from;
    vec3 at;
    glm_vec3_copy((float *)c->form->centre, at);
    at[c->form->axis] += p[1];
    at[(c->form->axis + 1) % 3] += p[0];
    at[(c->form->axis + 2) % 3] += p[2];
    glm_mat4_mulv3((vec4 *)c->place, at, 1.0f, end[i]);
  }
  line(end[0], end[1], CT.collision);
}
static void collider_ring(const ColliderFrame *c, float up) {
  const float r = c->form->radius;
  for (int i = 0; i < 40; ++i) {
    const float a = GLM_PIf * (float)i / 20.0f, b = GLM_PIf * (float)(i + 1) / 20.0f;
    collider_line(c, (vec3){r * cosf(a), up, r * sinf(a)}, (vec3){r * cosf(b), up, r * sinf(b)});
  }
}
/* Two half circles over the ends, or whole ones when nothing is between. */
static void collider_domes(const ColliderFrame *c, float up) {
  const float r = c->form->radius;
  for (int turn = 0; turn < 2; ++turn)
    for (int i = 0; i < 40; ++i) {
      const float a = GLM_PIf * (float)i / 20.0f, b = GLM_PIf * (float)(i + 1) / 20.0f;
      const float ya = r * sinf(a), yb = r * sinf(b), side = i < 20 ? up : -up;
      const float xa = r * cosf(a), xb = r * cosf(b);
      collider_line(c, turn ? (vec3){0, ya + side, xa} : (vec3){xa, ya + side, 0},
                    turn ? (vec3){0, yb + side, xb} : (vec3){xb, yb + side, 0});
    }
}

/* Exactly what the physics uses, not what the mesh looks like. */
static void draw_collider(const Mesh *m) {
  line_set_width(2.0f);
  vec3 scale;
  glm_decompose_scalev((vec4 *)m->model, scale);
  const ObsColliderKind kind = (ObsColliderKind)m->collider_type;
  const ObsColliderForm form = obs_collider_form(kind, m->aabbMin, m->aabbMax, scale);
  ColliderFrame c = {.form = &form};
  glm_mat4_copy((vec4 *)m->model, c.place);
  for (int a = 0; a < 3; ++a)
    if (scale[a] > 1.0e-4f)
      glm_vec3_scale(c.place[a], 1.0f / scale[a], c.place[a]);
  if (kind == OBS_COLLIDER_HULL || (kind == OBS_COLLIDER_EXACT && m->mass > 0.0f)) {
    static float segments[1024][2][3];
    const uint32_t count = physics_mesh_wire(m, segments, 1024);
    for (uint32_t i = 0; i < count; ++i) {
      vec3 a, b;
      glm_mat4_mulv3(c.place, segments[i][0], 1.0f, a);
      glm_mat4_mulv3(c.place, segments[i][1], 1.0f, b);
      line(a, b, CT.collision);
    }
    return;
  }
  if (kind == OBS_COLLIDER_BOX || kind == OBS_COLLIDER_EXACT) {
    vec3 corner[8];
    for (int i = 0; i < 8; ++i) {
      vec3 at;
      for (int a = 0; a < 3; ++a)
        at[a] = form.centre[a] + (i >> a & 1 ? form.half[a] : -form.half[a]);
      glm_mat4_mulv3(c.place, at, 1.0f, corner[i]);
    }
    for (int i = 0; i < 8; ++i)
      for (int a = 0; a < 3; ++a) {
        const int j = i | 1 << a;
        if (j == i)
          continue;
        if (kind == OBS_COLLIDER_BOX) {
          line(corner[i], corner[j], CT.collision);
          continue;
        }
        /* The mesh is its own outline: only mark the corners around it. */
        vec3 near, far;
        glm_vec3_lerp(corner[i], corner[j], 0.12f, near);
        glm_vec3_lerp(corner[i], corner[j], 0.88f, far);
        line(corner[i], near, CT.collision);
        line(far, corner[j], CT.collision);
      }
    return;
  }
  const float up = kind == OBS_COLLIDER_BALL ? 0.0f : form.reach, r = form.radius;
  collider_ring(&c, up);
  if (up > 0.0f)
    collider_ring(&c, -up);
  if (kind != OBS_COLLIDER_CYLINDER)
    collider_domes(&c, up);
  for (int i = 0; up > 0.0f && i < 4; ++i) {
    const float x = r * cosf(GLM_PI_2f * (float)i), z = r * sinf(GLM_PI_2f * (float)i);
    collider_line(&c, (vec3){x, up, z}, (vec3){x, -up, z});
  }
}

/// Bones

/* Calls back for each bone of the mesh's skeleton with its two ends: to the
 * joints that hang on it, or a short nub where there are none. */
typedef void (*BoneVisit)(void *with, OmdlNode *node, vec3 from, vec3 to);
static void each_bone(int mesh, BoneVisit visit, void *with) {
  Mesh *m = &scene->meshes.items[mesh];
  GLTFInstance *instance = m->jointCount && m->node ? find_gltf_instance_for_mesh(mesh) : NULL;
  OmdlSceneGraph *graph = instance ? instance->gltf_data : NULL;
  const uint32_t at = (uint32_t)(uintptr_t)m->node;
  if (!graph || at >= graph->node_count || graph->nodes[at].skin_idx < 0)
    return;
  enum { MOST = 4096 };
  static bool joint[MOST], held[MOST];
  const OmdlSkin *skin = &graph->skins[graph->nodes[at].skin_idx];
  const uint32_t *joints = &graph->skin_joints[skin->joints_offset];
  const uint32_t nodes = graph->node_count < MOST ? graph->node_count : MOST;
  memset(joint, 0, nodes);
  memset(held, 0, nodes);
  for (uint32_t j = 0; j < skin->joints_count; ++j)
    if (joints[j] < nodes)
      joint[joints[j]] = true;
  for (uint32_t n = 0; n < nodes; ++n) {
    const int32_t parent = graph->nodes[n].parent;
    if (!joint[n] || parent < 0 || (uint32_t)parent >= nodes || !joint[parent])
      continue;
    held[parent] = true;
    visit(with, &graph->nodes[parent], graph->world_transforms[parent][3], graph->world_transforms[n][3]);
  }
  for (uint32_t n = 0; n < nodes; ++n) {
    if (!joint[n] || held[n])
      continue;
    const int32_t parent = graph->nodes[n].parent;
    vec3 from, to;
    glm_vec3_copy(graph->world_transforms[n][3], from);
    glm_vec3_zero(to);
    if (parent >= 0 && (uint32_t)parent < nodes && joint[parent])
      glm_vec3_sub(from, graph->world_transforms[parent][3], to);
    if (glm_vec3_norm2(to) > 1e-5f)
      glm_vec3_scale(to, 0.5f, to);
    else
      glm_mat4_mulv3(graph->world_transforms[n], (vec3){0.0f, 0.1f, 0.0f}, 0.0f, to);
    glm_vec3_add(from, to, to);
    visit(with, &graph->nodes[n], from, to);
  }
}

static void draw_bone(void *with, OmdlNode *node, vec3 from, vec3 to) {
  (void)with;
  bone(from, to, node == editor_selected_bone ? CT.bone_selected : node == editor_hovered_bone ? CT.bone_hover : CT.bone);
}
static void draw_bones(int mesh) {
  Material wire = {.baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f}, .isUnlit = 1, .isWireframe = 1, .albedoIndex = -1,
                   .normalMapIndex = -1, .metallicRoughIndex = -1, .aoIndex = -1, .emissiveIndex = -1,
                   .transmissionIndex = -1, .thicknessIndex = -1};
  set_material(&wire);
  each_bone(mesh, draw_bone, NULL);
  reset_material();
}

typedef struct { vec2 at; float nearest; OmdlNode *node; } BoneHover;
static void near_bone(void *with, OmdlNode *node, vec3 from, vec3 to) {
  BoneHover *h = with;
  vec2 a, b;
  if (!gizmo_world_pixel(from, a) || !gizmo_world_pixel(to, b))
    return;
  const float away = obs_handle_segment(h->at, a, b);
  if (away < fmaxf(18.0f, 0.15f * glm_vec2_distance(a, b)) && away < h->nearest) {
    h->nearest = away;
    h->node = node;
  }
}

/// Public interface

static bool valid(int mesh) { return scene && mesh >= 0 && mesh < (int)scene->meshes.count; }

void selection_marks_draw(int mesh) {
  if (!valid(mesh))
    return;
  const Mesh *m = &scene->meshes.items[mesh];
  if (editor.inspector.show_aabb)
    draw_bounds(m);
  if (m->collider_type > 0)
    draw_collider(m);
  if (editor_show_bones)
    draw_bones(mesh);
}

void selection_marks_hover(int mesh, float x, float y) {
  BoneHover h = {{x, y}, INFINITY, NULL};
  if (valid(mesh) && editor_show_bones)
    each_bone(mesh, near_bone, &h);
  editor_hovered_bone = h.node;
}
