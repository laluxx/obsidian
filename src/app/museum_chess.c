/// museum_chess — a board one can play on, and somebody on the other side
#include "museum_chess.h"
#include "chess.h"
#include "context.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_sound.h"
#include "vulkan_setup.h"

#include <float.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

/// State

#define FIELD 0.0625f  /* a square of the file's board, metres */
#define TOP 0.0185f
#define PIECES 36      /* the last four are queens in waiting */
#define PAST 600
#define BEADS 30
#define NOBODY (-1)

typedef struct {
  int kind, side; /* 0 for none */
  int32_t node;   /* of the file, or -1 for a mesh of our own */
  size_t mesh;
  mat4 stands;    /* as it was modelled, turned but not placed */
  float at[3], from[3], to[3], tall;
  float t;        /* 0 .. 1 of its way; 1 at rest */
  bool loud;
} Piece;

typedef struct {
  ObsChess chess;
  int8_t on[64];       /* piece on each square, or NOBODY */
  int8_t out[PIECES];  /* place beside the board, or NOBODY while it plays */
  int8_t gone[2];      /* how many of each side are beside it */
  ObsChessMove last;
} Page;

static struct {
  bool ready;
  mat4 rest, now; /* from the file to the world: before and after turning */
  float turn, turned;
  Piece pieces[PIECES];
  Page pages[PAST];
  int page;
  uint64_t past[PAST];
  ObsChessMove can[OBS_CHESS_MOVES];
  int count;
  int side;     /* the visitor's; 0 watches */
  int level;
  int chosen, aimed, target; /* squares; the panel's button */
  size_t beads[BEADS];
  char sign[64], hint[64];
  ObsChessEnd end;
  float pause;

  pthread_t worker;
  bool working;
  atomic_bool done, stop;
  ObsChess think_of;
  uint32_t nodes;
  uint64_t think_past[PAST];
  int think_count;
  ObsChessMove thought;
} table;

static const char *const NAMES[7] = {"", "pawn", "knight", "bishop", "rook", "queen", "king"};
static const uint32_t EFFORT[3] = {120, 9000, 700000};

static Page *page(void) { return &table.pages[table.page]; }

/// The opponent

static void *think(void *unused) {
  (void)unused;
  table.thought = obs_chess_think(&table.think_of, table.nodes, table.think_past, table.think_count, &table.stop);
  atomic_store(&table.done, true);
  return NULL;
}
static void hush(void) {
  if (!table.working)
    return;
  atomic_store(&table.stop, true);
  pthread_join(table.worker, NULL);
  table.working = false;
}
static void ask(void) {
  table.think_of = page()->chess;
  table.nodes = EFFORT[table.level];
  table.think_count = table.page;
  memcpy(table.think_past, table.past, (size_t)table.page * sizeof(table.past[0]));
  atomic_store(&table.done, false);
  atomic_store(&table.stop, false);
  table.working = pthread_create(&table.worker, NULL, think, NULL) == 0;
}

/// Pieces on the table

/* White sits at the far end of the file's z; its a-file is at +x. */
static void middle_of(int square, float out[3]) {
  out[0] = (3.5f - (float)(square & 7)) * FIELD;
  out[1] = TOP;
  out[2] = ((float)(square >> 3) - 3.5f) * FIELD;
}
static void beside(int side, int place, float out[3]) {
  out[0] = (side > 0 ? 1.0f : -1.0f) * (0.279f + 0.048f * (float)(place / 8));
  out[1] = TOP;
  out[2] = (side > 0 ? 1.0f : -1.0f) * (0.215f - 0.0615f * (float)(place % 8));
}

static void show(const Piece *p) {
  mat4 m;
  glm_mat4_copy((vec4 *)p->stands, m);
  glm_vec3_copy((float *)p->at, m[3]);
  if (p->node >= 0)
    return; /* the file's own are written every frame */
  glm_mat4_mul(table.now, m, m);
  obs_build_move(p->mesh, m);
}

