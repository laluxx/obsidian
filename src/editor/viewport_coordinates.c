/// viewport_coordinates — no GLFW/Vulkan dependency: portable production mapper
#include "viewport_coordinates.h"
#include <float.h>
#include <math.h>

bool obs_viewport_bottom_rect_to_top(float bottom_y, float height,
                                     float extent_height, float *top_y) {
  if (!top_y || !isfinite(bottom_y) || !isfinite(height) ||
      !isfinite(extent_height) || bottom_y < 0.0f || height <= 0.0f ||
      extent_height <= 0.0f || bottom_y > extent_height ||
      height > extent_height - bottom_y)
    return false;
  *top_y = extent_height - bottom_y - height;
  return true;
}

float obs_viewport_bottom_y_from_top(float top_y, float extent_height) {
  return extent_height - top_y;
}

bool obs_viewport_ndc_y_to_top(float ndc_y, float bottom_y,
                               float viewport_height, float extent_height,
                               float *top_y) {
  if (!top_y || !isfinite(ndc_y) || !isfinite(bottom_y) ||
      !isfinite(viewport_height) || !isfinite(extent_height) ||
      bottom_y < 0.0f || viewport_height <= 0.0f || extent_height <= 0.0f ||
      bottom_y > extent_height || viewport_height > extent_height - bottom_y)
    return false;
  *top_y = extent_height - bottom_y - (0.5f - ndc_y * 0.5f) * viewport_height;
  return isfinite(*top_y);
}

bool obs_viewport_cursor_pixel(double x, double y, int window_width,
                               int window_height, uint32_t render_width,
                               uint32_t render_height, bool allow_outside,
                               ObsViewportPixel *out) {
  if (!out || !isfinite(x) || !isfinite(y) || window_width <= 0 ||
      window_height <= 0 || render_width == 0 || render_height == 0)
    return false;
  const bool inside =
      x >= 0 && y >= 0 && x < (double)window_width && y < (double)window_height;
  if (!inside && !allow_outside)
    return false;
  /* Multiply AFTER dividing; this avoids overflow on large framebuffers.
   * Reject values that become infinite or lose meaningful float precision
   * in the downstream gizmo's float matrix operations. */
  const double px = (x / (double)window_width) * (double)render_width;
  const double py = (y / (double)window_height) * (double)render_height;
  if (!isfinite(px) || !isfinite(py) || fabs(px) > FLT_MAX ||
      fabs(py) > FLT_MAX)
    return false;
  *out = (ObsViewportPixel){.x = px, .y = py, .inside = inside};
  return true;
}
