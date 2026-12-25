#include "editor_frames.h"
#include "camera.h"
#include "easing.h"
#include "editor.h"
#include "font.h"
#include "font_utf8.h"
#include "frame_api.h"
#include "image_editor.h"
#include "keychords.h"
#include "live_editor.h"
#include "model_view_camera.h"
#include "modeline_format.h"
#include "theme.h"
#include "vertico.h"
#include "viewport_coordinates.h"
#include "window.h"
#include "window_api.h"
#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define OBS_EDITOR_FRAME_WIDTH 960
#define OBS_EDITOR_FRAME_HEIGHT 640
#define OBS_EDITOR_FRAME_ANIMATION_SECONDS 0.16
#define OBS_EDITOR_SCENE_TRANSITION_SECONDS 0.4f

typedef struct {
  Panel panels[PANEL_COUNT];
  InspectorState inspector;
  HierarchyState hierarchy;
  float inspector_fs_split;
  float fs_split_target;
  float fs_split_start;
  float fs_split_saved;
  float fs_anim_t;
  bool fs_collapsed;
  double last_tab_click_time;
  vec3 orbit_pivot;
  float orbit_distance;
  bool panel_recenter_active;
  vec3 panel_recenter_origin;
} ObsEditorWorkspace;

typedef struct {
  bool initialized;
  ObsEditorWindowManager manager;
  ObsEditorWindowManager monocle_manager;
  bool monocle_active;
  ObsEditorWorkspace workspace;
  Camera camera;
  ObsSceneBuffer *buffer;
} ObsEditorWorkspaceSnapshot;

struct ObsEditorFrame {
  uint64_t number;
  ObsWindow *window;
  ObsSceneBuffer *buffer;
  ObsEditorWindowManager window_manager;
  Camera camera;
  CameraFrameTransition camera_transition;
  float camera_transition_duration;
  float camera_transition_time;
  bool camera_transition_active;
  bool scene_camera_transition_active;
  vec3 scene_camera_start_pivot;
  vec3 scene_camera_target_pivot;
  float scene_camera_start_distance;
  float scene_camera_target_distance;
  vec3 zoom_start_position;
  vec3 zoom_target_position;
  float zoom_time;
  bool zoom_active;
  double modeline_last_tick;
  bool modeline_pointer_dragging;
  ObsEditorWorkspace workspace;
  ObsEditorWorkspaceSnapshot workspaces[9];
  ObsEditorWindowManager monocle_workspace;
  int current_workspace;
  int last_workspace;
  bool monocle_active;
  ObsImageEditor image_editor;
  KeyChordMap local_keymap;
  bool has_local_keymap;
  bool image_surface;
  bool monad_surface;
  bool model_surface;
  bool model_needs_frame;
  bool focus_pending;
  bool primary;
  bool closing;
  bool opening;
  int start_x;
  int start_y;
  int target_x;
  int target_y;
  double animation_started;
  struct ObsEditorFrame *next;
};

static ObsEditorFrame *s_frames;
static ObsEditorFrame *s_frames_tail;
static ObsEditorFrame *s_current;
static ObsEditorFrame *s_vertico_owner;
static bool s_initialized;
static bool s_iteration_active;
static uint64_t s_tick;
extern double ed_ui_mx, ed_ui_my;
/* Where the pointer was when a key last chose the window. */
static float s_pointer_kept[2] = {-INFINITY, -INFINITY};
static uint64_t s_next_frame_number = 1;
extern int g_selected_sdf_index;
extern vec3 orbitPivot;
extern float orbitDistance;

static void frame_pane_store(ObsEditorFrame *frame) {
  if (!frame)
    return;
  (void)obs_scene_buffer_capture_camera(frame->buffer);
  (void)obs_editor_window_manager_set_selected_view(
      &frame->window_manager, &camera, orbitPivot, orbitDistance,
      editor.inspector.selected_mesh_index, editor.hierarchy.selected_index,
      g_selected_sdf_index);
}

static void frame_pane_restore(ObsEditorFrame *frame) {
  if (!frame)
    return;
  int selected_mesh = -1;
  int selected_hierarchy = -1;
  int selected_sdf = -1;
  float pane_width = 0.0f;
  float pane_height = 0.0f;
  if (!obs_editor_window_manager_selected_view(
          &frame->window_manager, &camera, orbitPivot, &orbitDistance,
          &selected_mesh, &selected_hierarchy, &selected_sdf))
    return;
  if (obs_editor_window_manager_selected_size(&frame->window_manager,
                                              &pane_width, &pane_height) &&
      pane_width > 0.0f && pane_height > 0.0f) {
    ObsMonadModelineSettings settings;
    obs_monad_live_editor_modeline_settings(&settings);
    ObsEditorWindowRect selected_rect;
    const bool reserve_modeline = obs_editor_window_manager_selected_rect(
                                      &frame->window_manager, &selected_rect) &&
                                  selected_rect.modeline_reserved;
    if (reserve_modeline && pane_height >= (float)settings.height + 24.0f)
      pane_height -= (float)settings.height;
    camera.aspect_ratio = pane_width / pane_height;
  }
  camera_update(&camera);
  editor.inspector.selected_mesh_index = selected_mesh;
  editor.hierarchy.selected_index = selected_hierarchy;
  g_selected_sdf_index = selected_sdf;
}

static void frame_workspace_store(ObsEditorFrame *frame) {
  if (!frame)
    return;
  memcpy(frame->workspace.panels, editor.panels,
         sizeof(frame->workspace.panels));
  frame->workspace.inspector = editor.inspector;
  frame->workspace.inspector.selected_mesh_index = -1;
  frame->workspace.hierarchy = editor.hierarchy;
  frame->workspace.hierarchy.selected_index = -1;
  frame->workspace.inspector_fs_split = editor.inspector_fs_split;
  frame->workspace.fs_split_target = editor.fs_split_target;
  frame->workspace.fs_split_start = editor.fs_split_start;
  frame->workspace.fs_split_saved = editor.fs_split_saved;
  frame->workspace.fs_anim_t = editor.fs_anim_t;
  frame->workspace.fs_collapsed = editor.fs_collapsed;
  frame->workspace.last_tab_click_time = editor.last_tab_click_time;
  glm_vec3_copy(orbitPivot, frame->workspace.orbit_pivot);
  frame->workspace.orbit_distance = orbitDistance;
  frame->camera = camera;
  frame_pane_store(frame);
  if (frame->buffer)
    obs_scene_buffer_store_selection(
        frame->buffer, editor.inspector.selected_mesh_index,
        editor.hierarchy.selected_index, g_selected_sdf_index);
}

static void frame_workspace_restore(ObsEditorFrame *frame) {
  if (!frame)
    return;
  memcpy(editor.panels, frame->workspace.panels,
         sizeof(frame->workspace.panels));
  editor.inspector = frame->workspace.inspector;
  editor.hierarchy = frame->workspace.hierarchy;
  editor.inspector_fs_split = frame->workspace.inspector_fs_split;
  editor.fs_split_target = frame->workspace.fs_split_target;
  editor.fs_split_start = frame->workspace.fs_split_start;
  editor.fs_split_saved = frame->workspace.fs_split_saved;
  editor.fs_anim_t = frame->workspace.fs_anim_t;
  editor.fs_collapsed = frame->workspace.fs_collapsed;
  editor.last_tab_click_time = frame->workspace.last_tab_click_time;
  glm_vec3_copy(frame->workspace.orbit_pivot, orbitPivot);
  orbitDistance = frame->workspace.orbit_distance;
  camera = frame->camera;
  obs_scene_buffer_load_selection(
      frame->buffer, &editor.inspector.selected_mesh_index,
      &editor.hierarchy.selected_index, &g_selected_sdf_index);
  frame_pane_restore(frame);
}