/* Sends every piece to where the page says it is. */
static void arrange(bool loud) {
  const Page *g = page();
  for (int i = 0; i < PIECES; ++i) {
    Piece *p = &table.pieces[i];
    if (!p->kind)
      continue;
    float to[3] = {0.0f, i < PIECES - 4 ? TOP : -0.40f, 0.0f}; /* or out of sight, in the table */
    if (g->out[i] >= 0)
      beside(p->side, g->out[i], to);
    else if (g->out[i] == -2)
      memcpy(to, (float[]){0.1f * (float)(i % 5) - 0.2f, -0.40f, 0.0f}, sizeof(to));
    for (int s = 0; s < 64; ++s)
      if (g->on[s] == i) {
        middle_of(s, to);
        to[1] += s == table.chosen ? 0.030f : 0.0f;
      }
    if (glm_vec3_distance(to, p->to) < 1.0e-5f)
      continue;
    memcpy(p->from, p->at, sizeof(p->from));
    memcpy(p->to, to, sizeof(p->to));
    p->t = 0.0f;
    p->loud = loud;
  }
}

static void knock(const Piece *p) {
  const ObsPbr marble = {.color = {0.5f, 0.5f, 0.5f}, .roughness = 0.3f};
  const ObsBody piece = {.matter = obs_matter_from_pbr(&marble, OBS_SURFACE_STONE),
                         .size = {0.05f, 0.08f + p->tall, 0.05f}, .damping = 40.0f};
  const ObsGround board = {{piece.matter, {0.5f, 0.03f, 0.5f}, 0.0f, 30.0f}, OBS_SURFACE_STONE};
  vec3 at;
  glm_mat4_mulv3(table.now, (float *)p->at, 1.0f, at);
  obs_museum_sound_hit(&board, &piece, 0.38f, at);
}

/// The game

static void settle(void) {
  Page *g = page();
  table.past[table.page] = obs_chess_key(&g->chess);
  table.count = obs_chess_moves(&g->chess, table.can);
  table.end = obs_chess_end(&g->chess);
  int seen = 0;
  for (int i = 0; i <= table.page; ++i)
    seen += table.past[i] == table.past[table.page];
  if (seen >= 3 && table.end == OBS_CHESS_GOES_ON)
    table.end = OBS_CHESS_DRAWN;
  table.pause = 0.9f;
}

static void begin(void) {
  hush();
  table.page = 0;
  table.chosen = NOBODY;
  Page *g = page();
  *g = (Page){.chess = OBS_CHESS_START};
  memset(g->on, NOBODY, sizeof(g->on));
  memset(g->out, NOBODY, sizeof(g->out));
  for (int s = 0; s < 64; ++s) {
    const int what = g->chess.at[s];
    for (int i = 0; what && i < PIECES - 4; ++i) {
      bool used = false;
      for (int k = 0; k < s; ++k)
        used |= g->on[k] == i;
      if (!used && table.pieces[i].kind * table.pieces[i].side == what) {
        g->on[s] = (int8_t)i;
        break;
      }
    }
  }
  settle();
}

static void play(ObsChessMove m) {
  if (table.page + 1 >= PAST)
    return;
  const Page *before = page();
  Page *g = &table.pages[table.page + 1];
  *g = *before;
  const int side = before->chess.turn, taken = obs_chess_taken(&before->chess, m);
  if (taken >= 0) {
    const int8_t out = g->on[taken];
    g->out[out] = g->gone[side > 0]++;
    g->on[taken] = NOBODY;
  }
  g->on[m.to] = g->on[m.from];
  g->on[m.from] = NOBODY;
  if (obs_chess_play(&before->chess, m).at[(m.from + m.to) / 2] == side * OBS_CHESS_ROOK &&
      before->chess.at[m.from] == side * OBS_CHESS_KING && (m.to - m.from == 2 || m.from - m.to == 2)) {
    const int rook = m.to > m.from ? m.to + 1 : m.to - 2;
    g->on[(m.from + m.to) / 2] = g->on[rook];
    g->on[rook] = NOBODY;
  }
  if (m.promote) /* the pawn goes under the table; a queen that waits, or it itself, stands there */
    for (int i = PIECES - 4; i < PIECES; ++i) {
      bool used = g->out[i] != NOBODY;
      for (int s = 0; s < 64; ++s)
        used |= g->on[s] == i;
      if (used || table.pieces[i].side != side)
        continue;
      g->out[g->on[m.to]] = -2;
      g->on[m.to] = (int8_t)i;
      break;
    }
  /* Which kind of piece one promotes to is not asked: it is a queen. */
  g->chess = obs_chess_play(&before->chess, m);
  g->last = m;
  ++table.page;
  table.chosen = NOBODY;
  settle();
  arrange(true);
}

