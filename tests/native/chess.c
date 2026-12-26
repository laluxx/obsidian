/// chess — every legal move is counted, and the opponent sees what one should
#include "chess.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); ++failures; } } while (0)

static ObsChess from(const char *fen) {
  ObsChess c = {.turn = 1, .passant = -1};
  int at = 56;
  for (; *fen != ' '; ++fen) {
    if (*fen == '/') at -= 16;
    else if (isdigit((unsigned char)*fen)) at += *fen - '0';
    else {
      const char *kind = strchr("pnbrqk", tolower((unsigned char)*fen));
      const int what = 1 + (int)(kind - "pnbrqk");
      c.at[at++] = (int8_t)(isupper((unsigned char)*fen) ? what : -what);
    }
  }
  c.turn = *++fen == 'w' ? 1 : -1;
  for (fen += 2; *fen != ' '; ++fen)
    c.castle |= (uint8_t)(*fen == 'K' ? 1 : *fen == 'Q' ? 2 : *fen == 'k' ? 4 : *fen == 'q' ? 8 : 0);
  if (*++fen != '-') c.passant = (int8_t)(fen[0] - 'a' + 8 * (fen[1] - '1'));
  return c;
}
static bool plays(ObsChessMove m, const char *want) {
  const char is[5] = {(char)('a' + m.from % 8), (char)('1' + m.from / 8), (char)('a' + m.to % 8), (char)('1' + m.to / 8), 0};
  if (strcmp(is, want)) fprintf(stderr, "it plays %s, not %s\n", is, want);
  return !strcmp(is, want);
}

int main(void) {
  /* Published counts: castling, pins, en passant and promotions are all in them. */
  static const struct { const char *fen; int depth; uint64_t count; } known[] = {
      {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq -", 4, 197281},
      {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq -", 3, 97862},
      {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - -", 5, 674624},
      {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq -", 4, 422333},
      {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ -", 3, 62379}};
  for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); ++i) {
    const ObsChess c = from(known[i].fen);
    const uint64_t n = obs_chess_count(&c, known[i].depth);
    CHECK(n == known[i].count, "%s: %llu, not %llu", known[i].fen, (unsigned long long)n, (unsigned long long)known[i].count);
  }
  ObsChess start = from(known[0].fen);
  CHECK(!memcmp(&start, &OBS_CHESS_START, sizeof(start)), "it starts from another position");

  const ObsChess fool = from("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq -");
  CHECK(obs_chess_check(&fool) && obs_chess_end(&fool) == OBS_CHESS_MATE, "that is mate");
  const ObsChess stuck = from("7k/5Q2/6K1/8/8/8/8/8 b - -"), kings = from("7k/8/6K1/8/8/8/8/8 b - -");
  CHECK(obs_chess_end(&stuck) == OBS_CHESS_STALEMATE && obs_chess_end(&kings) == OBS_CHESS_DRAWN, "nobody wins those");

  const ObsChess back = from("6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - -"), hung = from("rnb1kbnr/pppp1ppp/8/4p1q1/4P3/3P4/PPP2PPP/RNBQKBNR w KQkq -");
  CHECK(plays(obs_chess_think(&back, 3000, NULL, 0, NULL), "d1d8"), "it misses a mate");
  CHECK(plays(obs_chess_think(&hung, 3000, NULL, 0, NULL), "c1g5"), "it leaves a queen standing");
  const ObsChess two = from("kbK5/pp6/1P6/8/8/8/8/R7 w - -"); /* Morphy: the rook is offered */
  CHECK(plays(obs_chess_think(&two, 200000, NULL, 0, NULL), "a1a6"), "it misses a mate in two");
  atomic_bool stop = true;
  (void)obs_chess_think(&start, 4000000000u, NULL, 0, &stop); /* returns at all */

  /* Strong against weak, without ever playing what is not allowed. */
  ObsChess c = OBS_CHESS_START;
  uint64_t past[400];
  int n = 0;
  while (obs_chess_end(&c) == OBS_CHESS_GOES_ON && n < 160) {
    past[n++] = obs_chess_key(&c);
    const ObsChessMove m = obs_chess_think(&c, c.turn > 0 ? 40000 : 150, past, n, NULL);
    ObsChessMove list[OBS_CHESS_MOVES];
    const int count = obs_chess_moves(&c, list);
    bool legal = false;
    for (int i = 0; i < count; ++i) legal |= !memcmp(&list[i], &m, sizeof(m));
    CHECK(legal, "move %d is not allowed", n);
    c = obs_chess_play(&c, m);
  }
  CHECK(obs_chess_end(&c) == OBS_CHESS_MATE && c.turn < 0, "the stronger one does not win in %d moves", n);
  if (!failures) printf("chess: PASS (mate after %d half moves)\n", n);
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