static void frame_append(ObsEditorFrame *frame) {
  if (!s_frames)
    s_frames = frame;
  else
    s_frames_tail->next = frame;
  s_frames_tail = frame;
}

static ObsEditorFrame *frame_find_window(ObsWindow *window) {
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next)
    if (frame->window == window)
      return frame;
  return NULL;
}

static ObsEditorFrame *frame_first_live(void) {
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next)
    if (!frame->closing)
      return frame;
  return NULL;
}

static bool frame_fit_model(ObsEditorFrame *frame) {
  if (!frame || !frame->model_surface)
    return false;
  Scene *model_scene =
      frame->buffer ? obs_scene_buffer_scene(frame->buffer) : NULL;
  const Camera *view = frame == s_current ? &camera : &frame->camera;
  ObsModelViewCameraFrame model_frame;
  if (!model_scene ||
      !obs_model_view_camera_frame(&model_scene->meshes, view->fov,
                                   view->aspect_ratio, &model_frame))
    return false;
  Camera *active_camera = frame == s_current ? &camera : &frame->camera;
  active_camera->far_plane = model_frame.far_plane;
  camera_frame_transition_begin(active_camera, model_frame.center,
                                model_frame.distance,
                                &frame->camera_transition);
  frame->zoom_active = false;
  frame->scene_camera_transition_active = false;
  frame->camera_transition_duration = OBS_EDITOR_FRAME_ANIMATION_SECONDS;
  frame->camera_transition_time = 0.0f;
  frame->camera_transition_active = true;
  glm_vec3_copy(model_frame.center, frame->workspace.orbit_pivot);
  frame->workspace.orbit_distance = model_frame.distance;
  if (frame == s_current) {
    glm_vec3_copy(model_frame.center, orbitPivot);
    orbitDistance = model_frame.distance;
  }
  frame->model_needs_frame = false;
  return true;
}

static void frame_position_near_pointer(ObsWindow *parent, int *x, int *y) {
  int px = 0, py = 0;
  double cx = OBS_EDITOR_FRAME_WIDTH * 0.5;
  double cy = OBS_EDITOR_FRAME_HEIGHT * 0.5;
  GLFWwindow *parent_window = obs_window_glfw(parent);
  if (parent_window) {
    glfwGetWindowPos(parent_window, &px, &py);
    glfwGetCursorPos(parent_window, &cx, &cy);
  }

  int width = OBS_EDITOR_FRAME_WIDTH;
  int height = OBS_EDITOR_FRAME_HEIGHT;
  *x = px + (int)cx - width / 2;
  *y = py + (int)cy - height / 2;

  GLFWmonitor *monitor =
      parent_window ? glfwGetWindowMonitor(parent_window) : NULL;
  if (!monitor)
    monitor = glfwGetPrimaryMonitor();
  if (!monitor)
    return;
  int mx = 0, my = 0, mw = 0, mh = 0;
  glfwGetMonitorWorkarea(monitor, &mx, &my, &mw, &mh);
  if (mw > width) {
    if (*x < mx)
      *x = mx;
    if (*x + width > mx + mw)
      *x = mx + mw - width;
  }
  if (mh > height) {
    if (*y < my)
      *y = my;
    if (*y + height > my + mh)
      *y = my + mh - height;
  }
}

static void frame_set_opacity_position(ObsEditorFrame *frame, double now) {
  if (!frame || frame->primary || !frame->window || !frame->window->window)
    return;
  double amount =
      (now - frame->animation_started) / OBS_EDITOR_FRAME_ANIMATION_SECONDS;
  if (amount < 0.0)
    amount = 0.0;
  if (amount > 1.0)
    amount = 1.0;
  float eased = (float)(amount * amount * (3.0 - 2.0 * amount));
  if (frame->closing)
    eased = 1.0f - eased;
  glfwSetWindowOpacity(frame->window->window, eased);
  int y = frame->target_y +
          (int)lrint((frame->closing ? -18.0 : 18.0) * (1.0f - eased));
  glfwSetWindowPos(frame->window->window, frame->target_x, y);
  if (amount >= 1.0) {
    frame->opening = false;
    if (frame->closing)
      frame->closing = true;
  }
}

static void frame_destroy(ObsEditorFrame *frame) {
  if (!frame || frame->primary)
    return;
  obs_monad_frame_close_hook_run(frame->number);
  if (frame == s_current) {
    frame_workspace_store(frame);
    ObsEditorFrame *replacement = frame_first_live();
    if (replacement == frame)
      replacement = NULL;
    s_current = NULL;
    if (replacement && replacement != frame)
      obs_editor_frame_activate(replacement);
  }
  if (s_vertico_owner == frame) {
    if (vertico.is_active)
      vertico_quit();
    s_vertico_owner = NULL;
  }
  ObsEditorFrame **link = &s_frames;
  while (*link && *link != frame)
    link = &(*link)->next;
  if (*link)
    *link = frame->next;
  if (s_frames_tail == frame) {
    s_frames_tail = NULL;
    for (ObsEditorFrame *it = s_frames; it; it = it->next)
      s_frames_tail = it;
  }
  if (keychord_get_frame_local_map() == &frame->local_keymap)
    keychord_set_frame_local_map(NULL);
  if (frame->has_local_keymap)
    keymap_free(&frame->local_keymap);
  obs_monad_window_frame_destroyed(frame);
  if (frame->image_surface)
    obs_image_editor_close(&frame->image_editor);
  obs_editor_window_manager_cleanup(&frame->window_manager);
  obs_editor_window_manager_cleanup(&frame->monocle_workspace);
  for (size_t i = 0;
       i < sizeof(frame->workspaces) / sizeof(frame->workspaces[0]); ++i) {
    obs_editor_window_manager_cleanup(&frame->workspaces[i].manager);
    obs_editor_window_manager_cleanup(&frame->workspaces[i].monocle_manager);
  }
  if (frame->window)
    obs_window_destroy(frame->window);
  free(frame);
}

bool obs_editor_frames_init(ObsWindow *primary) {
  if (!primary || !obs_scene_buffer_current() || s_initialized)
    return false;
  ObsEditorFrame *frame = calloc(1, sizeof(*frame));
  if (!frame)
    return false;
  frame->window = primary;
  frame->number = s_next_frame_number++;
  if (s_next_frame_number == 0)
    s_next_frame_number = 1;
  frame->buffer = obs_scene_buffer_current();
  obs_editor_window_manager_init(&frame->window_manager);
  if (!frame->window_manager.root) {
    free(frame);
    return false;
  }
  obs_editor_window_manager_set_buffers(&frame->window_manager, frame->buffer);
  frame->camera = camera;
  frame->primary = true;
  frame_workspace_store(frame);
  frame_append(frame);
  s_current = frame;
  s_initialized = true;
  obs_editor_frame_activate(frame);
  return true;
}

