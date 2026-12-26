/// mesh_edit — vertex, edge and face editing of one mesh, with its undo
#include "editor_internal.h"
#include "editor_frames.h"
#include "gizmo.h"
#include "mesh_extrude.h"
#include <meshoptimizer.h>

/// State

EditorMeshEditState ed_mesh_edit = {.mesh_index = -1};
typedef struct {
  uint64_t key;
  uint32_t triangle_edge;
} EditorMeshEditEdgeRef;
#define EDITOR_MESH_EDIT_UNDO_BYTE_CAP (64u * 1024u * 1024u)
EditorMeshEditUndoEntry ed_mesh_edit_undo[EDITOR_MESH_EDIT_UNDO_CAPACITY];
size_t ed_mesh_edit_undo_count;
static size_t s_mesh_edit_undo_cursor;
static size_t s_mesh_edit_undo_bytes;
static EditorMeshGeometrySnapshot s_mesh_edit_extrusion_before;
extern VkBuffer megaMeshletBuffer;
extern VkBuffer megaMeshletBoundsBuffer;
extern VkBuffer megaMeshletVertexBuffer;
extern VkBuffer megaMeshletTriangleBuffer;
vec3 ed_grab_custom_axis;

static void editor_mesh_edit_refresh_selected_vertices(void);

/// Implementation

static int editor_mesh_edit_edge_ref_compare(const void *left,
                                             const void *right) {
  const EditorMeshEditEdgeRef *a = left;
  const EditorMeshEditEdgeRef *b = right;
  if (a->key < b->key)
    return -1;
  if (a->key > b->key)
    return 1;
  return 0;
}

static void
editor_mesh_geometry_snapshot_clear(EditorMeshGeometrySnapshot *snapshot) {
  if (!snapshot)
    return;
  free(snapshot->loose_edges);
  *snapshot = (EditorMeshGeometrySnapshot){0};
}

static bool
editor_mesh_geometry_snapshot_take(const Mesh *mesh,
                                   EditorMeshGeometrySnapshot *snapshot) {
  if (!mesh || !snapshot || (mesh->looseEdgeCount && !mesh->looseEdges))
    return false;
  EditorMeshGeometrySnapshot copy = {
      .mega_base_vertex = mesh->megaBaseVertex,
      .mega_base_index = mesh->megaBaseIndex,
      .mega_base_meshlet = mesh->megaBaseMeshlet,
      .mega_base_meshlet_vertex = mesh->megaBaseMeshletVertex,
      .mega_base_meshlet_triangle = mesh->megaBaseMeshletTriangle,
      .vertex_count = mesh->vertexCount,
      .index_count = mesh->indexCount,
      .meshlet_count = mesh->meshletCount,
      .loose_edge_count = mesh->looseEdgeCount,
  };
  glm_vec3_copy(mesh->aabbMin, copy.aabb_min);
  glm_vec3_copy(mesh->aabbMax, copy.aabb_max);
  if (mesh->looseEdgeCount) {
    const size_t edge_index_count = (size_t)mesh->looseEdgeCount * 2;
    if (edge_index_count > SIZE_MAX / sizeof(*copy.loose_edges))
      return false;
    copy.loose_edges = malloc(edge_index_count * sizeof(*copy.loose_edges));
    if (!copy.loose_edges)
      return false;
    memcpy(copy.loose_edges, mesh->looseEdges,
           edge_index_count * sizeof(*copy.loose_edges));
  }
  editor_mesh_geometry_snapshot_clear(snapshot);
  *snapshot = copy;
  return true;
}

static void
editor_mesh_geometry_snapshot_restore(Mesh *mesh,
                                      EditorMeshGeometrySnapshot *snapshot) {
  if (!mesh || !snapshot)
    return;
  free(mesh->looseEdges);
  mesh->megaBaseVertex = snapshot->mega_base_vertex;
  mesh->megaBaseIndex = snapshot->mega_base_index;
  mesh->megaBaseMeshlet = snapshot->mega_base_meshlet;
  mesh->megaBaseMeshletVertex = snapshot->mega_base_meshlet_vertex;
  mesh->megaBaseMeshletTriangle = snapshot->mega_base_meshlet_triangle;
  mesh->vertexCount = snapshot->vertex_count;
  mesh->indexCount = snapshot->index_count;
  mesh->meshletCount = snapshot->meshlet_count;
  glm_vec3_copy(snapshot->aabb_min, mesh->aabbMin);
  glm_vec3_copy(snapshot->aabb_max, mesh->aabbMax);
  mesh->looseEdges = snapshot->loose_edges;
  mesh->looseEdgeCount = snapshot->loose_edge_count;
  snapshot->loose_edges = NULL;
  snapshot->loose_edge_count = 0;
}

void editor_mesh_edit_history_clear(void) {
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i) {
    free(ed_mesh_edit_undo[i].alternate_vertices);
    editor_mesh_geometry_snapshot_clear(&ed_mesh_edit_undo[i].geometry_before);
  }
  memset(ed_mesh_edit_undo, 0, sizeof(ed_mesh_edit_undo));
  ed_mesh_edit_undo_count = 0;
  s_mesh_edit_undo_cursor = 0;
  s_mesh_edit_undo_bytes = 0;
  editor_mesh_geometry_snapshot_clear(&s_mesh_edit_extrusion_before);
}

static void editor_mesh_edit_undo_entry_clear(EditorMeshEditUndoEntry *entry) {
  if (!entry)
    return;
  free(entry->alternate_vertices);
  editor_mesh_geometry_snapshot_clear(&entry->geometry_before);
  *entry = (EditorMeshEditUndoEntry){0};
}

static void editor_mesh_edit_history_push(Vertex *before, uint32_t vertex_count,
                                          int mesh_index,
                                          uint64_t previous_revision) {
  if (!before)
    return;
  if (!vertex_count || !scene) {
    free(before);
    return;
  }
  const size_t snapshot_bytes = (size_t)vertex_count * sizeof(Vertex);
  if (snapshot_bytes > EDITOR_MESH_EDIT_UNDO_BYTE_CAP) {
    editor_mesh_edit_history_clear();
    free(before);
    message(MSG_WARNING,
            "Committed mesh edit exceeds the bounded undo memory budget");
    return;
  }
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    if (ed_mesh_edit_undo[i].owner_scene != scene ||
        ed_mesh_edit_undo[i].expected_mesh_revision != previous_revision) {
      editor_mesh_edit_history_clear();
      break;
    }
  while (ed_mesh_edit_undo_count > s_mesh_edit_undo_cursor) {
    EditorMeshEditUndoEntry *entry =
        &ed_mesh_edit_undo[--ed_mesh_edit_undo_count];
    s_mesh_edit_undo_bytes -= (size_t)entry->vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(entry);
  }
  while (ed_mesh_edit_undo_count &&
         (ed_mesh_edit_undo_count == EDITOR_MESH_EDIT_UNDO_CAPACITY ||
          s_mesh_edit_undo_bytes >
              EDITOR_MESH_EDIT_UNDO_BYTE_CAP - snapshot_bytes)) {
    s_mesh_edit_undo_bytes -=
        (size_t)ed_mesh_edit_undo[0].vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(&ed_mesh_edit_undo[0]);
    memmove(&ed_mesh_edit_undo[0], &ed_mesh_edit_undo[1],
            (ed_mesh_edit_undo_count - 1) * sizeof(ed_mesh_edit_undo[0]));
    --ed_mesh_edit_undo_count;
    if (s_mesh_edit_undo_cursor)
      --s_mesh_edit_undo_cursor;
  }
  ed_mesh_edit_undo[ed_mesh_edit_undo_count++] =
      (EditorMeshEditUndoEntry){.owner_scene = scene,
                                .when = glfwGetTime(),
                                .mesh_index = mesh_index,
                                .vertex_count = vertex_count,
                                .expected_mesh_revision = scene->mesh_revision,
                                .alternate_vertices = before};
  s_mesh_edit_undo_bytes += snapshot_bytes;
  s_mesh_edit_undo_cursor = ed_mesh_edit_undo_count;
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    ed_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
}

static void editor_mesh_edit_history_push_topology(
    int mesh_index, uint64_t previous_revision,
    EditorMeshGeometrySnapshot *geometry_before) {
  if (!scene || !geometry_before)
    return;
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    if (ed_mesh_edit_undo[i].owner_scene != scene ||
        ed_mesh_edit_undo[i].expected_mesh_revision != previous_revision) {
      editor_mesh_edit_history_clear();
      break;
    }
  while (ed_mesh_edit_undo_count > s_mesh_edit_undo_cursor) {
    EditorMeshEditUndoEntry *entry =
        &ed_mesh_edit_undo[--ed_mesh_edit_undo_count];
    s_mesh_edit_undo_bytes -= (size_t)entry->vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(entry);
  }
  if (ed_mesh_edit_undo_count == EDITOR_MESH_EDIT_UNDO_CAPACITY) {
    s_mesh_edit_undo_bytes -=
        (size_t)ed_mesh_edit_undo[0].vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(&ed_mesh_edit_undo[0]);
    memmove(&ed_mesh_edit_undo[0], &ed_mesh_edit_undo[1],
            (EDITOR_MESH_EDIT_UNDO_CAPACITY - 1) * sizeof(ed_mesh_edit_undo[0]));
    --ed_mesh_edit_undo_count;
    if (s_mesh_edit_undo_cursor)
      --s_mesh_edit_undo_cursor;
  }
  ed_mesh_edit_undo[ed_mesh_edit_undo_count++] =
      (EditorMeshEditUndoEntry){.owner_scene = scene,
                                .when = glfwGetTime(),
                                .mesh_index = mesh_index,
                                .expected_mesh_revision = scene->mesh_revision,
                                .geometry_before = *geometry_before,
                                .topology_change = true};
  *geometry_before = (EditorMeshGeometrySnapshot){0};
  s_mesh_edit_undo_cursor = ed_mesh_edit_undo_count;
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    ed_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
}

