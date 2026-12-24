/// scene — scene subsystem
#include "scene.h"
#include "renderer.h"
#include "physics.h"
#include <string.h>

/// Implementation

static Scene s_default_scene;
Scene *scene = &s_default_scene;

static uint64_t s_scene_structure_epoch;
void scene_tree_bump_revision(SceneTree *tree) {
  if (++s_scene_structure_epoch == 0)
    ++s_scene_structure_epoch;
  tree->revision = s_scene_structure_epoch;
}

static uint64_t s_mesh_epoch, s_sdf_epoch, s_gltf_epoch, s_sdf_lifetime_epoch;
static void bump_sdf_lifetime(Scene *s) {
  if (++s_sdf_lifetime_epoch == 0)
    ++s_sdf_lifetime_epoch;
  s->sdf_lifetime_epoch = s_sdf_lifetime_epoch;
}
void scene_bump_mesh_revision(Scene *s) {
  if (++s_mesh_epoch == 0)
    ++s_mesh_epoch;
  s->mesh_revision = s_mesh_epoch;
}
void scene_bump_sdf_revision(Scene *s) {
  if (++s_sdf_epoch == 0)
    ++s_sdf_epoch;
  s->sdf_revision = s_sdf_epoch;
}
void scene_bump_gltf_revision(Scene *s) {
  if (++s_gltf_epoch == 0)
    ++s_gltf_epoch;
  s->gltf_revision = s_gltf_epoch;
}

void scene_init(Scene *s) {
  bump_sdf_lifetime(s);
  scene_bump_mesh_revision(s);
  scene_bump_sdf_revision(s);
  scene_bump_gltf_revision(s);
  // Initialize the virtual root node at index 0
  scene_tree_bump_revision(&s->tree);
  s->tree.count = 0;
  s->tree.root = 0;
  scene_tree_add_node(&s->tree, "Scene", -1, -1);
  const int32_t camera_node =
      scene_tree_add_node(&s->tree, "Camera", s->tree.root, -1);
  if (camera_node >= 0)
    s->tree.nodes[camera_node].kind = OBS_SCENE_NODE_CAMERA;
  s->editor_camera = (ObsSceneCameraState){
      .position = {7.348469f, 6.0f, 7.348469f},
      .look_at = {0.0f, 0.0f, 0.0f},
      .orbit_pivot = {0.0f, 0.0f, 0.0f},
      .yaw = -135.0f,
      .pitch = -30.0f,
      .fov = 45.0f,
      .near_plane = 0.1f,
      .far_plane = 100.0f,
      .orbit_distance = 12.0f,
      .use_look_at = true,
      .valid = true,
  };
  meshes_init(&s->meshes);
  s->materials = (ObsMaterialLibrary){0};
  s->gltf_instances = NULL;
  s->gltf_instance_count = 0;
  s->gltf_instance_capacity = 0;

  s->sdfs = NULL;
  s->sdf_count = 0;
  s->sdf_capacity = 0;
  if (s == scene)
    flushSdfSSBO();
}

void omdl_scene_graph_destroy(OmdlSceneGraph *g) {
  if (!g)
    return;
  free(g->nodes);
  free(g->world_transforms);
  free(g->local_transforms);
  free(g->script_translations);
  free(g->topology_order);
  free(g->skins);
  free(g->skin_joints);
  free(g->skin_ibms);
  free(g->anims);
  free(g->channels);
  free(g->anim_floats);
  obs_skin_override_index_destroy(&g->bone_override_index);
  obs_animation_channel_index_destroy(&g->animation_channel_index);
  free(g);
}

void scene_release_texture_leases(Scene *s) {
  if (!s)
    return;
  for (size_t i = 0; i < s->gltf_instance_count; ++i)
    obs_cache_texture_lease_release(&s->gltf_instances[i].texture_lease);
}

void scene_gltf_instance_destroy(GLTFInstance *instance) {
  if (!instance)
    return;
  obs_cache_texture_lease_release(&instance->texture_lease);
  if (instance->animations) {
    for (size_t a = 0; a < instance->animation_count; ++a) {
      Animation *anim = &instance->animations[a];
      free(anim->name);
      for (size_t c = 0; c < anim->channel_count; ++c) {
        AnimationChannel *channel = &anim->channels[c];
        free(channel->times);
        free(channel->translations);
        free(channel->rotations);
        free(channel->scales);
        free(channel->weights);
      }
      free(anim->channels);
    }
    free(instance->animations);
  }
  omdl_scene_graph_destroy(instance->gltf_data);
  free(instance->source_path);
  *instance = (GLTFInstance){0};
}

void scene_cleanup(Scene *s) {
  bump_sdf_lifetime(s);
  scene_bump_mesh_revision(s);
  scene_bump_sdf_revision(s);
  scene_bump_gltf_revision(s);
  scene_tree_bump_revision(&s->tree);
  meshes_destroy(context.device, &s->meshes);
  obs_material_library_destroy(&s->materials);

  if (s->sdfs) {
    free(s->sdfs);
    s->sdfs = NULL;
  }
  s->sdf_count = 0;
  s->sdf_capacity = 0;
  if (s == scene)
    flushSdfSSBO();

  for (size_t i = 0; i < s->gltf_instance_count; i++) {
    scene_gltf_instance_destroy(&s->gltf_instances[i]);
  }

  if (s->gltf_instances) {
    free(s->gltf_instances);
    s->gltf_instances = NULL;
  }

  s->gltf_instance_count = 0;
  s->gltf_instance_capacity = 0;
}

