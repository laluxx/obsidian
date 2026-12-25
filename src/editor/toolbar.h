/// toolbar — modes and views as buttons above the scene, and live figures
#pragma once
#include "font.h"
#include <stdbool.h>

/// Public interface

void editor_toolbar_render(Font *font);
void editor_figures_toggle(void);
/* Framebuffer pixels from the bottom left. */
bool editor_toolbar_contains(double x, double y);
