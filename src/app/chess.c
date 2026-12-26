/// chess — the rules, and somebody to play against
#include "chess.h"

#include <stdlib.h>
#include <string.h>

enum { P = OBS_CHESS_PAWN, N, B, R, Q, K };

const ObsChess OBS_CHESS_START = {
    .at = {R, N, B, Q, K, B, N, R, P, P, P, P, P, P, P, P, [48] = -P, -P, -P, -P, -P, -P, -P, -P,
           -R, -N, -B, -Q, -K, -B, -N, -R},
    .turn = 1, .castle = 15, .passant = -1};

/// Rules

static const int8_t WAYS[16][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
                                   {1, 2}, {2, 1}, {-1, 2}, {-2, 1}, {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};

static int step(int square, int file, int rank) {
  const int f = (square & 7) + file, r = (square >> 3) + rank;
  return f < 0 || f > 7 || r < 0 || r > 7 ? -1 : r * 8 + f;
}

/* Does `side` hit this square? */
static bool hit(const ObsChess *c, int square, int side) {
  for (int w = 0; w < 16; ++w) {
    int to = square;
    for (int far = 1;; ++far) {
      to = step(to, WAYS[w][0], WAYS[w][1]);
      if (to < 0)
        break;
      const int what = c->at[to] * side;
      if (what > 0 && (w >= 8 ? what == N
                       : what == Q || (what == K && far == 1) || (w < 4 ? what == R : what == B)))
        return true;
      if (w >= 8 || c->at[to])
        break;
    }
  }
  for (int f = -1; f <= 1; f += 2) {
    const int from = step(square, f, -side);
    if (from >= 0 && c->at[from] == P * side)
      return true;
  }
  return false;
}

static int king_of(const ObsChess *c, int side) {
  for (int i = 0; i < 64; ++i)
    if (c->at[i] == K * side)
      return i;
  return -1;
}

bool obs_chess_check(const ObsChess *c) {
  const int king = king_of(c, c->turn);
  return king >= 0 && hit(c, king, -c->turn);
}

int obs_chess_taken(const ObsChess *c, ObsChessMove m) {
  if (c->at[m.to])
    return m.to;
  return abs(c->at[m.from]) == P && m.to == c->passant ? m.to - 8 * c->turn : -1;
}

ObsChess obs_chess_play(const ObsChess *before, ObsChessMove m) {
  ObsChess c = *before;
  const int what = abs(c.at[m.from]), taken = obs_chess_taken(before, m);
  c.quiet = what == P || taken >= 0 ? 0 : (uint8_t)(c.quiet < 250 ? c.quiet + 1 : 250);
  if (taken >= 0)
    c.at[taken] = 0;
  c.at[m.to] = m.promote ? (int8_t)(m.promote * c.turn) : c.at[m.from];
  c.at[m.from] = 0;
  c.passant = what == P && abs(m.to - m.from) == 16 ? (int8_t)((m.to + m.from) / 2) : -1;
  if (what == K && abs(m.to - m.from) == 2) {
    const int rook = m.to > m.from ? m.to + 1 : m.to - 2, to = (m.to + m.from) / 2;
    c.at[to] = c.at[rook];
    c.at[rook] = 0;
  }
  static const struct { uint8_t square, right; } homes[6] = {{4, 3}, {7, 1}, {0, 2}, {60, 12}, {63, 4}, {56, 8}};
  for (int i = 0; i < 6; ++i)
    if (m.from == homes[i].square || m.to == homes[i].square)
      c.castle &= (uint8_t)~homes[i].right;
  c.turn = -c.turn;
  return c;
}

static void add(const ObsChess *c, ObsChessMove *out, int *n, int from, int to, bool loud) {
  if (loud && !c->at[to] && !(abs(c->at[from]) == P && (to == c->passant || to < 8 || to >= 56)))
    return;
  const bool last = abs(c->at[from]) == P && (to < 8 || to >= 56);
  for (int promote = last ? Q : 0; promote == 0 || promote >= N; --promote) {
    const ObsChessMove m = {(uint8_t)from, (uint8_t)to, (uint8_t)promote};
    const ObsChess next = obs_chess_play(c, m);
    const int king = king_of(&next, c->turn);
    if ((king < 0 || !hit(&next, king, -c->turn)) && *n < OBS_CHESS_MOVES)
      out[(*n)++] = m;
    if (!promote)
      break;
  }
}

/* `loud`: only what takes or promotes. */
static int moves(const ObsChess *c, ObsChessMove *out, bool loud) {
  int n = 0;
  for (int from = 0; from < 64; ++from) {
    const int what = c->at[from] * c->turn;
    if (what <= 0)
      continue;
    if (what == P) {
      const int one = step(from, 0, c->turn);
      if (one >= 0 && !c->at[one]) {
        add(c, out, &n, from, one, loud);
        const int two = step(one, 0, c->turn);
        if ((from >> 3) == (c->turn > 0 ? 1 : 6) && !c->at[two])
          add(c, out, &n, from, two, loud);
      }
      for (int f = -1; f <= 1; f += 2) {
        const int to = step(from, f, c->turn);
        if (to >= 0 && (c->at[to] * c->turn < 0 || to == c->passant))
          add(c, out, &n, from, to, loud);
      }
      continue;
    }
    const int first = what == N ? 8 : what == B ? 4 : 0, end = what == N ? 16 : what == R ? 4 : 8;
    for (int w = first; w < end; ++w)
      for (int to = step(from, WAYS[w][0], WAYS[w][1]); to >= 0; to = step(to, WAYS[w][0], WAYS[w][1])) {
        if (c->at[to] * c->turn <= 0)
          add(c, out, &n, from, to, loud);
        if (c->at[to] || what == N || what == K)
          break;
      }
    if (what != K || loud)
      continue;
    const int rights = c->turn > 0 ? c->castle & 3 : c->castle >> 2;
    if (!rights || hit(c, from, -c->turn))
      continue;
    if ((rights & 1) && !c->at[from + 1] && !c->at[from + 2] && !hit(c, from + 1, -c->turn))
      add(c, out, &n, from, from + 2, false);
    if ((rights & 2) && !c->at[from - 1] && !c->at[from - 2] && !c->at[from - 3] && !hit(c, from - 1, -c->turn))
      add(c, out, &n, from, from - 2, false);
  }
  return n;
}

int obs_chess_moves(const ObsChess *c, ObsChessMove out[OBS_CHESS_MOVES]) { return moves(c, out, false); }

uint64_t obs_chess_count(const ObsChess *c, int depth) {
  ObsChessMove list[OBS_CHESS_MOVES];
  const int n = moves(c, list, false);
  if (depth <= 1)
    return depth < 1 ? 1 : (uint64_t)n;
  uint64_t all = 0;
  for (int i = 0; i < n; ++i) {
    const ObsChess next = obs_chess_play(c, list[i]);
    all += obs_chess_count(&next, depth - 1);
  }
  return all;
}

uint64_t obs_chess_key(const ObsChess *c) {
  uint64_t key = 14695981039346656037ull;
  for (int i = 0; i < 64; ++i)
    key = (key ^ (uint8_t)c->at[i]) * 1099511628211ull;
  key = (key ^ (uint8_t)c->turn) * 1099511628211ull;
  key = (key ^ c->castle) * 1099511628211ull;
  return (key ^ (uint8_t)c->passant) * 1099511628211ull;
}

/* Neither side has enough left to mate with. */
static bool bare(const ObsChess *c) {
  int light = 0;
  for (int i = 0; i < 64; ++i) {
    const int what = abs(c->at[i]);
    if (what == P || what == R || what == Q)
      return false;
    light += what == N || what == B;
  }
  return light < 2;
}

ObsChessEnd obs_chess_end(const ObsChess *c) {
  ObsChessMove list[OBS_CHESS_MOVES];
  if (!moves(c, list, false))
    return obs_chess_check(c) ? OBS_CHESS_MATE : OBS_CHESS_STALEMATE;
  return c->quiet >= 100 || bare(c) ? OBS_CHESS_DRAWN : OBS_CHESS_GOES_ON;
}

/// Opponent

#define MATE 30000

typedef struct {
  uint32_t left;
  bool out;
  const uint64_t *past;
  int past_count;
  const atomic_bool *stop;
  ObsChessMove best;
} Search;

static const int WORTH[7] = {0, 100, 320, 330, 500, 900, 0};

/* For whose turn it is. Pieces like the middle, pawns the far end, and the
 * king a corner for as long as there are queens about. */
static int judge(const ObsChess *c) {
  int sum = 0, heavy = 0, kings[2] = {0};
  for (int i = 0; i < 64; ++i) {
    const int what = c->at[i];
    if (!what)
      continue;
    const int side = what > 0 ? 1 : -1, kind = abs(what), file = i & 7, rank = side > 0 ? i >> 3 : 7 - (i >> 3);
    const int fx = file < 4 ? file : 7 - file, ry = rank < 4 ? rank : 7 - rank, middle = fx + ry;
    int v = WORTH[kind];
    switch (kind) {
    case P: v += rank * rank * 2 + (fx == 3 && rank >= 2 ? 12 + 4 * rank : 0) - (fx == 3 && rank == 1 ? 14 : 0); break;
    case N: v += 9 * middle - 28; break;
    case B: v += 6 * middle - 14 + (rank == 0 ? -8 : 0); break;
    case R: v += rank == 6 ? 18 : fx == 3 && rank == 0 ? 8 : 0; break;
    case Q: v += 2 * middle - 4; break;
    default: kings[side < 0] = i; break;
    }
    if (kind != P && kind != K)
      heavy += WORTH[kind];
    sum += side * v;
  }
  for (int k = 0; k < 2; ++k) {
    const int side = k ? -1 : 1, file = kings[k] & 7, rank = k ? 7 - (kings[k] >> 3) : kings[k] >> 3;
    const int fx = file < 4 ? file : 7 - file, ry = rank < 4 ? rank : 7 - rank;
    int v = 10 * (fx + ry);
    if (heavy > 2400) {
      v = -22 * rank - 9 * fx;
      for (int f = -1; f <= 1; ++f) {
        const int guard = step(kings[k], f, side);
        v += guard >= 0 && c->at[guard] == P * side ? 9 : 0;
      }
    }
    sum += side * v;
  }
  return sum * c->turn;
}

static int promise(const ObsChess *c, ObsChessMove m) {
  const int taken = obs_chess_taken(c, m);
  return (taken >= 0 ? 10 * WORTH[abs(c->at[taken])] - WORTH[abs(c->at[m.from])] / 10 + 1000 : 0) + 8 * WORTH[m.promote];
}

static void best_first(const ObsChess *c, ObsChessMove *list, int n, const ObsChessMove *first) {
  int worth[OBS_CHESS_MOVES];
  for (int i = 0; i < n; ++i) {
    int v = promise(c, list[i]);
    if (first && !memcmp(first, &list[i], sizeof(*first)))
      v = 1 << 28;
    const ObsChessMove m = list[i];
    int k = i;
    for (; k > 0 && worth[k - 1] < v; --k) {
      worth[k] = worth[k - 1];
      list[k] = list[k - 1];
    }
    worth[k] = v;
    list[k] = m;
  }
}

static bool spent(Search *s) {
  if (!s->left || (s->stop && !(s->left & 255) && atomic_load(s->stop)))
    s->out = true;
  else
    --s->left;
  return s->out;
}

/* Until nothing more can be taken. */
static int calm(Search *s, const ObsChess *c, int low, int high, int deep) {
  if (spent(s))
    return 0;
  const int now = judge(c);
  if (now >= high || deep > 8)
    return now;
  if (now > low)
    low = now;
  ObsChessMove list[OBS_CHESS_MOVES];
  const int n = moves(c, list, true);
  best_first(c, list, n, NULL);
  for (int i = 0; i < n; ++i) {
    const ObsChess next = obs_chess_play(c, list[i]);
    const int v = -calm(s, &next, -high, -low, deep + 1);
    if (s->out)
      return 0;
    if (v >= high)
      return v;
    if (v > low)
      low = v;
  }
  return low;
}

static int look(Search *s, const ObsChess *c, int depth, int ply, int low, int high) {
  if (spent(s))
    return 0;
  if (ply) {
    if (c->quiet >= 100 || bare(c))
      return 0;
    const uint64_t key = c->quiet > 1 ? obs_chess_key(c) : 0;
    for (int i = 0; key && i < s->past_count; ++i)
      if (s->past[i] == key)
        return 0;
  }
  const bool check = obs_chess_check(c);
  if (check && ply < 24)
    ++depth;
  if (depth <= 0)
    return calm(s, c, low, high, 0);
  ObsChessMove list[OBS_CHESS_MOVES];
  const int n = moves(c, list, false);
  if (!n)
    return check ? ply - MATE : 0;
  best_first(c, list, n, ply ? NULL : &s->best);
  int best = -MATE;
  for (int i = 0; i < n; ++i) {
    const ObsChess next = obs_chess_play(c, list[i]);
    const int v = -look(s, &next, depth - 1, ply + 1, -high, -(best > low ? best : low));
    if (s->out)
      return best;
    if (v > best) {
      best = v;
      if (!ply)
        s->best = list[i];
      if (v >= high)
        break;
    }
  }
  return best;
}

ObsChessMove obs_chess_think(const ObsChess *c, uint32_t nodes, const uint64_t *past, int count,
                             const atomic_bool *stop) {
  ObsChessMove list[OBS_CHESS_MOVES];
  const int n = moves(c, list, false);
  Search s = {.left = nodes, .past = past, .past_count = count, .stop = stop};
  if (!n)
    return s.best;
  best_first(c, list, n, NULL);
  s.best = list[0];
  for (int depth = 1; depth < 32 && !s.out && n > 1; ++depth) {
    const int v = look(&s, c, depth, 0, -MATE - 1, MATE + 1);
    if (abs(v) > MATE - 64 && !s.out)
      break; /* it is decided */
  }
  return s.best;
}
