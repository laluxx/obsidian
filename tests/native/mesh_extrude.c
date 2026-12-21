#include "mesh_extrude.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_vertex_extrusion_creates_wire_edge(void) {
  Vertex vertices[4] = {0};
  const uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  const uint32_t edges[] = {0, 1, 0, 2, 0, 3, 1, 2, 2, 3};
  const uint32_t face_edges[] = {0, 3, 1, 1, 4, 2};
  const uint8_t selected_vertices[] = {0, 0, 1, 0};
  ObsMeshExtrudeResult result = {0};

  assert(obs_mesh_extrude(vertices, 4, indices, 6, edges, 5, face_edges,
                          selected_vertices, NULL, NULL, 0, NULL, 0, &result));
  assert(result.vertex_count == 5);
  assert(result.index_count == 6);
  assert(result.loose_edge_count == 1);
  assert(result.loose_edges[0] == 2);
  assert(result.loose_edges[1] == 4);
  assert(result.selected_vertices[4] == 1);
  assert(result.selected_vertices[2] == 0);
  obs_mesh_extrude_result_destroy(&result);
}

static void test_edge_extrusion_builds_side_quad(void) {
  Vertex vertices[4] = {0};
  const uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  const uint32_t edges[] = {0, 1, 0, 2, 0, 3, 1, 2, 2, 3};
  const uint32_t face_edges[] = {0, 3, 1, 1, 4, 2};
  const uint8_t selected_edges[] = {1, 0, 0, 0, 0};
  ObsMeshExtrudeResult result = {0};

  assert(obs_mesh_extrude(vertices, 4, indices, 6, edges, 5, face_edges, NULL,
                          selected_edges, NULL, 1, NULL, 0, &result));
  assert(result.vertex_count == 6);
  assert(result.index_count == 12);
  assert(result.loose_edge_count == 0);
  assert(result.selected_vertices[4] == 1);
  assert(result.selected_vertices[5] == 1);
  assert(result.indices[6] == 0);
  assert(result.indices[7] == 1);
  assert(result.indices[8] == 5);
  assert(result.indices[9] == 0);
  assert(result.indices[10] == 5);
  assert(result.indices[11] == 4);
  obs_mesh_extrude_result_destroy(&result);
}

static void test_face_extrusion_moves_cap_and_walls_boundary(void) {
  Vertex vertices[4] = {0};
  const uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  const uint32_t edges[] = {0, 1, 0, 2, 0, 3, 1, 2, 2, 3};
  const uint32_t face_edges[] = {0, 3, 1, 1, 4, 2};
  const uint8_t selected_faces[] = {1, 0};
  ObsMeshExtrudeResult result = {0};

  assert(obs_mesh_extrude(vertices, 4, indices, 6, edges, 5, face_edges, NULL,
                          NULL, selected_faces, 2, NULL, 0, &result));
  assert(result.vertex_count == 7);
  assert(result.index_count == 24);
  assert(result.indices[0] == 4);
  assert(result.indices[1] == 5);
  assert(result.indices[2] == 6);
  assert(result.indices[3] == 0);
  assert(result.indices[4] == 2);
  assert(result.indices[5] == 3);
  assert(result.selected_vertices[4] == 1);
  assert(result.selected_vertices[5] == 1);
  assert(result.selected_vertices[6] == 1);
  obs_mesh_extrude_result_destroy(&result);
}

static void test_invalid_or_empty_selection_is_rejected(void) {
  Vertex vertices[1] = {0};
  const uint8_t no_selection[] = {0};
  const uint8_t selection[] = {1};
  ObsMeshExtrudeResult result = {0};
  assert(!obs_mesh_extrude(vertices, 1, NULL, 0, NULL, 0, NULL, no_selection,
                           NULL, NULL, 0, NULL, 0, &result));
  assert(!obs_mesh_extrude(vertices, 1, NULL, 0, NULL, 0, NULL, selection, NULL,
                           NULL, 3, NULL, 0, &result));
  const uint32_t invalid_indices[] = {0, 1, 0};
  const uint8_t selected_face[] = {1};
  assert(!obs_mesh_extrude(vertices, 1, invalid_indices, 3, NULL, 0,
                           invalid_indices, NULL, NULL, selected_face, 2, NULL,
                           0, &result));
  assert(result.vertices == NULL);
  obs_mesh_extrude_result_destroy(&result);
}

int main(void) {
  test_vertex_extrusion_creates_wire_edge();
  test_edge_extrusion_builds_side_quad();
  test_face_extrusion_moves_cap_and_walls_boundary();
  test_invalid_or_empty_selection_is_rejected();
  puts("Mesh extrusion topology invariants PASS");
  return 0;
}
