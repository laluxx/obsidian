/// editor_internal — what the files of the editor share and nobody else sees
#pragma once
#include "editor.h"
#include "live_editor.h"
#include "tree_view.h"
#include "widgets.h"
#include "vertico.h"
#include "viewport_coordinates.h"
#include "vulkan_setup.h"

/// Types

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
#define EDITOR_MESH_EDIT_UNDO_CAPACITY 16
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
  double when;
  Vertex *alternate_vertices;
  EditorMeshGeometrySnapshot geometry_before;
  bool topology_change;
} EditorMeshEditUndoEntry;
// --- Image Viewer State ---
typedef struct {
  UIWindow window;
  int32_t tex_idx;
  bool visible;
  char filepath[256];
  char filename[64];
  size_t file_size;
} ImageViewerState;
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
#define CACHE_MAX_FILES 2048
typedef struct {
  char root[256];
  char paths[CACHE_MAX_FILES][128];
  int count;
} FsCache;
#define TITLE_H 32.0f     // Title-bar height
#define PAD 14.0f         // Inner padding
#define LH_EXTRA 5.0f     // Line height multiplier
#define FIELD_EXTRA 7.0f  // The same, for rows of fields
/* Persistent storage is mandatory: field_vec4_color hands its RGBA pointer
 * to a modal color picker, and ui_drag_float retains a pointer identity
 * across frames. Stack-local editor proxies would be dangling pointers. */
typedef struct {
  uint64_t ticket;
  float position[3], rgba[4], metallic, roughness;
  float radius, box_extents[3], smoothness, emissive[4], emissive_strength;
  int operation;
} ObsSdfPanelProxy;
typedef struct {
  float min_x, min_y, max_x, max_y;
  bool valid;
} EditorScreenBounds;

/// State

extern EditorMeshEditState ed_mesh_edit;
extern EditorMeshEditUndoEntry ed_mesh_edit_undo[EDITOR_MESH_EDIT_UNDO_CAPACITY];
extern size_t ed_mesh_edit_undo_count;
extern bool editor_show_bones;
extern void *editor_selected_bone;
extern int g_selected_sdf_index;
extern double ed_ui_mx;
extern double ed_ui_my;
extern bool ed_ui_mdown;
extern bool ed_ui_mclicked;
extern void *ed_ui_active_id;
extern float ed_ui_drag_start_y;
extern float ed_ui_drag_start_val;
extern ColorPickerState ed_color_picker;
extern bool ed_inspector_show_skeleton_only;
extern bool ed_inspector_show_material_only;
extern bool ed_inspector_show_collider_only;
extern float ed_ui_dt;
extern bool ed_grab_active;
extern bool ed_grab_just_finished;
extern bool ed_grab_cursor_moved;
extern bool ed_grab_exact_axis_pending;
extern bool ed_grab_exact_axis_apply;
extern int ed_transform_mode;
extern float ed_grab_snap_step_m;
extern double ed_rot_start_angle;
extern int ed_grab_axis;
extern bool ed_grab_custom_axis_active;
extern vec3 ed_grab_custom_axis;
extern float ed_grab_start_mx;
extern float ed_grab_start_my;
extern vec3 ed_grab_pivot;
extern bool ed_grab_is_bone;
extern int ed_grab_mesh_index;
extern KeyChordMap ed_grab_keymap;
extern ImageViewerState ed_image_viewer;
extern bool ed_bone_needs_scroll;
extern bool ed_file_drag_active;
extern FileItem *ed_file_drag_item;
extern float ed_file_drag_start_x;
extern float ed_file_drag_start_y;
extern bool ed_file_drag_load_requested;
extern int ed_file_drag_preview_mesh;
extern EditorPendingDuplicate ed_pending_duplicate;
extern bool ed_duplicate_placement_active;
extern bool ed_gltf_import_pending;
extern char ed_gltf_import_path[FILE_MANAGER_MAX_PATH];
extern bool ed_asset_preview_pending;
extern bool ed_search_commit_after_asset_preview;
extern char ed_asset_preview_path[FILE_MANAGER_MAX_PATH];
extern bool ed_is_searching;
extern ObsBuffer ed_search_input;
extern float ed_search_anim_t;
extern int ed_search_matches[256];
extern int ed_search_match_count;
extern int ed_search_current_idx;
extern double ed_search_last_key_time;
extern int ed_search_prev_match_idx;
extern KeyChordMap editor_search_keymap;
extern TreeViewState ed_fs_tree_state;
extern TreeViewState ed_hier_tree_state;
extern TreeViewState ed_bone_tree_state;
extern bool ed_selection_box_active;
extern vec2 ed_selection_box_start;
extern vec2 ed_selection_box_current;
extern ObsScroll ed_inspector_scroll;
extern ObsSdfPanelProxy ed_sdf_panel_proxy;
extern bool ed_adjust_visible;

