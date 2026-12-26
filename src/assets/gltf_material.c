/// glTF material field semantics shared by synchronous and asynchronous import.
#include "gltf_material.h"
#include "cgltf.h"
#include <math.h>
#include <stdlib.h>

float obs_gltf_occlusion_strength(const cgltf_material *material) {
  return material && material->occlusion_texture.texture
             ? material->occlusion_texture.scale
             : 1.0f;
}

static int set_of(const cgltf_texture_view *map) {
  return map->has_transform && map->transform.has_texcoord
             ? map->transform.texcoord
             : map->texcoord;
}

ObsGltfUv obs_gltf_main_uv(const cgltf_material *m) {
  ObsGltfUv uv = {.scale = {1.0f, 1.0f}};
  if (!m)
    return uv;
  const cgltf_texture_view *maps[] = {
      &m->pbr_metallic_roughness.base_color_texture, &m->normal_texture,
      &m->pbr_metallic_roughness.metallic_roughness_texture,
      &m->emissive_texture, &m->occlusion_texture};
  for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
    if (!maps[i]->texture)
      continue;
    uv.set = set_of(maps[i]);
    if (maps[i]->has_transform) {
      const cgltf_texture_transform *t = &maps[i]->transform;
      for (int a = 0; a < 2; ++a) {
        uv.offset[a] = t->offset[a];
        uv.scale[a] = t->scale[a];
      }
      uv.turn = t->rotation;
    }
    break;
  }
  return uv;
}

void obs_gltf_transform_uv(const ObsGltfUv *uv, float t[2]) {
  const float s = sinf(uv->turn), c = cosf(uv->turn);
  const float x = t[0] * uv->scale[0], y = t[1] * uv->scale[1];
  t[0] = uv->offset[0] + c * x + s * y;
  t[1] = uv->offset[1] - s * x + c * y;
}

bool obs_gltf_map_fits(const ObsGltfUv *uv, const cgltf_texture_view *map) {
  if (set_of(map) != uv->set)
    return false;
  /* A tiling detail map may be off by its tiling; one that is unwrapped over
   * the whole surface may not. */
  const float mine =
      map->has_transform
          ? fabsf(map->transform.scale[0] * map->transform.scale[1])
          : 1.0f;
  const float main = fabsf(uv->scale[0] * uv->scale[1]);
  return mine > 1.01f || fabsf(mine - main) < 0.01f;
}

/// Tangents
static float dot3(const float a[3], const float b[3]) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

typedef struct {
  float across[3];
  float along[3];
} TangentAccum;

/* Summed over the triangles around a vertex, then squared up with its normal.
 */
void obs_gltf_make_tangents(const float *position, const float *normal,
                            const float *texcoord, float *tangent,
                            size_t stride, uint32_t count,
                            const uint32_t *indices, size_t index_count) {
#define AT(base, i)                                                            \
  ((const float *)(const void *)((const char *)(base) + (size_t)(i) * stride))
  TangentAccum *accum = calloc(count, sizeof(*accum));
  const size_t corners = indices ? index_count : count;
  for (size_t i = 0; accum && i + 2 < corners; i += 3) {
    uint32_t at[3];
    for (int k = 0; k < 3; ++k)
      at[k] = indices ? indices[i + k] : (uint32_t)i + k;
    const float *p0 = AT(position, at[0]), *p1 = AT(position, at[1]),
                *p2 = AT(position, at[2]);
    const float *t0 = AT(texcoord, at[0]), *t1 = AT(texcoord, at[1]),
                *t2 = AT(texcoord, at[2]);
    const float u1 = t1[0] - t0[0], v1 = t1[1] - t0[1];
    const float u2 = t2[0] - t0[0], v2 = t2[1] - t0[1];
    const float area = u1 * v2 - u2 * v1;
    if (fabsf(area) < 1.0e-14f)
      continue;
    const float sign = area > 0.0f ? 1.0f : -1.0f;
    float across_delta[3], along_delta[3];
    for (int x = 0; x < 3; ++x) {
      const float e1 = p1[x] - p0[x], e2 = p2[x] - p0[x];
      across_delta[x] = sign * (e1 * v2 - e2 * v1);
      along_delta[x] = sign * (e2 * u1 - e1 * u2);
    }
    for (int k = 0; k < 3; ++k) {
      TangentAccum *a = &accum[at[k]];
      for (int x = 0; x < 3; ++x) {
        a->across[x] += across_delta[x];
        a->along[x] += along_delta[x];
      }
    }
  }
  for (uint32_t i = 0; accum && i < count; ++i) {
    const float *n = AT(normal, i);
    float *t = (float *)(void *)((char *)tangent + (size_t)i * stride);
    const float lean = dot3(n, accum[i].across);
    float flat[3];
    for (int x = 0; x < 3; ++x)
      flat[x] = accum[i].across[x] - n[x] * lean;
    if (dot3(flat, flat) <
        1.0e-24f) { /* any direction in the surface will do */
      const int least = fabsf(n[0]) < fabsf(n[1])
                            ? (fabsf(n[0]) < fabsf(n[2]) ? 0 : 2)
                            : (fabsf(n[1]) < fabsf(n[2]) ? 1 : 2);
      for (int x = 0; x < 3; ++x)
        flat[x] = (x == least) - n[x] * n[least];
    }
    const float length = sqrtf(dot3(flat, flat));
    for (int x = 0; x < 3; ++x)
      t[x] = length > 0.0f ? flat[x] / length : (float)(x == 0);
    const float side[3] = {n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2],
                           n[0] * t[1] - n[1] * t[0]};
    t[3] = dot3(side, accum[i].along) < 0.0f ? -1.0f : 1.0f;
  }
  free(accum);
#undef AT
}