void editor_mesh_edit_release(void) {
  free(ed_mesh_edit.vertices);
  free(ed_mesh_edit.indices);
  free(ed_mesh_edit.meshlets);
  free(ed_mesh_edit.meshlet_vertices);
  free(ed_mesh_edit.meshlet_triangles);
  free(ed_mesh_edit.meshlet_bounds);
  free(ed_mesh_edit.selection);
  free(ed_mesh_edit.selected_vertices);
  free(ed_mesh_edit.edges);
  free(ed_mesh_edit.face_edges);
  free(ed_mesh_edit.loose_edges);
  free(ed_mesh_edit.edge_selection);
  free(ed_mesh_edit.face_selection);
  free(ed_mesh_edit.move_start);
  free(ed_mesh_edit.normal_sums);
  free(ed_mesh_edit.tangent_sums);
  free(ed_mesh_edit.bitangent_sums);
  megaBufferUpdateStagingDestroy(&context, &ed_mesh_edit.upload);
  ed_mesh_edit = (EditorMeshEditState){.mesh_index = -1};
}

static bool editor_mesh_edit_load(int mesh_index) {
  if (!scene || mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[mesh_index];
  if (mesh->megaBaseVertex == UINT32_MAX || !mesh->vertexCount ||
      mesh->jointCount > 0 || mesh->morphCount > 0 ||
      (mesh->meshletCount && (mesh->megaBaseMeshlet == UINT32_MAX ||
                              mesh->megaBaseMeshletTriangle == UINT32_MAX)))
    return false;
  const uint32_t index_count =
      mesh->indexCount ? mesh->indexCount : mesh->vertexCount;
  if (index_count % 3 ||
      (mesh->indexCount && mesh->megaBaseIndex == UINT32_MAX))
    return false;
#if SIZE_MAX <= UINT32_MAX
  if (mesh->vertexCount > SIZE_MAX / sizeof(Vertex) ||
      index_count > SIZE_MAX / sizeof(uint32_t))
    return false;
#endif

  Vertex *vertices = malloc((size_t)mesh->vertexCount * sizeof(*vertices));
  Vertex *move_start = malloc((size_t)mesh->vertexCount * sizeof(*move_start));
  vec3 *normal_sums = calloc(mesh->vertexCount, sizeof(*normal_sums));
  vec3 *tangent_sums = calloc(mesh->vertexCount, sizeof(*tangent_sums));
  vec3 *bitangent_sums = calloc(mesh->vertexCount, sizeof(*bitangent_sums));
  uint32_t *indices = malloc((size_t)index_count * sizeof(*indices));
  uint8_t *selection = calloc(mesh->vertexCount, sizeof(*selection));
  uint8_t *selected_vertices =
      calloc(mesh->vertexCount, sizeof(*selected_vertices));
  const uint32_t face_count = index_count / 3;
  const uint32_t triangle_edge_count = face_count * 3;
  if (mesh->looseEdgeCount > UINT32_MAX - triangle_edge_count ||
      (mesh->looseEdgeCount && !mesh->looseEdges))
    return false;
  const uint32_t edge_capacity = triangle_edge_count + mesh->looseEdgeCount;
  uint32_t *edges =
      edge_capacity ? malloc((size_t)edge_capacity * 2 * sizeof(*edges)) : NULL;
  uint32_t *face_edges =
      triangle_edge_count
          ? malloc((size_t)triangle_edge_count * sizeof(*face_edges))
          : NULL;
  uint8_t *edge_selection =
      edge_capacity ? calloc(edge_capacity, sizeof(*edge_selection)) : NULL;
  uint32_t *loose_edges =
      mesh->looseEdgeCount
          ? malloc((size_t)mesh->looseEdgeCount * 2 * sizeof(*loose_edges))
          : NULL;
  EditorMeshEditEdgeRef *edge_refs =
      triangle_edge_count
          ? malloc((size_t)triangle_edge_count * sizeof(*edge_refs))
          : NULL;
  uint8_t *face_selection =
      face_count ? calloc(face_count, sizeof(*face_selection)) : NULL;
  Meshlet *meshlets =
      mesh->meshletCount
          ? malloc((size_t)mesh->meshletCount * sizeof(*meshlets))
          : NULL;
  MeshletBounds *meshlet_bounds =
      mesh->meshletCount
          ? malloc((size_t)mesh->meshletCount * sizeof(*meshlet_bounds))
          : NULL;
  uint32_t *meshlet_vertices = NULL;
  uint8_t *meshlet_triangles = NULL;
  uint32_t meshlet_vertex_count = 0;
  uint32_t meshlet_triangle_bytes = 0;
  const VkDeviceSize vertex_bytes =
      (VkDeviceSize)mesh->vertexCount * sizeof(Vertex);
  const VkDeviceSize bounds_bytes =
      (VkDeviceSize)mesh->meshletCount * sizeof(MeshletBounds);
  MegaBufferUpdateStaging upload = {0};
  const VkDeviceSize upload_bytes =
      vertex_bytes > bounds_bytes ? vertex_bytes : bounds_bytes;
  if (mesh->meshletCount && meshlets) {
    if (!megaBufferReadbackRange(
            &context, megaMeshletBuffer,
            (VkDeviceSize)mesh->megaBaseMeshlet * sizeof(*meshlets),
            (VkDeviceSize)mesh->meshletCount * sizeof(*meshlets), meshlets))
      goto fail;
    for (uint32_t i = 0; i < mesh->meshletCount; ++i) {
      const uint64_t vertex_end =
          (uint64_t)meshlets[i].vertex_offset + meshlets[i].vertex_count;
      const uint64_t triangle_end =
          (uint64_t)meshlets[i].triangle_offset +
          (((uint64_t)meshlets[i].triangle_count * 3 + 3) & ~UINT64_C(3));
      if (vertex_end > UINT32_MAX || triangle_end > UINT32_MAX)
        goto fail;
      if (vertex_end > meshlet_vertex_count)
        meshlet_vertex_count = (uint32_t)vertex_end;
      if (triangle_end > meshlet_triangle_bytes)
        meshlet_triangle_bytes = (uint32_t)triangle_end;
    }
  }
  meshlet_vertices =
      meshlet_vertex_count
          ? malloc((size_t)meshlet_vertex_count * sizeof(*meshlet_vertices))
          : NULL;
  meshlet_triangles =
      meshlet_triangle_bytes ? malloc(meshlet_triangle_bytes) : NULL;
  if (!vertices || !move_start || !normal_sums || !tangent_sums ||
      !bitangent_sums || !indices || !selection || !selected_vertices ||
      (triangle_edge_count &&
       (!edges || !face_edges || !edge_selection || !edge_refs)) ||
      (mesh->looseEdgeCount && !loose_edges) ||
      (face_count && !face_selection) ||
      (mesh->meshletCount && (!meshlets || !meshlet_bounds)) ||
      (meshlet_vertex_count && !meshlet_vertices) ||
      (meshlet_triangle_bytes && !meshlet_triangles) ||
      !megaBufferUpdateStagingCreate(&context, upload_bytes, &upload))
    goto fail;
  if (!megaBufferReadbackRange(
          &context, context.megaVertexBuffer,
          (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex),
          (VkDeviceSize)mesh->vertexCount * sizeof(Vertex), vertices))
    goto fail;
  if (mesh->indexCount) {
    if (!megaBufferReadbackRange(
            &context, context.megaIndexBuffer,
            (VkDeviceSize)mesh->megaBaseIndex * sizeof(uint32_t),
            (VkDeviceSize)mesh->indexCount * sizeof(uint32_t), indices))
      goto fail;
  } else {
    for (uint32_t i = 0; i < index_count; ++i)
      indices[i] = i;
  }
  if (mesh->meshletCount &&
      (!megaBufferReadbackRange(&context, megaMeshletBoundsBuffer,
                                (VkDeviceSize)mesh->megaBaseMeshlet *
                                    sizeof(*meshlet_bounds),
                                bounds_bytes, meshlet_bounds) ||
       (meshlet_vertex_count &&
        !megaBufferReadbackRange(&context, megaMeshletVertexBuffer,
                                 (VkDeviceSize)mesh->megaBaseMeshletVertex *
                                     sizeof(*meshlet_vertices),
                                 (VkDeviceSize)meshlet_vertex_count *
                                     sizeof(*meshlet_vertices),
                                 meshlet_vertices)) ||
       (meshlet_triangle_bytes &&
        !megaBufferReadbackRange(&context, megaMeshletTriangleBuffer,
                                 (VkDeviceSize)mesh->megaBaseMeshletTriangle,
                                 meshlet_triangle_bytes, meshlet_triangles))))
    goto fail;
  for (uint32_t i = 0; i < index_count; ++i)
    if (indices[i] >= mesh->vertexCount)
      goto fail;
  for (uint32_t i = 0; i < meshlet_vertex_count; ++i)
    if (meshlet_vertices[i] >= mesh->vertexCount)
      goto fail;
  for (uint32_t i = 0; i < mesh->meshletCount; ++i) {
    const Meshlet *meshlet = &meshlets[i];
    const uint32_t triangle_bytes = meshlet->triangle_count * 3;
    for (uint32_t j = 0; j < triangle_bytes; ++j)
      if (meshlet_triangles[meshlet->triangle_offset + j] >=
          meshlet->vertex_count)
        goto fail;
  }
  for (uint32_t face = 0; face < face_count; ++face) {
    for (uint32_t edge = 0; edge < 3; ++edge) {
      const uint32_t slot = face * 3 + edge;
      uint32_t a = indices[slot];
      uint32_t b = indices[face * 3 + (edge + 1) % 3];
      if (a > b) {
        const uint32_t swap = a;
        a = b;
        b = swap;
      }
      edge_refs[slot] = (EditorMeshEditEdgeRef){
          .key = ((uint64_t)a << 32) | b,
          .triangle_edge = slot,
      };
    }
  }
  if (triangle_edge_count > 1)
    qsort(edge_refs, triangle_edge_count, sizeof(*edge_refs),
          editor_mesh_edit_edge_ref_compare);
  uint32_t unique_edge_count = 0;
  uint64_t previous_key = UINT64_MAX;
  uint32_t current_edge = 0;
  for (uint32_t i = 0; i < triangle_edge_count; ++i) {
    const EditorMeshEditEdgeRef *ref = &edge_refs[i];
    if (ref->key != previous_key) {
      const uint32_t a = (uint32_t)(ref->key >> 32);
      const uint32_t b = (uint32_t)ref->key;
      edges[unique_edge_count * 2] = a;
      edges[unique_edge_count * 2 + 1] = b;
      current_edge = unique_edge_count++;
      previous_key = ref->key;
    }
    face_edges[ref->triangle_edge] = current_edge;
  }
  for (uint32_t i = 0; i < mesh->looseEdgeCount; ++i) {
    const uint32_t a = mesh->looseEdges[i * 2];
    const uint32_t b = mesh->looseEdges[i * 2 + 1];
    if (a >= mesh->vertexCount || b >= mesh->vertexCount || a == b)
      goto fail;
    edges[unique_edge_count * 2] = a;
    edges[unique_edge_count * 2 + 1] = b;
    loose_edges[i * 2] = a;
    loose_edges[i * 2 + 1] = b;
    ++unique_edge_count;
  }
  free(edge_refs);
  edge_refs = NULL;
  editor_mesh_edit_release();
  ed_mesh_edit = (EditorMeshEditState){
      .mesh_index = mesh_index,
      .owner_scene = scene,
      .owner_mesh_revision = scene->mesh_revision,
      .vertices = vertices,
      .indices = indices,
      .meshlets = meshlets,
      .meshlet_vertices = meshlet_vertices,
      .meshlet_triangles = meshlet_triangles,
      .meshlet_bounds = meshlet_bounds,
      .selection = selection,
      .selected_vertices = selected_vertices,
      .edges = edges,
      .face_edges = face_edges,
      .loose_edges = loose_edges,
      .edge_selection = edge_selection,
      .face_selection = face_selection,
      .active_element = -1,
      .vertex_count = mesh->vertexCount,
      .index_count = index_count,
      .meshlet_vertex_count = meshlet_vertex_count,
      .meshlet_triangle_bytes = meshlet_triangle_bytes,
      .face_count = face_count,
      .edge_count = unique_edge_count,
      .move_start = move_start,
      .normal_sums = normal_sums,
      .tangent_sums = tangent_sums,
      .bitangent_sums = bitangent_sums,
      .upload = upload,
  };
  return true;

fail:
  free(vertices);
  free(move_start);
  free(normal_sums);
  free(tangent_sums);
  free(bitangent_sums);
  free(indices);
  free(meshlets);
  free(meshlet_vertices);
  free(meshlet_triangles);
  free(meshlet_bounds);
  free(selection);
  free(selected_vertices);
  free(edges);
  free(face_edges);
  free(loose_edges);
  free(edge_selection);
  free(face_selection);
  free(edge_refs);
  megaBufferUpdateStagingDestroy(&context, &upload);
  return false;
}

void editor_toggle_mesh_edit_mode(void) {
  if (editor.mesh_edit_mode) {
    if (ed_mesh_edit.moving)
      grab_cancel();
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
    message(MSG_INFO, "Object Mode");
    return;
  }
  const int selected = editor.inspector.selected_mesh_index;
  if (!editor_mesh_edit_load(selected)) {
    message(MSG_WARNING,
            "Edit Mode requires a static, unskinned triangle mesh");
    return;
  }
  editor.mesh_edit_mode = true;
  editor.mesh_edit_selection_mode = 0;
  message(MSG_INFO, "Edit Mode — Vertex Select");
}

bool editor_mesh_edit_mode_active(void) { return editor.mesh_edit_mode; }

static void editor_mesh_edit_set_selection_mode(uint8_t mode) {
  if (!editor.mesh_edit_mode || mode > 2)
    return;
  const uint8_t old_mode = editor.mesh_edit_selection_mode;
  if (old_mode == mode)
    return;
  editor_mesh_edit_refresh_selected_vertices();
  if (mode == 0) {
    memset(ed_mesh_edit.selection, 0,
           ed_mesh_edit.vertex_count * sizeof(*ed_mesh_edit.selection));
    if (old_mode == 2) {
      for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
        if (ed_mesh_edit.face_selection[face])
          for (uint32_t k = 0; k < 3; ++k)
            ed_mesh_edit.selection[ed_mesh_edit.indices[face * 3 + k]] = 1;
    } else {
      memcpy(ed_mesh_edit.selection, ed_mesh_edit.selected_vertices,
             ed_mesh_edit.vertex_count * sizeof(*ed_mesh_edit.selection));
    }
  } else if (mode == 1) {
    memset(ed_mesh_edit.edge_selection, 0,
           ed_mesh_edit.edge_count * sizeof(*ed_mesh_edit.edge_selection));
    if (old_mode == 2) {
      for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
        if (ed_mesh_edit.face_selection[face])
          for (uint32_t edge = 0; edge < 3; ++edge)
            ed_mesh_edit
                .edge_selection[ed_mesh_edit.face_edges[face * 3 + edge]] = 1;
    } else {
      for (uint32_t edge = 0; edge < ed_mesh_edit.edge_count; ++edge)
        ed_mesh_edit.edge_selection[edge] =
            ed_mesh_edit.selected_vertices[ed_mesh_edit.edges[edge * 2]] &&
            ed_mesh_edit.selected_vertices[ed_mesh_edit.edges[edge * 2 + 1]];
    }
  } else {
    memset(ed_mesh_edit.face_selection, 0,
           ed_mesh_edit.face_count * sizeof(*ed_mesh_edit.face_selection));
    if (old_mode == 1) {
      for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
        ed_mesh_edit.face_selection[face] =
            ed_mesh_edit.edge_selection[ed_mesh_edit.face_edges[face * 3]] &&
            ed_mesh_edit.edge_selection[ed_mesh_edit.face_edges[face * 3 + 1]] &&
            ed_mesh_edit.edge_selection[ed_mesh_edit.face_edges[face * 3 + 2]];
    } else {
      for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
        ed_mesh_edit.face_selection[face] =
            ed_mesh_edit.selected_vertices[ed_mesh_edit.indices[face * 3]] &&
            ed_mesh_edit.selected_vertices[ed_mesh_edit.indices[face * 3 + 1]] &&
            ed_mesh_edit.selected_vertices[ed_mesh_edit.indices[face * 3 + 2]];
    }
  }
  editor.mesh_edit_selection_mode = mode;
  const uint8_t *new_selection = mode == 0   ? ed_mesh_edit.selection
                                 : mode == 1 ? ed_mesh_edit.edge_selection
                                             : ed_mesh_edit.face_selection;
  const uint32_t new_count = mode == 0   ? ed_mesh_edit.vertex_count
                             : mode == 1 ? ed_mesh_edit.edge_count
                                         : ed_mesh_edit.face_count;
  ed_mesh_edit.active_element = -1;
  for (uint32_t i = 0; i < new_count; ++i)
    if (new_selection[i]) {
      ed_mesh_edit.active_element = (int)i;
      break;
    }
  editor_mesh_edit_refresh_selected_vertices();
  static const char *const labels[] = {"Vertex Select", "Edge Select",
                                       "Face Select"};
  message(MSG_INFO, labels[mode]);
}

static void editor_mesh_edit_refresh_selected_vertices(void) {
  memset(ed_mesh_edit.selected_vertices, 0,
         ed_mesh_edit.vertex_count * sizeof(*ed_mesh_edit.selected_vertices));
  if (editor.mesh_edit_selection_mode == 0) {
    memcpy(ed_mesh_edit.selected_vertices, ed_mesh_edit.selection,
           ed_mesh_edit.vertex_count * sizeof(*ed_mesh_edit.selection));
  } else if (editor.mesh_edit_selection_mode == 1) {
    for (uint32_t edge = 0; edge < ed_mesh_edit.edge_count; ++edge)
      if (ed_mesh_edit.edge_selection[edge]) {
        ed_mesh_edit.selected_vertices[ed_mesh_edit.edges[edge * 2]] = 1;
        ed_mesh_edit.selected_vertices[ed_mesh_edit.edges[edge * 2 + 1]] = 1;
      }
  } else {
    for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
      if (ed_mesh_edit.face_selection[face])
        for (uint32_t k = 0; k < 3; ++k)
          ed_mesh_edit.selected_vertices[ed_mesh_edit.indices[face * 3 + k]] = 1;
  }
}

void editor_mesh_edit_vertex_select_mode(void) {
  editor_mesh_edit_set_selection_mode(0);
}

void editor_mesh_edit_edge_select_mode(void) {
  editor_mesh_edit_set_selection_mode(1);
}

void editor_mesh_edit_face_select_mode(void) {
  editor_mesh_edit_set_selection_mode(2);
}

uint8_t editor_mesh_edit_selection_mode(void) {
  return editor.mesh_edit_selection_mode;
}

uint32_t editor_mesh_edit_selected_element_count(void) {
  const uint8_t *selection =
      editor.mesh_edit_selection_mode == 0   ? ed_mesh_edit.selection
      : editor.mesh_edit_selection_mode == 1 ? ed_mesh_edit.edge_selection
                                             : ed_mesh_edit.face_selection;
  const uint32_t count =
      editor.mesh_edit_selection_mode == 0   ? ed_mesh_edit.vertex_count
      : editor.mesh_edit_selection_mode == 1 ? ed_mesh_edit.edge_count
                                             : ed_mesh_edit.face_count;
  uint32_t selected = 0;
  for (uint32_t i = 0; i < count; ++i)
    selected += selection && selection[i] != 0;
  return selected;
}

static bool editor_mesh_recompute_basis(Vertex *vertices, uint32_t vertex_count,
                                        const uint32_t *indices,
                                        uint32_t index_count, vec3 *normal_sums,
                                        vec3 *tangent_sums,
                                        vec3 *bitangent_sums,
                                        const Vertex *fallback_vertices) {
  if (!vertices || !vertex_count || !indices || !index_count ||
      index_count % 3 || !normal_sums || !tangent_sums || !bitangent_sums)
    return false;
  memset(normal_sums, 0, (size_t)vertex_count * sizeof(*normal_sums));
  memset(tangent_sums, 0, (size_t)vertex_count * sizeof(*tangent_sums));
  memset(bitangent_sums, 0, (size_t)vertex_count * sizeof(*bitangent_sums));
  for (uint32_t i = 0; i < index_count; i += 3) {
    const uint32_t ia = indices[i];
    const uint32_t ib = indices[i + 1];
    const uint32_t ic = indices[i + 2];
    if (ia >= vertex_count || ib >= vertex_count || ic >= vertex_count)
      return false;
    vec3 edge_a, edge_b, normal;
    glm_vec3_sub(vertices[ib].pos, vertices[ia].pos, edge_a);
    glm_vec3_sub(vertices[ic].pos, vertices[ia].pos, edge_b);
    glm_vec3_cross(edge_a, edge_b, normal);
    glm_vec3_add(normal_sums[ia], normal, normal_sums[ia]);
    glm_vec3_add(normal_sums[ib], normal, normal_sums[ib]);
    glm_vec3_add(normal_sums[ic], normal, normal_sums[ic]);

    const float du1 = vertices[ib].texCoord[0] - vertices[ia].texCoord[0];
    const float dv1 = vertices[ib].texCoord[1] - vertices[ia].texCoord[1];
    const float du2 = vertices[ic].texCoord[0] - vertices[ia].texCoord[0];
    const float dv2 = vertices[ic].texCoord[1] - vertices[ia].texCoord[1];
    const float uv_determinant = du1 * dv2 - du2 * dv1;
    if (!isfinite(uv_determinant) || fabsf(uv_determinant) <= 1.0e-8f)
      continue;
    const float inverse_determinant = 1.0f / uv_determinant;
    vec3 tangent, bitangent;
    for (int axis = 0; axis < 3; ++axis) {
      tangent[axis] =
          (edge_a[axis] * dv2 - edge_b[axis] * dv1) * inverse_determinant;
      bitangent[axis] =
          (edge_b[axis] * du1 - edge_a[axis] * du2) * inverse_determinant;
    }
    glm_vec3_add(tangent_sums[ia], tangent, tangent_sums[ia]);
    glm_vec3_add(tangent_sums[ib], tangent, tangent_sums[ib]);
    glm_vec3_add(tangent_sums[ic], tangent, tangent_sums[ic]);
    glm_vec3_add(bitangent_sums[ia], bitangent, bitangent_sums[ia]);
    glm_vec3_add(bitangent_sums[ib], bitangent, bitangent_sums[ib]);
    glm_vec3_add(bitangent_sums[ic], bitangent, bitangent_sums[ic]);
  }

  for (uint32_t i = 0; i < vertex_count; ++i) {
    const float normal_length = glm_vec3_norm(normal_sums[i]);
    if (isfinite(normal_length) && normal_length > 1.0e-8f) {
      glm_vec3_scale(normal_sums[i], 1.0f / normal_length, vertices[i].normal);
    } else if (fallback_vertices) {
      memcpy(vertices[i].normal, fallback_vertices[i].normal, sizeof(vec3));
    }
    vec3 tangent;
    glm_vec3_copy(tangent_sums[i], tangent);
    const float projection = glm_vec3_dot(vertices[i].normal, tangent);
    glm_vec3_muladds(vertices[i].normal, -projection, tangent);
    const float tangent_length = glm_vec3_norm(tangent);
    if (isfinite(tangent_length) && tangent_length > 1.0e-8f) {
      glm_vec3_scale(tangent, 1.0f / tangent_length, tangent);
      vec3 normal_cross_tangent;
      glm_vec3_cross(vertices[i].normal, tangent, normal_cross_tangent);
      vertices[i].tangent[0] = tangent[0];
      vertices[i].tangent[1] = tangent[1];
      vertices[i].tangent[2] = tangent[2];
      const float handedness =
          glm_vec3_dot(normal_cross_tangent, bitangent_sums[i]);
      vertices[i].tangent[3] =
          isfinite(handedness) && handedness < 0.0f ? -1.0f : 1.0f;
    } else if (fallback_vertices) {
      memcpy(vertices[i].tangent, fallback_vertices[i].tangent, sizeof(vec4));
    }
  }
  return true;
}

static bool editor_mesh_edit_recompute_and_upload(bool recompute_normals) {
  if (!scene || ed_mesh_edit.mesh_index < 0 ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[ed_mesh_edit.mesh_index];
  if (recompute_normals &&
      !editor_mesh_recompute_basis(
          ed_mesh_edit.vertices, ed_mesh_edit.vertex_count, ed_mesh_edit.indices,
          ed_mesh_edit.index_count, ed_mesh_edit.normal_sums,
          ed_mesh_edit.tangent_sums, ed_mesh_edit.bitangent_sums,
          ed_mesh_edit.moving ? ed_mesh_edit.move_start : NULL))
    return false;
  glm_vec3_copy(ed_mesh_edit.vertices[0].pos, mesh->aabbMin);
  glm_vec3_copy(ed_mesh_edit.vertices[0].pos, mesh->aabbMax);
  for (uint32_t i = 0; i < ed_mesh_edit.vertex_count; ++i) {
    for (int axis = 0; axis < 3; ++axis) {
      if (ed_mesh_edit.vertices[i].pos[axis] < mesh->aabbMin[axis])
        mesh->aabbMin[axis] = ed_mesh_edit.vertices[i].pos[axis];
      if (ed_mesh_edit.vertices[i].pos[axis] > mesh->aabbMax[axis])
        mesh->aabbMax[axis] = ed_mesh_edit.vertices[i].pos[axis];
    }
  }
  for (uint32_t i = 0; i < mesh->meshletCount; ++i) {
    const Meshlet *meshlet = &ed_mesh_edit.meshlets[i];
    const uint64_t v_end =
        (uint64_t)meshlet->vertex_offset + meshlet->vertex_count;
    const uint64_t t_end = (uint64_t)meshlet->triangle_offset +
                           ((uint64_t)meshlet->triangle_count * 3);
    if (v_end > ed_mesh_edit.meshlet_vertex_count ||
        t_end > ed_mesh_edit.meshlet_triangle_bytes)
      return false;
    const struct meshopt_Bounds bounds = meshopt_computeMeshletBounds(
        &ed_mesh_edit.meshlet_vertices[meshlet->vertex_offset],
        &ed_mesh_edit.meshlet_triangles[meshlet->triangle_offset],
        meshlet->triangle_count, &ed_mesh_edit.vertices[0].pos[0],
        ed_mesh_edit.vertex_count, sizeof(Vertex));
    MeshletBounds *target = &ed_mesh_edit.meshlet_bounds[i];
    memcpy(target->center, bounds.center, sizeof(target->center));
    target->radius = bounds.radius;
    memcpy(target->cone_apex, bounds.cone_apex, sizeof(target->cone_apex));
    memcpy(target->cone_axis, bounds.cone_axis, sizeof(target->cone_axis));
    target->cone_cutoff = bounds.cone_cutoff;
  }
  if (!megaBufferWriteRangeStaged(
          &context, &ed_mesh_edit.upload, context.megaVertexBuffer,
          (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex),
          (VkDeviceSize)ed_mesh_edit.vertex_count * sizeof(Vertex),
          ed_mesh_edit.vertices))
    return false;
  if (mesh->meshletCount &&
      !megaBufferWriteRangeStaged(
          &context, &ed_mesh_edit.upload, megaMeshletBoundsBuffer,
          (VkDeviceSize)mesh->megaBaseMeshlet * sizeof(MeshletBounds),
          (VkDeviceSize)mesh->meshletCount * sizeof(MeshletBounds),
          ed_mesh_edit.meshlet_bounds))
    return false;
  markMeshesSSBODirty(&context);
  return true;
}

static bool editor_mesh_edit_upload_topology(Vertex *vertices,
                                             uint32_t vertex_count,
                                             const uint32_t *indices,
                                             uint32_t index_count, Mesh *mesh) {
  if (!vertices || !vertex_count || !indices || !index_count ||
      index_count % 3 || !mesh)
    return false;
  vec3 *normal_sums = calloc(vertex_count, sizeof(*normal_sums));
  vec3 *tangent_sums = calloc(vertex_count, sizeof(*tangent_sums));
  vec3 *bitangent_sums = calloc(vertex_count, sizeof(*bitangent_sums));
  if (!normal_sums || !tangent_sums || !bitangent_sums) {
    free(normal_sums);
    free(tangent_sums);
    free(bitangent_sums);
    return false;
  }
  const bool basis_ok = editor_mesh_recompute_basis(
      vertices, vertex_count, indices, index_count, normal_sums, tangent_sums,
      bitangent_sums, NULL);
  free(normal_sums);
  free(tangent_sums);
  free(bitangent_sums);
  if (!basis_ok)
    return false;
  const size_t max_meshlets = meshopt_buildMeshletsBound(index_count, 64, 124);
  if (!max_meshlets || max_meshlets > UINT32_MAX / 64 ||
      max_meshlets > SIZE_MAX / sizeof(Meshlet) ||
      max_meshlets > SIZE_MAX / sizeof(struct meshopt_Meshlet))
    return false;
  Meshlet *meshlets = calloc(max_meshlets, sizeof(*meshlets));
  MeshletBounds *bounds = calloc(max_meshlets, sizeof(*bounds));
  MeshletSkinData *skins = calloc(max_meshlets, sizeof(*skins));
  struct meshopt_Meshlet *meshopt_meshlets =
      calloc(max_meshlets, sizeof(*meshopt_meshlets));
  uint32_t *meshlet_vertices =
      malloc(max_meshlets * 64 * sizeof(*meshlet_vertices));
  uint8_t *meshlet_triangles =
      malloc(max_meshlets * 124 * 3 * sizeof(*meshlet_triangles));
  bool ok = meshlets && bounds && skins && meshopt_meshlets &&
            meshlet_vertices && meshlet_triangles;
  size_t meshlet_count = 0;
  uint32_t meshlet_vertex_count = 0;
  uint32_t meshlet_triangle_bytes = 0;
  if (ok) {
    meshlet_count = meshopt_buildMeshlets(
        meshopt_meshlets, meshlet_vertices, meshlet_triangles, indices,
        index_count, &vertices[0].pos[0], vertex_count, sizeof(Vertex), 64, 124,
        0.7f);
    ok = meshlet_count > 0 && meshlet_count <= UINT32_MAX;
  }
  for (size_t i = 0; ok && i < meshlet_count; ++i) {
    const struct meshopt_Meshlet *source = &meshopt_meshlets[i];
    Meshlet *target = &meshlets[i];
    target->vertex_offset = source->vertex_offset;
    target->triangle_offset = source->triangle_offset;
    target->vertex_count = source->vertex_count;
    target->triangle_count = source->triangle_count;
    const struct meshopt_Bounds computed = meshopt_computeMeshletBounds(
        &meshlet_vertices[source->vertex_offset],
        &meshlet_triangles[source->triangle_offset], source->triangle_count,
        &vertices[0].pos[0], vertex_count, sizeof(Vertex));
    memcpy(bounds[i].center, computed.center, sizeof(bounds[i].center));
    bounds[i].radius = computed.radius;
    memcpy(bounds[i].cone_apex, computed.cone_apex,
           sizeof(bounds[i].cone_apex));
    memcpy(bounds[i].cone_axis, computed.cone_axis,
           sizeof(bounds[i].cone_axis));
    bounds[i].cone_cutoff = computed.cone_cutoff;
    const uint64_t vertex_end =
        (uint64_t)source->vertex_offset + source->vertex_count;
    const uint64_t triangle_end =
        (uint64_t)source->triangle_offset +
        (((uint64_t)source->triangle_count * 3 + 3) & ~UINT64_C(3));
    if (vertex_end > UINT32_MAX || triangle_end > UINT32_MAX) {
      ok = false;
      break;
    }
    if (vertex_end > meshlet_vertex_count)
      meshlet_vertex_count = (uint32_t)vertex_end;
    if (triangle_end > meshlet_triangle_bytes)
      meshlet_triangle_bytes = (uint32_t)triangle_end;
  }
  if (ok) {
    MegaGeometryCounts counts = {
        .vertices = vertex_count,
        .indices = index_count,
        .meshlets = (uint32_t)meshlet_count,
        .meshlet_vertices = meshlet_vertex_count,
        .meshlet_triangles = meshlet_triangle_bytes,
    };
    MegaCookedGeometry sources = {
        .vertices = vertices,
        .indices = indices,
        .meshlets = meshlets,
        .bounds = bounds,
        .skins = skins,
        .meshlet_vertices = meshlet_vertices,
        .meshlet_triangles = meshlet_triangles,
    };
    MegaGeometryBases bases = {0};
    ok = megaGeometryUploadCookedBatch(&context, &counts, &sources, &bases);
    if (ok) {
      mesh->megaBaseVertex = bases.vertices;
      mesh->megaBaseIndex = bases.indices;
      mesh->megaBaseMeshlet = bases.meshlets;
      mesh->megaBaseMeshletVertex = bases.meshlet_vertices;
      mesh->megaBaseMeshletTriangle = bases.meshlet_triangles;
      mesh->vertexCount = vertex_count;
      mesh->indexCount = index_count;
      mesh->meshletCount = counts.meshlets;
      glm_vec3_copy(vertices[0].pos, mesh->aabbMin);
      glm_vec3_copy(vertices[0].pos, mesh->aabbMax);
      for (uint32_t i = 1; i < vertex_count; ++i)
        for (int axis = 0; axis < 3; ++axis) {
          if (vertices[i].pos[axis] < mesh->aabbMin[axis])
            mesh->aabbMin[axis] = vertices[i].pos[axis];
          if (vertices[i].pos[axis] > mesh->aabbMax[axis])
            mesh->aabbMax[axis] = vertices[i].pos[axis];
        }
      markMeshesSSBODirty(&context);
    }
  }
  free(meshlets);
  free(bounds);
  free(skins);
  free(meshopt_meshlets);
  free(meshlet_vertices);
  free(meshlet_triangles);
  return ok;
}

double editor_mesh_edit_when(void) { return s_mesh_edit_undo_cursor ? ed_mesh_edit_undo[s_mesh_edit_undo_cursor - 1].when : -1.0; }

EditorMeshEditUndoResult editor_mesh_edit_undo(void) {
  if (s_mesh_edit_undo_cursor == 0)
    return EDITOR_MESH_EDIT_UNDO_NONE;
  if (editor.mesh_edit_mode || ed_mesh_edit.moving || !scene) {
    message(MSG_WARNING, "Finish or exit Edit Mode before undoing mesh edits");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }
  EditorMeshEditUndoEntry *entry =
      &ed_mesh_edit_undo[s_mesh_edit_undo_cursor - 1];
  if (entry->owner_scene != scene ||
      entry->expected_mesh_revision != scene->mesh_revision ||
      entry->mesh_index < 0 || entry->mesh_index >= (int)scene->meshes.count) {
    editor_mesh_edit_history_clear();
    message(MSG_WARNING, "Mesh edit undo expired after another scene change");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }
  if (entry->topology_change) {
    Mesh *mesh = &scene->meshes.items[entry->mesh_index];
    editor_mesh_geometry_snapshot_restore(mesh, &entry->geometry_before);
    scene_bump_mesh_revision(scene);
    extern bool scene_topology_dirty;
    scene_topology_dirty = true;
    markMeshesSSBODirty(&context);
    --s_mesh_edit_undo_cursor;
    ed_mesh_edit_undo_count = s_mesh_edit_undo_cursor;
    for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
      ed_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
    editor_mesh_edit_undo_entry_clear(entry);
    message(MSG_SUCCESS, "Undid mesh extrusion");
    return EDITOR_MESH_EDIT_UNDO_OK;
  }
  if (!editor_mesh_edit_load(entry->mesh_index) ||
      ed_mesh_edit.vertex_count != entry->vertex_count ||
      !entry->alternate_vertices) {
    editor_mesh_edit_release();
    message(MSG_ERROR, "Could not prepare mesh edit undo");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }

  Vertex *current_vertices = ed_mesh_edit.vertices;
  ed_mesh_edit.vertices = entry->alternate_vertices;
  if (!editor_mesh_edit_recompute_and_upload(false)) {
    ed_mesh_edit.vertices = current_vertices;
    editor_mesh_edit_release();
    message(MSG_ERROR, "Could not restore mesh geometry for undo");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }
  entry->alternate_vertices = current_vertices;
  scene_bump_mesh_revision(scene);
  --s_mesh_edit_undo_cursor;
  for (size_t i = 0; i < ed_mesh_edit_undo_count; ++i)
    ed_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
  editor_mesh_edit_release();
  message(MSG_INFO, "Undid mesh vertex edit");
  return EDITOR_MESH_EDIT_UNDO_OK;
}

bool editor_mesh_edit_transform_begin(int mode) {
  if (!editor.mesh_edit_mode || ed_grab_active)
    return false;
  if (!scene || scene != ed_mesh_edit.owner_scene ||
      ed_mesh_edit.mesh_index < 0 ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count ||
      scene->mesh_revision != ed_mesh_edit.owner_mesh_revision ||
      !ed_mesh_edit.vertices || !ed_mesh_edit.selected_vertices ||
      !ed_mesh_edit.vertex_count) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
    message(MSG_WARNING, "Edit Mode closed because its mesh changed");
    return false;
  }
  uint32_t selected_count = 0;
  for (uint32_t i = 0; i < ed_mesh_edit.vertex_count; ++i)
    selected_count += ed_mesh_edit.selected_vertices[i] != 0;
  if (!selected_count) {
    message(MSG_WARNING,
            "Select vertices, edges, or faces before transforming");
    return false;
  }
  if (!ed_mesh_edit.move_start) {
    /* A committed transform transfers its snapshot into undo history. */
    ed_mesh_edit.move_start =
        malloc((size_t)ed_mesh_edit.vertex_count * sizeof(Vertex));
    if (!ed_mesh_edit.move_start) {
      message(MSG_ERROR, "Could not allocate mesh transform snapshot");
      return false;
    }
  }
  memcpy(ed_mesh_edit.move_start, ed_mesh_edit.vertices,
         (size_t)ed_mesh_edit.vertex_count * sizeof(Vertex));
  Mesh *mesh = &scene->meshes.items[ed_mesh_edit.mesh_index];
  vec3 pivot_local = {0.0f, 0.0f, 0.0f};
  for (uint32_t i = 0; i < ed_mesh_edit.vertex_count; ++i)
    if (ed_mesh_edit.selected_vertices[i])
      glm_vec3_add(pivot_local, ed_mesh_edit.vertices[i].pos, pivot_local);
  glm_vec3_scale(pivot_local, 1.0f / selected_count, pivot_local);
  vec4 pivot4 = {pivot_local[0], pivot_local[1], pivot_local[2], 1.0f};
  vec4 world_pivot;
  glm_mat4_mulv(mesh->model, pivot4, world_pivot);
  glm_vec3_copy(world_pivot, ed_grab_pivot);
  ed_mesh_edit.moving = true;
  ed_grab_active = true;
  ed_grab_mesh_index = ed_mesh_edit.mesh_index;
  ed_transform_mode = mode;
  ed_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  ed_grab_custom_axis_active = false;
  ed_grab_snap_step_m = 0.0f;
  ed_grab_cursor_moved = false;
  ed_grab_exact_axis_pending = false;
  ed_grab_exact_axis_apply = false;
  ed_grab_is_bone = false;
  ed_grab_start_mx = (float)ed_ui_mx;
  ed_grab_start_my = (float)ed_ui_my;
  if (mode == EDITOR_TRANSFORM_ROTATE) {
    vec2 screen;
    ed_rot_start_angle = world_to_screen(ed_grab_pivot, screen)
                            ? atan2(ed_ui_my - screen[1], ed_ui_mx - screen[0])
                            : 0.0f;
  }
  keymap_set_overriding(&ed_grab_keymap);
  return true;
}

static void editor_mesh_edit_extrude(void) {
  if (!editor.mesh_edit_mode || ed_mesh_edit.moving ||
      ed_mesh_edit.mesh_index < 0 || !scene ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count) {
    message(MSG_WARNING, "Extrude is available only in mesh Edit Mode");
    return;
  }
  Mesh *mesh = &scene->meshes.items[ed_mesh_edit.mesh_index];
  const uint8_t selection_mode = editor.mesh_edit_selection_mode;
  const uint8_t *active_selection = selection_mode == 0 ? ed_mesh_edit.selection
                                    : selection_mode == 1
                                        ? ed_mesh_edit.edge_selection
                                        : ed_mesh_edit.face_selection;
  const uint32_t active_selection_count =
      selection_mode == 0   ? ed_mesh_edit.vertex_count
      : selection_mode == 1 ? ed_mesh_edit.edge_count
                            : ed_mesh_edit.face_count;
  uint8_t *selection_before = malloc(active_selection_count);
  if (!selection_before) {
    message(MSG_ERROR, "Could not preserve extrusion selection");
    return;
  }
  memcpy(selection_before, active_selection, active_selection_count);
  ObsMeshExtrudeResult result = {0};
  if (!obs_mesh_extrude(
          ed_mesh_edit.vertices, ed_mesh_edit.vertex_count, ed_mesh_edit.indices,
          ed_mesh_edit.index_count, ed_mesh_edit.edges, ed_mesh_edit.edge_count,
          ed_mesh_edit.face_edges, ed_mesh_edit.selection,
          ed_mesh_edit.edge_selection, ed_mesh_edit.face_selection,
          editor.mesh_edit_selection_mode, ed_mesh_edit.loose_edges,
          mesh->looseEdgeCount, &result)) {
    free(selection_before);
    message(MSG_WARNING, "Select vertices, edges, or faces to extrude");
    return;
  }

  EditorMeshGeometrySnapshot before = {0};
  if (!editor_mesh_geometry_snapshot_take(mesh, &before) ||
      !editor_mesh_edit_upload_topology(result.vertices, result.vertex_count,
                                        result.indices, result.index_count,
                                        mesh)) {
    free(selection_before);
    editor_mesh_geometry_snapshot_clear(&before);
    obs_mesh_extrude_result_destroy(&result);
    message(MSG_ERROR, "Could not allocate extruded mesh geometry");
    return;
  }
  free(mesh->looseEdges);
  mesh->looseEdges = result.loose_edges;
  mesh->looseEdgeCount = result.loose_edge_count;
  result.loose_edges = NULL;
  result.loose_edge_count = 0;

  const int mesh_index = ed_mesh_edit.mesh_index;
  const uint8_t mode = selection_mode;
  vec3 local_normal = {0.0f, 0.0f, 0.0f};
  if (mode == 2) {
    for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face) {
      if (!ed_mesh_edit.face_selection[face])
        continue;
      const uint32_t a = ed_mesh_edit.indices[face * 3];
      const uint32_t b = ed_mesh_edit.indices[face * 3 + 1];
      const uint32_t c = ed_mesh_edit.indices[face * 3 + 2];
      vec3 ab, ac, normal;
      glm_vec3_sub(ed_mesh_edit.vertices[b].pos, ed_mesh_edit.vertices[a].pos,
                   ab);
      glm_vec3_sub(ed_mesh_edit.vertices[c].pos, ed_mesh_edit.vertices[a].pos,
                   ac);
      glm_vec3_cross(ab, ac, normal);
      glm_vec3_add(local_normal, normal, local_normal);
    }
  } else {
    for (uint32_t vertex = 0; vertex < ed_mesh_edit.vertex_count; ++vertex)
      if (ed_mesh_edit.selected_vertices[vertex])
        glm_vec3_add(local_normal, ed_mesh_edit.vertices[vertex].normal,
                     local_normal);
  }
  if (glm_vec3_norm(local_normal) < 1.0e-8f)
    glm_vec3_negate_to(camera.front, local_normal);
  glm_vec3_normalize(local_normal);
  mat4 inverse_model;
  mat3 normal_matrix;
  glm_mat4_inv(mesh->model, inverse_model);
  glm_mat4_pick3(inverse_model, normal_matrix);
  glm_mat3_transpose(normal_matrix);
  glm_mat3_mulv(normal_matrix, local_normal, ed_grab_custom_axis);
  if (glm_vec3_norm(ed_grab_custom_axis) < 1.0e-8f)
    glm_vec3_negate_to(camera.front, ed_grab_custom_axis);
  glm_vec3_normalize(ed_grab_custom_axis);

  editor_mesh_edit_release();
  if (!editor_mesh_edit_load(mesh_index)) {
    free(selection_before);
    editor_mesh_geometry_snapshot_restore(&scene->meshes.items[mesh_index],
                                          &before);
    editor_mesh_geometry_snapshot_clear(&before);
    obs_mesh_extrude_result_destroy(&result);
    message(MSG_ERROR, "Could not open extruded mesh for editing");
    return;
  }
  free(ed_mesh_edit.extrusion_selection);
  ed_mesh_edit.extrusion_selection = selection_before;
  ed_mesh_edit.extrusion_selection_count = active_selection_count;
  ed_mesh_edit.extrusion_selection_mode = selection_mode;
  editor.mesh_edit_selection_mode = mode;
  for (uint32_t vertex = 0; vertex < result.vertex_count; ++vertex)
    if (result.selected_vertices[vertex] && vertex < ed_mesh_edit.vertex_count)
      ed_mesh_edit.selection[vertex] = 1;
  if (mode == 1) {
    for (uint32_t edge = 0; edge < ed_mesh_edit.edge_count; ++edge) {
      const uint32_t a = ed_mesh_edit.edges[edge * 2];
      const uint32_t b = ed_mesh_edit.edges[edge * 2 + 1];
      ed_mesh_edit.edge_selection[edge] =
          result.selected_vertices[a] && result.selected_vertices[b];
    }
  } else if (mode == 2) {
    for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face)
      ed_mesh_edit.face_selection[face] =
          result.selected_vertices[ed_mesh_edit.indices[face * 3]] &&
          result.selected_vertices[ed_mesh_edit.indices[face * 3 + 1]] &&
          result.selected_vertices[ed_mesh_edit.indices[face * 3 + 2]];
  }
  editor_mesh_edit_refresh_selected_vertices();
  if (!editor_mesh_edit_transform_begin(EDITOR_TRANSFORM_TRANSLATE)) {
    editor_mesh_edit_release();
    editor_mesh_geometry_snapshot_restore(&scene->meshes.items[mesh_index],
                                          &before);
    editor_mesh_geometry_snapshot_clear(&before);
    (void)editor_mesh_edit_load(mesh_index);
    obs_mesh_extrude_result_destroy(&result);
    message(MSG_ERROR, "Could not begin extrusion transform");
    return;
  }
  ed_mesh_edit.extruding = true;
  s_mesh_edit_extrusion_before = before;
  ed_grab_custom_axis_active = true;
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  obs_mesh_extrude_result_destroy(&result);
  message(MSG_INFO, "Extrude region — move, click or Return to confirm");
}

