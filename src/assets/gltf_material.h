/// glTF material field semantics shared by synchronous and asynchronous import.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct cgltf_material cgltf_material;
typedef struct cgltf_texture_view cgltf_texture_view;

float obs_gltf_occlusion_strength(const cgltf_material *material);

/* Vertices carry one set of texture coordinates. This picks the set and the
 * KHR_texture_transform that most of the material's maps share: the colour
 * map's, else the first one present. */
typedef struct {
    int set;
    float offset[2], turn, scale[2];
} ObsGltfUv;
ObsGltfUv obs_gltf_main_uv(const cgltf_material *material);
void obs_gltf_transform_uv(const ObsGltfUv *uv, float texcoord[2]);
/* False when a map needs coordinates the vertices do not have, such as an
 * occlusion map on its own set: better none than a scrambled one. */
bool obs_gltf_map_fits(const ObsGltfUv *uv, const cgltf_texture_view *map);

/* Directions in which the texture runs, for normal-mapped files that leave them
 * out. The first four point into the first vertex; `stride` is in bytes. NULL
 * indices mean consecutive triangles. */
void obs_gltf_make_tangents(const float *position, const float *normal,
                            const float *texcoord, float *tangent, size_t stride,
                            uint32_t count, const uint32_t *indices,
                            size_t index_count);