static bool editor_frame_create(ObsSceneBuffer *buffer, bool focus,
                                const char *image_path, const char *monad_title,
                                bool model_surface, int requested_width,
                                int requested_height) {
  if (!s_initialized)
    return false;
  if (!buffer)
    buffer = obs_scene_buffer_current();
  if (!buffer)
    return false;
  if (s_current)
    frame_workspace_store(s_current);

  ObsEditorFrame *frame = calloc(1, sizeof(*frame));
  if (!frame)
    return false;
  frame->number = s_next_frame_number++;
  if (s_next_frame_number == 0)
    s_next_frame_number = 1;
  obs_editor_window_manager_init(&frame->window_manager);
  if (!frame->window_manager.root) {
    free(frame);
    return false;
  }
  frame->buffer = obs_scene_buffer_current();
  frame->camera = camera;
  frame_workspace_store(frame);
  frame->buffer = buffer;
  obs_editor_window_manager_set_buffers(&frame->window_manager, buffer);
  frame->has_local_keymap = monad_title == NULL;
  if (frame->has_local_keymap) {
    keymap_init(&frame->local_keymap);
    const char *keymap_name = image_path ? "image-editor" : "frame-local";
    if (!frame->local_keymap.bindings ||
        !obs_monad_live_editor_copy_map(keymap_name, &frame->local_keymap)) {
      keymap_free(&frame->local_keymap);
      obs_editor_window_manager_cleanup(&frame->window_manager);
      free(frame);
      return false;
    }
  }
  if (image_path) {
    if (!obs_image_editor_open(&frame->image_editor, image_path)) {
      keymap_free(&frame->local_keymap);
      obs_editor_window_manager_cleanup(&frame->window_manager);
      free(frame);
      return false;
    }
    frame->image_surface = true;
  } else {
    frame->image_editor.texture_index = -1;
    frame->monad_surface = monad_title != NULL;
    frame->model_surface = model_surface;
    frame->model_needs_frame = model_surface;
  }

  char title[192];
  if (monad_title) {
    snprintf(title, sizeof(title), "%.191s", monad_title);
  } else if (image_path) {
    const char *base = strrchr(image_path, '/');
    snprintf(title, sizeof(title), "Obsidian — Image — %.120s",
             base ? base + 1 : image_path);
  } else {
    const char *path = obs_scene_buffer_path(buffer);
    const char *extension = path ? strrchr(path, '.') : NULL;
    const char *kind = extension && strcasecmp(extension, ".obj") == 0
                           ? "OBJ Preview"
                       : extension && (strcasecmp(extension, ".gltf") == 0 ||
                                       strcasecmp(extension, ".glb") == 0)
                           ? "glTF Viewer"
                           : NULL;
    if (kind)
      snprintf(title, sizeof(title), "Obsidian — %s — %.120s", kind,
               obs_scene_buffer_name(buffer));
    else
      snprintf(title, sizeof(title), "Obsidian — %.150s",
               obs_scene_buffer_name(buffer));
  }
  const int width = monad_title ? (requested_width < 64     ? 64
                                   : requested_width > 4096 ? 4096
                                                            : requested_width)
                                : OBS_EDITOR_FRAME_WIDTH;
  const int height = monad_title
                         ? (requested_height < 64     ? 64
                            : requested_height > 4096 ? 4096
                                                      : requested_height)
                         : OBS_EDITOR_FRAME_HEIGHT;
  ObsWindow *window = obs_window_create_hidden(width, height, title);
  if (!window) {
    keymap_free(&frame->local_keymap);
    if (frame->image_surface)
      obs_image_editor_close(&frame->image_editor);
    obs_editor_window_manager_cleanup(&frame->window_manager);
    free(frame);
    return false;
  }
  frame->window = window;
  window->render2DOnly = frame->image_surface || frame->monad_surface;
  ObsWindow *parent = s_current ? s_current->window : context.primary;
  frame_position_near_pointer(parent, &frame->target_x, &frame->target_y);
  frame->start_x = frame->target_x;
  frame->start_y = frame->target_y + 18;
  frame->opening = true;
  frame->animation_started = glfwGetTime();
  glfwSetWindowPos(window->window, frame->start_x, frame->start_y);
  glfwSetWindowOpacity(window->window, 0.0f);
  glfwShowWindow(window->window);
  frame_append(frame);
  if (focus) {
    if (s_iteration_active) {
      frame->focus_pending = true;
    } else {
      obs_window_focus(window);
      obs_editor_frame_activate(frame);
    }
  }
  return true;
}

bool obs_editor_frame_create(ObsSceneBuffer *buffer, bool focus) {
  return editor_frame_create(buffer, focus, NULL, NULL, false, 0, 0);
}

bool obs_editor_frame_create_model(ObsSceneBuffer *buffer, bool focus) {
  return editor_frame_create(buffer, focus, NULL, NULL, true, 0, 0);
}

bool obs_editor_frame_create_image(const char *path, bool focus) {
  return path && *path &&
         editor_frame_create(obs_scene_buffer_current(), focus, path, NULL,
                             false, 0, 0);
}

ObsEditorFrame *obs_editor_frame_create_monad_window(const char *title,
                                                     int width, int height,
                                                     bool focus) {
  if (!title || !*title ||
      !editor_frame_create(obs_scene_buffer_current(), focus, NULL, title,
                           false, width, height))
    return NULL;
  return s_frames_tail;
}

bool obs_editor_frame_set_buffer(ObsEditorFrame *frame,
                                 ObsSceneBuffer *buffer) {
  if (!frame || !buffer)
    return false;
  void *selected_window =
      obs_editor_window_manager_selected_token(&frame->window_manager);
  void *previous_window_buffer = NULL;
  const bool has_selected_window = obs_editor_window_manager_token_buffer(
      &frame->window_manager, selected_window, &previous_window_buffer);
  if (!has_selected_window ||
      !obs_editor_window_manager_set_token_buffer(&frame->window_manager,
                                                  selected_window, buffer))
    return false;
  if (s_current != frame) {
    frame->buffer = buffer;
    return true;
  }
  if (s_current == frame)
    frame_workspace_store(frame);
  ObsSceneBuffer *previous = frame->buffer;
  frame->buffer = buffer;
  if (!obs_scene_buffer_activate(buffer)) {
    frame->buffer = previous;
    (void)obs_editor_window_manager_set_token_buffer(
        &frame->window_manager, selected_window, previous_window_buffer);
    return false;
  }
  obs_scene_buffer_load_selection(buffer, &editor.inspector.selected_mesh_index,
                                  &editor.hierarchy.selected_index,
                                  &g_selected_sdf_index);
  frame_workspace_store(frame);
  return true;
}

bool obs_editor_frame_set_buffer_animated(ObsEditorFrame *frame,
                                          ObsSceneBuffer *buffer) {
  if (!frame || !buffer)
    return false;
  if (frame != s_current)
    return obs_editor_frame_set_buffer(frame, buffer);

  CameraFrameTransition transition = {0};
  Camera previous_camera = camera;
  vec3 previous_pivot;
  glm_vec3_copy(orbitPivot, previous_pivot);
  const float previous_distance = orbitDistance;
  const Scene *target_scene = obs_scene_buffer_scene(buffer);
  if (!target_scene || !target_scene->editor_camera.valid)
    return obs_editor_frame_set_buffer(frame, buffer);
  const ObsSceneCameraState *target = &target_scene->editor_camera;
  glm_vec3_copy(previous_camera.position, transition.start_position);
  if (previous_camera.use_look_at) {
    glm_vec3_copy(previous_camera.look_at, transition.start_look_at);
  } else {
    glm_vec3_scale(previous_camera.front, previous_distance,
                   transition.start_look_at);
    glm_vec3_add(transition.start_look_at, previous_camera.position,
                 transition.start_look_at);
  }
  glm_vec3_copy((float *)target->position, transition.target_position);
  glm_vec3_copy((float *)target->look_at, transition.target_look_at);
  transition.start_yaw = previous_camera.yaw;
  transition.target_yaw = target->yaw;
  transition.start_pitch = previous_camera.pitch;
  transition.target_pitch = target->pitch;

  if (!obs_editor_frame_set_buffer(frame, buffer))
    return false;
  obs_editor_frame_start_camera_transition(&transition,
                                           OBS_EDITOR_SCENE_TRANSITION_SECONDS);
  frame->scene_camera_transition_active = true;
  glm_vec3_copy(previous_pivot, frame->scene_camera_start_pivot);
  glm_vec3_copy((float *)target->orbit_pivot, frame->scene_camera_target_pivot);
  frame->scene_camera_start_distance = previous_distance;
  frame->scene_camera_target_distance =
      target->orbit_distance > 0.001f
          ? target->orbit_distance
          : glm_vec3_distance((float *)target->position,
                              (float *)target->orbit_pivot);
  return true;
}