void editor_extrude_or_scale_action(void) {
  if (editor.mesh_edit_mode)
    editor_mesh_edit_extrude();
  else
    gizmo.mode = GIZMO_MODE_SCALE;
}

void editor_mesh_edit_transform_finish(bool commit) {
  if (!ed_mesh_edit.moving)
    return;
  const bool was_extruding = ed_mesh_edit.extruding;
  const int edited_mesh_index = ed_mesh_edit.mesh_index;
  if (!commit)
    memcpy(ed_mesh_edit.vertices, ed_mesh_edit.move_start,
           (size_t)ed_mesh_edit.vertex_count * sizeof(Vertex));
  const uint64_t previous_revision = scene ? scene->mesh_revision : 0;
  const bool updated = editor_mesh_edit_recompute_and_upload(commit);
  if (!updated)
    message(MSG_ERROR, "Could not update edited mesh geometry");
  else if (commit)
    scene_bump_mesh_revision(scene);
  if (commit && updated) {
    ed_mesh_edit.owner_mesh_revision = scene->mesh_revision;
    if (was_extruding) {
      extern bool scene_topology_dirty;
      scene_topology_dirty = true;
      editor_mesh_edit_history_push_topology(ed_mesh_edit.mesh_index,
                                             previous_revision,
                                             &s_mesh_edit_extrusion_before);
      free(ed_mesh_edit.move_start);
      ed_mesh_edit.extruding = false;
      free(ed_mesh_edit.extrusion_selection);
      ed_mesh_edit.extrusion_selection = NULL;
      ed_mesh_edit.extrusion_selection_count = 0;
    } else {
      /* The pre-edit snapshot becomes the inactive state held by undo history.
       */
      editor_mesh_edit_history_push(ed_mesh_edit.move_start,
                                    ed_mesh_edit.vertex_count,
                                    ed_mesh_edit.mesh_index, previous_revision);
    }
    ed_mesh_edit.move_start = NULL;
  }
  ed_mesh_edit.moving = false;
  if (!commit && was_extruding) {
    uint8_t *selection_before = ed_mesh_edit.extrusion_selection;
    const uint32_t selection_count = ed_mesh_edit.extrusion_selection_count;
    const uint8_t selection_mode = ed_mesh_edit.extrusion_selection_mode;
    ed_mesh_edit.extrusion_selection = NULL;
    ed_mesh_edit.extrusion_selection_count = 0;
    if (scene && edited_mesh_index >= 0 &&
        edited_mesh_index < (int)scene->meshes.count) {
      editor_mesh_geometry_snapshot_restore(
          &scene->meshes.items[edited_mesh_index],
          &s_mesh_edit_extrusion_before);
      editor_mesh_edit_release();
      if (!editor_mesh_edit_load(edited_mesh_index))
        message(MSG_ERROR, "Could not restore mesh after cancelling extrusion");
      else if (selection_before &&
               selection_mode == editor.mesh_edit_selection_mode) {
        ed_mesh_edit.extrusion_selection = selection_before;
        ed_mesh_edit.extrusion_selection_count = selection_count;
        ed_mesh_edit.extrusion_selection_mode = selection_mode;
        uint8_t *selection =
            editor.mesh_edit_selection_mode == 0   ? ed_mesh_edit.selection
            : editor.mesh_edit_selection_mode == 1 ? ed_mesh_edit.edge_selection
                                                   : ed_mesh_edit.face_selection;
        const uint32_t count =
            editor.mesh_edit_selection_mode == 0   ? ed_mesh_edit.vertex_count
            : editor.mesh_edit_selection_mode == 1 ? ed_mesh_edit.edge_count
                                                   : ed_mesh_edit.face_count;
        const uint32_t copy_count =
            count < selection_count ? count : selection_count;
        memcpy(selection, selection_before, copy_count);
        ed_mesh_edit.active_element = -1;
        for (uint32_t i = 0; i < copy_count; ++i)
          if (selection[i]) {
            ed_mesh_edit.active_element = (int)i;
            break;
          }
        editor_mesh_edit_refresh_selected_vertices();
      }
    }
    free(selection_before);
    ed_mesh_edit.extrusion_selection = NULL;
    ed_mesh_edit.extrusion_selection_count = 0;
    editor_mesh_geometry_snapshot_clear(&s_mesh_edit_extrusion_before);
    markMeshesSSBODirty(&context);
  }
}

