#include "shadow_cache.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ObsShadowMotion motion;

static ObsShadowPlan plan(Scene *scene, LightingData *lighting) {
  ObsShadowPlan result;
  assert(obs_shadow_cache_plan(scene, lighting, &motion, true, 1, &result));
  return result;
}

static uint64_t key(Scene *scene, LightingData *lighting) {
  return plan(scene, lighting).key[0];
}

/* Movers leave the cached layer at once and rejoin it after resting. */
static void test_motion(Scene *scene, LightingData *lighting) {
  Mesh meshes[2] = {scene->meshes.items[0], scene->meshes.items[0]};
  scene->meshes.items = meshes;
  scene->meshes.count = 2;
  for (int c = 0; c < SHADOW_CASCADE_COUNT; ++c)
    glm_mat4_identity(lighting->cascadeSpace[c]);
  /* Cascade 1 looks elsewhere, so nothing here may touch it. */
  lighting->cascadeSpace[1][3][0] = 50.0f;
  assert(obs_shadow_motion_update(&motion, scene));
  const ObsShadowPlan rest = plan(scene, lighting);
  assert(rest.moving == 0 && motion.moving == 0);

  uint64_t while_moving = 0;
  for (int frame = 0; frame < 5; ++frame) {
    meshes[1].model[3][1] += 0.01f;
    assert(obs_shadow_motion_update(&motion, scene));
    const ObsShadowPlan now = plan(scene, lighting);
    assert(now.moving == ((1u << SHADOW_CASCADE_COUNT) - 1u - 2u));
    assert(now.key[0] != rest.key[0] && now.key[1] == rest.key[1]);
    /* The cached layer is redrawn once, not once per frame of motion. */
    assert(!frame || now.key[0] == while_moving);
    while_moving = now.key[0];
  }
  for (uint32_t frame = 0; frame < OBS_SHADOW_REST_FRAMES; ++frame) {
    assert(motion.moving == 1);
    assert(obs_shadow_motion_update(&motion, scene));
  }
  assert(motion.moving == 0 && plan(scene, lighting).moving == 0);

  /* Deforming meshes are always dynamic and never hashed. */
  meshes[1].jointOffset = 0;
  assert(obs_shadow_motion_update(&motion, scene));
  assert(motion.moving == 1);
  assert(plan(scene, lighting).moving == (1u << SHADOW_CASCADE_COUNT) - 1u);
  assert(plan(scene, lighting).key[0] == while_moving);
  obs_shadow_motion_free(&motion);
  assert(!motion.items && !motion.count);
}

int main(void) {
  Scene scene = {0};
  Mesh mesh = {0};
  LightingData lighting = {0};
  assert(!obs_lighting_has_directional_sun(&lighting));
  assert(!obs_lighting_needs_shadow_map(&lighting, true));
  lighting.sun.color[3] = 3.0f;
  assert(obs_lighting_has_directional_sun(&lighting));
  assert(obs_lighting_needs_shadow_map(&lighting, true));
  assert(!obs_lighting_needs_shadow_map(&lighting, false));
  lighting.sun.color[3] = 0.0f;

  scene.meshes.items = &mesh;
  scene.meshes.count = 1;
  mesh.visible = true;
  mesh.meshletCount = 1;
  mesh.megaBaseVertex = 0;
  mesh.megaBaseMeshlet = 0;
  mesh.jointOffset = -1;
  mesh.alpha_mode = 0;
  mesh.textureIndex = -1;
  mesh.materialIndex = -1;
  mesh.alpha_cutoff = 0.5f;
  glm_mat4_identity(mesh.model);
  glm_vec3_zero(mesh.aabbMin);
  glm_vec3_one(mesh.aabbMax);

  const uint64_t baseline = key(&scene, &lighting);
  mesh.model[3][0] = 1.0f;
  assert(key(&scene, &lighting) != baseline);
  mesh.model[3][0] = 0.0f;
  lighting.cascadeSpace[0][3][1] = 2.0f;
  assert(key(&scene, &lighting) != baseline);
  lighting.cascadeSpace[0][3][1] = 0.0f;

  /* Moving one cascade must leave the other cached tiles valid. */
  const ObsShadowPlan before = plan(&scene, &lighting);
  lighting.cascadeSpace[1][3][0] = 0.5f;
  ObsShadowPlan after = plan(&scene, &lighting);
  assert(after.key[1] != before.key[1]);
  assert(after.key[0] == before.key[0] && after.key[2] == before.key[2] && after.key[3] == before.key[3]);
  lighting.cascadeSpace[1][3][0] = 0.0f;
  mesh.transmissionFactor = 0.5f;
  after = plan(&scene, &lighting);
  for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i)
    assert(after.key[i] != before.key[i]);
  mesh.transmissionFactor = 0.0f;

  mesh.alpha_mode = 1;
  const uint64_t alpha_mask = key(&scene, &lighting);
  mesh.alpha_cutoff = 0.25f;
  assert(key(&scene, &lighting) != alpha_mask);
  mesh.alpha_cutoff = 0.5f;
  mesh.textureIndex = 7;
  assert(key(&scene, &lighting) != alpha_mask);
  mesh.textureIndex = -1;
  Texture2D texture = {0};
  mesh.texture = &texture;
  const uint64_t old_texture = key(&scene, &lighting);
  texture.image = (VkImage)(uintptr_t)1;
  assert(key(&scene, &lighting) != old_texture);
  mesh.texture = NULL;

  const uint64_t old_bounds = key(&scene, &lighting);
  mesh.aabbMax[0] = 2.0f;
  assert(key(&scene, &lighting) != old_bounds);
  mesh.aabbMax[0] = 1.0f;
  const uint64_t old_revision = key(&scene, &lighting);
  ++scene.mesh_revision;
  assert(key(&scene, &lighting) != old_revision);

  mesh.jointOffset = 0;
  assert(plan(&scene, &lighting).moving);
  mesh.jointOffset = -1;
  mesh.morphCount = 1;
  assert(plan(&scene, &lighting).moving);
  mesh.morphCount = 0;
  assert(!plan(&scene, &lighting).moving);
  ObsShadowPlan ignored;
  assert(!obs_shadow_cache_plan(&scene, &lighting, &motion, false, 1, &ignored));
  assert(!obs_shadow_cache_plan(&scene, &lighting, &motion, true, 0, &ignored));
  assert(!obs_shadow_cache_plan(NULL, &lighting, &motion, true, 1, &ignored));
  test_motion(&scene, &lighting);

  puts("shadow cache key: transform, cascades, alpha material, and moving layer PASS");
  return 0;
}
