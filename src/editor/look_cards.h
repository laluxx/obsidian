/// look_cards — every look as a small live picture: in a panel, and along the bottom while playing
#pragma once
#include "font.h"
#include <stdbool.h>

/* The picture as this look shows it, right now; its name and key below. */
#define LOOK_CARD_TEXT 26.0f
bool look_card(Font *font, int index, float x, float y, float w, float h, bool pointed); /* true: pressed */

/// While playing

/* As long as P is held: a wheel step goes to the next one, a letter straight
 * to its own; a short tap takes the look off, or puts it back on. */
void look_strip_hold(bool held, float wheel, char key, float dt);
void look_strip_draw(Font *font, float width, float height, float unit);

/// Your own

const char *look_keep_path(void);     /* where they are kept, or NULL */
bool look_keep(int slot);             /* the numbers as they are now */
void look_keep_load(void);            /* once, before any is shown */