bool obs_editor_frame_open_scene(const char *path, bool new_frame) {
  if (!path || !*path || !s_current)
    return false;
  const char *extension = strrchr(path, '.');
  if (!extension || strcasecmp(extension, ".scn") != 0)
    return false;
  ObsSceneBuffer *buffer = obs_scene_buffer_open(path);
  if (!buffer)
    return false;
  return new_frame ? obs_editor_frame_create(buffer, true)
                   : obs_editor_frame_set_buffer(s_current, buffer);
}

void obs_editor_frame_activate(ObsEditorFrame *frame) {
  if (!frame || frame == s_current)
    return;
  frame_workspace_store(s_current);
  ObsSceneBuffer *selected_buffer =
      obs_editor_window_manager_selected_buffer(&frame->window_manager);
  if (selected_buffer)
    frame->buffer = selected_buffer;
  s_current = frame;
  obs_scene_buffer_activate(frame->buffer);
  Camera pane_camera;
  vec3 pane_pivot;
  float pane_distance = 0.0f;
  if (!obs_editor_window_manager_selected_view(
          &frame->window_manager, &pane_camera, pane_pivot, &pane_distance,
          NULL, NULL, NULL))
    frame->camera = camera;
  frame_workspace_restore(frame);
  if (frame->model_needs_frame)
    (void)frame_fit_model(frame);
  obs_window_set_current(frame->window);
  keychord_set_frame_local_map(frame->has_local_keymap ? &frame->local_keymap
                                                       : NULL);
}

bool obs_editor_frames_activate_window(ObsWindow *window) {
  if (!s_initialized || !window)
    return true;
  ObsEditorFrame *frame = frame_find_window(window);
  if (!frame || frame->closing)
    return false;
  if (vertico.is_active && s_vertico_owner && s_vertico_owner != frame)
    vertico_quit();
  obs_editor_frame_activate(frame);
  return true;
}

bool obs_editor_frame_is_2d_only(ObsEditorFrame *frame) {
  return frame && (frame->image_surface || frame->monad_surface);
}

void obs_editor_frame_render_surface(ObsEditorFrame *frame) {
  if (frame && frame->image_surface)
    obs_image_editor_render(&frame->image_editor);
  else if (frame && frame->monad_surface)
    obs_monad_window_render(frame);
}

static bool frame_can_split(const ObsEditorFrame *frame) {
  return frame && !frame->image_surface && !frame->monad_surface;
}

void obs_editor_frame_panel_recenter_set(bool active, vec3 origin) {
  if (!s_current)
    return;
  s_current->workspace.panel_recenter_active = active;
  if (active && origin)
    glm_vec3_copy(origin, s_current->workspace.panel_recenter_origin);
}

bool obs_editor_frame_panel_recenter_get(vec3 origin) {
  if (!s_current || !s_current->workspace.panel_recenter_active)
    return false;
  if (origin)
    glm_vec3_copy(s_current->workspace.panel_recenter_origin, origin);
  return true;
}

void obs_editor_frame_panel_recenter_clear(void) {
  if (s_current)
    s_current->workspace.panel_recenter_active = false;
}

static void frame_window_manager_layout(ObsEditorFrame *frame) {
  if (!frame)
    return;
  const bool split =
      obs_editor_window_manager_count(&frame->window_manager) > 1;
  if (frame == s_current)
    frame_pane_store(frame);
  obs_editor_window_manager_layout(&frame->window_manager,
                                   (float)context.drawExtent.width,
                                   (float)context.drawExtent.height);
  if (frame == s_current) {
    float width = 0.0f;
    float height = 0.0f;
    if (obs_editor_window_manager_selected_size(&frame->window_manager, &width,
                                                &height) &&
        width > 0.0f && height > 0.0f) {
      ObsMonadModelineSettings settings;
      obs_monad_live_editor_modeline_settings(&settings);
      ObsEditorWindowRect selected_rect;
      const bool reserve_modeline =
          obs_editor_window_manager_selected_rect(&frame->window_manager,
                                                  &selected_rect) &&
          selected_rect.modeline_reserved;
      if (reserve_modeline && height >= (float)settings.height + 24.0f)
        height -= (float)settings.height;
      camera.aspect_ratio = width / height;
      camera_update(&camera);
      if (split)
        frame_pane_store(frame);
    }
  }
}

bool obs_editor_frame_split_window_below(void) {
  if (!frame_can_split(s_current))
    return false;
  frame_pane_store(s_current);
  frame_window_manager_layout(s_current);
  return obs_editor_window_manager_split_below(&s_current->window_manager);
}

bool obs_editor_frame_split_window_right(void) {
  if (!frame_can_split(s_current))
    return false;
  frame_pane_store(s_current);
  frame_window_manager_layout(s_current);
  return obs_editor_window_manager_split_right(&s_current->window_manager);
}

/* One camera moves at a time, and it is the selected pane's. */
static void frame_camera_arrive(void) {
  if (s_current && s_current->camera_transition_active)
    (void)obs_editor_frame_update_camera_transition(
        &camera, s_current->camera_transition_duration);
}

bool obs_editor_frame_other_window(int64_t count) {
  if (!frame_can_split(s_current))
    return false;
  frame_camera_arrive();
  s_pointer_kept[0] = (float)ed_ui_mx;
  s_pointer_kept[1] = (float)ed_ui_my;
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_other(&s_current->window_manager, count))
    return false;
  frame_pane_restore(s_current);
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  return !buffer || buffer == s_current->buffer ||
         obs_editor_frame_set_buffer(s_current, buffer);
}

bool obs_editor_frame_delete_window(void) {
  if (!frame_can_split(s_current))
    return false;
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_delete(&s_current->window_manager))
    return false;
  frame_pane_restore(s_current);
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  return !buffer || buffer == s_current->buffer ||
         obs_editor_frame_set_buffer(s_current, buffer);
}

bool obs_editor_frame_delete_other_windows(void) {
  if (!frame_can_split(s_current))
    return false;
  frame_pane_store(s_current);
  return obs_editor_window_manager_delete_others(&s_current->window_manager);
}

static bool frame_workspace_snapshot_save(ObsEditorFrame *frame, int index) {
  if (!frame || index < 0 || index >= 9)
    return false;
  ObsEditorWorkspaceSnapshot *snapshot = &frame->workspaces[index];
  ObsEditorWorkspaceSnapshot copy = {0};
  if (!obs_editor_window_manager_clone(&copy.manager, &frame->window_manager))
    return false;
  if (frame->monocle_active &&
      !obs_editor_window_manager_clone(&copy.monocle_manager,
                                       &frame->monocle_workspace)) {
    obs_editor_window_manager_cleanup(&copy.manager);
    return false;
  }
  copy.monocle_active = frame->monocle_active;
  copy.workspace = frame->workspace;
  copy.camera = frame->camera;
  copy.buffer = frame->buffer;
  copy.initialized = true;
  obs_editor_window_manager_cleanup(&snapshot->manager);
  obs_editor_window_manager_cleanup(&snapshot->monocle_manager);
  *snapshot = copy;
  return true;
}

bool obs_editor_frame_workspace_switch(int slot) {
  if (!frame_can_split(s_current) || slot < 1 || slot > 9)
    return false;
  const int target = slot - 1;
  if (target == s_current->current_workspace)
    return true;
  frame_workspace_store(s_current);
  if (!frame_workspace_snapshot_save(s_current, s_current->current_workspace))
    return false;
  ObsEditorWorkspaceSnapshot *snapshot = &s_current->workspaces[target];
  if (snapshot->initialized) {
    ObsEditorWindowManager manager = {0};
    ObsEditorWindowManager monocle_manager = {0};
    if (!obs_editor_window_manager_clone(&manager, &snapshot->manager))
      return false;
    if (snapshot->monocle_active &&
        !obs_editor_window_manager_clone(&monocle_manager,
                                         &snapshot->monocle_manager)) {
      obs_editor_window_manager_cleanup(&manager);
      return false;
    }
    obs_editor_window_manager_cleanup(&s_current->window_manager);
    obs_editor_window_manager_cleanup(&s_current->monocle_workspace);
    s_current->window_manager = manager;
    s_current->monocle_workspace = monocle_manager;
    s_current->monocle_active = snapshot->monocle_active;
    s_current->workspace = snapshot->workspace;
    s_current->camera = snapshot->camera;
    s_current->buffer = snapshot->buffer;
  } else if (!frame_workspace_snapshot_save(s_current, target)) {
    return false;
  }
  s_current->last_workspace = s_current->current_workspace;
  s_current->current_workspace = target;
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  if (buffer)
    s_current->buffer = buffer;
  if (s_current->buffer)
    (void)obs_scene_buffer_activate(s_current->buffer);
  frame_workspace_restore(s_current);
  return true;
}

