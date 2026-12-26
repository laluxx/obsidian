/// view_boxes — the boxes of the tree under the hand: a click takes one on or off, and it sounds
#pragma once
#include <stdbool.h>

/* Every frame, after the gizmo has taken what is its own. */
void view_boxes_hover(float x, float y); /* from the bottom left; x < 0 for nowhere */
void view_boxes_step(void);
/* True when a box was there: it is on now, or off. On means selected. */
bool view_boxes_press(void);
