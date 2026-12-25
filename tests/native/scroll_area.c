/// scroll_area — the wheel reaches the view under the pointer and no other
#include "scroll_area.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static double s_wheel;
static void on_wheel(double dx, double dy) { s_wheel += dx * 100.0 + dy; }

static bool far_policy(float offset, float wheel, float rows, float shown,
                       float row, float *next) {
  (void)offset, (void)wheel, (void)rows, (void)shown, (void)row;
  *next = 1e6f;
  return true;
}

static void settle(ObsScroll *s) {
  float last = s->y;
  const bool down = s->target >= s->y;
  for (int i = 0; i < 60; ++i) {
    obs_scroll_step(s, 1.0f / 60.0f);
    assert(down ? s->y >= last - 1e-4f : s->y <= last + 1e-4f);
    last = s->y;
  }
  assert(s->y == s->target && s->t == 1.0f);
}

int main(void) {
  int left = 0, right = 0; /* two windows */
  ObsScroll list = {.t = 1.0f}, inner = {.t = 1.0f};

  /* A notch towards the user shows later rows, and ends at the last one. */
  obs_scroll_begin_window(&left);
  obs_scroll_view(&list, 0, 0, 100, 200, 1000, 20);
  assert(obs_scroll_wheel(&left, 50, 50, 0, -1));
  assert(list.target == 40.0f && list.y == 0.0f);
  settle(&list);
  assert(obs_scroll_wheel(&left, 50, 50, 0, -1000) && list.target == 800.0f);
  settle(&list);
  /* At its end it still keeps the wheel from the scene. */
  assert(obs_scroll_wheel(&left, 50, 50, 0, -1) && list.target == 800.0f);
  assert(obs_scroll_wheel(&left, 50, 50, 0, 1000) && list.target == 0.0f);
  settle(&list);
  /* Quick notches add up instead of restarting from what is shown. */
  for (int i = 0; i < 4; ++i)
    obs_scroll_wheel(&left, 50, 50, 0, -1);
  assert(list.target == 160.0f);
  settle(&list);

  /* Outside, and in another window, the wheel is free. */
  assert(!obs_scroll_wheel(&left, 150, 50, 0, -1));
  assert(!obs_scroll_wheel(&right, 50, 50, 0, -1));

  /* Content that shrinks brings the offset back. */
  obs_scroll_begin_window(&left);
  obs_scroll_view(&list, 0, 0, 100, 200, 220, 20);
  assert(list.y == 20.0f && list.target == 20.0f);
  obs_scroll_begin_window(&left);
  obs_scroll_view(&list, 0, 0, 100, 200, 50, 20);
  assert(list.y == 0.0f && list.target == 0.0f);

  /* A list inside another goes first, then hands over at its end. */
  obs_scroll_begin_window(&left);
  obs_scroll_view(&list, 0, 0, 100, 200, 1000, 20);
  obs_scroll_view(&inner, 10, 10, 50, 50, 70, 20);
  obs_scroll_wheel(&left, 20, 20, 0, -1);
  assert(inner.target == 20.0f && list.target == 0.0f);
  obs_scroll_wheel(&left, 20, 20, 0, -1);
  assert(inner.target == 20.0f && list.target == 40.0f);

  /* What is drawn on top covers the wheel too. */
  obs_scroll_surface(0, 0, 100, 100, NULL);
  assert(obs_scroll_wheel(&left, 20, 20, 0, -1) && list.target == 40.0f);
  obs_scroll_surface(0, 0, 100, 100, on_wheel);
  assert(obs_scroll_wheel(&left, 20, 20, 1, 2) && s_wheel == 102.0);

  /* Redrawing one window leaves the other's views alone. */
  obs_scroll_begin_window(&right);
  obs_scroll_surface(0, 0, 10, 10, NULL);
  assert(obs_scroll_wheel(&left, 20, 20, 1, 2) && s_wheel == 204.0);

  /* The handle spans the track exactly at both ends. */
  float top, length;
  obs_scroll_jump(&list, 0);
  assert(!obs_scroll_handle(&list, 200, 200, &top, &length));
  assert(obs_scroll_handle(&list, 400, 200, &top, &length));
  assert(top == 0.0f && length == 100.0f);
  obs_scroll_jump(&list, 200);
  assert(obs_scroll_handle(&list, 400, 200, &top, &length));
  assert(fabsf(top + length - 200.0f) < 1e-3f);

  /* A policy decides the step but not the limits, and cannot be flooded. */
  obs_scroll_set_policy(far_policy);
  obs_scroll_begin_window(&left);
  obs_scroll_view(&list, 0, 0, 100, 200, 1000, 20);
  obs_scroll_wheel(&left, 50, 50, 0, -1);
  assert(list.target == 800.0f);
  for (int i = 0; i < 1000; ++i)
    obs_scroll_view(&list, 0, 0, 1, 1, 10, 1);
  puts("scroll area: direction, limits, nesting, cover, windows, handle PASS");
}