bool obs_editor_frame_workspace_last(void) {
  return s_current &&
         obs_editor_frame_workspace_switch(s_current->last_workspace + 1);
}

int obs_editor_frame_workspace_current(void) {
  return s_current ? s_current->current_workspace + 1 : 0;
}

bool obs_editor_frame_monocle_toggle(void) {
  if (!frame_can_split(s_current))
    return false;
  if (!s_current->monocle_active) {
    if (obs_editor_window_manager_count(&s_current->window_manager) < 2)
      return false;
    frame_pane_store(s_current);
    if (!obs_editor_window_manager_clone(&s_current->monocle_workspace,
                                         &s_current->window_manager))
      return false;
    if (!obs_editor_window_manager_delete_others(&s_current->window_manager)) {
      obs_editor_window_manager_cleanup(&s_current->monocle_workspace);
      return false;
    }
    s_current->monocle_active = true;
    frame_pane_restore(s_current);
    return true;
  }
  if (!obs_editor_window_manager_clone(&s_current->window_manager,
                                       &s_current->monocle_workspace))
    return false;
  obs_editor_window_manager_cleanup(&s_current->monocle_workspace);
  s_current->monocle_active = false;
  frame_pane_restore(s_current);
  return true;
}

bool obs_editor_frame_monocle_cycle(int64_t count) {
  if (!frame_can_split(s_current) || !s_current->monocle_active ||
      obs_editor_window_manager_count(&s_current->monocle_workspace) < 2)
    return false;
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_other(&s_current->monocle_workspace, count) ||
      !obs_editor_window_manager_copy_selected_content(
          &s_current->window_manager, &s_current->monocle_workspace))
    return false;
  frame_pane_restore(s_current);
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  return !buffer || buffer == s_current->buffer ||
         obs_editor_frame_set_buffer(s_current, buffer);
}

bool obs_editor_frame_swap_window(int64_t count) {
  if (!frame_can_split(s_current))
    return false;
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_swap(&s_current->window_manager, count))
    return false;
  frame_pane_restore(s_current);
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  return !buffer || buffer == s_current->buffer ||
         obs_editor_frame_set_buffer(s_current, buffer);
}

bool obs_editor_frame_resize_window(float delta) {
  if (!frame_can_split(s_current) || !isfinite(delta))
    return false;
  frame_window_manager_layout(s_current);
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_resize_selected(&s_current->window_manager,
                                                 delta))
    return false;
  frame_pane_restore(s_current);
  return true;
}

bool obs_editor_frame_resize_window_toward(int direction, float pixels) {
  if (!frame_can_split(s_current) || (direction != -1 && direction != 1) ||
      !isfinite(pixels) || pixels <= 0.0f)
    return false;
  frame_window_manager_layout(s_current);
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_resize_selected_toward(
          &s_current->window_manager, direction, pixels))
    return false;
  frame_pane_restore(s_current);
  return true;
}

bool obs_editor_frame_balance_windows(void) {
  if (!frame_can_split(s_current))
    return false;
  frame_window_manager_layout(s_current);
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_balance(&s_current->window_manager))
    return false;
  frame_pane_restore(s_current);
  return true;
}

size_t obs_editor_frame_window_count(ObsEditorFrame *frame) {
  return frame ? obs_editor_window_manager_count(&frame->window_manager) : 0;
}

void *obs_editor_frames_selected_window_token(uint64_t *generation) {
  if (!s_current || !generation)
    return NULL;
  void *token =
      obs_editor_window_manager_selected_token(&s_current->window_manager);
  if (!token || !obs_editor_window_manager_token_generation(
                    &s_current->window_manager, token, generation))
    return NULL;
  return token;
}

bool obs_editor_frames_window_token_generation(const void *token,
                                               uint64_t *generation) {
  if (!token || !generation)
    return false;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next)
    if (obs_editor_window_manager_token_generation(&frame->window_manager,
                                                   token, generation))
      return true;
  return false;
}

bool obs_editor_frames_window_token_buffer(const void *token,
                                           ObsSceneBuffer **buffer) {
  if (!token || !buffer)
    return false;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next) {
    void *raw_buffer = NULL;
    if (!obs_editor_window_manager_token_buffer(&frame->window_manager, token,
                                                &raw_buffer))
      continue;
    *buffer = raw_buffer;
    return *buffer != NULL;
  }
  return false;
}

bool obs_editor_frames_set_window_token_buffer(const void *token,
                                               ObsSceneBuffer *buffer) {
  if (!token || !buffer)
    return false;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next) {
    uint64_t generation = 0;
    if (!obs_editor_window_manager_token_generation(&frame->window_manager,
                                                    token, &generation))
      continue;
    if (frame == s_current && obs_editor_window_manager_selected_token(
                                  &frame->window_manager) == token)
      return obs_editor_frame_set_buffer(frame, buffer);
    return obs_editor_window_manager_set_token_buffer(&frame->window_manager,
                                                      token, buffer);
  }
  return false;
}

bool obs_editor_frame_select_window_at(float x, float y) {
  if (!frame_can_split(s_current) ||
      obs_editor_window_manager_count(&s_current->window_manager) < 2)
    return false;
  frame_window_manager_layout(s_current);
  frame_camera_arrive();
  frame_pane_store(s_current);
  if (!obs_editor_window_manager_select_at(&s_current->window_manager, x, y))
    return false;
  frame_pane_restore(s_current);
  ObsSceneBuffer *buffer =
      obs_editor_window_manager_selected_buffer(&s_current->window_manager);
  return !buffer || buffer == s_current->buffer ||
         obs_editor_frame_set_buffer(s_current, buffer);
}

bool obs_editor_frame_follow_pointer(float x, float y) {
  if (hypotf(x - s_pointer_kept[0], y - s_pointer_kept[1]) < 3.0f)
    return false;
  s_pointer_kept[0] = s_pointer_kept[1] = -INFINITY;
  return obs_editor_frame_select_window_at(x, y);
}

bool obs_editor_frame_selected_viewport(float *x, float *y, float *width,
                                        float *height) {
  if (!s_current || !frame_can_split(s_current))
    return false;
  frame_window_manager_layout(s_current);
  ObsEditorWindowRect rect;
  if (!obs_editor_window_manager_selected_rect(&s_current->window_manager,
                                               &rect))
    return false;
  ObsMonadModelineSettings settings;
  obs_monad_live_editor_modeline_settings(&settings);
  if (rect.modeline_reserved && rect.height >= (float)settings.height + 24.0f) {
    rect.y += (float)settings.height;
    rect.height -= (float)settings.height;
  }
  if (x)
    *x = rect.x;
  if (y)
    *y = rect.y;
  if (width)
    *width = rect.width;
  if (height)
    *height = rect.height;
  return true;
}

typedef struct {
  ObsMonadModelineSettings settings;
} ObsModelineDrawContext;

static double s_modeline_fps_last_time;
static uint32_t s_modeline_fps_frames;
static float s_modeline_fps;

