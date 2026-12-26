/// museum_chess — a board one can play on, and somebody on the other side
#pragma once
#include "font.h"
#include "gltf_loader.h"
#include "mesh_links.h"
#include "museum_panel.h"
#include "scene.h"
#include <cglm/cglm.h>
#include <stdbool.h>

/// Public interface

/* `rest` puts the file on its table. False when pieces are missing. */
bool obs_chess_table_open(GLTFInstance *board, mat4 rest);
void obs_chess_table_close(void);

/* What a look lands on, before buttons are picked. */
void obs_chess_table_aim(const float eye[3], const float aim[3]);
/* Its buttons: 0 a new game, 1 take back, 2 change sides, 3..5 how well it
 * plays, 6 it plays itself. */
void obs_chess_table_press(int what);
bool obs_chess_table_lit(int what);
/* One's own hand: a square 0..63, a1 first. */
void obs_chess_table_touch(int square);
/* What a click would do; NULL when the button is not the board. */
const char *obs_chess_table_hint(const ObsPanelButton *button);

/* `board` anew each time: scenes grow and move. */
void obs_chess_table_update(GLTFInstance *board, float dt);
/* How it stands, in words. */
const char *obs_chess_table_sign(void);
/* What stands on a square, and how many moves were made; for tests. */
int obs_chess_table_piece(int square);
int obs_chess_table_moves(void);
void obs_chess_table_square(int square, float at[3]); /* where it is, in the world */
void obs_chess_table_link(ObsMeshLinks *links);
