#include "scene_buffers.h"
#include "atomic_file.h"
#include "camera.h"
#include "editor.h"
#include "gltf_loader.h"
#include "obj.h"
#include "object_identity.h"
#include "renderer.h"
#include "scene_variables.h"
#include "vulkan_setup.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define OBS_SCENE_BUFFER_NAME_MAX 128
#define OBS_SCENE_BUFFER_PATH_MAX 1024
#define OBS_SCN_MAX_ASSETS 4096u
#define OBS_SCN_MAGIC "OBSCN\r\n\032"
#define OBS_SCN_VERSION 5u

struct ObsSceneBuffer {
  uint64_t foreign_generation;
  Scene *scene;
  char name[OBS_SCENE_BUFFER_NAME_MAX];
  char path[OBS_SCENE_BUFFER_PATH_MAX];
  ObsSceneCacheState cache_state;
  ObsSceneAssetState asset_state;
  uint64_t last_animation_tick;
  bool animation_tick_valid;
  vec3 last_alpha_sort_camera;
  size_t last_alpha_sort_mesh_count;
  bool alpha_sort_valid;
  bool owns_scene;
  bool selection_valid;
  int selected_mesh_index;
  int selected_hierarchy_index;
  int selected_sdf_index;
  struct ObsSceneBuffer *next;
};

static ObsSceneBuffer *s_buffers;
static ObsSceneBuffer *s_buffers_tail;
static ObsSceneBuffer *s_current;
static ObsSceneBuffer *s_context_current;
static size_t s_buffer_count;
static bool s_buffers_initialized;
static bool s_unregistered_scene_cleaned;
static uint64_t s_next_foreign_generation;
extern int g_selected_sdf_index;
extern vec3 orbitPivot;
extern float orbitDistance;

static bool scene_buffer_camera_store(ObsSceneBuffer *buffer) {
  if (!buffer || !buffer->scene)
    return false;
  ObsSceneCameraState *state = &buffer->scene->editor_camera;
  glm_vec3_copy(camera.position, state->position);
  glm_vec3_copy(camera.look_at, state->look_at);
  glm_vec3_copy(orbitPivot, state->orbit_pivot);
  state->yaw = camera.yaw;
  state->pitch = camera.pitch;
  state->fov = camera.fov;
  state->near_plane = camera.near_plane;
  state->far_plane = camera.far_plane;
  state->orbit_distance = orbitDistance;
  state->use_look_at = camera.use_look_at;
  state->valid = true;
  return true;
}

static bool scene_buffer_camera_load(const ObsSceneBuffer *buffer) {
  if (!buffer || !buffer->scene || !buffer->scene->editor_camera.valid)
    return false;
  const ObsSceneCameraState *state = &buffer->scene->editor_camera;
  camera_init(&camera, (float *)state->position, state->yaw, state->pitch,
              camera.aspect_ratio > 0.0f ? camera.aspect_ratio : 1.0f);
  memcpy(camera.look_at, state->look_at, sizeof(camera.look_at));
  camera.use_look_at = state->use_look_at;
  camera.fov = state->fov > 0.0f ? state->fov : 45.0f;
  camera.near_plane = state->near_plane > 0.0f ? state->near_plane : 0.1f;
  camera.far_plane =
      state->far_plane > camera.near_plane ? state->far_plane : 100.0f;
  memcpy(orbitPivot, state->orbit_pivot, sizeof(orbitPivot));
  orbitDistance = state->orbit_distance > 0.001f
                      ? state->orbit_distance
                      : glm_vec3_distance(camera.position, orbitPivot);
  camera_update(&camera);
  return true;
}

static void copy_text(char *destination, size_t capacity, const char *source) {
  if (!capacity)
    return;
  if (!source)
    source = "";
  size_t length = strlen(source);
  if (length >= capacity)
    length = capacity - 1;
  memcpy(destination, source, length);
  destination[length] = '\0';
}

static void scene_buffer_set_name(ObsSceneBuffer *buffer, const char *name) {
  if (name && *name) {
    copy_text(buffer->name, sizeof(buffer->name), name);
    return;
  }
  copy_text(buffer->name, sizeof(buffer->name), "Scene");
}

static void scene_buffer_set_path(ObsSceneBuffer *buffer, const char *path) {
  if (!path || !*path)
    return;
  char *canonical = realpath(path, NULL);
  const char *display = canonical ? canonical : path;
  copy_text(buffer->path, sizeof(buffer->path), display);
  const char *base = strrchr(display, '/');
  base = base ? base + 1 : display;
  char name[OBS_SCENE_BUFFER_NAME_MAX];
  copy_text(name, sizeof(name), base);
  char *extension = strrchr(name, '.');
  if (extension)
    *extension = '\0';
  scene_buffer_set_name(buffer, name);
  free(canonical);
}

static void scene_buffer_append(ObsSceneBuffer *buffer) {
  if (++s_next_foreign_generation == 0)
    ++s_next_foreign_generation;
  buffer->foreign_generation = s_next_foreign_generation;
  if (!s_buffers)
    s_buffers = buffer;
  else
    s_buffers_tail->next = buffer;
  s_buffers_tail = buffer;
  ++s_buffer_count;
}

bool obs_scene_buffers_init(Scene *initial_scene, const char *name,
                            const char *source_path) {
  if (!initial_scene || s_buffers_initialized)
    return false;
  ObsSceneBuffer *buffer = calloc(1, sizeof(*buffer));
  if (!buffer)
    return false;
  buffer->scene = initial_scene;
  buffer->cache_state = OBS_SCENE_CACHE_NOT_APPLICABLE;
  buffer->asset_state = OBS_SCENE_ASSET_READY;
  buffer->selected_mesh_index = editor.inspector.selected_mesh_index;
  buffer->selected_hierarchy_index = editor.hierarchy.selected_index;
  buffer->selected_sdf_index = g_selected_sdf_index;
  buffer->selection_valid = true;
  scene_buffer_set_name(buffer, name);
  scene_buffer_set_path(buffer, source_path);
  (void)scene_buffer_camera_store(buffer);
  const char *extension = source_path ? strrchr(source_path, '.') : NULL;
  if (extension && (strcasecmp(extension, ".gltf") == 0 ||
                    strcasecmp(extension, ".glb") == 0))
    buffer->cache_state = obs_gltf_last_load_used_cache()
                              ? OBS_SCENE_CACHE_HIT
                              : OBS_SCENE_CACHE_MISS;
  scene_buffer_append(buffer);
  s_current = buffer;
  s_buffers_initialized = true;
  s_unregistered_scene_cleaned = false;
  return true;
}

