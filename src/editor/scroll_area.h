/// scroll_area — which view the wheel turns, and how far it may go
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* An offset grows as later rows come into view: zero is the top. */
typedef struct {
  float y;      /* shown now */
  float target; /* where the motion ends */
  float start;  /* where it began */
  float t;      /* how far along it is, 1 at rest */
} ObsScroll;

/* Turns a wheel step into the next offset. `rows` and `shown` count rows of
 * height `row`. False means it has no opinion, and the built-in rule holds. */
typedef bool (*ObsScrollPolicy)(float offset, float wheel, float rows,
                                float shown, float row, float *next);
typedef void (*ObsScrollWheel)(double dx, double dy);

void obs_scroll_set_policy(ObsScrollPolicy policy);

/// Offsets

void obs_scroll_reset(ObsScroll *scroll);
void obs_scroll_to(ObsScroll *scroll, float target);
void obs_scroll_jump(ObsScroll *scroll, float offset);
void obs_scroll_step(ObsScroll *scroll, float dt);
/* Keeps an offset within what the content allows. */
void obs_scroll_limit(ObsScroll *scroll, float content, float view);
/* The bar's handle, measured down from the top of the view. False when
 * everything already fits. */
bool obs_scroll_handle(const ObsScroll *scroll, float content, float view,
                       float *top, float *length);

/// Views under the pointer
//
// Views are declared while a window is drawn, back to front. A wheel event
// goes to the last one drawn at that point, so whatever covers a list also
// covers its wheel, and nothing behind a panel moves.

void obs_scroll_begin_window(const void *window);
void obs_scroll_view(ObsScroll *scroll, float x, float y, float width,
                     float height, float content, float row);
/* A surface that turns the wheel into something else, or swallows it. */
void obs_scroll_surface(float x, float y, float width, float height,
                        ObsScrollWheel wheel);
/* True when a view was there to take the wheel, even if it could not move. */
bool obs_scroll_wheel(const void *window, float x, float y, double dx,
                      double dy);
