/// moved — all that is selected, moved as one, and every move can be taken back
#include "moved.h"
#include "editor_internal.h"
#include "gizmo.h"
#include "gltf_transform_internal.h"
#include "physics.h"
#include "world_shape.h"

/// State

/* All one needs to put a thing where it is. */
typedef struct {
  mat4 world, local, root, bone;
  vec4 size;
} Place;
typedef struct {
  int mesh, field;            /* one of them is -1 */
  bool whole;                 /* its model moves as one, and this mesh stands for it */
  int32_t joint, node;        /* of a bone, else -1 */
  size_t vertices, indices;   /* to know it again when others came or went */
  Place before, after;
} Thing;
typedef struct {
  Scene *scene;
  Thing *things;
  int count;
  double when;
  char what[24];
} Move;

#define MOVES 64
#define FEW 64 /* so many are looked at again in every frame */
static Move s_now;
static bool s_active;
static vec3 s_pivot, s_low, s_high;
static Move s_done[MOVES];
static int s_count, s_at; /* moves kept, and how many of them are in effect */

/// Reading and writing one thing

static Mesh *mesh_of(const Thing *t) {
  return t->mesh >= 0 && t->mesh < (int)scene->meshes.count ? &scene->meshes.items[t->mesh] : NULL;
}
static OmdlSceneGraph *graph_of(const Thing *t) {
  GLTFInstance *instance = find_gltf_instance_for_mesh(t->mesh);
  return instance ? instance->gltf_data : NULL;
}

static void field_world(int index, mat4 world) {
  mat4 __attribute__((aligned(32))) inverse;
  memcpy(inverse, scene->sdfs[index].inverseTransform, sizeof(mat4));
  glm_mat4_inv(inverse, world);
}

