#include "renderer.h"

#include <stdlib.h>

uint32_t opaqueMeshCount = 0;
uint32_t transparentMeshCount = 0;

static void *mesh_sort_scratch = NULL;
static size_t mesh_sort_scratch_size = 0;

static bool mesh_sort_scratch_reserve(size_t required_bytes) {
  if (required_bytes <= mesh_sort_scratch_size)
    return true;
  void *scratch = realloc(mesh_sort_scratch, required_bytes);
  if (!scratch)
    return false;
  mesh_sort_scratch = scratch;
  mesh_sort_scratch_size = required_bytes;
  return true;
}

static void mesh_heap_sift_down(uint32_t *indices, float *distances,
                                size_t count, size_t root) {
  const size_t start = root;
  const uint32_t root_index = indices[root];
  const float root_distance = distances[root];
  // Move each child up into the hole; write the saved pair once at the end.
  while (root < count / 2) {
    size_t child = root * 2 + 1;
    if (child + 1 < count && distances[child + 1] < distances[child])
      ++child;
    if (root_distance <= distances[child])
      break;
    indices[root] = indices[child];
    distances[root] = distances[child];
    root = child;
  }
  if (root != start) {
    indices[root] = root_index;
    distances[root] = root_distance;
  }
}

static void mesh_shell_sort(uint32_t *indices, size_t count,
                            const float *distances) {
  static const size_t gaps[] = {701, 301, 132, 57, 23, 10, 4, 1};
  for (size_t g = 0; g < sizeof(gaps) / sizeof(gaps[0]); ++g) {
    const size_t gap = gaps[g];
    for (size_t i = gap; i < count; ++i) {
      const uint32_t temp_index = indices[i];
      const float temp_distance = distances[temp_index];
      size_t j = i;
      while (j >= gap && distances[indices[j - gap]] < temp_distance) {
        indices[j] = indices[j - gap];
        j -= gap;
      }
      indices[j] = temp_index;
    }
  }
}

static void mesh_heap_sort_far_to_near(uint32_t *indices, float *distances,
                                       size_t count) {
  // A min-heap emits the nearest item at the back, leaving descending order.
  for (size_t start = count / 2; start > 0;)
    mesh_heap_sift_down(indices, distances, count, --start);

  for (size_t end = count; end > 1;) {
    --end;
    uint32_t tmp_index = indices[0];
    indices[0] = indices[end];
    indices[end] = tmp_index;
    float tmp_distance = distances[0];
    distances[0] = distances[end];
    distances[end] = tmp_distance;
    mesh_heap_sift_down(indices, distances, end, 0);
  }
}

// The measured 1,536-item blend case is faster on the heap path.
enum { MESH_HEAPSORT_THRESHOLD = 1536 };

void sort_meshes_by_alpha(Meshes *meshes, vec3 cameraPos) {
  if (!meshes->draw_indices || meshes->count == 0)
    return;

  size_t write_idx = 0;
  for (size_t i = 0; i < meshes->count; i++) {
    uint32_t mesh_idx = meshes->draw_indices[i];
    if (meshes->items[mesh_idx].alpha_mode != 2) {
      if (i != write_idx) {
        uint32_t tmp = meshes->draw_indices[write_idx];
        meshes->draw_indices[write_idx] = meshes->draw_indices[i];
        meshes->draw_indices[i] = tmp;
      }
      write_idx++;
    }
  }
  opaqueMeshCount = (uint32_t)write_idx;
  transparentMeshCount = (uint32_t)(meshes->count - write_idx);

  size_t blend_count = meshes->count - write_idx;
  if (blend_count <= 1)
    return;

  uint32_t *blend = &meshes->draw_indices[write_idx];
  if (blend_count < MESH_HEAPSORT_THRESHOLD) {
    if (!mesh_sort_scratch_reserve(meshes->capacity * sizeof(float)))
      return;
    float *distances = mesh_sort_scratch;
    for (size_t i = 0; i < blend_count; i++) {
      uint32_t mesh_idx = blend[i];
      Mesh *m = &meshes->items[mesh_idx];
      distances[mesh_idx] = glm_vec3_distance2(
          cameraPos, (vec3){m->model[3][0], m->model[3][1], m->model[3][2]});
    }
    mesh_shell_sort(blend, blend_count, distances);
  } else {
    if (!mesh_sort_scratch_reserve(blend_count * sizeof(float)))
      return;
    float *distances = mesh_sort_scratch;

    // Keep cached distances in blend-position order during heap sorting.
    // Sifts read a compact key array, and the draw indices are sorted in place.
    for (size_t i = 0; i < blend_count; i++) {
      uint32_t mesh_idx = blend[i];
      Mesh *m = &meshes->items[mesh_idx];
      distances[i] = glm_vec3_distance2(
          cameraPos, (vec3){m->model[3][0], m->model[3][1], m->model[3][2]});
    }

    mesh_heap_sort_far_to_near(blend, distances, blend_count);
  }

  opaqueMeshCount = write_idx;
  transparentMeshCount = meshes->count - write_idx;
}