bool editor_mesh_edit_apply_transform(mat4 transform) {
  if (!ed_mesh_edit.moving || ed_mesh_edit.mesh_index < 0 ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[ed_mesh_edit.mesh_index];
  mat4 inverse_model;
  if (fabsf(glm_mat4_det(mesh->model)) < 1.0e-8f)
    return false;
  glm_mat4_inv(mesh->model, inverse_model);
  for (uint32_t i = 0; i < ed_mesh_edit.vertex_count; ++i) {
    if (!ed_mesh_edit.selected_vertices[i])
      continue;
    vec4 local = {ed_mesh_edit.move_start[i].pos[0],
                  ed_mesh_edit.move_start[i].pos[1],
                  ed_mesh_edit.move_start[i].pos[2], 1.0f};
    vec4 world, transformed_world, transformed_local;
    glm_mat4_mulv(mesh->model, local, world);
    glm_mat4_mulv(transform, world, transformed_world);
    glm_mat4_mulv(inverse_model, transformed_world, transformed_local);
    glm_vec3_copy(transformed_local, ed_mesh_edit.vertices[i].pos);
  }
  editor_mesh_edit_refresh_selected_vertices();
  return editor_mesh_edit_recompute_and_upload(true);
}

static bool editor_mesh_edit_project_vertex(uint32_t vertex, vec2 screen,
                                            float *depth) {
  if (vertex >= ed_mesh_edit.vertex_count || ed_mesh_edit.mesh_index < 0 ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[ed_mesh_edit.mesh_index];
  vec4 local = {ed_mesh_edit.vertices[vertex].pos[0],
                ed_mesh_edit.vertices[vertex].pos[1],
                ed_mesh_edit.vertices[vertex].pos[2], 1.0f};
  vec4 world4;
  glm_mat4_mulv(mesh->model, local, world4);
  vec3 world = {world4[0], world4[1], world4[2]};
  float viewport_x = 0.0f;
  float viewport_y = 0.0f;
  float viewport_width = (float)context.drawExtent.width;
  float viewport_height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&viewport_x, &viewport_y,
                                           &viewport_width, &viewport_height);
  if (viewport_width <= 0.0f || viewport_height <= 0.0f)
    return false;
  mat4 view_projection;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, view_projection);
  vec4 clip;
  glm_mat4_mulv(view_projection, world4, clip);
  if (clip[3] <= 0.00001f)
    return false;
  const float ndc_x = clip[0] / clip[3];
  const float ndc_y = clip[1] / clip[3];
  const float framebuffer_height = (float)context.drawExtent.height;
  screen[0] = viewport_x + (ndc_x * 0.5f + 0.5f) * viewport_width;
  if (!obs_viewport_ndc_y_to_top(ndc_y, viewport_y, viewport_height,
                                 framebuffer_height, &screen[1]))
    return false;
  if (depth) {
    vec3 offset;
    glm_vec3_sub(world, camera.position, offset);
    *depth = glm_vec3_dot(offset, camera.front);
  }
  return true;
}

