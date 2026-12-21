/// model_view_camera — consumer-visible whole-model framing regression
#include "model_view_camera.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static bool near(float a, float b) { return fabsf(a - b) < 0.0001f; }

static void identity(mat4 matrix) {
  memset(matrix, 0, sizeof(mat4));
  matrix[0][0] = 1.0f;
  matrix[1][1] = 1.0f;
  matrix[2][2] = 1.0f;
  matrix[3][3] = 1.0f;
}

int main(void) {
  ObsModelViewCameraFrame frame;
  assert(!obs_model_view_camera_frame(NULL, 45.0f, 1.0f, &frame));

  Mesh items[2] = {0};
  identity(items[0].model);
  items[0].aabbMin[0] = items[0].aabbMin[1] = items[0].aabbMin[2] = -1.0f;
  items[0].aabbMax[0] = items[0].aabbMax[1] = items[0].aabbMax[2] = 1.0f;
  items[0].model[3][0] = 10.0f;
  items[0].model[3][1] = 2.0f;
  items[0].model[3][2] = -3.0f;

  identity(items[1].model);
  items[1].aabbMin[0] = items[1].aabbMin[1] = items[1].aabbMin[2] = -1.0f;
  items[1].aabbMax[0] = items[1].aabbMax[1] = items[1].aabbMax[2] = 1.0f;
  items[1].model[0][0] = 2.0f;
  items[1].model[1][1] = 3.0f;
  items[1].model[2][2] = 4.0f;
  items[1].model[3][0] = -4.0f;
  items[1].model[3][1] = -2.0f;
  items[1].model[3][2] = 5.0f;

  Meshes meshes = {.items = items, .count = 2, .capacity = 2};
  assert(obs_model_view_camera_frame(&meshes, 45.0f, 16.0f / 9.0f, &frame));
  /* Union is x=[-6,11], y=[-5,3], z=[-4,9]. */
  assert(near(frame.center[0], 2.5f));
  assert(near(frame.center[1], -1.0f));
  assert(near(frame.center[2], 2.5f));
  assert(frame.distance > 2.0f && frame.far_plane >= 100.0f);

  const float landscape_distance = frame.distance;
  assert(obs_model_view_camera_frame(&meshes, 45.0f, 0.5f, &frame));
  assert(frame.distance > landscape_distance);

  identity(items[0].model);
  items[0].model[3][0] = NAN;
  meshes.count = 1;
  assert(!obs_model_view_camera_frame(&meshes, 45.0f, 1.0f, &frame));
  puts("model viewer camera: transformed whole-scene bounds and portrait fit "
       "PASS");
  return 0;
}
