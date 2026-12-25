/// widgets — the pieces every panel is made of
#pragma once
#include "common.h"
#include "font.h"
#include "icons.h"
#include "scroll_area.h"
#include <stdbool.h>

/// Look

#define ED_RADIUS 6.0f    /* buttons, boxes */
#define ED_ROW_H 24.0f    /* a tree or menu row, for the font it ships with */
#define ED_BAR_H 26.0f    /* a section header */
#define ED_SCROLLBAR 6.0f

Color ed_alpha(Color color, float alpha);
Color ed_mix(Color a, Color b, float t);
Color ed_line_color(void); /* hairlines between surfaces */

/// Shapes and text

void ed_box(float x, float y, float w, float h, float radius, Color fill);
void ed_frame(float x, float y, float w, float h, float radius, Color line,
              Color fill);
void ed_shadow(float x, float y, float w, float h, float radius);
/* The baseline that centres a line of text in a box. */
float ed_baseline(float y, float h);
/* Shortened with an ellipsis where it does not fit. Returns the width used. */
float ed_text_fit(const char *string, float x, float y, float width, Color color);

/* Nested areas only ever get smaller; every push needs its pop. */
void ed_clip_push(float x, float y, float w, float h);
void ed_clip_pop(void);

/// Controls

/* A square button. True when pressed. The tip may be NULL; `command` names
 * the command whose key is shown beside it, or is NULL. */
bool ed_icon_button(ObsIcon icon, float x, float y, float size, bool lit,
                    const char *tip, const char *command);
bool ed_text_button(const char *label, ObsIcon icon, float x, float y, float h,
                    bool primary, float *width);
void ed_tooltip(const char *tip, const char *command, float x, float y);
/* A small key cap; returns its width. */
float ed_key_cap(const char *key, float x, float y);
/* The key that runs a command now, or NULL. */
const char *ed_command_key(const char *command);
/* What to say where there is nothing to list. */
void ed_empty(ObsIcon icon, const char *title, const char *hint, float x,
              float y, float w, float h);

/// Scrolling

/* Between these two, what is drawn is clipped to the view; subtract nothing:
 * add scroll->y to the y of the content. The bar takes the pointer first. */
void ed_scroll_begin(ObsScroll *scroll, float x, float y, float w, float h,
                     float content, float row);
void ed_scroll_end(void);

/// Popup list
//
// One is open at a time and is drawn above everything, so it is asked for
// where the control is and answered on a later frame.

void ed_popup_open(const void *owner, float x, float y, float w, float h,
                   const char *const *labels, const ObsIcon *icons, int count,
                   int current);
bool ed_popup_is_open(const void *owner); /* NULL asks about any */
/* The picked row, once. */
bool ed_popup_take(const void *owner, int *picked);
/* Around everything else that a window draws. */
void ed_overlay_begin(void);
void ed_overlay_end(void);