static bool scene_buffer_load_scn(ObsSceneBuffer *buffer, const char *path);

static bool scene_buffer_load(ObsSceneBuffer *buffer, const char *path) {
  const char *extension = strrchr(path, '.');
  if (!extension)
    return false;
  if (strcasecmp(extension, ".scn") == 0)
    return scene_buffer_load_scn(buffer, path);
  if (strcasecmp(extension, ".gltf") == 0 ||
      strcasecmp(extension, ".glb") == 0) {
    bool loaded = load_gltf(path, buffer->scene);
    if (loaded)
      buffer->cache_state = obs_gltf_last_load_used_cache()
                                ? OBS_SCENE_CACHE_HIT
                                : OBS_SCENE_CACHE_MISS;
    return loaded;
  }
  if (strcasecmp(extension, ".obj") == 0) {
    Scene *active_scene = scene;
    scene = buffer->scene;
    size_t before = buffer->scene->meshes.count;
    /* load_obj takes a borrowed name and keeps an owned copy in Mesh. */
    (void)load_obj(path, buffer->name, (vec4){1.0f, 1.0f, 1.0f, 1.0f});
    scene = active_scene;
    buffer->cache_state = OBS_SCENE_CACHE_NOT_APPLICABLE;
    return buffer->scene->meshes.count > before;
  }
  return false;
}

static bool scn_mesh_belongs_to_asset(const Scene *owner, size_t mesh_index) {
  for (size_t i = 0; i < owner->gltf_instance_count; ++i) {
    const GLTFInstance *instance = &owner->gltf_instances[i];
    if (mesh_index >= instance->mesh_start_index &&
        mesh_index - instance->mesh_start_index < instance->mesh_count)
      return true;
  }
  return false;
}

static char *scn_relative_asset_path(const char *scene_path,
                                     const char *asset_path) {
  if (!scene_path || !*scene_path || !asset_path || !*asset_path)
    return NULL;
  char *directory = strdup(scene_path);
  if (!directory)
    return NULL;
  char *slash = strrchr(directory, '/');
  if (!slash) {
    memcpy(directory, ".", 2);
  } else if (slash == directory) {
    slash[1] = '\0';
  } else {
    *slash = '\0';
  }
  char *absolute_directory = realpath(directory, NULL);
  char *absolute_asset = realpath(asset_path, NULL);
  free(directory);
  if (!absolute_directory || !absolute_asset) {
    free(absolute_directory);
    free(absolute_asset);
    return asset_path[0] == '/' ? strdup(asset_path) : NULL;
  }

  size_t common = 0;
  while (absolute_directory[common] && absolute_asset[common] &&
         absolute_directory[common] == absolute_asset[common])
    ++common;
  while (common && absolute_directory[common - 1] != '/')
    --common;
  size_t parent_count = 0;
  for (const char *part = absolute_directory + common; *part;) {
    while (*part == '/')
      ++part;
    if (!*part)
      break;
    ++parent_count;
    while (*part && *part != '/')
      ++part;
  }
  const char *suffix = absolute_asset + common;
  size_t capacity = parent_count * 3u + strlen(suffix) + 1u;
  char *relative = malloc(capacity);
  if (relative) {
    size_t written = 0;
    for (size_t i = 0; i < parent_count; ++i) {
      memcpy(relative + written, "../", 3);
      written += 3;
    }
    memcpy(relative + written, suffix, strlen(suffix) + 1u);
  }
  free(absolute_directory);
  free(absolute_asset);
  return relative;
}

static bool scn_write_custom_mesh(FILE *file, const Mesh *mesh) {
  if (!file || !mesh || !mesh->name || !mesh->vertexCount ||
      mesh->megaBaseVertex == UINT32_MAX || mesh->jointCount ||
      mesh->morphCount || mesh->textureIndex >= 0 ||
      mesh->normalMapIndex >= 0 || mesh->metallicRoughIndex >= 0 ||
      mesh->aoIndex >= 0 || mesh->emissiveIndex >= 0 ||
      mesh->transmissionIndex >= 0 || mesh->thicknessIndex >= 0 ||
      (mesh->indexCount && mesh->megaBaseIndex == UINT32_MAX))
    return false;
  const size_t name_length = strnlen(mesh->name, 128);
  if (!name_length || name_length >= 128)
    return false;
  const uint32_t stored_name_length = (uint32_t)name_length;
  const uint32_t flags = (mesh->visible ? 1u : 0u) |
                         (mesh->wireframe ? 2u : 0u) |
                         (mesh->is_unlit ? 4u : 0u);
  const int32_t matcap_mode = mesh->matcap_mode;
  const int32_t alpha_mode = mesh->alpha_mode;
  const int32_t collider_type = mesh->collider_type;
  const float physics[3] = {mesh->mass, mesh->friction, mesh->restitution};
  const float transmission[7] = {
      mesh->transmissionFactor,  mesh->ior,
      mesh->thicknessFactor,     mesh->attenuationColor[0],
      mesh->attenuationColor[1], mesh->attenuationColor[2],
      mesh->attenuationDistance};
  Vertex *vertices = malloc((size_t)mesh->vertexCount * sizeof(*vertices));
  uint32_t *indices = mesh->indexCount
                          ? malloc((size_t)mesh->indexCount * sizeof(*indices))
                          : NULL;
  if (!vertices || (mesh->indexCount && !indices)) {
    free(vertices);
    free(indices);
    return false;
  }
  const bool read =
      megaBufferReadbackRange(
          &context, context.megaVertexBuffer,
          (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex),
          (VkDeviceSize)mesh->vertexCount * sizeof(Vertex), vertices) &&
      (!mesh->indexCount ||
       megaBufferReadbackRange(
           &context, context.megaIndexBuffer,
           (VkDeviceSize)mesh->megaBaseIndex * sizeof(uint32_t),
           (VkDeviceSize)mesh->indexCount * sizeof(uint32_t), indices));
  bool written =
      read &&
      fwrite(&stored_name_length, sizeof(stored_name_length), 1, file) == 1 &&
      fwrite(mesh->name, 1, name_length, file) == name_length &&
      fwrite(&mesh->vertexCount, sizeof(mesh->vertexCount), 1, file) == 1 &&
      fwrite(&mesh->indexCount, sizeof(mesh->indexCount), 1, file) == 1 &&
      fwrite(&mesh->looseEdgeCount, sizeof(mesh->looseEdgeCount), 1, file) ==
          1 &&
      fwrite(mesh->model, sizeof(float), 16, file) == 16 &&
      fwrite(mesh->local_transform, sizeof(float), 16, file) == 16 &&
      fwrite(mesh->aabbMin, sizeof(float), 3, file) == 3 &&
      fwrite(mesh->aabbMax, sizeof(float), 3, file) == 3 &&
      fwrite(mesh->baseColorFactor, sizeof(float), 4, file) == 4 &&
      fwrite(&mesh->metallicFactor, sizeof(float), 1, file) == 1 &&
      fwrite(&mesh->roughnessFactor, sizeof(float), 1, file) == 1 &&
      fwrite(&mesh->emissiveStrength, sizeof(float), 1, file) == 1 &&
      fwrite(mesh->emissiveFactor, sizeof(float), 3, file) == 3 &&
      fwrite(&mesh->alpha_cutoff, sizeof(float), 1, file) == 1 &&
      fwrite(&mesh->aoStrength, sizeof(float), 1, file) == 1 &&
      fwrite(&mesh->dispersion, sizeof(float), 1, file) == 1 &&
      fwrite(transmission, sizeof(float), 7, file) == 7 &&
      fwrite(&flags, sizeof(flags), 1, file) == 1 &&
      fwrite(&matcap_mode, sizeof(matcap_mode), 1, file) == 1 &&
      fwrite(&alpha_mode, sizeof(alpha_mode), 1, file) == 1 &&
      fwrite(&collider_type, sizeof(collider_type), 1, file) == 1 &&
      fwrite(physics, sizeof(float), 3, file) == 3 &&
      fwrite(vertices, sizeof(*vertices), mesh->vertexCount, file) ==
          mesh->vertexCount &&
      (!mesh->indexCount || fwrite(indices, sizeof(*indices), mesh->indexCount,
                                   file) == mesh->indexCount) &&
      (!mesh->looseEdgeCount ||
       (mesh->looseEdges && fwrite(mesh->looseEdges, sizeof(*mesh->looseEdges),
                                   (size_t)mesh->looseEdgeCount * 2,
                                   file) == (size_t)mesh->looseEdgeCount * 2));
  free(vertices);
  free(indices);
  return written;
}

