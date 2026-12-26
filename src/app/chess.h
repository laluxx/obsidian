/// chess — the rules, and somebody to play against
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/// Position

enum { OBS_CHESS_NONE, OBS_CHESS_PAWN, OBS_CHESS_KNIGHT, OBS_CHESS_BISHOP, OBS_CHESS_ROOK, OBS_CHESS_QUEEN, OBS_CHESS_KING };

/* Squares count from a1 along the ranks: b1 is 1, a2 is 8. White is positive. */
typedef struct {
  int8_t at[64];
  int8_t turn;    /* 1 white, -1 black */
  uint8_t castle; /* 1 and 2: white, short and long; 4 and 8: black */
  int8_t passant; /* the square a pawn has just jumped over, or -1 */
  uint8_t quiet;  /* half moves since a pawn moved or something was taken */
} ObsChess;

typedef struct { uint8_t from, to, promote; } ObsChessMove; /* a kind, or 0 */

#define OBS_CHESS_MOVES 256
extern const ObsChess OBS_CHESS_START;

/* All legal moves of whose turn it is. */
int obs_chess_moves(const ObsChess *position, ObsChessMove out[OBS_CHESS_MOVES]);
/* `move` must be one of them. */
ObsChess obs_chess_play(const ObsChess *position, ObsChessMove move);
/* The square of what it takes, or -1; en passant takes beside itself. */
int obs_chess_taken(const ObsChess *position, ObsChessMove move);
bool obs_chess_check(const ObsChess *position); /* the king of whose turn it is */
uint64_t obs_chess_key(const ObsChess *position); /* equal positions, equal keys */
/* Leaves `depth` moves away: known numbers prove the rules. */
uint64_t obs_chess_count(const ObsChess *position, int depth);

typedef enum { OBS_CHESS_GOES_ON, OBS_CHESS_MATE, OBS_CHESS_STALEMATE, OBS_CHESS_DRAWN } ObsChessEnd;
ObsChessEnd obs_chess_end(const ObsChess *position);

/// Opponent

/* Its move after looking at about `nodes` positions; the same every time. Any
 * thread. `past` are keys of `count` earlier positions, which it avoids
 * repeating when it is winning. Returns as soon as `*stop`. There must be a move. */
ObsChessMove obs_chess_think(const ObsChess *position, uint32_t nodes, const uint64_t *past, int count,
                             const atomic_bool *stop);