/// mesh_edit.c

void editor_mesh_edit_history_clear(void);
void editor_mesh_edit_release(void);
bool editor_mesh_edit_transform_begin(int mode);
void editor_mesh_edit_transform_finish(bool commit);
bool editor_mesh_edit_apply_transform(mat4 transform);
void editor_mesh_edit_select_at(double x, double y, bool shift);
void editor_mesh_edit_render_overlay(void);

/// object_delete.c

void editor_scene_delete_history_clear(void);
GLTFInstance *find_gltf_instance_for_mesh(int mi);
void scene_tree_remove_node(int node_idx);
void scene_remove_mesh(int mi);
void delete_gltf_instance(GLTFInstance *inst);
void delete_selected_mesh(void);

/// object_duplicate.c

void editor_duplicate_snapshot_clear(EditorPendingDuplicate *snapshot);
bool editor_duplicate_complete_async(void);
void editor_duplicate_cancel_placement(void);
void editor_duplicate_finish_placement(void);
void editor_duplicate_selected(void);

/// transform_session.c

void apply_grab_update(void);
void grab_cancel(void);
void grab_confirm(void);
void editor_grab_cursor_without_selection(void);
void editor_grab_cursor_and_select(void);
void editor_grab_selected_mesh(void);
/* Every mesh that is selected, those inside selected groups too, each once.
 * Returns how many were written. */
int editor_selected_meshes(int *indices, int most);
int editor_selected_fields(int *indices, int most);
void cb_rotate_under_cursor(void);

/// texture_drop.c

bool editor_texture_extension_supported(const char *extension);
void editor_restore_file_texture_preview(void);
bool editor_update_file_texture_preview(double framebuffer_x, double framebuffer_y);
bool editor_file_drag_pixel(double window_x, double window_y, ObsViewportPixel *pixel);

/// asset_import.c

bool editor_async_gltf_request_for_scene(Scene *target, const char *path);
bool editor_async_obj_request_for_scene(Scene *target, const char *path);
void editor_async_gltf_poll(void);
void editor_async_obj_poll(void);

/// outliner.c

void scene_tree_expand_to_mesh(int mesh_index);
void toggle_selected_visibility(void);
void render_hierarchy(Panel *panel, float px, float py, float pw, float ph);

/// scene_select.c

bool hierarchy_camera_selected(void);
int32_t hierarchy_selection_node(const TreeViewItem *item);
bool hierarchy_apply_selection_effect(ObsMonadHierarchySelectionAction action, SceneNode *node);
void editor_screen_bounds_include(EditorScreenBounds *bounds, const vec3 local_min, const vec3 local_max, mat4 model);
bool editor_scene_node_visible(int32_t index);
EditorScreenBounds editor_scene_node_screen_bounds(const SceneNode *node);
bool hierarchy_modifier_down(int key_a, int key_b);
void hierarchy_sync_active_selection(int preferred);
bool world_to_screen(vec3 world, vec2 out_screen);

/// file_browser.c

FsCache *get_or_build_cache(const char *dir, bool force_refresh);
void render_emacs_input_box(float box_x, float box_y, float box_w, float box_h, const char *query, int cursor_pos, double last_key_time);
void render_filesystem_content(float cx, float cy, float cw, float ch);
const char *file_manager_default_root(void);

/// file_search.c

