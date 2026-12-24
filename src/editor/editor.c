#include "editor.h"
#include "editor_fields.h"
#include "toolbar.h"
#include "world_inspector.h"
#include "add_menu.h"
#include "animation_editor.h"
#include "camera.h"
#include "colorpicker.h"
#include "context.h"
#include "easing.h"
#include "editor_cursor_internal.h"
#include "editor_frames.h"
#include "font.h"
#include "gizmo.h"
#include "gltf_async.h"
#include "gltf_loader.h"
#include "gltf_transform_internal.h"
#include "hierarchy_selection_internal.h"
#include "input.h"
#include "keychords.h"
#include "live_editor.h"
#include "material_browser.h"
#include "mesh_extrude.h"
#include "obj.h"
#include "physics.h"
#include "renderer.h"
#include "repl_panel.h"
#include "scene.h"
#include "scene_buffers.h"
#include "sdf_property_bridge.h"
#include "sdf_sculpt.h"
#include "text_editor.h"
#include "theme.h"
#include "tree_view.h"
#include "vertico.h"
#include "viewport_coordinates.h"
#include "vulkan_setup.h"
#include "window.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <meshoptimizer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

///  Globals

Editor editor = {0};
static int s_color_picker_object_index = -1;
static bool s_color_picker_targets_sdf;
static Scene *s_color_picker_scene;
static uint64_t s_color_picker_scene_epoch;
static float s_color_picker_value[4];
typedef struct {
  int mesh_index;
  Scene *owner_scene;
  uint64_t owner_mesh_revision;
  Vertex *vertices;
  uint32_t *indices;
  Meshlet *meshlets;
  uint32_t *meshlet_vertices;
  uint8_t *meshlet_triangles;
  MeshletBounds *meshlet_bounds;
  uint8_t *selection;
  uint8_t *selected_vertices;
  uint32_t *edges;
  uint32_t *face_edges;
  uint32_t *loose_edges;
  uint8_t *edge_selection;
  uint8_t *face_selection;
  int active_element;
  uint32_t vertex_count;
  uint32_t index_count;
  uint32_t face_count;
  uint32_t edge_count;
  uint32_t meshlet_vertex_count;
  uint32_t meshlet_triangle_bytes;
  Vertex *move_start;
  vec3 *normal_sums;
  vec3 *tangent_sums;
  vec3 *bitangent_sums;
  MegaBufferUpdateStaging upload;
  bool moving;
  bool extruding;
  uint8_t *extrusion_selection;
  uint32_t extrusion_selection_count;
  uint8_t extrusion_selection_mode;
} EditorMeshEditState;
static EditorMeshEditState s_mesh_edit = {.mesh_index = -1};
typedef struct {
  uint64_t key;
  uint32_t triangle_edge;
} EditorMeshEditEdgeRef;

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

#define EDITOR_MESH_EDIT_UNDO_CAPACITY 16
#define EDITOR_MESH_EDIT_UNDO_BYTE_CAP (64u * 1024u * 1024u)
typedef struct {
  uint32_t mega_base_vertex, mega_base_index, mega_base_meshlet;
  uint32_t mega_base_meshlet_vertex, mega_base_meshlet_triangle;
  uint32_t vertex_count, index_count, meshlet_count;
  vec3 aabb_min, aabb_max;
  uint32_t *loose_edges;
  uint32_t loose_edge_count;
} EditorMeshGeometrySnapshot;
typedef struct {
  Scene *owner_scene;
  int mesh_index;
  uint32_t vertex_count;
  uint64_t expected_mesh_revision;
  Vertex *alternate_vertices;
  EditorMeshGeometrySnapshot geometry_before;
  bool topology_change;
} EditorMeshEditUndoEntry;
static EditorMeshEditUndoEntry s_mesh_edit_undo[EDITOR_MESH_EDIT_UNDO_CAPACITY];
static size_t s_mesh_edit_undo_count;
static size_t s_mesh_edit_undo_cursor;
static size_t s_mesh_edit_undo_bytes;
static EditorMeshGeometrySnapshot s_mesh_edit_extrusion_before;
#define EDITOR_SCENE_DELETE_UNDO_CAPACITY 16
typedef struct {
  Scene *owner_scene;
  size_t mesh_index;
  size_t original_mesh_count;
  size_t expected_mesh_count;
  uint64_t previous_mesh_revision;
  uint64_t expected_mesh_revision;
  uint64_t expected_tree_revision;
  int selected_mesh_index;
  Mesh deleted_mesh;
  SceneTree *tree_before;
} EditorSceneDeleteUndoEntry;
static EditorSceneDeleteUndoEntry
    s_scene_delete_undo[EDITOR_SCENE_DELETE_UNDO_CAPACITY];
static size_t s_scene_delete_undo_count;
static size_t s_scene_delete_undo_cursor;
extern VkBuffer megaMeshletBuffer;
extern VkBuffer megaMeshletBoundsBuffer;
extern VkBuffer megaMeshletVertexBuffer;
extern VkBuffer megaMeshletTriangleBuffer;
void grab_cancel(void);
bool editor_show_bones = true;
void *editor_selected_bone = NULL;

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

static void editor_mesh_edit_history_clear(void) {
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i) {
    free(s_mesh_edit_undo[i].alternate_vertices);
    editor_mesh_geometry_snapshot_clear(&s_mesh_edit_undo[i].geometry_before);
  }
  memset(s_mesh_edit_undo, 0, sizeof(s_mesh_edit_undo));
  s_mesh_edit_undo_count = 0;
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

static void
editor_scene_delete_undo_entry_clear(EditorSceneDeleteUndoEntry *entry) {
  if (!entry)
    return;
  mesh_destroy(VK_NULL_HANDLE, &entry->deleted_mesh);
  free(entry->tree_before);
  *entry = (EditorSceneDeleteUndoEntry){0};
}

static void editor_scene_delete_history_clear(void) {
  for (size_t i = 0; i < s_scene_delete_undo_count; ++i)
    editor_scene_delete_undo_entry_clear(&s_scene_delete_undo[i]);
  s_scene_delete_undo_count = 0;
  s_scene_delete_undo_cursor = 0;
}

static void editor_scene_delete_history_push(EditorSceneDeleteUndoEntry entry) {
  if (!entry.owner_scene || !entry.tree_before) {
    editor_scene_delete_undo_entry_clear(&entry);
    return;
  }
  if (s_scene_delete_undo_count) {
    const EditorSceneDeleteUndoEntry *previous =
        &s_scene_delete_undo[s_scene_delete_undo_count - 1];
    if (previous->owner_scene != entry.owner_scene ||
        previous->expected_mesh_revision != entry.previous_mesh_revision ||
        previous->expected_tree_revision != entry.tree_before->revision ||
        previous->expected_mesh_count != entry.original_mesh_count)
      editor_scene_delete_history_clear();
  }
  while (s_scene_delete_undo_count > s_scene_delete_undo_cursor)
    editor_scene_delete_undo_entry_clear(
        &s_scene_delete_undo[--s_scene_delete_undo_count]);
  if (s_scene_delete_undo_count == EDITOR_SCENE_DELETE_UNDO_CAPACITY) {
    editor_scene_delete_undo_entry_clear(&s_scene_delete_undo[0]);
    memmove(&s_scene_delete_undo[0], &s_scene_delete_undo[1],
            (EDITOR_SCENE_DELETE_UNDO_CAPACITY - 1) *
                sizeof(s_scene_delete_undo[0]));
    --s_scene_delete_undo_count;
    if (s_scene_delete_undo_cursor)
      --s_scene_delete_undo_cursor;
  }
  s_scene_delete_undo[s_scene_delete_undo_count++] = entry;
  s_scene_delete_undo_cursor = s_scene_delete_undo_count;
}

bool editor_scene_delete_undo_available(void) {
  if (!scene || editor.mesh_edit_mode || !s_scene_delete_undo_cursor)
    return false;
  EditorSceneDeleteUndoEntry *entry =
      &s_scene_delete_undo[s_scene_delete_undo_cursor - 1];
  if (entry->owner_scene == scene &&
      entry->expected_mesh_revision == scene->mesh_revision &&
      entry->expected_tree_revision == scene->tree.revision &&
      entry->expected_mesh_count == scene->meshes.count)
    return true;
  editor_scene_delete_history_clear();
  return false;
}

bool editor_scene_delete_undo(void) {
  if (!editor_scene_delete_undo_available() || !scene)
    return false;
  EditorSceneDeleteUndoEntry *entry =
      &s_scene_delete_undo[s_scene_delete_undo_cursor - 1];
  if (entry->mesh_index > scene->meshes.count ||
      !meshes_reserve(&scene->meshes, scene->meshes.count + 1)) {
    message(MSG_ERROR, "Could not restore deleted mesh");
    return false;
  }

  scene_put_mesh(scene, entry->mesh_index, entry->deleted_mesh);
  entry->deleted_mesh = (Mesh){0};
  if (entry->tree_before) {
    scene->tree = *entry->tree_before;
    scene_tree_bump_revision(&scene->tree);
  }
  editor.inspector.selected_mesh_index = entry->selected_mesh_index;
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);

  const uint64_t restored_revision = scene->mesh_revision;
  const uint64_t restored_tree_revision = scene->tree.revision;
  for (size_t i = 0; i + 1 < s_scene_delete_undo_cursor; ++i) {
    EditorSceneDeleteUndoEntry *older = &s_scene_delete_undo[i];
    if (older->owner_scene == scene &&
        older->expected_mesh_revision == entry->previous_mesh_revision) {
      older->expected_mesh_revision = restored_revision;
      older->expected_tree_revision = restored_tree_revision;
      older->expected_mesh_count = scene->meshes.count;
    }
  }
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    if (s_mesh_edit_undo[i].owner_scene == scene &&
        s_mesh_edit_undo[i].expected_mesh_revision ==
            entry->previous_mesh_revision)
      s_mesh_edit_undo[i].expected_mesh_revision = restored_revision;

  editor_scene_delete_undo_entry_clear(entry);
  --s_scene_delete_undo_cursor;
  s_scene_delete_undo_count = s_scene_delete_undo_cursor;
  message(MSG_SUCCESS, "Undid mesh deletion");
  return true;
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
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    if (s_mesh_edit_undo[i].owner_scene != scene ||
        s_mesh_edit_undo[i].expected_mesh_revision != previous_revision) {
      editor_mesh_edit_history_clear();
      break;
    }
  while (s_mesh_edit_undo_count > s_mesh_edit_undo_cursor) {
    EditorMeshEditUndoEntry *entry =
        &s_mesh_edit_undo[--s_mesh_edit_undo_count];
    s_mesh_edit_undo_bytes -= (size_t)entry->vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(entry);
  }
  while (s_mesh_edit_undo_count &&
         (s_mesh_edit_undo_count == EDITOR_MESH_EDIT_UNDO_CAPACITY ||
          s_mesh_edit_undo_bytes >
              EDITOR_MESH_EDIT_UNDO_BYTE_CAP - snapshot_bytes)) {
    s_mesh_edit_undo_bytes -=
        (size_t)s_mesh_edit_undo[0].vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(&s_mesh_edit_undo[0]);
    memmove(&s_mesh_edit_undo[0], &s_mesh_edit_undo[1],
            (s_mesh_edit_undo_count - 1) * sizeof(s_mesh_edit_undo[0]));
    --s_mesh_edit_undo_count;
    if (s_mesh_edit_undo_cursor)
      --s_mesh_edit_undo_cursor;
  }
  s_mesh_edit_undo[s_mesh_edit_undo_count++] =
      (EditorMeshEditUndoEntry){.owner_scene = scene,
                                .mesh_index = mesh_index,
                                .vertex_count = vertex_count,
                                .expected_mesh_revision = scene->mesh_revision,
                                .alternate_vertices = before};
  s_mesh_edit_undo_bytes += snapshot_bytes;
  s_mesh_edit_undo_cursor = s_mesh_edit_undo_count;
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    s_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
}

static void editor_mesh_edit_history_push_topology(
    int mesh_index, uint64_t previous_revision,
    EditorMeshGeometrySnapshot *geometry_before) {
  if (!scene || !geometry_before)
    return;
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    if (s_mesh_edit_undo[i].owner_scene != scene ||
        s_mesh_edit_undo[i].expected_mesh_revision != previous_revision) {
      editor_mesh_edit_history_clear();
      break;
    }
  while (s_mesh_edit_undo_count > s_mesh_edit_undo_cursor) {
    EditorMeshEditUndoEntry *entry =
        &s_mesh_edit_undo[--s_mesh_edit_undo_count];
    s_mesh_edit_undo_bytes -= (size_t)entry->vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(entry);
  }
  if (s_mesh_edit_undo_count == EDITOR_MESH_EDIT_UNDO_CAPACITY) {
    s_mesh_edit_undo_bytes -=
        (size_t)s_mesh_edit_undo[0].vertex_count * sizeof(Vertex);
    editor_mesh_edit_undo_entry_clear(&s_mesh_edit_undo[0]);
    memmove(&s_mesh_edit_undo[0], &s_mesh_edit_undo[1],
            (EDITOR_MESH_EDIT_UNDO_CAPACITY - 1) * sizeof(s_mesh_edit_undo[0]));
    --s_mesh_edit_undo_count;
    if (s_mesh_edit_undo_cursor)
      --s_mesh_edit_undo_cursor;
  }
  s_mesh_edit_undo[s_mesh_edit_undo_count++] =
      (EditorMeshEditUndoEntry){.owner_scene = scene,
                                .mesh_index = mesh_index,
                                .expected_mesh_revision = scene->mesh_revision,
                                .geometry_before = *geometry_before,
                                .topology_change = true};
  *geometry_before = (EditorMeshGeometrySnapshot){0};
  s_mesh_edit_undo_cursor = s_mesh_edit_undo_count;
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    s_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
}
AdjustPrimitiveState adjust_state = {0};
int g_selected_sdf_index = -1;

// UI Input State
static double s_ui_mx = 0.0;
static double s_ui_my = 0.0;
static bool s_ui_mdown = false;
static bool s_ui_mclicked = false;
static void *s_ui_active_id = NULL;
static float s_ui_drag_start_x = 0.0f;
static float s_ui_drag_start_y = 0.0f;
static float s_ui_drag_start_val = 0.0f;

static ColorPickerState s_color_picker;
static int32_t s_icon_lock = -1;
static int32_t s_icon_mesh = -1;
static int32_t s_icon_world = -1;
static int32_t s_icon_visible = -1;
static int32_t s_icon_hidden = -1;
static int32_t s_icon_bone = -1;
static int32_t s_icon_skeleton = -1;
static int32_t s_icon_group = -1;
static int32_t s_icon_material = -1;
static int32_t s_icon_sdf = -1;
static int32_t s_icon_col_cube = -1;
static int32_t s_icon_col_sphere = -1;
static int32_t s_icon_col_capsule = -1;
static int32_t s_icon_camera = -1;
/* Renderer-side projection of Monad's persistent inspector mode. */
static bool s_inspector_show_skeleton_only = false;
static bool s_inspector_show_material_only = false;
static bool s_inspector_show_collider_only = false;

static bool editor_set_inspector_mode(const char *subject) {
  ObsMonadInspectorMode mode;
  if (!obs_monad_live_editor_inspector_mode(subject, &mode))
    return false;
  s_inspector_show_skeleton_only = mode == OBS_MONAD_INSPECTOR_MODE_SKELETON;
  s_inspector_show_collider_only = mode == OBS_MONAD_INSPECTOR_MODE_COLLIDER;
  s_inspector_show_material_only = mode == OBS_MONAD_INSPECTOR_MODE_MATERIAL;
  return true;
}

static float s_ui_dt = 0.0f;

// --- Grab Workflow State ---
static bool s_grab_active = false;
static bool s_grab_just_finished = false;
static bool s_grab_restore_selection_on_cancel;
static bool s_grab_select_mesh_on_confirm;
static int s_grab_previous_selection = -1;
static bool s_grab_cursor_moved;
static bool s_grab_exact_axis_pending;
static bool s_grab_exact_axis_apply;
static float s_grab_exact_axis_value;
static int s_transform_mode = 0; // 0=Translate, 1=Rotate
static float s_grab_snap_step_m = 0.0f;
static double s_rot_start_angle = 0.0;
static int s_grab_axis = 0; // 0=View, 1=X, 2=Y, 3=Z
static bool s_grab_custom_axis_active;
static vec3 s_grab_custom_axis;
static float s_grab_start_mx = 0.0f;
static float s_grab_start_my = 0.0f;
static vec3 s_grab_pivot;
static mat4 s_grab_initial_local;
static mat4 s_grab_initial_model;
static mat4 s_grab_initial_bone_override;
static mat4 s_grab_initial_root_local;
static bool s_grab_is_bone = false;
static OmdlSceneGraph *s_grab_osg = NULL;
static int32_t s_grab_bnode_idx = -1;
static int s_grab_local_j = -1;
static int s_grab_mesh_index = -1;
typedef struct {
  int mesh_index;
  mat4 initial_model;
  mat4 initial_local;
  mat4 initial_root;
} EditorGroupGrabMember;
static EditorGroupGrabMember s_group_grab_members[SCENE_TREE_MAX_NODES];
static int s_group_grab_member_count;
static bool s_group_grab_active;
static KeyChordMap s_grab_keymap;
static KeyChordMap s_editor_frame_keymap;
static KeyChordMap s_image_editor_keymap;

static void panel_get_rect(Panel *p, float *out_x, float *out_y, float *out_w,
                           float *out_h);

// Returns the GLTFInstance that owns mesh index mi, or NULL if none.
static GLTFInstance *find_gltf_instance_for_mesh(int mi) {
  for (size_t i = 0; i < scene->gltf_instance_count; i++) {
    GLTFInstance *inst = &scene->gltf_instances[i];
    if (mi >= (int)inst->mesh_start_index &&
        mi < (int)(inst->mesh_start_index + inst->mesh_count))
      return inst;
  }
  return NULL;
}

// Initialize deeply offscreen so the first pop springs in naturally
static EditorMessage s_message = {.x = 20.0f, .y = -200.0f};

void message(MessageType type, const char *text) {
  strncpy(s_message.text, text, sizeof(s_message.text) - 1);
  s_message.text[sizeof(s_message.text) - 1] = '\0';
  s_message.type = type;
  s_message.timer = 3.0f; // Stay on screen for 3 seconds
  s_message.active = true;
  s_message.copied_feedback_timer = 0.0f;

  // If it was completely offscreen, snap it to the bottom to prepare for a
  // fresh spring bounce
  if (s_message.y < -100.0f) {
    s_message.x = 20.0f;
    s_message.y = -100.0f;
    s_message.vel_x = 0.0f;
    s_message.vel_y = 0.0f;
  }
}

static void editor_mesh_edit_release(void) {
  free(s_mesh_edit.vertices);
  free(s_mesh_edit.indices);
  free(s_mesh_edit.meshlets);
  free(s_mesh_edit.meshlet_vertices);
  free(s_mesh_edit.meshlet_triangles);
  free(s_mesh_edit.meshlet_bounds);
  free(s_mesh_edit.selection);
  free(s_mesh_edit.selected_vertices);
  free(s_mesh_edit.edges);
  free(s_mesh_edit.face_edges);
  free(s_mesh_edit.loose_edges);
  free(s_mesh_edit.edge_selection);
  free(s_mesh_edit.face_selection);
  free(s_mesh_edit.move_start);
  free(s_mesh_edit.normal_sums);
  free(s_mesh_edit.tangent_sums);
  free(s_mesh_edit.bitangent_sums);
  megaBufferUpdateStagingDestroy(&context, &s_mesh_edit.upload);
  s_mesh_edit = (EditorMeshEditState){.mesh_index = -1};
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
  s_mesh_edit = (EditorMeshEditState){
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
    if (s_mesh_edit.moving)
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

static void editor_mesh_edit_refresh_selected_vertices(void);

static void editor_mesh_edit_set_selection_mode(uint8_t mode) {
  if (!editor.mesh_edit_mode || mode > 2)
    return;
  const uint8_t old_mode = editor.mesh_edit_selection_mode;
  if (old_mode == mode)
    return;
  editor_mesh_edit_refresh_selected_vertices();
  if (mode == 0) {
    memset(s_mesh_edit.selection, 0,
           s_mesh_edit.vertex_count * sizeof(*s_mesh_edit.selection));
    if (old_mode == 2) {
      for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
        if (s_mesh_edit.face_selection[face])
          for (uint32_t k = 0; k < 3; ++k)
            s_mesh_edit.selection[s_mesh_edit.indices[face * 3 + k]] = 1;
    } else {
      memcpy(s_mesh_edit.selection, s_mesh_edit.selected_vertices,
             s_mesh_edit.vertex_count * sizeof(*s_mesh_edit.selection));
    }
  } else if (mode == 1) {
    memset(s_mesh_edit.edge_selection, 0,
           s_mesh_edit.edge_count * sizeof(*s_mesh_edit.edge_selection));
    if (old_mode == 2) {
      for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
        if (s_mesh_edit.face_selection[face])
          for (uint32_t edge = 0; edge < 3; ++edge)
            s_mesh_edit
                .edge_selection[s_mesh_edit.face_edges[face * 3 + edge]] = 1;
    } else {
      for (uint32_t edge = 0; edge < s_mesh_edit.edge_count; ++edge)
        s_mesh_edit.edge_selection[edge] =
            s_mesh_edit.selected_vertices[s_mesh_edit.edges[edge * 2]] &&
            s_mesh_edit.selected_vertices[s_mesh_edit.edges[edge * 2 + 1]];
    }
  } else {
    memset(s_mesh_edit.face_selection, 0,
           s_mesh_edit.face_count * sizeof(*s_mesh_edit.face_selection));
    if (old_mode == 1) {
      for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
        s_mesh_edit.face_selection[face] =
            s_mesh_edit.edge_selection[s_mesh_edit.face_edges[face * 3]] &&
            s_mesh_edit.edge_selection[s_mesh_edit.face_edges[face * 3 + 1]] &&
            s_mesh_edit.edge_selection[s_mesh_edit.face_edges[face * 3 + 2]];
    } else {
      for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
        s_mesh_edit.face_selection[face] =
            s_mesh_edit.selected_vertices[s_mesh_edit.indices[face * 3]] &&
            s_mesh_edit.selected_vertices[s_mesh_edit.indices[face * 3 + 1]] &&
            s_mesh_edit.selected_vertices[s_mesh_edit.indices[face * 3 + 2]];
    }
  }
  editor.mesh_edit_selection_mode = mode;
  const uint8_t *new_selection = mode == 0   ? s_mesh_edit.selection
                                 : mode == 1 ? s_mesh_edit.edge_selection
                                             : s_mesh_edit.face_selection;
  const uint32_t new_count = mode == 0   ? s_mesh_edit.vertex_count
                             : mode == 1 ? s_mesh_edit.edge_count
                                         : s_mesh_edit.face_count;
  s_mesh_edit.active_element = -1;
  for (uint32_t i = 0; i < new_count; ++i)
    if (new_selection[i]) {
      s_mesh_edit.active_element = (int)i;
      break;
    }
  editor_mesh_edit_refresh_selected_vertices();
  static const char *const labels[] = {"Vertex Select", "Edge Select",
                                       "Face Select"};
  message(MSG_INFO, labels[mode]);
}

static void editor_mesh_edit_refresh_selected_vertices(void) {
  memset(s_mesh_edit.selected_vertices, 0,
         s_mesh_edit.vertex_count * sizeof(*s_mesh_edit.selected_vertices));
  if (editor.mesh_edit_selection_mode == 0) {
    memcpy(s_mesh_edit.selected_vertices, s_mesh_edit.selection,
           s_mesh_edit.vertex_count * sizeof(*s_mesh_edit.selection));
  } else if (editor.mesh_edit_selection_mode == 1) {
    for (uint32_t edge = 0; edge < s_mesh_edit.edge_count; ++edge)
      if (s_mesh_edit.edge_selection[edge]) {
        s_mesh_edit.selected_vertices[s_mesh_edit.edges[edge * 2]] = 1;
        s_mesh_edit.selected_vertices[s_mesh_edit.edges[edge * 2 + 1]] = 1;
      }
  } else {
    for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
      if (s_mesh_edit.face_selection[face])
        for (uint32_t k = 0; k < 3; ++k)
          s_mesh_edit.selected_vertices[s_mesh_edit.indices[face * 3 + k]] = 1;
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
      editor.mesh_edit_selection_mode == 0   ? s_mesh_edit.selection
      : editor.mesh_edit_selection_mode == 1 ? s_mesh_edit.edge_selection
                                             : s_mesh_edit.face_selection;
  const uint32_t count =
      editor.mesh_edit_selection_mode == 0   ? s_mesh_edit.vertex_count
      : editor.mesh_edit_selection_mode == 1 ? s_mesh_edit.edge_count
                                             : s_mesh_edit.face_count;
  uint32_t selected = 0;
  for (uint32_t i = 0; i < count; ++i)
    selected += selection && selection[i] != 0;
  return selected;
}

static bool world_to_screen(vec3 world, vec2 out_screen);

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
  if (!scene || s_mesh_edit.mesh_index < 0 ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[s_mesh_edit.mesh_index];
  if (recompute_normals &&
      !editor_mesh_recompute_basis(
          s_mesh_edit.vertices, s_mesh_edit.vertex_count, s_mesh_edit.indices,
          s_mesh_edit.index_count, s_mesh_edit.normal_sums,
          s_mesh_edit.tangent_sums, s_mesh_edit.bitangent_sums,
          s_mesh_edit.moving ? s_mesh_edit.move_start : NULL))
    return false;
  glm_vec3_copy(s_mesh_edit.vertices[0].pos, mesh->aabbMin);
  glm_vec3_copy(s_mesh_edit.vertices[0].pos, mesh->aabbMax);
  for (uint32_t i = 0; i < s_mesh_edit.vertex_count; ++i) {
    for (int axis = 0; axis < 3; ++axis) {
      if (s_mesh_edit.vertices[i].pos[axis] < mesh->aabbMin[axis])
        mesh->aabbMin[axis] = s_mesh_edit.vertices[i].pos[axis];
      if (s_mesh_edit.vertices[i].pos[axis] > mesh->aabbMax[axis])
        mesh->aabbMax[axis] = s_mesh_edit.vertices[i].pos[axis];
    }
  }
  for (uint32_t i = 0; i < mesh->meshletCount; ++i) {
    const Meshlet *meshlet = &s_mesh_edit.meshlets[i];
    const uint64_t v_end =
        (uint64_t)meshlet->vertex_offset + meshlet->vertex_count;
    const uint64_t t_end = (uint64_t)meshlet->triangle_offset +
                           ((uint64_t)meshlet->triangle_count * 3);
    if (v_end > s_mesh_edit.meshlet_vertex_count ||
        t_end > s_mesh_edit.meshlet_triangle_bytes)
      return false;
    const struct meshopt_Bounds bounds = meshopt_computeMeshletBounds(
        &s_mesh_edit.meshlet_vertices[meshlet->vertex_offset],
        &s_mesh_edit.meshlet_triangles[meshlet->triangle_offset],
        meshlet->triangle_count, &s_mesh_edit.vertices[0].pos[0],
        s_mesh_edit.vertex_count, sizeof(Vertex));
    MeshletBounds *target = &s_mesh_edit.meshlet_bounds[i];
    memcpy(target->center, bounds.center, sizeof(target->center));
    target->radius = bounds.radius;
    memcpy(target->cone_apex, bounds.cone_apex, sizeof(target->cone_apex));
    memcpy(target->cone_axis, bounds.cone_axis, sizeof(target->cone_axis));
    target->cone_cutoff = bounds.cone_cutoff;
  }
  if (!megaBufferWriteRangeStaged(
          &context, &s_mesh_edit.upload, context.megaVertexBuffer,
          (VkDeviceSize)mesh->megaBaseVertex * sizeof(Vertex),
          (VkDeviceSize)s_mesh_edit.vertex_count * sizeof(Vertex),
          s_mesh_edit.vertices))
    return false;
  if (mesh->meshletCount &&
      !megaBufferWriteRangeStaged(
          &context, &s_mesh_edit.upload, megaMeshletBoundsBuffer,
          (VkDeviceSize)mesh->megaBaseMeshlet * sizeof(MeshletBounds),
          (VkDeviceSize)mesh->meshletCount * sizeof(MeshletBounds),
          s_mesh_edit.meshlet_bounds))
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

EditorMeshEditUndoResult editor_mesh_edit_undo(void) {
  if (s_mesh_edit_undo_cursor == 0)
    return EDITOR_MESH_EDIT_UNDO_NONE;
  if (editor.mesh_edit_mode || s_mesh_edit.moving || !scene) {
    message(MSG_WARNING, "Finish or exit Edit Mode before undoing mesh edits");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }
  EditorMeshEditUndoEntry *entry =
      &s_mesh_edit_undo[s_mesh_edit_undo_cursor - 1];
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
    s_mesh_edit_undo_count = s_mesh_edit_undo_cursor;
    for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
      s_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
    editor_mesh_edit_undo_entry_clear(entry);
    message(MSG_SUCCESS, "Undid mesh extrusion");
    return EDITOR_MESH_EDIT_UNDO_OK;
  }
  if (!editor_mesh_edit_load(entry->mesh_index) ||
      s_mesh_edit.vertex_count != entry->vertex_count ||
      !entry->alternate_vertices) {
    editor_mesh_edit_release();
    message(MSG_ERROR, "Could not prepare mesh edit undo");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }

  Vertex *current_vertices = s_mesh_edit.vertices;
  s_mesh_edit.vertices = entry->alternate_vertices;
  if (!editor_mesh_edit_recompute_and_upload(false)) {
    s_mesh_edit.vertices = current_vertices;
    editor_mesh_edit_release();
    message(MSG_ERROR, "Could not restore mesh geometry for undo");
    return EDITOR_MESH_EDIT_UNDO_REFUSED;
  }
  entry->alternate_vertices = current_vertices;
  scene_bump_mesh_revision(scene);
  --s_mesh_edit_undo_cursor;
  for (size_t i = 0; i < s_mesh_edit_undo_count; ++i)
    s_mesh_edit_undo[i].expected_mesh_revision = scene->mesh_revision;
  editor_mesh_edit_release();
  message(MSG_INFO, "Undid mesh vertex edit");
  return EDITOR_MESH_EDIT_UNDO_OK;
}

static bool editor_mesh_edit_transform_begin(int mode) {
  if (!editor.mesh_edit_mode || s_grab_active)
    return false;
  if (!scene || scene != s_mesh_edit.owner_scene ||
      s_mesh_edit.mesh_index < 0 ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count ||
      scene->mesh_revision != s_mesh_edit.owner_mesh_revision ||
      !s_mesh_edit.vertices || !s_mesh_edit.selected_vertices ||
      !s_mesh_edit.vertex_count) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
    message(MSG_WARNING, "Edit Mode closed because its mesh changed");
    return false;
  }
  uint32_t selected_count = 0;
  for (uint32_t i = 0; i < s_mesh_edit.vertex_count; ++i)
    selected_count += s_mesh_edit.selected_vertices[i] != 0;
  if (!selected_count) {
    message(MSG_WARNING,
            "Select vertices, edges, or faces before transforming");
    return false;
  }
  if (!s_mesh_edit.move_start) {
    /* A committed transform transfers its snapshot into undo history. */
    s_mesh_edit.move_start =
        malloc((size_t)s_mesh_edit.vertex_count * sizeof(Vertex));
    if (!s_mesh_edit.move_start) {
      message(MSG_ERROR, "Could not allocate mesh transform snapshot");
      return false;
    }
  }
  memcpy(s_mesh_edit.move_start, s_mesh_edit.vertices,
         (size_t)s_mesh_edit.vertex_count * sizeof(Vertex));
  Mesh *mesh = &scene->meshes.items[s_mesh_edit.mesh_index];
  vec3 pivot_local = {0.0f, 0.0f, 0.0f};
  for (uint32_t i = 0; i < s_mesh_edit.vertex_count; ++i)
    if (s_mesh_edit.selected_vertices[i])
      glm_vec3_add(pivot_local, s_mesh_edit.vertices[i].pos, pivot_local);
  glm_vec3_scale(pivot_local, 1.0f / selected_count, pivot_local);
  vec4 pivot4 = {pivot_local[0], pivot_local[1], pivot_local[2], 1.0f};
  vec4 world_pivot;
  glm_mat4_mulv(mesh->model, pivot4, world_pivot);
  glm_vec3_copy(world_pivot, s_grab_pivot);
  s_mesh_edit.moving = true;
  s_grab_active = true;
  s_grab_mesh_index = s_mesh_edit.mesh_index;
  s_transform_mode = mode;
  s_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  s_grab_custom_axis_active = false;
  s_grab_snap_step_m = 0.0f;
  s_grab_cursor_moved = false;
  s_grab_exact_axis_pending = false;
  s_grab_exact_axis_apply = false;
  s_grab_is_bone = false;
  s_grab_start_mx = (float)s_ui_mx;
  s_grab_start_my = (float)s_ui_my;
  if (mode == EDITOR_TRANSFORM_ROTATE) {
    vec2 screen;
    s_rot_start_angle = world_to_screen(s_grab_pivot, screen)
                            ? atan2(s_ui_my - screen[1], s_ui_mx - screen[0])
                            : 0.0f;
  }
  keymap_set_overriding(&s_grab_keymap);
  return true;
}

static void editor_mesh_edit_extrude(void) {
  if (!editor.mesh_edit_mode || s_mesh_edit.moving ||
      s_mesh_edit.mesh_index < 0 || !scene ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count) {
    message(MSG_WARNING, "Extrude is available only in mesh Edit Mode");
    return;
  }
  Mesh *mesh = &scene->meshes.items[s_mesh_edit.mesh_index];
  const uint8_t selection_mode = editor.mesh_edit_selection_mode;
  const uint8_t *active_selection = selection_mode == 0 ? s_mesh_edit.selection
                                    : selection_mode == 1
                                        ? s_mesh_edit.edge_selection
                                        : s_mesh_edit.face_selection;
  const uint32_t active_selection_count =
      selection_mode == 0   ? s_mesh_edit.vertex_count
      : selection_mode == 1 ? s_mesh_edit.edge_count
                            : s_mesh_edit.face_count;
  uint8_t *selection_before = malloc(active_selection_count);
  if (!selection_before) {
    message(MSG_ERROR, "Could not preserve extrusion selection");
    return;
  }
  memcpy(selection_before, active_selection, active_selection_count);
  ObsMeshExtrudeResult result = {0};
  if (!obs_mesh_extrude(
          s_mesh_edit.vertices, s_mesh_edit.vertex_count, s_mesh_edit.indices,
          s_mesh_edit.index_count, s_mesh_edit.edges, s_mesh_edit.edge_count,
          s_mesh_edit.face_edges, s_mesh_edit.selection,
          s_mesh_edit.edge_selection, s_mesh_edit.face_selection,
          editor.mesh_edit_selection_mode, s_mesh_edit.loose_edges,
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

  const int mesh_index = s_mesh_edit.mesh_index;
  const uint8_t mode = selection_mode;
  vec3 local_normal = {0.0f, 0.0f, 0.0f};
  if (mode == 2) {
    for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face) {
      if (!s_mesh_edit.face_selection[face])
        continue;
      const uint32_t a = s_mesh_edit.indices[face * 3];
      const uint32_t b = s_mesh_edit.indices[face * 3 + 1];
      const uint32_t c = s_mesh_edit.indices[face * 3 + 2];
      vec3 ab, ac, normal;
      glm_vec3_sub(s_mesh_edit.vertices[b].pos, s_mesh_edit.vertices[a].pos,
                   ab);
      glm_vec3_sub(s_mesh_edit.vertices[c].pos, s_mesh_edit.vertices[a].pos,
                   ac);
      glm_vec3_cross(ab, ac, normal);
      glm_vec3_add(local_normal, normal, local_normal);
    }
  } else {
    for (uint32_t vertex = 0; vertex < s_mesh_edit.vertex_count; ++vertex)
      if (s_mesh_edit.selected_vertices[vertex])
        glm_vec3_add(local_normal, s_mesh_edit.vertices[vertex].normal,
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
  glm_mat3_mulv(normal_matrix, local_normal, s_grab_custom_axis);
  if (glm_vec3_norm(s_grab_custom_axis) < 1.0e-8f)
    glm_vec3_negate_to(camera.front, s_grab_custom_axis);
  glm_vec3_normalize(s_grab_custom_axis);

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
  free(s_mesh_edit.extrusion_selection);
  s_mesh_edit.extrusion_selection = selection_before;
  s_mesh_edit.extrusion_selection_count = active_selection_count;
  s_mesh_edit.extrusion_selection_mode = selection_mode;
  editor.mesh_edit_selection_mode = mode;
  for (uint32_t vertex = 0; vertex < result.vertex_count; ++vertex)
    if (result.selected_vertices[vertex] && vertex < s_mesh_edit.vertex_count)
      s_mesh_edit.selection[vertex] = 1;
  if (mode == 1) {
    for (uint32_t edge = 0; edge < s_mesh_edit.edge_count; ++edge) {
      const uint32_t a = s_mesh_edit.edges[edge * 2];
      const uint32_t b = s_mesh_edit.edges[edge * 2 + 1];
      s_mesh_edit.edge_selection[edge] =
          result.selected_vertices[a] && result.selected_vertices[b];
    }
  } else if (mode == 2) {
    for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face)
      s_mesh_edit.face_selection[face] =
          result.selected_vertices[s_mesh_edit.indices[face * 3]] &&
          result.selected_vertices[s_mesh_edit.indices[face * 3 + 1]] &&
          result.selected_vertices[s_mesh_edit.indices[face * 3 + 2]];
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
  s_mesh_edit.extruding = true;
  s_mesh_edit_extrusion_before = before;
  s_grab_custom_axis_active = true;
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

static void editor_mesh_edit_transform_finish(bool commit) {
  if (!s_mesh_edit.moving)
    return;
  const bool was_extruding = s_mesh_edit.extruding;
  const int edited_mesh_index = s_mesh_edit.mesh_index;
  if (!commit)
    memcpy(s_mesh_edit.vertices, s_mesh_edit.move_start,
           (size_t)s_mesh_edit.vertex_count * sizeof(Vertex));
  const uint64_t previous_revision = scene ? scene->mesh_revision : 0;
  const bool updated = editor_mesh_edit_recompute_and_upload(commit);
  if (!updated)
    message(MSG_ERROR, "Could not update edited mesh geometry");
  else if (commit)
    scene_bump_mesh_revision(scene);
  if (commit && updated) {
    s_mesh_edit.owner_mesh_revision = scene->mesh_revision;
    if (was_extruding) {
      extern bool scene_topology_dirty;
      scene_topology_dirty = true;
      editor_mesh_edit_history_push_topology(s_mesh_edit.mesh_index,
                                             previous_revision,
                                             &s_mesh_edit_extrusion_before);
      free(s_mesh_edit.move_start);
      s_mesh_edit.extruding = false;
      free(s_mesh_edit.extrusion_selection);
      s_mesh_edit.extrusion_selection = NULL;
      s_mesh_edit.extrusion_selection_count = 0;
    } else {
      /* The pre-edit snapshot becomes the inactive state held by undo history.
       */
      editor_mesh_edit_history_push(s_mesh_edit.move_start,
                                    s_mesh_edit.vertex_count,
                                    s_mesh_edit.mesh_index, previous_revision);
    }
    s_mesh_edit.move_start = NULL;
  }
  s_mesh_edit.moving = false;
  if (!commit && was_extruding) {
    uint8_t *selection_before = s_mesh_edit.extrusion_selection;
    const uint32_t selection_count = s_mesh_edit.extrusion_selection_count;
    const uint8_t selection_mode = s_mesh_edit.extrusion_selection_mode;
    s_mesh_edit.extrusion_selection = NULL;
    s_mesh_edit.extrusion_selection_count = 0;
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
        s_mesh_edit.extrusion_selection = selection_before;
        s_mesh_edit.extrusion_selection_count = selection_count;
        s_mesh_edit.extrusion_selection_mode = selection_mode;
        uint8_t *selection =
            editor.mesh_edit_selection_mode == 0   ? s_mesh_edit.selection
            : editor.mesh_edit_selection_mode == 1 ? s_mesh_edit.edge_selection
                                                   : s_mesh_edit.face_selection;
        const uint32_t count =
            editor.mesh_edit_selection_mode == 0   ? s_mesh_edit.vertex_count
            : editor.mesh_edit_selection_mode == 1 ? s_mesh_edit.edge_count
                                                   : s_mesh_edit.face_count;
        const uint32_t copy_count =
            count < selection_count ? count : selection_count;
        memcpy(selection, selection_before, copy_count);
        s_mesh_edit.active_element = -1;
        for (uint32_t i = 0; i < copy_count; ++i)
          if (selection[i]) {
            s_mesh_edit.active_element = (int)i;
            break;
          }
        editor_mesh_edit_refresh_selected_vertices();
      }
    }
    free(selection_before);
    s_mesh_edit.extrusion_selection = NULL;
    s_mesh_edit.extrusion_selection_count = 0;
    editor_mesh_geometry_snapshot_clear(&s_mesh_edit_extrusion_before);
    markMeshesSSBODirty(&context);
  }
}

static bool editor_mesh_edit_apply_transform(mat4 transform) {
  if (!s_mesh_edit.moving || s_mesh_edit.mesh_index < 0 ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[s_mesh_edit.mesh_index];
  mat4 inverse_model;
  if (fabsf(glm_mat4_det(mesh->model)) < 1.0e-8f)
    return false;
  glm_mat4_inv(mesh->model, inverse_model);
  for (uint32_t i = 0; i < s_mesh_edit.vertex_count; ++i) {
    if (!s_mesh_edit.selected_vertices[i])
      continue;
    vec4 local = {s_mesh_edit.move_start[i].pos[0],
                  s_mesh_edit.move_start[i].pos[1],
                  s_mesh_edit.move_start[i].pos[2], 1.0f};
    vec4 world, transformed_world, transformed_local;
    glm_mat4_mulv(mesh->model, local, world);
    glm_mat4_mulv(transform, world, transformed_world);
    glm_mat4_mulv(inverse_model, transformed_world, transformed_local);
    glm_vec3_copy(transformed_local, s_mesh_edit.vertices[i].pos);
  }
  editor_mesh_edit_refresh_selected_vertices();
  return editor_mesh_edit_recompute_and_upload(true);
}

static bool editor_mesh_edit_project_vertex(uint32_t vertex, vec2 screen,
                                            float *depth) {
  if (vertex >= s_mesh_edit.vertex_count || s_mesh_edit.mesh_index < 0 ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[s_mesh_edit.mesh_index];
  vec4 local = {s_mesh_edit.vertices[vertex].pos[0],
                s_mesh_edit.vertices[vertex].pos[1],
                s_mesh_edit.vertices[vertex].pos[2], 1.0f};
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
    for (uint32_t i = 0; i < s_mesh_edit.vertex_count; ++i) {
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
    for (uint32_t i = 0; i < s_mesh_edit.edge_count; ++i) {
      vec2 a, b;
      float depth_a, depth_b;
      if (!editor_mesh_edit_project_vertex(s_mesh_edit.edges[i * 2], a,
                                           &depth_a) ||
          !editor_mesh_edit_project_vertex(s_mesh_edit.edges[i * 2 + 1], b,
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
    for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face) {
      vec2 a, b, c;
      float da, db, dc;
      if (!editor_mesh_edit_project_vertex(s_mesh_edit.indices[face * 3], a,
                                           &da) ||
          !editor_mesh_edit_project_vertex(s_mesh_edit.indices[face * 3 + 1], b,
                                           &db) ||
          !editor_mesh_edit_project_vertex(s_mesh_edit.indices[face * 3 + 2], c,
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

static void editor_mesh_edit_select_at(double x, double y, bool shift) {
  if (!editor.mesh_edit_mode || s_mesh_edit.mesh_index < 0)
    return;
  const int picked = editor_mesh_edit_pick(x, y);
  uint8_t *active = editor.mesh_edit_selection_mode == 0 ? s_mesh_edit.selection
                    : editor.mesh_edit_selection_mode == 1
                        ? s_mesh_edit.edge_selection
                        : s_mesh_edit.face_selection;
  const uint32_t count =
      editor.mesh_edit_selection_mode == 0   ? s_mesh_edit.vertex_count
      : editor.mesh_edit_selection_mode == 1 ? s_mesh_edit.edge_count
                                             : s_mesh_edit.face_count;
  if (!shift)
    memset(active, 0, count * sizeof(*active));
  if (picked >= 0 && (uint32_t)picked < count) {
    if (shift) {
      active[picked] = !active[picked];
      s_mesh_edit.active_element = active[picked] ? picked : -1;
    } else {
      active[picked] = 1;
      s_mesh_edit.active_element = picked;
    }
  } else if (!shift) {
    s_mesh_edit.active_element = -1;
  }
  editor_mesh_edit_refresh_selected_vertices();
}

bool editor_assign_texture_at(const char *path, double framebuffer_x,
                              double framebuffer_y) {
  if (!path || !*path || !scene || framebuffer_x < 0.0 || framebuffer_y < 0.0)
    return false;
  const int mesh_index = gizmo_hit_mesh(framebuffer_x, framebuffer_y);
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
    return false;

  const int32_t texture_index = texture_pool_add(&context, path);
  if (texture_index < 0)
    return false;
  Mesh *mesh = &scene->meshes.items[mesh_index];
  mesh->textureIndex = texture_index;
  mesh->texture = texture_pool_get(texture_index);
  markMeshesSSBODirty(&context);
  message(MSG_SUCCESS, "Albedo texture assigned");
  return true;
}

static bool editor_texture_extension_supported(const char *extension) {
  static const char *const extensions[] = {
      ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".hdr", ".exr",
      ".dds", ".psd", ".gif",  ".pic", ".pnm", ".ppm", ".pgm"};
  if (!extension)
    return false;
  for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
    if (strcasecmp(extension, extensions[i]) == 0)
      return true;
  }
  return false;
}

bool editor_drop_texture_file_at(const char *path, double framebuffer_x,
                                 double framebuffer_y) {
  if (!path)
    return false;
  const char *extension = strrchr(path, '.');
  if (!editor_texture_extension_supported(extension))
    return false;
  return editor_assign_texture_at(path, framebuffer_x, framebuffer_y);
}

// --- Image Viewer State ---
typedef struct {
  UIWindow window;
  int32_t tex_idx;
  bool visible;
  char filepath[256];
  char filename[64];
  size_t file_size;
} ImageViewerState;

static ImageViewerState s_image_viewer = {0};
static double s_last_item_click_time = 0.0;
static int s_last_clicked_item = -1;

static double s_bottom_click_time = 0.0;
static float s_bottom_saved_size = 280.0f;
static float s_bottom_anim_t = 1.0f;
static float s_bottom_start_size = 280.0f;
static float s_bottom_target_size = 280.0f;

static bool s_hier_needs_scroll = false;
static bool s_bone_needs_scroll = false;

// --- Drag & Drop State ---
static bool s_file_drag_active = false;
static FileItem *s_file_drag_item = NULL;
static float s_file_drag_start_x = 0.0f;
static float s_file_drag_start_y = 0.0f;
static bool s_file_drag_load_requested = false;
static int s_file_drag_preview_mesh = -1;
static Scene *s_file_drag_preview_scene;
static int32_t s_file_drag_preview_original_texture = -1;
static int32_t s_file_drag_preview_texture = -1;
static char s_file_drag_preview_path[1024];
static bool s_file_drag_preview_load_attempted;
typedef struct EditorAsyncGltfLoad {
  Scene *target;
  ObsAsyncGltf owner;
  uint64_t ticket;
  char *source_path;
  struct EditorAsyncGltfLoad *next;
} EditorAsyncGltfLoad;
static EditorAsyncGltfLoad *s_async_gltf_loads;
typedef struct {
  Mesh values;
  float *morph_weights;
  size_t morph_weight_count;
  MeshBoneOverride *bone_overrides;
  uint32_t bone_override_capacity;
} EditorDuplicateMeshSnapshot;
typedef struct {
  bool active;
  Scene *target;
  bool whole_instance;
  size_t source_mesh_start;
  size_t source_mesh_count;
  int selected_mesh_offset;
  int tree_start;
  mat4 instance_transform;
  OmdlNode *nodes;
  mat4 *local_transforms;
  mat4 *world_transforms;
  vec3 *script_translations;
  size_t node_count;
  EditorDuplicateMeshSnapshot *meshes;
  char group_name[128];
} EditorPendingDuplicate;
static EditorPendingDuplicate s_pending_duplicate;
static bool s_duplicate_placement_active;
static int s_duplicate_mesh_index = -1;
static int s_duplicate_gltf_instance_index = -1;
static int s_duplicate_tree_start;
static int s_duplicate_source_mesh_index = -1;
static int s_duplicate_source_gltf_instance_index = -1;
static bool s_duplicate_source_whole_gltf;

static void editor_restore_file_texture_preview(void) {
  Scene *owner = s_file_drag_preview_scene;
  if (owner && s_file_drag_preview_mesh >= 0 &&
      s_file_drag_preview_mesh < (int)owner->meshes.count) {
    Mesh *mesh = &owner->meshes.items[s_file_drag_preview_mesh];
    if (mesh->textureIndex == s_file_drag_preview_texture) {
      mesh->textureIndex = s_file_drag_preview_original_texture;
      mesh->texture = texture_pool_get(s_file_drag_preview_original_texture);
      markMeshesSSBODirty(&context);
    }
  }
  s_file_drag_preview_scene = NULL;
  s_file_drag_preview_mesh = -1;
  s_file_drag_preview_original_texture = -1;
}

void editor_cancel_texture_preview(void) {
  editor_restore_file_texture_preview();
  s_file_drag_preview_texture = -1;
  s_file_drag_preview_path[0] = '\0';
  s_file_drag_preview_load_attempted = false;
}

bool editor_commit_texture_preview(void) {
  if (!s_file_drag_preview_scene || s_file_drag_preview_mesh < 0 ||
      s_file_drag_preview_mesh >= (int)s_file_drag_preview_scene->meshes.count)
    return false;
  s_file_drag_preview_scene = NULL;
  s_file_drag_preview_mesh = -1;
  s_file_drag_preview_original_texture = -1;
  message(MSG_SUCCESS, "Albedo texture assigned");
  return true;
}

bool editor_preview_texture_at(const char *path, double framebuffer_x,
                               double framebuffer_y) {
  if (!path || !scene) {
    editor_restore_file_texture_preview();
    return false;
  }
  const char *extension = strrchr(path, '.');
  if (!editor_texture_extension_supported(extension)) {
    editor_restore_file_texture_preview();
    return false;
  }
  const int mesh_index = gizmo_hit_mesh(framebuffer_x, framebuffer_y);
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count) {
    editor_restore_file_texture_preview();
    return false;
  }
  if (s_file_drag_preview_scene == scene &&
      s_file_drag_preview_mesh == mesh_index &&
      strcmp(s_file_drag_preview_path, path) == 0)
    return true;
  editor_restore_file_texture_preview();
  if (strcmp(s_file_drag_preview_path, path) != 0) {
    s_file_drag_preview_texture = -1;
    s_file_drag_preview_load_attempted = false;
  }
  if (!s_file_drag_preview_load_attempted) {
    s_file_drag_preview_texture = texture_pool_add(&context, path);
    snprintf(s_file_drag_preview_path, sizeof(s_file_drag_preview_path), "%s",
             path);
    s_file_drag_preview_load_attempted = true;
  }
  if (s_file_drag_preview_texture < 0)
    return false;
  Mesh *mesh = &scene->meshes.items[mesh_index];
  s_file_drag_preview_scene = scene;
  s_file_drag_preview_mesh = mesh_index;
  s_file_drag_preview_original_texture = mesh->textureIndex;
  mesh->textureIndex = s_file_drag_preview_texture;
  mesh->texture = texture_pool_get(s_file_drag_preview_texture);
  markMeshesSSBODirty(&context);
  return true;
}

static bool editor_update_file_texture_preview(double framebuffer_x,
                                               double framebuffer_y) {
  return s_file_drag_item &&
         editor_preview_texture_at(s_file_drag_item->full_path, framebuffer_x,
                                   framebuffer_y);
}

static bool editor_file_drag_pixel(double window_x, double window_y,
                                   ObsViewportPixel *pixel) {
  if (!pixel || window_x < 0.0 || window_y < 0.0 ||
      window_x >= context.drawExtent.width ||
      window_y >= context.drawExtent.height)
    return false;
  if (!context.window) {
    pixel->x = (uint32_t)window_x;
    pixel->y = (uint32_t)window_y;
    return true;
  }
  int window_width = 0, window_height = 0;
  glfwGetWindowSize(context.window, &window_width, &window_height);
  return obs_viewport_cursor_pixel(window_x, window_y, window_width,
                                   window_height, context.drawExtent.width,
                                   context.drawExtent.height, false, pixel);
}

typedef struct EditorAsyncObjLoad {
  Scene *target;
  ObsObjAsync *owner;
  struct EditorAsyncObjLoad *next;
} EditorAsyncObjLoad;
static EditorAsyncObjLoad *s_async_obj_loads;
static bool s_gltf_import_pending;
static char s_gltf_import_path[FILE_MANAGER_MAX_PATH];
static bool s_asset_preview_pending;
static bool s_search_commit_after_asset_preview;
static char s_asset_preview_path[FILE_MANAGER_MAX_PATH];

static bool editor_duplicate_complete_async(void);
static void search_commit(void);
static void search_finish(void);
static void editor_duplicate_cancel_placement(void);
static void editor_duplicate_finish_placement(void);
static void editor_duplicate_snapshot_clear(EditorPendingDuplicate *snapshot);
static void scene_remove_gltf_instance(int gi);

// --- Search & Incremental Caching State ---
static bool s_is_searching = false;
static ObsBuffer s_search_input;
static float s_search_anim_t = 0.0f;

static int s_search_matches[256];
static int s_search_match_count = 0;
static int s_search_current_idx = -1;

static double s_search_last_key_time = 0.0;
static int s_search_prev_match_idx = 0;

static int s_saved_selected_index = -1;
static float s_saved_scroll_y = 0.0f;
static float s_saved_scroll_target = 0.0f;

static KeyChordMap editor_search_keymap;

static void (*s_active_text_input_cb)(uint32_t) = NULL;

bool editor_text_input_is_active(void) {
  return s_active_text_input_cb != NULL;
}

void set_active_text_input(void (*cb)(uint32_t)) {
  s_active_text_input_cb = cb;
}

void editor_process_text_codepoint(uint32_t codepoint) {
  if (s_active_text_input_cb)
    s_active_text_input_cb(codepoint);
}

static char translate_key_to_char(int key, int mods) {
  if (mods & (GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER))
    return 0;
  char c = 0;
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
    c = (mods & GLFW_MOD_SHIFT) ? key : key + 32;
  } else if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) {
    const char shifted_nums[] = ")!@#$%^&*(";
    c = (mods & GLFW_MOD_SHIFT) ? shifted_nums[key - GLFW_KEY_0] : key;
  } else if (key == GLFW_KEY_SPACE) {
    c = ' ';
  } else if (key == GLFW_KEY_MINUS) {
    c = (mods & GLFW_MOD_SHIFT) ? '_' : '-';
  } else if (key == GLFW_KEY_EQUAL) {
    c = (mods & GLFW_MOD_SHIFT) ? '+' : '=';
  } else if (key == GLFW_KEY_LEFT_BRACKET) {
    c = (mods & GLFW_MOD_SHIFT) ? '{' : '[';
  } else if (key == GLFW_KEY_RIGHT_BRACKET) {
    c = (mods & GLFW_MOD_SHIFT) ? '}' : ']';
  } else if (key == GLFW_KEY_BACKSLASH) {
    c = (mods & GLFW_MOD_SHIFT) ? '|' : '\\';
  } else if (key == GLFW_KEY_SEMICOLON) {
    c = (mods & GLFW_MOD_SHIFT) ? ':' : ';';
  } else if (key == GLFW_KEY_APOSTROPHE) {
    c = (mods & GLFW_MOD_SHIFT) ? '"' : '\'';
  } else if (key == GLFW_KEY_COMMA) {
    c = (mods & GLFW_MOD_SHIFT) ? '<' : ',';
  } else if (key == GLFW_KEY_PERIOD) {
    c = (mods & GLFW_MOD_SHIFT) ? '>' : '.';
  } else if (key == GLFW_KEY_SLASH) {
    c = (mods & GLFW_MOD_SHIFT) ? '?' : '/';
  } else if (key == GLFW_KEY_GRAVE_ACCENT) {
    c = (mods & GLFW_MOD_SHIFT) ? '~' : '`';
  }
  return c;
}

bool editor_process_text_input(int key, int action, int mods) {
  if (s_active_text_input_cb) {
    if (action == GLFW_PRESS || action == GLFW_REPEAT) {
      char c = translate_key_to_char(key, mods);
      if (c != 0) {
        s_active_text_input_cb(c);
        return true;
      }
    }
  }
  return false;
}

static TreeViewState s_fs_tree_state;
static TreeViewState s_hier_tree_state;
static TreeViewState s_bone_tree_state;
static TreeViewItem s_hier_items[SCENE_TREE_MAX_NODES];
static int32_t s_hier_selection_nodes[SCENE_TREE_MAX_NODES];
static int s_hier_item_count;
static bool s_selection_box_active;
static vec2 s_selection_box_start;
static vec2 s_selection_box_current;

static void hierarchy_clear_selection(void);
static bool editor_selection_box_clamp_to_viewport(float *x, float *y,
                                                   bool require_inside);
static bool editor_gltf_rebuild_instance_transforms(GLTFInstance *instance);

#define CACHE_MAX_DIRS 16
#define CACHE_MAX_FILES 2048

typedef struct {
  char root[256];
  char paths[CACHE_MAX_FILES][128];
  int count;
} FsCache;

static FsCache s_fs_cache[CACHE_MAX_DIRS];
static int s_fs_cache_count = 0;

static FsCache *find_cached_parent(const char *dir) {
  FsCache *best = NULL;
  size_t max_len = 0;
  size_t dir_len = strlen(dir);
  for (int i = 0; i < s_fs_cache_count; i++) {
    size_t len = strlen(s_fs_cache[i].root);
    if (len > max_len && len < dir_len &&
        strncmp(s_fs_cache[i].root, dir, len) == 0) {
      best = &s_fs_cache[i];
      max_len = len;
    }
  }
  return best;
}

static void populate_cache_recursive(const char *root, FsCache *c,
                                     const char *current_dir) {
  DIR *dir = opendir(current_dir);
  if (!dir)
    return;
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.')
      continue; // skip hidden
    char full[512];
    snprintf(full, sizeof(full), "%s/%s", current_dir, entry->d_name);

    struct stat st;
    if (stat(full, &st) == 0) {
      if (c->count < CACHE_MAX_FILES) {
        const char *rel = full + strlen(root);
        if (rel[0] == '/')
          rel++;
        strncpy(c->paths[c->count], rel, 127);
        c->count++;
      }
      if (S_ISDIR(st.st_mode))
        populate_cache_recursive(root, c, full);
    }
  }
  closedir(dir);
}

/// get_or_build_cache — implementation group
static FsCache *get_or_build_cache(const char *dir, bool force_refresh) {
  if (!force_refresh) {
    for (int i = 0; i < s_fs_cache_count; i++) {
      if (strcmp(s_fs_cache[i].root, dir) == 0)
        return &s_fs_cache[i];
    }
    FsCache *parent = find_cached_parent(dir);
    if (parent && s_fs_cache_count < CACHE_MAX_DIRS) {
      FsCache *c = &s_fs_cache[s_fs_cache_count++];
      strncpy(c->root, dir, sizeof(c->root) - 1);
      c->count = 0;
      const char *prefix = dir + strlen(parent->root);
      if (prefix[0] == '/')
        prefix++;
      size_t prefix_len = strlen(prefix);
      for (int i = 0; i < parent->count; i++) {
        if (strncmp(parent->paths[i], prefix, prefix_len) == 0 &&
            parent->paths[i][prefix_len] == '/') {
          strncpy(c->paths[c->count], parent->paths[i] + prefix_len + 1, 127);
          c->count++;
        }
      }
      return c; // Incremental build successful!
    }
  }
  if (s_fs_cache_count >= CACHE_MAX_DIRS)
    s_fs_cache_count = 0; // Simple eviction
  FsCache *c = &s_fs_cache[s_fs_cache_count++];
  strncpy(c->root, dir, sizeof(c->root) - 1);
  c->count = 0;
  populate_cache_recursive(dir, c, dir);
  return c;
}

static Color lerp_color(Color a, Color b, float t) {
  t = clampf(t, 0.0f, 1.0f);
  return (Color){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                 a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

static void editor_get_safe_area(float *out_min_x, float *out_min_y,
                                 float *out_max_x, float *out_max_y) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;

  float min_x = 5.0f;
  float min_y = 5.0f;
  float max_x = sw - 5.0f;
  float max_y = sh - 5.0f;
  float px, py, pw, ph;

  panel_get_rect(&editor.panels[PANEL_LEFT], &px, &py, &pw, &ph);
  if (px + pw + 5.0f > min_x)
    min_x = px + pw + 5.0f;

  panel_get_rect(&editor.panels[PANEL_RIGHT], &px, &py, &pw, &ph);
  if (px - 5.0f < max_x)
    max_x = px - 5.0f;

  panel_get_rect(&editor.panels[PANEL_BOTTOM], &px, &py, &pw, &ph);
  if (py + ph + 5.0f > min_y)
    min_y = py + ph + 5.0f;

  panel_get_rect(&editor.panels[PANEL_TOP], &px, &py, &pw, &ph);
  if (py - 5.0f < max_y)
    max_y = py - 5.0f;

  *out_min_x = min_x;
  *out_min_y = min_y;
  *out_max_x = max_x;
  *out_max_y = max_y;
}

static void image_viewer_init(ImageViewerState *iv) {
  memset(iv, 0, sizeof(*iv));
  ui_window_init(&iv->window, "Image Viewer");
}

static void image_viewer_open(ImageViewerState *iv, const FileItem *item,
                              float anchor_x, float anchor_y) {
  int32_t tex_idx = texture_pool_add(&context, item->full_path);
  if (tex_idx < 0) {
    message(MSG_ERROR, "Failed to load image");
    return;
  }

  Texture2D *tex = texture_pool_get(tex_idx);
  iv->tex_idx = tex_idx;

  // Cache the exact file metadata for the Inspector
  strncpy(iv->filepath, item->full_path, sizeof(iv->filepath) - 1);
  iv->filepath[sizeof(iv->filepath) - 1] = '\0';
  strncpy(iv->filename, item->name, sizeof(iv->filename) - 1);
  iv->filename[sizeof(iv->filename) - 1] = '\0';
  iv->file_size = item->size_bytes;

  strncpy(iv->window.title, iv->filename, sizeof(iv->window.title) - 1);
  iv->window.title[sizeof(iv->window.title) - 1] = '\0';

  float min_x, min_y, max_x, max_y;
  editor_get_safe_area(&min_x, &min_y, &max_x, &max_y);

  // Restrict popup to 90% of the available safe workspace area
  float safe_w = (max_x - min_x) * 0.9f;
  float safe_h = (max_y - min_y) * 0.9f;
  float cw = (float)tex->width;
  float ch = (float)tex->height;

  if (cw > safe_w || ch > safe_h) {
    float scale = fminf(safe_w / cw, safe_h / ch);
    cw *= scale;
    ch *= scale;
  }

  ui_window_open(&iv->window, anchor_x, anchor_y, cw, ch, min_x, min_y, max_x,
                 max_y);
  iv->visible = true;
}

static void image_viewer_update(ImageViewerState *iv, float dt, double mx,
                                double my) {
  iv->visible = iv->window.visible;
  if (!iv->visible)
    return;

  // Pump the dynamic safe bounds into the UI engine every single frame!
  float min_x, min_y, max_x, max_y;
  editor_get_safe_area(&min_x, &min_y, &max_x, &max_y);
  iv->window.bound_min_x = min_x;
  iv->window.bound_min_y = min_y;
  iv->window.bound_max_x = max_x;
  iv->window.bound_max_y = max_y;

  ui_window_update(&iv->window, dt, mx, my);
}

static void image_viewer_render(ImageViewerState *iv, Font *font) {
  if (!ui_window_begin_render(&iv->window))
    return;
  ui_window_render_chrome(&iv->window, font);

  Texture2D *tex = texture_pool_get(iv->tex_idx);
  if (tex && tex->loaded) {
    float cx = ui_window_content_x(&iv->window);
    float cy = ui_window_content_y(&iv->window);
    float cw = iv->window.content_w;
    float ch = iv->window.content_h;
    vec4 radii = {4.0f, 4.0f, 4.0f, 4.0f};

    // Draw a dark background directly behind the image, then the image, then a
    // thin inner border
    ui_draw_quad(&iv->window, cx, cy, cw, ch, radii, 0.0f, (Color){0, 0, 0, 0},
                 (Color){0.05f, 0.05f, 0.05f, 1.0f});
    ui_draw_texture(&iv->window, cx, cy, cw, ch, tex,
                    (Color){1.0f, 1.0f, 1.0f, 1.0f});

    Color border = {CT.bg_alt.r, CT.bg_alt.g, CT.bg_alt.b, 0.6f};
    ui_draw_quad(&iv->window, cx, cy, cw, ch, radii, 1.5f, border,
                 (Color){0, 0, 0, 0});
  }
  ui_window_end_render(&iv->window);
}

static void on_color_picked(float r, float g, float b, float a, void *user) {
  (void)user;
  if (scene != s_color_picker_scene || !scene)
    return;
  if (s_color_picker_targets_sdf) {
    if (scene->sdf_lifetime_epoch == s_color_picker_scene_epoch &&
        s_color_picker_object_index >= 0 &&
        s_color_picker_object_index < (int)scene->sdf_count) {
      SdfPrimitive *sdf = &scene->sdfs[s_color_picker_object_index];
      sdf->color[0] = r;
      sdf->color[1] = g;
      sdf->color[2] = b;
      sdf->color[3] = a;
      flushSdfSSBO();
    }
  } else if (s_color_picker_object_index >= 0 &&
             scene->mesh_revision == s_color_picker_scene_epoch &&
             s_color_picker_object_index < (int)scene->meshes.count) {
    Mesh *mesh = &scene->meshes.items[s_color_picker_object_index];
    mesh->baseColorFactor[0] = r;
    mesh->baseColorFactor[1] = g;
    mesh->baseColorFactor[2] = b;
    mesh->baseColorFactor[3] = a;
    markMeshesSSBODirty(&context);
  }
}

static inline bool ui_hovered(float x, float y, float w, float h) {
  return s_ui_mx >= x && s_ui_mx <= x + w && s_ui_my >= y && s_ui_my <= y + h;
}

// Expands all ancestor SceneTree nodes for a given mesh index so it is visible
// in the hierarchy.
static void scene_tree_expand_to_mesh(int mesh_index) {
  for (int i = 0; i < scene->tree.count; i++) {
    if (scene->tree.nodes[i].mesh_index == mesh_index) {
      int p = scene->tree.nodes[i].parent;
      while (p >= 0) {
        scene->tree.nodes[p].expanded = true;
        p = scene->tree.nodes[p].parent;
      }
      break;
    }
  }
  s_hier_needs_scroll = true;
}

static bool editor_wants_mouse_internal(bool include_message_hover,
                                        bool include_grab_guard) {
  if (include_grab_guard && (s_grab_active || s_grab_just_finished))
    return true;
  if (add_menu_is_open())
    return true; // Modal interception

  if (adjust_state.active) {
    float ax = 20.0f;
    float ay = 20.0f;
    float aw = 340.0f;
    float ah = 360.0f;
    if (s_ui_mx >= ax && s_ui_mx <= ax + aw && s_ui_my >= ay &&
        s_ui_my <= ay + ah)
      return true;
  }

  float sh = (float)context.drawExtent.height;
  double raw_y = sh - s_ui_my;
  if (s_image_viewer.visible &&
      ui_window_wants_mouse(&s_image_viewer.window, s_ui_mx, raw_y))
    return true;
  if (s_color_picker.visible &&
      colorpicker_wants_mouse(&s_color_picker, s_ui_mx, raw_y))
    return true;
  if (text_editor_wants_mouse(s_ui_mx, s_ui_my))
    return true;
  if (obs_repl_panel_wants_mouse(s_ui_mx, raw_y))
    return true;

  if (editor.font) {
    float h = editor.font->ascent - editor.font->descent + 32.0f;
    if (s_message.active || s_message.y > -(h + 5.0f)) {
      float w = measure_text_width(editor.font, s_message.text, 1.0f) + 32.0f;
      if (include_message_hover && ui_hovered(s_message.x, s_message.y, w, h))
        return true;
      if (s_message.is_dragging)
        return true;
    }
  }

  if (s_ui_active_id != NULL && s_ui_active_id != &s_file_drag_active)
    return true; // Actively dragging UI
  if (editor_toolbar_contains(s_ui_mx, s_ui_my))
    return true;
  for (int i = 0; i < PANEL_COUNT; i++) {
    Panel *p = &editor.panels[i];
    if (p->t < 0.0005f)
      continue;
    float x, y, w, h;
    panel_get_rect(p, &x, &y, &w, &h);
    if (ui_hovered(x, y, w, h))
      return true; // Hovering an open panel
  }
  return false;
}

bool editor_wants_mouse(void) {
  return editor_wants_mouse_internal(true, true);
}

static bool editor_grab_pointer_blocked(void) {
  /* A notification under the pointer is not an active editor widget. Keep
   * blocking an actual notification drag, but let the global g command target
   * the viewport object behind a passive notification. */
  return editor_wants_mouse_internal(false, false);
}

extern void apply_grab_update(void);
static void content_area(Panel *p, float px, float py, float pw, float ph,
                         float *cx, float *cy, float *cw, float *ch);

void editor_mouse_move(double xpos, double ypos) {
  float sh = (float)context.drawExtent.height;
  s_ui_mx = xpos;
  s_ui_my = sh - ypos; // Align with panel Y-up coordinates
  if (s_message.is_dragging && !s_message.moved_since_press) {
    float dx = (float)s_ui_mx - s_message.press_x;
    float dy = (float)s_ui_my - s_message.press_y;
    s_message.moved_since_press = dx * dx + dy * dy > 25.0f;
  }
  if (s_file_drag_active) {
    ObsViewportPixel pixel;
    if (!editor_wants_mouse() && editor_file_drag_pixel(xpos, ypos, &pixel))
      (void)editor_update_file_texture_preview(pixel.x, pixel.y);
    else
      editor_restore_file_texture_preview();
  }

  if (s_grab_active && s_duplicate_placement_active &&
      (fabs((double)s_grab_start_mx - s_ui_mx) > 0.01 ||
       fabs((double)s_grab_start_my - s_ui_my) > 0.01))
    s_grab_cursor_moved = true;

  if (vertico_mouse_move(s_ui_mx, s_ui_my))
    return;

  if (add_menu_is_open()) {
    add_menu_mouse_move(s_ui_mx, s_ui_my);
    return; // Consumed
  }

  // Modal Grab Mouse Interception
  if (s_grab_active) {
    return;
  }

  if (obs_repl_panel_mouse_move(xpos, ypos))
    return;

  if (s_image_viewer.visible) {
    ui_window_mouse_move(&s_image_viewer.window, xpos, ypos);
  }
  if (s_color_picker.visible) {
    colorpicker_mouse_move(&s_color_picker, xpos, ypos);
  }
}

static float s_inspector_scroll, s_inspector_end;

bool editor_scroll(double x, double y, double y_offset) {
  if (!editor.initialized || !editor.font || y_offset == 0.0)
    return false;
  float pixel_x = (float)x;
  float pixel_y = (float)y;
  if (context.window) {
    int ww = 0, wh = 0;
    glfwGetWindowSize(context.window, &ww, &wh);
    ObsViewportPixel pixel;
    if (obs_viewport_cursor_pixel(x, y, ww, wh, context.drawExtent.width,
                                  context.drawExtent.height, false, &pixel)) {
      pixel_x = pixel.x;
      pixel_y = pixel.y;
    }
  }
  float sh = (float)context.drawExtent.height;
  const float mouse_y = sh - pixel_y;
  float px, py, pw, ph, cx, cy, cw, ch;
  Panel *right = &editor.panels[PANEL_RIGHT];
  if (!right->open || right->t < 0.01f)
    return false;
  panel_get_rect(right, &px, &py, &pw, &ph);
  content_area(right, px, py, pw, ph, &cx, &cy, &cw, &ch);
  float split_y = cy + ch * (1.0f - editor.inspector_fs_split);
  if (s_ui_active_id == &editor.inspector_fs_split) {
    editor.fs_anim_t = 1.0f;
    editor.fs_collapsed = false;
    split_y = cy + ch * (1.0f - editor.inspector_fs_split);
  }
  const float fs_height = split_y - cy;
  if (pixel_x >= px && pixel_x <= px + pw && mouse_y > split_y &&
      mouse_y <= py + ph) {
    s_inspector_scroll = fmaxf(0.0f, s_inspector_scroll - (float)y_offset * 48.0f);
    return true; /* the next draw stops it at the end */
  }
  if (pixel_x < cx || pixel_x > cx + cw || mouse_y < cy || mouse_y > split_y ||
      fs_height <= 0.0f)
    return false;
  const float row_height = editor.font->ascent - editor.font->descent + 11.0f;
  const float visible_rows = fmaxf(0.0f, fs_height / row_height);
  float next_scroll = s_fs_tree_state.scroll_y;
  if (!obs_monad_live_editor_filesystem_tree_wheel_scroll(
          s_fs_tree_state.scroll_y, (float)y_offset,
          (float)editor.file_manager.item_count, visible_rows, row_height,
          &next_scroll))
    return false;
  s_fs_tree_state.scroll_y = next_scroll;
  s_fs_tree_state.scroll_target = s_fs_tree_state.scroll_y;
  s_fs_tree_state.scroll_start = s_fs_tree_state.scroll_y;
  s_fs_tree_state.scroll_t = 1.0f;
  return true;
}

static bool editor_async_gltf_request_for_scene(Scene *target,
                                                const char *path) {
  if (!path || !*path || !target)
    return false;
  EditorAsyncGltfLoad *load = s_async_gltf_loads;
  while (load && load->target != target)
    load = load->next;
  if (!load) {
    load = calloc(1, sizeof(*load));
    if (!load)
      return false;
    load->target = target;
    if (!obs_gltf_async_init(&load->owner, target, &context)) {
      free(load);
      return false;
    }
    load->next = s_async_gltf_loads;
    s_async_gltf_loads = load;
  }
  char *source_path = strdup(path);
  if (!source_path)
    return false;
  const uint64_t ticket = obs_gltf_async_request(&load->owner, path);
  if (!ticket) {
    free(source_path);
    return false;
  }
  free(load->source_path);
  load->source_path = source_path;
  load->ticket = ticket;
  return true;
}

bool editor_async_gltf_request(const char *path) {
  return editor_async_gltf_request_for_scene(scene, path);
}

bool editor_async_gltf_shutdown_quiesced(void) {
  EditorAsyncGltfLoad *load = s_async_gltf_loads;
  while (load) {
    EditorAsyncGltfLoad *next = load->next;
    if (!obs_gltf_async_shutdown_quiesced(&load->owner))
      return false;
    free(load->source_path);
    free(load);
    load = next;
  }
  s_async_gltf_loads = NULL;
  return true;
}

static bool editor_async_obj_request_for_scene(Scene *target,
                                               const char *path) {
  if (!path || !*path || !target)
    return false;
  EditorAsyncObjLoad *load = s_async_obj_loads;
  while (load && load->target != target)
    load = load->next;
  bool created = false;
  if (!load) {
    load = calloc(1, sizeof(*load));
    if (!load)
      return false;
    load->owner = obs_obj_async_create();
    if (!load->owner) {
      free(load);
      return false;
    }
    load->target = target;
    load->next = s_async_obj_loads;
    s_async_obj_loads = load;
    created = true;
  }
  if (!obs_obj_async_request(load->owner, target, path,
                             (vec4){1.0f, 1.0f, 1.0f, 1.0f})) {
    if (created) {
      s_async_obj_loads = load->next;
      obs_obj_async_destroy(load->owner);
      free(load);
    }
    return false;
  }
  return true;
}

bool editor_async_obj_request(const char *path) {
  return editor_async_obj_request_for_scene(scene, path);
}

bool editor_async_obj_shutdown_quiesced(void) {
  EditorAsyncObjLoad *load = s_async_obj_loads;
  while (load) {
    EditorAsyncObjLoad *next = load->next;
    obs_obj_async_destroy(load->owner);
    free(load);
    load = next;
  }
  s_async_obj_loads = NULL;
  return true;
}

static void editor_async_gltf_poll(void) {
  for (EditorAsyncGltfLoad *load = s_async_gltf_loads; load;
       load = load->next) {
    if (!load->ticket)
      continue;
    ObsGltfAsyncStatus status =
        obs_gltf_async_poll(&load->owner, load->ticket);
    if (status == OBS_GLTF_ASYNC_NEEDS_COOK) {
      ObsSceneBuffer *buffer = obs_scene_buffer_for_scene(load->target);
      ObsSceneBufferScope scope = {0};
      if (buffer && load->source_path &&
          obs_scene_buffer_scope_enter(buffer, &scope)) {
        // The worker has joined without publishing. Cook on the owner thread
        // in the destination buffer, including previews in another frame.
        const bool loaded = load_gltf(load->source_path, load->target);
        obs_scene_buffer_scope_leave(&scope);
        status = loaded ? OBS_GLTF_ASYNC_PUBLISHED : OBS_GLTF_ASYNC_FAILED;
      }
    }
    if (status == OBS_GLTF_ASYNC_PUBLISHED) {
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      const bool is_preview =
          preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING;
      const bool is_duplicate = s_pending_duplicate.active &&
                                s_pending_duplicate.target == load->target;
      if (load->target->gltf_instance_count > 0) {
        GLTFInstance *instance =
            &load->target
                 ->gltf_instances[load->target->gltf_instance_count - 1];
        free(instance->source_path);
        instance->source_path =
            load->source_path ? strdup(load->source_path) : NULL;
        if (!is_preview && !is_duplicate && scene == load->target &&
            instance->mesh_count > 0)
          inspector_select_mesh((int)instance->mesh_start_index);
        if (is_preview && instance->mesh_count > 0)
          obs_scene_buffer_store_selection(
              preview_buffer, (int)instance->mesh_start_index, -1, -1);
      }
      if (is_preview) {
        obs_scene_buffer_set_asset_state(preview_buffer, OBS_SCENE_ASSET_READY);
        obs_editor_frames_model_loaded(preview_buffer);
      }
      if (is_duplicate) {
        if (editor_duplicate_complete_async())
          message(MSG_SUCCESS, "Duplicate ready; position and confirm");
        else
          message(MSG_ERROR, "Could not duplicate selected glTF object");
      } else {
        message(MSG_SUCCESS, "glTF loaded asynchronously");
      }
      load->ticket = 0;
    } else if (status == OBS_GLTF_ASYNC_NEEDS_COOK) {
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      if (preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(preview_buffer,
                                         OBS_SCENE_ASSET_FAILED);
      if (s_pending_duplicate.active &&
          s_pending_duplicate.target == load->target)
        editor_duplicate_snapshot_clear(&s_pending_duplicate);
      message(MSG_ERROR,
              "glTF needs unsupported async cooking; scene unchanged");
      const char *reason =
          load->owner.source_plan_error == OBS_GLTF_PLAN_OK
              ? "This asset needs the synchronous cook path; async preview "
                "does not run it."
              : obs_gltf_plan_error_name(load->owner.source_plan_error);
      (void)obs_repl_panel_show_diagnostic(load->source_path, reason);
      load->ticket = 0;
    } else if (status == OBS_GLTF_ASYNC_FAILED ||
               status == OBS_GLTF_ASYNC_CANCELLED ||
               status == OBS_GLTF_ASYNC_QUARANTINED) {
      ObsSceneBuffer *preview_buffer = obs_scene_buffer_for_scene(load->target);
      if (preview_buffer && obs_scene_buffer_asset_state(preview_buffer) ==
                                OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(preview_buffer,
                                         OBS_SCENE_ASSET_FAILED);
      if (s_pending_duplicate.active &&
          s_pending_duplicate.target == load->target)
        editor_duplicate_snapshot_clear(&s_pending_duplicate);
      message(MSG_ERROR, "Asynchronous glTF load failed");
      if (status != OBS_GLTF_ASYNC_CANCELLED) {
        const char *reason =
            load->owner.source_plan_error == OBS_GLTF_PLAN_OK
                ? "Parsing succeeded; asynchronous upload or publication "
                  "failed."
                : obs_gltf_plan_error_name(load->owner.source_plan_error);
        (void)obs_repl_panel_show_diagnostic(load->source_path, reason);
      }
      load->ticket = 0;
    }
  }
}

static void editor_async_obj_poll(void) {
  EditorAsyncObjLoad **link = &s_async_obj_loads;
  while (*link) {
    EditorAsyncObjLoad *load = *link;
    int32_t mesh_index = -1;
    ObsObjAsyncStatus status = obs_obj_async_poll(load->owner, &mesh_index);
    if (status == OBS_OBJ_ASYNC_PENDING) {
      link = &load->next;
      continue;
    }
    ObsSceneBuffer *buffer = obs_scene_buffer_for_scene(load->target);
    if (status == OBS_OBJ_ASYNC_PUBLISHED) {
      if (buffer &&
          obs_scene_buffer_asset_state(buffer) == OBS_SCENE_ASSET_LOADING) {
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_READY);
        obs_scene_buffer_store_selection(buffer, mesh_index, -1, -1);
        if (scene == load->target)
          inspector_select_mesh(mesh_index);
      }
      message(MSG_SUCCESS, "OBJ loaded asynchronously");
    } else {
      if (buffer &&
          obs_scene_buffer_asset_state(buffer) == OBS_SCENE_ASSET_LOADING)
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
      message(MSG_ERROR, "Asynchronous OBJ load failed");
      (void)obs_repl_panel_show_diagnostic(
          obs_scene_buffer_path(buffer),
          "OBJ staging or publication failed; the scene was not updated.");
    }
    *link = load->next;
    obs_obj_async_destroy(load->owner);
    free(load);
  }
}

extern void grab_confirm(void);
extern void grab_cancel(void);

void editor_mouse_button(int button, int action, int mods) {
  float sh = (float)context.drawExtent.height;
  double raw_y = sh - s_ui_my;

  if (editor.mesh_edit_mode && !s_grab_active &&
      button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS &&
      !editor_wants_mouse()) {
    /* Activate the pane under the pointer before edit-mode picking queries
     * its camera and viewport. */
    (void)obs_editor_frame_select_window_at((float)s_ui_mx, (float)s_ui_my);
    editor_mesh_edit_select_at(s_ui_mx, raw_y, (mods & GLFW_MOD_SHIFT) != 0);
    return;
  }

  if (vertico_mouse_button(button, action, s_ui_mx, s_ui_my))
    return;

  if (add_menu_is_open()) {
    if (add_menu_mouse_button(button, action, s_ui_mx, s_ui_my))
      return;
  }

  // Modal Grab Input Interception
  if (s_grab_active) {
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
      grab_confirm();
    } else if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
      grab_cancel();
    }
    return; // Consume all mouse clicks while grabbing
  }

  if (obs_repl_panel_mouse_button(button, action, s_ui_mx, raw_y))
    return;

  // Highest Z-order popup gets first priority
  if (s_image_viewer.visible) {
    if (ui_window_mouse_button(&s_image_viewer.window, button, action, s_ui_mx,
                               raw_y)) {
      return;
    }
  }
  if (s_color_picker.visible) {
    if (colorpicker_mouse_button(&s_color_picker, button, action, s_ui_mx,
                                 raw_y)) {
      return; // Input consumed by the color picker
    }
  }

  if (action == GLFW_PRESS &&
      (button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_MIDDLE))
    (void)obs_editor_frame_select_window_at((float)s_ui_mx, (float)s_ui_my);

  if (adjust_state.active) {
    float ax = 20.0f;
    float ay = 20.0f;
    float aw = 340.0f;
    float ah = 360.0f;
    if (s_ui_mx >= ax && s_ui_mx <= ax + aw && s_ui_my >= ay &&
        s_ui_my <= ay + ah) {
      if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
        s_ui_mdown = true;
        s_ui_mclicked = true;
      } else if (action == GLFW_RELEASE) {
        s_ui_mdown = false;
        s_ui_active_id = NULL;
      }
      return; // Consume input inside panel
    } else if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT) {
      adjust_state.active =
          false; // Dismiss only on left click outside, allowing pan/orbit
    }
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    if (action == GLFW_PRESS) {
      // Check Message Drag
      if (editor.font && (s_message.active || s_message.y > -80.0f)) {
        float w = measure_text_width(editor.font, s_message.text, 1.0f) + 32.0f;
        float h = editor.font->ascent - editor.font->descent + 32.0f;
        if (s_ui_mx >= s_message.x && s_ui_mx <= s_message.x + w &&
            s_ui_my >= s_message.y && s_ui_my <= s_message.y + h) {
          bool dragging = s_message.is_dragging;
          if (!obs_monad_live_editor_message_drag_transition(
                  s_message.is_dragging, true, false, true, &dragging)) {
            fprintf(stderr, "Monad editor-message drag activation failed\n");
            return;
          }
          s_message.is_dragging = dragging;
          s_message.drag_offset_x = (float)s_ui_mx - s_message.x;
          s_message.drag_offset_y = (float)s_ui_my - s_message.y;
          s_message.press_x = (float)s_ui_mx;
          s_message.press_y = (float)s_ui_my;
          s_message.moved_since_press = false;
          s_ui_mdown = true;
          s_ui_mclicked = true;
          return; // Consumed!
        }
      }

      if (editor.panels[PANEL_BOTTOM].open &&
          editor.panels[PANEL_BOTTOM].t > 0.01f) {
        float px, py, pw, ph;
        panel_get_rect(&editor.panels[PANEL_BOTTOM], &px, &py, &pw, &ph);
        float bar_y = py + ph - TEXT_EDITOR_TITLE_H;

        float close_size = 16.0f;
        float close_x = px + pw - 14.0f - close_size;
        bool close_hit = s_ui_mx >= close_x - 8.0f &&
                         s_ui_mx <= close_x + close_size + 8.0f &&
                         s_ui_my >= bar_y &&
                         s_ui_my <= bar_y + TEXT_EDITOR_TITLE_H;

        /* Relaxed bounds so fast or slight-off clicks still capture. */
        float hit_y_min = g_anim_editor.visible ? bar_y : bar_y - 8.0f;
        bool title_hit = s_ui_mx >= px && s_ui_mx <= px + pw &&
                         s_ui_my >= hit_y_min &&
                         s_ui_my <= bar_y + TEXT_EDITOR_TITLE_H + 8.0f;
        bool transport_hit = false;
        if (title_hit && g_anim_editor.visible) {
          float label_w = 0.0f;
          if (g_anim_editor.selected_track >= 0 &&
              g_anim_editor.selected_track < g_anim_editor.track_count)
            label_w = measure_text_width(
                editor.font,
                g_anim_editor.tracks[g_anim_editor.selected_track].name, 1.0f);
          float btn_start = px + 12.0f + label_w + 12.0f;
          float btn_end = btn_start + 64.0f;
          transport_hit = s_ui_mx >= btn_start && s_ui_mx <= btn_end;
        }
        double now = glfwGetTime();
        bool collapsed =
            editor.panels[PANEL_BOTTOM].size <= TEXT_EDITOR_TITLE_H + 2.0f;
        bool double_click = now - s_bottom_click_time < 0.3;
        int title_action = 0;
        if (!obs_monad_live_editor_bottom_panel_title_action(
                close_hit, title_hit, transport_hit, collapsed, double_click,
                &title_action)) {
          fprintf(stderr, "Monad bottom-panel title action policy failed\n");
          title_action = 0;
        }

        if (title_action == 1) {
          if (g_anim_editor.visible) {
            anim_editor_close();
          } else {
            extern void text_editor_close(void);
            text_editor_close();
          }
          s_ui_mdown = true;
          s_ui_mclicked = true;
          return; /* Consumed! */
        }

        if (title_action == 2) {
          s_bottom_start_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_target_size =
              s_bottom_saved_size > TEXT_EDITOR_TITLE_H + 20.0f
                  ? s_bottom_saved_size
                  : 280.0f;
          s_bottom_anim_t = 0.0f;
        } else if (title_action == 3) {
          s_bottom_saved_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_start_size = editor.panels[PANEL_BOTTOM].size;
          s_bottom_target_size = TEXT_EDITOR_TITLE_H;
          s_bottom_anim_t = 0.0f;
        } else if (title_action == 4) {
          s_ui_active_id = &editor.panels[PANEL_BOTTOM].size;
          s_ui_drag_start_y = (float)s_ui_my;
          s_ui_drag_start_val = editor.panels[PANEL_BOTTOM].size;
        }
        if (title_action >= 2 && title_action <= 4) {
          s_bottom_click_time = now;
          s_ui_mdown = true;
          s_ui_mclicked = true;
          return; /* Consumed! */
        }
      }

      if (g_anim_editor.visible &&
          anim_editor_wants_mouse(s_ui_mx, sh - s_ui_my)) {
        anim_editor_mouse_button(button, action, s_ui_mx, sh - s_ui_my);
        return; /* Consumed! */
      }
      if (!g_anim_editor.visible &&
          text_editor_wants_mouse(s_ui_mx, sh - s_ui_my)) {
        text_editor_mouse_button(button, action, s_ui_mx, sh - s_ui_my);
        return; /* Consumed! */
      }

      s_ui_mdown = true;
      s_ui_mclicked = true;
    } else if (action == GLFW_RELEASE) {
      if (s_file_drag_active) {
        s_file_drag_active = false;
        s_ui_active_id = NULL;

        if (!s_file_drag_load_requested && s_file_drag_item) {
          bool over_panel = false;
          for (int i = 0; i < PANEL_COUNT; i++) {
            Panel *p = &editor.panels[i];
            if (p->t < 0.0005f)
              continue;
            float px, py, pw, ph;
            panel_get_rect(p, &px, &py, &pw, &ph);
            if (s_ui_mx >= px && s_ui_mx <= px + pw && s_ui_my >= py &&
                s_ui_my <= py + ph) {
              over_panel = true;
              break;
            }
          }
          if (!over_panel && s_file_drag_item->type == FILE_ITEM_DIR) {
            message(MSG_WARNING, "Cannot load a folder!");
          } else if (!over_panel) {
            const char *ext = strrchr(s_file_drag_item->name, '.');
            const bool texture_file = editor_texture_extension_supported(ext);
            if (texture_file) {
              ObsViewportPixel pixel;
              const bool has_pixel =
                  editor_file_drag_pixel(s_ui_mx, (double)sh - s_ui_my, &pixel);
              if (has_pixel)
                (void)editor_update_file_texture_preview(pixel.x, pixel.y);
              if (s_file_drag_preview_mesh >= 0) {
                (void)editor_commit_texture_preview();
              } else if (!has_pixel ||
                         !editor_drop_texture_file_at(
                             s_file_drag_item->full_path, pixel.x, pixel.y)) {
                message(MSG_WARNING, "Drop an image onto a visible mesh");
              }
            } else if (ext && strcasecmp(ext, ".scn") == 0) {
              if (!obs_editor_frame_open_scene(s_file_drag_item->full_path,
                                               false))
                message(MSG_ERROR, "Could not open dropped scene");
              else {
                s_file_drag_load_requested = true;
                if (s_is_searching)
                  search_finish();
              }
            } else if (!ext || (strcasecmp(ext, ".gltf") != 0 &&
                                strcasecmp(ext, ".glb") != 0 &&
                                strcasecmp(ext, ".obj") != 0)) {
              message(MSG_ERROR, "Unsupported format!");
            }
          }
        }

        editor_cancel_texture_preview();
        s_file_drag_item = NULL;
        s_file_drag_load_requested = false;
      }

      if (s_message.is_dragging) {
        if (!s_message.moved_since_press) {
          setClipboardString(s_message.text);
          s_message.copied_feedback_timer = 1.2f;
        }
        bool dragging = s_message.is_dragging;
        if (!obs_monad_live_editor_message_drag_transition(
                s_message.is_dragging, false, true, false, &dragging)) {
          fprintf(stderr, "Monad editor-message drag release failed\n");
          dragging = false;
        }
        s_message.is_dragging = dragging;
        return; /* Consumed! */
      }

      /* Forward release to clear selection states */
      anim_editor_mouse_button(button, action, s_ui_mx, sh - s_ui_my);
      text_editor_mouse_button(button, action, s_ui_mx, sh - s_ui_my);

      s_ui_mdown = false;
      s_ui_active_id = NULL; /* Release drag */
    }
  }
}

// Animation constants
#define EDITOR_MAX_DT 0.05f     // cap dt to avoid jumps after focus loss
#define EDITOR_ANIM_SPEED 12.0f // how fast t chases target_t

#define PANEL_RADIUS 8.0f // Corner radius of panels
#define TITLE_H 32.0f     // Title-bar height
#define PAD 14.0f         // Inner padding
#define LH_EXTRA 5.0f     // Line height multiplier

/// Panel layout
//
//  Coordinate system: (0,0) bottom-left, Y grows up.
//  Panels slide in from their respective edges.
//
//  eased t=0 → fully off-screen
//  eased t=1 → fully on-screen, flush with the viewport edge
//
/// panel_eased — implementation group
static float panel_eased(Panel *p) {
  EaseFn fn = p->ease_fn ? p->ease_fn : ease_quart_out;
  return fn(clampf(p->t, 0.0f, 1.0f));
}

static void panel_get_rect(Panel *p, float *out_x, float *out_y, float *out_w,
                           float *out_h) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;
  float et = panel_eased(p);

  switch (p->side) {

  case PANEL_BOTTOM: {
    // Centered, width mirrors the Vertico top panel.
    // Slides up from below the screen.
    float h = p->size;
    float w = sw * 0.45f;
    if (g_anim_editor.visible)
      w = (sw * 0.85f) -
          30.0f; // Animation editor gets a slightly less wide panel
    if (w < 450.0f)
      w = 450.0f;
    if (w > sw - 40.0f)
      w = sw - 40.0f;
    *out_x = (sw - w) * 0.5f;
    *out_w = w;
    *out_h = h;
    *out_y = lerpf(-h, 0.0f, et);
    break;
  }

  case PANEL_TOP: {
    float h = p->size;
    float max_w = sw - 40.0f;
    float w = vertico.width;
    if (w < 1.0f)
      w = 640.0f;
    if (w > max_w)
      w = max_w;
    *out_x = (sw - w) * 0.5f; // Centered
    *out_w = w;
    *out_h = h;
    *out_y = vertico.top ? lerpf(sh, sh - h, et) : lerpf(-h, 0.0f, et);
    break;
  }

  case PANEL_RIGHT: {
    // Slides in from the right edge.
    // When t=1: x = sw - size.
    // When t=0: x = sw (completely off-screen right).
    float w = p->size;
    *out_y = 0.0f;
    *out_w = w;
    *out_h = sh;
    *out_x = lerpf(sw, sw - w, et);
    break;
  }

  case PANEL_LEFT: {
    // Slides in from the left edge.
    // When t=1: x = 0.
    // When t=0: x = -size (completely off-screen left).
    float w = p->size;
    *out_y = 0.0f;
    *out_w = w;
    *out_h = sh;
    *out_x = lerpf(-w, 0.0f, et);
    break;
  }

  default:
    *out_x = *out_y = *out_w = *out_h = 0.0f;
    break;
  }
}

/// Panel Chrome

static inline void panel_get_radii(const Panel *panel, vec4 radii) {
  PanelSide side = panel->side;
  if (side == PANEL_TOP && !vertico.top)
    side = PANEL_BOTTOM;
  radii[0] = radii[1] = radii[2] = radii[3] = 0.0f;
  switch (side) {
  case PANEL_BOTTOM:
    radii[0] = radii[1] = PANEL_RADIUS;
    break;
  case PANEL_TOP:
    radii[2] = radii[3] = PANEL_RADIUS;
    break;
  case PANEL_LEFT:
    radii[1] = radii[2] = PANEL_RADIUS;
    break;
  case PANEL_RIGHT:
    radii[0] = radii[3] = PANEL_RADIUS;
    break;
  default:
    break;
  }
}

static void panel_draw_bg(Panel *p, float x, float y, float w, float h) {
  vec4 radii;
  panel_get_radii(p, radii);
  exQuad2D((vec2){x, y}, (vec2){w, h}, radii, 0.0f, CT.bg, CT.bg);

  if (p->side == PANEL_TOP) {
    float title_y = vertico.top ? y : y + h - TITLE_H;
    exQuad2D((vec2){x, title_y}, (vec2){w, TITLE_H},
             (vec4){radii[0], radii[1], radii[2], radii[3]}, 0.0f, CT.bg_alt,
             CT.bg_alt);
  }
}

static void panel_draw_titlebar(Panel *p, float x, float y, float w, float h) {
  vec4 radii;
  panel_get_radii(p, radii);
  float tx = x + PAD;
  float ty;

  switch (p->side) {
  case PANEL_TOP:
    ty = vertico.top ? y + TITLE_H * 0.5f : y + h - TITLE_H * 0.5f;
    break;
  default:
    exQuad2D((vec2){x, y + h - TITLE_H}, (vec2){w, TITLE_H},
             (vec4){radii[0], radii[1], 0.0f, 0.0f}, 0.0f, CT.bg_alt,
             CT.bg_alt);
    ty = y + h - TITLE_H * 0.5f;
    break;
  }

  if (p->side == PANEL_BOTTOM && p->t > 0.0f) {
    if (g_anim_editor.visible) {
      extern void anim_editor_draw_titlebar(float x, float y, float w, float h,
                                            float mx, float my);
      anim_editor_draw_titlebar(x, y + h - TITLE_H, w, TITLE_H, (float)s_ui_mx,
                                (float)s_ui_my);
    } else {
      extern void text_editor_draw_titlebar(float x, float y, float w, float h,
                                            float mx, float my);
      text_editor_draw_titlebar(x, y + h - TITLE_H, w, TITLE_H, (float)s_ui_mx,
                                (float)s_ui_my);
    }
  } else if (p->side == PANEL_RIGHT) {
    static const char *const tabs[2] = {"Object", "World"};
    for (int i = 0; i < 2; ++i) {
      const bool shown = editor.inspector.show_world == (i == 1);
      const float tab_w = measure_text_width(editor.font, tabs[i], 1.0f);
      const bool over = ui_hovered(tx - 6.0f, y + h - TITLE_H, tab_w + 12.0f, TITLE_H);
      if (over && s_ui_mclicked) {
        editor.inspector.show_world = i == 1;
        s_inspector_scroll = 0.0f;
      }
      text(editor.font, tabs[i], tx, ty, shown || over ? CT.text : CT.text_dim);
      if (shown)
        quad2D((vec2){tx, y + h - TITLE_H}, (vec2){tab_w, 2.0f}, CT.accent);
      tx += tab_w + 24.0f;
    }
  } else if (p->title && p->title[0] != '\0') {
    text(editor.font, p->title, tx, ty, CT.text);
  }
}

//  Content area helper: shifts area depending on titlebar location
static void content_area(Panel *p, float px, float py, float pw, float ph,
                         float *cx, float *cy, float *cw, float *ch) {
  *cx = px + PAD;
  *cw = pw - 2.0f * PAD;
  switch (p->side) {
  case PANEL_BOTTOM:
  case PANEL_LEFT:
  case PANEL_RIGHT:
    *cy = py + PAD;
    *ch = ph - TITLE_H - PAD;
    break;
  case PANEL_TOP:
    *cy = vertico.top ? py + TITLE_H + PAD : py + PAD;
    *ch = ph - TITLE_H - PAD;
    break;
  default:
    *cy = py + PAD;
    *ch = ph - 2.0f * PAD;
    break;
  }
}

/// Inspector  (Right panel)

static void draw_field_icon(float cx, float row, const char *label,
                            int32_t icon_id) {
  if (icon_id >= 0) {
    float lw = measure_text_width(editor.font, label, 1.0f);
    Texture2D *tex = texture_pool_get(icon_id);
    if (tex && tex->loaded) {
      float icon_y =
          row - (editor.font->ascent - editor.font->descent) * 0.5f - 1.0f;
      texture2D((vec2){cx + lw + 8.0f, icon_y}, (vec2){16, 16}, tex,
                CT.text_dim);
    }
  }
}
typedef struct {
  void *id;
  float t;
  float vel;
  float color_t;
} ToggleAnimState;
static ToggleAnimState s_toggles[128];

typedef struct {
  void *id;
  float shake_t; // 0 = idle, >0 = shaking (counts down)
  float shake_x; // current horizontal offset
} LockShakeState;
static LockShakeState s_lock_shakes[32];

static LockShakeState *get_lock_shake(void *id) {
  for (int i = 0; i < 32; i++) {
    if (s_lock_shakes[i].id == id)
      return &s_lock_shakes[i];
    if (s_lock_shakes[i].id == NULL) {
      s_lock_shakes[i].id = id;
      return &s_lock_shakes[i];
    }
  }
  return NULL;
}

static void field_toggle_locked(float cx, float row, float col2_x, float cw,
                                const char *label, bool *val) {
  (void)cw;
  if (!editor.font)
    return;

  LockShakeState *shake = get_lock_shake((void *)val);

  float offset_x = 0.0f;
  if (shake && shake->shake_t > 0.0f) {
    shake->shake_t -= s_ui_dt * 6.0f;
    if (shake->shake_t < 0.0f)
      shake->shake_t = 0.0f;
    offset_x = sinf(shake->shake_t * 28.0f) * (5.0f * shake->shake_t);
  }

  // Draw label first, then lock icon immediately after
  text(editor.font, label, cx + offset_x, row, CT.text_dim);
  if (s_icon_lock >= 0) {
    Texture2D *tex = texture_pool_get(s_icon_lock);
    if (tex && tex->loaded) {
      float lw = measure_text_width(editor.font, label, 1.0f);
      float icon_y =
          row - (editor.font->ascent - editor.font->descent) * 0.5f - 1.0f;
      texture2D((vec2){cx + lw + 6.0f + offset_x, icon_y}, (vec2){16, 16}, tex,
                CT.text_dim);
    }
  }

  // Compute toggle track geometry — same as field_toggle does internally
  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;
  float track_h = box_h * 0.7f;
  float track_w = 34.0f;
  float track_y = box_y + (box_h - track_h) * 0.5f;
  float track_x = col2_x + 8.0f;

  // Hit test on the track — shake on click
  bool track_hovered = (s_ui_mx >= track_x && s_ui_mx <= track_x + track_w &&
                        s_ui_my >= track_y && s_ui_my <= track_y + track_h);
  if (track_hovered && s_ui_mclicked && shake) {
    shake->shake_t = 1.0f;
  }

  // Draw the track and thumb read-only using the toggle anim state
  // We reuse the existing ToggleAnimState so the thumb is already settled
  ToggleAnimState *anim = NULL;
  for (int i = 0; i < 128; i++) {
    if (s_toggles[i].id == (void *)val) {
      anim = &s_toggles[i];
      break;
    }
    if (s_toggles[i].id == NULL) {
      s_toggles[i].id = (void *)val;
      s_toggles[i].t = *val ? 1.0f : 0.0f;
      s_toggles[i].vel = 0.0f;
      s_toggles[i].color_t = *val ? 1.0f : 0.0f;
      anim = &s_toggles[i];
      break;
    }
  }

  if (anim) {
    // No physics update — value is locked, just render current state
    Color track_col = lerp_color(CT.bg_deep, CT.success, anim->color_t);
    vec4 track_rad = {track_h * 0.5f, track_h * 0.5f, track_h * 0.5f,
                      track_h * 0.5f};
    exQuad2D((vec2){track_x, track_y}, (vec2){track_w, track_h}, track_rad,
             0.0f, track_col, track_col);

    float thumb_size = track_h - 4.0f;
    float thumb_min_x = track_x + 2.0f;
    float thumb_max_x = track_x + track_w - 2.0f - thumb_size;
    float thumb_x = thumb_min_x + (thumb_max_x - thumb_min_x) * anim->t;
    vec4 thumb_rad = {thumb_size * 0.5f, thumb_size * 0.5f, thumb_size * 0.5f,
                      thumb_size * 0.5f};
    exQuad2D((vec2){thumb_x, track_y + 2.0f}, (vec2){thumb_size, thumb_size},
             thumb_rad, 0.0f, CT.text_dim, CT.text_dim);
  }
}

static bool field_toggle(float cx, float row, float col2_x, float cw,
                         const char *label, bool *val, int32_t icon_id) {
  (void)cw;
  bool changed = false;
  text(editor.font, label, cx, row, CT.text_dim);
  draw_field_icon(cx, row, label, icon_id);

  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;

  float track_w = 34.0f;
  float track_h = box_h * 0.7f;
  float track_y = box_y + (box_h - track_h) * 0.5f;
  float track_x = col2_x + 8.0f;

  bool hovered = (s_ui_mx >= track_x && s_ui_mx <= track_x + track_w &&
                  s_ui_my >= track_y && s_ui_my <= track_y + track_h);

  if (hovered && s_ui_mclicked) {
    *val = !(*val);
    changed = true;
  }

  ToggleAnimState *anim = NULL;
  for (int i = 0; i < 128; i++) {
    if (s_toggles[i].id == (void *)val) {
      anim = &s_toggles[i];
      break;
    }
    if (s_toggles[i].id == NULL) {
      s_toggles[i].id = (void *)val;
      s_toggles[i].t = *val ? 1.0f : 0.0f;
      s_toggles[i].vel = 0.0f;
      s_toggles[i].color_t = *val ? 1.0f : 0.0f;
      anim = &s_toggles[i];
      break;
    }
  }

  if (anim) {
    float target = *val ? 1.0f : 0.0f;

    // Bouncy physics for the thumb
    float tension = 600.0f;
    float damp = 22.0f;
    float accel = (target - anim->t) * tension - anim->vel * damp;
    anim->vel += accel * s_ui_dt;
    anim->t += anim->vel * s_ui_dt;

    // Exponential smoothing for the color to prevent green flashes during
    // bounce
    anim->color_t += (target - anim->color_t) * 15.0f * s_ui_dt;

    Color track_col = lerp_color(CT.bg_deep, CT.success, anim->color_t);
    vec4 track_rad = {track_h * 0.5f, track_h * 0.5f, track_h * 0.5f,
                      track_h * 0.5f};
    exQuad2D((vec2){track_x, track_y}, (vec2){track_w, track_h}, track_rad,
             0.0f, track_col, track_col);

    float thumb_size = track_h - 4.0f;
    float thumb_min_x = track_x + 2.0f;
    float thumb_max_x = track_x + track_w - 2.0f - thumb_size;
    float thumb_x = thumb_min_x + (thumb_max_x - thumb_min_x) * anim->t;

    vec4 thumb_rad = {thumb_size * 0.5f, thumb_size * 0.5f, thumb_size * 0.5f,
                      thumb_size * 0.5f};
    exQuad2D((vec2){thumb_x, track_y + 2.0f}, (vec2){thumb_size, thumb_size},
             thumb_rad, 0.0f, CT.text, CT.text);
  }
  return changed;
}

/// ui_drag_float — implementation group
static bool ui_drag_float(void *id, float *val, float speed, bool clamp_val,
                          float min_v, float max_v) {
  if (s_ui_active_id != id)
    return false;
  float delta = ((float)s_ui_mx - s_ui_drag_start_x) * speed;
  GLFWwindow *win = glfwGetCurrentContext();
  if (win && (glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
              glfwGetKey(win, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS)) {
    delta *= 0.1f;
  }
  *val += delta;
  if (clamp_val)
    *val = clampf(*val, min_v, max_v);
  s_ui_drag_start_x = (float)s_ui_mx;
  return true;
}

static bool field_vec3(float cx, float row, float col2_x, float cw,
                       const char *label, float *v, const char *unit,
                       float speed, int32_t icon_id) {
  if (!editor.font)
    return false;
  bool changed = false;
  text(editor.font, label, cx, row, CT.text_dim);
  if (icon_id >= 0)
    draw_field_icon(cx, row, label, icon_id);

  float box_x = col2_x;
  float box_w = (cx + cw) - box_x;
  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;

  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);

  float sec_w = box_w / 3.0f;
  Color axis_colors[3] = {CT.x_dark, CT.y_dark, CT.z_dark};
  Color axis_colors_active[3] = {CT.x, CT.y, CT.z};
  const char *axis_labels[3] = {"X", "Y", "Z"};

  for (int i = 0; i < 3; i++) {
    float hit_x = box_x + i * sec_w;
    bool hovered = (s_ui_mx >= hit_x && s_ui_mx <= hit_x + sec_w &&
                    s_ui_my >= box_y && s_ui_my <= box_y + box_h);
    void *id = (void *)&v[i];

    if (icon_id < 0 && hovered && s_ui_mclicked && s_ui_active_id == NULL) {
      s_ui_active_id = id;
      s_ui_drag_start_x = (float)s_ui_mx;
    }
    if (icon_id < 0 && ui_drag_float(id, &v[i], speed, false, 0.0f, 0.0f))
      changed = true;

    // Draw world-space axis guide lines while dragging this component
    if (icon_id < 0 && s_ui_active_id == id) {
      float inf = 10000.0f;
      vec3 mesh_origin = {0.0f, 0.0f, 0.0f};
      if (editor.inspector.selected_mesh_index >= 0 &&
          editor.inspector.selected_mesh_index < (int)scene->meshes.count) {
        Mesh *dm = &scene->meshes.items[editor.inspector.selected_mesh_index];
        mesh_origin[0] = dm->model[3][0];
        mesh_origin[1] = dm->model[3][1];
        mesh_origin[2] = dm->model[3][2];
      }
      vec3 p1, p2;
      glm_vec3_copy(mesh_origin, p1);
      glm_vec3_copy(mesh_origin, p2);
      Color col;
      if (i == 0) {
        p1[0] -= inf;
        p2[0] += inf;
        col = CT.x_bright;
      } else if (i == 1) {
        p1[1] -= inf;
        p2[1] += inf;
        col = CT.y_bright;
      } else {
        p1[2] -= inf;
        p2[2] += inf;
        col = CT.z_bright;
      }
      line_set_width(2.0f);
      line(p1, p2, col);
    }

    Color label_col = ((icon_id < 0) && (s_ui_active_id == id ||
                                         (hovered && s_ui_active_id == NULL)))
                          ? axis_colors_active[i]
                          : axis_colors[i];

    float px = hit_x + 6.0f;
    text(editor.font, axis_labels[i], px, row, label_col);

    char num[32];
    snprintf(num, sizeof(num), "% .2f", v[i]);
    float num_x = px + 14.0f;
    text(editor.font, num, num_x, row, CT.text);

    if (unit) {
      text(editor.font, unit, num_x + 58.0f, row, CT.text_dim);
    }
  }
  return changed;
}

static bool field_vec4_color(float cx, float row, float col2_x, float cw,
                             const char *label, float *c, int32_t icon_id) {
  if (!editor.font)
    return false;
  bool changed = false;
  text(editor.font, label, cx, row, CT.text_dim);
  if (icon_id >= 0)
    draw_field_icon(cx, row, label, icon_id);

  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;

  float swatch_size = box_h - 4.0f;
  float swatch_x = col2_x - 25.0f;
  Color actual_color = {c[0], c[1], c[2], c[3]};
  exQuad2D((vec2){swatch_x, box_y + 2.0f}, (vec2){swatch_size, swatch_size},
           (vec4){3.0f, 3.0f, 3.0f, 3.0f}, 0.0f, actual_color, actual_color);

  bool swatch_hovered =
      (s_ui_mx >= swatch_x && s_ui_mx <= swatch_x + swatch_size &&
       s_ui_my >= box_y + 2.0f && s_ui_my <= box_y + 2.0f + swatch_size);

  if (icon_id < 0 && swatch_hovered && s_ui_mclicked) {
    float sh = (float)context.drawExtent.height;
    colorpicker_open(&s_color_picker, swatch_x - 10.0f,
                     sh - (box_y + 2.0f + swatch_size * 0.5f), c, c,
                     on_color_picked, NULL);
  }

  float box_x = swatch_x + swatch_size + 8.0f;
  float box_w = (cx + cw) - box_x;

  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);

  float sec_w = box_w / 4.0f;
  Color axis_colors[4] = {CT.x_dark, CT.y_dark, CT.z_dark, CT.text_dim};
  Color axis_colors_active[4] = {CT.x, CT.y, CT.z, CT.text};

  for (int i = 0; i < 4; i++) {
    float hit_x = box_x + i * sec_w;
    bool hovered = (s_ui_mx >= hit_x && s_ui_mx <= hit_x + sec_w &&
                    s_ui_my >= box_y && s_ui_my <= box_y + box_h);
    void *id = (void *)&c[i];

    if (icon_id < 0 && hovered && s_ui_mclicked && s_ui_active_id == NULL) {
      s_ui_active_id = id;
      s_ui_drag_start_x = (float)s_ui_mx;
    }
    if (icon_id < 0 && ui_drag_float(id, &c[i], 0.005f, true, 0.0f, 1.0f))
      changed = true;

    Color label_col = ((icon_id < 0) && (s_ui_active_id == id ||
                                         (hovered && s_ui_active_id == NULL)))
                          ? axis_colors_active[i]
                          : axis_colors[i];

    /* A stripe in the component's colour leaves room for its number. */
    exQuad2D((vec2){hit_x + 4.0f, box_y + 3.0f}, (vec2){2.0f, box_h - 6.0f},
             (vec4){1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, label_col, label_col);
    char num[32];
    snprintf(num, sizeof(num), c[i] < 10.0f ? "%.2f" : "%.1f", c[i]);
    text(editor.font, num, hit_x + 10.0f, row, CT.text);
  }
  return changed;
}

static bool field_float(float cx, float row, float col2_x, float cw,
                        const char *label, float *val, float speed,
                        bool clamp_val, float min_v, float max_v,
                        int32_t icon_id) {
  if (!editor.font)
    return false;
  bool changed = false;

  bool hovered = (s_ui_mx >= cx && s_ui_mx <= cx + cw &&
                  s_ui_my >= row - editor.font->descent - 3.0f &&
                  s_ui_my <= row + editor.font->ascent + 3.0f);
  void *id = (void *)val;

  if (icon_id < 0 && hovered && s_ui_mclicked && s_ui_active_id == NULL) {
    s_ui_active_id = id;
    s_ui_drag_start_x = (float)s_ui_mx;
  }
  if (icon_id < 0 && ui_drag_float(id, val, speed, clamp_val, min_v, max_v))
    changed = true;

  Color label_col = ((icon_id < 0) && (s_ui_active_id == id ||
                                       (hovered && s_ui_active_id == NULL)))
                        ? CT.text
                        : CT.text_dim;
  text(editor.font, label, cx, row, label_col);
  if (icon_id >= 0)
    draw_field_icon(cx, row, label, icon_id);

  char num[32];
  const float size = fabsf(*val);
  snprintf(num, sizeof(num), "%.*f",
           size >= 100.0f                    ? 1
           : size > 0.0f && size < 0.0995f ? 4
                                             : 3,
           *val);
  float text_w = measure_text_width(editor.font, num, 1.0f);

  float box_x = col2_x;
  float box_w = (cx + cw) - box_x;
  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;

  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);
  /* Within limits it reads as a slider, filled up to its value. */
  const float share = clamp_val && max_v - min_v <= 1000.0f && max_v > min_v
                          ? clampf((*val - min_v) / (max_v - min_v), 0.0f, 1.0f)
                          : 0.0f;
  if (share * box_w >= 1.0f) {
    Color fill = CT.accent;
    fill.a = s_ui_active_id == id ? 0.55f : 0.32f;
    exQuad2D((vec2){box_x, box_y}, (vec2){share * box_w, box_h},
             (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, fill, fill);
  }
  text(editor.font, num, box_x + box_w - text_w - 8.0f, row, CT.text);
  return changed;
}

static bool field_int(float cx, float row, float col2_x, float cw,
                      const char *label, int *val, int min_v, int max_v,
                      int32_t icon_id) {
  if (!editor.font)
    return false;
  bool changed = false;

  bool hovered = (s_ui_mx >= cx && s_ui_mx <= cx + cw &&
                  s_ui_my >= row - editor.font->descent - 3.0f &&
                  s_ui_my <= row + editor.font->ascent + 3.0f);
  void *id = (void *)val;

  if (icon_id < 0 && hovered && s_ui_mclicked && s_ui_active_id == NULL) {
    s_ui_active_id = id;
    s_ui_drag_start_x = (float)s_ui_mx;
    s_ui_drag_start_val = (float)*val;
  }
  if (icon_id < 0 && s_ui_active_id == id) {
    float delta = ((float)s_ui_mx - s_ui_drag_start_x) * 0.3f;
    GLFWwindow *win = glfwGetCurrentContext();
    if (win && (glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                glfwGetKey(win, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS))
      delta *= 0.1f;
    int new_val = (int)(s_ui_drag_start_val + delta);
    if (new_val < min_v)
      new_val = min_v;
    if (new_val > max_v)
      new_val = max_v;
    if (new_val != *val) {
      *val = new_val;
      changed = true;
    }
  }

  Color label_col = ((icon_id < 0) && (s_ui_active_id == id ||
                                       (hovered && s_ui_active_id == NULL)))
                        ? CT.text
                        : CT.text_dim;
  text(editor.font, label, cx, row, label_col);
  if (icon_id >= 0)
    draw_field_icon(cx, row, label, icon_id);

  char num[32];
  snprintf(num, sizeof(num), "%d", *val);
  float text_w = measure_text_width(editor.font, num, 1.0f);

  float box_x = col2_x;
  float box_w = text_w + 16.0f;
  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;

  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);
  text(editor.font, num, box_x + 8.0f, row, CT.text);
  return changed;
}

typedef struct {
  void *id;
  bool open;
  float anim_t;
} DropdownState;
static DropdownState s_dropdowns[32];

static DropdownState *get_dropdown_state(void *id) {
  for (int i = 0; i < 32; i++) {
    if (s_dropdowns[i].id == id)
      return &s_dropdowns[i];
    if (s_dropdowns[i].id == NULL) {
      s_dropdowns[i].id = id;
      return &s_dropdowns[i];
    }
  }
  return NULL;
}

static bool field_dropdown(float cx, float row, float col2_x, float cw,
                           const char *label, int *val, const char **options,
                           const int32_t *option_icons,
                           const Color *option_colors, int option_count,
                           int32_t label_icon_id) {
  if (!editor.font)
    return false;
  bool changed = false;

  text(editor.font, label, cx, row, CT.text_dim);
  if (label_icon_id >= 0)
    draw_field_icon(cx, row, label, label_icon_id);

  float box_h = editor.font->ascent - editor.font->descent + 6.0f;
  float box_y = row - editor.font->descent - 3.0f;
  float box_x = col2_x;
  float box_w = (cx + cw) - box_x;

  DropdownState *ds = get_dropdown_state((void *)val);

  bool hovered = (s_ui_mx >= box_x && s_ui_mx <= box_x + box_w &&
                  s_ui_my >= box_y && s_ui_my <= box_y + box_h);

  if (hovered && s_ui_mclicked) {
    if (ds)
      ds->open = !ds->open;
  }

  // Draw the main box
  Color box_bg = (hovered && !ds->open) ? CT.bg_alt : CT.bg_deep;
  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, box_bg, box_bg);

  // Current selection icon + text
  int cur = (*val >= 0 && *val < option_count) ? *val : 0;
  float icon_x = box_x + 6.0f;
  if (option_icons && option_icons[cur] >= 0) {
    Texture2D *ico = texture_pool_get(option_icons[cur]);
    if (ico && ico->loaded) {
      Color ic = option_colors ? option_colors[cur] : CT.text;
      float icon_y = box_y + (box_h - 14.0f) * 0.5f;
      texture2D((vec2){icon_x, icon_y}, (vec2){14, 14}, ico, ic);
    }
    icon_x += 18.0f;
  }
  Color sel_col = option_colors ? option_colors[cur] : CT.text;
  text(editor.font, options[cur], icon_x, row, sel_col);

  // Chevron arrow on the right
  float chev_x = box_x + box_w - 18.0f;
  float chev_y = box_y + box_h * 0.5f;
  Color chev_col = hovered ? CT.text : CT.text_dim;
  // Draw a small downward triangle
  float tri_s = 4.0f;
  exQuad2D((vec2){chev_x, chev_y - tri_s * 0.5f}, (vec2){tri_s * 2.0f, tri_s},
           (vec4){1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, chev_col, chev_col);

  // Dropdown popup
  if (ds && ds->open) {
    float pop_item_h = box_h + 2.0f;
    float pop_h = option_count * pop_item_h + 4.0f;
    float pop_x = box_x;
    float pop_y = box_y - pop_h;

    // Keep popup on screen
    if (pop_y < 4.0f)
      pop_y = box_y + box_h + 2.0f;

    exQuad2D((vec2){pop_x + 3.0f, pop_y - 3.0f}, (vec2){box_w, pop_h},
             (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 0.0f, (Color){0, 0, 0, 0.35f},
             (Color){0, 0, 0, 0.35f});
    exQuad2D((vec2){pop_x, pop_y}, (vec2){box_w, pop_h},
             (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 1.0f, CT.border, CT.bg);

    float item_y = pop_y + pop_h - 2.0f - pop_item_h * 0.5f;
    for (int i = 0; i < option_count; i++) {
      bool item_hov = (s_ui_mx >= pop_x && s_ui_mx <= pop_x + box_w &&
                       s_ui_my >= item_y - pop_item_h * 0.5f &&
                       s_ui_my <= item_y + pop_item_h * 0.5f);
      bool is_cur = (i == *val);

      if (item_hov || is_cur) {
        Color hl = is_cur ? CT.vertico_current : CT.bg_alt;
        exQuad2D((vec2){pop_x + 3.0f, item_y - pop_item_h * 0.5f + 1.0f},
                 (vec2){box_w - 6.0f, pop_item_h - 2.0f},
                 (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, hl, hl);
      }

      float ix = pop_x + 8.0f;
      if (option_icons && option_icons[i] >= 0) {
        Texture2D *ico = texture_pool_get(option_icons[i]);
        if (ico && ico->loaded) {
          Color ic = option_colors ? option_colors[i] : CT.text;
          float iy = item_y - 7.0f;
          texture2D((vec2){ix, iy}, (vec2){14, 14}, ico, ic);
        }
        ix += 18.0f;
      }
      Color tc =
          option_colors ? option_colors[i] : (item_hov ? CT.text : CT.text_dim);
      text(editor.font, options[i], ix, item_y, tc);

      if (item_hov && s_ui_mclicked) {
        *val = i;
        changed = true;
        ds->open = false;
      }

      item_y -= pop_item_h;
    }

    // Close if clicked outside
    bool inside_pop = (s_ui_mx >= pop_x && s_ui_mx <= pop_x + box_w &&
                       s_ui_my >= pop_y && s_ui_my <= pop_y + pop_h);
    if (s_ui_mclicked && !inside_pop && !hovered) {
      ds->open = false;
    }
  }

  return changed;
}

static void field_text(float cx, float row, float col2_x, float cw,
                       const char *label, const char *value, int32_t icon_id) {
  (void)cw;
  if (!editor.font)
    return;
  text(editor.font, label, cx, row, CT.text_dim);
  if (icon_id >= 0)
    draw_field_icon(cx, row, label, icon_id);

  // Read-only text fields (like Geometry) no longer have heavy backgrounds!
  text(editor.font, value, col2_x + 8.0f, row, CT.text);
}

/// begin_section — implementation group
static bool begin_section(const char *label, bool *is_open, float cx,
                          float *row, float cw, float lh) {
  float hit_y = *row - editor.font->descent - 3.0f;
  float header_h = lh;
  bool hovered = (s_ui_mx >= cx - 4.0f && s_ui_mx <= cx + cw + 4.0f &&
                  s_ui_my >= hit_y && s_ui_my <= hit_y + header_h);

  if (hovered && s_ui_mclicked) {
    *is_open = !(*is_open);
  }

  int32_t icon = *is_open ? editor.file_manager.icon_arrow_down
                          : editor.file_manager.icon_arrow_right;
  Texture2D *tex = texture_pool_get(icon);
  if (tex && tex->loaded) {
    float icon_y =
        *row - (editor.font->ascent - editor.font->descent) * 0.5f - 1.0f;
    texture2D((vec2){cx, icon_y}, (vec2){16, 16}, tex,
              hovered ? CT.text : CT.accent);
  }

  Color text_col = hovered ? CT.text : CT.accent;
  text(editor.font, label, cx + 20.0f, *row, text_col);

  *row -= lh + 6.0f;
  return *is_open;
}

static bool field_vec3_expanded(float cx, float *row, float col2_x, float cw,
                                const char *label, float *v, float speed);

static bool inspector_draw_pbr_material(float cx, float *row, float col2_mat,
                                        float cw, float lh, vec4 color,
                                        vec3 emissive, float *em_str,
                                        float *metallic, float *roughness,
                                        float *transmission, float *ior,
                                        float *thickness, vec3 atten_color,
                                        float *atten_dist, float *dispersion) {
  bool mat_changed = false;
  bool sync_proxies = (!s_color_picker.visible && s_ui_active_id == NULL);

  if (color)
    mat_changed |= field_vec4_color(cx, *row, col2_mat, cw, "Color", color, -1);
  *row -= lh + 6.0f;

  if (emissive) {
    static vec4 s_proxy_emissive = {0};
    if (sync_proxies) {
      memcpy(s_proxy_emissive, emissive, 3 * sizeof(float));
      s_proxy_emissive[3] = 1.0f;
    }
    if (field_vec4_color(cx, *row, col2_mat, cw, "Emissive", s_proxy_emissive,
                         -1)) {
      memcpy(emissive, s_proxy_emissive, 3 * sizeof(float));
      mat_changed = true;
    }
    *row -= lh + 6.0f;
  }

  if (em_str) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Emissive Strength",
                               em_str, 0.1f, true, 0.0f, 1e6f, -1);
    *row -= lh + 6.0f;
  }

  if (metallic) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Metallic", metallic,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (roughness) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Roughness", roughness,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (transmission) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Transmission",
                               transmission, 0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (ior) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "IOR", ior, 0.01f, true,
                               1.0f, 3.0f, -1);
    *row -= lh + 6.0f;
  }

  if (thickness) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Thickness", thickness,
                               0.01f, true, 0.0f, 100.0f, -1);
    *row -= lh + 6.0f;
  }

  if (atten_color) {
    static vec4 s_proxy_atten = {0};
    if (sync_proxies) {
      memcpy(s_proxy_atten, atten_color, 3 * sizeof(float));
      s_proxy_atten[3] = 1.0f;
    }
    if (field_vec4_color(cx, *row, col2_mat, cw, "Atten. Color", s_proxy_atten,
                         -1)) {
      memcpy(atten_color, s_proxy_atten, 3 * sizeof(float));
      mat_changed = true;
    }
    *row -= lh + 6.0f;
  }

  if (atten_dist) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Atten. Distance",
                               atten_dist, 0.1f, true, 0.0f, 1e6f, -1);
    *row -= lh + 6.0f;
  }

  if (dispersion) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Dispersion", dispersion,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  *row -= 6.0f;
  return mat_changed;
}

static void render_image_inspector_content(float cx, float cy, float cw,
                                           float ch) {
  ImageViewerState *iv = &s_image_viewer;
  Texture2D *tex = texture_pool_get(iv->tex_idx);
  if (!tex)
    return;

  float lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float space_w = font_width(editor.font);

  // Align dynamically to the longest label!
  float col2 = cx + strlen("Formatted Mem") * space_w + space_w * 2.0f;
  float row = cy + ch - PAD;

  static bool s_sec_file_info = true;
  static bool s_sec_dimensions = true;
  static bool s_sec_texture_data = true;

  // ── File Info ──────────────────────────────────────────────────────────
  if (begin_section("File Info", &s_sec_file_info, cx, &row, cw, lh)) {
    field_text(cx, row, col2, cw, "Name", iv->filename, -1);
    row -= lh + 6.0f;

    const char *ext = strrchr(iv->filename, '.');
    field_text(cx, row, col2, cw, "Type", ext ? ext : "Unknown", -1);
    row -= lh + 6.0f;

    char size_str[64];
    if (iv->file_size < 1024)
      snprintf(size_str, sizeof(size_str), "%zu Bytes", iv->file_size);
    else if (iv->file_size < 1024 * 1024)
      snprintf(size_str, sizeof(size_str), "%.2f KB", iv->file_size / 1024.0f);
    else
      snprintf(size_str, sizeof(size_str), "%.2f MB",
               iv->file_size / (1024.0f * 1024.0f));
    field_text(cx, row, col2, cw, "Size on Disk", size_str, -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }

  // ── Dimensions ─────────────────────────────────────────────────────────
  if (begin_section("Dimensions", &s_sec_dimensions, cx, &row, cw, lh)) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%d px", tex->width);
    field_text(cx, row, col2, cw, "Width", buf, -1);
    row -= lh + 6.0f;

    snprintf(buf, sizeof(buf), "%d px", tex->height);
    field_text(cx, row, col2, cw, "Height", buf, -1);
    row -= lh + 6.0f;

    float aspect = (float)tex->width / (float)tex->height;
    snprintf(buf, sizeof(buf), "%.3f", aspect);
    field_text(cx, row, col2, cw, "Aspect Ratio", buf, -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }

  // ── Texture Data ───────────────────────────────────────────────────────
  if (begin_section("Texture Data", &s_sec_texture_data, cx, &row, cw, lh)) {
    char buf[64];
    char size_str[64];
    // Exact mathematical VRAM usage for an uncompressed RGBA8 texture
    size_t mem_size = (size_t)tex->width * (size_t)tex->height * 4;
    snprintf(buf, sizeof(buf), "%zu Bytes", mem_size);
    field_text(cx, row, col2, cw, "Memory Size", buf, -1);
    row -= lh + 6.0f;

    if (mem_size < 1024)
      snprintf(size_str, sizeof(size_str), "%zu B", mem_size);
    else if (mem_size < 1024 * 1024)
      snprintf(size_str, sizeof(size_str), "%.2f KB", mem_size / 1024.0f);
    else
      snprintf(size_str, sizeof(size_str), "%.2f MB",
               mem_size / (1024.0f * 1024.0f));

    field_text(cx, row, col2, cw, "Formatted Mem", size_str, -1);
    row -= lh + 6.0f;

    field_text(cx, row, col2, cw, "Internal Format", "RGBA8 Unorm", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Color Space", "sRGB", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Bit Depth", "8-bit", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Has Alpha", "Yes", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Alpha Mode", "Straight", -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }
}

static void bone_on_select(int index, const TreeViewItem *item) {
  s_bone_tree_state.selected_index = index;
  editor_selected_bone = item->user_data;
  (void)editor_set_inspector_mode("skeleton");
  scene_tree_expand_to_mesh(editor.inspector.selected_mesh_index);
}

static void bone_on_toggle_expand(int index, const TreeViewItem *item) {
  (void)index;
  OmdlNode *node = (OmdlNode *)item->user_data;
  if (!node)
    return;
  bool target_expanded = false;
  if (obs_monad_live_editor_hierarchy_expansion(node->expanded,
                                                &target_expanded))
    node->expanded = target_expanded;
}

/* Persistent storage is mandatory: field_vec4_color hands its RGBA pointer
 * to a modal color picker, and ui_drag_float retains a pointer identity
 * across frames. Stack-local editor proxies would be dangling pointers. */
typedef struct {
  uint64_t ticket;
  float position[3], rgba[4], metallic, roughness;
  float radius, box_extents[3], smoothness, emissive[4], emissive_strength;
  int operation;
} ObsSdfPanelProxy;
static ObsSdfPanelProxy s_sdf_panel_proxy;

static bool sdf_panel_is_dragging(void) {
  bool owns = s_ui_active_id == &s_sdf_panel_proxy.radius ||
              s_ui_active_id == &s_sdf_panel_proxy.smoothness ||
              s_ui_active_id == &s_sdf_panel_proxy.emissive_strength ||
              s_ui_active_id == &s_sdf_panel_proxy.metallic ||
              s_ui_active_id == &s_sdf_panel_proxy.roughness;
  for (unsigned i = 0; i < 3; ++i)
    owns |= s_ui_active_id == &s_sdf_panel_proxy.position[i] ||
            s_ui_active_id == &s_sdf_panel_proxy.box_extents[i];
  for (unsigned i = 0; i < 4; ++i) {
    owns |= s_ui_active_id == &s_sdf_panel_proxy.rgba[i];
    owns |= s_ui_active_id == &s_sdf_panel_proxy.emissive[i];
  }
  return owns;
}

static bool sdf_panel_picker_open(void) {
  return s_color_picker.visible &&
         (s_color_picker.target_color == s_sdf_panel_proxy.rgba ||
          s_color_picker.target_color == s_sdf_panel_proxy.emissive);
}

static bool sdf_panel_sync_proxy(uint64_t ticket, const SdfPrimitive *prim,
                                 const float position[3]) {
  if (s_sdf_panel_proxy.ticket != ticket) {
    if (obs_sdf_property_active() &&
        obs_sdf_property_cancel() != OBS_SDF_EDIT_OK) {
      message(MSG_ERROR, "Cannot switch SDF: inspector edit conflict");
      return false;
    }
    if (sdf_panel_picker_open())
      colorpicker_close(&s_color_picker);
    if (sdf_panel_is_dragging())
      s_ui_active_id = NULL;
    s_sdf_panel_proxy.ticket = ticket;
  }
  if (!obs_sdf_property_active() && !sdf_panel_is_dragging() &&
      !sdf_panel_picker_open()) {
    for (unsigned i = 0; i < 3; ++i)
      s_sdf_panel_proxy.position[i] = position[i];
    for (unsigned i = 0; i < 4; ++i)
      s_sdf_panel_proxy.rgba[i] = prim->color[i];
    for (unsigned i = 0; i < 3; ++i)
      s_sdf_panel_proxy.emissive[i] = prim->emissive[i];
    s_sdf_panel_proxy.emissive[3] = 1.0f;
    s_sdf_panel_proxy.metallic = prim->metallic;
    s_sdf_panel_proxy.roughness = prim->roughness;
    s_sdf_panel_proxy.radius = prim->size[0];
    for (unsigned i = 0; i < 3; ++i)
      s_sdf_panel_proxy.box_extents[i] = prim->size[i];
    s_sdf_panel_proxy.operation = prim->operation;
    s_sdf_panel_proxy.smoothness = prim->smoothness;
    s_sdf_panel_proxy.emissive_strength = prim->emissiveStrength;
  }
  return true;
}

bool editor_cancel_sdf_property_gesture(void) {
  if (!obs_sdf_property_active())
    return false;
  if (obs_sdf_property_cancel() != OBS_SDF_EDIT_OK) {
    message(MSG_ERROR, "SDF inspector rollback conflict");
    return true;
  }
  if (sdf_panel_picker_open())
    colorpicker_close(&s_color_picker);
  if (sdf_panel_is_dragging())
    s_ui_active_id = NULL;
  s_sdf_panel_proxy.ticket = 0;
  return true;
}

static void render_sdf_inspector(float cx, float cy, float cw, float ch) {
  if (g_selected_sdf_index < 0 || g_selected_sdf_index >= (int)scene->sdf_count)
    return;
  SdfPrimitive *prim = &scene->sdfs[g_selected_sdf_index];
  const bool journal_sphere = prim->type == SDF_TYPE_SPHERE;
  const bool journal_box = prim->type == SDF_TYPE_BOX;
  const bool journal_geometry = journal_sphere || journal_box;
  if (journal_geometry) {
    mat4 __attribute__((aligned(32))) model;
    glm_mat4_inv(prim->inverseTransform, model);
    const float position[3] = {model[3][0], model[3][1], model[3][2]};
    if (!sdf_panel_sync_proxy(
            obs_sculpt_ticket_any_at((uint32_t)g_selected_sdf_index), prim,
            position))
      return;
  }
  uint32_t edit_mask = 0;
  ObsSdfEditValues edit = {0};
  for (unsigned i = 0; i < 4; ++i)
    edit.rgba[i] = prim->color[i];
  edit.metallic = prim->metallic;
  edit.roughness = prim->roughness;
  edit.radius = prim->size[0];
  edit.smoothness = prim->smoothness;
  edit.operation = prim->operation;
  for (unsigned i = 0; i < 3; ++i)
    edit.emissive[i] = prim->emissive[i];
  edit.emissive_strength = prim->emissiveStrength;

  float lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float col2 = cx + 120.0f;
  float row = cy + ch - PAD;

  static bool s_sec_transform = true;
  static bool s_sec_material = true;

  if (!s_inspector_show_material_only &&
      begin_section("SDF Transform", &s_sec_transform, cx, &row, cw, lh)) {
    mat4 __attribute__((aligned(32))) transform;
    glm_mat4_inv(prim->inverseTransform, transform);
    vec3 pos = {transform[3][0], transform[3][1], transform[3][2]};
    float *position_control =
        journal_geometry ? s_sdf_panel_proxy.position : pos;

    bool position_changed = field_vec3(cx, row, col2, cw, "Position",
                                       position_control, "m", 0.05f, -1);
    row -= lh + 6.0f;
    bool shape_changed = false;
    bool box_extents_changed = false;
    if (prim->type == SDF_TYPE_SPHERE) {
      shape_changed |=
          field_float(cx, row, col2, cw, "Radius", &s_sdf_panel_proxy.radius,
                      0.05f, true, 0.001f, 1000.0f, -1);
    } else if (prim->type == SDF_TYPE_BOX) {
      box_extents_changed =
          field_vec3(cx, row, col2, cw, "Extents",
                     s_sdf_panel_proxy.box_extents, "m", 0.05f, -1);
    } else if (prim->type == SDF_TYPE_TERRAIN) {
      shape_changed |= field_float(cx, row, col2, cw, "Scale", &prim->size[0],
                                   0.01f, true, 0.001f, 100.0f, -1);
      row -= lh + 6.0f;
      shape_changed |=
          field_int(cx, row, col2, cw, "Octaves", &prim->_pad1, 1, 16, -1);
      row -= lh + 6.0f;
      shape_changed |= field_float(cx, row, col2, cw, "Gain", &prim->size[1],
                                   0.01f, true, -2.0f, 2.0f, -1);
      row -= lh + 6.0f;
      shape_changed |=
          field_float(cx, row, col2, cw, "Lacunarity", &prim->size[2], 0.01f,
                      true, 0.1f, 10.0f, -1);
      row -= lh + 6.0f;
      shape_changed |= field_float(cx, row, col2, cw, "Range", &prim->size[3],
                                   0.1f, false, 0.0f, 0.0f, -1);
    }
    row -= lh + 6.0f;

    static const char *op_names[] = {"Union", "Smooth Union",
                                     "Smooth Subtract"};
    shape_changed |= field_dropdown(
        cx, row, col2, cw, "Operation",
        journal_sphere ? &s_sdf_panel_proxy.operation : &prim->operation,
        op_names, NULL, NULL, 3, -1);
    row -= lh + 6.0f;

    const int operation =
        journal_sphere ? s_sdf_panel_proxy.operation : prim->operation;
    if (operation == 1 || operation == 2) {
      shape_changed |= field_float(
          cx, row, col2, cw, "Smoothness",
          journal_sphere ? &s_sdf_panel_proxy.smoothness : &prim->smoothness,
          0.01f, true, 0.0f, 10.0f, -1);
      row -= lh + 6.0f;
    }
    row -= 6.0f;

    if (journal_geometry) {
      if (position_changed) {
        edit_mask |= OBS_SDF_EDIT_POSITION;
        for (unsigned i = 0; i < 3; ++i)
          edit.xyz[i] = position_control[i];
      }
      if (journal_sphere && shape_changed) {
        edit_mask |= OBS_SDF_EDIT_SHAPE;
        edit.radius = s_sdf_panel_proxy.radius;
        edit.operation = s_sdf_panel_proxy.operation;
        edit.smoothness = s_sdf_panel_proxy.smoothness;
      }
      if (journal_box && box_extents_changed) {
        edit_mask |= OBS_SDF_EDIT_BOX;
        for (unsigned i = 0; i < 3; ++i)
          edit.box_extents[i] = s_sdf_panel_proxy.box_extents[i];
      }
      if (journal_box && shape_changed)
        flushSdfSSBO();
    } else if (position_changed || shape_changed) {
      glm_mat4_identity(transform);
      glm_translate(transform, pos);
      mat4 __attribute__((aligned(32))) inv_result;
      glm_mat4_inv(transform, inv_result);
      memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
      flushSdfSSBO();
    }
  }

  if (begin_section("Material", &s_sec_material, cx, &row, cw, lh)) {
    float space_w = font_width(editor.font);
    float col2_mat = cx + strlen("Emissive Strength") * space_w + space_w;
    float *preview_color =
        journal_sphere ? s_sdf_panel_proxy.rgba : prim->color;
    float *preview_metallic =
        journal_sphere ? &s_sdf_panel_proxy.metallic : &prim->metallic;
    float *preview_roughness =
        journal_sphere ? &s_sdf_panel_proxy.roughness : &prim->roughness;
    if (journal_sphere) {
      (void)field_vec4_color(cx, row, col2_mat, cw, "Color", preview_color, -1);
      row -= lh + 6.0f;
      (void)field_vec4_color(cx, row, col2_mat, cw, "Emissive",
                             s_sdf_panel_proxy.emissive, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Emissive Strength",
                        &s_sdf_panel_proxy.emissive_strength, 0.1f, true, 0.0f,
                        1e6f, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Metallic", preview_metallic,
                        0.01f, true, 0.0f, 1.0f, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Roughness", preview_roughness,
                        0.01f, true, 0.0f, 1.0f, -1);
      row -= lh + 6.0f;
      for (unsigned i = 0; i < 4; ++i) {
        if (preview_color[i] != prim->color[i])
          edit_mask |= OBS_SDF_EDIT_MATERIAL;
        edit.rgba[i] = preview_color[i];
      }
      if (*preview_metallic != prim->metallic ||
          *preview_roughness != prim->roughness)
        edit_mask |= OBS_SDF_EDIT_MATERIAL;
      edit.metallic = *preview_metallic;
      edit.roughness = *preview_roughness;
      for (unsigned i = 0; i < 3; ++i) {
        if (s_sdf_panel_proxy.emissive[i] != prim->emissive[i])
          edit_mask |= OBS_SDF_EDIT_EMISSION;
        edit.emissive[i] = s_sdf_panel_proxy.emissive[i];
      }
      if (s_sdf_panel_proxy.emissive_strength != prim->emissiveStrength)
        edit_mask |= OBS_SDF_EDIT_EMISSION;
      edit.emissive_strength = s_sdf_panel_proxy.emissive_strength;
    } else if (inspector_draw_pbr_material(
                   cx, &row, col2_mat, cw, lh, preview_color, prim->emissive,
                   &prim->emissiveStrength, preview_metallic, preview_roughness,
                   NULL, NULL, NULL, NULL, NULL, NULL)) {
      flushSdfSSBO();
    }
  }
  if (journal_geometry) {
    const uint32_t index = (uint32_t)g_selected_sdf_index;
    const bool active_input =
        sdf_panel_is_dragging() || sdf_panel_picker_open();
    ObsSdfEditStatus st = OBS_SDF_EDIT_OK;
    if (edit_mask) {
      st = obs_sdf_inspector_validate_edit(edit_mask, &edit);
      /* Preflight before begin: invalid input must not change journal
       * selection or open a speculative group. */
      if (st == OBS_SDF_EDIT_OK && obs_sdf_property_active()) {
        st = obs_sdf_property_preview(index, edit_mask, &edit);
      } else if (st == OBS_SDF_EDIT_OK && active_input) {
        st = obs_sdf_property_begin(index);
        if (st == OBS_SDF_EDIT_OK)
          st = obs_sdf_property_preview(index, edit_mask, &edit);
        if (st != OBS_SDF_EDIT_OK && obs_sdf_property_active())
          (void)obs_sdf_property_cancel();
      } else if (st == OBS_SDF_EDIT_OK) {
        st = obs_sdf_property_apply(index, edit_mask, &edit);
      }
    }
    if (st == OBS_SDF_EDIT_OK && obs_sdf_property_active() && !active_input)
      st = obs_sdf_property_commit();
    if (st != OBS_SDF_EDIT_OK)
      message(MSG_WARNING,
              "SDF inspector edit refused (stale, invalid, conflict)");
  }
}

static bool hierarchy_camera_selected(void) {
  const int index = editor.hierarchy.selected_index;
  return scene && index > 0 && index < scene->tree.count &&
         scene->tree.nodes[index].kind == OBS_SCENE_NODE_CAMERA &&
         scene->tree.nodes[index].selected;
}

static void render_camera_inspector(float cx, float cy, float cw, float ch) {
  float lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float col2 = cx + 120.0f;
  float row = cy + ch - PAD;
  text(editor.font, "Scene Camera", cx, row, CT.accent);
  row -= lh + 8.0f;

  vec3 position;
  vec3 look_at;
  glm_vec3_copy(camera.position, position);
  glm_vec3_copy(camera.look_at, look_at);
  float fov = camera.fov;
  bool position_changed =
      field_vec3(cx, row, col2, cw, "Position", position, "m", 0.05f, -1);
  row -= lh + 6.0f;
  bool target_changed =
      field_vec3(cx, row, col2, cw, "Look At", look_at, "m", 0.05f, -1);
  row -= lh + 6.0f;
  bool fov_changed = field_float(cx, row, col2, cw, "Field of View", &fov, 1.0f,
                                 true, 1.0f, 120.0f, -1);

  if (position_changed)
    glm_vec3_copy(position, camera.position);
  if (target_changed) {
    camera_set_look_at(&camera, look_at);
  } else if (position_changed) {
    camera_update(&camera);
  }
  if (fov_changed) {
    camera.fov = fov;
    camera_update(&camera);
  }
  if (position_changed || target_changed || fov_changed)
    (void)obs_scene_buffer_capture_camera(obs_scene_buffer_current());
}

/// Rows for other files

EditorPointer editor_pointer(void) {
  return (EditorPointer){s_ui_mx, s_ui_my, s_ui_mclicked, s_ui_mdown, s_ui_dt};
}

bool editor_field_section(EditorFields *f, const char *label, bool *open) {
  return begin_section(label, open, f->x, &f->row, f->width, f->step - 6.0f);
}

bool editor_field_number(EditorFields *f, const char *label, float *value,
                         float speed, float low, float high) {
  const bool changed =
      field_float(f->x, f->row, f->x + f->label, f->width, label, value, speed,
                  true, low, high, -1);
  f->row -= f->step;
  return changed;
}

bool editor_field_switch(EditorFields *f, const char *label, bool *value) {
  const bool changed =
      field_toggle(f->x, f->row, f->x + f->label, f->width, label, value, -1);
  f->row -= f->step;
  return changed;
}

static void on_field_picked(float r, float g, float b, float a, void *user) {
  (void)a;
  glm_vec3_copy((vec3){r, g, b}, user);
}

bool editor_field_color(EditorFields *f, const char *label, float *rgb) {
  text(editor.font, label, f->x, f->row, CT.text_dim);
  const float h = editor.font->ascent - editor.font->descent + 6.0f;
  const float x = f->x + f->label, w = f->x + f->width - x;
  const float y = f->row - editor.font->descent - 3.0f;
  const float peak = fmaxf(1.0f, fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])));
  const Color shown = {rgb[0] / peak, rgb[1] / peak, rgb[2] / peak, 1.0f};
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 1.0f,
           CT.border, shown);
  const bool pressed = ui_hovered(x, y, w, h) && s_ui_mclicked;
  if (pressed) {
    static float start[4];
    glm_vec4_copy((vec4){rgb[0], rgb[1], rgb[2], 1.0f}, start);
    colorpicker_open(&s_color_picker, x - 10.0f,
                     (float)context.drawExtent.height - y, start, start,
                     on_field_picked, rgb);
  }
  f->row -= f->step;
  return pressed;
}

bool editor_field_choice(EditorFields *f, const char *label, int *value,
                         const char *const *options, int count) {
  const bool changed =
      field_dropdown(f->x, f->row, f->x + f->label, f->width, label, value,
                     (const char **)options, NULL, NULL, count, -1);
  f->row -= f->step;
  return changed;
}

/// render_inspector_content — implementation group
static void render_inspector_content(float cx, float cy, float cw, float ch) {
  if (obs_sdf_property_active()) {
    const bool selected_sdf =
        g_selected_sdf_index >= 0 &&
        g_selected_sdf_index < (int)scene->sdf_count &&
        obs_sculpt_ticket_any_at((uint32_t)g_selected_sdf_index) ==
            s_sdf_panel_proxy.ticket;
    if (!selected_sdf) {
      (void)editor_cancel_sdf_property_gesture();
      if (obs_sdf_property_active())
        return;
    }
  }
  // Smart Routing: If the Image Viewer is open AND not actively closing, it
  // steals the focus!
  if (s_image_viewer.visible && !s_image_viewer.window.closing) {
    render_image_inspector_content(cx, cy, cw, ch);
    return;
  }

  if (editor.inspector.show_world) {
    EditorFields f = {
        .x = cx,
        .width = cw,
        .label = 19.0f * font_width(editor.font),
        .row = cy + ch - PAD,
        .step = editor.font->ascent - editor.font->descent + LH_EXTRA + 6.0f};
    editor_world_inspector(&f);
    s_inspector_end = f.row;
    return;
  }

  if (hierarchy_camera_selected()) {
    render_camera_inspector(cx, cy, cw, ch);
    return;
  }

  if (g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count) {
    render_sdf_inspector(cx, cy, cw, ch);
    return;
  }

  InspectorState *s = &editor.inspector;

  if (s->selected_mesh_index < 0 ||
      s->selected_mesh_index >= (int)scene->meshes.count) {
    text(editor.font, "Nothing selected", cx, cy + ch - PAD, CT.text_dim);
    return;
  }

  Mesh *m = &scene->meshes.items[s->selected_mesh_index];
  float lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float col2 = cx + 120.0f; // Vector fields stay perfectly aligned to 120

  float space_w = font_width(editor.font);

  // Calculate dynamic alignments based on the longest label per section +
  // exactly 1 space of padding!
  float col2_mat = cx + strlen("Emissive Strength") * space_w + space_w;
  float col2_geo = cx + strlen("Alpha Mode") * space_w + space_w;
  float col2_anim = cx + strlen("Show Bones") * space_w + space_w;

  float row = cy + ch - PAD;

  static bool s_sec_transform = true;
  static bool s_sec_material = true;
  static bool s_sec_geometry = true;
  static bool s_sec_bounds = true;
  static bool s_sec_animation = true;

  // ── Transform ──────────────────────────────────────────────────────────
  if (!s_inspector_show_skeleton_only && !s_inspector_show_material_only &&
      !s_inspector_show_collider_only) {
    if (begin_section("Transform", &s_sec_transform, cx, &row, cw, lh)) {
      GLTFInstance *transform_instance =
          find_gltf_instance_for_mesh(s->selected_mesh_index);
      const bool whole_gltf = transform_instance &&
                              editor_gltf_group_is_selected(transform_instance);
      mat4 original_transform;
      if (whole_gltf)
        glm_mat4_copy(transform_instance->instance_transform,
                      original_transform);
      else
        glm_mat4_copy(m->local_transform, original_transform);
      vec3 pos = {original_transform[3][0], original_transform[3][1],
                  original_transform[3][2]};
      vec3 euler;
      glm_euler_angles(original_transform, euler);
      vec3 rot_deg = {glm_deg(euler[0]), glm_deg(euler[1]), glm_deg(euler[2])};
      vec3 scale = {glm_vec3_norm((vec3){original_transform[0][0],
                                         original_transform[1][0],
                                         original_transform[2][0]}),
                    glm_vec3_norm((vec3){original_transform[0][1],
                                         original_transform[1][1],
                                         original_transform[2][1]}),
                    glm_vec3_norm((vec3){original_transform[0][2],
                                         original_transform[1][2],
                                         original_transform[2][2]})};

      bool transform_changed = false;
      transform_changed |=
          field_vec3(cx, row, col2, cw, "Position", pos, "m", 0.05f, -1);
      row -= lh + 6.0f;
      transform_changed |=
          field_vec3(cx, row, col2, cw, "Rotation", rot_deg, "°", 0.5f, -1);
      row -= lh + 6.0f;
      transform_changed |=
          field_vec3(cx, row, col2, cw, "Scale", scale, "x", 0.02f, -1);
      row -= lh + 6.0f;
      row -= 6.0f;

      if (transform_changed) {
        mat4 edited_local;
        glm_mat4_identity(edited_local);
        glm_translate(edited_local, pos);
        glm_rotate_z(edited_local, glm_rad(rot_deg[2]), edited_local);
        glm_rotate_y(edited_local, glm_rad(rot_deg[1]), edited_local);
        glm_rotate_x(edited_local, glm_rad(rot_deg[0]), edited_local);
        glm_scale(edited_local, scale);

        if (whole_gltf) {
          mat4 inverse_old, delta;
          glm_mat4_inv(original_transform, inverse_old);
          glm_mat4_mul(edited_local, inverse_old, delta);
          glm_mat4_copy(edited_local, transform_instance->instance_transform);
          for (size_t i = 0; i < transform_instance->mesh_count; ++i) {
            Mesh *member =
                &scene->meshes.items[transform_instance->mesh_start_index + i];
            glm_mat4_mul(delta, member->model, member->model);
            physics_set_transform(member);
          }
        } else if (transform_instance) {
          const int32_t node_idx =
              editor_gltf_mesh_node(transform_instance, s->selected_mesh_index);
          mat4 parent_world;
          if (editor_gltf_parent_world(transform_instance, node_idx,
                                       parent_world)) {
            editor_gltf_store_node_local(transform_instance, node_idx, m,
                                         edited_local);
            glm_mat4_mul(parent_world, edited_local, m->model);
            editor_gltf_store_node_world(transform_instance, node_idx,
                                         m->model);
            for (size_t i = 0; i < transform_instance->mesh_count; ++i) {
              Mesh *member =
                  &scene->meshes
                       .items[transform_instance->mesh_start_index + i];
              if (editor_gltf_mesh_node(
                      transform_instance,
                      (int)(transform_instance->mesh_start_index + i)) ==
                  node_idx) {
                physics_set_transform(member);
              }
            }
          }
        } else {
          glm_mat4_copy(edited_local, m->local_transform);
          glm_mat4_copy(edited_local, m->model);
          physics_set_transform(m);
        }
        markMeshesSSBODirty(&context);
      }
    }
  }

  // ── Material ───────────────────────────────────────────────────────────
  bool mesh_has_mat = !m->wireframe;
  if (!s_inspector_show_skeleton_only && !s_inspector_show_collider_only &&
      (s_inspector_show_material_only || mesh_has_mat)) {
    if (begin_section("Material", &s_sec_material, cx, &row, cw, lh)) {
      if (inspector_draw_pbr_material(
              cx, &row, col2_mat, cw, lh, m->baseColorFactor, m->emissiveFactor,
              &m->emissiveStrength, &m->metallicFactor, &m->roughnessFactor,
              &m->transmissionFactor, &m->ior, &m->thicknessFactor,
              m->attenuationColor, &m->attenuationDistance, &m->dispersion)) {
        markMeshesSSBODirty(&context);
      }
    }
  }

  // ── Geometry ───────────────────────────────────────────────────────────
  if (!s_inspector_show_skeleton_only && !s_inspector_show_material_only &&
      !s_inspector_show_collider_only) {
    if (begin_section("Geometry", &s_sec_geometry, cx, &row, cw, lh)) {
      char buf[64];
      snprintf(buf, sizeof buf, "%u", m->vertexCount);
      field_text(cx, row, col2_geo, cw, "Vertices", buf, -1);
      row -= lh + 6.0f;

      snprintf(buf, sizeof buf, "%u", m->indexCount);
      field_text(cx, row, col2_geo, cw, "Indices", buf, -1);
      row -= lh + 6.0f;

      snprintf(buf, sizeof buf, "%u", m->meshletCount);
      field_text(cx, row, col2_geo, cw, "Meshlets", buf, -1);
      row -= lh + 6.0f;

      snprintf(buf, sizeof buf, "%.2f MiB",
               ((double)m->vertexCount * sizeof(Vertex)) / (1024.0 * 1024.0));
      field_text(cx, row, col2_geo, cw, "Vertex Buffer Est.", buf, -1);
      row -= lh + 6.0f;

      snprintf(buf, sizeof buf, "%d", m->materialIndex);
      field_text(cx, row, col2_geo, cw, "Material Index", buf, -1);
      row -= lh + 6.0f;

      snprintf(buf, sizeof buf, "%s",
               m->textureIndex >= 0 ? "Assigned" : "None");
      field_text(cx, row, col2_geo, cw, "Albedo Texture", buf, -1);
      row -= lh + 6.0f;

      if (field_toggle(cx, row, col2_geo, cw, "Visible", &m->visible, -1)) {
        const int32_t node =
            scene_tree_find_mesh(&scene->tree, (int32_t)(m - scene->meshes.items));
        if (node >= 0)
          scene->tree.nodes[node].visible = m->visible;
        markMeshesSSBODirty(&context);
      }
      row -= lh + 6.0f;

      const char *amode = (m->alpha_mode == 0)   ? "Opaque"
                          : (m->alpha_mode == 1) ? "Mask"
                                                 : "Blend";
      field_text(cx, row, col2_geo, cw, "Alpha Mode", amode, -1);
      row -= lh + 6.0f;

      if (m->alpha_mode == 1) {
        if (field_float(cx, row, col2_geo, cw, "Alpha Cutoff", &m->alpha_cutoff,
                        0.01f, true, 0.0f, 1.0f, -1)) {
          markMeshesSSBODirty(&context);
        }
        row -= lh + 6.0f;
      }

      if (field_toggle(cx, row, col2_geo, cw, "Unlit", &m->is_unlit, -1)) {
        markMeshesSSBODirty(&context);
      }
      row -= lh + 6.0f;

      static const char *shading_modes[] = {"PBR", "Studio Matcap",
                                            "Normal Matcap"};
      if (field_dropdown(cx, row, col2_geo, cw, "Shading", &m->matcap_mode,
                         shading_modes, NULL, NULL, 3, -1)) {
        markMeshesSSBODirty(&context);
      }
      row -= lh + 6.0f;

      if (!mesh_has_mat) {
        field_toggle_locked(cx, row, col2_geo, cw, "Wireframe", &m->wireframe);
      }
      if (!mesh_has_mat)
        row -= lh + 6.0f;

      if (m->name) {
        field_text(cx, row, col2_geo, cw, "Name", m->name, -1);
        row -= lh + 6.0f;
      }
      row -= 6.0f;
    }

    // ── Bounds ─────────────────────────────────────────────────────────────
    if (begin_section("Bounds", &s_sec_bounds, cx, &row, cw, lh)) {
      vec3 bmin = {m->aabbMin[0], m->aabbMin[1], m->aabbMin[2]};
      vec3 bmax = {m->aabbMax[0], m->aabbMax[1], m->aabbMax[2]};
      field_vec3(cx, row, col2, cw, "AABB Min", bmin, "m", 0.0f, s_icon_lock);
      row -= lh + 6.0f;
      field_vec3(cx, row, col2, cw, "AABB Max", bmax, "m", 0.0f, s_icon_lock);
      row -= lh + 6.0f;
      field_toggle(cx, row, col2, cw, "Show AABB", &editor.inspector.show_aabb,
                   -1);
      row -= lh + 6.0f;
      field_toggle(cx, row, col2, cw, "Full Lines",
                   &editor.inspector.aabb_full_lines, -1);
      row -= lh + 6.0f;
      field_toggle(cx, row, col2, cw, "Mesh Color",
                   &editor.inspector.aabb_use_mesh_color, -1);
      row -= lh + 6.0f;
      if (!editor.inspector.aabb_use_mesh_color) {
        field_vec4_color(cx, row, col2, cw, "AABB Color",
                         editor.inspector.aabb_color, -1);
        row -= lh + 6.0f;
      }
      row -= 6.0f;
    }
  }

  // ── Collider ───────────────────────────────────────────────────────────
  if (m->collider_type > 0 && !s_inspector_show_skeleton_only &&
      !s_inspector_show_material_only) {
    static bool s_sec_collider = true;
    bool collider_open =
        s_inspector_show_collider_only
            ? (begin_section("Collider", &s_sec_collider, cx, &row, cw, lh),
               true)
            : begin_section("Collider", &s_sec_collider, cx, &row, cw, lh);
    if (collider_open) {
      bool phys_changed = false;
      {
        static const char *col_type_names[] = {"None", "Cube", "Sphere",
                                               "Capsule"};
        static int32_t col_type_icons[4];
        static Color col_type_colors[4];
        col_type_icons[0] = -1;
        col_type_icons[1] = s_icon_col_cube;
        col_type_icons[2] = s_icon_col_sphere;
        col_type_icons[3] = s_icon_col_capsule;
        col_type_colors[0] = CT.text_dim;
        col_type_colors[1] = CT.collision;
        col_type_colors[2] = CT.collision;
        col_type_colors[3] = CT.collision;
        if (field_dropdown(cx, row, col2_geo, cw, "Type", &m->collider_type,
                           col_type_names, col_type_icons, col_type_colors, 4,
                           -1))
          phys_changed = true;
      }
      row -= lh + 6.0f;

      if (m->collider_type > 0) {
        if (field_float(cx, row, col2_geo, cw, "Mass", &m->mass, 1.0f, true,
                        0.0f, 100000.0f, -1))
          phys_changed = true;
        row -= lh + 6.0f;
        if (field_float(cx, row, col2_geo, cw, "Friction", &m->friction, 0.05f,
                        true, 0.0f, 1.0f, -1))
          phys_changed = true;
        row -= lh + 6.0f;
        if (field_float(cx, row, col2_geo, cw, "Restitution", &m->restitution,
                        0.05f, true, 0.0f, 1.0f, -1))
          phys_changed = true;
        row -= lh + 6.0f;
      }
      row -= 6.0f;

      if (phys_changed) {
        extern bool physics_rebuild_mesh(Mesh * m);
        physics_rebuild_mesh(m);
      }
    }
  }

  // ── Skeleton ──────────────────────────────────────────────────────────
  if (!s_inspector_show_material_only && !s_inspector_show_collider_only &&
      (m->jointCount > 0 || m->morphCount > 0)) {
    if (begin_section("Skeleton", &s_sec_animation, cx, &row, cw, lh)) {

      field_toggle(cx, row, col2_anim, cw, "Show Bones", &editor_show_bones,
                   -1);
      row -=
          lh -
          2.0f; // Pull the bones tree significantly closer to the toggle line

      if (m->jointCount > 0) {
        GLTFInstance *inst =
            find_gltf_instance_for_mesh(s->selected_mesh_index);

        if (inst && inst->gltf_data && m->node) {
          OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
          uint32_t node_idx = (uint32_t)(uintptr_t)m->node;
          int32_t skin_idx = osg->nodes[node_idx].skin_idx;

          if (skin_idx >= 0) {
            OmdlSkin *skin = &osg->skins[skin_idx];
            static bool is_joint[4096];
            memset(is_joint, 0, sizeof(is_joint));
            for (uint32_t j = 0; j < skin->joints_count; j++) {
              uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
              if (j_node < 4096)
                is_joint[j_node] = true;
            }

            static TreeViewItem bone_items[1024];
            int b_item_count = 0;

            typedef struct {
              int32_t idx;
              int32_t depth;
            } BStackEntry;
            static BStackEntry bstack[1024];
            int btop = 0;

            int32_t rev_roots[256];
            int rev_rcount = 0;
            for (uint32_t j = 0; j < skin->joints_count; j++) {
              uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
              int32_t p = osg->nodes[j_node].parent;
              if (p < 0 || !is_joint[p]) {
                rev_roots[rev_rcount++] = j_node;
              }
            }

            for (int i = rev_rcount - 1; i >= 0; i--) {
              bstack[btop++] = (BStackEntry){rev_roots[i], 0};
            }

            while (btop > 0 && b_item_count < 1024) {
              BStackEntry e = bstack[--btop];
              int32_t curr_idx = e.idx;
              int32_t d = e.depth;
              OmdlNode *curr_node = &osg->nodes[curr_idx];

              TreeViewItem *tv = &bone_items[b_item_count++];
              tv->name = curr_node->name;
              tv->type = TREE_ITEM_FILE;
              tv->tag = 0;
              tv->depth = d;
              tv->expanded = curr_node->expanded;

              if (curr_node == editor_selected_bone) {
                s_bone_tree_state.selected_index = b_item_count - 1;
              }

              tv->selected =
                  (s_bone_tree_state.selected_index == b_item_count - 1);
              tv->icon_expanded = editor.file_manager.icon_arrow_down;
              tv->icon_collapsed = editor.file_manager.icon_arrow_right;
              tv->icon_leaf = s_icon_bone;
              tv->icon_tint = (Color){1.0f, 1.0f, 1.0f, 1.0f};
              tv->show_dot = false;
              tv->has_visibility = false;
              tv->user_data = curr_node;

              int32_t rev_children[256];
              int rev_ccount = 0;
              for (uint32_t j = 0; j < skin->joints_count; j++) {
                uint32_t c_node = osg->skin_joints[skin->joints_offset + j];
                if (osg->nodes[c_node].parent == curr_idx) {
                  rev_children[rev_ccount++] = c_node;
                }
              }

              if (rev_ccount > 0)
                tv->type = TREE_ITEM_GROUP;

              if (curr_node->expanded) {
                for (int i = rev_ccount - 1; i >= 0; i--) {
                  if (btop < 1024) {
                    bstack[btop++] = (BStackEntry){rev_children[i], d + 1};
                  }
                }
              }
            }

            float tree_h = 320.0f;
            row -= tree_h;
            float tab_y = row + tree_h;

            exQuad2D((vec2){cx, row}, (vec2){cw, tree_h}, (vec4){4, 4, 4, 4},
                     0.0f, CT.bg_deepest, CT.bg_deepest);

            static const TreeViewCallbacks bone_cb = {
                .on_select = bone_on_select,
                .on_toggle_expand = bone_on_toggle_expand,
            };

            float tree_pad = 8.0f;
            tree_view_render(&s_bone_tree_state, bone_items, b_item_count,
                             cx + tree_pad, row, cw - tree_pad * 2.0f, tree_h,
                             tab_y + 6.0f, editor.font, s_ui_mx, s_ui_my,
                             s_ui_mdown, s_ui_mclicked, NULL, &bone_cb);

            if (s_bone_needs_scroll) {
              s_bone_needs_scroll = false;
              for (int i = 0; i < b_item_count; i++) {
                if (bone_items[i].selected) {
                  float item_lh =
                      editor.font->ascent - editor.font->descent + 11.0f;
                  float target_y_pos = i * item_lh;
                  float scroll_y = s_bone_tree_state.scroll_target;

                  float target_scroll = scroll_y;
                  if (!obs_monad_live_editor_tree_selection_scroll_target(
                          target_y_pos, item_lh, tree_h, scroll_y,
                          &target_scroll)) {
                    fprintf(stderr,
                            "Monad bone-tree auto-scroll policy failed\n");
                  } else if (target_scroll != scroll_y) {
                    s_bone_tree_state.scroll_start = s_bone_tree_state.scroll_y;
                    s_bone_tree_state.scroll_target = target_scroll;
                    s_bone_tree_state.scroll_t = 0.0f;
                  }
                  break;
                }
              }
            }
            row -=
                24.0f; // Added extra vertical padding before Transform fields

            if (s_bone_tree_state.selected_index >= 0 &&
                s_bone_tree_state.selected_index < b_item_count) {
              OmdlNode *bnode =
                  (OmdlNode *)bone_items[s_bone_tree_state.selected_index]
                      .user_data;

              vec3 pos;
              glm_vec3_copy(bnode->translation, pos);
              vec3 scale;
              glm_vec3_copy(bnode->scale, scale);

              vec3 euler;
              mat4 rmat;
              glm_quat_mat4(bnode->rotation, rmat);
              glm_euler_angles(rmat, euler);
              vec3 rot_deg = {glm_deg(euler[0]), glm_deg(euler[1]),
                              glm_deg(euler[2])};

              bool b_changed = false;
              b_changed |= field_vec3(cx, row, col2, cw, "Position", pos, "m",
                                      0.05f, -1);
              row -= lh + 6.0f;
              b_changed |= field_vec3(cx, row, col2, cw, "Rotation", rot_deg,
                                      "°", 0.5f, -1);
              row -= lh + 6.0f;
              b_changed |=
                  field_vec3(cx, row, col2, cw, "Scale", scale, "x", 0.02f, -1);
              row -= lh + 6.0f;

              if (b_changed) {
                // Calculate a delta matrix for the world offset
                mat4 new_local;
                glm_mat4_identity(new_local);
                glm_translate(new_local, pos);
                mat4 new_rmat;
                glm_mat4_identity(new_rmat);
                glm_rotate_z(new_rmat, glm_rad(rot_deg[2]), new_rmat);
                glm_rotate_y(new_rmat, glm_rad(rot_deg[1]), new_rmat);
                glm_rotate_x(new_rmat, glm_rad(rot_deg[0]), new_rmat);
                glm_mat4_mul(new_local, new_rmat, new_local);
                glm_scale(new_local, scale);

                mat4 old_local;
                glm_mat4_identity(old_local);
                glm_translate(old_local, bnode->translation);
                mat4 old_r;
                glm_quat_mat4(bnode->rotation, old_r);
                glm_mat4_mul(old_local, old_r, old_local);
                glm_scale(old_local, bnode->scale);

                int32_t bnode_idx = (int32_t)(bnode - osg->nodes);
                int32_t p_idx = bnode->parent;
                mat4 p_world;
                glm_mat4_identity(p_world);
                if (p_idx >= 0)
                  glm_mat4_copy(osg->world_transforms[p_idx], p_world);

                mat4 old_world;
                glm_mat4_mul(p_world, old_local, old_world);
                mat4 new_world;
                glm_mat4_mul(p_world, new_local, new_world);

                mat4 inv_old_world;
                glm_mat4_inv(old_world, inv_old_world);
                mat4 world_delta;
                glm_mat4_mul(new_world, inv_old_world, world_delta);

                // Find this bone's override index (j)
                int local_j = -1;
                uint32_t mesh_node_idx = (uint32_t)(uintptr_t)m->node;
                int32_t skin_idx = osg->nodes[mesh_node_idx].skin_idx;
                if (skin_idx >= 0) {
                  OmdlSkin *skin = &osg->skins[skin_idx];
                  for (uint32_t j = 0; j < skin->joints_count; j++) {
                    if (osg->skin_joints[skin->joints_offset + j] ==
                        (uint32_t)bnode_idx) {
                      local_j = j;
                      break;
                    }
                  }
                }

                if (local_j >= 0) {
                  MeshBoneOverride *override =
                      mesh_bone_override_get(m, (uint32_t)local_j, true);
                  if (override) {
                    if (!override->active) {
                      glm_mat4_identity(override->world_offset);
                      override->active = true;
                    }
                    glm_mat4_mul(world_delta, override->world_offset,
                                 override->world_offset);
                  }
                }

                // Also sync to local transform for un-animated bones so
                // inspector displays it right
                glm_vec3_copy(pos, bnode->translation);
                glm_vec3_copy(scale, bnode->scale);
                glm_mat4_quat(new_rmat, bnode->rotation);
              }
            }
            row -= 6.0f;
          }
        }
      }

      if (m->morphCount > 0) {
        text(editor.font, "Morph Targets", cx, row, CT.accent);
        row -= lh + 6.0f;
        if (m->morph_data) {
          for (int i = 0; i < m->morphCount && i < 8; i++) {
            char wlbl[32];
            snprintf(wlbl, sizeof wlbl, "  Target %d", i);
            if (field_float(cx, row, col2_anim, cw, wlbl,
                            &m->morph_data->weights[i], 0.01f, true, 0.0f, 1.0f,
                            -1)) {
              markMeshesSSBODirty(&context);
            }
            row -= lh + 6.0f;
          }
        }
      }
    }
  }
  s_inspector_end = row;
}

void file_manager_refresh(void);

static void render_emacs_input_box(float box_x, float box_y, float box_w,
                                   float box_h, const char *query,
                                   int cursor_pos, double last_key_time) {
  exQuad2D((vec2){box_x, box_y}, (vec2){box_w, box_h},
           (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_deep, CT.bg_deep);
  if (!editor.font)
    return;

  float cursor_w = font_width(editor.font);
  float cursor_h = box_h;
  float ty = box_y + (editor.font->descent * 2);

  double time_since_key = glfwGetTime() - last_key_time;
  bool cursor_visible =
      (time_since_key < 0.5) || (fmod(time_since_key, 1.0) < 0.5);

  float cur_draw_x = box_x + 8.0f;
  int len = strlen(query);

  for (int i = 0; i <= len; i++) {
    bool is_cursor_pos = (i == cursor_pos);
    char c = (i < len) ? query[i] : '\0';

    if (is_cursor_pos && cursor_visible) {
      exQuad2D((vec2){cur_draw_x, box_y}, (vec2){cursor_w, cursor_h},
               (vec4){2.0f, 2.0f, 2.0f, 2.0f}, 0.0f, CT.accent, CT.accent);
    }

    if (c != '\0') {
      Color col = (is_cursor_pos && cursor_visible) ? CT.bg_deep : CT.accent;
      float adv = character(editor.font, (uint32_t)c, cur_draw_x, ty, col);
      cur_draw_x += adv > 0.0f ? adv : cursor_w;
    } else if (is_cursor_pos) {
      break;
    }
  }
}

/// fs_on_drag — implementation group
static void fs_on_drag(int index, const TreeViewItem *tree_item) {
  (void)index;
  if (!s_file_drag_active) {
    s_file_drag_active = true;
    s_file_drag_item = (FileItem *)tree_item->user_data;
    s_file_drag_start_x = (float)s_ui_mx;
    s_file_drag_start_y = (float)s_ui_my;
    s_file_drag_load_requested = false;
    s_ui_active_id = &s_file_drag_active; // Block other UI elements
  }
}

static void fs_on_select(int index, const TreeViewItem *tree_item) {
  FileManagerState *s = &editor.file_manager;
  s->selected_index = index;
  s_fs_tree_state.selected_index = index;
  int64_t selected = index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);

  FileItem *item = (FileItem *)tree_item->user_data;
  double now = glfwGetTime();
  bool is_double_click = false;
  if (!obs_monad_live_editor_filesystem_double_click(s_last_clicked_item, index,
                                                     s_last_item_click_time,
                                                     now, &is_double_click)) {
    fprintf(stderr, "Monad filesystem double-click policy failed\n");
    s_last_clicked_item = index;
    s_last_item_click_time = now;
    return;
  }
  if (is_double_click) {
    const char *dot = strrchr(item->name, '.');
    char extension[32] = {0};
    if (dot) {
      const size_t length = strlen(dot);
      if (length < sizeof(extension)) {
        for (size_t i = 0; i <= length; ++i)
          extension[i] = (char)tolower((unsigned char)dot[i]);
      } else {
        memcpy(extension, ".unknown", sizeof(".unknown"));
      }
    }
    ObsMonadFilesystemActivation activation;
    if (obs_monad_live_editor_filesystem_activation(
            extension, item->type == FILE_ITEM_FILE, &activation)) {
      if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW) {
        const size_t path_length =
            strnlen(item->full_path, sizeof(s_asset_preview_path));
        if (path_length && path_length < sizeof(s_asset_preview_path)) {
          memcpy(s_asset_preview_path, item->full_path, path_length + 1);
          s_asset_preview_pending = true;
          s_search_commit_after_asset_preview = s_is_searching;
        } else {
          message(MSG_ERROR, "Asset path is too long");
        }
      } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_IMAGE_PREVIEW) {
        float sh = (float)context.drawExtent.height;
        image_viewer_open(&s_image_viewer, item, s_ui_mx, sh - s_ui_my);
        if (s_image_viewer.visible)
          search_finish();
      } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_TEXT) {
        if (!text_editor_open(item->full_path)) {
          message(MSG_ERROR, "Failed to open file in text editor");
        } else {
          editor_open_panel(PANEL_BOTTOM);
          search_finish();
        }
      }
    }
    s_last_clicked_item = -1;
  } else {
    s_last_clicked_item = index;
    s_last_item_click_time = now;
  }
}

static void fs_on_toggle_expand(int index, const TreeViewItem *tree_item) {
  FileManagerState *s = &editor.file_manager;
  FileItem *item = (FileItem *)tree_item->user_data;
  s->selected_index = index;
  s_fs_tree_state.selected_index = index;
  int64_t selected = index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
  bool expanded = item->expanded;
  if (!obs_monad_live_editor_filesystem_tree_command("toggle", item->full_path,
                                                     &expanded))
    return;
  file_manager_refresh();
}

static void render_filesystem_content(float cx, float cy, float cw, float ch) {
  FileManagerState *s = &editor.file_manager;
  int64_t selected = -1;
  if (obs_monad_live_editor_filesystem_tree_selection(&selected, false) &&
      selected >= -1 && selected < FILE_MANAGER_MAX_ITEMS)
    s->selected_index = (int)selected;

  exQuad2D((vec2){cx - PAD, cy}, (vec2){cw + PAD * 2.0f, ch},
           (vec4){0, 0, 0, 0}, 0.0f, CT.bg, CT.bg);

  float tab_h = TITLE_H;
  float tab_y = cy + ch - tab_h;

  if (!editor.fs_collapsed || editor.fs_anim_t < 1.0f) {
    static TreeViewItem tv_items[FILE_MANAGER_MAX_ITEMS];
    for (int i = 0; i < s->item_count; i++) {
      FileItem *fi = &s->items[i];
      TreeViewItem *tv = &tv_items[i];
      tv->name = fi->name;
      tv->type = (fi->type == FILE_ITEM_DIR) ? TREE_ITEM_DIR : TREE_ITEM_FILE;
      tv->tag = 0;
      tv->depth = fi->depth;
      tv->expanded = fi->expanded;
      tv->selected = (s->selected_index == i);
      tv->icon_expanded = s->icon_arrow_down;
      tv->icon_collapsed = s->icon_arrow_right;
      tv->icon_leaf =
          (fi->type == FILE_ITEM_DIR) ? s->icon_folder : s->icon_file;
      tv->icon_tint = (fi->type == FILE_ITEM_DIR)
                          ? CT.accent
                          : (Color){1.0f, 1.0f, 1.0f, 1.0f};
      tv->show_dot = false;
      tv->dot_color = (Color){0, 0, 0, 0};
      tv->user_data = fi;
    }

    s_fs_tree_state.selected_index = s->selected_index;

    int beam_current = (s_is_searching && s_search_current_idx >= 0)
                           ? s_search_matches[s_search_current_idx]
                           : -1;
    TreeViewSearchOverlay search_overlay = {
        .active = s_is_searching,
        .current_match_index = beam_current,
        .prev_match_index = s_search_prev_match_idx,
        .anim_t = s_search_anim_t,
    };

    static const TreeViewCallbacks fs_cb = {
        .on_select = fs_on_select,
        .on_toggle_expand = fs_on_toggle_expand,
        .on_drag = fs_on_drag,
    };

    tree_view_render(&s_fs_tree_state, tv_items, s->item_count, cx, cy, cw, ch,
                     tab_y, editor.font, s_ui_mx, s_ui_my, s_ui_mdown,
                     s_ui_mclicked, &search_overlay, &fs_cb);
  }

  exQuad2D((vec2){cx - PAD, tab_y}, (vec2){cw + PAD * 2.0f, tab_h},
           (vec4){8.0f, 8.0f, 0.0f, 0.0f}, 0.0f, CT.bg_alt, CT.bg_alt);
  text(editor.font, "FileSystem", cx, tab_y + tab_h * 0.5f - 2.0f, CT.text);

  if (s_is_searching) {
    char counter_str[32] = "0/0";
    if (s_search_match_count > 0)
      snprintf(counter_str, sizeof(counter_str), "%d/%d",
               s_search_current_idx + 1, s_search_match_count);
    float counter_text_w = measure_text_width(editor.font, counter_str, 1.0f);
    float mc_w = counter_text_w + 16.0f;
    float sb_x =
        cx + measure_text_width(editor.font, "FileSystem", 1.0f) + 20.0f;
    float sb_w = cw - (sb_x - cx) - PAD - mc_w - 8.0f;
    float sb_h = editor.font->ascent - editor.font->descent + 8.0f;
    float sb_y = tab_y + (tab_h - sb_h) * 0.5f;
    render_emacs_input_box(sb_x, sb_y, sb_w, sb_h, s_search_input.text,
                           s_search_input.point, s_search_last_key_time);
    float mc_h = tab_h - 8.0f;
    float mc_x = sb_x + sb_w + 8.0f;
    float mc_y = tab_y + 4.0f;
    exQuad2D((vec2){mc_x, mc_y}, (vec2){mc_w, mc_h},
             (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 0.0f, CT.accent, CT.accent);
    text(editor.font, counter_str, mc_x + 8.0f, mc_y + mc_h * 0.5f - 2.0f,
         CT.bg);
  }
}

extern double vertico_last_key_time;

static void render_text_with_highlights(Font *font, const char *inputText,
                                        float x, float y, const char *pattern,
                                        Color default_color) {
  if (!pattern || pattern[0] == '\0') {
    text(font, inputText, x, y, default_color);
    return;
  }

  char text_lower[256], pattern_lower[256];
  strncpy(text_lower, inputText, sizeof(text_lower) - 1);
  strncpy(pattern_lower, pattern, sizeof(pattern_lower) - 1);
  text_lower[sizeof(text_lower) - 1] = '\0';
  pattern_lower[sizeof(pattern_lower) - 1] = '\0';

  for (char *p = text_lower; *p; p++)
    *p = tolower(*p);
  for (char *p = pattern_lower; *p; p++)
    *p = tolower(*p);

  char *pattern_words[4];
  int word_count = 0;
  char *pattern_copy = strdup(pattern_lower);
  char *token = strtok(pattern_copy, " ");

  while (token && word_count < 4) {
    pattern_words[word_count++] = token;
    token = strtok(NULL, " ");
  }

  int highlight[256] = {0};

  for (int word_idx = 0; word_idx < word_count; word_idx++) {
    const char *word = pattern_words[word_idx];
    int word_len = strlen(word);
    const char *pos = text_lower;
    while ((pos = strstr(pos, word)) != NULL) {
      int offset = pos - text_lower;
      for (int i = 0; i < word_len; i++) {
        if (highlight[offset + i] == 0) {
          highlight[offset + i] = word_idx + 1;
        }
      }
      pos++;
    }
  }
  free(pattern_copy);

  Color match_colors_fg[4] = {
      CT.orderless_match_face_0_fg, CT.orderless_match_face_1_fg,
      CT.orderless_match_face_2_fg, CT.orderless_match_face_3_fg};
  Color match_colors_bg[4] = {
      CT.orderless_match_face_0_bg, CT.orderless_match_face_1_bg,
      CT.orderless_match_face_2_bg, CT.orderless_match_face_3_bg};

  float current_x = x;
  for (size_t i = 0; inputText[i] != '\0'; i++) {
    float char_width = character_width(font, inputText[i]);
    if (highlight[i] > 0) {
      int color_idx = highlight[i] - 1;
      float bg_height = font->ascent - font->descent + 4.0f;
      float bg_y = y - font->descent - 2.0f;
      exQuad2D((vec2){current_x, bg_y}, (vec2){char_width, bg_height},
               (vec4){2.0f, 2.0f, 2.0f, 2.0f}, 0.0f, match_colors_bg[color_idx],
               match_colors_bg[color_idx]);

      char single_char[2] = {inputText[i], '\0'};
      text(font, single_char, current_x, y, match_colors_fg[color_idx]);
    } else {
      char single_char[2] = {inputText[i], '\0'};
      text(font, single_char, current_x, y, default_color);
    }
    current_x += char_width;
  }
}

static float draw_vertico_variable_value(const VerticoCandidate *candidate,
                                         float x, float y) {
  const bool editing = vertico.variable_edit_mode &&
                       strcmp(vertico.variable_edit_name, candidate->text) == 0;
  const bool string_value = candidate->variable_kind == VERTICO_VARIABLE_STRING;
  const char *value =
      editing ? vertico.variable_edit.text : candidate->variable_value;
  const size_t length = strlen(value);
  float current_x = x;
  if (string_value) {
    text(editor.font, "\"", current_x, y, CT.success);
    current_x += measure_text_width(editor.font, "\"", 1.0f);
  }
  if (editing) {
    const size_t cursor = vertico.variable_edit.point <= length
                              ? vertico.variable_edit.point
                              : length;
    char before[VERTICO_INPUT_BUFFER_SIZE];
    memcpy(before, value, cursor);
    before[cursor] = '\0';
    text(editor.font, before, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, before, 1.0f);
    exQuad2D((vec2){current_x, y - editor.font->descent},
             (vec2){2.0f, editor.font->ascent - editor.font->descent},
             (vec4){1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, CT.accent, CT.accent);
    char after[VERTICO_INPUT_BUFFER_SIZE];
    memcpy(after, value + cursor, length - cursor);
    after[length - cursor] = '\0';
    current_x += 2.0f;
    text(editor.font, after, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, after, 1.0f);
  } else {
    text(editor.font, value, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, value, 1.0f);
  }
  if (string_value) {
    text(editor.font, "\"", current_x, y, CT.success);
    current_x += measure_text_width(editor.font, "\"", 1.0f);
  }
  return current_x - x;
}

static void render_vertico_panel(Panel *panel, float px, float py, float pw,
                                 float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  panel->title =
      ""; // Re-point to an empty string literal to suppress the chrome title

  float text_lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float row_h = vertico.material_preview_mode
                    ? obs_material_browser_row_height()
                    : text_lh;

  float tab_y = vertico.top ? py : py + ph - TITLE_H;
  float tab_h = TITLE_H;

  // Render the dynamic prompt inside the title bar (without the match count)
  char header[128];
  if (vertico.is_active) {
    snprintf(header, sizeof(header), "%s:", vertico.category);
  } else {
    snprintf(header, sizeof(header), "Console:");
  }

  float header_w = measure_text_width(editor.font, header, 1.0f);

  // Match the FileSystem titlebar text baseline
  float text_y = tab_y + tab_h * 0.5f;
  text(editor.font, header, px + PAD, text_y, CT.prompt);

  // Calculate Match Counter Badge
  char counter_str[32] = "0/0";
  if (vertico.is_active && vertico.filtered_count > 0) {
    snprintf(counter_str, sizeof(counter_str), "%zu/%zu",
             (size_t)(vertico.selected_index + 1), vertico.filtered_count);
  }
  float counter_text_w = measure_text_width(editor.font, counter_str, 1.0f);
  float mc_w = counter_text_w + 16.0f;

  // Position input box immediately after the prompt, leaving room for the badge
  float input_h = editor.font->ascent - editor.font->descent + 8.0f;
  float input_y = tab_y + (tab_h - input_h) * 0.5f;
  float box_x = px + PAD + header_w + 8.0f;
  float box_w = pw - (box_x - px) - PAD - mc_w - 8.0f;

  render_emacs_input_box(box_x, input_y, box_w, input_h, vertico.input.text,
                         vertico.input.point, vertico_last_key_time);

  // Draw the Match Counter Badge
  float mc_h = tab_h - 8.0f;
  float mc_x = box_x + box_w + 8.0f;
  float mc_y = tab_y + 4.0f;
  exQuad2D((vec2){mc_x, mc_y}, (vec2){mc_w, mc_h},
           (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 0.0f, CT.accent, CT.accent);
  text(editor.font, counter_str, mc_x + 8.0f, mc_y + mc_h * 0.5f - 2.0f, CT.bg);

  // Candidates list - render downwards starting from the top of the content
  // area
  int visible_count = vertico.count;
  if (vertico.filtered_count < (size_t)vertico.count)
    visible_count = (int)vertico.filtered_count;
  const float row_top = cy + ch;
  vertico.row_start_y = row_top;
  vertico.row_bottom = row_top - row_h * (float)visible_count;
  vertico.row_x = cx - 4.0f;
  vertico.row_width = cw + 8.0f;
  vertico.row_height = row_h;
  vertico.preview_width = vertico.material_preview_mode ? 112.0f : 0.0f;

  for (int i = 0; i < visible_count; i++) {
    int idx = vertico.scroll_offset + i;
    if (idx >= (int)vertico.filtered_count)
      break;

    bool is_selected = ((int)idx == (int)vertico.selected_index);
    float row_y = row_top - row_h * ((float)i + 0.5f);
    if (is_selected) {
      exQuad2D((vec2){cx - 4.0f, row_top - row_h * (float)(i + 1)},
               (vec2){cw + 8.0f, row_h}, (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f,
               CT.vertico_current, CT.vertico_current);
    }

    VerticoCandidate *candidate = &vertico.filtered[idx];
    if (vertico.material_preview_mode &&
        obs_material_browser_contains(candidate->data)) {
      obs_material_browser_render(candidate->data,
                                  cx + vertico.preview_width * 0.5f, row_y,
                                  row_h - 8.0f);
      float label_x = cx + vertico.preview_width;
      const float label_width = fmaxf(cw - vertico.preview_width, 0.0f);
      float annotation_width =
          candidate->annotation[0] != '\0'
              ? measure_text_width(editor.font, candidate->annotation, 1.0f)
              : 0.0f;
      renderer2D_set_clip_rect(label_x, row_top - row_h * (float)(i + 1),
                               label_width, row_h);
      render_text_with_highlights(editor.font, candidate->text, label_x,
                                  row_y + 9.0f, vertico.input.text,
                                  is_selected ? CT.text : CT.text_dim);
      renderer2D_clear_clip_rect();
      if (annotation_width > 0.0f && annotation_width <= label_width) {
        renderer2D_set_clip_rect(label_x + label_width - annotation_width,
                                 row_top - row_h * (float)(i + 1),
                                 annotation_width, row_h);
        if (candidate->annotation[0] != '\0')
          text(editor.font, candidate->annotation,
               label_x + label_width - annotation_width, row_y - 12.0f,
               CT.comment);
        renderer2D_clear_clip_rect();
      }
    } else {
      render_text_with_highlights(editor.font, candidate->text, cx, row_y,
                                  vertico.input.text,
                                  is_selected ? CT.text : CT.text_dim);
      if (candidate->variable_kind != VERTICO_VARIABLE_NONE) {
        const bool editing =
            vertico.variable_edit_mode &&
            strcmp(vertico.variable_edit_name, candidate->text) == 0;
        const char *value =
            editing ? vertico.variable_edit.text : candidate->variable_value;
        const float value_width =
            measure_text_width(editor.font, value, 1.0f) +
            (candidate->variable_kind == VERTICO_VARIABLE_STRING
                 ? measure_text_width(editor.font, "\"\"", 1.0f)
                 : 0.0f) +
            (editing ? 2.0f : 0.0f);
        const float value_x = cx + cw - value_width;
        const float name_width =
            measure_text_width(editor.font, candidate->text, 1.0f);
        const float type_width =
            measure_text_width(editor.font, candidate->annotation, 1.0f);
        const float type_x = cx + name_width + 12.0f;
        if (candidate->annotation[0] != '\0' &&
            type_x + type_width + 8.0f < value_x)
          text(editor.font, candidate->annotation, type_x, row_y, CT.comment);
        renderer2D_set_clip_rect(value_x, row_y - row_h * 0.5f, value_width,
                                 row_h);
        (void)draw_vertico_variable_value(candidate, value_x, row_y);
        renderer2D_clear_clip_rect();
      } else if (candidate->annotation[0] != '\0') {
        float ann_w =
            measure_text_width(editor.font, candidate->annotation, 1.0f);
        text(editor.font, candidate->annotation, cx + cw - ann_w, row_y,
             CT.comment);
      }
    }
  }
}

/// render_right_panel — implementation group
static void render_right_panel(Panel *panel, float px, float py, float pw,
                               float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  // split_y represents the exact pixel boundary between the two views
  float split_y = cy + ch * (1.0f - editor.inspector_fs_split);

  // Splitter Interaction (Mapped directly to the FileSystem titlebar)
  bool split_hovered = (s_ui_mx >= cx - PAD && s_ui_mx <= cx + cw + PAD &&
                        s_ui_my >= split_y - TITLE_H && s_ui_my <= split_y);

  if (split_hovered && s_ui_mclicked && s_ui_active_id == NULL) {
    double now = glfwGetTime();
    if (editor.fs_collapsed) {
      editor.fs_collapsed = false;
      editor.fs_split_start = editor.inspector_fs_split;
      editor.fs_split_target =
          editor.fs_split_saved > 0.0f ? editor.fs_split_saved : 0.5f;
      editor.fs_anim_t = 0.0f;
    } else if (now - editor.last_tab_click_time < 0.3) {
      editor.fs_collapsed = true;
      editor.fs_split_saved = editor.inspector_fs_split;
      editor.fs_split_start = editor.inspector_fs_split;
      editor.fs_split_target = 1.0f - (TITLE_H / ch);
      editor.fs_anim_t = 0.0f;
    } else {
      s_ui_active_id = &editor.inspector_fs_split;
      s_ui_drag_start_val = editor.inspector_fs_split;
      s_ui_drag_start_y = (float)s_ui_my;
    }
    editor.last_tab_click_time = now;
  }

  if (s_ui_active_id == &editor.inspector_fs_split) {
    float delta = ((float)s_ui_my - s_ui_drag_start_y) / ch;
    float max_split = 1.0f - (TITLE_H / ch);
    editor.inspector_fs_split =
        clampf(s_ui_drag_start_val - delta, 0.1f, max_split);
    editor.fs_split_target = editor.inspector_fs_split;
    editor.fs_anim_t = 1.0f;
    editor.fs_collapsed = false;
    split_y = cy + ch * (1.0f - editor.inspector_fs_split);
  }

  float insp_ch = (cy + ch) - split_y;
  if (insp_ch > 20.0f) {
    /* Rows scrolled out of view must not answer the pointer. */
    const bool inside = ui_hovered(px, split_y, pw, insp_ch);
    const double pointer_y = s_ui_my;
    if (!inside)
      s_ui_my = -100000.0;
    s_inspector_end = split_y + s_inspector_scroll;
    renderer2D_set_clip_rect(px, split_y, pw, insp_ch);
    render_inspector_content(cx, split_y + s_inspector_scroll, cw, insp_ch);
    renderer2D_clear_clip_rect();
    s_ui_my = pointer_y;
    const float hidden = split_y + s_inspector_scroll - s_inspector_end;
    s_inspector_scroll = clampf(s_inspector_scroll, 0.0f, fmaxf(0.0f, hidden));
  }

  float fs_ch = split_y - cy;
  if (fs_ch > 20.0f) {
    render_filesystem_content(cx, cy, cw, fs_ch);
  }
}

static int32_t hierarchy_selection_node(const TreeViewItem *item) {
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return -1;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (item->tag == 0 && strcmp(node->name, "Material") == 0 &&
      node->parent >= 0)
    return node->parent;
  return node_idx;
}

static void hierarchy_clear_selection(void) {
  for (int i = 0; i < scene->tree.count; i++) {
    scene->tree.nodes[i].selected = false;
    scene->tree.nodes[i].selected_group = false;
  }
}

static bool
hierarchy_apply_selection_effect(ObsMonadHierarchySelectionAction action,
                                 SceneNode *node) {
  if (!node || action == OBS_MONAD_HIERARCHY_SELECT_RANGE)
    return false;
  bool clear_others = false;
  bool next_selected = false;
  bool next_selected_group = false;
  const bool is_group = node->kind != OBS_SCENE_NODE_CAMERA &&
                        node->mesh_index < 0 && node->sdf_index < 0;
  if (!obs_monad_live_editor_hierarchy_node_selection(
          action, node->selected, is_group, &clear_others, &next_selected,
          &next_selected_group))
    return false;
  if (clear_others)
    hierarchy_clear_selection();
  node->selected = next_selected;
  node->selected_group = next_selected_group;
  return true;
}

typedef struct {
  float min_x, min_y, max_x, max_y;
  bool valid;
} EditorScreenBounds;

static bool editor_project_point(const vec3 point, vec2 screen) {
  float x = 0.0f;
  float y = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&x, &y, &width, &height);
  if (width <= 0.0f || height <= 0.0f)
    return false;
  mat4 view_projection;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, view_projection);
  vec4 world = {point[0], point[1], point[2], 1.0f};
  vec4 clip;
  glm_mat4_mulv(view_projection, world, clip);
  if (clip[3] <= 0.00001f)
    return false;
  screen[0] = x + (clip[0] / clip[3] * 0.5f + 0.5f) * width;
  screen[1] = y + (0.5f - clip[1] / clip[3] * 0.5f) * height;
  return true;
}

bool editor_snap_cursor_selected_mesh_for_platform(int platform) {
  if (!scene || !context.window || context.drawExtent.width == 0 ||
      context.drawExtent.height == 0)
    return false;
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
    return false;
  Mesh *mesh = &scene->meshes.items[mesh_index];
  vec3 local_center;
  for (int axis = 0; axis < 3; ++axis)
    local_center[axis] = (mesh->aabbMin[axis] + mesh->aabbMax[axis]) * 0.5f;
  vec4 local = {local_center[0], local_center[1], local_center[2], 1.0f};
  vec4 world;
  glm_mat4_mulv(mesh->model, local, world);
  vec3 world_center = {world[0], world[1], world[2]};
  vec2 pixel;
  if (!editor_project_point(world_center, pixel))
    return false;
  int window_width = 0;
  int window_height = 0;
  glfwGetWindowSize(context.window, &window_width, &window_height);
  if (window_width <= 0 || window_height <= 0)
    return false;
  const double window_x =
      pixel[0] * (double)window_width / context.drawExtent.width;
  const double window_y =
      pixel[1] * (double)window_height / context.drawExtent.height;
  if (platform == GLFW_PLATFORM_WAYLAND) {
    if (glfwGetInputMode(context.window, GLFW_CURSOR) != GLFW_CURSOR_NORMAL)
      return false;
    int framebuffer_width = 0;
    int framebuffer_height = 0;
    glfwGetFramebufferSize(context.window, &framebuffer_width,
                           &framebuffer_height);
    if (framebuffer_width <= 0 || framebuffer_height <= 0)
      return false;
    editor_mouse_move(window_x * (double)framebuffer_width / window_width,
                      (window_height - window_y) * (double)framebuffer_height /
                          window_height);
    return true;
  }
  if (!obs_cursor_set_position(window_x, window_height - window_y)) {
    return false;
  }
  return true;
}

bool editor_snap_cursor_selected_mesh(void) {
  return editor_snap_cursor_selected_mesh_for_platform(glfwGetPlatform());
}

static void editor_screen_bounds_include(EditorScreenBounds *bounds,
                                         const vec3 local_min,
                                         const vec3 local_max, mat4 model) {
  EditorScreenBounds projected = {0};
  for (int corner = 0; corner < 8; ++corner) {
    vec4 local = {(corner & 1) ? local_max[0] : local_min[0],
                  (corner & 2) ? local_max[1] : local_min[1],
                  (corner & 4) ? local_max[2] : local_min[2], 1.0f};
    vec4 world4;
    glm_mat4_mulv(model, local, world4);
    vec3 world = {world4[0], world4[1], world4[2]};
    vec2 screen;
    if (!editor_project_point(world, screen))
      return;
    if (!projected.valid) {
      projected.min_x = projected.max_x = screen[0];
      projected.min_y = projected.max_y = screen[1];
      projected.valid = true;
    } else {
      projected.min_x = fminf(projected.min_x, screen[0]);
      projected.min_y = fminf(projected.min_y, screen[1]);
      projected.max_x = fmaxf(projected.max_x, screen[0]);
      projected.max_y = fmaxf(projected.max_y, screen[1]);
    }
  }
  if (!projected.valid)
    return;
  if (!bounds->valid) {
    *bounds = projected;
    return;
  }
  bounds->min_x = fminf(bounds->min_x, projected.min_x);
  bounds->min_y = fminf(bounds->min_y, projected.min_y);
  bounds->max_x = fmaxf(bounds->max_x, projected.max_x);
  bounds->max_y = fmaxf(bounds->max_y, projected.max_y);
}

static bool editor_scene_node_visible(int32_t index) {
  for (int32_t node = index; node >= 0; node = scene->tree.nodes[node].parent) {
    if (node >= scene->tree.count || !scene->tree.nodes[node].visible)
      return false;
  }
  return true;
}

static EditorScreenBounds
editor_scene_node_screen_bounds(const SceneNode *node) {
  EditorScreenBounds bounds = {0};
  if (!node)
    return bounds;
  if (node->mesh_index >= 0 &&
      node->mesh_index < (int32_t)scene->meshes.count) {
    const Mesh *mesh = &scene->meshes.items[node->mesh_index];
    editor_screen_bounds_include(&bounds, mesh->aabbMin, mesh->aabbMax,
                                 mesh->model);
  } else if (node->sdf_index >= 0 &&
             node->sdf_index < (int32_t)scene->sdf_count) {
    const SdfPrimitive *primitive = &scene->sdfs[node->sdf_index];
    vec3 extent;
    if (primitive->type == SDF_TYPE_SPHERE)
      glm_vec3_copy(
          (vec3){primitive->size[0], primitive->size[0], primitive->size[0]},
          extent);
    else
      glm_vec3_copy(
          (vec3){primitive->size[0], primitive->size[1], primitive->size[2]},
          extent);
    vec3 minimum = {-extent[0], -extent[1], -extent[2]};
    vec3 maximum = {extent[0], extent[1], extent[2]};
    mat4 model;
    glm_mat4_inv(primitive->inverseTransform, model);
    editor_screen_bounds_include(&bounds, minimum, maximum, model);
  }
  return bounds;
}

static bool editor_selection_box_clamp_to_viewport(float *x, float *y,
                                                   bool require_inside) {
  if (!x || !y)
    return false;
  float left = 0.0f;
  float bottom = 0.0f;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&left, &bottom, &width, &height);
  if (width <= 0.0f || height <= 0.0f ||
      (require_inside &&
       (*x < left || *x > left + width || *y < bottom || *y > bottom + height)))
    return false;
  *x = clampf(*x, left, left + width);
  *y = clampf(*y, bottom, bottom + height);
  return true;
}

void editor_selection_box_begin(float x, float y) {
  if (!editor_selection_box_clamp_to_viewport(&x, &y, true))
    return;
  hierarchy_clear_selection();
  inspector_deselect();
  s_selection_box_active = true;
  s_selection_box_start[0] = s_selection_box_current[0] = x;
  s_selection_box_start[1] = s_selection_box_current[1] = y;
}

void editor_selection_box_update(float x, float y) {
  if (!s_selection_box_active)
    return;
  float clamped_x = x;
  float clamped_y = y;
  if (!editor_selection_box_clamp_to_viewport(&clamped_x, &clamped_y, false))
    return;
  s_selection_box_current[0] = clamped_x;
  s_selection_box_current[1] = clamped_y;
}

bool editor_selection_box_active(void) { return s_selection_box_active; }

void editor_selection_box_end(float x, float y) {
  if (!s_selection_box_active)
    return;
  editor_selection_box_update(x, y);
  s_selection_box_active = false;
  x = s_selection_box_current[0];
  y = s_selection_box_current[1];
  const float x0 = fminf(s_selection_box_start[0], x);
  const float y0 = fminf(s_selection_box_start[1], y);
  const float x1 = fmaxf(s_selection_box_start[0], x);
  const float y1 = fmaxf(s_selection_box_start[1], y);
  bool drag_active = false;
  if (!obs_monad_live_editor_viewport_marquee_drag_active(
          x - s_selection_box_start[0], y - s_selection_box_start[1],
          &drag_active) ||
      !drag_active)
    return;
  bool contain = false;
  if (!obs_monad_live_editor_viewport_marquee_requires_containment(
          x >= s_selection_box_start[0], &contain))
    return;

  hierarchy_clear_selection();
  int32_t first_node = -1;
  int first_count = 0;
  int first_mesh = -1;
  int first_sdf = -1;
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if ((node->mesh_index < 0 && node->sdf_index < 0) ||
        !editor_scene_node_visible(i))
      continue;
    EditorScreenBounds bounds = editor_scene_node_screen_bounds(node);
    if (!bounds.valid)
      continue;
    bool selected = false;
    if (!obs_monad_live_editor_viewport_marquee_bounds_match(
            bounds.min_x, bounds.min_y, bounds.max_x, bounds.max_y, x0, y0, x1,
            y1, contain, &selected))
      return;
    if (!selected)
      continue;
    node->selected = true;
    node->selected_group = false;
    if (first_node < 0) {
      first_node = i;
      first_mesh = node->mesh_index;
      first_sdf = node->sdf_index;
    }
    ++first_count;
  }
  editor_hierarchy_promote_complete_gltfs(scene);
  editor.hierarchy.selected_index = first_node;
  (void)obs_monad_live_editor_hierarchy_anchor(&first_node, true);
  ObsMonadMarqueeTarget focus_target = OBS_MONAD_MARQUEE_TARGET_NONE;
  int focus_index = -1;
  bool marquee_gizmo_active = false;
  if (!obs_monad_live_editor_viewport_marquee_focus(
          first_count, first_mesh, first_sdf, &focus_target, &focus_index,
          &marquee_gizmo_active))
    return;
  if (focus_target == OBS_MONAD_MARQUEE_TARGET_MESH) {
    editor.inspector.selected_mesh_index = focus_index;
    g_selected_sdf_index = -1;
  } else if (focus_target == OBS_MONAD_MARQUEE_TARGET_SDF) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = focus_index;
  } else {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = -1;
  }
  gizmo.active = marquee_gizmo_active;
  if (focus_target == OBS_MONAD_MARQUEE_TARGET_NONE)
    inspector_deselect();
}

static bool hierarchy_select_mesh_single(int mesh_index) {
  int32_t node_index = -1;
  if (mesh_index >= 0) {
    for (int i = 1; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mesh_index) {
        node_index = i;
        break;
      }
    }
  }
  ObsMonadHierarchySelectionAction action;
  if (!obs_monad_live_editor_hierarchy_selection(node_index, false, false, -1,
                                                 &action) ||
      action != OBS_MONAD_HIERARCHY_SELECT_SINGLE)
    return false;
  if (node_index >= 0) {
    SceneNode *node = &scene->tree.nodes[node_index];
    if (!hierarchy_apply_selection_effect(action, node))
      return false;
  } else
    hierarchy_clear_selection();
  return obs_monad_live_editor_hierarchy_anchor(&node_index, true);
}

static void hierarchy_sync_active_selection(int preferred);

static bool hierarchy_select_additive_node(int32_t node_index) {
  if (node_index < 0 || node_index >= scene->tree.count)
    return false;
  SceneNode *node = &scene->tree.nodes[node_index];
  ObsMonadHierarchySelectionAction action;
  if (!obs_monad_live_editor_hierarchy_selection(node_index, false, true, -1,
                                                 &action) ||
      action != OBS_MONAD_HIERARCHY_SELECT_APPEND ||
      !hierarchy_apply_selection_effect(action, node))
    return false;
  editor.hierarchy.selected_index = node_index;
  editor_hierarchy_promote_complete_gltfs(scene);
  if (!obs_monad_live_editor_hierarchy_anchor(&node_index, true))
    return false;
  (void)editor_set_inspector_mode("default");
  hierarchy_sync_active_selection(node_index);
  return true;
}

bool hierarchy_select_additive_mesh(int mesh_index) {
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].mesh_index == mesh_index)
      return hierarchy_select_additive_node(i);
  return false;
}

bool hierarchy_select_additive_sdf(int sdf_index) {
  for (int32_t i = 1; i < scene->tree.count; ++i)
    if (scene->tree.nodes[i].sdf_index == sdf_index)
      return hierarchy_select_additive_node(i);
  return false;
}

static bool hierarchy_modifier_down(int key_a, int key_b) {
  return glfwGetKey(context.window, key_a) == GLFW_PRESS ||
         glfwGetKey(context.window, key_b) == GLFW_PRESS;
}

static void hierarchy_sync_active_selection(int preferred) {
  if (preferred >= 0 && preferred < scene->tree.count) {
    SceneNode *node = &scene->tree.nodes[preferred];
    if (node->kind == OBS_SCENE_NODE_CAMERA && node->selected) {
      editor.hierarchy.selected_index = preferred;
      editor.inspector.selected_mesh_index = -1;
      g_selected_sdf_index = -1;
      gizmo.active = false;
      return;
    }
    if (node->selected_group) {
      for (size_t g = 0; g < scene->gltf_instance_count; ++g) {
        GLTFInstance *instance = &scene->gltf_instances[g];
        const int32_t first = (int32_t)instance->mesh_start_index;
        const int32_t end = first + (int32_t)instance->mesh_count;
        for (int32_t c = node->first_child; c >= 0;
             c = scene->tree.nodes[c].next_sibling) {
          const int32_t mesh = scene->tree.nodes[c].mesh_index;
          if (mesh >= first && mesh < end) {
            (void)editor_set_inspector_mode("default");
            inspector_select_mesh_internal(first);
            return;
          }
        }
      }
    }
    if (node->selected && node->mesh_index >= 0) {
      (void)editor_set_inspector_mode("default");
      inspector_select_mesh_internal(node->mesh_index);
      return;
    }
    if (node->selected && node->sdf_index >= 0) {
      editor.inspector.selected_mesh_index = -1;
      g_selected_sdf_index = node->sdf_index;
      gizmo.active = true;
      return;
    }
  }
  for (int i = 0; i < scene->tree.count; ++i) {
    SceneNode *group = &scene->tree.nodes[i];
    if (!group->selected || !group->selected_group)
      continue;
    for (size_t g = 0; g < scene->gltf_instance_count; ++g) {
      GLTFInstance *instance = &scene->gltf_instances[g];
      const int32_t first = (int32_t)instance->mesh_start_index;
      const int32_t end = first + (int32_t)instance->mesh_count;
      for (int32_t c = group->first_child; c >= 0;
           c = scene->tree.nodes[c].next_sibling) {
        const int32_t mesh = scene->tree.nodes[c].mesh_index;
        if (mesh >= first && mesh < end) {
          (void)editor_set_inspector_mode("default");
          inspector_select_mesh_internal(first);
          return;
        }
      }
    }
  }
  for (int i = 0; i < scene->tree.count; i++) {
    SceneNode *node = &scene->tree.nodes[i];
    if (node->selected && node->mesh_index >= 0) {
      (void)editor_set_inspector_mode("default");
      inspector_select_mesh_internal(node->mesh_index);
      return;
    }
  }
  inspector_deselect();
}

static void hier_on_select(int index, const TreeViewItem *item) {
  int32_t clicked_idx = (int32_t)(uintptr_t)item->user_data;
  if (clicked_idx < 0 || clicked_idx >= scene->tree.count)
    return;
  int32_t node_idx = hierarchy_selection_node(item);
  if (node_idx < 0)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  SceneNode *clicked_node = &scene->tree.nodes[clicked_idx];
  SceneNode *material_parent = NULL;
  if (item->tag == 0 && strcmp(clicked_node->name, "Material") == 0 &&
      clicked_node->parent >= 0)
    material_parent = &scene->tree.nodes[clicked_node->parent];

  bool control =
      hierarchy_modifier_down(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL);
  bool shift =
      hierarchy_modifier_down(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT);
  int32_t anchor = -1;
  if (!obs_monad_live_editor_hierarchy_anchor(&anchor, false)) {
    fprintf(stderr, "Monad hierarchy anchor is unavailable\n");
    return;
  }
  int32_t anchor_row = -1;
  for (int i = 0; i < s_hier_item_count; ++i) {
    if (s_hier_selection_nodes[i] == anchor) {
      anchor_row = i;
      break;
    }
  }
  ObsMonadHierarchySelectionAction selection_action;
  if (!obs_monad_live_editor_hierarchy_selection(
          node_idx, control, shift, anchor_row, &selection_action)) {
    fprintf(stderr, "Monad hierarchy selection policy failed\n");
    return;
  }
  if (selection_action == OBS_MONAD_HIERARCHY_SELECT_RANGE) {
    int32_t first_row = -1;
    int32_t last_row = -1;
    if (!obs_monad_live_editor_hierarchy_range_bounds(
            anchor_row, index, s_hier_item_count, &first_row, &last_row) ||
        first_row < 0) {
      fprintf(stderr, "Monad hierarchy range policy failed\n");
      return;
    }
    editor_hierarchy_add_range(&scene->tree, s_hier_selection_nodes,
                               s_hier_item_count, first_row, last_row);
  } else {
    if (!hierarchy_apply_selection_effect(selection_action, node)) {
      fprintf(stderr, "Monad hierarchy node selection policy failed\n");
      return;
    }
  }
  editor_hierarchy_promote_complete_gltfs(scene);
  hierarchy_sync_active_selection(node_idx);

  // Synthetic nodes (Skeleton tag=1, Collider tag=2) store the PARENT mesh
  // node index in user_data. The node itself IS the mesh node.
  if (item->tag == 1) {
    if (node->mesh_index >= 0) {
      hierarchy_sync_active_selection(node_idx);
      (void)editor_set_inspector_mode("skeleton");
    }
    return;
  }
  if (item->tag == 2) {
    if (node->mesh_index >= 0) {
      hierarchy_sync_active_selection(node_idx);
      (void)editor_set_inspector_mode("collider");
    }
    return;
  }

  // Material children map to their mesh for selection, but retain the
  // material-specific inspector mode so Delete removes the material rather
  // than the owning mesh.
  if (material_parent &&
      (material_parent->mesh_index >= 0 || material_parent->sdf_index >= 0)) {
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("material");
    if (material_parent->sdf_index >= 0)
      editor.hierarchy.selected_index = index;
    return;
  }

  // Real scene tree node (tag == 0)
  if (node->mesh_index >= 0) {
    // Regular mesh node
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("default");
  } else if (node->sdf_index >= 0) {
    // SDF node
    editor.hierarchy.selected_index = index;
    (void)editor_set_inspector_mode("default");
    hierarchy_sync_active_selection(node_idx);
  } else {
    // Group nodes remain independently selectable for visibility/deletion.
    hierarchy_sync_active_selection(node_idx);
    (void)editor_set_inspector_mode("default");
  }
}

static void hier_on_toggle_expand(int index, const TreeViewItem *item) {
  (void)index;
  if (item->tag == 1 || item->tag == 2)
    return; // Synthetic nodes never expand
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (!node)
    return;
  bool target_expanded = false;
  if (obs_monad_live_editor_hierarchy_expansion(node->expanded,
                                                &target_expanded))
    node->expanded = target_expanded;
}

static void update_effective_visibility(int32_t node_idx, bool parent_visible) {
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  bool effective = parent_visible && node->visible;

  if (node->mesh_index >= 0 && node->mesh_index < (int)scene->meshes.count) {
    scene->meshes.items[node->mesh_index].visible = effective;
  }

  int32_t child = node->first_child;
  while (child >= 0) {
    update_effective_visibility(child, effective);
    child = scene->tree.nodes[child].next_sibling;
  }
}

static void hier_on_toggle_visibility(int index, const TreeViewItem *item) {
  (void)index;
  if (item->tag == 1) {
    bool target_visible = false;
    if (obs_monad_live_editor_hierarchy_visibility(editor_show_bones,
                                                   &target_visible))
      editor_show_bones = target_visible;
    return;
  }
  int32_t node_idx = (int32_t)(uintptr_t)item->user_data;
  if (node_idx < 0 || node_idx >= scene->tree.count)
    return;
  SceneNode *node = &scene->tree.nodes[node_idx];
  if (node && node->kind != OBS_SCENE_NODE_CAMERA) {
    bool target_visible = false;
    if (!obs_monad_live_editor_hierarchy_visibility(node->visible,
                                                    &target_visible))
      return;
    node->visible = target_visible;
    update_effective_visibility(0, true);
    flushSdfSSBO();
    markMeshesSSBODirty(&context);
  }
}

static void toggle_selected_visibility(void) {
  bool found = false;
  bool any_visible = false;
  for (int i = 1; i < scene->tree.count; i++)
    if (scene->tree.nodes[i].selected &&
        scene->tree.nodes[i].kind != OBS_SCENE_NODE_CAMERA) {
      found = true;
      any_visible |= scene->tree.nodes[i].visible;
    }
  if (!found && editor.inspector.selected_mesh_index >= 0) {
    for (int i = 1; i < scene->tree.count; i++) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->mesh_index == editor.inspector.selected_mesh_index) {
        node->selected = true;
        found = true;
        any_visible = node->visible;
        break;
      }
    }
  }
  if (!found)
    return;
  bool target_visible = false;
  if (!obs_monad_live_editor_hierarchy_visibility(any_visible,
                                                  &target_visible) ||
      !scene_tree_set_selected_visibility(&scene->tree, target_visible))
    return;
  update_effective_visibility(0, true);
  flushSdfSSBO();
  markMeshesSSBODirty(&context);
}

static void render_hierarchy(Panel *panel, float px, float py, float pw,
                             float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  const char *asset_path = obs_scene_buffer_path(obs_scene_buffer_current());
  const char *asset_ext = asset_path ? strrchr(asset_path, '.') : NULL;
  const bool gltf_preview = asset_ext && (strcasecmp(asset_ext, ".gltf") == 0 ||
                                          strcasecmp(asset_ext, ".glb") == 0);
  float tree_top = cy + ch;
  if (gltf_preview) {
    const float button_w = 78.0f;
    const float button_h = 22.0f;
    const float button_x = cx + cw - button_w;
    const float button_y = cy + ch - button_h;
    const bool hovered = s_ui_mx >= button_x &&
                         s_ui_mx <= button_x + button_w &&
                         s_ui_my >= button_y && s_ui_my <= button_y + button_h;
    const Color fill = hovered ? CT.accent : CT.button;
    exQuad2D((vec2){button_x, button_y}, (vec2){button_w, button_h},
             (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, fill, fill);
    text(editor.font, "Import", button_x + 20.0f,
         button_y + button_h * 0.5f - 2.0f, CT.text);
    tree_top = button_y - 4.0f;
    if (hovered && s_ui_mclicked) {
      const size_t path_length =
          strnlen(asset_path, sizeof(s_gltf_import_path));
      if (path_length && path_length < sizeof(s_gltf_import_path)) {
        memcpy(s_gltf_import_path, asset_path, path_length + 1);
        s_gltf_import_pending = true;
      } else {
        message(MSG_ERROR, "glTF path is too long to import");
      }
    }
  }

  if (scene->tree.count <= 1) {
    ObsSceneBuffer *buffer = obs_scene_buffer_current();
    const ObsSceneAssetState asset_state = obs_scene_buffer_asset_state(buffer);
    const char *empty_message =
        asset_state == OBS_SCENE_ASSET_LOADING  ? "Loading asset…"
        : asset_state == OBS_SCENE_ASSET_FAILED ? "Asset load failed"
                                                : "Scene is empty";
    text(editor.font, empty_message, cx, cy + ch - PAD, CT.text_dim);
    return;
  }

  // ── Build flat display list via iterative DFS from root's children ───
  // We store (node_index, depth) pairs on the stack. The root node (index 0)
  // is virtual and never displayed — we start from its children.
  int item_count = 0;

  typedef struct {
    int32_t idx;
    int32_t depth;
    bool eff_vis;
    bool is_skel;
    bool is_collider;
  } StackEntry;
  static StackEntry stack[SCENE_TREE_MAX_NODES];
  int top = 0;

  // Push root's children in reverse sibling order so first child renders first
  {
    // Collect siblings of root's first_child into a temp array
    static int32_t rev[SCENE_TREE_MAX_NODES];
    int rev_count = 0;
    int32_t c = scene->tree.nodes[0].first_child;
    while (c >= 0 && rev_count < SCENE_TREE_MAX_NODES) {
      rev[rev_count++] = c;
      c = scene->tree.nodes[c].next_sibling;
    }
    // Push in reverse so first child is popped first
    for (int i = rev_count - 1; i >= 0; i--) {
      if (top < SCENE_TREE_MAX_NODES) {
        stack[top].idx = rev[i];
        stack[top].depth = 0;
        stack[top].eff_vis = true;
        stack[top].is_skel = false;
        stack[top].is_collider = false;
        top++;
      }
    }
  }

  while (top > 0 && item_count < SCENE_TREE_MAX_NODES) {
    StackEntry e = stack[--top]; // pop — read BEFORE any push
    int32_t node_idx = e.idx;
    int32_t d = e.depth;
    bool parent_eff_vis = e.eff_vis;
    bool is_skel_node = e.is_skel;

    SceneNode *node = &scene->tree.nodes[node_idx];
    bool is_collider_node = e.is_collider;
    bool is_sdf_node = (node->sdf_index >= 0 && node->mesh_index == -1 &&
                        strcmp(node->name, "Material") != 0 &&
                        strcmp(node->name, "Scene") != 0);
    bool is_camera_node = node->kind == OBS_SCENE_NODE_CAMERA;
    bool is_group = (node->mesh_index < 0 && !is_sdf_node && !is_camera_node);
    bool has_skel = false;
    bool has_collider = false;

    if (!is_group && node->mesh_index >= 0 &&
        node->mesh_index < (int)scene->meshes.count) {
      Mesh *m = &scene->meshes.items[node->mesh_index];
      if (m->jointCount > 0 || m->morphCount > 0)
        has_skel = true;
      if (m->collider_type > 0)
        has_collider = true;
    }

    bool has_tree_children = (node->first_child >= 0);
    bool curr_eff_vis = parent_eff_vis && node->visible;

    TreeViewItem *tv = &s_hier_items[item_count++];
    tv->orange_selection = true;

    if (is_collider_node) {
      tv->name = "Collider";
      tv->type = TREE_ITEM_FILE;
      tv->tag = 2;
      tv->depth = d;
      tv->expanded = false;
      tv->selected =
          (node->mesh_index == editor.inspector.selected_mesh_index &&
           s_inspector_show_collider_only);
      tv->selected |= node->selected;
      tv->icon_expanded = editor.file_manager.icon_arrow_down;
      tv->icon_collapsed = editor.file_manager.icon_arrow_right;
      {
        int32_t col_icon = s_icon_col_cube;
        if (node->mesh_index >= 0 &&
            node->mesh_index < (int)scene->meshes.count) {
          int ct = scene->meshes.items[node->mesh_index].collider_type;
          if (ct == 2)
            col_icon = s_icon_col_sphere;
          else if (ct == 3)
            col_icon = s_icon_col_capsule;
        }
        tv->icon_leaf = col_icon;
      }
      tv->icon_tint = CT.collision;
      tv->show_dot = false;
      tv->has_visibility = false;
      tv->user_data = (void *)(uintptr_t)node_idx;
    } else if (is_skel_node) {
      tv->name = "Skeleton";
      tv->type = TREE_ITEM_FILE;
      tv->tag = 1; // 1 = Skeleton
      tv->depth = d;
      tv->expanded = false;
      tv->selected =
          (node->mesh_index == editor.inspector.selected_mesh_index &&
           s_inspector_show_skeleton_only);
      tv->selected |= node->selected;
      tv->icon_expanded = editor.file_manager.icon_arrow_down;
      tv->icon_collapsed = editor.file_manager.icon_arrow_right;
      tv->icon_leaf = s_icon_skeleton;
      tv->icon_tint = (Color){1.0f, 1.0f, 1.0f, 1.0f};
      tv->show_dot = false;
      tv->has_visibility = true;
      tv->is_visible = editor_show_bones;
      tv->effective_visible = curr_eff_vis && editor_show_bones;
      tv->icon_visible = s_icon_visible;
      tv->icon_hidden = s_icon_hidden;
      tv->user_data = (void *)(uintptr_t)node_idx;
    } else {
      tv->name = node->name;
      tv->type = (is_group || is_sdf_node || has_skel || has_collider ||
                  has_tree_children)
                     ? TREE_ITEM_GROUP
                     : TREE_ITEM_FILE;
      if (is_group && strcmp(node->name, "Material") == 0)
        tv->type = TREE_ITEM_FILE;
      tv->tag = 0; // 0 = Standard Node
      tv->depth = d;
      tv->expanded = node->expanded;
      tv->selected =
          is_camera_node
              ? (editor.hierarchy.selected_index == node_idx && node->selected)
              : (!is_group && !is_sdf_node &&
                 node->mesh_index == editor.inspector.selected_mesh_index &&
                 !s_inspector_show_skeleton_only &&
                 !s_inspector_show_material_only &&
                 !s_inspector_show_collider_only);
      tv->selected |= node->selected;
      if (is_sdf_node && node->sdf_index == g_selected_sdf_index &&
          !s_inspector_show_material_only) {
        tv->selected = true;
      }
      if (is_group && strcmp(node->name, "Material") == 0 &&
          node->parent >= 0) {
        SceneNode *parent_node = &scene->tree.nodes[node->parent];
        if (parent_node->mesh_index == editor.inspector.selected_mesh_index &&
            s_inspector_show_material_only) {
          tv->selected = true;
        } else if (parent_node->sdf_index == g_selected_sdf_index &&
                   s_inspector_show_material_only) {
          tv->selected = true;
        }
      }
      tv->icon_expanded = editor.file_manager.icon_arrow_down;
      tv->icon_collapsed = editor.file_manager.icon_arrow_right;

      if (is_camera_node) {
        tv->icon_leaf = s_icon_camera;
      } else if (is_group) {
        if (strcmp(node->name, "Material") == 0) {
          tv->icon_leaf = s_icon_material;
        } else {
          tv->icon_leaf = s_icon_group;
        }
      } else if (is_sdf_node) {
        if (scene->sdfs[node->sdf_index].type == SDF_TYPE_TERRAIN) {
          tv->icon_leaf = s_icon_world;
        } else {
          tv->icon_leaf = s_icon_sdf;
        }
      } else {
        tv->icon_leaf = s_icon_mesh;
      }

      bool is_gltf_root =
          is_group && node->parent == 0 && strcmp(node->name, "Material") != 0;
      tv->icon_tint =
          is_camera_node ? CT.accent
          : is_group
              ? (is_gltf_root ? CT.gltf : CT.accent)
              : (is_sdf_node ? CT.success : (Color){1.0f, 1.0f, 1.0f, 1.0f});
      if (is_group && strcmp(node->name, "Material") == 0)
        tv->icon_tint = CT.red;
      tv->show_dot = false;
      tv->has_visibility = !is_camera_node;
      tv->is_visible = node->visible;
      tv->effective_visible = curr_eff_vis;
      tv->icon_visible = s_icon_visible;
      tv->icon_hidden = s_icon_hidden;
      tv->user_data = (void *)(uintptr_t)node_idx;

      if (!is_group && node->mesh_index >= 0 &&
          node->mesh_index < (int)scene->meshes.count) {
        Mesh *m = &scene->meshes.items[node->mesh_index];
        tv->dot_color = (m->alpha_mode == 0)   ? CT.success
                        : (m->alpha_mode == 1) ? CT.error
                                               : CT.warning;
      } else {
        tv->dot_color = CT.accent;
      }
    }

    // Push children in reverse sibling order when this node is expanded
    if (!is_skel_node && !is_collider_node && node->expanded) {
      // Push synthetic collider node (popped before skeleton, so it appears
      // above it)
      if (!is_group && node->mesh_index >= 0 &&
          node->mesh_index < (int)scene->meshes.count) {
        Mesh *m = &scene->meshes.items[node->mesh_index];
        if (m->collider_type > 0) {
          if (top < SCENE_TREE_MAX_NODES) {
            stack[top].idx = node_idx;
            stack[top].depth = d + 1;
            stack[top].eff_vis = curr_eff_vis;
            stack[top].is_skel = false;
            stack[top].is_collider = true;
            top++;
          }
        }
      }
      // Push synthetic skeleton node first (so it gets popped last, appearing
      // below children)
      if (!is_group && node->mesh_index >= 0 &&
          node->mesh_index < (int)scene->meshes.count) {
        Mesh *m = &scene->meshes.items[node->mesh_index];
        if (m->jointCount > 0 || m->morphCount > 0) {
          if (top < SCENE_TREE_MAX_NODES) {
            stack[top].idx = node_idx;
            stack[top].depth = d + 1;
            stack[top].eff_vis = curr_eff_vis;
            stack[top].is_skel = true;
            stack[top].is_collider = false;
            top++;
          }
        }
      }

      int32_t children[256];
      int child_count = 0;
      int32_t cc = node->first_child;
      while (cc >= 0 && child_count < 256) {
        children[child_count++] = cc;
        cc = scene->tree.nodes[cc].next_sibling;
      }
      for (int i = child_count - 1; i >= 0; i--) {
        if (top < SCENE_TREE_MAX_NODES) {
          stack[top].idx = children[i];
          stack[top].depth = d + 1;
          stack[top].eff_vis = curr_eff_vis;
          stack[top].is_skel = false;
          top++;
        }
      }
    }
  }

  // Sync selected index into hier state
  s_hier_item_count = item_count;
  for (int i = 0; i < item_count; ++i)
    s_hier_selection_nodes[i] = hierarchy_selection_node(&s_hier_items[i]);
  s_hier_tree_state.selected_index = -1;
  for (int i = 0; i < item_count; i++) {
    if (s_hier_items[i].selected) {
      s_hier_tree_state.selected_index = i;
      break;
    }
  }

  static const TreeViewCallbacks hier_cb = {
      .on_select = hier_on_select,
      .on_toggle_expand = hier_on_toggle_expand,
      .on_toggle_visibility = hier_on_toggle_visibility,
  };

  tree_view_render(&s_hier_tree_state, s_hier_items, item_count, cx, cy, cw, ch,
                   tree_top, editor.font, s_ui_mx, s_ui_my, s_ui_mdown,
                   s_ui_mclicked, NULL, &hier_cb);

  if (s_hier_needs_scroll) {
    s_hier_needs_scroll = false;
    for (int i = 0; i < item_count; i++) {
      if (s_hier_items[i].selected) {
        float lh = editor.font->ascent - editor.font->descent + 11.0f;
        float target_y_pos = i * lh;
        float view_h = ch;
        float scroll_y = s_hier_tree_state.scroll_target;
        float target_scroll = scroll_y;
        if (!obs_monad_live_editor_tree_selection_scroll_target(
                target_y_pos, lh, view_h, scroll_y, &target_scroll)) {
          fprintf(stderr, "Monad hierarchy auto-scroll policy failed\n");
        } else if (target_scroll != scroll_y) {
          s_hier_tree_state.scroll_start = s_hier_tree_state.scroll_y;
          s_hier_tree_state.scroll_target = target_scroll;
          s_hier_tree_state.scroll_t = 0.0f;
        }
        break;
      }
    }
  }
}

/// File Manager
// Native POSIX case-insensitive sort, prioritizing folders
static int compare_file_items(const void *a, const void *b) {
  const FileItem *fa = (const FileItem *)a;
  const FileItem *fb = (const FileItem *)b;
  if (fa->type != fb->type)
    return fa->type == FILE_ITEM_DIR ? -1 : 1;
  return strcasecmp(fa->name, fb->name);
}

// Deep recursive scanner matching the Godot Tree topology
/// scan_dir_recursive — implementation group
static void scan_dir_recursive(FileManagerState *s, const char *path,
                               int depth) {
  DIR *dir = opendir(path);
  if (!dir)
    return;

  FileItem *local_items = malloc(256 * sizeof(FileItem));
  int local_count = 0;

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL && local_count < 256) {
    if (entry->d_name[0] == '.')
      continue; // skip hidden

    FileItem *item = &local_items[local_count++];
    strncpy(item->name, entry->d_name, sizeof(item->name) - 1);
    item->name[sizeof(item->name) - 1] = '\0';
    snprintf(item->full_path, sizeof(item->full_path), "%s/%s", path,
             entry->d_name);
    item->depth = depth;

    struct stat st;
    if (stat(item->full_path, &st) == 0) {
      item->type = S_ISDIR(st.st_mode) ? FILE_ITEM_DIR : FILE_ITEM_FILE;
      item->size_bytes = (size_t)st.st_size;
    } else {
      item->type = FILE_ITEM_FILE;
      item->size_bytes = 0;
    }

    item->expanded = false;
    if (item->type == FILE_ITEM_DIR) {
      bool expanded = false;
      if (obs_monad_live_editor_filesystem_tree_command(
              "contains", item->full_path, &expanded))
        item->expanded = expanded;
    }
  }
  closedir(dir);

  if (local_count > 1) {
    qsort(local_items, local_count, sizeof(FileItem), compare_file_items);
  }

  // Append sorted items to master list, and immediately recurse if expanded!
  for (int i = 0; i < local_count; i++) {
    if (s->item_count >= FILE_MANAGER_MAX_ITEMS)
      break;
    s->items[s->item_count] = local_items[i];
    s->item_count++;

    if (local_items[i].expanded) {
      scan_dir_recursive(s, local_items[i].full_path, depth + 1);
    }
  }
  free(local_items);
}

bool file_manager_navigate(const char *path) {
  FileManagerState *s = &editor.file_manager;
  if (strcmp(s->current_path, path) != 0) {
    bool ignored = false;
    (void)obs_monad_live_editor_filesystem_tree_command("clear", "", &ignored);
  }
  s->item_count = 0;
  strncpy(s->current_path, path, sizeof(s->current_path) - 1);
  s->current_path[sizeof(s->current_path) - 1] = '\0';
  scan_dir_recursive(s, s->current_path, 0);
  return true;
}

static const char *file_manager_default_root(void) {
  DIR *assets = opendir("./assets");
  if (assets) {
    closedir(assets);
    return "./assets";
  }
  return ".";
}

void file_manager_refresh(void) {
  FileManagerState *s = &editor.file_manager;
  s->item_count = 0;
  // Prefer project assets; source-only checkouts can use the working tree.
  if (s->current_path[0] == '\0') {
    strncpy(s->current_path, file_manager_default_root(),
            sizeof(s->current_path) - 1);
  }
  scan_dir_recursive(s, s->current_path, 0);
}

/// Keybinding callbacks

static bool world_to_screen(vec3 world, vec2 out_screen) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  vec4 clip;
  vec4 w4 = {world[0], world[1], world[2], 1.0f};
  glm_mat4_mulv(vp, w4, clip);
  if (clip[3] <= 0.0f)
    return false;
  float ndcX = clip[0] / clip[3];
  float ndcY = clip[1] / clip[3];
  out_screen[0] = (ndcX * 0.5f + 0.5f) * sw;
  out_screen[1] = (0.5f - ndcY * 0.5f) * sh;
  return true;
}

bool editor_is_grabbing_mesh(int mesh_index) {
  if (!s_grab_active)
    return false;
  if (s_group_grab_active) {
    for (int i = 0; i < s_group_grab_member_count; ++i)
      if (s_group_grab_members[i].mesh_index == mesh_index)
        return true;
  }
  return s_grab_mesh_index == mesh_index;
}

static void editor_apply_group_grab_extras(mat4 transform) {
  if (!s_group_grab_active || !scene)
    return;
  for (int i = 1; i < s_group_grab_member_count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    Mesh *mesh = &scene->meshes.items[member->mesh_index];
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    mat4 world;
    glm_mat4_mul(transform, member->initial_model, world);
    if (instance && editor_gltf_group_is_selected(instance)) {
      mat4 root;
      glm_mat4_mul(transform, member->initial_root, root);
      glm_mat4_copy(root, instance->instance_transform);
      (void)editor_gltf_rebuild_instance_transforms(instance);
    } else if (instance) {
      const int32_t node_index =
          editor_gltf_mesh_node(instance, member->mesh_index);
      mat4 parent, inverse_parent, local;
      if (editor_gltf_parent_world(instance, node_index, parent)) {
        glm_mat4_inv(parent, inverse_parent);
        glm_mat4_mul(inverse_parent, world, local);
        editor_gltf_store_node_local(instance, node_index, mesh, local);
        editor_gltf_store_node_world(instance, node_index, world);
      }
      glm_mat4_copy(world, mesh->model);
      physics_set_transform(mesh);
    } else {
      mat4 local;
      glm_mat4_mul(transform, member->initial_local, local);
      glm_mat4_copy(world, mesh->model);
      glm_mat4_copy(local, mesh->local_transform);
      physics_set_transform(mesh);
    }
  }
  for (int i = 0; i < s_group_grab_member_count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    if (!instance || !editor_gltf_group_is_selected(instance))
      continue;
    bool already_rebuilt = false;
    for (int previous = 0; previous < i; ++previous)
      if (find_gltf_instance_for_mesh(
              s_group_grab_members[previous].mesh_index) == instance) {
        already_rebuilt = true;
        break;
      }
    if (already_rebuilt)
      continue;
    mat4 root;
    glm_mat4_mul(transform, member->initial_root, root);
    glm_mat4_copy(root, instance->instance_transform);
    (void)editor_gltf_rebuild_instance_transforms(instance);
  }
  markMeshesSSBODirty(&context);
}

void apply_grab_update(void) {
  if (!s_grab_active)
    return;

  mat4 T;
  glm_mat4_identity(T);

  if (s_transform_mode == 0) { // Translate
    vec3 diff;
    glm_vec3_sub(s_grab_pivot, camera.position, diff);
    float dist = glm_vec3_norm(diff);
    float inv_tan = camera.projection_matrix[1][1];

    float px_to_world =
        (2.0f * dist) / ((float)context.drawExtent.height * inv_tan);

    float dx = ((float)s_ui_mx - s_grab_start_mx) * px_to_world;
    float dy = ((float)s_ui_my - s_grab_start_my) * px_to_world;

    dx = -dx;
    dy = -dy;

    vec3 delta = {0.0f, 0.0f, 0.0f};
    if (s_grab_custom_axis_active) {
      float distance = 0.0f;
      if (s_grab_exact_axis_apply) {
        distance = s_grab_exact_axis_value;
      } else {
        vec3 axis_end;
        glm_vec3_add(s_grab_pivot, s_grab_custom_axis, axis_end);
        vec2 pivot_screen, axis_screen;
        if (world_to_screen(s_grab_pivot, pivot_screen) &&
            world_to_screen(axis_end, axis_screen)) {
          const float height = (float)context.drawExtent.height;
          pivot_screen[1] = height - pivot_screen[1];
          axis_screen[1] = height - axis_screen[1];
          const float sx = axis_screen[0] - pivot_screen[0];
          const float sy = axis_screen[1] - pivot_screen[1];
          const float projected_length = sqrtf(sx * sx + sy * sy);
          if (projected_length > 1.0e-4f) {
            const float cursor_x = (float)s_ui_mx - s_grab_start_mx;
            const float cursor_y = s_grab_start_my - (float)s_ui_my;
            distance = (cursor_x * sx + cursor_y * sy) /
                       (projected_length * projected_length);
          } else {
            distance = (s_grab_start_my - (float)s_ui_my) * px_to_world;
          }
        }
      }
      if (s_grab_snap_step_m > 0.0f)
        distance = roundf(distance / s_grab_snap_step_m) * s_grab_snap_step_m;
      glm_vec3_scale(s_grab_custom_axis, distance, delta);
    } else if (s_grab_exact_axis_apply && s_grab_axis > 0 && s_grab_axis <= 3) {
      delta[s_grab_axis - 1] = s_grab_exact_axis_value;
    } else if (s_grab_axis == 0) {
      vec3 right, up;
      glm_vec3_cross(camera.front, camera.up, right);
      glm_vec3_normalize(right);
      glm_vec3_copy(camera.up, up);

      glm_vec3_scale(right, dx, right);
      glm_vec3_scale(up, dy, up);
      glm_vec3_add(right, up, delta);
    } else if (s_grab_axis == 1) {
      delta[0] = dx;
    } else if (s_grab_axis == 2) {
      delta[1] = dy;
    } else if (s_grab_axis == 3) {
      delta[2] = dx;
    }
    if (s_grab_snap_step_m > 0.0f && !s_grab_custom_axis_active) {
      if (s_grab_axis == 0) {
        for (int axis = 0; axis < 3; ++axis)
          delta[axis] =
              roundf(delta[axis] / s_grab_snap_step_m) * s_grab_snap_step_m;
      } else {
        const int axis = s_grab_axis - 1;
        delta[axis] =
            roundf(delta[axis] / s_grab_snap_step_m) * s_grab_snap_step_m;
      }
    }
    glm_translate(T, delta);
  } else if (s_transform_mode == 1) { // Rotate
    vec2 pivot_screen;
    float angle = 0.0f;
    if (world_to_screen(s_grab_pivot, pivot_screen)) {
      double curr_angle =
          atan2(s_ui_my - pivot_screen[1], s_ui_mx - pivot_screen[0]);
      angle = (float)(curr_angle - s_rot_start_angle);
    } else {
      angle = ((float)s_grab_start_mx - (float)s_ui_mx) * 0.01f;
    }

    vec3 axis = {0.0f, 0.0f, 0.0f};
    if (s_grab_axis == 0) {
      glm_vec3_sub(camera.position, s_grab_pivot, axis);
      glm_vec3_normalize(axis);
    } else if (s_grab_axis == 1) {
      axis[0] = -1.0f;
    } else if (s_grab_axis == 2) {
      axis[1] = 1.0f;
    } else if (s_grab_axis == 3) {
      axis[2] = 1.0f;
    }

    mat4 R;
    glm_mat4_identity(R);
    glm_rotate(R, angle, axis);

    // Revolve the matrix around the pivot point in world space
    mat4 T1, T2;
    glm_mat4_identity(T1);
    glm_translate(T1, s_grab_pivot);
    glm_mat4_identity(T2);
    vec3 neg_p = {-s_grab_pivot[0], -s_grab_pivot[1], -s_grab_pivot[2]};
    glm_translate(T2, neg_p);

    glm_mat4_mul(T1, R, T);
    glm_mat4_mul(T, T2, T);
  }

  if (editor.mesh_edit_mode && s_mesh_edit.moving &&
      s_grab_mesh_index == s_mesh_edit.mesh_index) {
    if (!editor_mesh_edit_apply_transform(T))
      message(MSG_ERROR, "Could not preview edited mesh geometry");
    return;
  }

  int mi = s_grab_mesh_index;
  int sdf_i = g_selected_sdf_index;
  if (mi >= 0 && mi < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mi];

    if (s_grab_is_bone) {
      mat4 new_override;
      glm_mat4_mul(T, s_grab_initial_bone_override, new_override);
      MeshBoneOverride *override =
          mesh_bone_override_get(m, (uint32_t)s_grab_local_j, false);
      if (!override)
        return;
      memcpy(override->world_offset, new_override, sizeof(mat4));
      mat4 new_world;
      glm_mat4_mul(T, s_grab_initial_model, new_world);
      memcpy(s_grab_osg->world_transforms[s_grab_bnode_idx], new_world,
             sizeof(mat4));
    } else {
      GLTFInstance *gltf_inst = find_gltf_instance_for_mesh(mi);

      if (gltf_inst && editor_gltf_group_is_selected(gltf_inst)) {
        mat4 new_world, final_root;
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        glm_mat4_mul(T, s_grab_initial_root_local, final_root);
        memcpy(gltf_inst->instance_transform, final_root, sizeof(mat4));
        memcpy(m->model, new_world, sizeof(mat4));
        for (size_t i = 0; i < gltf_inst->mesh_count; ++i)
          physics_set_transform(
              &scene->meshes.items[gltf_inst->mesh_start_index + i]);
      } else if (gltf_inst) {
        mat4 new_world, parent_world, inv_parent, new_local;
        const int32_t node_idx = editor_gltf_mesh_node(gltf_inst, mi);
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        if (editor_gltf_parent_world(gltf_inst, node_idx, parent_world)) {
          glm_mat4_inv(parent_world, inv_parent);
          glm_mat4_mul(inv_parent, new_world, new_local);
          editor_gltf_store_node_local(gltf_inst, node_idx, m, new_local);
          editor_gltf_store_node_world(gltf_inst, node_idx, new_world);
          for (size_t i = 0; i < gltf_inst->mesh_count; ++i) {
            const int member_idx = (int)(gltf_inst->mesh_start_index + i);
            if (editor_gltf_mesh_node(gltf_inst, member_idx) == node_idx)
              physics_set_transform(&scene->meshes.items[member_idx]);
          }
        }
        memcpy(m->model, new_world, sizeof(mat4));
      } else {
        mat4 new_world, new_local;
        glm_mat4_mul(T, s_grab_initial_model, new_world);
        glm_mat4_mul(T, s_grab_initial_local, new_local);
        memcpy(m->model, new_world, sizeof(mat4));
        memcpy(m->local_transform, new_local, sizeof(mat4));
      }
      physics_set_transform(m);
    }
    markMeshesSSBODirty(&context);
  } else if (sdf_i >= 0 && sdf_i < (int)scene->sdf_count) {
    SdfPrimitive *prim = &scene->sdfs[sdf_i];
    mat4 new_world;
    glm_mat4_mul(T, s_grab_initial_model, new_world);

    // Ensure no scale creeps into the rigid transform
    vec3 sx = {new_world[0][0], new_world[0][1], new_world[0][2]};
    vec3 sy = {new_world[1][0], new_world[1][1], new_world[1][2]};
    vec3 sz = {new_world[2][0], new_world[2][1], new_world[2][2]};
    glm_vec3_normalize(sx);
    glm_vec3_normalize(sy);
    glm_vec3_normalize(sz);
    for (int i = 0; i < 3; i++) {
      new_world[0][i] = sx[i];
      new_world[1][i] = sy[i];
      new_world[2][i] = sz[i];
    }

    mat4 __attribute__((aligned(32))) inv_result;
    glm_mat4_inv(new_world, inv_result);
    memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
    flushSdfSSBO();
  }
  editor_apply_group_grab_extras(T);

  // Draw Axis Guide Lines
  if (s_grab_axis != 0) {
    float inf = 10000.0f;
    vec3 p1, p2;
    glm_vec3_copy(s_grab_pivot, p1);
    glm_vec3_copy(s_grab_pivot, p2);

    Color col;
    if (s_grab_axis == 1) {
      p1[0] -= inf;
      p2[0] += inf;
      col = CT.x_bright;
    }
    if (s_grab_axis == 2) {
      p1[1] -= inf;
      p2[1] += inf;
      col = CT.y_bright;
    }
    if (s_grab_axis == 3) {
      p1[2] -= inf;
      p2[2] += inf;
      col = CT.z_bright;
    }

    line_set_width(2.0f);
    line(p1, p2, col);
  }
}

void grab_cancel(void) {
  if (!s_grab_active)
    return;
  const bool mesh_edit_transform = s_mesh_edit.moving;
  if (mesh_edit_transform)
    editor_mesh_edit_transform_finish(false);
  s_grab_active = false;
  s_grab_just_finished = true;
  keymap_clear_overriding();

  int mi = s_grab_mesh_index;
  if (!mesh_edit_transform && mi >= 0 && mi < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mi];
    if (s_grab_is_bone) {
      MeshBoneOverride *override =
          mesh_bone_override_get(m, (uint32_t)s_grab_local_j, false);
      if (override) {
        glm_mat4_copy(s_grab_initial_bone_override, override->world_offset);
        glm_mat4_copy(s_grab_initial_model,
                      s_grab_osg->world_transforms[s_grab_bnode_idx]);
      }
    } else {
      glm_mat4_copy(s_grab_initial_model, m->model);
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_copy(s_grab_initial_root_local, instance->instance_transform);
      } else if (instance) {
        const int32_t node_idx = editor_gltf_mesh_node(instance, mi);
        editor_gltf_store_node_local(instance, node_idx, m,
                                     s_grab_initial_local);
        editor_gltf_store_node_world(instance, node_idx, s_grab_initial_model);
      } else {
        glm_mat4_copy(s_grab_initial_local, m->local_transform);
      }
    }
    markMeshesSSBODirty(&context);
  } else if (!mesh_edit_transform && g_selected_sdf_index >= 0 &&
             g_selected_sdf_index < (int)scene->sdf_count) {
    SdfPrimitive *prim = &scene->sdfs[g_selected_sdf_index];
    mat4 __attribute__((aligned(32))) inv_result;
    glm_mat4_inv(s_grab_initial_model, inv_result);
    memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
    flushSdfSSBO();
  }
  if (!mesh_edit_transform && s_group_grab_active && scene) {
    for (int i = 1; i < s_group_grab_member_count; ++i) {
      EditorGroupGrabMember *member = &s_group_grab_members[i];
      Mesh *mesh = &scene->meshes.items[member->mesh_index];
      glm_mat4_copy(member->initial_model, mesh->model);
      GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_copy(member->initial_root, instance->instance_transform);
        (void)editor_gltf_rebuild_instance_transforms(instance);
      } else if (instance) {
        const int32_t node_index =
            editor_gltf_mesh_node(instance, member->mesh_index);
        editor_gltf_store_node_local(instance, node_index, mesh,
                                     member->initial_local);
        editor_gltf_store_node_world(instance, node_index,
                                     member->initial_model);
        physics_set_transform(mesh);
      } else {
        glm_mat4_copy(member->initial_local, mesh->local_transform);
        physics_set_transform(mesh);
      }
    }
    markMeshesSSBODirty(&context);
  }
  editor_duplicate_cancel_placement();
  if (s_grab_restore_selection_on_cancel && scene &&
      s_grab_previous_selection >= 0 &&
      s_grab_previous_selection < (int)scene->meshes.count &&
      editor.inspector.selected_mesh_index != s_grab_previous_selection)
    inspector_select_mesh(s_grab_previous_selection);
  s_grab_exact_axis_pending = false;
  s_grab_exact_axis_apply = false;
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(false);
  keychord_clear_prefix_arg();
  s_grab_mesh_index = -1;
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  s_grab_previous_selection = -1;
  s_group_grab_active = false;
  s_group_grab_member_count = 0;
  s_grab_custom_axis_active = false;
}

void grab_confirm(void) {
  if (!s_grab_active)
    return;
  if (s_mesh_edit.moving)
    editor_mesh_edit_transform_finish(true);
  const int confirmed_mesh = s_grab_mesh_index;
  const bool select_confirmed_mesh = s_grab_select_mesh_on_confirm;
  if (s_duplicate_placement_active) {
    s_grab_exact_axis_apply = s_grab_exact_axis_pending && !s_grab_cursor_moved;
    apply_grab_update();
    s_grab_exact_axis_apply = false;
  }
  s_grab_active = false;
  s_grab_just_finished = true;
  editor_duplicate_finish_placement();
  s_grab_exact_axis_pending = false;
  s_grab_exact_axis_apply = false;
  keymap_clear_overriding();
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(false);
  keychord_clear_prefix_arg();
  s_grab_mesh_index = -1;
  if (select_confirmed_mesh && scene && confirmed_mesh >= 0 &&
      confirmed_mesh < (int)scene->meshes.count)
    inspector_select_mesh(confirmed_mesh);
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  s_grab_previous_selection = -1;
  s_group_grab_active = false;
  s_group_grab_member_count = 0;
  s_grab_custom_axis_active = false;
}

bool editor_transform_active(void) { return s_grab_active; }

bool editor_transform_set_mode(EditorTransformMode mode) {
  if (!s_grab_active ||
      (mode != EDITOR_TRANSFORM_TRANSLATE && mode != EDITOR_TRANSFORM_ROTATE))
    return false;
  if (s_transform_mode == (int)mode)
    return true;
  s_transform_mode = (int)mode;
  s_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  s_grab_start_mx = (float)s_ui_mx;
  s_grab_start_my = (float)s_ui_my;
  if (mode == EDITOR_TRANSFORM_ROTATE) {
    vec2 screen;
    if (world_to_screen(s_grab_pivot, screen))
      s_rot_start_angle =
          atan2(s_ui_my - screen[1], (float)s_ui_mx - screen[0]);
    else
      s_rot_start_angle = 0.0;
  }
  apply_grab_update();
  return true;
}

bool editor_transform_set_axis(EditorTransformAxis axis) {
  if (!s_grab_active || axis < EDITOR_TRANSFORM_AXIS_VIEW ||
      axis > EDITOR_TRANSFORM_AXIS_Z)
    return false;
  s_grab_axis = (int)axis;
  if (s_duplicate_placement_active &&
      s_transform_mode == EDITOR_TRANSFORM_TRANSLATE &&
      keychord_prefix_arg_is_set() && keychord_prefix_arg_has_digits()) {
    const int64_t prefix = keychord_prefix_arg_value();
    if (prefix != 0 && prefix >= -1000000 && prefix <= 1000000) {
      s_grab_snap_step_m = fabsf((float)prefix);
      s_grab_exact_axis_value = (float)prefix;
      s_grab_exact_axis_pending = true;
      s_grab_cursor_moved = false;
    }
  }
  apply_grab_update();
  return true;
}

bool editor_transform_set_snap(float step_meters) {
  if (!s_grab_active || s_transform_mode != EDITOR_TRANSFORM_TRANSLATE ||
      !isfinite(step_meters) || step_meters < 0.0f || step_meters > 1.0e6f)
    return false;
  s_grab_snap_step_m = step_meters;
  apply_grab_update();
  return true;
}

bool editor_transform_reset_origin(void) {
  if (!s_grab_active || s_transform_mode != EDITOR_TRANSFORM_TRANSLATE)
    return false;

  mat4 translation;
  glm_mat4_identity(translation);
  vec3 offset = {-s_grab_pivot[0], -s_grab_pivot[1], -s_grab_pivot[2]};
  glm_translate(translation, offset);

  const int mi = s_grab_mesh_index;
  if (mi >= 0 && mi < (int)scene->meshes.count) {
    if (s_grab_is_bone) {
      mat4 target;
      glm_mat4_mul(translation, s_grab_initial_bone_override, target);
      glm_mat4_copy(target, s_grab_initial_bone_override);
      glm_mat4_mul(translation, s_grab_initial_model, target);
      glm_mat4_copy(target, s_grab_initial_model);
    } else {
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      mat4 target;
      glm_mat4_mul(translation, s_grab_initial_model, target);
      glm_mat4_copy(target, s_grab_initial_model);
      if (instance && editor_gltf_group_is_selected(instance)) {
        glm_mat4_mul(translation, s_grab_initial_root_local, target);
        glm_mat4_copy(target, s_grab_initial_root_local);
      } else {
        glm_mat4_mul(translation, s_grab_initial_local, target);
        glm_mat4_copy(target, s_grab_initial_local);
      }
    }
  } else if (g_selected_sdf_index >= 0 &&
             g_selected_sdf_index < (int)scene->sdf_count) {
    mat4 target;
    glm_mat4_mul(translation, s_grab_initial_model, target);
    glm_mat4_copy(target, s_grab_initial_model);
  } else {
    return false;
  }

  s_grab_axis = EDITOR_TRANSFORM_AXIS_VIEW;
  s_grab_snap_step_m = 0.0f;
  s_grab_start_mx = (float)s_ui_mx;
  s_grab_start_my = (float)s_ui_my;
  apply_grab_update();
  grab_confirm();
  return true;
}

static void editor_rotation_neutral_matrix(mat4 matrix) {
  vec3 scale = {
      glm_vec3_norm(matrix[0]),
      glm_vec3_norm(matrix[1]),
      glm_vec3_norm(matrix[2]),
  };
  if (glm_mat4_det(matrix) < 0.0f)
    scale[2] = -scale[2];
  vec3 translation = {matrix[3][0], matrix[3][1], matrix[3][2]};
  glm_mat4_identity(matrix);
  glm_translate(matrix, translation);
  glm_scale(matrix, scale);
}

static bool editor_gltf_rebuild_instance_transforms(GLTFInstance *instance) {
  if (!instance || !instance->gltf_data)
    return false;
  OmdlSceneGraph *graph = instance->gltf_data;
  if (graph->node_count &&
      (!graph->topology_order || !graph->local_transforms ||
       !graph->world_transforms || !graph->nodes))
    return false;

  for (uint32_t i = 0; i < graph->node_count; ++i) {
    const uint32_t node_index = graph->topology_order[i];
    const int32_t parent = graph->nodes[node_index].parent;
    if (parent >= 0)
      glm_mat4_mul(graph->world_transforms[parent],
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
    else
      glm_mat4_mul(instance->instance_transform,
                   graph->local_transforms[node_index],
                   graph->world_transforms[node_index]);
  }

  if (instance->mesh_start_index > scene->meshes.count ||
      instance->mesh_count > scene->meshes.count - instance->mesh_start_index)
    return false;
  for (uint32_t node_index = 0; node_index < graph->node_count; ++node_index) {
    const int32_t relative_mesh = graph->nodes[node_index].mesh_idx;
    if (relative_mesh < 0 || (size_t)relative_mesh >= instance->mesh_count)
      continue;
    const size_t mesh_index =
        instance->mesh_start_index + (size_t)relative_mesh;
    Mesh *mesh = &scene->meshes.items[mesh_index];
    glm_mat4_copy(graph->world_transforms[node_index], mesh->model);
    physics_set_transform(mesh);
  }
  return true;
}

bool editor_transform_zero(void) {
  const bool started_here = !s_grab_active;
  if (started_here) {
    const int mode = gizmo.mode == GIZMO_MODE_ROTATE
                         ? EDITOR_TRANSFORM_ROTATE
                         : EDITOR_TRANSFORM_TRANSLATE;
    if (!editor_transform_begin(mode))
      return false;
    if (mode == EDITOR_TRANSFORM_TRANSLATE)
      return editor_transform_reset_origin();
  } else if (s_transform_mode != EDITOR_TRANSFORM_ROTATE) {
    return editor_transform_reset_origin();
  }

  if (s_group_grab_active && s_transform_mode == EDITOR_TRANSFORM_ROTATE) {
    bool changed = false;
    for (int i = 0; i < s_group_grab_member_count; ++i) {
      const int mesh_index = s_group_grab_members[i].mesh_index;
      if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count)
        continue;
      Mesh *mesh = &scene->meshes.items[mesh_index];
      GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
      if (instance && editor_gltf_group_is_selected(instance)) {
        bool handled = false;
        for (int previous = 0; previous < i; ++previous)
          if (find_gltf_instance_for_mesh(
                  s_group_grab_members[previous].mesh_index) == instance) {
            handled = true;
            break;
          }
        if (handled)
          continue;
        editor_rotation_neutral_matrix(instance->instance_transform);
        changed |= editor_gltf_rebuild_instance_transforms(instance);
      } else if (instance) {
        const int32_t node_index = editor_gltf_mesh_node(instance, mesh_index);
        if (node_index < 0 || !instance->gltf_data ||
            (uint32_t)node_index >= instance->gltf_data->node_count ||
            !instance->gltf_data->nodes ||
            !instance->gltf_data->local_transforms)
          continue;
        OmdlNode *node = &instance->gltf_data->nodes[node_index];
        glm_quat_identity(node->rotation);
        glm_mat4_identity(instance->gltf_data->local_transforms[node_index]);
        glm_translate(instance->gltf_data->local_transforms[node_index],
                      node->translation);
        glm_scale(instance->gltf_data->local_transforms[node_index],
                  node->scale);
        glm_mat4_copy(instance->gltf_data->local_transforms[node_index],
                      node->base_matrix);
        glm_mat4_copy(instance->gltf_data->local_transforms[node_index],
                      mesh->local_transform);
        changed |= editor_gltf_rebuild_instance_transforms(instance);
      } else {
        editor_rotation_neutral_matrix(mesh->model);
        editor_rotation_neutral_matrix(mesh->local_transform);
        physics_set_transform(mesh);
        changed = true;
      }
    }
    if (changed) {
      markMeshesSSBODirty(&context);
      grab_confirm();
      return true;
    }
    if (started_here)
      grab_cancel();
    return false;
  }

  const int mesh_index = s_grab_mesh_index;
  bool changed = false;
  if (mesh_index >= 0 && mesh_index < (int)scene->meshes.count &&
      !s_grab_is_bone) {
    Mesh *mesh = &scene->meshes.items[mesh_index];
    GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
    if (instance && editor_gltf_group_is_selected(instance)) {
      editor_rotation_neutral_matrix(instance->instance_transform);
      changed = editor_gltf_rebuild_instance_transforms(instance);
    } else if (instance) {
      const int32_t node_index = editor_gltf_mesh_node(instance, mesh_index);
      if (node_index >= 0 && instance->gltf_data) {
        OmdlSceneGraph *graph = instance->gltf_data;
        OmdlNode *node = &graph->nodes[node_index];
        glm_quat_identity(node->rotation);
        glm_mat4_identity(graph->local_transforms[node_index]);
        glm_translate(graph->local_transforms[node_index], node->translation);
        glm_scale(graph->local_transforms[node_index], node->scale);
        glm_mat4_copy(graph->local_transforms[node_index], node->base_matrix);
        glm_mat4_copy(graph->local_transforms[node_index],
                      mesh->local_transform);
        changed = editor_gltf_rebuild_instance_transforms(instance);
      }
    } else {
      editor_rotation_neutral_matrix(mesh->model);
      editor_rotation_neutral_matrix(mesh->local_transform);
      physics_set_transform(mesh);
      changed = true;
    }
  }

  if (changed) {
    markMeshesSSBODirty(&context);
    grab_confirm();
    return true;
  }
  if (started_here)
    grab_cancel();
  return false;
}

bool editor_transform_finish(bool commit) {
  if (!s_grab_active)
    return false;
  if (commit)
    grab_confirm();
  else
    grab_cancel();
  return true;
}

static void editor_start_transform(int mode, int target_mesh_index);

static bool editor_group_grab_add_mesh(int mesh_index, int *count) {
  if (mesh_index < 0 || mesh_index >= (int)scene->meshes.count ||
      *count >= SCENE_TREE_MAX_NODES)
    return false;
  for (int i = 0; i < *count; ++i)
    if (s_group_grab_members[i].mesh_index == mesh_index)
      return true;
  s_group_grab_members[*count].mesh_index = mesh_index;
  ++*count;
  return true;
}

static bool editor_try_start_selection_group_grab(int pointer_hit_mesh) {
  if (s_grab_active || !scene || editor.mesh_edit_mode ||
      editor_grab_pointer_blocked() ||
      (editor_show_bones && editor_selected_bone))
    return false;

  int count = 0;
  int32_t stack[SCENE_TREE_MAX_NODES];
  int top = 0;
  for (int32_t i = 0; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if (!node->selected)
      continue;
    if (node->mesh_index >= 0)
      editor_group_grab_add_mesh(node->mesh_index, &count);
    if (node->selected_group && node->mesh_index < 0 &&
        top < SCENE_TREE_MAX_NODES)
      stack[top++] = i;
  }
  while (top > 0) {
    const int32_t parent = stack[--top];
    for (int32_t child = scene->tree.nodes[parent].first_child; child >= 0;
         child = scene->tree.nodes[child].next_sibling) {
      SceneNode *node = &scene->tree.nodes[child];
      if (node->mesh_index >= 0)
        editor_group_grab_add_mesh(node->mesh_index, &count);
      else if (node->first_child >= 0 && top < SCENE_TREE_MAX_NODES)
        stack[top++] = child;
    }
  }
  if (count < 2)
    return false;
  bool bounds_mode = false;
  (void)obs_monad_live_editor_grab_multi_selection_bounds_mode(&bounds_mode);

  EditorScreenBounds screen_bounds = {0};
  vec3 world_min = {INFINITY, INFINITY, INFINITY};
  vec3 world_max = {-INFINITY, -INFINITY, -INFINITY};
  for (int i = 0; i < count; ++i) {
    Mesh *mesh = &scene->meshes.items[s_group_grab_members[i].mesh_index];
    editor_screen_bounds_include(&screen_bounds, mesh->aabbMin, mesh->aabbMax,
                                 mesh->model);
    for (int corner = 0; corner < 8; ++corner) {
      vec4 local = {(corner & 1) ? mesh->aabbMax[0] : mesh->aabbMin[0],
                    (corner & 2) ? mesh->aabbMax[1] : mesh->aabbMin[1],
                    (corner & 4) ? mesh->aabbMax[2] : mesh->aabbMin[2], 1.0f};
      vec4 world;
      glm_mat4_mulv(mesh->model, local, world);
      for (int axis = 0; axis < 3; ++axis) {
        world_min[axis] = fminf(world_min[axis], world[axis]);
        world_max[axis] = fmaxf(world_max[axis], world[axis]);
      }
    }
  }
  const float pointer_y = (float)context.drawExtent.height - (float)s_ui_my;
  const bool pointer_in_bounds =
      screen_bounds.valid && s_ui_mx >= screen_bounds.min_x &&
      s_ui_mx <= screen_bounds.max_x && pointer_y >= screen_bounds.min_y &&
      pointer_y <= screen_bounds.max_y;
  if (bounds_mode ? !pointer_in_bounds : pointer_hit_mesh)
    return false;

  editor_start_transform(EDITOR_TRANSFORM_TRANSLATE,
                         s_group_grab_members[0].mesh_index);
  if (!s_grab_active)
    return false;
  s_group_grab_member_count = count;
  s_group_grab_active = true;
  s_grab_restore_selection_on_cancel = false;
  s_grab_select_mesh_on_confirm = false;
  for (int i = 0; i < count; ++i) {
    EditorGroupGrabMember *member = &s_group_grab_members[i];
    Mesh *mesh = &scene->meshes.items[member->mesh_index];
    glm_mat4_copy(mesh->model, member->initial_model);
    glm_mat4_copy(mesh->local_transform, member->initial_local);
    glm_mat4_identity(member->initial_root);
    GLTFInstance *instance = find_gltf_instance_for_mesh(member->mesh_index);
    if (instance)
      glm_mat4_copy(instance->instance_transform, member->initial_root);
  }
  for (int axis = 0; axis < 3; ++axis)
    s_grab_pivot[axis] = (world_min[axis] + world_max[axis]) * 0.5f;
  return true;
}

static void editor_grab_under_cursor(bool select_target) {
  if (editor.mesh_edit_mode) {
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, s_mesh_edit.mesh_index);
    return;
  }
  if (s_grab_active || !scene || editor_grab_pointer_blocked())
    return;
  const double framebuffer_x = s_ui_mx;
  const double framebuffer_y =
      (double)context.drawExtent.height - (double)s_ui_my;
  if (framebuffer_x < 0.0 || framebuffer_y < 0.0 ||
      framebuffer_x >= context.drawExtent.width ||
      framebuffer_y >= context.drawExtent.height)
    return;
  const GizmoTarget target = gizmo_hit_target(framebuffer_x, framebuffer_y);
  if (target.kind == GIZMO_TARGET_MESH &&
      editor_try_start_selection_group_grab(true))
    return;
  if (target.kind == GIZMO_TARGET_MESH) {
    if (target.index < 0 || target.index >= (int)scene->meshes.count)
      return;
    if (select_target)
      inspector_select_mesh(target.index);
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, target.index);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = target.index;
    editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, -1);
  }
}

static void editor_rotate_under_cursor(void) {
  if (s_grab_active || !scene || editor_grab_pointer_blocked())
    return;
  const double x = s_ui_mx;
  const double y = (double)context.drawExtent.height - s_ui_my;
  const GizmoTarget target = gizmo_hit_target(x, y);
  if (target.kind == GIZMO_TARGET_MESH && target.index >= 0 &&
      target.index < (int)scene->meshes.count) {
    inspector_select_mesh(target.index);
    editor_start_transform(EDITOR_TRANSFORM_ROTATE, target.index);
  } else if (target.kind == GIZMO_TARGET_SDF && target.index >= 0 &&
             target.index < (int)scene->sdf_count) {
    editor.inspector.selected_mesh_index = -1;
    g_selected_sdf_index = target.index;
    editor_start_transform(EDITOR_TRANSFORM_ROTATE, -1);
  }
}

static void editor_grab_cursor_without_selection(void) {
  editor_grab_under_cursor(false);
}

static void editor_grab_cursor_and_select(void) {
  editor_grab_under_cursor(true);
}

static void editor_grab_selected_mesh(void) {
  if (!editor.mesh_edit_mode && scene && !editor_grab_pointer_blocked()) {
    const double framebuffer_x = s_ui_mx;
    const double framebuffer_y =
        (double)context.drawExtent.height - (double)s_ui_my;
    if (framebuffer_x >= 0.0 && framebuffer_y >= 0.0 &&
        framebuffer_x < context.drawExtent.width &&
        framebuffer_y < context.drawExtent.height) {
      const int hit_mesh = gizmo_hit_mesh(framebuffer_x, framebuffer_y);
      if (editor_try_start_selection_group_grab(hit_mesh >= 0))
        return;
    }
  }
  editor_start_transform(EDITOR_TRANSFORM_TRANSLATE, -1);
}

static void editor_start_transform(int mode, int target_mesh_index) {
  if (editor.mesh_edit_mode) {
    (void)editor_mesh_edit_transform_begin(mode);
    return;
  }
  int mi = target_mesh_index >= 0 ? target_mesh_index
                                  : editor.inspector.selected_mesh_index;
  int sdf_i = g_selected_sdf_index;
  if (s_grab_active || ((mi < 0 || mi >= (int)scene->meshes.count) &&
                        (sdf_i < 0 || sdf_i >= (int)scene->sdf_count)))
    return;

  const int previous_selection = editor.inspector.selected_mesh_index;
  bool selection_policy = false;
  (void)obs_monad_live_editor_grab_selection_policy(&selection_policy);
  s_grab_previous_selection = previous_selection;
  s_grab_restore_selection_on_cancel =
      selection_policy && previous_selection >= 0 && previous_selection != mi;
  s_grab_select_mesh_on_confirm = s_grab_restore_selection_on_cancel &&
                                  mi >= 0 && mi < (int)scene->meshes.count;

  s_grab_active = true;
  s_grab_mesh_index = mi >= 0 && mi < (int)scene->meshes.count ? mi : -1;
  s_transform_mode = mode;
  s_grab_axis = 0; // Free transform mode
  s_grab_snap_step_m = 0.0f;
  s_grab_cursor_moved = false;
  s_grab_exact_axis_pending = false;
  s_grab_exact_axis_apply = false;
  s_grab_start_mx = (float)s_ui_mx;
  s_grab_start_my = (float)s_ui_my;
  s_grab_is_bone = false;
  s_grab_osg = NULL;
  s_grab_local_j = -1;
  memset(s_grab_initial_root_local, 0, sizeof(mat4));

  if (mi >= 0) {
    Mesh *m = &scene->meshes.items[mi];
    glm_mat4_copy(m->model, s_grab_initial_model);
    glm_mat4_copy(m->local_transform, s_grab_initial_local);
    glm_vec3_copy(m->model[3], s_grab_pivot);

    if (editor_show_bones && editor_selected_bone && m->jointCount > 0) {
      GLTFInstance *inst = find_gltf_instance_for_mesh(mi);
      if (inst && inst->gltf_data) {
        OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
        OmdlNode *bnode = (OmdlNode *)editor_selected_bone;
        int32_t bnode_idx = (int32_t)(bnode - osg->nodes);
        if (bnode_idx >= 0 && bnode_idx < (int32_t)osg->node_count) {
          s_grab_is_bone = true;
          s_grab_osg = osg;
          s_grab_bnode_idx = bnode_idx;
          uint32_t mesh_node_idx = (uint32_t)(uintptr_t)m->node;
          int32_t skin_idx = osg->nodes[mesh_node_idx].skin_idx;
          if (skin_idx >= 0) {
            OmdlSkin *skin = &osg->skins[skin_idx];
            for (uint32_t j = 0; j < skin->joints_count; j++) {
              if (osg->skin_joints[skin->joints_offset + j] ==
                  (uint32_t)bnode_idx) {
                s_grab_local_j = j;
                break;
              }
            }
          }
          if (s_grab_local_j >= 0) {
            MeshBoneOverride *override =
                mesh_bone_override_get(m, (uint32_t)s_grab_local_j, true);
            if (!override) {
              s_grab_active = false;
              return;
            }
            if (!override->active) {
              glm_mat4_identity(override->world_offset);
              override->active = true;
            }
            glm_mat4_copy(override->world_offset, s_grab_initial_bone_override);
          } else {
            glm_mat4_identity(s_grab_initial_bone_override);
          }
          glm_mat4_copy(osg->world_transforms[bnode_idx], s_grab_initial_model);
          glm_vec3_copy(s_grab_initial_model[3], s_grab_pivot);
        }
      }
    }

    if (!s_grab_is_bone) {
      GLTFInstance *instance = find_gltf_instance_for_mesh(mi);
      if (instance)
        glm_mat4_copy(instance->instance_transform, s_grab_initial_root_local);
    }
  } else if (sdf_i >= 0) {
    SdfPrimitive *prim = &scene->sdfs[sdf_i];
    mat4 __attribute__((aligned(32))) tmp;
    glm_mat4_inv(prim->inverseTransform, tmp);
    glm_mat4_copy(tmp, s_grab_initial_model);
    glm_mat4_copy(tmp, s_grab_initial_local);
    glm_vec3_copy(tmp[3], s_grab_pivot);
  }

  if (mode == 1) {
    vec2 sc;
    if (world_to_screen(s_grab_pivot, sc)) {
      s_rot_start_angle = atan2(s_ui_my - sc[1], (float)s_ui_mx - sc[0]);
    } else {
      s_rot_start_angle = 0.0;
    }
  }

  if (s_grab_active)
    keychord_set_prefix_capture_enabled(s_duplicate_placement_active);
  if (s_grab_active)
    keymap_set_overriding(&s_grab_keymap);
}

bool editor_transform_begin(EditorTransformMode mode) {
  if (mode != EDITOR_TRANSFORM_TRANSLATE && mode != EDITOR_TRANSFORM_ROTATE)
    return false;
  editor_start_transform((int)mode, -1);
  return s_grab_active;
}

static void scene_tree_remove_node(int node_idx) {
  scene_tree_remove(&scene->tree, node_idx);
}

// Remove a single mesh by index and free what it owns.
static void scene_remove_mesh(int mi) {
  if (mi < 0 || mi >= (int)scene->meshes.count)
    return;
  Mesh taken = scene_take_mesh(scene, (size_t)mi);
  mesh_destroy(VK_NULL_HANDLE, &taken);
}

// Remove a GLTFInstance by index and compact the instance array.
static void scene_remove_gltf_instance(int gi) {
  if (gi < 0 || gi >= (int)scene->gltf_instance_count)
    return;
  int last_gi = (int)scene->gltf_instance_count - 1;
  scene_gltf_instance_destroy(&scene->gltf_instances[gi]);
  if (gi != last_gi)
    scene->gltf_instances[gi] = scene->gltf_instances[last_gi];
  scene->gltf_instance_count--;
  scene_bump_gltf_revision(scene);
}

static void delete_gltf_instance(GLTFInstance *inst) {
  const int start = (int)inst->mesh_start_index;
  const int count = (int)inst->mesh_count;

  // The whole branch goes, from the file's own row down.
  int32_t row = count ? scene_tree_find_mesh(&scene->tree, start) : -1;
  if (row > 0 && scene->tree.nodes[row].parent > 0)
    row = scene->tree.nodes[row].parent;
  scene_tree_remove_node(row);

  // Remove the instance record first so mesh indices are still valid
  scene_remove_gltf_instance((int)(inst - scene->gltf_instances));
  for (int i = count - 1; i >= 0; --i)
    scene_remove_mesh(start + i);
}

static void editor_duplicate_snapshot_clear(EditorPendingDuplicate *snapshot) {
  if (!snapshot)
    return;
  if (snapshot->meshes) {
    for (size_t i = 0; i < snapshot->source_mesh_count; ++i) {
      free(snapshot->meshes[i].morph_weights);
      free(snapshot->meshes[i].bone_overrides);
    }
  }
  free(snapshot->meshes);
  free(snapshot->nodes);
  free(snapshot->local_transforms);
  free(snapshot->world_transforms);
  free(snapshot->script_translations);
  *snapshot = (EditorPendingDuplicate){0};
}

static bool
editor_duplicate_snapshot_mesh(EditorDuplicateMeshSnapshot *snapshot,
                               const Mesh *mesh) {
  if (!snapshot || !mesh)
    return false;
  snapshot->values = *mesh;
  snapshot->values.name = NULL;
  snapshot->values.node = NULL;
  snapshot->values.texture = NULL;
  snapshot->values.morph_data = NULL;
  snapshot->values.bone_overrides = NULL;
  snapshot->values.physics_body_id = 0;
  if (mesh->morph_data) {
    snapshot->morph_weight_count = mesh->morph_data->target_count;
    if (snapshot->morph_weight_count) {
      if (!mesh->morph_data->weights ||
          snapshot->morph_weight_count >
              SIZE_MAX / sizeof(*snapshot->morph_weights))
        return false;
      snapshot->morph_weights = malloc(snapshot->morph_weight_count *
                                       sizeof(*snapshot->morph_weights));
      if (!snapshot->morph_weights)
        return false;
      memcpy(snapshot->morph_weights, mesh->morph_data->weights,
             snapshot->morph_weight_count * sizeof(*snapshot->morph_weights));
    }
  }
  snapshot->bone_override_capacity = mesh->bone_override_capacity;
  if (snapshot->bone_override_capacity) {
    if (!mesh->bone_overrides)
      return false;
    snapshot->bone_overrides = malloc(snapshot->bone_override_capacity *
                                      sizeof(*snapshot->bone_overrides));
    if (!snapshot->bone_overrides)
      return false;
    memcpy(snapshot->bone_overrides, mesh->bone_overrides,
           snapshot->bone_override_capacity *
               sizeof(*snapshot->bone_overrides));
  }
  return true;
}

static int32_t editor_duplicate_instance_group(const GLTFInstance *instance) {
  if (!scene || !instance)
    return -1;
  const int32_t start = (int32_t)instance->mesh_start_index;
  const int32_t end = start + (int32_t)instance->mesh_count;
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    const SceneNode *node = &scene->tree.nodes[i];
    if (node->mesh_index >= 0 || node->sdf_index >= 0)
      continue;
    for (int32_t child = node->first_child; child >= 0;
         child = scene->tree.nodes[child].next_sibling) {
      const int32_t mesh = scene->tree.nodes[child].mesh_index;
      if (mesh >= start && mesh < end)
        return i;
    }
  }
  return -1;
}

static bool editor_duplicate_snapshot_instance(GLTFInstance *instance,
                                               int mesh_index,
                                               bool whole_instance) {
  if (!scene || !instance || !instance->source_path ||
      !*instance->source_path || instance->mesh_count == 0 ||
      instance->mesh_start_index > scene->meshes.count ||
      instance->mesh_count > scene->meshes.count - instance->mesh_start_index ||
      mesh_index < (int)instance->mesh_start_index ||
      mesh_index >= (int)(instance->mesh_start_index + instance->mesh_count) ||
      s_pending_duplicate.active)
    return false;

  OmdlSceneGraph *graph = instance->gltf_data;
  if (!graph || !graph->nodes || !graph->node_count)
    return false;
  EditorPendingDuplicate pending = {
      .active = true,
      .target = scene,
      .whole_instance = whole_instance,
      .source_mesh_start = instance->mesh_start_index,
      .source_mesh_count = instance->mesh_count,
      .selected_mesh_offset = mesh_index - (int)instance->mesh_start_index,
      .tree_start = scene->tree.count,
      .node_count = graph->node_count,
  };
  glm_mat4_copy(instance->instance_transform, pending.instance_transform);

  pending.meshes = calloc(pending.source_mesh_count, sizeof(*pending.meshes));
  pending.nodes = malloc(pending.node_count * sizeof(*pending.nodes));
  if (!pending.meshes || !pending.nodes) {
    editor_duplicate_snapshot_clear(&pending);
    return false;
  }
  memcpy(pending.nodes, graph->nodes,
         pending.node_count * sizeof(*pending.nodes));
  if (graph->local_transforms) {
    pending.local_transforms =
        malloc(pending.node_count * sizeof(*pending.local_transforms));
    if (!pending.local_transforms) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.local_transforms, graph->local_transforms,
           pending.node_count * sizeof(*pending.local_transforms));
  }
  if (graph->world_transforms) {
    pending.world_transforms =
        malloc(pending.node_count * sizeof(*pending.world_transforms));
    if (!pending.world_transforms) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.world_transforms, graph->world_transforms,
           pending.node_count * sizeof(*pending.world_transforms));
  }
  if (graph->script_translations) {
    pending.script_translations =
        malloc(pending.node_count * sizeof(*pending.script_translations));
    if (!pending.script_translations) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
    memcpy(pending.script_translations, graph->script_translations,
           pending.node_count * sizeof(*pending.script_translations));
  }
  for (size_t i = 0; i < pending.source_mesh_count; ++i) {
    if (!editor_duplicate_snapshot_mesh(
            &pending.meshes[i],
            &scene->meshes.items[pending.source_mesh_start + i])) {
      editor_duplicate_snapshot_clear(&pending);
      return false;
    }
  }

  const int32_t group = editor_duplicate_instance_group(instance);
  if (group >= 0) {
    snprintf(pending.group_name, sizeof(pending.group_name), "%s",
             scene->tree.nodes[group].name);
  } else {
    const char *base = strrchr(instance->source_path, '/');
    base = base ? base + 1 : instance->source_path;
    snprintf(pending.group_name, sizeof(pending.group_name), "%s", base);
  }
  s_pending_duplicate = pending;
  if (!editor_async_gltf_request(instance->source_path)) {
    editor_duplicate_snapshot_clear(&s_pending_duplicate);
    return false;
  }
  message(MSG_INFO, "Loading duplicate for placement");
  return true;
}

static void editor_duplicate_remove_mesh_tree(int mesh_index) {
  if (!scene)
    return;
  for (;;) {
    int32_t node_index = -1;
    for (int32_t i = 1; i < scene->tree.count; ++i) {
      if (scene->tree.nodes[i].mesh_index == mesh_index) {
        node_index = i;
        break;
      }
    }
    if (node_index < 0)
      return;
    while (scene->tree.nodes[node_index].first_child >= 0) {
      const int32_t child = scene->tree.nodes[node_index].first_child;
      scene_tree_remove_node(child);
      node_index = -1;
      for (int32_t i = 1; i < scene->tree.count; ++i) {
        if (scene->tree.nodes[i].mesh_index == mesh_index) {
          node_index = i;
          break;
        }
      }
      if (node_index < 0)
        return;
    }
    scene_tree_remove_node(node_index);
  }
}

static void editor_duplicate_remove_gltf_tree(GLTFInstance *instance,
                                              const char *group_name) {
  if (!scene || !instance)
    return;
  const int start = (int)instance->mesh_start_index;
  const int count = (int)instance->mesh_count;
  for (int mesh = start + count - 1; mesh >= start; --mesh)
    editor_duplicate_remove_mesh_tree(mesh);
  for (int32_t i = 1; i < scene->tree.count; ++i) {
    SceneNode *node = &scene->tree.nodes[i];
    if (node->mesh_index < 0 && node->sdf_index < 0 && node->first_child < 0 &&
        group_name && strcmp(node->name, group_name) == 0) {
      scene_tree_remove_node(i);
      return;
    }
  }
}

static void editor_duplicate_discard_latest_instance(void) {
  if (!scene || !scene->gltf_instance_count)
    return;
  GLTFInstance *instance =
      &scene->gltf_instances[scene->gltf_instance_count - 1];
  const int32_t group = editor_duplicate_instance_group(instance);
  char group_name[128] = {0};
  if (group >= 0)
    snprintf(group_name, sizeof(group_name), "%s",
             scene->tree.nodes[group].name);
  editor_duplicate_remove_gltf_tree(instance, group >= 0 ? group_name : NULL);
  delete_gltf_instance(instance);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
}

static bool
editor_duplicate_copy_mesh_state(Mesh *destination,
                                 const EditorDuplicateMeshSnapshot *snapshot) {
  Mesh geometry = *destination;
  Mesh state = snapshot->values;
  state.name = geometry.name;
  state.node = geometry.node;
  state.texture = geometry.texture;
  state.morph_data = geometry.morph_data;
  state.bone_overrides = geometry.bone_overrides;
  state.bone_override_capacity = geometry.bone_override_capacity;
  state.foreign_identity = 0;
  state.megaBaseVertex = geometry.megaBaseVertex;
  state.megaBaseIndex = geometry.megaBaseIndex;
  state.dynamicBaseVertex = geometry.dynamicBaseVertex;
  state.vertexCount = geometry.vertexCount;
  state.indexCount = geometry.indexCount;
  state.meshletCount = geometry.meshletCount;
  state.megaBaseMeshlet = geometry.megaBaseMeshlet;
  state.megaBaseMeshletVertex = geometry.megaBaseMeshletVertex;
  state.megaBaseMeshletTriangle = geometry.megaBaseMeshletTriangle;
  glm_vec3_copy(geometry.aabbMin, state.aabbMin);
  glm_vec3_copy(geometry.aabbMax, state.aabbMax);
  state.jointOffset = geometry.jointOffset;
  state.jointCount = geometry.jointCount;
  state.morphDeltaOffset = geometry.morphDeltaOffset;
  state.morphWeightOffset = geometry.morphWeightOffset;
  state.morphCount = geometry.morphCount;
  state.physics_body_id = 0;
  *destination = state;

  if (snapshot->morph_weight_count &&
      (!destination->morph_data ||
       snapshot->morph_weight_count != destination->morph_data->target_count ||
       !snapshot->morph_weights || !destination->morph_data->weights))
    return false;
  if (snapshot->morph_weight_count)
    memcpy(destination->morph_data->weights, snapshot->morph_weights,
           snapshot->morph_weight_count * sizeof(*snapshot->morph_weights));
  if (snapshot->bone_override_capacity) {
    MeshBoneOverride *overrides =
        malloc(snapshot->bone_override_capacity * sizeof(*overrides));
    if (!overrides || !snapshot->bone_overrides) {
      free(overrides);
      return false;
    }
    memcpy(overrides, snapshot->bone_overrides,
           snapshot->bone_override_capacity * sizeof(*overrides));
    free(destination->bone_overrides);
    destination->bone_overrides = overrides;
    destination->bone_override_capacity = snapshot->bone_override_capacity;
  }
  return true;
}

static bool editor_duplicate_select_gltf_group(size_t instance_index) {
  if (!scene || instance_index >= scene->gltf_instance_count)
    return false;
  int32_t group =
      editor_duplicate_instance_group(&scene->gltf_instances[instance_index]);
  if (group < 0)
    return false;
  SceneNode *node = &scene->tree.nodes[group];
  ObsMonadHierarchySelectionAction action;
  if (!obs_monad_live_editor_hierarchy_selection(group, node->selected, false,
                                                 -1, &action) ||
      action != OBS_MONAD_HIERARCHY_SELECT_SINGLE ||
      !hierarchy_apply_selection_effect(action, node))
    return false;
  editor.hierarchy.selected_index = group;
  if (!obs_monad_live_editor_hierarchy_anchor(&group, true))
    return false;
  (void)editor_set_inspector_mode("default");
  hierarchy_sync_active_selection(group);
  return editor.inspector.selected_mesh_index >= 0;
}

static bool editor_duplicate_start_placement(int mesh_index,
                                             int gltf_instance_index,
                                             bool whole_instance,
                                             int tree_start) {
  s_duplicate_mesh_index = mesh_index;
  s_duplicate_gltf_instance_index = gltf_instance_index;
  s_duplicate_tree_start = tree_start;
  s_duplicate_placement_active = true;
  if (whole_instance) {
    if (!editor_duplicate_select_gltf_group((size_t)gltf_instance_index)) {
      editor_duplicate_cancel_placement();
      return false;
    }
  } else {
    hierarchy_select(mesh_index);
    if (editor.inspector.selected_mesh_index != mesh_index) {
      editor_duplicate_cancel_placement();
      return false;
    }
  }
  if (!editor_transform_begin(EDITOR_TRANSFORM_TRANSLATE)) {
    editor_duplicate_cancel_placement();
    return false;
  }
  keychord_clear_prefix_arg();
  keychord_set_prefix_capture_enabled(true);
  keychord_set_prefix_capture_priority(true);
  return true;
}

static bool editor_duplicate_complete_async(void) {
  EditorPendingDuplicate *pending = &s_pending_duplicate;
  if (!pending->active || !pending->target) {
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  if (pending->target != scene) {
    Scene *active_scene = scene;
    scene = pending->target;
    editor_duplicate_discard_latest_instance();
    scene = active_scene;
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  if (!scene->gltf_instance_count) {
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  const size_t instance_index = scene->gltf_instance_count - 1;
  GLTFInstance *instance = &scene->gltf_instances[instance_index];
  if (!instance->mesh_count ||
      instance->mesh_count != pending->source_mesh_count ||
      scene->tree.count <= pending->tree_start ||
      instance->mesh_start_index + instance->mesh_count > scene->meshes.count) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  OmdlSceneGraph *graph = instance->gltf_data;
  if (!graph || graph->node_count != pending->node_count) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }

  glm_mat4_copy(pending->instance_transform, instance->instance_transform);
  for (size_t i = 0; i < pending->node_count; ++i) {
    OmdlNode *target = &graph->nodes[i];
    const OmdlNode *source = &pending->nodes[i];
    memcpy(target->translation, source->translation, sizeof(vec3));
    memcpy(target->rotation, source->rotation, sizeof(versor));
    memcpy(target->scale, source->scale, sizeof(vec3));
    memcpy(target->base_matrix, source->base_matrix, sizeof(mat4));
  }
  if (pending->local_transforms && graph->local_transforms)
    memcpy(graph->local_transforms, pending->local_transforms,
           pending->node_count * sizeof(mat4));
  if (pending->world_transforms && graph->world_transforms)
    memcpy(graph->world_transforms, pending->world_transforms,
           pending->node_count * sizeof(mat4));
  if (pending->script_translations && graph->script_translations)
    memcpy(graph->script_translations, pending->script_translations,
           pending->node_count * sizeof(vec3));
  for (size_t i = 0; i < pending->source_mesh_count; ++i) {
    Mesh *target = &scene->meshes.items[instance->mesh_start_index + i];
    if (!editor_duplicate_copy_mesh_state(target, &pending->meshes[i])) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    if (target->collider_type)
      physics_rebuild_mesh(target);
  }

  const int start = (int)instance->mesh_start_index;
  const int tree_start = pending->tree_start;
  const bool whole_instance = pending->whole_instance;
  const int selected_offset = pending->selected_mesh_offset;
  char unique_group[128];
  snprintf(unique_group, sizeof(unique_group), "Copy of %.112s",
           pending->group_name);
  for (unsigned suffix = 2;; ++suffix) {
    bool collision = false;
    for (int32_t i = 1; i < scene->tree.count; ++i)
      collision |= strcmp(scene->tree.nodes[i].name, unique_group) == 0;
    if (!collision)
      break;
    snprintf(unique_group, sizeof(unique_group), "Copy of %.100s (%u)",
             pending->group_name, suffix);
  }
  const int32_t old_group = editor_duplicate_instance_group(instance);
  if (old_group < 0) {
    editor_duplicate_discard_latest_instance();
    editor_duplicate_snapshot_clear(pending);
    return false;
  }
  snprintf(scene->tree.nodes[old_group].name,
           sizeof(scene->tree.nodes[old_group].name), "%s", unique_group);

  int selected_mesh = start;
  if (!whole_instance) {
    const int remove_target = start + selected_offset;
    editor_duplicate_remove_gltf_tree(instance, unique_group);
    for (int mesh = start + (int)instance->mesh_count - 1; mesh >= start;
         --mesh) {
      if (mesh != remove_target)
        scene_remove_mesh(mesh);
    }
    instance = &scene->gltf_instances[instance_index];
    instance->mesh_start_index = (size_t)start;
    instance->mesh_count = 1;
    selected_mesh = start;
    for (uint32_t node = 0; node < graph->node_count; ++node) {
      const int32_t mesh_idx = graph->nodes[node].mesh_idx;
      graph->nodes[node].mesh_idx = mesh_idx == selected_offset ? 0 : -1;
    }
    if (!instance->source_path) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    scene_tree_register_gltf(scene, instance, instance->source_path);
    const int32_t group = editor_duplicate_instance_group(instance);
    if (group < 0) {
      editor_duplicate_discard_latest_instance();
      editor_duplicate_snapshot_clear(pending);
      return false;
    }
    snprintf(scene->tree.nodes[group].name,
             sizeof(scene->tree.nodes[group].name), "%s", unique_group);
  }

  scene_bump_gltf_revision(scene);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
  const bool started = editor_duplicate_start_placement(
      selected_mesh, (int)instance_index, whole_instance, tree_start);
  editor_duplicate_snapshot_clear(pending);
  return started;
}

static void editor_duplicate_cancel_placement(void) {
  if (!s_duplicate_placement_active)
    return;
  s_duplicate_placement_active = false;
  if (s_duplicate_gltf_instance_index >= 0 &&
      s_duplicate_gltf_instance_index < (int)scene->gltf_instance_count) {
    GLTFInstance *instance =
        &scene->gltf_instances[s_duplicate_gltf_instance_index];
    char group_name[sizeof(scene->tree.nodes[0].name)] = {0};
    const int32_t group = editor_duplicate_instance_group(instance);
    if (group >= 0)
      snprintf(group_name, sizeof(group_name), "%s",
               scene->tree.nodes[group].name);
    editor_duplicate_remove_gltf_tree(instance, group >= 0 ? group_name : NULL);
    delete_gltf_instance(instance);
  } else if (s_duplicate_mesh_index >= 0 &&
             s_duplicate_mesh_index < (int)scene->meshes.count) {
    editor_duplicate_remove_mesh_tree(s_duplicate_mesh_index);
    scene_remove_mesh(s_duplicate_mesh_index);
  }
  s_duplicate_mesh_index = -1;
  s_duplicate_gltf_instance_index = -1;
  bool restored = false;
  if (s_duplicate_source_whole_gltf &&
      s_duplicate_source_gltf_instance_index >= 0 &&
      s_duplicate_source_gltf_instance_index < (int)scene->gltf_instance_count)
    restored = editor_duplicate_select_gltf_group(
        (size_t)s_duplicate_source_gltf_instance_index);
  else if (s_duplicate_source_mesh_index >= 0 &&
           s_duplicate_source_mesh_index < (int)scene->meshes.count) {
    hierarchy_select(s_duplicate_source_mesh_index);
    restored =
        editor.inspector.selected_mesh_index == s_duplicate_source_mesh_index;
    if (!restored) {
      inspector_select_mesh(s_duplicate_source_mesh_index);
      restored =
          editor.inspector.selected_mesh_index == s_duplicate_source_mesh_index;
    }
  }
  if (!restored)
    inspector_deselect();
  s_duplicate_source_mesh_index = -1;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
}

static void editor_duplicate_finish_placement(void) {
  if (!s_duplicate_placement_active)
    return;
  s_duplicate_placement_active = false;
  s_duplicate_mesh_index = -1;
  s_duplicate_gltf_instance_index = -1;
  s_duplicate_source_mesh_index = -1;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
}

static bool editor_duplicate_standalone_mesh(int source_index) {
  if (!scene || source_index < 0 || source_index >= (int)scene->meshes.count ||
      scene->tree.count > SCENE_TREE_MAX_NODES - 3)
    return false;
  const Mesh source = scene->meshes.items[source_index];
  if (source.jointCount > 0 || source.megaBaseVertex == UINT32_MAX) {
    message(MSG_ERROR,
            "Dynamic or skinned mesh duplication requires a glTF instance");
    return false;
  }
  Mesh duplicate = source;
  char name[256];
  snprintf(name, sizeof(name), "Copy of %.240s",
           source.name ? source.name : "Mesh");
  duplicate.name = strdup(name);
  duplicate.node = NULL;
  duplicate.morph_data = NULL;
  duplicate.bone_overrides = NULL;
  duplicate.looseEdges = NULL;
  duplicate.physics_body_id = 0;
  duplicate.foreign_identity = 0;
  if (!duplicate.name)
    return false;
  if (source.looseEdgeCount) {
    if (!source.looseEdges ||
        source.looseEdgeCount > SIZE_MAX / (2 * sizeof(*source.looseEdges))) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    const size_t edge_index_count = (size_t)source.looseEdgeCount * 2;
    duplicate.looseEdges =
        malloc(edge_index_count * sizeof(*duplicate.looseEdges));
    if (!duplicate.looseEdges) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    memcpy(duplicate.looseEdges, source.looseEdges,
           edge_index_count * sizeof(*duplicate.looseEdges));
  }
  if (source.morph_data) {
    duplicate.morph_data = calloc(1, sizeof(*duplicate.morph_data));
    if (!duplicate.morph_data) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    duplicate.morph_data->target_count = source.morph_data->target_count;
    if (source.morph_data->target_count) {
      if (!source.morph_data->weights ||
          source.morph_data->target_count > SIZE_MAX / sizeof(float)) {
        mesh_destroy(VK_NULL_HANDLE, &duplicate);
        return false;
      }
      duplicate.morph_data->weights =
          malloc(source.morph_data->target_count * sizeof(float));
      if (!duplicate.morph_data->weights) {
        mesh_destroy(VK_NULL_HANDLE, &duplicate);
        return false;
      }
      memcpy(duplicate.morph_data->weights, source.morph_data->weights,
             source.morph_data->target_count * sizeof(float));
    }
  }
  if (source.bone_override_capacity) {
    if (!source.bone_overrides) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    duplicate.bone_overrides = malloc(source.bone_override_capacity *
                                      sizeof(*duplicate.bone_overrides));
    if (!duplicate.bone_overrides) {
      mesh_destroy(VK_NULL_HANDLE, &duplicate);
      return false;
    }
    memcpy(duplicate.bone_overrides, source.bone_overrides,
           source.bone_override_capacity * sizeof(*duplicate.bone_overrides));
  }
  if (!meshes_reserve(&scene->meshes, scene->meshes.count + 1) ||
      !meshes_append_prepared(&scene->meshes, &duplicate, 1)) {
    mesh_destroy(VK_NULL_HANDLE, &duplicate);
    return false;
  }
  const int index = (int)scene->meshes.count - 1;
  const int32_t node = scene_tree_add_node(&scene->tree, name, 0, index);
  if (node < 0) {
    scene_remove_mesh(index);
    return false;
  }
  scene->meshes.items[index].node = (void *)(uintptr_t)node;
  scene_tree_add_node(&scene->tree, "Material", node, -1);
  if (scene->meshes.items[index].collider_type)
    physics_rebuild_mesh(&scene->meshes.items[index]);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  markMeshesSSBODirty(&context);
  return editor_duplicate_start_placement(index, -1, false,
                                          scene->tree.count - 2);
}

static void editor_duplicate_selected(void) {
  if (s_duplicate_placement_active || s_pending_duplicate.active ||
      s_grab_active) {
    message(MSG_WARNING, "Finish the current duplicate placement first");
    return;
  }
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (!scene || mesh_index < 0 || mesh_index >= (int)scene->meshes.count) {
    message(MSG_WARNING, "Select a mesh or glTF hierarchy group to duplicate");
    return;
  }
  s_duplicate_source_mesh_index = mesh_index;
  s_duplicate_source_gltf_instance_index = -1;
  s_duplicate_source_whole_gltf = false;
  GLTFInstance *instance = find_gltf_instance_for_mesh(mesh_index);
  if (!instance) {
    if (!editor_duplicate_standalone_mesh(mesh_index)) {
      s_duplicate_source_mesh_index = -1;
      message(MSG_ERROR, "Could not duplicate selected mesh");
    }
    return;
  }
  s_duplicate_source_gltf_instance_index =
      (int)(instance - scene->gltf_instances);
  const bool whole_instance = editor_gltf_group_is_selected(instance);
  s_duplicate_source_whole_gltf = whole_instance;
  if (!editor_duplicate_snapshot_instance(instance, mesh_index,
                                          whole_instance)) {
    s_duplicate_source_mesh_index = -1;
    s_duplicate_source_gltf_instance_index = -1;
    s_duplicate_source_whole_gltf = false;
    message(MSG_ERROR, "Could not prepare the selected glTF duplicate");
  }
}

static void delete_selected_mesh(void) {
  int mi = editor.inspector.selected_mesh_index;
  const bool has_mesh = mi >= 0 && mi < (int)scene->meshes.count;
  ObsMonadInspectorDeleteAction delete_action;
  if (!obs_monad_live_editor_inspector_delete_action(has_mesh, &delete_action))
    return;

  // ── Delete only the collider ──────────────────────────────────────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_COLLIDER) {
    Mesh *m = &scene->meshes.items[mi];
    m->collider_type = 0;
    m->mass = 0.0f;
    m->friction = 0.0f;
    m->restitution = 0.0f;
    extern void physics_destroy_body(Mesh * m);
    physics_destroy_body(m);
    (void)editor_set_inspector_mode("default");
    extern bool scene_topology_dirty;
    scene_topology_dirty = true;
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Collider removed");
    return;
  }

  // ── Delete only the material (mark as no-material / wireframe) ────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_MATERIAL) {
    Mesh *m = &scene->meshes.items[mi];
    m->textureIndex = -1;
    m->normalMapIndex = -1;
    m->metallicRoughIndex = -1;
    m->aoIndex = -1;
    m->emissiveIndex = -1;
    m->transmissionIndex = -1;
    m->thicknessIndex = -1;
    m->materialIndex = -1;
    m->baseColorFactor[0] = CT.wireframe.r;
    m->baseColorFactor[1] = CT.wireframe.g;
    m->baseColorFactor[2] = CT.wireframe.b;
    m->baseColorFactor[3] = CT.wireframe.a;
    m->metallicFactor = 0.0f;
    m->roughnessFactor = 1.0f;
    m->emissiveStrength = 0.0f;
    m->wireframe = true;
    // Remove the Material child node from the scene tree
    const int32_t mesh_node_idx = scene_tree_find_mesh(&scene->tree, mi);
    if (mesh_node_idx >= 0) {
      int32_t c = scene->tree.nodes[mesh_node_idx].first_child;
      while (c >= 0) {
        if (strcmp(scene->tree.nodes[c].name, "Material") == 0) {
          scene_tree_remove_node(c);
          break;
        }
        c = scene->tree.nodes[c].next_sibling;
      }
    }
    (void)editor_set_inspector_mode("default");
    extern bool scene_topology_dirty;
    scene_topology_dirty = true;
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Material removed");
    return;
  }

  // ── Delete only the skeleton override (bone poses) ────────────────────
  if (delete_action == OBS_MONAD_INSPECTOR_DELETE_SKELETON) {
    Mesh *m = &scene->meshes.items[mi];
    mesh_bone_overrides_clear(m);
    editor_selected_bone = NULL;
    s_bone_tree_state.selected_index = -1;
    (void)editor_set_inspector_mode("default");
    markMeshesSSBODirty(&context);
    message(MSG_SUCCESS, "Skeleton poses reset");
    return;
  }

  // ── Delete whole mesh / GLTF instance ────────────────────────────────
  if (mi < 0) {
    for (int i = 0; i < scene->tree.count; i++) {
      SceneNode *n = &scene->tree.nodes[i];
      if (n->mesh_index >= 0)
        continue;
      if (!n->selected_group)
        continue;
      int32_t c = n->first_child;
      if (c >= 0 && scene->tree.nodes[c].mesh_index >= 0) {
        int child_mi = scene->tree.nodes[c].mesh_index;
        GLTFInstance *inst = find_gltf_instance_for_mesh(child_mi);
        if (inst) {
          delete_gltf_instance(inst);
          extern bool scene_topology_dirty;
          scene_topology_dirty = true;
          inspector_deselect();
          markMeshesSSBODirty(&context);
          message(MSG_SUCCESS, "GLTF deleted");
          return;
        }
      }
    }
    return;
  }

  if (mi >= (int)scene->meshes.count)
    return;

  GLTFInstance *inst = find_gltf_instance_for_mesh(mi);
  EditorSceneDeleteUndoEntry deletion = {0};
  if (!inst) {
    deletion.tree_before = malloc(sizeof(*deletion.tree_before));
    if (!deletion.tree_before) {
      message(MSG_ERROR, "Could not prepare mesh deletion undo");
      return;
    }
    *deletion.tree_before = scene->tree;
    deletion.owner_scene = scene;
    deletion.mesh_index = (size_t)mi;
    deletion.original_mesh_count = scene->meshes.count;
    deletion.previous_mesh_revision = scene->mesh_revision;
    deletion.selected_mesh_index = mi;
  }

  if (inst && inst->mesh_count == 1) {
    delete_gltf_instance(inst);
    message(MSG_SUCCESS, "GLTF deleted");
  } else if (inst && inst->mesh_count > 1) {
    for (int i = 0; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mi) {
        scene_tree_remove_node(i);
        break;
      }
    }
    scene_remove_mesh(mi);
    message(MSG_SUCCESS, "Mesh deleted");
  } else {
    for (int i = 0; i < scene->tree.count; i++) {
      if (scene->tree.nodes[i].mesh_index == mi) {
        scene_tree_remove_node(i);
        break;
      }
    }
    if (deletion.tree_before)
      deletion.deleted_mesh = scene_take_mesh(scene, (size_t)mi);
    else
      scene_remove_mesh(mi);
    message(MSG_SUCCESS, "Mesh deleted");
  }

  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  inspector_deselect();
  markMeshesSSBODirty(&context);
  if (deletion.tree_before) {
    deletion.expected_mesh_count = scene->meshes.count;
    deletion.expected_mesh_revision = scene->mesh_revision;
    deletion.expected_tree_revision = scene->tree.revision;
    editor_scene_delete_history_push(deletion);
  }
}

/// open_animation_editor — implementation group
static void open_animation_editor(void) {
  int idx = editor.inspector.selected_mesh_index;
  if (idx < 0) {
    message(MSG_WARNING, "Select a mesh first");
    return;
  }
  if (!anim_editor_open(idx)) {
    message(MSG_WARNING, "No animations on this mesh");
    return;
  }
  editor_open_panel(PANEL_BOTTOM);
}
// Fast, portable case-insensitive substring search
static bool str_contains_ci(const char *haystack, const char *needle) {
  if (!*needle)
    return true;
  char nc = (*needle >= 'A' && *needle <= 'Z') ? *needle + 32 : *needle;
  for (const char *h = haystack; *h; h++) {
    char hc = (*h >= 'A' && *h <= 'Z') ? *h + 32 : *h;
    if (hc == nc) {
      const char *h1 = h + 1;
      const char *n1 = needle + 1;
      while (*n1) {
        char h1c = (*h1 >= 'A' && *h1 <= 'Z') ? *h1 + 32 : *h1;
        char n1c = (*n1 >= 'A' && *n1 <= 'Z') ? *n1 + 32 : *n1;
        if (h1c != n1c)
          break;
        h1++;
        n1++;
      }
      if (!*n1)
        return true;
    }
  }
  return false;
}

static void update_search_scroll(void) {
  FileManagerState *s = &editor.file_manager;
  if (s_search_match_count > 0 && s_search_current_idx >= 0) {
    s_search_prev_match_idx = s->selected_index > 0 ? s->selected_index : 0;
    s->selected_index = s_search_matches[s_search_current_idx];
    s_fs_tree_state.selected_index = s->selected_index;
    int64_t selected = s->selected_index;
    (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
    float lh = editor.font->ascent - editor.font->descent + LH_EXTRA + 6.0f;
    float target_y_pos = s->selected_index * lh;
    float ch = editor.panels[PANEL_RIGHT].size * editor.inspector_fs_split -
               TITLE_H - PAD;
    float scroll_target = s_fs_tree_state.scroll_target;
    if (!obs_monad_live_editor_tree_scroll_center_target(target_y_pos, ch,
                                                         &scroll_target)) {
      fprintf(stderr, "Monad filesystem search scroll policy failed\n");
      return;
    }
    s_fs_tree_state.scroll_start = s_fs_tree_state.scroll_y;
    s_fs_tree_state.scroll_target = scroll_target;
    s_fs_tree_state.scroll_t = 0.0f;
    s_search_anim_t = 0.0f;
  }
}

void search_next(void) {
  if (!s_is_searching || s_search_match_count == 0)
    return;
  int next_index = s_search_current_idx;
  if (!obs_monad_live_editor_filesystem_search_next_index(
          s_search_current_idx, s_search_match_count, 1, &next_index)) {
    fprintf(stderr, "Monad filesystem search navigation policy failed\n");
    return;
  }
  s_search_current_idx = next_index;
  update_search_scroll();
}

void search_prev(void) {
  if (!s_is_searching || s_search_match_count == 0)
    return;
  int previous_index = s_search_current_idx;
  if (!obs_monad_live_editor_filesystem_search_next_index(
          s_search_current_idx, s_search_match_count, -1, &previous_index)) {
    fprintf(stderr, "Monad filesystem search navigation policy failed\n");
    return;
  }
  s_search_current_idx = previous_index;
  update_search_scroll();
}

void search_execute(void) {
  FileManagerState *s = &editor.file_manager;
  s_search_match_count = 0;
  s_search_current_idx = -1;
  if (s_search_input.bytes == 0)
    return;

  FsCache *cache = get_or_build_cache(s->current_path, false);
  char best_matches[256][256];

  for (int i = 0; i < cache->count; i++) {
    const char *filename = strrchr(cache->paths[i], '/');
    filename = filename ? filename + 1 : cache->paths[i];

    if (str_contains_ci(filename, s_search_input.text)) {
      snprintf(best_matches[s_search_match_count], 256, "%s/%s",
               s->current_path, cache->paths[i]);
      s_search_match_count++;
      if (s_search_match_count >= 256)
        break;
    }
  }

  if (s_search_match_count > 0) {
    // Expand parents for ALL matches
    for (int m = 0; m < s_search_match_count; m++) {
      char temp[256];
      strncpy(temp, best_matches[m], sizeof(temp));
      char *last_slash;
      while ((last_slash = strrchr(temp, '/')) != NULL) {
        *last_slash = '\0';
        if (strlen(temp) < strlen(s->current_path))
          break;

        bool expanded = false;
        (void)obs_monad_live_editor_filesystem_tree_command("expand", temp,
                                                            &expanded);
      }
    }
    file_manager_refresh();

    // Map string matches to rendered UI indices
    int mapped_count = 0;
    for (int m = 0; m < s_search_match_count; m++) {
      for (int i = 0; i < s->item_count; i++) {
        if (strcmp(s->items[i].full_path, best_matches[m]) == 0) {
          s_search_matches[mapped_count++] = i;
          break;
        }
      }
    }
    s_search_match_count = mapped_count;

    if (s_search_match_count > 0) {
      s_search_current_idx = 0;
      update_search_scroll();
    }
  }
}

ObsEditorSearchState editor_search_state(void) {
  return (ObsEditorSearchState){
      .active = s_is_searching,
      .query = s_search_input.text,
      .match_count = s_search_match_count,
      .current_index = s_search_current_idx,
  };
}

void editor_search_insert_char(uint32_t codepoint) {
  if (obs_buffer_insert(&s_search_input, codepoint)) {
    search_execute();
    s_search_last_key_time = glfwGetTime();
  }
}

void editor_search_backspace(void) {
  if (obs_buffer_backspace(&s_search_input)) {
    search_execute();
    s_search_last_key_time = glfwGetTime();
  }
}

void editor_search_cursor_left(void) {
  (void)obs_buffer_move_left(&s_search_input);
  s_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_right(void) {
  (void)obs_buffer_move_right(&s_search_input);
  s_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_start(void) {
  obs_buffer_move_start(&s_search_input);
  s_search_last_key_time = glfwGetTime();
}

void editor_search_cursor_end(void) {
  obs_buffer_move_end(&s_search_input);
  s_search_last_key_time = glfwGetTime();
}

void editor_search_delete_char(void) {
  if (obs_buffer_delete(&s_search_input)) {
    search_execute();
    s_search_last_key_time = glfwGetTime();
  }
}

void editor_search_kill_line(void) {
  if (obs_buffer_kill_line(&s_search_input)) {
    search_execute();
    s_search_last_key_time = glfwGetTime();
  }
}

static void search_start(void) {
  FileManagerState *s = &editor.file_manager;
  if (s_is_searching)
    return;

  if (!editor.panels[PANEL_RIGHT].open) {
    editor_open_panel(PANEL_RIGHT);
  }

  if (editor.fs_collapsed) {
    editor.fs_collapsed = false;
    editor.fs_split_start = editor.inspector_fs_split;
    editor.fs_split_target =
        editor.fs_split_saved > 0.0f ? editor.fs_split_saved : 0.5f;
    editor.fs_anim_t = 0.0f;
  }

  s_is_searching = true;
  obs_buffer_init(&s_search_input, 64, true);
  s_search_anim_t = 0.0f;
  s_search_match_count = 0;
  s_search_current_idx = -1;
  s_search_last_key_time = glfwGetTime();
  s_search_prev_match_idx = 0;

  bool ignored = false;
  (void)obs_monad_live_editor_filesystem_tree_command("save", "", &ignored);
  s_saved_selected_index = s->selected_index;
  s_saved_scroll_y = s_fs_tree_state.scroll_y;
  s_saved_scroll_target = s_fs_tree_state.scroll_target;
  s_fs_tree_state.scroll_start = s_fs_tree_state.scroll_y;
  s_fs_tree_state.scroll_t = 1.0f;

  keymap_set_overriding(&editor_search_keymap);
  set_active_text_input(editor_search_insert_char);
}

void search_cancel(void) {
  if (!s_is_searching)
    return;
  s_is_searching = false;
  s_search_commit_after_asset_preview = false;
  FileManagerState *s = &editor.file_manager;
  bool ignored = false;
  (void)obs_monad_live_editor_filesystem_tree_command("restore", "", &ignored);
  s->selected_index = s_saved_selected_index;
  int64_t selected = s->selected_index;
  (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);
  s_search_match_count = 0;
  s_search_current_idx = -1;

  s_fs_tree_state.scroll_y = s_saved_scroll_y;
  s_fs_tree_state.scroll_target = s_saved_scroll_target;
  s_fs_tree_state.scroll_start = s_saved_scroll_y;
  s_fs_tree_state.scroll_t = 1.0f;

  file_manager_refresh();

  keymap_clear_overriding();
  set_active_text_input(NULL);
}

static void search_commit(void) {
  if (!s_is_searching)
    return;
  FileManagerState *s = &editor.file_manager;
  if (s_search_current_idx >= 0 &&
      s_search_current_idx < s_search_match_count) {
    const int item_index = s_search_matches[s_search_current_idx];
    if (item_index >= 0 && item_index < s->item_count) {
      FileItem *item = &s->items[item_index];
      s->selected_index = item_index;
      s_fs_tree_state.selected_index = item_index;
      int64_t selected = item_index;
      (void)obs_monad_live_editor_filesystem_tree_selection(&selected, true);

      const char *dot = strrchr(item->name, '.');
      char extension[32] = {0};
      if (dot) {
        const size_t length = strlen(dot);
        if (length < sizeof(extension)) {
          for (size_t i = 0; i <= length; ++i)
            extension[i] = (char)tolower((unsigned char)dot[i]);
        } else {
          memcpy(extension, ".unknown", sizeof(".unknown"));
        }
      }
      ObsMonadFilesystemActivation activation;
      if (obs_monad_live_editor_filesystem_activation(
              extension, item->type == FILE_ITEM_FILE, &activation)) {
        if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_SCENE_PREVIEW) {
          const size_t path_length =
              strnlen(item->full_path, sizeof(s_asset_preview_path));
          if (path_length && path_length < sizeof(s_asset_preview_path)) {
            memcpy(s_asset_preview_path, item->full_path, path_length + 1);
            s_asset_preview_pending = true;
            s_search_commit_after_asset_preview = true;
          } else {
            message(MSG_ERROR, "Asset path is too long");
          }
        } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_IMAGE_PREVIEW) {
          float sh = (float)context.drawExtent.height;
          image_viewer_open(&s_image_viewer, item, s_ui_mx, sh - s_ui_my);
          search_finish();
        } else if (activation == OBS_MONAD_FILESYSTEM_ACTIVATE_TEXT) {
          if (!text_editor_open(item->full_path)) {
            message(MSG_ERROR, "Failed to open file in text editor");
          } else {
            editor_open_panel(PANEL_BOTTOM);
            search_finish();
          }
        }
      }
    }
  }
  if (s_is_searching)
    search_finish();
}

static void search_finish(void) {
  if (!s_is_searching)
    return;
  s_is_searching = false;

  keymap_clear_overriding();
  set_active_text_input(NULL);
}

static void cb_open_color_picker(void) {
  float sh = (float)context.drawExtent.height;
  float raw_y = sh - s_ui_my;
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (mesh_index >= 0 && mesh_index < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mesh_index];
    s_color_picker_targets_sdf = false;
    s_color_picker_object_index = mesh_index;
    s_color_picker_scene = scene;
    s_color_picker_scene_epoch = scene->mesh_revision;
    memcpy(s_color_picker_value, m->baseColorFactor,
           sizeof(s_color_picker_value));
    colorpicker_open(&s_color_picker, s_ui_mx, raw_y, s_color_picker_value,
                     s_color_picker_value, on_color_picked, NULL);
    return;
  }
  if (g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count) {
    s_color_picker_targets_sdf = true;
    s_color_picker_object_index = g_selected_sdf_index;
    s_color_picker_scene = scene;
    s_color_picker_scene_epoch = scene->sdf_lifetime_epoch;
    memcpy(s_color_picker_value, scene->sdfs[g_selected_sdf_index].color,
           sizeof(s_color_picker_value));
    colorpicker_open(&s_color_picker, s_ui_mx, raw_y, s_color_picker_value,
                     s_color_picker_value, on_color_picked, NULL);
    return;
  }
  message(MSG_WARNING, "Select a mesh or SDF primitive to pick its color.");
}

static void cb_close_color_picker(void) { colorpicker_close(&s_color_picker); }
static void cb_rotate_under_cursor(void) { editor_rotate_under_cursor(); }

ColorPickerState *editor_color_picker(void) { return &s_color_picker; }

/// Lifecycle

void editor_init(void) {
  memset(&editor, 0, sizeof(Editor));

  // ── Bottom — Text Editor ──────────────────────────────────────────────
  editor.panels[PANEL_BOTTOM] = (Panel){
      .side = PANEL_BOTTOM,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 280.0f,
      .min_size = 140.0f,
      .max_size = 600.0f,
      .ease_fn = ease_quart_out,
      .title = "Text Editor",
      .render_content = render_text_editor_panel,
  };

  // ── Right — Inspector ─────────────────────────────────────────────────
  editor.panels[PANEL_RIGHT] = (Panel){
      .side = PANEL_RIGHT,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 420.0f,
      .min_size = 200.0f,
      .max_size = 600.0f,
      .ease_fn = ease_quart_out,
      .title = "Inspector",
      .render_content = render_right_panel,
  };

  // ── Top — Vertico ─────────────────────────────────────────────────────
  editor.panels[PANEL_TOP] = (Panel){
      .side = PANEL_TOP,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 380.0f,
      .min_size = 100.0f,
      .max_size = 800.0f,
      .ease_fn = ease_quart_out,
      .title = "Console",
      .render_content = render_vertico_panel,
  };

  // ── Left — Hierarchy ──────────────────────────────────────────────────
  editor.panels[PANEL_LEFT] = (Panel){
      .side = PANEL_LEFT,
      .open = false,
      .t = 0.0f,
      .target_t = 0.0f,
      .size = 320.0f,
      .min_size = 200.0f,
      .max_size = 500.0f,
      .ease_fn = ease_quart_out,
      .title = "Hierarchy",
      .render_content = render_hierarchy,
  };

  // ── Sub-states ────────────────────────────────────────────────────────
  editor.inspector.selected_mesh_index = -1;
  editor.inspector.show_aabb = false; /* the outline shows what is selected */
  editor.inspector.aabb_full_lines = false;
  editor.inspector.aabb_use_mesh_color = true;
  editor.inspector.aabb_color[0] = CT.bound.r;
  editor.inspector.aabb_color[1] = CT.bound.g;
  editor.inspector.aabb_color[2] = CT.bound.b;
  editor.inspector.aabb_color[3] = CT.bound.a;
  editor.hierarchy.selected_index = -1;
  editor.hierarchy.show_hidden = false;
  editor.inspector_fs_split = 0.5f; // Split inspector/filesystem at 50%
  editor.fs_split_target = 0.5f;
  editor.fs_split_start = 0.5f;
  editor.fs_split_saved = 0.5f;
  editor.fs_anim_t = 1.0f;
  editor.fs_collapsed = false;
  editor.last_tab_click_time = 0.0;

  // Cache SVGs instantly via our zero-copy binary pipeline
  editor.file_manager.icon_folder =
      texture_pool_add_svg(&context, "./assets/icons/Folder.svg", 16, 16);
  editor.file_manager.icon_file =
      texture_pool_add_svg(&context, "./assets/icons/File.svg", 16, 16);
  editor.file_manager.icon_arrow_right = texture_pool_add_svg(
      &context, "./assets/icons/GuiTreeArrowRight.svg", 16, 16);
  editor.file_manager.icon_arrow_down = texture_pool_add_svg(
      &context, "./assets/icons/GuiTreeArrowDown.svg", 16, 16);
  s_icon_lock =
      texture_pool_add_svg(&context, "./assets/icons/Lock.svg", 16, 16);
  s_icon_mesh =
      texture_pool_add_svg(&context, "./assets/icons/MeshItem.svg", 16, 16);
  s_icon_world = texture_pool_add_svg(
      &context, "./assets/icons/WorldEnvironment.svg", 16, 16);
  s_icon_visible = texture_pool_add_svg(
      &context, "./assets/icons/GuiVisibilityVisible.svg", 16, 16);
  s_icon_hidden = texture_pool_add_svg(
      &context, "./assets/icons/GuiVisibilityHidden.svg", 16, 16);
  s_icon_bone =
      texture_pool_add_svg(&context, "./assets/icons/Bone.svg", 16, 16);
  s_icon_skeleton = texture_pool_add_svg(
      &context, "./assets/icons/SkeletonModifier.svg", 16, 16);
  s_icon_material = texture_pool_add_svg(
      &context, "./assets/blender-icons/material.svg", 16, 16);
  s_icon_sdf = texture_pool_add_svg(
      &context, "./assets/blender-icons/proportional_center_on.svg", 16, 16);
  s_icon_col_cube =
      texture_pool_add_svg(&context, "./assets/blender-icons/cube.svg", 16, 16);
  s_icon_col_sphere = texture_pool_add_svg(
      &context, "./assets/blender-icons/sphere.svg", 16, 16);
  s_icon_col_capsule = texture_pool_add_svg(
      &context, "./assets/blender-icons/mesh_capsule.svg", 16, 16);
  editor_toolbar_init();
  s_icon_group = texture_pool_add_svg(
      &context, "./assets/blender-icons/outliner_collection.svg", 16, 16);
  s_icon_camera =
      texture_pool_add_svg(&context, "./assets/icons/Camera3D.svg", 16, 16);

  file_manager_navigate(file_manager_default_root());

  // ── Font ──────────────────────────────────────────────────────────────
  editor.font = load_editor_font(18);
  if (!editor.font) {
    fprintf(stderr,
            "Obsidian: no editor font available. Set OBSIDIAN_EDITOR_FONT "
            "to an accessible TTF/OTF file or install a monospace "
            "font visible to Fontconfig.\n");
    exit(EXIT_FAILURE);
  }

  keymap_init(&s_grab_keymap);
  keymap_init(&editor_search_keymap);
  keymap_init(&s_editor_frame_keymap);
  keymap_init(&s_image_editor_keymap);
  bool registered =
      obs_monad_live_editor_register_map("global", &keymap) &&
      obs_monad_live_editor_register_map("transform", &s_grab_keymap) &&
      obs_monad_live_editor_register_map("search", &editor_search_keymap) &&
      obs_monad_live_editor_register_map("frame-local",
                                         &s_editor_frame_keymap) &&
      obs_monad_live_editor_register_map("image-editor",
                                         &s_image_editor_keymap);
#define REGISTER_EDITOR_ACTION(name, action)                                   \
  registered =                                                                 \
      obs_monad_live_editor_register_action((name), (action)) && registered
  REGISTER_EDITOR_ACTION("editor-search-start", search_start);
  REGISTER_EDITOR_ACTION("editor-open-animation-editor", open_animation_editor);
  REGISTER_EDITOR_ACTION("editor-toggle-mesh-edit-mode",
                         editor_toggle_mesh_edit_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-vertex-select",
                         editor_mesh_edit_vertex_select_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-edge-select",
                         editor_mesh_edit_edge_select_mode);
  REGISTER_EDITOR_ACTION("editor-mesh-edit-face-select",
                         editor_mesh_edit_face_select_mode);
  REGISTER_EDITOR_ACTION("editor-extrude-or-scale",
                         editor_extrude_or_scale_action);
  REGISTER_EDITOR_ACTION("editor-grab-cursor-without-selection",
                         editor_grab_cursor_without_selection);
  REGISTER_EDITOR_ACTION("editor-grab-cursor-and-select",
                         editor_grab_cursor_and_select);
  REGISTER_EDITOR_ACTION("editor-grab-selected-mesh",
                         editor_grab_selected_mesh);
  REGISTER_EDITOR_ACTION("editor-open-color-picker", cb_open_color_picker);
  REGISTER_EDITOR_ACTION("editor-rotate-under-cursor", cb_rotate_under_cursor);
  REGISTER_EDITOR_ACTION("repl-toggle-detached",
                         obs_repl_panel_toggle_detached);
  REGISTER_EDITOR_ACTION("editor-close-color-picker", cb_close_color_picker);
  REGISTER_EDITOR_ACTION("editor-toggle-visibility",
                         toggle_selected_visibility);
  REGISTER_EDITOR_ACTION("editor-delete-selected", delete_selected_mesh);
  REGISTER_EDITOR_ACTION("editor-duplicate-selected",
                         editor_duplicate_selected);
  REGISTER_EDITOR_ACTION("editor-search-cancel", search_cancel);
  REGISTER_EDITOR_ACTION("editor-search-commit", search_commit);
  REGISTER_EDITOR_ACTION("editor-search-next", search_next);
  REGISTER_EDITOR_ACTION("editor-search-prev", search_prev);
  REGISTER_EDITOR_ACTION("editor-search-backspace", editor_search_backspace);
  REGISTER_EDITOR_ACTION("editor-search-cursor-left",
                         editor_search_cursor_left);
  REGISTER_EDITOR_ACTION("editor-search-cursor-right",
                         editor_search_cursor_right);
  REGISTER_EDITOR_ACTION("editor-search-cursor-start",
                         editor_search_cursor_start);
  REGISTER_EDITOR_ACTION("editor-search-cursor-end", editor_search_cursor_end);
  REGISTER_EDITOR_ACTION("editor-search-delete-char",
                         editor_search_delete_char);
  REGISTER_EDITOR_ACTION("editor-search-kill-line", editor_search_kill_line);
#undef REGISTER_EDITOR_ACTION
  if (!registered)
    fprintf(stderr,
            "Obsidian Monad: could not register editor keymap commands\n");

  colorpicker_init(&s_color_picker);
  image_viewer_init(&s_image_viewer);
  tree_view_state_init(&s_fs_tree_state);
  tree_view_state_init(&s_hier_tree_state);
  tree_view_state_init(&s_bone_tree_state);

  editor.last_time = glfwGetTime();
  editor.initialized = true;

  text_editor_init();
  anim_editor_init();
  obs_repl_panel_init();
}

void editor_cleanup(void) {
  if (!editor.initialized)
    return;
  if (s_mesh_edit.moving)
    grab_cancel();
  editor.mesh_edit_mode = false;
  editor_mesh_edit_release();
  editor_mesh_edit_history_clear();
  editor_scene_delete_history_clear();
  if (keymap_get_overriding() == &s_grab_keymap ||
      keymap_get_overriding() == &editor_search_keymap)
    keymap_clear_overriding();
  obs_repl_panel_cleanup();
  text_editor_cleanup();
  anim_editor_cleanup();
  if (editor.font) {
    destroy_font(editor.font);
    editor.font = NULL;
  }
  editor.initialized = false;
}

void editor_update(void) {
  if (!editor.initialized)
    return;
  if (editor.mesh_edit_mode &&
      (!scene || scene != s_mesh_edit.owner_scene ||
       s_mesh_edit.mesh_index < 0 ||
       s_mesh_edit.mesh_index >= (int)scene->meshes.count ||
       scene->mesh_revision != s_mesh_edit.owner_mesh_revision)) {
    if (s_mesh_edit.moving)
      grab_cancel();
    editor.mesh_edit_mode = false;
    editor_mesh_edit_release();
    message(MSG_WARNING, "Edit Mode closed because its mesh changed");
  }

  double now = glfwGetTime();
  float dt = obs_editor_frames_iteration_active()
                 ? delta_time
                 : (float)(now - editor.last_time);
  editor.last_time = now;
  if (dt > EDITOR_MAX_DT)
    dt = EDITOR_MAX_DT;
  if (s_message.copied_feedback_timer > 0.0f) {
    s_message.copied_feedback_timer -= dt;
    if (s_message.copied_feedback_timer < 0.0f)
      s_message.copied_feedback_timer = 0.0f;
  }
  s_ui_dt = dt;
  editor_async_gltf_poll();
  editor_async_obj_poll();
  if (s_asset_preview_pending) {
    s_asset_preview_pending = false;
    bool needs_load = false;
    const char *extension = strrchr(s_asset_preview_path, '.');
    const bool model_only = extension && (strcasecmp(extension, ".gltf") == 0 ||
                                          strcasecmp(extension, ".glb") == 0);
    ObsSceneBuffer *buffer =
        obs_scene_buffer_open_async(s_asset_preview_path, &needs_load);
    const bool frame_created =
        buffer && (model_only ? obs_editor_frame_create_model(buffer, true)
                              : obs_editor_frame_create(buffer, true));
    if (!frame_created) {
      if (buffer && needs_load)
        obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
      message(MSG_ERROR, "Could not open asset preview");
    } else {
      if (!model_only) {
        editor_open_panel(PANEL_LEFT);
        editor_open_panel(PANEL_RIGHT);
      }
      if (needs_load) {
        Scene *target = obs_scene_buffer_scene(buffer);
        const bool queued = extension && strcasecmp(extension, ".obj") == 0
                                ? editor_async_obj_request_for_scene(
                                      target, s_asset_preview_path)
                                : editor_async_gltf_request_for_scene(
                                      target, s_asset_preview_path);
        if (!queued) {
          obs_scene_buffer_set_asset_state(buffer, OBS_SCENE_ASSET_FAILED);
          message(MSG_ERROR, "Could not queue asynchronous asset load");
        } else {
          message(MSG_INFO, "Loading asset asynchronously");
        }
      } else if (obs_scene_buffer_asset_state(buffer) ==
                     OBS_SCENE_ASSET_READY &&
                 obs_scene_buffer_mesh_count(buffer) > 0) {
        if (model_only)
          obs_editor_frames_model_loaded(buffer);
        else
          inspector_select_mesh(0);
      }
      if (s_search_commit_after_asset_preview)
        search_finish();
    }
    s_search_commit_after_asset_preview = false;
  }
  if (s_gltf_import_pending) {
    s_gltf_import_pending = false;
    ObsSceneBuffer *destination = obs_scene_buffer_at(0);
    Scene *destination_scene = obs_scene_buffer_scene(destination);
    Scene *preview_scene = scene;
    if (!destination_scene || destination_scene == preview_scene) {
      message(MSG_WARNING, "No separate scene to import into");
    } else {
      scene = destination_scene;
      const bool imported = load_gltf(s_gltf_import_path, destination_scene);
      scene = preview_scene;
      if (imported)
        message(MSG_SUCCESS, "glTF imported into the main scene");
      else
        message(MSG_ERROR, "Could not import glTF");
    }
  }

  if (s_file_drag_active && s_file_drag_item) {
    bool over_panel = false;
    for (int i = 0; i < PANEL_COUNT; i++) {
      Panel *p = &editor.panels[i];
      if (p->t < 0.0005f)
        continue;
      float px, py, pw, ph;
      panel_get_rect(p, &px, &py, &pw, &ph);
      if (s_ui_mx >= px && s_ui_mx <= px + pw && s_ui_my >= py &&
          s_ui_my <= py + ph) {
        over_panel = true;
        break;
      }
    }

    if (!over_panel && !s_file_drag_load_requested) {
      const char *ext = strrchr(s_file_drag_item->name, '.');
      if (ext &&
          (strcasecmp(ext, ".gltf") == 0 || strcasecmp(ext, ".glb") == 0)) {
        s_file_drag_load_requested =
            editor_async_gltf_request(s_file_drag_item->full_path);
        if (!s_file_drag_load_requested)
          message(MSG_ERROR, "Could not queue asynchronous glTF load");
      } else if (ext && strcasecmp(ext, ".obj") == 0) {
        s_file_drag_load_requested =
            editor_async_obj_request(s_file_drag_item->full_path);
        if (!s_file_drag_load_requested)
          message(MSG_ERROR, "Could not queue asynchronous OBJ load");
      }
    }
  }

  if (s_grab_active) {
    apply_grab_update();
  }

  if (s_ui_active_id == &editor.panels[PANEL_BOTTOM].size) {
    float sh = (float)context.drawExtent.height;
    float delta = (float)s_ui_my - s_ui_drag_start_y;
    float new_size = s_ui_drag_start_val + delta;
    if (new_size < TEXT_EDITOR_TITLE_H)
      new_size = TEXT_EDITOR_TITLE_H;
    if (new_size > sh - TITLE_H)
      new_size = sh - TITLE_H;
    editor.panels[PANEL_BOTTOM].size = new_size;
  } else if (s_bottom_anim_t < 1.0f) {
    s_bottom_anim_t += 5.0f * dt;
    if (s_bottom_anim_t >= 1.0f) {
      s_bottom_anim_t = 1.0f;
      editor.panels[PANEL_BOTTOM].size = s_bottom_target_size;
    } else {
      editor.panels[PANEL_BOTTOM].size =
          s_bottom_start_size + (s_bottom_target_size - s_bottom_start_size) *
                                    ease_quart_in_out(s_bottom_anim_t);
    }
  }

  if (s_color_picker.visible)
    colorpicker_update(&s_color_picker, dt, s_ui_mx,
                       (double)context.drawExtent.height - s_ui_my);

  if (s_image_viewer.visible)
    image_viewer_update(&s_image_viewer, dt, s_ui_mx, s_ui_my);

  float sh = (float)context.drawExtent.height;
  text_editor_update(dt, s_ui_mx, sh - s_ui_my);

  if (s_is_searching && s_search_anim_t < 1.0f)
    s_search_anim_t += 3.0f * dt;

  tree_view_update_scroll(&s_fs_tree_state, dt);
  tree_view_update_scroll(&s_hier_tree_state, dt);
  tree_view_update_scroll(&s_bone_tree_state, dt);
  anim_editor_update(dt, s_ui_mx, s_ui_my);

  float msg_h = editor.font
                    ? (editor.font->ascent - editor.font->descent + 32.0f)
                    : 50.0f;

  if (s_message.active || s_message.y > -(msg_h + 5.0f)) {
    float w = measure_text_width(editor.font, s_message.text, 1.0f) + 32.0f;

    s_message.hovered =
        (s_ui_mx >= s_message.x && s_ui_mx <= s_message.x + w &&
         s_ui_my >= s_message.y && s_ui_my <= s_message.y + msg_h);

    // Pause timer and lerp color on hover/drag
    if (s_message.hovered || s_message.is_dragging) {
      s_message.timer = 3.0f;
      s_message.hover_t += 10.0f * dt;
      if (s_message.hover_t > 1.0f)
        s_message.hover_t = 1.0f;
    } else {
      s_message.hover_t -= 10.0f * dt;
      if (s_message.hover_t < 0.0f)
        s_message.hover_t = 0.0f;

      if (s_message.active) {
        s_message.timer -= dt;
        if (s_message.timer <= 0.0f)
          s_message.active = false;
      }
    }

    float target_x = 20.0f;
    float target_y = s_message.active ? 20.0f : -(msg_h + 20.0f);

    if (s_message.is_dragging) {
      float raw_x = (float)s_ui_mx - s_message.drag_offset_x;
      float raw_y = (float)s_ui_my - s_message.drag_offset_y;

      float dx = raw_x - target_x;
      float dy = raw_y - target_y;
      float dist = sqrtf(dx * dx + dy * dy);

      // Radial rubber-band physics: pure circular clamping
      // Multiplying the previous 250.0 radius by sqrt(2) gives exactly double
      // the area!
      float limit = 353.5f;
      float pull_dist = dist / (1.0f + dist / limit);

      if (dist > 0.0001f) {
        s_message.x = target_x + (dx / dist) * pull_dist;
        s_message.y = target_y + (dy / dist) * pull_dist;
      } else {
        s_message.x = target_x;
        s_message.y = target_y;
      }
      s_message.vel_x = 0.0f;
      s_message.vel_y = 0.0f;
    } else {
      // Hooke's Law spring physics!
      float tension = 800.0f;
      float damp = 24.0f;

      float ax = (target_x - s_message.x) * tension - s_message.vel_x * damp;
      float ay = (target_y - s_message.y) * tension - s_message.vel_y * damp;

      s_message.vel_x += ax * dt;
      s_message.vel_y += ay * dt;
      s_message.x += s_message.vel_x * dt;
      s_message.y += s_message.vel_y * dt;
    }
  }

  // Animate FileSystem Splitter
  if (editor.fs_anim_t < 1.0f) {
    editor.fs_anim_t += 4.0f * dt; // 250ms duration
    if (editor.fs_anim_t >= 1.0f) {
      editor.fs_anim_t = 1.0f;
      editor.inspector_fs_split = editor.fs_split_target;
    } else {
      float e = ease_quart_in_out(editor.fs_anim_t);
      editor.inspector_fs_split =
          editor.fs_split_start +
          (editor.fs_split_target - editor.fs_split_start) * e;
    }
  }

  for (int i = 0; i < PANEL_COUNT; i++) {
    Panel *p = &editor.panels[i];
    float diff = p->target_t - p->t;

    if (fabsf(diff) < 0.0001f) {
      p->t = p->target_t;
    } else {
      // Exponential approach: smooth, frame-rate independent
      p->t += diff * EDITOR_ANIM_SPEED * dt;
    }
  }

  obs_repl_panel_update(dt, s_ui_mx,
                        (double)context.drawExtent.height - s_ui_my);
}

/// field_vec3_expanded — implementation group
static bool field_vec3_expanded(float cx, float *row, float col2_x, float cw,
                                const char *label, float *v, float speed) {
  bool changed = false;
  float lh = editor.font->ascent - editor.font->descent + 6.0f;

  text(editor.font, label, cx, *row, CT.accent);

  Color colors_dim[3] = {CT.x_dark, CT.y_dark, CT.z_dark};
  Color colors_active[3] = {CT.x, CT.y, CT.z};
  const char *axis_labels[3] = {"X", "Y", "Z"};

  for (int i = 0; i < 3; i++) {
    if (i > 0) {
      *row -= lh + 6.0f;
    }

    float box_y = *row - editor.font->descent - 3.0f;
    float box_h = lh;
    float field_w = cw - (col2_x - cx);
    bool hovered = (s_ui_mx >= col2_x && s_ui_mx <= col2_x + field_w &&
                    s_ui_my >= box_y && s_ui_my <= box_y + box_h);
    void *id = (void *)&v[i];

    bool is_active =
        (s_ui_active_id == id) || (hovered && s_ui_active_id == NULL);
    Color label_col = is_active ? colors_active[i] : colors_dim[i];

    text(editor.font, axis_labels[i], col2_x - 16.0f, *row, label_col);
    changed |= field_float(col2_x, *row, col2_x, field_w, "", &v[i], speed,
                           false, 0.0f, 0.0f, -1);
  }

  *row -= lh + 10.0f;
  return changed;
}

static float s_adjust_anim_t = 0.0f;
static bool s_adjust_anim_opened = false;
static bool s_adjust_visible = false;

void adjust_panel_reset_anim(void) {
  s_adjust_anim_t = 0.0f;
  s_adjust_anim_opened = false;
  s_adjust_visible = true;
}

static void render_adjust_panel(void) {
  if (!editor.font)
    return;

  // Detect fresh open: reset anim_t to 0 so it always slides up from below
  if (!s_adjust_anim_opened) {
    s_adjust_anim_t = 0.0f;
    s_adjust_anim_opened = true;
    s_adjust_visible = true;
  }

  // Drive animation toward target: 1.0 when open, 0.0 when closing
  float target = adjust_state.active ? 1.0f : 0.0f;
  s_adjust_anim_t += (target - s_adjust_anim_t) * 6.0f * s_ui_dt;
  if (fabsf(target - s_adjust_anim_t) < 0.0005f)
    s_adjust_anim_t = target;

  // Once fully closed, stop rendering
  if (!adjust_state.active && s_adjust_anim_t <= 0.0005f) {
    s_adjust_visible = false;
    return;
  }

  float eased = ease_cubic_out(s_adjust_anim_t);

  float w = 280.0f;
  float h = 360.0f;

  // Respect the left panel — never overlap the Hierarchy
  float left_edge = 20.0f;
  {
    Panel *lp = &editor.panels[PANEL_LEFT];
    if (lp->t > 0.0005f) {
      float lp_right = lerpf(-lp->size, 0.0f, lp->t) + lp->size;
      if (lp_right + 12.0f > left_edge)
        left_edge = lp_right + 12.0f;
    }
  }

  float x = left_edge;
  float y_visible = 20.0f;
  float y_hidden = -(h + 10.0f);
  float y = lerpf(y_hidden, y_visible, eased);

  vec4 radii = {8.0f, 8.0f, 8.0f, 8.0f};
  exQuad2D((vec2){x, y}, (vec2){w, h}, radii, 1.0f, CT.border, CT.bg);
  exQuad2D((vec2){x, y + h - TITLE_H}, (vec2){w, TITLE_H},
           (vec4){radii[0], radii[1], 0.0f, 0.0f}, 0.0f, CT.bg_alt, CT.bg_alt);

  const char *title = "Adjust Primitive";
  if (adjust_state.type == ADJUST_PRIMITIVE_TORUS)
    title = "Add Torus";
  text(editor.font, title, x + PAD, y + h - TITLE_H * 0.5f - 2.0f, CT.text);

  float cx = x + PAD;
  float cw = w - PAD * 2.0f;
  float col2 = cx + 155.0f; // Pushed right to clear text labels perfectly!
  float lh = editor.font->ascent - editor.font->descent + 6.0f;
  float row = y + h - TITLE_H - PAD;

  bool changed = false;

  if (adjust_state.type == ADJUST_PRIMITIVE_TORUS) {
    if (field_int(cx, row, col2, cw, "Major Segments",
                  &adjust_state.torus_major_segs, 3, 128, -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_int(cx, row, col2, cw, "Minor Segments",
                  &adjust_state.torus_minor_segs, 3, 64, -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_float(cx, row, col2, cw, "Major Radius",
                    &adjust_state.torus_major_rad, 0.01f, true, 0.01f, 100.0f,
                    -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_float(cx, row, col2, cw, "Minor Radius",
                    &adjust_state.torus_minor_rad, 0.01f, true, 0.01f, 100.0f,
                    -1))
      changed = true;
    row -= lh + 10.0f;
  }

  if (field_vec3_expanded(cx, &row, col2, cw, "Position", adjust_state.position,
                          0.05f))
    changed = true;
  if (field_vec3_expanded(cx, &row, col2, cw, "Rotation", adjust_state.rotation,
                          0.5f))
    changed = true;

  if (changed) {
    extern void regenerate_active_primitive(void);
    regenerate_active_primitive();
  }
}

static void editor_mesh_edit_draw_edge(uint32_t edge, Color color,
                                       bool emphasized) {
  vec2 a, b;
  if (!editor_mesh_edit_project_vertex(s_mesh_edit.edges[edge * 2], a, NULL) ||
      !editor_mesh_edit_project_vertex(s_mesh_edit.edges[edge * 2 + 1], b,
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

static void editor_mesh_edit_render_overlay(void) {
  if (!scene || s_mesh_edit.mesh_index < 0 ||
      s_mesh_edit.mesh_index >= (int)scene->meshes.count)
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
      for (uint32_t vertex = 0; vertex < s_mesh_edit.vertex_count; ++vertex) {
        const bool selected = s_mesh_edit.selection[vertex] != 0;
        const int vertex_layer = !selected ? 0
            : s_mesh_edit.active_element == (int)vertex ? 2 : 1;
        if (vertex_layer != layer)
          continue;
        vec2 point;
        if (!editor_mesh_edit_project_vertex(vertex, point, NULL))
          continue;
        point[1] = height - point[1];
        const bool is_selected = s_mesh_edit.selection[vertex] != 0;
        const bool is_active =
            is_selected && s_mesh_edit.active_element == (int)vertex;
        const Color color = is_active ? active : selected_vertex;
        circle2D(point, 3.1f,
                 is_selected ? vertex_outline : unselected_vertex_outline);
        circle2D(point, 2.25f, is_selected ? color : unselected);
      }
    }
    return;
  }

  if (editor.mesh_edit_selection_mode == 1) {
    for (uint32_t edge = 0; edge < s_mesh_edit.edge_count; ++edge) {
      const bool is_selected = s_mesh_edit.edge_selection[edge] != 0;
      const bool is_active =
          is_selected && s_mesh_edit.active_element == (int)edge;
      editor_mesh_edit_draw_edge(edge,
                                 is_active     ? active
                                 : is_selected ? selected_edge
                                               : unselected,
                                 is_selected);
    }
    return;
  }

  for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face) {
    vec2 points[3];
    bool valid = true;
    for (uint32_t corner = 0; corner < 3; ++corner) {
      if (!editor_mesh_edit_project_vertex(
              s_mesh_edit.indices[face * 3 + corner], points[corner], NULL)) {
        valid = false;
        break;
      }
      points[corner][1] = height - points[corner][1];
    }
    if (!valid)
      continue;
    if (s_mesh_edit.face_selection[face]) {
      triangle_col(points[0], selected_face_fill, points[1], selected_face_fill,
                   points[2], selected_face_fill);
    }
  }
  for (uint32_t edge = 0; edge < s_mesh_edit.edge_count; ++edge)
    editor_mesh_edit_draw_edge(edge, unselected, false);
  for (uint32_t face = 0; face < s_mesh_edit.face_count; ++face) {
    if (!s_mesh_edit.face_selection[face])
      continue;
    const bool is_active = s_mesh_edit.active_element == (int)face;
    const Color color = is_active ? active : selected_face_edge;
    editor_mesh_edit_draw_edge(s_mesh_edit.face_edges[face * 3], color,
                               !is_active);
    editor_mesh_edit_draw_edge(s_mesh_edit.face_edges[face * 3 + 1], color,
                               !is_active);
    editor_mesh_edit_draw_edge(s_mesh_edit.face_edges[face * 3 + 2], color,
                               !is_active);
  }
}

void editor_render(void) {
  if (!editor.initialized)
    return;
  ObsWindow *render_window = obs_window_from_glfw(context.window);
  if (render_window && render_window->window) {
    int window_width = 0, window_height = 0;
    int framebuffer_width = 0, framebuffer_height = 0;
    glfwGetWindowSize(render_window->window, &window_width, &window_height);
    glfwGetFramebufferSize(render_window->window, &framebuffer_width,
                           &framebuffer_height);
    if (render_window->pointerPositionKnown && window_width > 0 &&
        window_height > 0) {
      s_ui_mx =
          render_window->pointerX * (double)framebuffer_width / window_width;
      s_ui_my =
          (double)context.drawExtent.height -
          render_window->pointerY * (double)framebuffer_height / window_height;
    } else if (render_window != context.primary) {
      /* A secondary frame has its own pointer. Never reuse another frame's
       * last coordinates to drive hover or click rendering here. */
      s_ui_mx = -100000.0;
      s_ui_my = -100000.0;
    }
    s_ui_mdown = render_window->editorMouseLeftDown;
    s_ui_mclicked = render_window->editorMouseLeftClicked;
  }

  typedef struct {
    int32_t node;
    bool selected_ancestor;
    bool visible_ancestor;
  } SelectionDrawNode;
  static SelectionDrawNode selection_stack[SCENE_TREE_MAX_NODES];
  int top = 0;
  int32_t root_child =
      scene->tree.count > 0 ? scene->tree.nodes[0].first_child : -1;
  while (root_child >= 0 && top < SCENE_TREE_MAX_NODES) {
    selection_stack[top++] = (SelectionDrawNode){root_child, false, true};
    root_child = scene->tree.nodes[root_child].next_sibling;
  }
  for (size_t i = 0; i < scene->meshes.count; ++i)
    scene->meshes.items[i].outlined =
        (int)i == editor.inspector.selected_mesh_index;
  Color selection_border = {1.0f, 0.38f, 0.04f, 1.0f};
  Color selection_fill = {1.0f, 0.38f, 0.04f, 0.16f};
  EditorScreenBounds selection_bounds = {0};
  bool selected_sdf_in_bounds = false;
  while (top > 0) {
    SelectionDrawNode entry = selection_stack[--top];
    if (entry.node < 0 || entry.node >= scene->tree.count)
      continue;
    SceneNode *node = &scene->tree.nodes[entry.node];
    bool selected = entry.selected_ancestor || node->selected;
    bool visible = entry.visible_ancestor && node->visible;
    if (selected && visible &&
        (node->mesh_index >= 0 || node->sdf_index >= 0)) {
      if (node->mesh_index >= 0 && node->mesh_index < (int)scene->meshes.count)
        scene->meshes.items[node->mesh_index].outlined = true;
      EditorScreenBounds item_bounds = editor_scene_node_screen_bounds(node);
      if (item_bounds.valid) {
        if (!selection_bounds.valid) {
          selection_bounds = item_bounds;
        } else {
          selection_bounds.min_x =
              fminf(selection_bounds.min_x, item_bounds.min_x);
          selection_bounds.min_y =
              fminf(selection_bounds.min_y, item_bounds.min_y);
          selection_bounds.max_x =
              fmaxf(selection_bounds.max_x, item_bounds.max_x);
          selection_bounds.max_y =
              fmaxf(selection_bounds.max_y, item_bounds.max_y);
        }
        selected_sdf_in_bounds |= node->sdf_index == g_selected_sdf_index;
      }
    }
    int32_t child = node->first_child;
    while (child >= 0 && top < SCENE_TREE_MAX_NODES) {
      selection_stack[top++] = (SelectionDrawNode){child, selected, visible};
      child = scene->tree.nodes[child].next_sibling;
    }
  }
  if (!selected_sdf_in_bounds && g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count) {
    for (int32_t i = 1; i < scene->tree.count; ++i) {
      SceneNode *node = &scene->tree.nodes[i];
      if (node->sdf_index != g_selected_sdf_index ||
          !editor_scene_node_visible(i))
        continue;
      EditorScreenBounds item_bounds = editor_scene_node_screen_bounds(node);
      if (item_bounds.valid) {
        if (!selection_bounds.valid) {
          selection_bounds = item_bounds;
        } else {
          selection_bounds.min_x =
              fminf(selection_bounds.min_x, item_bounds.min_x);
          selection_bounds.min_y =
              fminf(selection_bounds.min_y, item_bounds.min_y);
          selection_bounds.max_x =
              fmaxf(selection_bounds.max_x, item_bounds.max_x);
          selection_bounds.max_y =
              fmaxf(selection_bounds.max_y, item_bounds.max_y);
        }
      }
      break;
    }
  }
  const ObsSceneBuffer *active_scene_buffer = obs_scene_buffer_current();
  if (selection_bounds.valid &&
      obs_scene_buffer_selected_mesh_bounds_mode(active_scene_buffer)) {
    float width = (float)context.drawExtent.width;
    float height = (float)context.drawExtent.height;
    float min_x = clampf(selection_bounds.min_x, 0.0f, width);
    float min_y = clampf(selection_bounds.min_y, 0.0f, height);
    float max_x = clampf(selection_bounds.max_x, 0.0f, width);
    float max_y = clampf(selection_bounds.max_y, 0.0f, height);
    if (max_x > min_x && max_y > min_y)
      exQuad2D((vec2){min_x, min_y}, (vec2){max_x - min_x, max_y - min_y},
               (vec4){2, 2, 2, 2}, 2.0f, selection_border, selection_fill);
  }
  if (s_selection_box_active) {
    float min_x = fminf(s_selection_box_start[0], s_selection_box_current[0]);
    float min_y = fminf(s_selection_box_start[1], s_selection_box_current[1]);
    float width = fabsf(s_selection_box_current[0] - s_selection_box_start[0]);
    float height = fabsf(s_selection_box_current[1] - s_selection_box_start[1]);
    if (width > 0.0f && height > 0.0f)
      exQuad2D((vec2){min_x, min_y}, (vec2){width, height}, (vec4){1, 1, 1, 1},
               1.0f, (Color){0.20f, 0.62f, 1.0f, 1.0f},
               (Color){0.20f, 0.62f, 1.0f, 0.18f});
  }

  editor_toolbar_render(editor.font);

  // Explicit Z-order: render BOTTOM panel last so it sits on top of the side
  // panels
  int render_order[] = {PANEL_TOP, PANEL_LEFT, PANEL_RIGHT, PANEL_BOTTOM};
  for (int i = 0; i < PANEL_COUNT; i++) {
    Panel *p = &editor.panels[render_order[i]];

    // Skip fully-closed, non-animating panels
    if (p->t < 0.0005f && p->target_t <= 0.0f)
      continue;

    float x, y, w, h;
    panel_get_rect(p, &x, &y, &w, &h);

    panel_draw_bg(p, x, y, w, h);

    if (p->render_content)
      p->render_content(p, x, y, w, h);

    panel_draw_titlebar(p, x, y, w, h);
  }

  colorpicker_render(&s_color_picker, editor.font);
  image_viewer_render(&s_image_viewer, editor.font);
  text_editor_render(editor.font);
  obs_repl_panel_render(editor.font);

  if (adjust_state.active || s_adjust_visible) {
    render_adjust_panel();
  }

  // Render the active notification popup
  float msg_h = editor.font
                    ? (editor.font->ascent - editor.font->descent + 32.0f)
                    : 50.0f;
  if (s_message.active || s_message.y > -(msg_h + 5.0f)) {
    float text_w = measure_text_width(editor.font, s_message.text, 1.0f);
    float pad = 16.0f;
    float copied_w = s_message.copied_feedback_timer > 0.0f ? 58.0f : 0.0f;
    float w = text_w + pad * 2.0f + copied_w;
    float h = msg_h;

    float x = s_message.x;
    float y = s_message.y;

    vec4 radii = {8.0f, 8.0f, 8.0f, 8.0f};

    // Shadow
    Color shadow = {0.0f, 0.0f, 0.0f, 0.3f};
    exQuad2D((vec2){x + 4.0f, y - 4.0f}, (vec2){w, h}, radii, 0.0f, shadow,
             shadow);

    // Themed Border
    Color base_border = CT.text_dim;
    if (s_message.type == MSG_ERROR)
      base_border = CT.error;
    else if (s_message.type == MSG_WARNING)
      base_border = CT.warning;
    else if (s_message.type == MSG_SUCCESS)
      base_border = CT.success;

    Color border = lerp_color(base_border, CT.border, s_message.hover_t);

    // Background and Border in a single call
    exQuad2D((vec2){x, y}, (vec2){w, h}, radii, 2.0f, border, CT.bg);

    // Text
    float ty = y + h * 0.5f - 2.0f; // Visual center
    text(editor.font, s_message.text, x + pad, ty, CT.text);
    if (copied_w > 0.0f) {
      Color copied_color = CT.success;
      exQuad2D((vec2){x + w - copied_w - 5.0f, y + 7.0f},
               (vec2){copied_w - 4.0f, h - 14.0f},
               (vec4){5.0f, 5.0f, 5.0f, 5.0f}, 0.0f, copied_color, CT.bg_alt);
      text(editor.font, "COPIED", x + w - copied_w + 3.0f, ty, CT.success);
    }
  }

  // Render active file drag
  if (s_file_drag_active && s_file_drag_item) {
    float dist = sqrtf(powf((float)s_ui_mx - s_file_drag_start_x, 2.0f) +
                       powf((float)s_ui_my - s_file_drag_start_y, 2.0f));
    if (dist > 5.0f && editor.font) {
      float tw = measure_text_width(editor.font, s_file_drag_item->name, 1.0f);
      float pad = 8.0f;
      float lh = editor.font->ascent - editor.font->descent;

      float draw_x = (float)s_ui_mx + 15.0f;
      float draw_y = (float)s_ui_my - 15.0f - lh - pad * 2.0f;

      exQuad2D((vec2){draw_x, draw_y},
               (vec2){tw + 20.0f + pad * 2.0f, lh + pad * 2.0f},
               (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f, CT.bg_alt, CT.bg_alt);

      Texture2D *icon = texture_pool_get(editor.file_manager.icon_file);
      if (s_file_drag_item->type == FILE_ITEM_DIR)
        icon = texture_pool_get(editor.file_manager.icon_folder);
      if (icon) {
        texture2D((vec2){draw_x + pad, draw_y + pad}, (vec2){16, 16}, icon,
                  CT.text);
      }

      text(editor.font, s_file_drag_item->name, draw_x + pad + 20.0f,
           draw_y + pad + lh * 0.5f - 2.0f, CT.text);
    }
  }

  if (editor.mesh_edit_mode)
    editor_mesh_edit_render_overlay();

  obs_editor_frames_render_window_layout();
  s_ui_mclicked = false; // Reset one-frame click flag
  if (render_window)
    render_window->editorMouseLeftClicked = false;
  s_grab_just_finished = false; // Clear the click-blocker
}

/// Panel Control

void editor_toggle_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  if (side == PANEL_RIGHT && p->open && obs_sdf_property_active()) {
    (void)editor_cancel_sdf_property_gesture();
    if (obs_sdf_property_active())
      return;
  }
  p->open = !p->open;
  p->target_t = p->open ? 1.0f : 0.0f;
}

void editor_open_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  p->open = true;
  p->target_t = 1.0f;
}

void editor_close_panel(PanelSide side) {
  Panel *p = &editor.panels[side];
  if (side == PANEL_RIGHT && obs_sdf_property_active()) {
    (void)editor_cancel_sdf_property_gesture();
    if (obs_sdf_property_active())
      return;
  }
  p->open = false;
  p->target_t = 0.0f;
}

bool editor_panel_is_open(PanelSide side) { return editor.panels[side].open; }

float editor_panel_visible_extent(PanelSide side) {
  if (side < 0 || side >= PANEL_COUNT)
    return 0.0f;
  Panel *panel = &editor.panels[side];
  float x, y, width, height;
  panel_get_rect(panel, &x, &y, &width, &height);
  (void)x;
  (void)y;
  (void)height;
  if (side == PANEL_RIGHT)
    return fmaxf(0.0f, fminf(width, (float)context.drawExtent.width - x));
  if (side == PANEL_LEFT)
    return fmaxf(0.0f, fminf(width, x + width));
  if (side == PANEL_TOP)
    return fmaxf(0.0f, fminf(height, (float)context.drawExtent.height - y));
  return fmaxf(0.0f, fminf(height, y + height));
}

/// Inspector API

void inspector_select_mesh_internal(int index) {
  if (editor.mesh_edit_mode && index != s_mesh_edit.mesh_index) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  editor.inspector.selected_mesh_index = index;
  editor.hierarchy.selected_index = index;
  gizmo.active = true;
  editor_selected_bone = NULL;
  s_bone_tree_state.selected_index = -1;

  scene_tree_expand_to_mesh(index);

  if (index < 0 || index >= (int)scene->meshes.count)
    return;

  Mesh *m = &scene->meshes.items[index];
  if (m->jointCount == 0 || !m->node)
    return;

  GLTFInstance *inst = find_gltf_instance_for_mesh(index);
  if (!inst || !inst->gltf_data)
    return;

  OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
  uint32_t node_idx = (uint32_t)(uintptr_t)m->node;
  int32_t skin_idx = osg->nodes[node_idx].skin_idx;
  if (skin_idx < 0)
    return;

  OmdlSkin *skin = &osg->skins[skin_idx];
  static bool is_joint[4096];
  memset(is_joint, 0, sizeof(is_joint));
  for (uint32_t j = 0; j < skin->joints_count; j++) {
    uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
    if (j_node < 4096)
      is_joint[j_node] = true;
  }
  for (uint32_t j = 0; j < skin->joints_count; j++) {
    uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
    int32_t p = osg->nodes[j_node].parent;
    if (p < 0 || !is_joint[p])
      osg->nodes[j_node].expanded = true;
  }
}

void inspector_select_mesh(int index) {
  (void)editor_set_inspector_mode("default");
  if (!hierarchy_select_mesh_single(index))
    return;
  inspector_select_mesh_internal(index);
}

void inspector_select_bone(void *bone) {
  editor_selected_bone = bone;
  (void)editor_set_inspector_mode("skeleton");

  int mesh_idx = editor.inspector.selected_mesh_index;
  if (mesh_idx >= 0) {
    scene_tree_expand_to_mesh(mesh_idx);

    GLTFInstance *inst = find_gltf_instance_for_mesh(mesh_idx);
    if (inst && inst->gltf_data && bone) {
      OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
      OmdlNode *bnode = (OmdlNode *)bone;
      int32_t b_idx = (int32_t)(bnode - osg->nodes);
      if (b_idx >= 0 && b_idx < (int32_t)osg->node_count) {
        int32_t p = osg->nodes[b_idx].parent;
        while (p >= 0) {
          osg->nodes[p].expanded = true;
          p = osg->nodes[p].parent;
        }
      }
    }
  }

  s_bone_needs_scroll = true;
}

void inspector_show_collider(void) {
  (void)editor_set_inspector_mode("collider");
}

void inspector_show_material(void) {
  (void)editor_set_inspector_mode("material");
}

void inspector_deselect(void) {
  if (editor.mesh_edit_mode) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  if (!hierarchy_select_mesh_single(-1))
    return;
  editor.inspector.selected_mesh_index = -1;
  g_selected_sdf_index = -1;

  editor.hierarchy.selected_index = -1;
  (void)editor_set_inspector_mode("default");
  gizmo.active = false;
  editor_selected_bone = NULL;
  s_bone_tree_state.selected_index = -1;
}

/// Hierarchy API

void hierarchy_select(int index) {
  if (editor.mesh_edit_mode && index != s_mesh_edit.mesh_index) {
    editor.mesh_edit_mode = false;
    editor.mesh_edit_selection_mode = 0;
    editor_mesh_edit_release();
  }
  (void)editor_set_inspector_mode("default");
  if (index >= 0 && index < (int)scene->meshes.count) {
    if (!hierarchy_select_mesh_single(index))
      return;
    editor.hierarchy.selected_index = index;
    editor.inspector.selected_mesh_index = index;
    gizmo.active = true;

    scene_tree_expand_to_mesh(index);
  } else {
    editor.hierarchy.selected_index = index;
    if (!hierarchy_select_mesh_single(-1))
      return;
    editor.inspector.selected_mesh_index = -1;
    gizmo.active = false;
  }
}
