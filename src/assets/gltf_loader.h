/// gltf_loader — assets subsystem
#pragma once
#include <stdbool.h>
#include "renderer.h"
#include "scene.h"

/// Public interface

void get_directory(const char* filepath, char* dir, size_t dir_size);
bool load_gltf_textures(cgltf_data* data, const char* base_path);
bool load_gltf(const char* filepath, Scene* scene);
bool obs_gltf_last_load_used_cache(void);
bool load_gltf_animations(cgltf_data* data, GLTFInstance* instance);

void animate_scene(Scene* scene, float time);
/* When set, every instance loops over its own clip length instead of clamping
 * to its last frame once the shared playhead passes it. */
extern bool sceneAnimationLooping;

/* KHR_materials_variants. Opening loads every variant's textures; returns NULL
 * when the file has none. The table borrows nothing from the scene. */
typedef struct ObsGltfVariants ObsGltfVariants;
ObsGltfVariants *obs_gltf_variants_open(const char *path, const Scene *scene,
                                        const GLTFInstance *instance);
void obs_gltf_variants_close(ObsGltfVariants *variants);
uint32_t obs_gltf_variants_count(const ObsGltfVariants *variants);
const char *obs_gltf_variant_name(const ObsGltfVariants *variants, uint32_t index);
bool obs_gltf_variants_apply(const ObsGltfVariants *variants, Scene *scene,
                             const GLTFInstance *instance, uint32_t index);
