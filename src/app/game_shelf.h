#pragma once

#include "font.h"

#include <stdbool.h>

bool obs_game_shelf_requested(void);
bool obs_game_shelf_init(Font *font);
void obs_game_shelf_update(float delta_time);
void obs_game_shelf_draw(void);