static bool scn_write(FILE *file, const Scene *owner, const char *scene_path) {
  if (!file || !owner || owner->gltf_instance_count > OBS_SCN_MAX_ASSETS ||
      owner->sdf_count > MAX_SDF_PRIMITIVES || !owner->editor_camera.valid)
    return false;
  const uint32_t version = OBS_SCN_VERSION;
  const uint32_t asset_count = (uint32_t)owner->gltf_instance_count;
  const uint32_t sdf_count = owner->sdf_count;
  uint32_t custom_mesh_count = 0;
  for (size_t i = 0; i < owner->meshes.count; ++i)
    if (!scn_mesh_belongs_to_asset(owner, i))
      ++custom_mesh_count;
  const size_t custom_mesh_tree_nodes = (size_t)custom_mesh_count * 2u;
  if (custom_mesh_count > SCENE_TREE_MAX_NODES - 2 ||
      owner->tree.count < (int32_t)custom_mesh_tree_nodes ||
      custom_mesh_count > (SCENE_TREE_MAX_NODES - ((size_t)owner->tree.count -
                                                   custom_mesh_tree_nodes)) /
                              2u)
    return false;
  const ObsSceneCameraState *camera_state = &owner->editor_camera;
  const uint32_t use_look_at = camera_state->use_look_at ? 1u : 0u;
  if (fwrite(OBS_SCN_MAGIC, 1, 8, file) != 8 ||
      fwrite(&version, sizeof(version), 1, file) != 1 ||
      fwrite(&asset_count, sizeof(asset_count), 1, file) != 1 ||
      fwrite(&sdf_count, sizeof(sdf_count), 1, file) != 1 ||
      fwrite(&custom_mesh_count, sizeof(custom_mesh_count), 1, file) != 1 ||
      fwrite(camera_state->position, sizeof(float), 3, file) != 3 ||
      fwrite(camera_state->look_at, sizeof(float), 3, file) != 3 ||
      fwrite(camera_state->orbit_pivot, sizeof(float), 3, file) != 3 ||
      fwrite(&camera_state->yaw, sizeof(float), 1, file) != 1 ||
      fwrite(&camera_state->pitch, sizeof(float), 1, file) != 1 ||
      fwrite(&camera_state->fov, sizeof(float), 1, file) != 1 ||
      fwrite(&camera_state->near_plane, sizeof(float), 1, file) != 1 ||
      fwrite(&camera_state->far_plane, sizeof(float), 1, file) != 1 ||
      fwrite(&camera_state->orbit_distance, sizeof(float), 1, file) != 1 ||
      fwrite(&use_look_at, sizeof(use_look_at), 1, file) != 1)
    return false;

  for (uint32_t i = 0; i < asset_count; ++i) {
    const GLTFInstance *instance = &owner->gltf_instances[i];
    const char *source = instance->source_path;
    if (!source || !*source)
      return false;
    char *relative = scn_relative_asset_path(scene_path, source);
    if (!relative)
      return false;
    const char *path = relative;
    const size_t length = strnlen(path, 4096);
    const uint32_t stored_length = (uint32_t)length;
    bool written =
        length > 0 && length < 4096 &&
        fwrite(&stored_length, sizeof(stored_length), 1, file) == 1 &&
        fwrite(path, 1, length, file) == length && instance->gltf_data &&
        instance->gltf_data->nodes &&
        instance->gltf_data->node_count <= SCENE_TREE_MAX_NODES * 16u &&
        fwrite(instance->instance_transform, sizeof(float), 16, file) == 16 &&
        fwrite(&instance->gltf_data->node_count,
               sizeof(instance->gltf_data->node_count), 1, file) == 1;
    for (uint32_t node = 0; written && node < instance->gltf_data->node_count;
         ++node)
      written = fwrite(instance->gltf_data->nodes[node].base_matrix,
                       sizeof(float), 16, file) == 16;
    free(relative);
    if (!written)
      return false;
  }

  for (size_t i = 0; i < owner->meshes.count; ++i)
    if (!scn_mesh_belongs_to_asset(owner, i) &&
        !scn_write_custom_mesh(file, &owner->meshes.items[i]))
      return false;

  for (uint32_t i = 0; i < sdf_count; ++i) {
    const SdfPrimitive *primitive = &owner->sdfs[i];
    char name[128] = "SDF";
    for (int32_t node = 1; node < owner->tree.count; ++node) {
      if (owner->tree.nodes[node].sdf_index == (int32_t)i) {
        memcpy(name, owner->tree.nodes[node].name, sizeof(name));
        name[sizeof(name) - 1] = '\0';
        break;
      }
    }
    const uint32_t name_length = (uint32_t)strlen(name);
    if (fwrite(&name_length, sizeof(name_length), 1, file) != 1 ||
        fwrite(name, 1, name_length, file) != name_length ||
        fwrite(primitive->inverseTransform, sizeof(float), 16, file) != 16 ||
        fwrite(primitive->size, sizeof(float), 4, file) != 4 ||
        fwrite(primitive->color, sizeof(float), 4, file) != 4 ||
        fwrite(primitive->emissive, sizeof(float), 3, file) != 3 ||
        fwrite(&primitive->metallic, sizeof(float), 1, file) != 1 ||
        fwrite(&primitive->roughness, sizeof(float), 1, file) != 1 ||
        fwrite(&primitive->emissiveStrength, sizeof(float), 1, file) != 1 ||
        fwrite(&primitive->smoothness, sizeof(float), 1, file) != 1 ||
        fwrite(&primitive->type, sizeof(primitive->type), 1, file) != 1 ||
        fwrite(&primitive->operation, sizeof(primitive->operation), 1, file) !=
            1)
      return false;
  }
  return !ferror(file);
}

