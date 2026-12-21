#pragma once

#include "renderer.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  Vertex *vertices;
  uint32_t vertex_count;
  uint32_t *indices;
  uint32_t index_count;
  uint32_t *loose_edges;
  uint32_t loose_edge_count;
  uint8_t *selected_vertices;
} ObsMeshExtrudeResult;

/* Build a non-mutating extrusion of the selected edit-mode elements.
 * Selection mode: 0 vertices, 1 edges, 2 triangular faces. */
bool obs_mesh_extrude(const Vertex *vertices, uint32_t vertex_count,
                      const uint32_t *indices, uint32_t index_count,
                      const uint32_t *edges, uint32_t edge_count,
                      const uint32_t *face_edges,
                      const uint8_t *vertex_selection,
                      const uint8_t *edge_selection,
                      const uint8_t *face_selection, uint8_t selection_mode,
                      const uint32_t *loose_edges, uint32_t loose_edge_count,
                      ObsMeshExtrudeResult *out);
void obs_mesh_extrude_result_destroy(ObsMeshExtrudeResult *result);
