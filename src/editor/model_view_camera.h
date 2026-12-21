/// model_view_camera — fit an isolated asset scene into a viewer camera
#ifndef OBSIDIAN_MODEL_VIEW_CAMERA_H
#define OBSIDIAN_MODEL_VIEW_CAMERA_H

#include "renderer.h"
#include <stdbool.h>

typedef struct ObsModelViewCameraFrame {
  vec3 center;
  float distance;
  float far_plane;
} ObsModelViewCameraFrame;

/* Computes a finite world-space frame for every mesh AABB. Invalid corners are
 * ignored; false means there is no renderable finite bound to show. */
bool obs_model_view_camera_frame(const Meshes *meshes, float vertical_fov,
                                 float aspect_ratio,
                                 ObsModelViewCameraFrame *out);

#endif