static void modeline_frame_tick(void) {
  const double now = glfwGetTime();
  if (s_modeline_fps_last_time == 0.0) {
    s_modeline_fps_last_time = now;
    return;
  }
  ++s_modeline_fps_frames;
  const double elapsed = now - s_modeline_fps_last_time;
  if (elapsed < 0.25)
    return;
  const float sample = (float)((double)s_modeline_fps_frames / elapsed);
  s_modeline_fps = s_modeline_fps == 0.0f
                       ? sample
                       : s_modeline_fps + (sample - s_modeline_fps) * 0.35f;
  s_modeline_fps_frames = 0;
  s_modeline_fps_last_time = now;
}

static Color modeline_lerp(Color from, Color to, float amount) {
  amount = fminf(1.0f, fmaxf(0.0f, amount));
  return (Color){
      from.r + (to.r - from.r) * amount, from.g + (to.g - from.g) * amount,
      from.b + (to.b - from.b) * amount, from.a + (to.a - from.a) * amount};
}

static float modeline_draw_segment(const char *source, size_t start, size_t end,
                                   float x, float max_x, float y, Color color) {
  if (!source || start >= end || !editor.font || x >= max_x)
    return x;
  char visible[512];
  size_t bytes = 0;
  float width = 0.0f;
  const unsigned char *cursor = (const unsigned char *)source + start;
  const unsigned char *limit = (const unsigned char *)source + end;
  while (cursor < limit) {
    const unsigned char *previous = cursor;
    const uint32_t codepoint = obs_font_utf8_next(&cursor);
    const size_t encoded_length = (size_t)(cursor - previous);
    const float advance = character_width(editor.font, codepoint);
    if (x + width + advance > max_x ||
        bytes + encoded_length >= sizeof(visible))
      break;
    memcpy(visible + bytes, previous, encoded_length);
    bytes += encoded_length;
    width += advance;
  }
  if (bytes) {
    visible[bytes] = '\0';
    text(editor.font, visible, x, y, color);
  }
  return x + width;
}

static Color modeline_span_color(ObsModelineSpanStyle style) {
  switch (style) {
  case OBS_MODELINE_SPAN_ERROR:
    return CT.error;
  case OBS_MODELINE_SPAN_SUCCESS:
    return CT.success;
  case OBS_MODELINE_SPAN_WARNING:
    return CT.warning;
  case OBS_MODELINE_SPAN_COUNT:
    return CT.number;
  case OBS_MODELINE_SPAN_ACCENT:
    return CT.accent;
  case OBS_MODELINE_SPAN_FPS:
    return s_modeline_fps >= 120.0f  ? CT.success
           : s_modeline_fps >= 30.0f ? CT.warning
                                     : CT.error;
  }
  return CT.text;
}

static void draw_window_divider(const ObsEditorWindowDivider *divider,
                                void *userdata) {
  const ObsModelineDrawContext *draw = userdata;
  if (divider->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT &&
      !draw->settings.show_vertical_dividers)
    return;
  const float width = (float)draw->settings.divider_width;
  if (divider->split == OBS_EDITOR_WINDOW_SPLIT_RIGHT) {
    const float center = divider->x + divider->width * 0.5f;
    quad2D((vec2){center - width * 0.5f, divider->y},
           (vec2){width, divider->height}, CT.window_divider);
  } else {
    const float center = divider->y + divider->height * 0.5f;
    quad2D((vec2){divider->x, center - width * 0.5f},
           (vec2){divider->width, width}, CT.window_divider);
  }
}

static void draw_window_modeline(const ObsEditorWindowRect *rect,
                                 void *userdata) {
  const ObsModelineDrawContext *draw = userdata;
  const ObsSceneBuffer *buffer = rect->buffer;
  const float modeline_height = (float)draw->settings.height;
  if (!rect->modeline_visible || rect->height < modeline_height + 24.0f)
    return;
  /* Window-manager rectangles and quad2D positions use bottom-left
   * coordinates; a full-window pane therefore places its bar at y == 0. */
  const float y = rect->y;
  const Color background =
      modeline_lerp(CT.mode_line_inactive_bg, CT.mode_line_active_bg,
                    rect->modeline_active_mix);
  const Color foreground =
      modeline_lerp(CT.mode_line_inactive_fg, CT.mode_line_active_fg,
                    rect->modeline_active_mix);
  quad2D((vec2){rect->x, y}, (vec2){rect->width, modeline_height}, background);
  if (draw->settings.border) {
    const float border = 1.0f;
    quad2D((vec2){rect->x, y}, (vec2){rect->width, border}, CT.window_divider);
    quad2D((vec2){rect->x, y + modeline_height - border},
           (vec2){rect->width, border}, CT.window_divider);
    quad2D((vec2){rect->x, y}, (vec2){border, modeline_height},
           CT.window_divider);
    quad2D((vec2){rect->x + rect->width - border, y},
           (vec2){border, modeline_height}, CT.window_divider);
  }
  if (editor.font && buffer) {
    char formatted[512];
    ObsModelineSpan spans[16];
    size_t span_count = 0;
    char format[256];
    const ObsSceneAssetState asset_state = obs_scene_buffer_asset_state(buffer);
    const char *asset_status = asset_state == OBS_SCENE_ASSET_READY ? "Ready"
                               : asset_state == OBS_SCENE_ASSET_LOADING
                                   ? "Loading"
                                   : "Failed";
    ObsModelineMetrics metrics = {
        .name = obs_scene_buffer_name(buffer),
        .path = obs_scene_buffer_path(buffer),
        .asset_status = asset_status,
        .mesh_count = obs_scene_buffer_mesh_count(buffer),
        .triangle_count = obs_scene_buffer_triangle_count(buffer),
        .instance_count = obs_scene_buffer_instance_count(buffer),
        .selected_mesh = obs_scene_buffer_selected_mesh_index(buffer),
        .fps = s_modeline_fps,
        .asset_failed = asset_state == OBS_SCENE_ASSET_FAILED,
        .asset_loading = asset_state == OBS_SCENE_ASSET_LOADING,
    };
    (void)obs_monad_live_editor_modeline_format(buffer, format, sizeof(format));
    (void)obs_modeline_format(format, &metrics, formatted, sizeof(formatted),
                              spans, sizeof(spans) / sizeof(spans[0]),
                              &span_count);
    float text_x = rect->x + 8.0f;
    /* Match Glemax: anchor the baseline to font descent, not the bar's
     * upper edge. The latter pushed glyphs out of this 20px strip. */
    const float text_y = y + (float)editor.font->descent * 2.0f;
    const char *hints = "C-x 2 split   C-x o pane   M-SPC focus";
    const float hints_width = measure_text_width(editor.font, hints, 1.0f);
    const float right_edge = rect->x + rect->width - 10.0f;
    const float hints_x = right_edge - hints_width;
    const bool show_hints =
        formatted[0] && right_edge - text_x > hints_width + 100.0f;
    float content_right = show_hints ? hints_x - 12.0f : right_edge;
    const bool show_bounds =
        formatted[0] && obs_scene_buffer_selected_mesh_bounds_mode(buffer) &&
        content_right - text_x >
            measure_text_width(editor.font, "Bounds", 1.0f) + 24.0f;
    const float bounds_width =
        show_bounds ? measure_text_width(editor.font, "Bounds", 1.0f) : 0.0f;
    const float bounds_x =
        show_bounds ? content_right - bounds_width - 12.0f : 0.0f;
    if (show_bounds)
      content_right = bounds_x - 12.0f;

    size_t cursor = 0;
    for (size_t i = 0; i < span_count && text_x < content_right; ++i) {
      text_x = modeline_draw_segment(formatted, cursor, spans[i].start, text_x,
                                     content_right, text_y, foreground);
      if (text_x < content_right)
        text_x = modeline_draw_segment(formatted, spans[i].start, spans[i].end,
                                       text_x, content_right, text_y,
                                       modeline_span_color(spans[i].style));
      cursor = spans[i].end;
    }
    if (text_x < content_right)
      (void)modeline_draw_segment(formatted, cursor, strlen(formatted), text_x,
                                  content_right, text_y, foreground);
    if (show_bounds)
      text(editor.font, "Bounds", bounds_x, text_y, foreground);
    if (show_hints)
      text(editor.font, hints, hints_x, text_y, CT.text_dim);
  }
}