/* From its root down, after that has moved. */
static bool rebuild(GLTFInstance *instance) {
  if (!instance || !instance->gltf_data)
    return false;
  OmdlSceneGraph *graph = instance->gltf_data;
  if (graph->node_count &&
      (!graph->topology_order || !graph->local_transforms ||
       !graph->world_transforms || !graph->nodes))
    return false;

  for (uint32_t i = 0; i < graph->node_count; ++i) {
    const uint32_t node_index = graph->topology_order[i];
    const int32_t parent = graph->nodes[node_index].parent;
    if (parent >= 0)
      glm_mat4_mul(graph->world_transforms[parent],
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    else
      glm_mat4_mul(instance->instance_transform,
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
  }

  if (instance->mesh_start_index > scene->meshes.count ||
      instance->mesh_count > scene->meshes.count - instance->mesh_start_index)
    return false;
  for (uint32_t node_index = 0; node_index < graph->node_count; ++node_index) {
    const int32_t relative_mesh = graph->nodes[node_index].mesh_idx;
    if (relative_mesh < 0 || (size_t)relative_mesh >= instance->mesh_count)
      continue;
    const size_t mesh_index =
        instance->mesh_start_index + (size_t)relative_mesh;
    Mesh *mesh = &scene->meshes.items[mesh_index];
    glm_mat4_copy(graph->world_transforms[node_index], mesh->model);
    physics_set_transform(mesh);
  }
  return true;
}

static void read_place(const Thing *t, Place *p) {
  glm_mat4_identity(p->local);
  glm_mat4_identity(p->root);
  glm_mat4_identity(p->bone);
  glm_vec4_zero(p->size);
  if (t->mesh < 0) {
    field_world(t->field, p->world);
    glm_vec4_copy(scene->sdfs[t->field].size, p->size);
    return;
  }
  Mesh *mesh = mesh_of(t);
  if (t->joint >= 0) {
    OmdlSceneGraph *graph = graph_of(t);
    const MeshBoneOverride *bone = mesh_bone_override_get(mesh, (uint32_t)t->joint, false);
    if (bone && bone->active)
      glm_mat4_copy((vec4 *)bone->world_offset, p->bone);
    glm_mat4_copy(graph->world_transforms[t->node], p->world);
    return;
  }
  glm_mat4_copy(mesh->model, p->world);
  glm_mat4_copy(mesh->local_transform, p->local);
  GLTFInstance *instance = find_gltf_instance_for_mesh(t->mesh);
  if (instance)
    glm_mat4_copy(instance->instance_transform, p->root);
}

static void write_place(const Thing *t, Place *p) {
  if (t->mesh < 0) { /* it turns and moves; how large it is lies in its size */
    mat4 __attribute__((aligned(32))) rigid, inverse;
    glm_mat4_copy(p->world, rigid);
    for (int i = 0; i < 3; ++i)
      glm_vec3_normalize(rigid[i]);
    glm_mat4_inv(rigid, inverse);
    memcpy(scene->sdfs[t->field].inverseTransform, inverse, sizeof(mat4));
    glm_vec4_copy(p->size, scene->sdfs[t->field].size);
    return;
  }
  Mesh *mesh = mesh_of(t);
  if (!mesh)
    return;
  GLTFInstance *instance = find_gltf_instance_for_mesh(t->mesh);
  if (t->joint >= 0) {
    MeshBoneOverride *bone = mesh_bone_override_get(mesh, (uint32_t)t->joint, true);
    OmdlSceneGraph *graph = instance ? instance->gltf_data : NULL;
    if (!bone || !graph)
      return;
    bone->active = true;
    glm_mat4_copy(p->bone, bone->world_offset);
    glm_mat4_copy(p->world, graph->world_transforms[t->node]);
  } else if (t->whole && instance) {
    if (memcmp(instance->instance_transform, p->root, sizeof(mat4)) == 0)
      return; /* it is there: do not wear it down by rounding */
    glm_mat4_copy(p->root, instance->instance_transform);
    (void)rebuild(instance);
    return;
  } else if (instance && instance->gltf_data) {
    const int32_t node = editor_gltf_mesh_node(instance, t->mesh);
    editor_gltf_store_node_local(instance, node, mesh, p->local);
    editor_gltf_store_node_world(instance, node, p->world);
    for (size_t i = 0; i < instance->mesh_count; ++i) {
      const int other = (int)(instance->mesh_start_index + i);
      if (editor_gltf_mesh_node(instance, other) == node)
        physics_set_transform(&scene->meshes.items[other]);
    }
    glm_mat4_copy(p->world, mesh->model);
  } else {
    glm_mat4_copy(p->world, mesh->model);
    glm_mat4_copy(p->local, mesh->local_transform);
  }
  physics_set_transform(mesh);
}

static void show(const Move *move) {
  bool meshes = false, fields = false;
  for (int i = 0; i < move->count; ++i) {
    meshes |= move->things[i].mesh >= 0;
    fields |= move->things[i].mesh < 0;
  }
  if (meshes)
    markMeshesSSBODirty(&context);
  if (fields)
    flushSdfSSBO();
}

/// Beginning

static bool find_bone(int mesh, int32_t *joint, int32_t *node) {
  if (!editor_show_bones || !editor_selected_bone || mesh < 0 || mesh >= (int)scene->meshes.count || !scene->meshes.items[mesh].jointCount)
    return false;
  GLTFInstance *instance = find_gltf_instance_for_mesh(mesh);
  OmdlSceneGraph *graph = instance ? instance->gltf_data : NULL;
  if (!graph)
    return false;
  const ptrdiff_t bone = (OmdlNode *)editor_selected_bone - graph->nodes;
  const uint32_t at = (uint32_t)(uintptr_t)scene->meshes.items[mesh].node;
  if (bone < 0 || bone >= (ptrdiff_t)graph->node_count || at >= graph->node_count || graph->nodes[at].skin_idx < 0)
    return false;
  const OmdlSkin *skin = &graph->skins[graph->nodes[at].skin_idx];
  for (uint32_t j = 0; j < skin->joints_count; ++j)
    if (graph->skin_joints[skin->joints_offset + j] == (uint32_t)bone) {
      *joint = (int32_t)j;
      *node = (int32_t)bone;
      return true;
    }
  return false;
}

static void add(Move *move, Thing t, bool look) {
  if (t.mesh >= 0) {
    const Mesh *mesh = &scene->meshes.items[t.mesh];
    t.vertices = mesh->vertexCount;
    t.indices = mesh->indexCount;
    GLTFInstance *instance = t.joint < 0 ? find_gltf_instance_for_mesh(t.mesh) : NULL;
    t.whole = instance && instance->gltf_data && editor_gltf_group_is_selected(instance);
    if (t.whole) /* one of them speaks for all */
      for (int i = 0; i < move->count; ++i)
        if (move->things[i].whole && find_gltf_instance_for_mesh(move->things[i].mesh) == instance)
          return;
  }
  read_place(&t, &t.before);
  if (!look)
    t.after = t.before;
  move->things[move->count++] = t;
}

/* Into things of its own, which the caller frees, or for a look into some that
 * are used again. */
static bool gather(Move *move, int mesh, int field, bool look) {
  static Thing *kept;
  static int room;
  *move = (Move){.scene = scene};
  if (!scene)
    return false;
  static int meshes[SCENE_TREE_MAX_NODES];
  int fields[MAX_SDF_PRIMITIVES], solid = 0, soft = 0;
  int32_t joint = -1, node = -1;
  const bool any = mesh < 0 && field < 0;
  if (any && find_bone(editor.inspector.selected_mesh_index, &joint, &node)) {
    meshes[solid++] = editor.inspector.selected_mesh_index;
  } else if (any) {
    solid = editor_selected_meshes(meshes, SCENE_TREE_MAX_NODES);
    soft = editor_selected_fields(fields, MAX_SDF_PRIMITIVES);
  } else if (mesh >= 0 && mesh < (int)scene->meshes.count) {
    meshes[solid++] = mesh;
  } else if (mesh < 0 && field < (int)scene->sdf_count) {
    fields[soft++] = field;
  }
  if (solid + soft == 0)
    return false;
  if (look && solid + soft > room) {
    free(kept);
    room = solid + soft + 32;
    kept = malloc((size_t)room * sizeof(Thing));
    room = kept ? room : 0;
  }
  move->things = look ? kept : malloc((size_t)(solid + soft) * sizeof(Thing));
  if (!move->things)
    return false;
  for (int i = 0; i < solid; ++i)
    add(move, (Thing){.mesh = meshes[i], .field = -1, .joint = joint, .node = node}, look);
  for (int i = 0; i < soft; ++i)
    add(move, (Thing){.mesh = -1, .field = fields[i], .joint = -1, .node = -1}, look);
  return true;
}

static void mesh_box(int index, vec3 low, vec3 high) {
  Mesh *mesh = &scene->meshes.items[index];
  if (!(mesh->aabbMax[0] >= mesh->aabbMin[0]))
    return;
  vec3 box[2], world[2];
  glm_vec3_copy(mesh->aabbMin, box[0]);
  glm_vec3_copy(mesh->aabbMax, box[1]);
  glm_aabb_transform(box, mesh->model, world);
  glm_vec3_minv(low, world[0], low);
  glm_vec3_maxv(high, world[1], high);
}
static void measure(const Move *move, vec3 pivot, vec3 low, vec3 high) {
  glm_vec3_fill(low, INFINITY);
  glm_vec3_fill(high, -INFINITY);
  for (int i = 0; i < move->count; ++i) {
    const Thing *t = &move->things[i];
    if (t->mesh < 0) {
      vec3 half = {0.0f, 0.0f, 0.0f}, box[2];
      (void)obs_world_shape_extent(&scene->sdfs[t->field], half);
      glm_vec3_negate_to(half, box[0]);
      glm_vec3_copy(half, box[1]);
      glm_aabb_transform(box, (vec4 *)t->before.world, box);
      glm_vec3_minv(low, box[0], low);
      glm_vec3_maxv(high, box[1], high);
    } else if (t->whole) {
      const GLTFInstance *instance = find_gltf_instance_for_mesh(t->mesh);
      for (size_t k = 0; k < instance->mesh_count; ++k)
        mesh_box((int)(instance->mesh_start_index + k), low, high);
    } else {
      mesh_box(t->mesh, low, high);
    }
  }
  const Thing *first = &move->things[0];
  glm_vec3_copy((float *)(first->whole ? first->before.root[3] : first->before.world[3]), pivot);
  if (first->joint >= 0 || !(high[0] >= low[0]))
    return;
  /* Turning around a point far outside of a thing is nobody's wish. */
  bool inside = move->count == 1;
  for (int k = 0; k < 3; ++k) {
    const float room = 0.05f + 0.25f * (high[k] - low[k]);
    inside = inside && pivot[k] > low[k] - room && pivot[k] < high[k] + room;
  }
  if (!inside)
    glm_vec3_center(low, high, pivot);
}

bool editor_moved_begin(int mesh, int field) {
  if (s_active || !gather(&s_now, mesh, field, false))
    return false;
  measure(&s_now, s_pivot, s_low, s_high);
  s_active = true;
  return true;
}
bool editor_moved_active(void) { return s_active; }
int editor_moved_count(void) { return s_active ? s_now.count : 0; }
bool editor_moved_bone(void) { return s_active && s_now.things[0].joint >= 0; }
bool editor_moved_has_mesh(int mesh) {
  if (!s_active || mesh < 0)
    return false;
  const GLTFInstance *instance = find_gltf_instance_for_mesh(mesh);
  for (int i = 0; i < s_now.count; ++i)
    if (s_now.things[i].mesh == mesh ||
        (s_now.things[i].whole && instance && find_gltf_instance_for_mesh(s_now.things[i].mesh) == instance))
      return true;
  return false;
}
bool editor_moved_has_field(int field) {
  for (int i = 0; s_active && field >= 0 && i < s_now.count; ++i)
    if (s_now.things[i].mesh < 0 && s_now.things[i].field == field)
      return true;
  return false;
}
int editor_moved_mesh(void) { return s_active ? s_now.things[0].mesh : -1; }
void editor_moved_home(vec3 home) {
  const Thing *only = &s_now.things[0];
  if (s_now.count == 1)
    glm_vec3_copy((float *)(only->whole ? only->before.root[3] : only->before.world[3]), home);
  else
    glm_vec3_copy(s_pivot, home);
}
void editor_moved_pivot(vec3 pivot) { glm_vec3_copy(s_pivot, pivot); }
void editor_moved_box(vec3 low, vec3 high) {
  glm_vec3_copy(s_low, low);
  glm_vec3_copy(s_high, high);
}
static void axes_of(const Move *move, mat3 axes) {
  glm_mat4_pick3((vec4 *)move->things[0].before.world, axes);
  for (int i = 0; i < 3; ++i)
    if (glm_vec3_norm(axes[i]) > 1e-8f)
      glm_vec3_normalize(axes[i]);
    else
      glm_mat3_identity(axes);
}
void editor_moved_axes(mat3 axes) { axes_of(&s_now, axes); }
bool editor_moved_several(void) {
  int count = 0;
  for (int32_t i = 1; scene && i < scene->tree.count && count < 2; ++i)
    count += scene->tree.nodes[i].selected && (scene->tree.nodes[i].mesh_index >= 0 || scene->tree.nodes[i].sdf_index >= 0);
  return count > 1;
}
bool editor_moved_look(vec3 pivot, mat3 axes) {
  if (s_active) {
    glm_vec3_copy(s_pivot, pivot);
    axes_of(&s_now, axes);
    return true;
  }
  /* A whole town is not measured in every frame. */
  static struct { const Scene *scene; uint64_t tree; int mesh, field, count; double when; vec3 pivot; mat3 axes; } last;
  const double now = glfwGetTime();
  if (last.count > FEW && last.scene == scene && scene && last.tree == scene->tree.revision && now - last.when < 0.2 &&
      last.mesh == editor.inspector.selected_mesh_index && last.field == g_selected_sdf_index) {
    glm_vec3_copy(last.pivot, pivot);
    glm_mat3_copy(last.axes, axes);
    return true;
  }
  Move move;
  vec3 low, high;
  if (!gather(&move, -1, -1, true))
    return false;
  measure(&move, pivot, low, high);
  axes_of(&move, axes);
  last.scene = scene;
  last.tree = scene->tree.revision;
  last.mesh = editor.inspector.selected_mesh_index;
  last.field = g_selected_sdf_index;
  last.count = move.count;
  last.when = now;
  glm_vec3_copy(pivot, last.pivot);
  glm_mat3_copy(axes, last.axes);
  return true;
}

/// Moving

void editor_moved_apply(mat4 transform) {
  if (!s_active || !scene || scene != s_now.scene)
    return;
  for (int i = 0; i < s_now.count; ++i) {
    Thing *t = &s_now.things[i];
    glm_mat4_mul(transform, t->before.world, t->after.world);
    glm_mat4_mul(transform, t->before.root, t->after.root);
    glm_mat4_mul(transform, t->before.bone, t->after.bone);
    glm_mat4_mul(transform, t->before.local, t->after.local);
    if (t->mesh < 0) {
      float by[3];
      for (int k = 0; k < 3; ++k)
        by[k] = glm_vec3_norm(t->after.world[k]);
      obs_world_shape_stretch(scene->sdfs[t->field].type, t->before.size, by, t->after.size);
    } else if (!t->whole && t->joint < 0) {
      GLTFInstance *instance = find_gltf_instance_for_mesh(t->mesh);
      mat4 parent;
      if (instance && editor_gltf_parent_world(instance, editor_gltf_mesh_node(instance, t->mesh), parent)) {
        glm_mat4_inv(parent, parent);
        glm_mat4_mul(parent, t->after.world, t->after.local);
      }
    }
    write_place(t, &t->after);
  }
  show(&s_now);
}

/* Nothing of a turn is left, but where it is and how large. */
static void square(mat4 m) {
  vec3 size = {glm_vec3_norm(m[0]), glm_vec3_norm(m[1]), glm_vec3_norm(m[2])}, at;
  if (glm_mat4_det(m) < 0.0f)
    size[2] = -size[2];
  glm_vec3_copy(m[3], at);
  glm_mat4_identity(m);
  glm_translate(m, at);
  glm_scale(m, size);
}
bool editor_moved_straighten(void) {
  if (!s_active || editor_moved_bone())
    return false;
  for (int i = 0; i < s_now.count; ++i) {
    Thing *t = &s_now.things[i];
    t->after = t->before;
    square(t->after.world);
    square(t->after.root);
    square(t->after.local);
    GLTFInstance *instance = t->mesh >= 0 && !t->whole ? find_gltf_instance_for_mesh(t->mesh) : NULL;
    mat4 parent;
    if (instance && editor_gltf_parent_world(instance, editor_gltf_mesh_node(instance, t->mesh), parent))
      glm_mat4_mul(parent, t->after.local, t->after.world);
    write_place(t, &t->after);
  }
  show(&s_now);
  return true;
}

bool editor_moved_ground(mat4 transform, float *drop) {
  if (!s_active || !(s_high[0] >= s_low[0]) || editor_moved_bone())
    return false;
  static uint32_t own[256];
  uint32_t count = 0;
  for (int i = 0; i < s_now.count; ++i) {
    const Thing *t = &s_now.things[i];
    const GLTFInstance *instance = t->whole ? find_gltf_instance_for_mesh(t->mesh) : NULL;
    const size_t first = instance ? instance->mesh_start_index : (size_t)t->mesh, many = instance ? instance->mesh_count : 1;
    for (size_t k = 0; t->mesh >= 0 && k < many && count < 256; ++k)
      if (scene->meshes.items[first + k].physics_body_id)
        own[count++] = scene->meshes.items[first + k].physics_body_id;
  }
  vec3 box[2], now[2];
  glm_vec3_copy(s_low, box[0]);
  glm_vec3_copy(s_high, box[1]);
  glm_aabb_transform(box, transform, now);
  /* Its feet: the middle and near the corners. The highest ground holds it. */
  float best = -INFINITY;
  for (int i = 0; i < 5; ++i) {
    const float u = i == 0 ? 0.5f : (i - 1) & 1 ? 0.85f : 0.15f, v = i == 0 ? 0.5f : (i - 1) & 2 ? 0.85f : 0.15f;
    const float from[3] = {glm_lerp(now[0][0], now[1][0], u), fmaxf(now[1][1] + 0.05f, now[0][1] + 0.6f), glm_lerp(now[0][2], now[1][2], v)};
    float height;
    if (physics_ground_below(from, 60.0f, own, count, &height) && height > best)
      best = height;
  }
  if (!isfinite(best))
    return false;
  *drop = now[0][1] - best;
  return true;
}

/// Ending, and taking it back

static void forget(Move *move) {
  free(move->things);
  *move = (Move){0};
}
void editor_moved_keep(const char *what) {
  if (!s_active)
    return;
  s_active = false;
  bool changed = false;
  for (int i = 0; i < s_now.count && !changed; ++i)
    changed = memcmp(&s_now.things[i].before, &s_now.things[i].after, sizeof(Place)) != 0;
  if (!what || !changed) {
    forget(&s_now);
    return;
  }
  while (s_count > s_at)
    forget(&s_done[--s_count]);
  if (s_count == MOVES) {
    forget(&s_done[0]);
    memmove(&s_done[0], &s_done[1], (MOVES - 1) * sizeof(s_done[0]));
    --s_count;
  }
  s_now.when = glfwGetTime();
  snprintf(s_now.what, sizeof(s_now.what), "%s", what);
  s_done[s_count++] = s_now;
  s_at = s_count;
  s_now = (Move){0};
}
void editor_moved_cancel(void) {
  if (!s_active)
    return;
  if (scene == s_now.scene) {
    for (int i = 0; i < s_now.count; ++i)
      write_place(&s_now.things[i], &s_now.things[i].before);
    show(&s_now);
  }
  s_active = false;
  forget(&s_now);
}

/* Others may have been added or deleted since: it is the one that looks the
 * same and is where it was left. */
static bool found(Thing *t, const Place *left) {
  if (t->mesh < 0)
    return t->field < (int)scene->sdf_count;
  const vec4 *want = left->world;
  for (size_t i = 0; i < scene->meshes.count + 1; ++i) {
    const size_t at = i == 0 ? (size_t)t->mesh : i - 1;
    if (at >= scene->meshes.count)
      continue;
    const Mesh *mesh = &scene->meshes.items[at];
    if (mesh->vertexCount != t->vertices || mesh->indexCount != t->indices)
      continue;
    if (i == 0 || memcmp(mesh->model, want, sizeof(mat4)) == 0) {
      t->mesh = (int)at;
      return true;
    }
  }
  return false;
}
static bool put(Move *move, bool back) {
  if (move->scene != scene || s_active)
    return false;
  int done = 0;
  for (int i = 0; i < move->count; ++i) {
    Thing *t = &move->things[i];
    if (!found(t, back ? &t->after : &t->before))
      continue;
    write_place(t, back ? &t->before : &t->after);
    ++done;
  }
  show(move);
  return done > 0;
}
bool editor_moved_undo_available(double *when) {
  if (!scene || s_active || !s_at || s_done[s_at - 1].scene != scene)
    return false;
  if (when)
    *when = s_done[s_at - 1].when;
  return true;
}
bool editor_moved_undo(void) {
  if (!editor_moved_undo_available(NULL))
    return false;
  Move *move = &s_done[--s_at];
  const bool ok = put(move, true);
  if (ok) {
    char text[48];
    snprintf(text, sizeof(text), "Undid %s", move->what);
    message(MSG_INFO, text);
  }
  return ok;
}
bool editor_moved_redo(void) {
  if (s_active || s_at == s_count || s_done[s_at].scene != scene)
    return false;
  return put(&s_done[s_at++], false);
}
void editor_moved_forget(void) {
  while (s_count)
    forget(&s_done[--s_count]);
  s_at = 0;
  if (s_active)
    forget(&s_now);
  s_active = false;
}