static char *scn_resolve_asset_path(const char *scene_path,
                                    const char *asset_path) {
  if (!scene_path || !asset_path || !*asset_path)
    return NULL;
  if (asset_path[0] == '/')
    return strdup(asset_path);
  char *directory = strdup(scene_path);
  if (!directory)
    return NULL;
  char *slash = strrchr(directory, '/');
  if (!slash) {
    memcpy(directory, ".", 2);
  } else if (slash == directory) {
    slash[1] = '\0';
  } else {
    *slash = '\0';
  }
  const size_t directory_length = strlen(directory);
  const size_t asset_length = strlen(asset_path);
  if (directory_length > SIZE_MAX - asset_length - 2u) {
    free(directory);
    return NULL;
  }
  char *resolved = malloc(directory_length + asset_length + 2u);
  if (resolved)
    snprintf(resolved, directory_length + asset_length + 2u, "%s/%s", directory,
             asset_path);
  free(directory);
  return resolved;
}

static bool scn_read_floats(FILE *file, float *values, size_t count) {
  if (fread(values, sizeof(*values), count, file) != count)
    return false;
  for (size_t i = 0; i < count; ++i)
    if (!isfinite(values[i]))
      return false;
  return true;
}

static bool scn_read_custom_mesh(FILE *file, Scene *owner, uint32_t version) {
  uint32_t name_length = 0, vertex_count = 0, index_count = 0;
  uint32_t loose_edge_count = 0;
  char name[128] = {0};
  Mesh metadata = {0};
  uint32_t flags = 0;
  int32_t matcap_mode = 0, alpha_mode = 0, collider_type = 0;
  float physics[3] = {0};
  float transmission[7] = {0};
  if (fread(&name_length, sizeof(name_length), 1, file) != 1 || !name_length ||
      name_length >= sizeof(name) ||
      fread(name, 1, name_length, file) != name_length ||
      memchr(name, '\0', name_length) ||
      fread(&vertex_count, sizeof(vertex_count), 1, file) != 1 ||
      fread(&index_count, sizeof(index_count), 1, file) != 1 || !vertex_count ||
      vertex_count > 16u * 1024u * 1024u || index_count > 48u * 1024u * 1024u ||
      (version >= 4 &&
       (fread(&loose_edge_count, sizeof(loose_edge_count), 1, file) != 1 ||
        loose_edge_count > 16u * 1024u * 1024u)) ||
      !scn_read_floats(file, (float *)metadata.model, 16) ||
      !scn_read_floats(file, (float *)metadata.local_transform, 16) ||
      !scn_read_floats(file, metadata.aabbMin, 3) ||
      !scn_read_floats(file, metadata.aabbMax, 3) ||
      !scn_read_floats(file, metadata.baseColorFactor, 4) ||
      !scn_read_floats(file, &metadata.metallicFactor, 1) ||
      !scn_read_floats(file, &metadata.roughnessFactor, 1) ||
      !scn_read_floats(file, &metadata.emissiveStrength, 1) ||
      !scn_read_floats(file, metadata.emissiveFactor, 3) ||
      !scn_read_floats(file, &metadata.alpha_cutoff, 1) ||
      !scn_read_floats(file, &metadata.aoStrength, 1) ||
      !scn_read_floats(file, &metadata.dispersion, 1) ||
      !scn_read_floats(file, transmission, 7) ||
      fread(&flags, sizeof(flags), 1, file) != 1 || flags > 7u ||
      fread(&matcap_mode, sizeof(matcap_mode), 1, file) != 1 ||
      fread(&alpha_mode, sizeof(alpha_mode), 1, file) != 1 ||
      fread(&collider_type, sizeof(collider_type), 1, file) != 1 ||
      !scn_read_floats(file, physics, 3) || matcap_mode < 0 ||
      matcap_mode > 2 || alpha_mode < 0 || alpha_mode > 2 ||
      collider_type < 0 || collider_type > 6)
    return false;
  name[name_length] = '\0';
  metadata.vertexCount = vertex_count;
  metadata.indexCount = index_count;
  metadata.textureIndex = -1;
  metadata.materialIndex = -1;
  metadata.normalMapIndex = -1;
  metadata.metallicRoughIndex = -1;
  metadata.aoIndex = -1;
  metadata.emissiveIndex = -1;
  metadata.transmissionIndex = -1;
  metadata.thicknessIndex = -1;
  metadata.visible = (flags & 1u) != 0;
  metadata.wireframe = (flags & 2u) != 0;
  metadata.is_unlit = (flags & 4u) != 0;
  metadata.matcap_mode = matcap_mode;
  metadata.alpha_mode = alpha_mode;
  metadata.collider_type = collider_type;
  metadata.mass = physics[0];
  metadata.friction = physics[1];
  metadata.restitution = physics[2];
  metadata.transmissionFactor = transmission[0];
  metadata.ior = transmission[1];
  metadata.thicknessFactor = transmission[2];
  glm_vec3_copy((vec3){transmission[3], transmission[4], transmission[5]},
                metadata.attenuationColor);
  metadata.attenuationDistance = transmission[6];
  Vertex *vertices = malloc((size_t)vertex_count * sizeof(*vertices));
  uint32_t *indices =
      index_count ? malloc((size_t)index_count * sizeof(*indices)) : NULL;
  uint32_t *loose_edges =
      loose_edge_count
          ? malloc((size_t)loose_edge_count * 2 * sizeof(*loose_edges))
          : NULL;
  if (!vertices || (index_count && !indices) ||
      (loose_edge_count && !loose_edges)) {
    free(vertices);
    free(indices);
    free(loose_edges);
    return false;
  }
  bool valid =
      fread(vertices, sizeof(*vertices), vertex_count, file) == vertex_count &&
      (!index_count ||
       fread(indices, sizeof(*indices), index_count, file) == index_count);
  for (uint32_t i = 0; valid && i < index_count; ++i)
    valid = indices[i] < vertex_count;
  if (valid && loose_edge_count)
    valid =
        fread(loose_edges, sizeof(*loose_edges), (size_t)loose_edge_count * 2,
              file) == (size_t)loose_edge_count * 2;
  for (uint32_t i = 0; valid && i < loose_edge_count; ++i)
    valid = loose_edges[i * 2] < vertex_count &&
            loose_edges[i * 2 + 1] < vertex_count &&
            loose_edges[i * 2] != loose_edges[i * 2 + 1];
  if (valid) {
    valid = obs_renderer_restore_static_mesh(owner, name, &metadata, vertices,
                                             indices);
    if (valid && loose_edge_count) {
      Mesh *restored = &owner->meshes.items[owner->meshes.count - 1];
      restored->looseEdges = loose_edges;
      restored->looseEdgeCount = loose_edge_count;
      loose_edges = NULL;
    }
  }
  free(vertices);
  free(indices);
  free(loose_edges);
  return valid;
}

