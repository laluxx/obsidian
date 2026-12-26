/// panel_dock — the panels as one: their edges, what is open together, and how it was left
#pragma once
#include <stdbool.h>

/// Edges

/* The inner edge of a side panel, under the pointer or in the hand. */
bool panel_dock_holds(void);
/* Takes hold of it; twice in a row gives it its first width back. */
bool panel_dock_press(void);
void panel_dock_step(float dt); /* widths, and the way in and out */
void panel_dock_render(void);

/// What is open

typedef enum {
  PANEL_DOCK_FILES,   /* below the right one */
  PANEL_DOCK_TEXT,    /* at the bottom: what was open last */
  PANEL_DOCK_PICTURE, /* nothing but the picture, and all of it back again */
  PANEL_DOCK_COUNT
} PanelDockPart;

bool panel_dock_toggle(PanelDockPart part); /* false when it cannot be */
bool panel_dock_shows(PanelDockPart part);
/* "files", "text", "picture"; PANEL_DOCK_COUNT for any other. */
PanelDockPart panel_dock_part(const char *name);

/// How it was left

/* Kept a moment after the last change, in ~/.config/obsidian/layout or
 * $OBSIDIAN_LAYOUT, and only by an editor with a window of its own. */
bool panel_dock_save(const char *path);
bool panel_dock_load(const char *path);