void obs_editor_frames_render_window_layout(void) {
  modeline_frame_tick();
  if (!frame_can_split(s_current))
    return;
  frame_window_manager_layout(s_current);
  ObsModelineDrawContext draw = {0};
  obs_monad_live_editor_modeline_settings(&draw.settings);
  const double now = glfwGetTime();
  float delta = 0.0f;
  if (s_current->modeline_last_tick > 0.0)
    delta = (float)(now - s_current->modeline_last_tick);
  s_current->modeline_last_tick = now;
  if (!isfinite(delta) || delta < 0.0f)
    delta = 0.0f;
  obs_editor_window_manager_tick_modelines(
      &s_current->window_manager, delta, draw.settings.color_transition_seconds,
      draw.settings.eased_color);
  obs_editor_window_manager_visit(&s_current->window_manager,
                                  draw_window_modeline, draw_window_divider,
                                  &draw);
}

typedef struct {
  ObsRenderView *views;
  size_t capacity;
  size_t count;
  int modeline_height;
} ObsRenderViewCollector;

static void collect_render_view(const ObsEditorWindowRect *rect,
                                void *userdata) {
  ObsRenderViewCollector *collector = userdata;
  if (!rect || rect->modeline_only || !rect->camera || !collector ||
      collector->count >= collector->capacity || rect->width <= 0.0f ||
      rect->height <= 0.0f)
    return;
  float viewport_y = rect->y;
  float viewport_height = rect->height;
  if (rect->modeline_reserved &&
      viewport_height >= (float)collector->modeline_height + 24.0f) {
    viewport_y += (float)collector->modeline_height;
    viewport_height -= (float)collector->modeline_height;
  }
  Camera view = *rect->camera;
  view.aspect_ratio = rect->width / viewport_height;
  camera_update(&view);
  float render_y = 0.0f;
  if (!obs_viewport_bottom_rect_to_top(viewport_y, viewport_height,
                                       (float)context.drawExtent.height,
                                       &render_y))
    return;
  ObsRenderView *output = &collector->views[collector->count++];
  output->x = rect->x;
  output->y = render_y;
  output->width = rect->width;
  output->height = viewport_height;
  output->selected = rect->selected;
  glm_mat4_copy(view.view_matrix, output->view);
  glm_mat4_copy(view.projection_matrix, output->projection);
  glm_vec3_copy(view.position, output->position);
}

size_t obs_editor_frames_collect_render_views(ObsRenderView *views,
                                              size_t capacity) {
  if (!views || !capacity || !frame_can_split(s_current) || obs_playing())
    return 0;
  frame_window_manager_layout(s_current);
  ObsMonadModelineSettings settings;
  obs_monad_live_editor_modeline_settings(&settings);
  ObsRenderViewCollector collector = {
      .views = views,
      .capacity = capacity,
      .modeline_height = settings.height,
  };
  obs_editor_window_manager_visit(&s_current->window_manager,
                                  collect_render_view, NULL, &collector);
  return collector.count;
}
bool obs_editor_frame_is_monad_window(ObsEditorFrame *frame) {
  return frame && frame->monad_surface;
}

bool obs_editor_frame_is_model_view(ObsEditorFrame *frame) {
  return frame && frame->model_surface;
}

void obs_editor_frames_model_loaded(ObsSceneBuffer *buffer) {
  if (!buffer)
    return;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next) {
    if (!frame->model_surface || frame->buffer != buffer)
      continue;
    frame->model_needs_frame = true;
    (void)frame_fit_model(frame);
  }
}

bool obs_editor_frame_pointer_button(ObsEditorFrame *frame, int button,
                                     int action, double x, double y) {
  if (!frame || !frame->image_surface)
    return false;
  obs_image_editor_pointer_button(&frame->image_editor, button, action, x, y);
  return true;
}

bool obs_editor_frame_modeline_pointer_button(ObsEditorFrame *frame, int button,
                                              int action, double x, double y) {
  if (!frame_can_split(frame) || button != GLFW_MOUSE_BUTTON_LEFT ||
      !isfinite(x) || !isfinite(y))
    return false;
  ObsMonadModelineSettings settings;
  obs_monad_live_editor_modeline_settings(&settings);
  if (action == GLFW_RELEASE && frame->modeline_pointer_dragging) {
    obs_editor_window_manager_end_divider_drag(&frame->window_manager);
    frame->modeline_pointer_dragging = false;
    return true;
  }
  if (action != GLFW_PRESS)
    return frame->modeline_pointer_dragging;
  frame_window_manager_layout(frame);
  const float framebuffer_y = (float)context.drawExtent.height - (float)y;
  const float hit_width = fmaxf(8.0f, (float)settings.divider_width + 6.0f);
  if (obs_editor_window_manager_select_modeline_at(&frame->window_manager,
                                                   (float)x, framebuffer_y,
                                                   (float)settings.height)) {
    if (frame == s_current)
      frame_pane_restore(frame);
    if (!settings.draggable)
      return true;
  }
  const bool divider_started =
      settings.draggable && obs_editor_window_manager_begin_divider_drag(
                                &frame->window_manager, (float)x, framebuffer_y,
                                hit_width, settings.show_vertical_dividers);
  const bool modeline_started = settings.draggable && !divider_started &&
                                obs_editor_window_manager_begin_modeline_drag(
                                    &frame->window_manager, (float)x,
                                    framebuffer_y, (float)settings.height);
  if (!divider_started && !modeline_started)
    return obs_editor_window_manager_select_modeline_at(&frame->window_manager,
                                                        (float)x, framebuffer_y,
                                                        (float)settings.height);
  frame->modeline_pointer_dragging = true;
  return true;
}

bool obs_editor_frame_pointer_move(ObsEditorFrame *frame, double x, double y) {
  if (!frame || !frame->image_surface)
    return false;
  obs_image_editor_pointer_move(&frame->image_editor, x, y);
  return true;
}

bool obs_editor_frame_modeline_pointer_move(ObsEditorFrame *frame, double x,
                                            double y) {
  if (!frame || !frame->modeline_pointer_dragging || !isfinite(x) ||
      !isfinite(y))
    return false;
  frame_pane_store(frame);
  (void)obs_editor_window_manager_drag_divider(
      &frame->window_manager, (float)x,
      (float)context.drawExtent.height - (float)y);
  frame_window_manager_layout(frame);
  if (frame == s_current)
    frame_pane_restore(frame);
  return true;
}

bool obs_editor_frame_scroll(ObsEditorFrame *frame, double x, double y,
                             double amount) {
  if (!frame || !frame->image_surface)
    return false;
  obs_image_editor_scroll(&frame->image_editor, x, y, amount);
  return true;
}

bool obs_editor_frame_image_zoom(float factor) {
  if (!s_current || !s_current->image_surface)
    return false;
  obs_image_editor_zoom(&s_current->image_editor, factor);
  return true;
}

bool obs_editor_frame_image_fit(void) {
  if (!s_current || !s_current->image_surface)
    return false;
  obs_image_editor_fit(&s_current->image_editor);
  return true;
}

bool obs_editor_frames_request_window_close(ObsWindow *window) {
  ObsEditorFrame *frame = frame_find_window(window);
  if (!frame || frame->primary)
    return false;
  obs_editor_frame_close(frame);
  glfwSetWindowShouldClose(window->window, GLFW_FALSE);
  return true;
}

void obs_editor_frame_close(ObsEditorFrame *frame) {
  if (!frame || frame->primary || frame->closing)
    return;
  frame->opening = false;
  frame->closing = true;
  frame->animation_started = glfwGetTime();
}