static bool scn_read_gltf_state(FILE *file, GLTFInstance *instance) {
  if (!file || !instance || !instance->gltf_data)
    return false;
  OmdlSceneGraph *graph = instance->gltf_data;
  uint32_t node_count = 0;
  if (!scn_read_floats(file, (float *)instance->instance_transform, 16) ||
      fread(&node_count, sizeof(node_count), 1, file) != 1 ||
      node_count != graph->node_count ||
      (node_count && (!graph->nodes || !graph->local_transforms ||
                      !graph->world_transforms || !graph->topology_order)))
    return false;
  for (uint32_t i = 0; i < node_count; ++i) {
    OmdlNode *node = &graph->nodes[i];
    if (!scn_read_floats(file, (float *)node->base_matrix, 16))
      return false;
    glm_vec3_copy(node->base_matrix[3], node->translation);
    mat3 rotation;
    glm_mat4_pick3(node->base_matrix, rotation);
    for (int axis = 0; axis < 3; ++axis) {
      node->scale[axis] = glm_vec3_norm(rotation[axis]);
    }
    if (glm_mat4_det(node->base_matrix) < 0.0f)
      node->scale[2] = -node->scale[2];
    for (int axis = 0; axis < 3; ++axis) {
      if (fabsf(node->scale[axis]) > 1e-8f)
        glm_vec3_scale(rotation[axis], 1.0f / node->scale[axis],
                       rotation[axis]);
    }
    glm_mat3_quat(rotation, node->rotation);
    glm_mat4_copy(node->base_matrix, graph->local_transforms[i]);
  }
  for (uint32_t i = 0; i < node_count; ++i) {
    const uint32_t node_index = graph->topology_order[i];
    if (node_index >= node_count)
      return false;
    const int32_t parent = graph->nodes[node_index].parent;
    if (parent >= 0) {
      if ((uint32_t)parent >= node_count)
        return false;
      glm_mat4_mul(graph->world_transforms[parent],
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    } else {
      glm_mat4_mul(instance->instance_transform,
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    }
    const int32_t mesh_index = graph->nodes[node_index].mesh_idx;
    if (mesh_index >= 0) {
      if ((size_t)mesh_index >= instance->mesh_count ||
          instance->mesh_start_index + (size_t)mesh_index >=
              scene->meshes.count)
        return false;
      Mesh *mesh =
          &scene->meshes.items[instance->mesh_start_index + (size_t)mesh_index];
      glm_mat4_copy(graph->local_transforms[node_index], mesh->local_transform);
      glm_mat4_copy(graph->world_transforms[node_index], mesh->model);
    }
  }
  markMeshesSSBODirty(&context);
  return true;
}

static bool scene_buffer_load_scn(ObsSceneBuffer *buffer, const char *path) {
  if (!buffer || !buffer->scene || !path)
    return false;
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  char magic[8];
  uint32_t version = 0, asset_count = 0, sdf_count = 0, custom_mesh_count = 0;
  ObsSceneCameraState state = {0};
  uint32_t use_look_at = 0;
  float camera_values[6] = {0};
  bool valid =
      fread(magic, 1, sizeof(magic), file) == sizeof(magic) &&
      memcmp(magic, OBS_SCN_MAGIC, sizeof(magic)) == 0 &&
      fread(&version, sizeof(version), 1, file) == 1 &&
      (version >= 3u && version <= OBS_SCN_VERSION) &&
      fread(&asset_count, sizeof(asset_count), 1, file) == 1 &&
      asset_count <= OBS_SCN_MAX_ASSETS &&
      fread(&sdf_count, sizeof(sdf_count), 1, file) == 1 &&
      sdf_count <= MAX_SDF_PRIMITIVES &&
      fread(&custom_mesh_count, sizeof(custom_mesh_count), 1, file) == 1 &&
      custom_mesh_count <= SCENE_TREE_MAX_NODES - 2 &&
      scn_read_floats(file, state.position, 3) &&
      scn_read_floats(file, state.look_at, 3) &&
      scn_read_floats(file, state.orbit_pivot, 3) &&
      scn_read_floats(file, camera_values, 6) &&
      fread(&use_look_at, sizeof(use_look_at), 1, file) == 1 &&
      use_look_at <= 1u;
  if (valid) {
    state.yaw = camera_values[0];
    state.pitch = camera_values[1];
    state.fov = camera_values[2];
    state.near_plane = camera_values[3];
    state.far_plane = camera_values[4];
    state.orbit_distance = camera_values[5];
    state.fov = state.fov >= 1.0f && state.fov <= 120.0f ? state.fov : 0.0f;
    state.valid = state.fov > 0.0f && state.near_plane > 0.0f &&
                  state.far_plane > state.near_plane &&
                  state.orbit_distance >= 0.0f;
    state.use_look_at = use_look_at != 0;
    valid = state.valid;
  }

  Scene *previous_scene = scene;
  scene = buffer->scene;
  for (uint32_t i = 0; valid && i < asset_count; ++i) {
    uint32_t length = 0;
    if (fread(&length, sizeof(length), 1, file) != 1 || !length ||
        length >= 4096) {
      valid = false;
      break;
    }
    char source[4096];
    if (fread(source, 1, length, file) != length) {
      valid = false;
      break;
    }
    source[length] = '\0';
    const size_t old_instance_count = buffer->scene->gltf_instance_count;
    char *resolved_source = memchr(source, '\0', length)
                                ? NULL
                                : scn_resolve_asset_path(buffer->path, source);
    if (!resolved_source || !load_gltf(resolved_source, buffer->scene) ||
        buffer->scene->gltf_instance_count != old_instance_count + 1 ||
        !scn_read_gltf_state(
            file, &buffer->scene->gltf_instances[old_instance_count])) {
      free(resolved_source);
      valid = false;
      break;
    }
    free(resolved_source);
  }
  if (valid &&
      custom_mesh_count >
          (uint32_t)(SCENE_TREE_MAX_NODES - buffer->scene->tree.count) / 2u)
    valid = false;
  for (uint32_t i = 0; valid && i < custom_mesh_count; ++i)
    valid = scn_read_custom_mesh(file, buffer->scene, version);
  for (uint32_t i = 0; valid && i < sdf_count; ++i) {
    uint32_t name_length = 0;
    char name[128] = {0};
    SdfPrimitive primitive = {0};
    valid = fread(&name_length, sizeof(name_length), 1, file) == 1 &&
            name_length > 0 && name_length < sizeof(name) &&
            fread(name, 1, name_length, file) == name_length &&
            !memchr(name, '\0', name_length) &&
            scn_read_floats(file, (float *)primitive.inverseTransform, 16) &&
            scn_read_floats(file, primitive.size, 4) &&
            scn_read_floats(file, primitive.color, 4) &&
            scn_read_floats(file, primitive.emissive, 3) &&
            scn_read_floats(file, &primitive.metallic, 1) &&
            scn_read_floats(file, &primitive.roughness, 1) &&
            scn_read_floats(file, &primitive.emissiveStrength, 1) &&
            scn_read_floats(file, &primitive.smoothness, 1) &&
            fread(&primitive.type, sizeof(primitive.type), 1, file) == 1 &&
            fread(&primitive.operation, sizeof(primitive.operation), 1, file) ==
                1 &&
            primitive.type >= SDF_TYPE_SPHERE &&
            primitive.type <= SDF_TYPE_TERRAIN &&
            primitive.operation >= SDF_OP_UNION &&
            primitive.operation <= (primitive.world ? SDF_OP_STAIN : SDF_OP_SMOOTH_SUBTRACT);
    if (!valid)
      break;
    name[name_length] = '\0';
    mat4 transform;
    glm_mat4_inv(primitive.inverseTransform, transform);
    vec3 position = {transform[3][0], transform[3][1], transform[3][2]};
    int32_t index =
        obs_sdf_add_checked(buffer->scene, name, primitive.type, position,
                            primitive.size, primitive.color);
    if (index < 0) {
      valid = false;
      break;
    }
    buffer->scene->sdfs[index] = primitive;
  }
  scene = previous_scene;
  if (valid) {
    int trailing = fgetc(file);
    valid = trailing == EOF && !ferror(file);
  }
  fclose(file);
  if (!valid)
    return false;
  state.use_look_at = use_look_at != 0;
  buffer->scene->editor_camera = state;
  return true;
}

bool obs_scene_buffer_save(ObsSceneBuffer *buffer, const char *path) {
  if (!buffer || !buffer->scene || !path || !*path ||
      strnlen(path, OBS_SCENE_BUFFER_PATH_MAX) >= OBS_SCENE_BUFFER_PATH_MAX)
    return false;
  const char *extension = strrchr(path, '.');
  if (!extension || strcasecmp(extension, ".scn") != 0)
    return false;
  if (buffer == s_current)
    (void)scene_buffer_camera_store(buffer);
  char *bytes = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&bytes, &size);
  if (!stream)
    return false;
  bool valid = scn_write(stream, buffer->scene, path);
  if (fclose(stream) != 0)
    valid = false;
  if (valid)
    valid = obs_atomic_write_bytes(path, bytes, size);
  free(bytes);
  if (!valid)
    return false;
  scene_buffer_set_path(buffer, path);
  return true;
}

ObsSceneBuffer *obs_scene_buffer_open(const char *path) {
  if (!path || !*path || !s_buffers_initialized)
    return NULL;
  char *canonical = realpath(path, NULL);
  const char *identity = canonical ? canonical : path;
  for (ObsSceneBuffer *it = s_buffers; it; it = it->next) {
    if (it->path[0] && strcmp(it->path, identity) == 0) {
      free(canonical);
      return it;
    }
  }

  ObsSceneBuffer *buffer = calloc(1, sizeof(*buffer));
  Scene *loaded_scene = calloc(1, sizeof(*loaded_scene));
  if (!buffer || !loaded_scene) {
    free(buffer);
    free(loaded_scene);
    free(canonical);
    return NULL;
  }
  buffer->scene = loaded_scene;
  buffer->owns_scene = true;
  buffer->cache_state = OBS_SCENE_CACHE_NOT_APPLICABLE;
  buffer->asset_state = OBS_SCENE_ASSET_LOADING;
  scene_buffer_set_path(buffer, identity);
  scene_init(buffer->scene);
  (void)scene_buffer_camera_store(buffer);
  bool loaded = scene_buffer_load(buffer, path);
  if (!loaded) {
    scene_cleanup(buffer->scene);
    obs_identity_destroy(&buffer->scene->foreign_objects);
    free(buffer->scene);
    free(buffer);
    free(canonical);
    return NULL;
  }
  buffer->asset_state = OBS_SCENE_ASSET_READY;
  scene_buffer_append(buffer);
  free(canonical);
  return buffer;
}

ObsSceneBuffer *obs_scene_buffer_create(const char *name) {
  if (!name || !*name || !s_buffers_initialized ||
      strnlen(name, OBS_SCENE_BUFFER_NAME_MAX) >= OBS_SCENE_BUFFER_NAME_MAX)
    return NULL;
  for (ObsSceneBuffer *it = s_buffers; it; it = it->next)
    if (strcmp(it->name, name) == 0)
      return NULL;

  ObsSceneBuffer *buffer = calloc(1, sizeof(*buffer));
  Scene *new_scene = calloc(1, sizeof(*new_scene));
  if (!buffer || !new_scene) {
    free(buffer);
    free(new_scene);
    return NULL;
  }
  buffer->scene = new_scene;
  buffer->owns_scene = true;
  buffer->asset_state = OBS_SCENE_ASSET_READY;
  buffer->cache_state = OBS_SCENE_CACHE_NOT_APPLICABLE;
  buffer->selected_mesh_index = -1;
  buffer->selected_hierarchy_index = -1;
  buffer->selected_sdf_index = -1;
  buffer->selection_valid = true;
  scene_buffer_set_name(buffer, name);
  scene_init(new_scene);
  scene_buffer_append(buffer);
  return buffer;
}

ObsSceneBuffer *obs_scene_buffer_open_async(const char *path,
                                            bool *out_needs_load) {
  if (out_needs_load)
    *out_needs_load = false;
  if (!path || !*path || !s_buffers_initialized ||
      strnlen(path, OBS_SCENE_BUFFER_PATH_MAX) >= OBS_SCENE_BUFFER_PATH_MAX)
    return NULL;
  const char *extension = strrchr(path, '.');
  if (extension && strcasecmp(extension, ".scn") == 0)
    return obs_scene_buffer_open(path);
  if (!extension || (strcasecmp(extension, ".obj") != 0 &&
                     strcasecmp(extension, ".gltf") != 0 &&
                     strcasecmp(extension, ".glb") != 0))
    return NULL;

  char *canonical = realpath(path, NULL);
  const char *identity = canonical ? canonical : path;
  if (strnlen(identity, OBS_SCENE_BUFFER_PATH_MAX) >=
      OBS_SCENE_BUFFER_PATH_MAX) {
    free(canonical);
    return NULL;
  }
  for (ObsSceneBuffer *it = s_buffers; it; it = it->next) {
    if (!it->path[0] || strcmp(it->path, identity) != 0)
      continue;
    if (it->asset_state == OBS_SCENE_ASSET_FAILED) {
      it->asset_state = OBS_SCENE_ASSET_LOADING;
      if (out_needs_load)
        *out_needs_load = true;
    }
    free(canonical);
    return it;
  }

  ObsSceneBuffer *buffer = calloc(1, sizeof(*buffer));
  Scene *pending_scene = calloc(1, sizeof(*pending_scene));
  if (!buffer || !pending_scene) {
    free(buffer);
    free(pending_scene);
    free(canonical);
    return NULL;
  }
  buffer->scene = pending_scene;
  buffer->owns_scene = true;
  buffer->asset_state = OBS_SCENE_ASSET_LOADING;
  buffer->cache_state = strcasecmp(extension, ".obj") == 0
                            ? OBS_SCENE_CACHE_NOT_APPLICABLE
                            : OBS_SCENE_CACHE_MISS;
  scene_buffer_set_path(buffer, identity);
  scene_init(buffer->scene);
  scene_buffer_append(buffer);
  free(canonical);
  if (out_needs_load)
    *out_needs_load = true;
  return buffer;
}

bool obs_scene_buffer_activate(ObsSceneBuffer *buffer) {
  if (!buffer || !buffer->scene)
    return false;
  const bool changing_buffer = s_current != buffer;
  if (changing_buffer && s_current) {
    (void)scene_buffer_camera_store(s_current);
    obs_scene_buffer_store_selection(
        s_current, editor.inspector.selected_mesh_index,
        editor.hierarchy.selected_index, g_selected_sdf_index);
  }
  s_current = buffer;
  scene = buffer->scene;
  if (changing_buffer)
    (void)scene_buffer_camera_load(buffer);
  obs_scene_buffer_load_selection(buffer, &editor.inspector.selected_mesh_index,
                                  &editor.hierarchy.selected_index,
                                  &g_selected_sdf_index);
  return true;
}

bool obs_scene_buffer_capture_camera(ObsSceneBuffer *buffer) {
  return scene_buffer_camera_store(buffer);
}

bool obs_scene_buffer_restore_camera(const ObsSceneBuffer *buffer) {
  return scene_buffer_camera_load(buffer);
}

bool obs_scene_buffer_should_animate(ObsSceneBuffer *buffer, uint64_t tick) {
  if (!buffer)
    return false;
  if (buffer->animation_tick_valid && buffer->last_animation_tick == tick)
    return false;
  buffer->last_animation_tick = tick;
  buffer->animation_tick_valid = true;
  return true;
}

bool obs_scene_buffer_needs_alpha_sort(ObsSceneBuffer *buffer,
                                       vec3 camera_position) {
  if (!buffer || !buffer->scene || !camera_position)
    return false;
  const size_t mesh_count = buffer->scene->meshes.count;
  const bool stale = !buffer->alpha_sort_valid ||
                     mesh_count != buffer->last_alpha_sort_mesh_count ||
                     glm_vec3_distance2(camera_position,
                                        buffer->last_alpha_sort_camera) > 0.01f;
  if (stale) {
    glm_vec3_copy(camera_position, buffer->last_alpha_sort_camera);
    buffer->last_alpha_sort_mesh_count = mesh_count;
    buffer->alpha_sort_valid = true;
  }
  return stale;
}

void obs_scene_buffers_cleanup(void) {
  if (!s_buffers_initialized) {
    if (s_unregistered_scene_cleaned || !scene)
      return;
    scene_cleanup(scene);
    obs_identity_destroy(&scene->foreign_objects);
    s_unregistered_scene_cleaned = true;
    return;
  }

  Scene *initial_scene = s_buffers ? s_buffers->scene : scene;
  ObsSceneBuffer *buffer = s_buffers;
  while (buffer) {
    ObsSceneBuffer *next = buffer->next;
    if (buffer->scene) {
      scene_cleanup(buffer->scene);
      obs_identity_destroy(&buffer->scene->foreign_objects);
    }
    if (buffer->owns_scene)
      free(buffer->scene);
    obs_monad_scene_variables_forget_buffer(buffer);
    free(buffer);
    buffer = next;
  }
  s_buffers = NULL;
  s_buffers_tail = NULL;
  s_current = NULL;
  s_context_current = NULL;
  s_buffer_count = 0;
  s_buffers_initialized = false;
  s_unregistered_scene_cleaned = true;
  scene = initial_scene;
}

size_t obs_scene_buffer_count(void) { return s_buffer_count; }

ObsSceneBuffer *obs_scene_buffer_first(void) { return s_buffers; }

ObsSceneBuffer *obs_scene_buffer_next(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->next : NULL;
}

bool obs_scene_buffer_token_generation(const void *token,
                                       uint64_t *generation) {
  if (!token || !generation)
    return false;
  for (ObsSceneBuffer *buffer = s_buffers; buffer; buffer = buffer->next) {
    if (buffer != token)
      continue;
    *generation = buffer->foreign_generation;
    return true;
  }
  return false;
}

bool obs_scene_buffer_is_live(const void *token, uint64_t generation) {
  uint64_t live_generation = 0;
  return obs_scene_buffer_token_generation(token, &live_generation) &&
         live_generation == generation;
}

ObsSceneBuffer *obs_scene_buffer_at(size_t index) {
  ObsSceneBuffer *buffer = s_buffers;
  while (buffer && index) {
    buffer = buffer->next;
    --index;
  }
  return buffer;
}

ObsSceneBuffer *obs_scene_buffer_current(void) {
  return s_context_current ? s_context_current : s_current;
}

ObsSceneBuffer *obs_scene_buffer_find_name(const char *name) {
  if (!name)
    return NULL;
  for (ObsSceneBuffer *buffer = s_buffers; buffer; buffer = buffer->next)
    if (strcmp(buffer->name, name) == 0)
      return buffer;
  return NULL;
}

bool obs_scene_buffer_scope_enter(ObsSceneBuffer *buffer,
                                  ObsSceneBufferScope *scope) {
  if (!buffer || !scope || !buffer->scene ||
      !obs_scene_buffer_token_generation(buffer, &(uint64_t){0}))
    return false;
  *scope = (ObsSceneBufferScope){
      .previous_buffer = s_context_current,
      .previous_scene = scene,
      .active = true,
  };
  s_context_current = buffer;
  scene = buffer->scene;
  return true;
}

void obs_scene_buffer_scope_leave(ObsSceneBufferScope *scope) {
  if (!scope || !scope->active)
    return;
  s_context_current = scope->previous_buffer;
  Scene *restored_scene =
      s_context_current
          ? s_context_current->scene
          : (s_current ? s_current->scene : scope->previous_scene);
  scene = restored_scene;
  *scope = (ObsSceneBufferScope){0};
}

Scene *obs_scene_buffer_scene(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->scene : NULL;
}

const char *obs_scene_buffer_name(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->name : "";
}

const char *obs_scene_buffer_path(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->path : "";
}

int obs_scene_buffer_selected_mesh_index(const ObsSceneBuffer *buffer) {
  if (!buffer)
    return -1;
  if (buffer == s_current)
    return editor.inspector.selected_mesh_index;
  return buffer->selection_valid ? buffer->selected_mesh_index : -1;
}

ObsSceneCacheState obs_scene_buffer_cache_state(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->cache_state : OBS_SCENE_CACHE_NOT_APPLICABLE;
}

ObsSceneAssetState obs_scene_buffer_asset_state(const ObsSceneBuffer *buffer) {
  return buffer ? buffer->asset_state : OBS_SCENE_ASSET_FAILED;
}

void obs_scene_buffer_set_asset_state(ObsSceneBuffer *buffer,
                                      ObsSceneAssetState state) {
  if (!buffer || state < OBS_SCENE_ASSET_READY ||
      state > OBS_SCENE_ASSET_FAILED)
    return;
  buffer->asset_state = state;
}

ObsSceneBuffer *obs_scene_buffer_for_scene(const Scene *target) {
  if (!target)
    return NULL;
  for (ObsSceneBuffer *it = s_buffers; it; it = it->next)
    if (it->scene == target)
      return it;
  return NULL;
}

size_t obs_scene_buffer_mesh_count(const ObsSceneBuffer *buffer) {
  return buffer && buffer->scene ? buffer->scene->meshes.count : 0;
}

bool obs_scene_buffer_cycle_mesh_index(const ObsSceneBuffer *buffer,
                                       int current_index, int *next_index) {
  if (!buffer || !buffer->scene || !next_index)
    return false;
  const Meshes *meshes = &buffer->scene->meshes;
  if (!meshes->count || meshes->count > INT_MAX ||
      meshes->count > meshes->capacity || !meshes->items)
    return false;
  *next_index = current_index < 0 || (size_t)current_index + 1 >= meshes->count
                    ? 0
                    : current_index + 1;
  return true;
}

size_t obs_scene_buffer_instance_count(const ObsSceneBuffer *buffer) {
  return buffer && buffer->scene ? buffer->scene->gltf_instance_count : 0;
}

size_t obs_scene_buffer_triangle_count(const ObsSceneBuffer *buffer) {
  if (!buffer || !buffer->scene)
    return 0;
  size_t triangles = 0;
  const Meshes *meshes = &buffer->scene->meshes;
  for (size_t i = 0; i < meshes->count; ++i) {
    const Mesh *mesh = &meshes->items[i];
    const size_t count =
        mesh->indexCount ? mesh->indexCount : mesh->vertexCount;
    const size_t mesh_triangles = count / 3;
    if (mesh_triangles > SIZE_MAX - triangles)
      return SIZE_MAX;
    triangles += mesh_triangles;
  }
  return triangles;
}

bool obs_scene_buffer_selected_mesh_bounds_mode(const ObsSceneBuffer *buffer) {
  return obs_monad_scene_variable_bool(buffer, "show-selected-mesh-bounds",
                                       false);
}

void obs_scene_buffer_set_selected_mesh_bounds_mode(ObsSceneBuffer *buffer,
                                                    bool enabled) {
  (void)obs_monad_scene_variable_set_bool(buffer, "show-selected-mesh-bounds",
                                          enabled);
}

void obs_scene_buffer_store_selection(ObsSceneBuffer *buffer, int mesh_index,
                                      int hierarchy_index, int sdf_index) {
  if (!buffer)
    return;
  buffer->selected_mesh_index = mesh_index;
  buffer->selected_hierarchy_index = hierarchy_index;
  buffer->selected_sdf_index = sdf_index;
  buffer->selection_valid = true;
}

void obs_scene_buffer_load_selection(const ObsSceneBuffer *buffer,
                                     int *mesh_index, int *hierarchy_index,
                                     int *sdf_index) {
  if (mesh_index)
    *mesh_index =
        buffer && buffer->selection_valid ? buffer->selected_mesh_index : -1;
  if (hierarchy_index)
    *hierarchy_index = buffer && buffer->selection_valid
                           ? buffer->selected_hierarchy_index
                           : -1;
  if (sdf_index)
    *sdf_index =
        buffer && buffer->selection_valid ? buffer->selected_sdf_index : -1;
}
