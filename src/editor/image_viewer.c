/// image_viewer — a floating picture preview
#include "editor_internal.h"

/// Implementation

void image_viewer_init(ImageViewerState *iv) {
  memset(iv, 0, sizeof(*iv));
  ui_window_init(&iv->window, "Image Viewer");
}

void image_viewer_open(ImageViewerState *iv, const FileItem *item,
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

void image_viewer_update(ImageViewerState *iv, float dt, double mx,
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

void image_viewer_render(ImageViewerState *iv, Font *font) {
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
