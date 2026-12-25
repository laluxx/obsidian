/// transform_parts — a matrix as the position, turn and scale people edit
#include "transform_parts.h"
#include <math.h>

void obs_transform_split(mat4 m, vec3 position, vec3 degrees, vec3 scale) {
  vec3 axis[3];
  glm_vec3_copy(m[3], position);
  for (int i = 0; i < 3; ++i) {
    glm_vec3_copy(m[i], axis[i]);
    scale[i] = glm_vec3_norm(axis[i]);
  }
  vec3 cross;
  glm_vec3_cross(axis[0], axis[1], cross);
  if (glm_vec3_dot(cross, axis[2]) < 0.0f)
    scale[0] = -scale[0];
  for (int i = 0; i < 3; ++i)
    if (fabsf(scale[i]) > 1e-12f)
      glm_vec3_scale(axis[i], 1.0f / scale[i], axis[i]);
  const float y = asinf(glm_clamp(-axis[0][2], -1.0f, 1.0f));
  float x, z;
  if (fabsf(axis[0][2]) < 0.99999f) {
    x = atan2f(axis[1][2], axis[2][2]);
    z = atan2f(axis[0][1], axis[0][0]);
  } else { /* looking straight along an axis, x and z turn the same way */
    x = atan2f(-axis[2][1], axis[1][1]);
    z = 0.0f;
  }
  degrees[0] = glm_deg(x);
  degrees[1] = glm_deg(y);
  degrees[2] = glm_deg(z);
}

void obs_transform_join(const vec3 position, const vec3 degrees,
                        const vec3 scale, mat4 out) {
  glm_mat4_identity(out);
  glm_translate(out, (vec3){position[0], position[1], position[2]});
  glm_rotate_z(out, glm_rad(degrees[2]), out);
  glm_rotate_y(out, glm_rad(degrees[1]), out);
  glm_rotate_x(out, glm_rad(degrees[0]), out);
  glm_scale(out, (vec3){scale[0], scale[1], scale[2]});
}
