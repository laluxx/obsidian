/// scroll_area — which view the wheel turns, and how far it may go
#include "scroll_area.h"
#include <math.h>

/// State

#define MAX_VIEWS 64
#define ROWS_PER_NOTCH 2.0f
#define STEP_RATE 5.0f /* a motion lasts a fifth of a second */
#define MIN_HANDLE 24.0f

typedef struct {
  const void *window;
  float x, y, width, height, content, row;
  ObsScroll *scroll;
  ObsScrollWheel wheel;
} View;

static View s_views[MAX_VIEWS];
static size_t s_view_count;
static const void *s_window;
static ObsScrollPolicy s_policy;

/// Offsets

void obs_scroll_set_policy(ObsScrollPolicy policy) { s_policy = policy; }

void obs_scroll_reset(ObsScroll *scroll) {
  *scroll = (ObsScroll){.t = 1.0f};
}

void obs_scroll_to(ObsScroll *scroll, float target) {
  if (target == scroll->target)
    return;
  scroll->start = scroll->y;
  scroll->target = target;
  scroll->t = 0.0f;
}

void obs_scroll_jump(ObsScroll *scroll, float offset) {
  *scroll = (ObsScroll){offset, offset, offset, 1.0f};
}

void obs_scroll_step(ObsScroll *scroll, float dt) {
  if (scroll->t >= 1.0f)
    return;
  scroll->t = fminf(scroll->t + STEP_RATE * dt, 1.0f);
  const float left = 1.0f - scroll->t;
  scroll->y = scroll->t >= 1.0f
                  ? scroll->target
                  : scroll->start + (scroll->target - scroll->start) *
                                        (1.0f - left * left * left);
}

void obs_scroll_limit(ObsScroll *scroll, float content, float view) {
  const float end = fmaxf(0.0f, content - view);
  if (scroll->target < 0.0f || scroll->target > end)
    scroll->target = fminf(fmaxf(scroll->target, 0.0f), end);
  scroll->y = fminf(fmaxf(scroll->y, 0.0f), end);
}

bool obs_scroll_handle(const ObsScroll *scroll, float content, float view,
                       float *top, float *length) {
  if (view <= 0.0f || content <= view + 0.5f)
    return false;
  *length = fminf(fmaxf(view * view / content, MIN_HANDLE), view);
  *top = (view - *length) * scroll->y / (content - view);
  return true;
}

/// Views under the pointer

void obs_scroll_begin_window(const void *window) {
  size_t kept = 0;
  for (size_t i = 0; i < s_view_count; ++i)
    if (s_views[i].window != window)
      s_views[kept++] = s_views[i];
  s_view_count = kept;
  s_window = window;
}

static void declare(View view) {
  view.window = s_window;
  if (s_view_count < MAX_VIEWS && view.width > 0.0f && view.height > 0.0f)
    s_views[s_view_count++] = view;
}

void obs_scroll_view(ObsScroll *scroll, float x, float y, float width,
                     float height, float content, float row) {
  obs_scroll_limit(scroll, content, height);
  declare((View){.x = x, .y = y, .width = width, .height = height,
                 .content = content, .row = fmaxf(row, 1.0f),
                 .scroll = scroll});
}

void obs_scroll_surface(float x, float y, float width, float height,
                        ObsScrollWheel wheel) {
  declare((View){.x = x, .y = y, .width = width, .height = height,
                 .wheel = wheel});
}

bool obs_scroll_wheel(const void *window, float x, float y, double dx,
                      double dy) {
  bool covered = false;
  for (size_t i = s_view_count; i-- > 0;) {
    const View *view = &s_views[i];
    if (view->window != window || x < view->x || x > view->x + view->width ||
        y < view->y || y > view->y + view->height)
      continue;
    covered = true;
    if (view->wheel) {
      view->wheel(dx, dy);
      return true;
    }
    if (!view->scroll)
      return true;
    const float end = fmaxf(0.0f, view->content - view->height);
    const float from = view->scroll->target;
    float next = from;
    if (!s_policy ||
        !s_policy(from, (float)dy, view->content / view->row,
                  view->height / view->row, view->row, &next))
      next = from - (float)dy * ROWS_PER_NOTCH * view->row;
    next = fminf(fmaxf(next, 0.0f), end);
    if (next != from) {
      obs_scroll_to(view->scroll, next);
      return true;
    }
    /* A list at its end hands the wheel to the one it sits in. */
  }
  return covered;
}