static bool may_play(void) {
  return table.end == OBS_CHESS_GOES_ON && table.side == page()->chess.turn;
}
static const ObsChessMove *way_to(int from, int to) {
  for (int i = 0; i < table.count; ++i)
    if (table.can[i].from == from && table.can[i].to == to)
      return &table.can[i]; /* a queen comes first */
  return NULL;
}

void obs_chess_table_touch(int s) {
  if (!table.ready || s < 0 || s > 63 || !may_play())
    return;
  const ObsChessMove *m = table.chosen >= 0 ? way_to(table.chosen, s) : NULL;
  if (m) {
    play(*m);
    return;
  }
  const bool own = page()->chess.at[s] * table.side > 0;
  table.chosen = own && s != table.chosen ? s : NOBODY;
  arrange(true);
}
static void touch_aimed(int unused) {
  (void)unused;
  if (table.end != OBS_CHESS_GOES_ON)
    obs_chess_table_press(0);
  else
    obs_chess_table_touch(table.aimed);
}

void obs_chess_table_press(int what) {
  if (!table.ready)
    return;
  switch (what) {
  case 0: begin(); break;
  case 1:
    hush();
    if (table.page) {
      --table.page;
      if (table.page && page()->chess.turn != table.side)
        --table.page;
    }
    table.chosen = NOBODY;
    settle();
    break;
  case 2:
    hush();
    table.side = table.side ? -table.side : 1;
    table.turn = table.side < 0 ? GLM_PIf : 0.0f;
    table.chosen = NOBODY;
    break;
  case 6:
    hush();
    table.side = table.side ? 0 : 1;
    table.turn = 0.0f;
    table.chosen = NOBODY;
    if (table.end != OBS_CHESS_GOES_ON)
      begin();
    break;
  default: table.level = what - 3; break;
  }
  arrange(true);
}
bool obs_chess_table_lit(int what) {
  return what == 6 ? table.ready && !table.side : what >= 3 && what - 3 == table.level;
}

/// Looking at it

void obs_chess_table_aim(const float eye[3], const float aim[3]) {
  if (!table.ready)
    return;
  table.aimed = NOBODY;
  mat4 inside;
  glm_mat4_inv(table.now, inside);
  vec3 p, d, hit = {0, -100, 0};
  glm_mat4_mulv3(inside, (float *)eye, 1.0f, p);
  glm_mat4_mulv3(inside, (float *)aim, 0.0f, d);
  float best = 3.3f; /* arm's length and a bit: it is a table one leans over */
  for (int s = 0; s < 64; ++s) { /* what stands there first, for it hides squares */
    const int who = page()->on[s];
    if (who < 0)
      continue;
    const Piece *q = &table.pieces[who];
    const float x = p[0] - q->at[0], z = p[2] - q->at[2], flat = d[0] * d[0] + d[2] * d[2];
    const float t = flat > 1.0e-9f ? -(x * d[0] + z * d[2]) / flat : -1.0f;
    const float y = p[1] + t * d[1] - q->at[1];
    if (t <= 0.0f || t > best || hypotf(x + t * d[0], z + t * d[2]) > 0.021f || y < 0.0f || y > q->tall)
      continue;
    best = t;
    table.aimed = s;
    glm_vec3_copy((float *)p, hit);
    glm_vec3_muladds(d, t, hit);
  }
  const float t = d[1] < 0.0f ? (TOP - p[1]) / d[1] : -1.0f;
  if (t > 0.0f && t < best) {
    const float x = p[0] + t * d[0], z = p[2] + t * d[2];
    const int file = (int)floorf(4.0f - x / FIELD), rank = (int)floorf(z / FIELD + 4.0f);
    if (file >= 0 && file < 8 && rank >= 0 && rank < 8) {
      table.aimed = rank * 8 + file;
      glm_vec3_copy((vec3){x, TOP, z}, hit);
    }
  }
  /* With a piece in hand one looks past the others, at where it could go. */
  if (t > 0.0f && t < 3.3f && table.chosen >= 0) {
    const float x = p[0] + t * d[0], z = p[2] + t * d[2];
    const int file = (int)floorf(4.0f - x / FIELD), rank = (int)floorf(z / FIELD + 4.0f), s = rank * 8 + file;
    if (file >= 0 && file < 8 && rank >= 0 && rank < 8 && way_to(table.chosen, s) &&
        (table.aimed == NOBODY || !way_to(table.chosen, table.aimed))) {
      table.aimed = s;
      glm_vec3_copy((vec3){x, TOP, z}, hit);
    }
  }
  if (table.aimed != NOBODY)
    glm_mat4_mulv3(table.now, hit, 1.0f, hit);
  obs_panel_move(table.target, hit);
}

