/// model_view_camera — fit an isolated asset scene into a viewer camera
#include "model_view_camera.h"
#include <math.h>

bool obs_model_view_camera_frame(const Meshes *meshes, float vertical_fov,
                                 float aspect_ratio,
                                 ObsModelViewCameraFrame *out) {
  if (!meshes || !out || !meshes->items || !meshes->count)
    return false;
  vec3 world_min = {INFINITY, INFINITY, INFINITY};
  vec3 world_max = {-INFINITY, -INFINITY, -INFINITY};
  bool found = false;
  for (size_t i = 0; i < meshes->count; ++i) {
    const Mesh *mesh = &meshes->items[i];
    for (unsigned corner = 0; corner < 8; ++corner) {
      const vec4 local = {
          (corner & 1) ? mesh->aabbMax[0] : mesh->aabbMin[0],
          (corner & 2) ? mesh->aabbMax[1] : mesh->aabbMin[1],
          (corner & 4) ? mesh->aabbMax[2] : mesh->aabbMin[2],
          1.0f,
      };
      vec3 world;
      for (unsigned row = 0; row < 3; ++row)
        world[row] = mesh->model[0][row] * local[0] +
                     mesh->model[1][row] * local[1] +
                     mesh->model[2][row] * local[2] + mesh->model[3][row];
      if (!isfinite(world[0]) || !isfinite(world[1]) || !isfinite(world[2]))
        continue;
      for (unsigned axis = 0; axis < 3; ++axis) {
        world_min[axis] = fminf(world_min[axis], world[axis]);
        world_max[axis] = fmaxf(world_max[axis], world[axis]);
      }
      found = true;
    }
  }
  if (!found)
    return false;

  for (unsigned axis = 0; axis < 3; ++axis)
    out->center[axis] = (world_min[axis] + world_max[axis]) * 0.5f;
  const float dx = world_max[0] - world_min[0];
  const float dy = world_max[1] - world_min[1];
  const float dz = world_max[2] - world_min[2];
  const float radius = fmaxf(0.01f, sqrtf(dx * dx + dy * dy + dz * dz) * 0.5f);
  const float half_vertical = glm_rad(fmaxf(1.0f, vertical_fov)) * 0.5f;
  const float aspect = fmaxf(0.01f, aspect_ratio);
  const float half_horizontal = atanf(tanf(half_vertical) * aspect);
  const float limiting_half_fov = fminf(half_vertical, half_horizontal);
  out->distance = fmaxf(2.0f, radius / sinf(limiting_half_fov) * 1.1f);
  out->far_plane = fmaxf(100.0f, out->distance * 4.0f);
  return isfinite(out->distance) && isfinite(out->far_plane);
}
