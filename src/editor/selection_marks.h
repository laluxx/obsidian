/// selection_marks — bounds, colliders and bones of what is selected, drawn over it
#pragma once

void selection_marks_draw(int mesh); /* -1 draws nothing */
/* The bone under a pixel counted from the bottom left, for the next click. */
void selection_marks_hover(int mesh, float x, float y);
extern void *editor_hovered_bone; /* NULL for none */