const char *obs_chess_table_hint(const ObsPanelButton *b) {
  if (!b || b->press != touch_aimed || table.aimed < 0)
    return NULL;
  const char name[3] = {(char)('a' + (table.aimed & 7)), (char)('1' + (table.aimed >> 3)), 0};
  const int what = page()->chess.at[table.aimed], kind = what < 0 ? -what : what;
  if (table.end != OBS_CHESS_GOES_ON)
    return "Play again";
  if (!table.side)
    return "It plays itself";
  if (!may_play())
    return "It is thinking";
  if (table.chosen >= 0 && way_to(table.chosen, table.aimed))
    snprintf(table.hint, sizeof(table.hint), kind ? "Take the %s on %s" : "%sTo %s", kind ? NAMES[kind] : "", name);
  else if (table.aimed == table.chosen)
    return "Put it back";
  else if (what * table.side > 0)
    snprintf(table.hint, sizeof(table.hint), "Your %s on %s", NAMES[kind], name);
  else
    snprintf(table.hint, sizeof(table.hint), "%s", name);
  return table.hint;
}

const char *obs_chess_table_sign(void) {
  const int turn = page()->chess.turn;
  const char *who = !table.side ? (turn > 0 ? "White" : "Black") : turn == table.side ? "You" : "The table";
  if (!table.ready)
    return "";
  switch (table.end) {
  case OBS_CHESS_MATE:
    return !table.side ? (turn > 0 ? "Black wins" : "White wins") : turn == table.side ? "Checkmate" : "Checkmate. You win";
  case OBS_CHESS_STALEMATE: return "Stalemate";
  case OBS_CHESS_DRAWN: return "A draw";
  default: break;
  }
  const bool check = obs_chess_check(&page()->chess);
  if (turn == table.side)
    return check ? "Check. Your move" : "Your move";
  snprintf(table.sign, sizeof(table.sign), "%s%s %s", check ? "Check. " : "", who, table.side ? "thinks" : "to move");
  return table.sign;
}

int obs_chess_table_piece(int s) { return table.ready && s >= 0 && s < 64 ? page()->chess.at[s] : 0; }
void obs_chess_table_square(int square, float at[3]) {
  float p[3];
  middle_of(square, p);
  glm_mat4_mulv3(table.now, p, 1.0f, at);
}
int obs_chess_table_moves(void) { return table.ready ? table.page : 0; }

/// Time