static float editor_mesh_edit_segment_distance2(vec2 point, vec2 a, vec2 b) {
  const float dx = b[0] - a[0], dy = b[1] - a[1];
  const float length2 = dx * dx + dy * dy;
  float t = length2 > 1.0e-8f
                ? ((point[0] - a[0]) * dx + (point[1] - a[1]) * dy) / length2
                : 0.0f;
  t = clampf(t, 0.0f, 1.0f);
  const float px = a[0] + t * dx - point[0];
  const float py = a[1] + t * dy - point[1];
  return px * px + py * py;
}

static bool editor_mesh_edit_point_in_triangle(vec2 p, vec2 a, vec2 b, vec2 c) {
  const float s1 =
      (p[0] - b[0]) * (a[1] - b[1]) - (a[0] - b[0]) * (p[1] - b[1]);
  const float s2 =
      (p[0] - c[0]) * (b[1] - c[1]) - (b[0] - c[0]) * (p[1] - c[1]);
  const float s3 =
      (p[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (p[1] - a[1]);
  return (s1 >= 0.0f && s2 >= 0.0f && s3 >= 0.0f) ||
         (s1 <= 0.0f && s2 <= 0.0f && s3 <= 0.0f);
}

static int editor_mesh_edit_pick(double x, double y) {
  vec2 point = {(float)x, (float)y};
  float best_depth = INFINITY;
  float best_distance = INFINITY;
  int best = -1;
  if (editor.mesh_edit_selection_mode == 0) {
    for (uint32_t i = 0; i < ed_mesh_edit.vertex_count; ++i) {
      vec2 screen;
      float depth;
      if (!editor_mesh_edit_project_vertex(i, screen, &depth) || depth <= 0.0f)
        continue;
      const float dx = screen[0] - point[0], dy = screen[1] - point[1];
      const float distance = dx * dx + dy * dy;
      if (distance <= 144.0f &&
          (depth < best_depth ||
           (depth == best_depth && distance < best_distance))) {
        best = (int)i;
        best_depth = depth;
        best_distance = distance;
      }
    }
  } else if (editor.mesh_edit_selection_mode == 1) {
    for (uint32_t i = 0; i < ed_mesh_edit.edge_count; ++i) {
      vec2 a, b;
      float depth_a, depth_b;
      if (!editor_mesh_edit_project_vertex(ed_mesh_edit.edges[i * 2], a,
                                           &depth_a) ||
          !editor_mesh_edit_project_vertex(ed_mesh_edit.edges[i * 2 + 1], b,
                                           &depth_b) ||
          depth_a <= 0.0f || depth_b <= 0.0f)
        continue;
      const float distance = editor_mesh_edit_segment_distance2(point, a, b);
      const float depth = fminf(depth_a, depth_b);
      if (distance <= 64.0f &&
          (depth < best_depth ||
           (depth == best_depth && distance < best_distance))) {
        best = (int)i;
        best_depth = depth;
        best_distance = distance;
      }
    }
  } else {
    for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face) {
      vec2 a, b, c;
      float da, db, dc;
      if (!editor_mesh_edit_project_vertex(ed_mesh_edit.indices[face * 3], a,
                                           &da) ||
          !editor_mesh_edit_project_vertex(ed_mesh_edit.indices[face * 3 + 1], b,
                                           &db) ||
          !editor_mesh_edit_project_vertex(ed_mesh_edit.indices[face * 3 + 2], c,
                                           &dc) ||
          da <= 0.0f || db <= 0.0f || dc <= 0.0f ||
          !editor_mesh_edit_point_in_triangle(point, a, b, c))
        continue;
      const float depth = fminf(da, fminf(db, dc));
      if (depth < best_depth) {
        best = (int)face;
        best_depth = depth;
      }
    }
  }
  return best;
}

void editor_mesh_edit_select_at(double x, double y, bool shift) {
  if (!editor.mesh_edit_mode || ed_mesh_edit.mesh_index < 0)
    return;
  const int picked = editor_mesh_edit_pick(x, y);
  uint8_t *active = editor.mesh_edit_selection_mode == 0 ? ed_mesh_edit.selection
                    : editor.mesh_edit_selection_mode == 1
                        ? ed_mesh_edit.edge_selection
                        : ed_mesh_edit.face_selection;
  const uint32_t count =
      editor.mesh_edit_selection_mode == 0   ? ed_mesh_edit.vertex_count
      : editor.mesh_edit_selection_mode == 1 ? ed_mesh_edit.edge_count
                                             : ed_mesh_edit.face_count;
  if (!shift)
    memset(active, 0, count * sizeof(*active));
  if (picked >= 0 && (uint32_t)picked < count) {
    if (shift) {
      active[picked] = !active[picked];
      ed_mesh_edit.active_element = active[picked] ? picked : -1;
    } else {
      active[picked] = 1;
      ed_mesh_edit.active_element = picked;
    }
  } else if (!shift) {
    ed_mesh_edit.active_element = -1;
  }
  editor_mesh_edit_refresh_selected_vertices();
}

static void editor_mesh_edit_draw_edge(uint32_t edge, Color color,
                                       bool emphasized) {
  vec2 a, b;
  if (!editor_mesh_edit_project_vertex(ed_mesh_edit.edges[edge * 2], a, NULL) ||
      !editor_mesh_edit_project_vertex(ed_mesh_edit.edges[edge * 2 + 1], b,
                                       NULL))
    return;
  const float height = (float)context.drawExtent.height;
  a[1] = height - a[1];
  b[1] = height - b[1];
  if (!emphasized) {
    line2D(a, b, color);
    return;
  }
  const float dx = b[0] - a[0];
  const float dy = b[1] - a[1];
  const float length = sqrtf(dx * dx + dy * dy);
  if (length <= 1.0e-5f) {
    line2D(a, b, color);
    return;
  }
  const float ox = -dy / length;
  const float oy = dx / length;
  vec2 a_offset = {a[0] + ox, a[1] + oy};
  vec2 b_offset = {b[0] + ox, b[1] + oy};
  vec2 a_opposite = {a[0] - ox, a[1] - oy};
  vec2 b_opposite = {b[0] - ox, b[1] - oy};
  line2D(a, b, color);
  line2D(a_offset, b_offset, color);
  line2D(a_opposite, b_opposite, color);
}

void editor_mesh_edit_render_overlay(void) {
  if (!scene || ed_mesh_edit.mesh_index < 0 ||
      ed_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return;

  const Color unselected = {0.035f, 0.045f, 0.060f, 1.0f};
  const Color selected_vertex = CT.accent;
  const Color vertex_outline = {0.025f, 0.030f, 0.040f, 1.0f};
  const Color unselected_vertex_outline = {0.78f, 0.80f, 0.84f, 0.92f};
  const Color selected_edge = {1.0f, 0.72f, 0.08f, 1.0f};
  const Color active = {1.0f, 1.0f, 1.0f, 1.0f};
  const Color selected_face_fill = {1.0f, 0.32f, 0.015f, 0.34f};
  const Color selected_face_edge = {1.0f, 0.42f, 0.025f, 1.0f};
  const float height = (float)context.drawExtent.height;

  if (editor.mesh_edit_selection_mode == 0) {
    // Draw selected markers after their coincident unselected neighbours,
    // and the active marker last.
    for (int layer = 0; layer < 3; ++layer) {
      for (uint32_t vertex = 0; vertex < ed_mesh_edit.vertex_count; ++vertex) {
        const bool selected = ed_mesh_edit.selection[vertex] != 0;
        const int vertex_layer = !selected ? 0
            : ed_mesh_edit.active_element == (int)vertex ? 2 : 1;
        if (vertex_layer != layer)
          continue;
        vec2 point;
        if (!editor_mesh_edit_project_vertex(vertex, point, NULL))
          continue;
        point[1] = height - point[1];
        const bool is_selected = ed_mesh_edit.selection[vertex] != 0;
        const bool is_active =
            is_selected && ed_mesh_edit.active_element == (int)vertex;
        const Color color = is_active ? active : selected_vertex;
        circle2D(point, 3.1f,
                 is_selected ? vertex_outline : unselected_vertex_outline);
        circle2D(point, 2.25f, is_selected ? color : unselected);
      }
    }
    return;
  }

  if (editor.mesh_edit_selection_mode == 1) {
    for (uint32_t edge = 0; edge < ed_mesh_edit.edge_count; ++edge) {
      const bool is_selected = ed_mesh_edit.edge_selection[edge] != 0;
      const bool is_active =
          is_selected && ed_mesh_edit.active_element == (int)edge;
      editor_mesh_edit_draw_edge(edge,
                                 is_active     ? active
                                 : is_selected ? selected_edge
                                               : unselected,
                                 is_selected);
    }
    return;
  }

  for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face) {
    vec2 points[3];
    bool valid = true;
    for (uint32_t corner = 0; corner < 3; ++corner) {
      if (!editor_mesh_edit_project_vertex(
              ed_mesh_edit.indices[face * 3 + corner], points[corner], NULL)) {
        valid = false;
        break;
      }
      points[corner][1] = height - points[corner][1];
    }
    if (!valid)
      continue;
    if (ed_mesh_edit.face_selection[face]) {
      triangle_col(points[0], selected_face_fill, points[1], selected_face_fill,
                   points[2], selected_face_fill);
    }
  }
  for (uint32_t edge = 0; edge < ed_mesh_edit.edge_count; ++edge)
    editor_mesh_edit_draw_edge(edge, unselected, false);
  for (uint32_t face = 0; face < ed_mesh_edit.face_count; ++face) {
    if (!ed_mesh_edit.face_selection[face])
      continue;
    const bool is_active = ed_mesh_edit.active_element == (int)face;
    const Color color = is_active ? active : selected_face_edge;
    editor_mesh_edit_draw_edge(ed_mesh_edit.face_edges[face * 3], color,
                               !is_active);
    editor_mesh_edit_draw_edge(ed_mesh_edit.face_edges[face * 3 + 1], color,
                               !is_active);
    editor_mesh_edit_draw_edge(ed_mesh_edit.face_edges[face * 3 + 2], color,
                               !is_active);
  }
}
