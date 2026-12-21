#include "mesh_extrude.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

void obs_mesh_extrude_result_destroy(ObsMeshExtrudeResult *result) {
  if (!result)
    return;
  free(result->vertices);
  free(result->indices);
  free(result->loose_edges);
  free(result->selected_vertices);
  *result = (ObsMeshExtrudeResult){0};
}

static bool add_u32(uint32_t a, uint32_t b, uint32_t *out) {
  if (b > UINT32_MAX - a)
    return false;
  *out = a + b;
  return true;
}

bool obs_mesh_extrude(const Vertex *vertices, uint32_t vertex_count,
                      const uint32_t *indices, uint32_t index_count,
                      const uint32_t *edges, uint32_t edge_count,
                      const uint32_t *face_edges,
                      const uint8_t *vertex_selection,
                      const uint8_t *edge_selection,
                      const uint8_t *face_selection, uint8_t selection_mode,
                      const uint32_t *loose_edges, uint32_t loose_edge_count,
                      ObsMeshExtrudeResult *out) {
  if (!out || !vertices || !vertex_count || selection_mode > 2 ||
      (index_count && (!indices || index_count % 3 || !face_edges)) ||
      (edge_count && !edges) || (loose_edge_count && !loose_edges) ||
      (selection_mode == 0 && !vertex_selection) ||
      (selection_mode == 1 && !edge_selection) ||
      (selection_mode == 2 && !face_selection))
    return false;
  *out = (ObsMeshExtrudeResult){0};

  const uint32_t face_count = index_count / 3;
  uint8_t *duplicate = calloc(vertex_count, sizeof(*duplicate));
  uint32_t *duplicate_index =
      malloc((size_t)vertex_count * sizeof(*duplicate_index));
  uint32_t *selected_edge_faces =
      edge_count ? calloc(edge_count, sizeof(*selected_edge_faces)) : NULL;
  if (!duplicate || !duplicate_index || (edge_count && !selected_edge_faces))
    goto fail;

  if (selection_mode == 0) {
    for (uint32_t i = 0; i < vertex_count; ++i)
      duplicate[i] = vertex_selection[i] != 0;
  } else if (selection_mode == 1) {
    for (uint32_t edge = 0; edge < edge_count; ++edge) {
      if (!edge_selection[edge])
        continue;
      const uint32_t a = edges[edge * 2];
      const uint32_t b = edges[edge * 2 + 1];
      if (a >= vertex_count || b >= vertex_count || a == b)
        goto fail;
      duplicate[a] = duplicate[b] = 1;
    }
  } else {
    for (uint32_t face = 0; face < face_count; ++face) {
      if (!face_selection[face])
        continue;
      for (uint32_t corner = 0; corner < 3; ++corner) {
        const uint32_t vertex = indices[face * 3 + corner];
        if (vertex >= vertex_count)
          goto fail;
        duplicate[vertex] = 1;
        const uint32_t edge = face_edges[face * 3 + corner];
        if (edge >= edge_count)
          goto fail;
        if (selected_edge_faces[edge] == UINT32_MAX)
          goto fail;
        ++selected_edge_faces[edge];
      }
    }
  }

  uint32_t duplicate_count = 0;
  uint32_t side_edge_count = 0;
  for (uint32_t i = 0; i < vertex_count; ++i)
    duplicate_count += duplicate[i] != 0;
  if (!duplicate_count)
    goto fail;
  if (selection_mode == 1) {
    for (uint32_t i = 0; i < edge_count; ++i)
      side_edge_count += edge_selection[i] != 0;
  } else if (selection_mode == 2) {
    for (uint32_t i = 0; i < edge_count; ++i)
      side_edge_count += selected_edge_faces[i] == 1;
  }

  uint32_t result_vertex_count = 0;
  uint32_t side_index_count = 0;
  uint32_t result_index_count = 0;
  uint32_t result_loose_edge_count = loose_edge_count;
  if (!add_u32(vertex_count, duplicate_count, &result_vertex_count) ||
      side_edge_count > UINT32_MAX / 6 ||
      !add_u32(index_count, side_edge_count * 6, &result_index_count) ||
      (selection_mode == 0 &&
       !add_u32(loose_edge_count, duplicate_count, &result_loose_edge_count)))
    goto fail;
#if SIZE_MAX <= UINT32_MAX
  if (result_vertex_count > SIZE_MAX / sizeof(Vertex) ||
      result_index_count > SIZE_MAX / sizeof(uint32_t) ||
      result_loose_edge_count > SIZE_MAX / (2 * sizeof(uint32_t)))
    goto fail;
#endif
  side_index_count = result_index_count - index_count;

  out->vertices = malloc((size_t)result_vertex_count * sizeof(*out->vertices));
  out->indices =
      result_index_count
          ? malloc((size_t)result_index_count * sizeof(*out->indices))
          : NULL;
  out->loose_edges = result_loose_edge_count
                         ? malloc((size_t)result_loose_edge_count * 2 *
                                  sizeof(*out->loose_edges))
                         : NULL;
  out->selected_vertices =
      calloc(result_vertex_count, sizeof(*out->selected_vertices));
  if (!out->vertices || (result_index_count && !out->indices) ||
      (result_loose_edge_count && !out->loose_edges) || !out->selected_vertices)
    goto fail;
  memcpy(out->vertices, vertices, (size_t)vertex_count * sizeof(*vertices));
  if (index_count)
    memcpy(out->indices, indices, (size_t)index_count * sizeof(*indices));
  if (loose_edge_count)
    memcpy(out->loose_edges, loose_edges,
           (size_t)loose_edge_count * 2 * sizeof(*loose_edges));

  uint32_t next_vertex = vertex_count;
  for (uint32_t i = 0; i < vertex_count; ++i) {
    duplicate_index[i] = UINT32_MAX;
    if (!duplicate[i])
      continue;
    out->vertices[next_vertex] = vertices[i];
    duplicate_index[i] = next_vertex;
    out->selected_vertices[next_vertex] = 1;
    ++next_vertex;
  }

  if (selection_mode == 2) {
    for (uint32_t face = 0; face < face_count; ++face) {
      if (!face_selection[face])
        continue;
      for (uint32_t corner = 0; corner < 3; ++corner)
        out->indices[face * 3 + corner] =
            duplicate_index[indices[face * 3 + corner]];
    }
  }

  uint32_t side_cursor = index_count;
  for (uint32_t edge = 0; edge < edge_count; ++edge) {
    const bool create_side =
        selection_mode == 1
            ? edge_selection[edge] != 0
            : selection_mode == 2 && selected_edge_faces[edge] == 1;
    if (!create_side)
      continue;

    uint32_t a = edges[edge * 2];
    uint32_t b = edges[edge * 2 + 1];
    if (a >= vertex_count || b >= vertex_count || a == b ||
        duplicate_index[a] == UINT32_MAX || duplicate_index[b] == UINT32_MAX)
      goto fail;
    if (selection_mode == 2) {
      bool oriented = false;
      for (uint32_t face = 0; face < face_count && !oriented; ++face) {
        if (!face_selection[face])
          continue;
        for (uint32_t corner = 0; corner < 3; ++corner) {
          if (face_edges[face * 3 + corner] != edge)
            continue;
          a = indices[face * 3 + corner];
          b = indices[face * 3 + (corner + 1) % 3];
          oriented = true;
          break;
        }
      }
      if (!oriented)
        goto fail;
    }
    const uint32_t a_top = duplicate_index[a];
    const uint32_t b_top = duplicate_index[b];
    out->indices[side_cursor++] = a;
    out->indices[side_cursor++] = b;
    out->indices[side_cursor++] = b_top;
    out->indices[side_cursor++] = a;
    out->indices[side_cursor++] = b_top;
    out->indices[side_cursor++] = a_top;
  }
  if (side_cursor != index_count + side_index_count)
    goto fail;

  if (selection_mode == 0) {
    uint32_t loose_cursor = loose_edge_count * 2;
    for (uint32_t i = 0; i < vertex_count; ++i) {
      if (!duplicate[i])
        continue;
      out->loose_edges[loose_cursor++] = i;
      out->loose_edges[loose_cursor++] = duplicate_index[i];
    }
  }
  out->vertex_count = result_vertex_count;
  out->index_count = result_index_count;
  out->loose_edge_count = result_loose_edge_count;
  free(duplicate);
  free(duplicate_index);
  free(selected_edge_faces);
  return true;

fail:
  free(duplicate);
  free(duplicate_index);
  free(selected_edge_faces);
  obs_mesh_extrude_result_destroy(out);
  return false;
}
