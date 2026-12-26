/// glass — a curved pane over the picture, with what the engine is doing on it
#pragma once
#include "font.h"
#include <stdbool.h>

/// Public interface

/* In play and while editing alike. It stays where it was put. */
void obs_glass_toggle(void);
void obs_glass_open(int page); /* 0 is the first */
void obs_glass_close(void);
bool obs_glass_shown(void);
/* Framebuffer pixels from the bottom left; also while it is being dragged. */
bool obs_glass_contains(double x, double y);

/// Pages

/* Draws into the box from its bottom left corner. `clicked` is a press at
 * `pointer`, in the same coordinates, this frame. */
typedef struct {
  Font *font;
  float x, y, w, h, unit, pointer[2], alpha;
  bool clicked;
} ObsGlassPage;
typedef void (*ObsGlassDraw)(const ObsGlassPage *page);
/* What only the host can show; the same name again replaces it. */
bool obs_glass_page_add(const char *name, ObsGlassDraw draw);
int obs_glass_page_count(void);

/// Frame

/* What stands at the sides and above, in pixels: it keeps out of there. */
void obs_glass_margins(float left, float right, float top);
typedef struct { float x, y; bool down, there; } ObsGlassPointer; /* `there`: it may touch */
void obs_glass_step(const ObsGlassPointer *pointer, float dt); /* NULL while it cannot be reached */
void obs_glass_draw(Font *font);
