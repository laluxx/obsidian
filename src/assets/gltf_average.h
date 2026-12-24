/// gltf_average — what a model is made of on the whole
#pragma once
#include <stdbool.h>

/// Public interface

typedef struct {
  float color[3]; /* linear */
  float metallic, roughness, transmission, ior;
} ObsGltfAverage;

/* Decodes the colour and metal-roughness maps of a .gltf or .glb and averages
 * its materials by triangle count. Slow; meant for a worker thread. */
bool obs_gltf_average(const char *path, ObsGltfAverage *average);
