/// window_x11 — platform subsystem
// window_x11.c
#include <GLFW/glfw3.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>

/// Implementation

void setWindowResizeIncrements_x11(GLFWwindow *window, int char_width,
                                   int char_height, int min_width,
                                   int min_height) {
  if (!window)
    return;

  Display *display = glfwGetX11Display();
  Window x11_window = glfwGetX11Window(window);

  if (display && x11_window) {
    XSizeHints *hints = XAllocSizeHints();
    if (hints) {
      hints->flags = PResizeInc | PMinSize;

      // Set resize increments to character size
      hints->width_inc = char_width;
      hints->height_inc = char_height;

      // Set minimum size (in pixels)
      hints->min_width = min_width;
      hints->min_height = min_height;

      XSetWMNormalHints(display, x11_window, hints);
      XFree(hints);
    }
  }
}

bool setCursorPosition_x11(GLFWwindow *window, double x, double y) {
  if (!window || !isfinite(x) || !isfinite(y))
    return false;

  Display *display = glfwGetX11Display();
  Window x11_window = glfwGetX11Window(window);
  if (!display || !x11_window)
    return false;

  const int target_x = (int)lround(x);
  const int target_y = (int)lround(y);
  XWarpPointer(display, None, x11_window, 0, 0, 0, 0, target_x, target_y);
  XSync(display, False);

  Window root = None;
  Window child = None;
  int root_x = 0;
  int root_y = 0;
  int window_x = 0;
  int window_y = 0;
  unsigned int mask = 0;
  if (!XQueryPointer(display, x11_window, &root, &child, &root_x, &root_y,
                     &window_x, &window_y, &mask))
    return false;
  return abs(window_x - target_x) <= 1 && abs(window_y - target_y) <= 1;
}

/* void setWindowResizeIncrements_x11(GLFWwindow *window, int char_width, int
 * char_height,  */
/*                                     int left_fringe, int right_fringe) { */
/*     if (!window) return; */

/*     Display *display = glfwGetX11Display(); */
/*     Window x11_window = glfwGetX11Window(window); */

/*     if (display && x11_window) { */
/*         XSizeHints *hints = XAllocSizeHints(); */
/*         if (hints) { */
/*             hints->flags = PResizeInc | PMinSize | PBaseSize; */
/*             hints->width_inc = char_width; */
/*             hints->height_inc = char_height; */

/*             // Base size is the fringes (non-resizable part) */
/*             hints->base_width = left_fringe + right_fringe; */
/*             hints->base_height = 0;  // Or your modeline/minibuffer height if
 * fixed */

/*             // Minimum is 1 character + fringes */
/*             hints->min_width = char_width + left_fringe + right_fringe; */
/*             hints->min_height = char_height; */

/*             XSetWMNormalHints(display, x11_window, hints); */
/*             XFree(hints); */
/*         } */
/*     } */
/* } */
