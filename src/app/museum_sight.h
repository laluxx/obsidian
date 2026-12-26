/// museum_sight — looking behind the picture: keys, sound and labels of the debug views
#pragma once
#include "debug_view.h"
#include "font.h"
#include "glass.h"
#include <stdbool.h>

/// Public interface

/* Runs the views; the world falls quiet around them, and what is looked at answers. */
void obs_sight_update(const float eye[3], float dt);
/* A key of theirs; anything else is ignored. */
void obs_sight_press(char key);
/* Across the top: what one sees, and which keys show the rest. */
void obs_sight_draw(Font *title, Font *note, float width, float height, float unit);
/* A page of the glass: every room, where one is, and the places found. */
void obs_sight_map(const ObsGlassPage *page);
int obs_sight_answers(void); /* so many sounds so far; for tests */