/// Mesh removal

int32_t scene_tree_find_mesh(const SceneTree *tree, int32_t mesh_index) {
  for (int32_t i = 0; tree && mesh_index >= 0 && i < tree->count; ++i)
    if (tree->nodes[i].mesh_index == mesh_index)
      return i;
  return -1;
}

int32_t scene_tree_group(SceneTree *tree, const char *name, int32_t first) {
  bool any = false;
  for (int32_t i = first; i < tree->count; ++i)
    any |= tree->nodes[i].parent == 0;
  const int32_t group = any ? scene_tree_add_node(tree, name, 0, -1) : -1;
  if (group < 0)
    return -1;
  int32_t *from = &tree->nodes[0].first_child;
  int32_t *to = &tree->nodes[group].first_child;
  while (*from >= 0) {
    const int32_t node = *from;
    if (node < first || node == group) {
      from = &tree->nodes[node].next_sibling;
      continue;
    }
    *from = tree->nodes[node].next_sibling;
    tree->nodes[node].parent = group;
    tree->nodes[node].next_sibling = -1;
    *to = node;
    to = &tree->nodes[node].next_sibling;
  }
  scene_tree_bump_revision(tree);
  return group;
}

void scene_tree_remove(SceneTree *tree, int32_t node) {
  if (!tree || node <= 0 || node >= tree->count)
    return;
  /* Unlink, then close the gaps, sending each index where its node went. */
  const int32_t parent = tree->nodes[node].parent;
  if (parent >= 0 && parent < tree->count) {
    int32_t *link = &tree->nodes[parent].first_child;
    while (*link >= 0 && *link != node)
      link = &tree->nodes[*link].next_sibling;
    if (*link == node)
      *link = tree->nodes[node].next_sibling;
  }
  static int32_t moved[SCENE_TREE_MAX_NODES];
  int32_t kept = 0;
  for (int32_t i = 0; i < tree->count; ++i) {
    int32_t up = i, steps = 0;
    while (up > 0 && up != node && steps++ < tree->count)
      up = tree->nodes[up].parent;
    moved[i] = up == node ? -1 : kept++;
  }
  for (int32_t i = 0; i < tree->count; ++i) {
    if (moved[i] < 0)
      continue;
    SceneNode *to = &tree->nodes[moved[i]];
    *to = tree->nodes[i];
    int32_t *links[] = {&to->parent, &to->first_child, &to->next_sibling};
    for (int l = 0; l < 3; ++l)
      if (*links[l] >= 0)
        *links[l] = moved[*links[l]];
  }
  tree->count = kept;
  scene_tree_bump_revision(tree);
}

/* An instance's graph counts its meshes from the start of the instance. */
static void shift_graph_meshes(OmdlSceneGraph *graph, int32_t from, int32_t by) {
  for (uint32_t n = 0; graph && n < graph->node_count; ++n) {
    int32_t *mesh = &graph->nodes[n].mesh_idx;
    if (by < 0 && *mesh == from)
      *mesh = -1;
    else if (*mesh >= from)
      *mesh += by;
  }
}

Mesh scene_take_mesh(Scene *s, size_t index) {
  if (!s || index >= s->meshes.count)
    return (Mesh){0};
  Mesh *items = s->meshes.items;
  physics_destroy_body(&items[index]);
  Mesh taken = items[index];
  memmove(&items[index], &items[index + 1],
          (s->meshes.count - index - 1) * sizeof(*items));
  items[--s->meshes.count] = (Mesh){0};
  for (int32_t i = 0; i < s->tree.count; ++i) {
    int32_t *mesh = &s->tree.nodes[i].mesh_index;
    if (*mesh == (int32_t)index)
      *mesh = -1;
    else if (*mesh > (int32_t)index)
      --*mesh;
  }
  for (size_t i = 0; i < s->gltf_instance_count; ++i) {
    GLTFInstance *instance = &s->gltf_instances[i];
    if (instance->mesh_start_index > index) {
      --instance->mesh_start_index;
    } else if (index < instance->mesh_start_index + instance->mesh_count) {
      shift_graph_meshes(instance->gltf_data,
                         (int32_t)(index - instance->mesh_start_index), -1);
      --instance->mesh_count;
    }
  }
  scene_bump_mesh_revision(s);
  return taken;
}

void scene_put_mesh(Scene *s, size_t index, Mesh mesh) {
  if (!s || index > s->meshes.count || s->meshes.count >= s->meshes.capacity)
    return;
  Mesh *items = s->meshes.items;
  memmove(&items[index + 1], &items[index],
          (s->meshes.count - index) * sizeof(*items));
  items[index] = mesh;
  ++s->meshes.count;
  for (size_t i = 0; i < s->gltf_instance_count; ++i)
    if (s->gltf_instances[i].mesh_start_index >= index)
      ++s->gltf_instances[i].mesh_start_index;
  if (items[index].collider_type)
    (void)physics_rebuild_mesh(&items[index]);
  scene_bump_mesh_revision(s);
}