static void lay_beads(float dt) {
  static float clock;
  clock += dt;
  int n = 0;
  mat4 m;
  for (int i = 0; i < table.count && table.chosen >= 0 && n < BEADS - 1; ++i) {
    const ObsChessMove *way = &table.can[i];
    if (way->from != table.chosen || (way->promote && way->promote != OBS_CHESS_QUEEN))
      continue;
    const bool takes = obs_chess_taken(&page()->chess, *way) >= 0, near = way->to == table.aimed;
    const Piece *there = page()->on[way->to] >= 0 ? &table.pieces[page()->on[way->to]] : NULL;
    vec3 at;
    middle_of(way->to, at);
    at[1] += (there ? there->tall + 0.014f : 0.008f) + 0.002f * sinf(3.0f * clock + (float)i);
    glm_mat4_mulv3(table.now, at, 1.0f, at);
    glm_translate_make(m, at);
    glm_scale_uni(m, near ? 1.7f : 1.0f);
    obs_build_move(table.beads[n], m);
    obs_build_shine(table.beads[n++], takes ? (float[]){1.0f, 0.16f, 0.06f} : (float[]){1.0f, 0.70f, 0.25f}, near ? 9.0f : 4.0f);
  }
  if (table.page && n < BEADS) { /* where the last move came from */
    vec3 at;
    middle_of(page()->last.from, at);
    at[1] += 0.004f;
    glm_mat4_mulv3(table.now, at, 1.0f, at);
    glm_translate_make(m, at);
    glm_scale_uni(m, 0.7f);
    obs_build_move(table.beads[n], m);
    obs_build_shine(table.beads[n++], (float[]){0.25f, 0.55f, 1.0f}, 2.5f);
  }
  glm_translate_make(m, (vec3){table.now[3][0], table.now[3][1] - 0.3f, table.now[3][2]});
  for (; n < BEADS; ++n)
    obs_build_move(table.beads[n], m);
}

void obs_chess_table_update(GLTFInstance *board, float dt) {
  if (!table.ready || !board)
    return;
  const float before = table.turned;
  table.turned = obs_ease(table.turned, table.turn, 3.0f, dt);
  if (fabsf(table.turned - table.turn) < 0.0005f)
    table.turned = table.turn;
  glm_mat4_copy(table.rest, table.now);
  glm_rotate_y(table.now, table.turned, table.now);
  glm_mat4_copy(table.now, board->instance_transform);
  OmdlSceneGraph *graph = board->gltf_data;
  bool knocked = false; /* a board put back at once is a rattle, not a blow */
  for (int i = 0; i < PIECES; ++i) {
    Piece *p = &table.pieces[i];
    if (!p->kind)
      continue;
    if (p->t < 1.0f) {
      const float far = glm_vec3_distance(p->from, p->to);
      p->t = fminf(p->t + dt / (0.22f + 0.9f * fminf(far, 0.5f)), 1.0f);
      const float t = obs_smooth(0.0f, 1.0f, p->t), arc = far > 0.05f ? 0.05f + 0.16f * far : 0.0f;
      for (int a = 0; a < 3; ++a)
        p->at[a] = p->from[a] + (p->to[a] - p->from[a]) * t + (a == 1 ? arc * 4.0f * t * (1.0f - t) : 0.0f);
      if (p->t >= 1.0f && p->loud && !knocked && far > 0.02f && p->to[1] > 0.0f) {
        knock(p);
        knocked = true;
      }
    }
    if (p->node >= 0) {
      vec4 *m = graph->nodes[p->node].base_matrix;
      glm_mat4_copy(p->stands, m);
      glm_vec3_copy(p->at, m[3]);
    }
    if (p->node < 0 || before != table.turned)
      show(p);
  }
  lay_beads(dt);
  if (table.working) {
    if (atomic_load(&table.done) && (table.pause -= dt) <= 0.0f) {
      pthread_join(table.worker, NULL);
      table.working = false;
      play(table.thought);
    }
  } else if (table.end == OBS_CHESS_GOES_ON && page()->chess.turn != table.side) {
    ask();
  }
}

/// Opening

static size_t queen(const float color[3]) {
  static const float line[][2] = {{0, 0}, {0.0265f, 0}, {0.0265f, 0.006f}, {0.021f, 0.012f}, {0.021f, 0.018f},
                                  {0.012f, 0.032f}, {0.0085f, 0.065f}, {0.0095f, 0.082f}, {0.0165f, 0.088f},
                                  {0.0165f, 0.092f}, {0.0100f, 0.097f}, {0.0150f, 0.118f}, {0.0120f, 0.120f},
                                  {0.0060f, 0.121f}, {0.0060f, 0.128f}, {0.0035f, 0.134f}, {0, 0.136f}};
  const size_t mesh = obs_build_lathe(line, sizeof(line) / sizeof(line[0]), 32);
  if (mesh != SIZE_MAX) {
    glm_vec3_copy((float *)color, scene->meshes.items[mesh].baseColorFactor);
    scene->meshes.items[mesh].roughnessFactor = 0.25f;
  }
  return mesh;
}