void search_next(void);
void search_prev(void);
void editor_search_backspace(void);
void editor_search_cursor_left(void);
void editor_search_cursor_right(void);
void editor_search_cursor_start(void);
void editor_search_cursor_end(void);
void editor_search_delete_char(void);
void editor_search_kill_line(void);
void search_start(void);
void search_cancel(void);
void search_commit(void);
void search_finish(void);

/// image_viewer.c

void image_viewer_init(ImageViewerState *iv);
void image_viewer_open(ImageViewerState *iv, const FileItem *item, float anchor_x, float anchor_y);
void image_viewer_update(ImageViewerState *iv, float dt, double mx, double my);
void image_viewer_render(ImageViewerState *iv, Font *font);

/// sdf_panel.c

void render_sdf_inspector(float cx, float cy, float cw, float ch);

/// fields.c

bool ui_hovered(float x, float y, float w, float h);
void field_toggle_locked(float cx, float row, float col2_x, float cw, const char *label, bool *val);
bool field_toggle(float cx, float row, float col2_x, float cw, const char *label, bool *val, int32_t icon_id);
bool field_vec3(float cx, float row, float col2_x, float cw, const char *label, float *v, const char *unit, float speed, int32_t icon_id);
bool field_vec4_color(float cx, float row, float col2_x, float cw, const char *label, float *c, int32_t icon_id);
bool field_float(float cx, float row, float col2_x, float cw, const char *label, float *val, float speed, bool clamp_val, float min_v, float max_v, int32_t icon_id);
bool field_int(float cx, float row, float col2_x, float cw, const char *label, int *val, int min_v, int max_v, int32_t icon_id);
bool field_dropdown(float cx, float row, float col2_x, float cw, const char *label, int *val, const char **options, const ObsIcon *icons, int count);
void field_text(float cx, float row, float col2_x, float cw, const char *label, const char *value, int32_t icon_id);
bool begin_section(const char *label, bool *is_open, float cx, float *row, float cw, float lh);
bool field_vec3_expanded(float cx, float *row, float col2_x, float cw, const char *label, float *v, float speed);

/// inspector.c

bool editor_set_inspector_mode(const char *subject);
bool inspector_draw_pbr_material(float cx, float *row, float col2_mat, float cw, float lh, vec4 color, vec3 emissive, float *em_str, float *metallic, float *roughness, float *transmission, float *ior, float *thickness, vec3 atten_color, float *atten_dist, float *dispersion);
void render_right_panel(Panel *panel, float px, float py, float pw, float ph);
void cb_open_color_picker(void);
void cb_close_color_picker(void);
void editor_adjust_panel_rect(float *x, float *y, float *w, float *h);
void render_adjust_panel(void);

/// minibuffer.c

void render_vertico_panel(Panel *panel, float px, float py, float pw, float ph);

/// panels.c

void editor_get_safe_area(float *out_min_x, float *out_min_y, float *out_max_x, float *out_max_y);
void panel_get_rect(Panel *p, float *out_x, float *out_y, float *out_w, float *out_h);
void panel_draw_bg(Panel *p, float x, float y, float w, float h);
void panel_draw_titlebar(Panel *p, float x, float y, float w, float h);
void content_area(Panel *p, float px, float py, float pw, float ph, float *cx, float *cy, float *cw, float *ch);

/// text_input.c

void set_active_text_input(void (*cb)(uint32_t));

/// editor.c

Color lerp_color(Color a, Color b, float t);
bool editor_wants_mouse_internal(bool include_message_hover, bool include_grab_guard);

/// guide.c

void editor_guide_toggle(void);
bool editor_guide_shown(void);
bool editor_guide_contains(double x, double y);
void editor_guide_render(void);

/// Monad panels

extern float ed_rows_end;
bool editor_mesh_transform(mat4 out);
bool editor_mesh_transform_set(mat4 local);
/* Rows still drawn by C: "skeleton", "blob", "image". Returns the next row. */
float editor_native_rows(const char *name, float x, float row, float w);
bool field_color_pending(const float *color); /* picked, not yet reported */
bool editor_figures_shown(void);
