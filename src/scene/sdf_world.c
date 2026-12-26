/// sdf_world — shapes of the scene as edits of a field, so that the editor's tools shape a world
#include "sdf_world.h"
#include "scene.h"
#include <math.h>
#include <string.h>

ObsEdit obs_sdf_world_edit(const SdfPrimitive *s) {
  ObsEdit e = {0};
  /* The world turned into the shape's frame; a scale in it is one number here. */
  const float det = glm_mat4_det((vec4 *)s->inverseTransform);
  const float shrink = det > 1.0e-12f ? cbrtf(det) : 1.0f;
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c)
      e.row[r][c] = s->inverseTransform[c][r] / shrink;
  e.scale = 1.0f / shrink;
  memcpy(e.size, s->size, sizeof(e.size));
  memcpy(e.color, s->color, sizeof(e.color));
  for (int a = 0; a < 3; ++a)
    e.glow[a] = s->type == SDF_TYPE_THINGS ? s->emissive[a] : s->emissive[a] * s->emissiveStrength;
  e.rough = s->roughness;
  e.metal = s->metallic;
  e.soft = s->smoothness;
  e.kind = (uint32_t)s->type < OBS_EDIT_KINDS ? (uint32_t)s->type : OBS_EDIT_BALL;
  const int octaves = s->octaves < 0 ? 0 : s->octaves > 12 ? 12 : s->octaves;
  e.op = ((uint32_t)s->operation & 3u) | (uint32_t)octaves << 8;
  return e;
}

uint32_t obs_sdf_world_sync(ObsField *f) {
  bool visible[MAX_SDF_PRIMITIVES];
  if (!f || !scene || scene->sdf_count > MAX_SDF_PRIMITIVES || !scene_tree_collect_sdf_visibility(&scene->tree, scene->sdf_count, visible))
    return 0;
  uint32_t changed = 0;
  for (uint32_t i = 0; i < OBS_SDF_WORLD_SLOTS; ++i) {
    const ObsEdit *had = obs_field_get(f, i);
    if (i >= scene->sdf_count && !had)
      continue;
    if (i >= scene->sdf_count || !scene->sdfs[i].world || !visible[i]) {
      if (had) {
        obs_field_set(f, i, NULL);
        ++changed;
      }
      continue;
    }
    const ObsEdit want = obs_sdf_world_edit(&scene->sdfs[i]);
    if (!had || memcmp(had, &want, sizeof(want))) {
      obs_field_set(f, i, &want);
      ++changed;
    }
  }
  return changed;
}

int32_t obs_sdf_world_add(const char *name, int type, int operation, const float at[3], const float turn[4],
                          const float size[4], const float color[3], float soft, float roughness) {
  const int32_t i = obs_sdf_add_checked(scene, name, type, (vec3){at[0], at[1], at[2]}, (vec4){size[0], size[1], size[2], size[3]},
                                        (vec4){color[0], color[1], color[2], 1.0f});
  if (i < 0)
    return i;
  SdfPrimitive *s = &scene->sdfs[i];
  if (turn) {
    mat4 m, r;
    glm_translate_make(m, (vec3){at[0], at[1], at[2]});
    glm_quat_mat4((versor){turn[0], turn[1], turn[2], turn[3]}, r);
    glm_mat4_mul(m, r, m);
    glm_mat4_inv(m, s->inverseTransform);
  }
  s->operation = operation;
  s->smoothness = soft;
  s->roughness = roughness;
  s->world = 1;
  s->emissiveStrength = 1.0f;
  return i;
}
