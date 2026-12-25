/// texture_drop — images dropped on, or held over, a mesh
#include "editor_internal.h"
#include "gizmo.h"

/// State

int ed_file_drag_preview_mesh = -1;
static Scene *s_file_drag_preview_scene;
static int32_t s_file_drag_preview_original_texture = -1;
static int32_t s_file_drag_preview_texture = -1;
static char s_file_drag_preview_path[1024];
static bool s_file_drag_preview_load_attempted;

/// Implementation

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

bool editor_texture_extension_supported(const char *extension) {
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

void editor_restore_file_texture_preview(void) {
  Scene *owner = s_file_drag_preview_scene;
  if (owner && ed_file_drag_preview_mesh >= 0 &&
      ed_file_drag_preview_mesh < (int)owner->meshes.count) {
    Mesh *mesh = &owner->meshes.items[ed_file_drag_preview_mesh];
    if (mesh->textureIndex == s_file_drag_preview_texture) {
      mesh->textureIndex = s_file_drag_preview_original_texture;
      mesh->texture = texture_pool_get(s_file_drag_preview_original_texture);
      markMeshesSSBODirty(&context);
    }
  }
  s_file_drag_preview_scene = NULL;
  ed_file_drag_preview_mesh = -1;
  s_file_drag_preview_original_texture = -1;
}

void editor_cancel_texture_preview(void) {
  editor_restore_file_texture_preview();
  s_file_drag_preview_texture = -1;
  s_file_drag_preview_path[0] = '\0';
  s_file_drag_preview_load_attempted = false;
}

bool editor_commit_texture_preview(void) {
  if (!s_file_drag_preview_scene || ed_file_drag_preview_mesh < 0 ||
      ed_file_drag_preview_mesh >= (int)s_file_drag_preview_scene->meshes.count)
    return false;
  s_file_drag_preview_scene = NULL;
  ed_file_drag_preview_mesh = -1;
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
      ed_file_drag_preview_mesh == mesh_index &&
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
  ed_file_drag_preview_mesh = mesh_index;
  s_file_drag_preview_original_texture = mesh->textureIndex;
  mesh->textureIndex = s_file_drag_preview_texture;
  mesh->texture = texture_pool_get(s_file_drag_preview_texture);
  markMeshesSSBODirty(&context);
  return true;
}

bool editor_update_file_texture_preview(double framebuffer_x,
                                               double framebuffer_y) {
  return ed_file_drag_item &&
         editor_preview_texture_at(ed_file_drag_item->full_path, framebuffer_x,
                                   framebuffer_y);
}

bool editor_file_drag_pixel(double window_x, double window_y,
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