void obs_editor_frame_close_others(void) {
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next)
    if (frame != s_current && !frame->primary)
      obs_editor_frame_close(frame);
}

void obs_editor_frame_focus_next(void) {
  if (!s_current || !s_frames)
    return;
  ObsEditorFrame *candidate = s_current->next ? s_current->next : s_frames;
  while (candidate != s_current && candidate->closing)
    candidate = candidate->next ? candidate->next : s_frames;
  if (candidate == s_current || candidate->closing)
    return;
  obs_window_focus(candidate->window);
  obs_editor_frame_activate(candidate);
}

bool obs_editor_frame_close_current(void) {
  if (!s_current || s_current->primary)
    return false;
  obs_editor_frame_close(s_current);
  return true;
}

void obs_editor_frame_start_camera_transition(CameraFrameTransition *transition,
                                              float duration) {
  if (!s_current || !transition)
    return;
  s_current->zoom_active = false;
  s_current->scene_camera_transition_active = false;
  s_current->camera_transition = *transition;
  s_current->camera_transition_duration = duration > 0.0f ? duration : 0.01f;
  s_current->camera_transition_time = 0.0f;
  s_current->camera_transition_active = true;
}

bool obs_editor_frame_update_camera_transition(Camera *active_camera,
                                               float delta_time) {
  if (!s_current || !active_camera || !s_current->camera_transition_active)
    return false;
  s_current->camera_transition_time += delta_time;
  float amount =
      s_current->camera_transition_time / s_current->camera_transition_duration;
  if (amount >= 1.0f) {
    amount = 1.0f;
    s_current->camera_transition_active = false;
  }
  const float eased = ease_expo_out(amount);
  camera_frame_transition_apply(active_camera, &s_current->camera_transition,
                                eased);
  if (s_current->scene_camera_transition_active) {
    glm_vec3_lerp(s_current->scene_camera_start_pivot,
                  s_current->scene_camera_target_pivot, eased, orbitPivot);
    orbitDistance = s_current->scene_camera_start_distance +
                    (s_current->scene_camera_target_distance -
                     s_current->scene_camera_start_distance) *
                        eased;
    if (!s_current->camera_transition_active)
      s_current->scene_camera_transition_active = false;
  }
  return true;
}

void obs_editor_frame_start_zoom(vec3 position, vec3 delta) {
  if (!s_current || !position || !delta)
    return;
  if (s_current->camera_transition_active)
    return;
  if (!s_current->zoom_active)
    glm_vec3_copy(position, s_current->zoom_target_position);
  glm_vec3_copy(position, s_current->zoom_start_position);
  glm_vec3_add(s_current->zoom_target_position, delta,
               s_current->zoom_target_position);
  s_current->zoom_time = 0.0f;
  s_current->zoom_active = true;
}

bool obs_editor_frame_update_zoom(Camera *active_camera, float delta_time) {
  if (!s_current || !active_camera || !s_current->zoom_active)
    return false;
  s_current->zoom_time += delta_time;
  float amount = s_current->zoom_time / 0.15f;
  if (amount >= 1.0f) {
    amount = 1.0f;
    s_current->zoom_active = false;
  }
  glm_vec3_lerp(s_current->zoom_start_position, s_current->zoom_target_position,
                ease_quart_out(amount), active_camera->position);
  return true;
}

void obs_editor_frames_begin_iteration(void) {
  if (!s_initialized)
    return;
  obs_poll_events();
  if (++s_tick == 0)
    ++s_tick;
  const double now = glfwGetTime();
  ObsEditorFrame *frame = s_frames;
  while (frame) {
    ObsEditorFrame *next = frame->next;
    if (!frame->primary && glfwWindowShouldClose(frame->window->window)) {
      frame->closing = true;
      frame->opening = false;
      frame->animation_started = now;
      glfwSetWindowShouldClose(frame->window->window, GLFW_FALSE);
    }
    if (!frame->primary && (frame->opening || frame->closing)) {
      frame_set_opacity_position(frame, now);
      if (frame->closing &&
          now - frame->animation_started >= OBS_EDITOR_FRAME_ANIMATION_SECONDS)
        frame_destroy(frame);
    }
    frame = next;
  }

  ObsEditorFrame *focused = NULL;
  for (frame = s_frames; frame; frame = frame->next) {
    if (!frame->closing && frame->window &&
        glfwGetWindowAttrib(frame->window->window, GLFW_FOCUSED)) {
      focused = frame;
      break;
    }
  }
  if (!focused && s_current && !s_current->closing)
    focused = s_current;
  if (!focused)
    focused = frame_first_live();
  if (focused)
    obs_editor_frame_activate(focused);
  s_iteration_active = true;
}

void obs_editor_frames_end_iteration(void) {
  if (!s_initialized)
    return;
  frame_workspace_store(s_current);
  ObsEditorFrame *pending_focus = NULL;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next) {
    if (frame->focus_pending && !frame->closing)
      pending_focus = frame;
    frame->focus_pending = false;
  }
  if (pending_focus) {
    obs_window_focus(pending_focus->window);
    obs_editor_frame_activate(pending_focus);
    s_iteration_active = false;
    return;
  }
  ObsEditorFrame *focused = NULL;
  for (ObsEditorFrame *frame = s_frames; frame; frame = frame->next) {
    if (!frame->closing && frame->window &&
        glfwGetWindowAttrib(frame->window->window, GLFW_FOCUSED)) {
      focused = frame;
      break;
    }
  }
  if (focused)
    obs_editor_frame_activate(focused);
  else if (s_current && s_current->closing)
    obs_editor_frame_activate(frame_first_live());
  s_iteration_active = false;
}

void obs_editor_frames_shutdown(void) {
  if (!s_initialized)
    return;
  if (vertico.is_active)
    vertico_quit();
  s_vertico_owner = NULL;
  keychord_set_frame_local_map(NULL);
  ObsEditorFrame *frame = s_frames;
  while (frame) {
    ObsEditorFrame *next = frame->next;
    if (frame->has_local_keymap)
      keymap_free(&frame->local_keymap);
    obs_editor_window_manager_cleanup(&frame->window_manager);
    obs_monad_window_frame_destroyed(frame);
    if (frame->image_surface)
      obs_image_editor_close(&frame->image_editor);
    if (!frame->primary && frame->window)
      obs_window_destroy(frame->window);
    free(frame);
    frame = next;
  }
  s_frames = NULL;
  s_frames_tail = NULL;
  s_current = NULL;
  s_initialized = false;
  s_iteration_active = false;
  s_tick = 0;
}

bool obs_editor_frames_iteration_active(void) { return s_iteration_active; }
ObsEditorFrame *obs_editor_frames_first(void) { return s_frames; }
ObsEditorFrame *obs_editor_frame_next(ObsEditorFrame *frame) {
  return frame ? frame->next : NULL;
}
ObsEditorFrame *obs_editor_frame_current(void) { return s_current; }
ObsWindow *obs_editor_frame_window(ObsEditorFrame *frame) {
  return frame ? frame->window : NULL;
}
ObsSceneBuffer *obs_editor_frame_buffer(ObsEditorFrame *frame) {
  return frame ? frame->buffer : NULL;
}
bool obs_editor_frame_is_primary(ObsEditorFrame *frame) {
  return frame && frame->primary;
}
bool obs_editor_frame_is_closing(ObsEditorFrame *frame) {
  return !frame || frame->closing;
}
uint64_t obs_editor_frames_tick(void) { return s_tick; }
bool obs_editor_frame_is_vertico_owner(void) {
  return s_current && s_vertico_owner == s_current;
}
void obs_editor_frames_set_vertico_owner(void) { s_vertico_owner = s_current; }
void obs_editor_frames_clear_vertico_owner(void) { s_vertico_owner = NULL; }