bool obs_chess_table_open(GLTFInstance *board, mat4 rest) {
  static const struct { const char *word; int kind; float tall; } kinds[] = {
      {"Pawn_Body", OBS_CHESS_PAWN, 0.081f}, {"Knight", OBS_CHESS_KNIGHT, 0.100f}, {"Bishop", OBS_CHESS_BISHOP, 0.124f},
      {"Castle", OBS_CHESS_ROOK, 0.097f},    {"Queen", OBS_CHESS_QUEEN, 0.136f},   {"King", OBS_CHESS_KING, 0.152f}};
  memset(&table, 0, sizeof(table));
  OmdlSceneGraph *graph = board ? board->gltf_data : NULL;
  int found = 0;
  for (uint32_t n = 0; graph && n < graph->node_count; ++n)
    for (int k = 0; k < 6; ++k) {
      const char *name = graph->nodes[n].name, *mark = strrchr(name, '_');
      if (strncmp(name, kinds[k].word, strlen(kinds[k].word)) || !mark || found >= PIECES - 4)
        continue;
      Piece *p = &table.pieces[found++];
      *p = (Piece){.kind = kinds[k].kind, .side = mark[1] == 'W' ? 1 : -1, .node = (int32_t)n, .mesh = SIZE_MAX,
                   .tall = kinds[k].tall, .t = 1.0f};
      glm_mat4_copy(graph->nodes[n].base_matrix, p->stands);
      glm_vec3_copy(p->stands[3], p->at);
      glm_vec3_copy(p->at, p->to);
    }
  if (found != PIECES - 4) {
    fprintf(stderr, "[Museum] the chessboard has %d pieces\n", found);
    return false;
  }
  for (int i = 0; i < 4; ++i) {
    Piece *p = &table.pieces[PIECES - 4 + i];
    *p = (Piece){.kind = OBS_CHESS_QUEEN, .side = i < 2 ? 1 : -1, .node = -1, .tall = 0.136f, .t = 1.0f,
                 .at = {0, -0.4f, 0}, .to = {0, -0.4f, 0}};
    p->mesh = queen(i < 2 ? (float[]){0.62f, 0.55f, 0.46f} : (float[]){0.012f, 0.030f, 0.026f});
    glm_mat4_identity(p->stands);
  }
  glm_mat4_copy(rest, table.rest);
  glm_mat4_copy(rest, table.now);
  for (int i = 0; i < BEADS; ++i)
    table.beads[i] = obs_build_glow(obs_build_ball((float[]){rest[3][0], rest[3][1] - 0.3f, rest[3][2]}, 0.011f,
                                                   (float[]){0.1f, 0.1f, 0.1f}, 0.5f), (float[]){1, 0.7f, 0.25f}, 4.0f);
  table.side = 1;
  table.level = 1;
  table.target = obs_panel_count();
  (void)obs_panel_add_target((float[]){0, -100, 0}, 0.10f, &(ObsPanelButton){"Chess", touch_aimed, NULL, 0});
  begin();
  for (int i = 0; i < PIECES - 4; ++i) { /* it opens set up, not flying */
    Piece *p = &table.pieces[i];
    arrange(false);
    memcpy(p->at, p->to, sizeof(p->at));
    p->t = 1.0f;
  }
  table.ready = true;
  return true;
}

void obs_chess_table_close(void) {
  hush();
  memset(&table, 0, sizeof(table));
}

void obs_chess_table_link(ObsMeshLinks *links) {
  if (!table.ready)
    return;
  for (int i = 0; i < BEADS; ++i)
    (void)obs_mesh_links_add(links, scene, &table.beads[i]);
  for (int i = PIECES - 4; i < PIECES; ++i)
    (void)obs_mesh_links_add(links, scene, &table.pieces[i].mesh);
}
