/// look — what is done to the finished picture: film, paper, screens and other eyes
#include "look.h"
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/// All of them

#define FILM "Film curves"
#define PHOTO "Photographs"
#define CINEMA "Cinema"
#define DRAWN "Drawn by hand"
#define SCREEN "Old screens"
#define EYES "Other eyes"
#define OWN "Your own"
#define EVEN {0.30f, 0.59f, 0.11f}

static ObsLookInfo LOOKS[] = {
    {'1', FILM, "ACES", "Deep and punchy: bright colours burn out late", OBS_FILM_ACES, {0}},
    {'2', FILM, "AgX", "Soft: bright colours turn white, as on film", OBS_FILM_AGX, {0}},
    {'3', FILM, "Neutral", "Colours stay what they are; only highlights bend", OBS_FILM_NEUTRAL, {0}},
    {'4', FILM, "Filmic", "A long shoulder and a gentle toe", OBS_FILM_FILMIC, {0}},
    {'5', FILM, "Reinhard", "Everything fits, nothing shines", OBS_FILM_REINHARD, {0}},
    {'6', FILM, "Plain", "No curve at all: what is too bright is cut", OBS_FILM_PLAIN, {0}},

    {'g', PHOTO, "Golden", "The last hour of the day", OBS_FILM_AGX,
     {.exposure = 0.15f, .contrast = 0.08f, .saturation = 0.12f, .warmth = 0.55f, .toning = 0.45f, .dark = {0.50f, 0.44f, 0.56f}, .bright = {0.60f, 0.51f, 0.38f}, .bloom = 0.05f, .vignette = 0.35f}},
    {'s', PHOTO, "Slide", "Slide film: rich reds, blacks like ink", OBS_FILM_ACES,
     {.contrast = 0.28f, .saturation = 0.38f, .warmth = 0.16f, .tint = 0.05f, .vignette = 0.30f, .grain = 0.010f}},
    {'f', PHOTO, "Faded", "A print that hung in the sun for years", OBS_FILM_OWN,
     {.exposure = 0.2f, .contrast = -0.20f, .saturation = -0.32f, .lift = 0.075f, .warmth = 0.22f, .toning = 0.35f, .dark = {0.44f, 0.51f, 0.55f}, .bright = {0.57f, 0.51f, 0.42f}, .grain = 0.016f}},
    {'b', PHOTO, "Bleach", "Silver left in the film: hard, and half without colour", OBS_FILM_ACES,
     {.contrast = 0.45f, .saturation = -0.58f, .grain = 0.020f, .vignette = 0.35f}},
    {'x', PHOTO, "Crossed", "Developed in the wrong bath: green shadows, yellow light", OBS_FILM_ACES,
     {.contrast = 0.32f, .saturation = 0.22f, .toning = 0.75f, .dark = {0.36f, 0.54f, 0.56f}, .bright = {0.56f, 0.55f, 0.37f}, .vignette = 0.35f}},
    {'v', PHOTO, "Silver", "Black and white, every grey there is", OBS_FILM_AGX,
     {.contrast = 0.12f, .mono = 1, .weights = EVEN, .grain = 0.010f, .vignette = 0.20f}},
    {'e', PHOTO, "Sepia", "A hundred years in an album", OBS_FILM_AGX,
     {.contrast = 0.05f, .lift = 0.04f, .mono = 1, .weights = EVEN, .toning = 0.95f, .dark = {0.60f, 0.48f, 0.36f}, .bright = {0.56f, 0.50f, 0.40f}, .grain = 0.022f, .vignette = 0.75f, .bloom = 0.04f}},
    {'i', PHOTO, "Infrared", "Leaves are white and the sky is black", OBS_FILM_AGX,
     {.contrast = 0.25f, .mono = 1, .weights = {0.10f, 1.75f, -0.95f}, .bloom = 0.10f, .grain = 0.018f, .vignette = 0.25f}},

    {'t', CINEMA, "Teal", "Teal shadows, orange light, and black bars", OBS_FILM_AGX,
     {.contrast = 0.14f, .saturation = 0.04f, .toning = 0.70f, .dark = {0.40f, 0.51f, 0.57f}, .bright = {0.55f, 0.495f, 0.44f}, .vignette = 0.30f, .bars = 1}},
    {'n', CINEMA, "Noir", "Hard light, long shadows, no colour", OBS_FILM_ACES,
     {.exposure = -0.15f, .contrast = 0.55f, .mono = 1, .weights = {0.48f, 0.42f, 0.10f}, .grain = 0.026f, .vignette = 0.90f, .bloom = 0.04f}},
    {'m', CINEMA, "Moonlight", "Night, shot by day", OBS_FILM_AGX,
     {.exposure = -1.5f, .contrast = 0.12f, .saturation = -0.52f, .warmth = -0.62f, .toning = 0.55f, .dark = {0.38f, 0.48f, 0.66f}, .bright = {0.45f, 0.51f, 0.57f}, .bloom = 0.06f, .vignette = 0.60f}},
    {'d', CINEMA, "Dream", "Breath on the lens, and pastel light", OBS_FILM_AGX,
     {.exposure = 0.75f, .contrast = -0.15f, .saturation = 0.14f, .lift = 0.045f, .tint = 0.10f, .toning = 0.45f, .dark = {0.52f, 0.47f, 0.58f}, .bright = {0.55f, 0.49f, 0.50f}, .bloom = 0.34f, .fringe = 0.25f, .vignette = 0.15f}},
    {'S', CINEMA, "Silent", "Hand cranked: it flickers, and it rains scratches", OBS_FILM_ACES,
     {.contrast = 0.30f, .lift = 0.03f, .mono = 1, .weights = {0.10f, 0.55f, 0.35f}, .toning = 0.5f, .dark = {0.54f, 0.49f, 0.43f}, .bright = {0.52f, 0.50f, 0.45f}, .grain = 0.045f, .vignette = 1.2f, .flicker = 1, .bloom = 0.05f}},

    {'c', DRAWN, "Comic", "Ink, flat colour and printed dots", OBS_FILM_ACES,
     {.exposure = 0.35f, .contrast = 0.12f, .saturation = 0.55f, .lines = 1, .ink = {0.02f, 0.02f, 0.04f}, .paper = {0.96f, 0.92f, 0.82f}, .flat = 1, .dots = 0.75f}},
    {'l', DRAWN, "Line", "Nothing but ink on paper", OBS_FILM_OWN,
     {.exposure = 0.3f, .lines = 1, .ink = {0.05f, 0.05f, 0.08f}, .sheet = 0.90f, .paper = {0.90f, 0.87f, 0.79f}}},
    {'h', DRAWN, "Hatching", "Pencil: the darker, the more strokes", OBS_FILM_AGX,
     {.exposure = 0.2f, .contrast = 0.1f, .lines = 0.8f, .ink = {0.10f, 0.10f, 0.12f}, .sheet = 1, .paper = {0.88f, 0.87f, 0.84f}, .hatch = 1}},
    {'u', DRAWN, "Blueprint", "White lines on Prussian blue", OBS_FILM_OWN,
     {.lines = 1, .ink = {0.75f, 0.87f, 1.0f}, .sheet = 0.93f, .paper = {0.012f, 0.065f, 0.235f}, .grain = 0.010f}},
    {'o', DRAWN, "Oil", "Thick strokes of a wide brush", OBS_FILM_AGX,
     {.contrast = 0.12f, .saturation = 0.32f, .warmth = 0.12f, .paint = 1, .vignette = 0.20f}},
    {'w', DRAWN, "Watercolour", "Thin paint that lets the paper shine", OBS_FILM_AGX,
     {.exposure = 0.75f, .contrast = -0.10f, .saturation = 0.15f, .paint = 1, .lines = 0.35f, .ink = {0.16f, 0.15f, 0.22f}, .sheet = 0.22f, .paper = {0.95f, 0.93f, 0.88f}, .grain = 0.012f}},

    {'r', SCREEN, "Tube", "A round glass, three phosphors and scan lines", OBS_FILM_ACES,
     {.exposure = 0.55f, .contrast = 0.30f, .saturation = 0.40f, .bulge = 0.09f, .scan = 1, .fringe = 0.35f, .bloom = 0.09f, .vignette = 0.45f, .flicker = 0.12f}},
    {'C', SCREEN, "Cassette", "Copied from a copy: colours run, lines tear", OBS_FILM_ACES,
     {.contrast = -0.06f, .saturation = 0.24f, .lift = 0.045f, .tint = 0.08f, .tape = 1, .scan = 0.22f, .fringe = 0.5f, .grain = 0.030f, .bloom = 0.05f}},
    {'8', SCREEN, "Eight bit", "Large pixels, few colours", OBS_FILM_ACES,
     {.exposure = 0.2f, .contrast = 0.12f, .saturation = 0.45f, .pixel = 5, .flat = 1}},
    {'G', SCREEN, "Pocket", "Four greens, and a battery that lasts", OBS_FILM_AGX,
     {.exposure = 0.7f, .contrast = 0.45f, .pixel = 5, .ramp = 1, .steps = 1, .stops = {{0.005f, 0.040f, 0.008f}, {0.022f, 0.120f, 0.030f}, {0.130f, 0.300f, 0.030f}, {0.330f, 0.500f, 0.020f}, {0.480f, 0.640f, 0.040f}}}},
    {'A', SCREEN, "Amber", "The terminal in the basement", OBS_FILM_AGX,
     {.contrast = 0.30f, .bulge = 0.05f, .scan = 0.8f, .bloom = 0.12f, .ramp = 1, .stops = {{0.004f, 0.001f, 0}, {0.10f, 0.028f, 0.001f}, {0.42f, 0.135f, 0.004f}, {0.90f, 0.36f, 0.02f}, {1.0f, 0.72f, 0.25f}}, .vignette = 0.5f}},

    {'N', EYES, "Night eye", "The last light there is, a thousand times over", OBS_FILM_AGX,
     {.exposure = 0.9f, .contrast = 0.15f, .ramp = 1, .stops = {{0, 0.010f, 0.002f}, {0.004f, 0.10f, 0.020f}, {0.02f, 0.36f, 0.06f}, {0.12f, 0.78f, 0.18f}, {0.70f, 1.0f, 0.62f}}, .grain = 0.055f, .vignette = 1.6f, .bloom = 0.14f, .scan = 0.18f}},
    {'H', EYES, "Heat", "Bright is hot", OBS_FILM_AGX,
     {.contrast = 0.2f, .ramp = 1, .stops = {{0.002f, 0.001f, 0.05f}, {0.17f, 0.005f, 0.35f}, {0.78f, 0.06f, 0.13f}, {1.0f, 0.48f, 0.01f}, {1.0f, 0.97f, 0.62f}}, .bloom = 0.05f}},
    {'U', EYES, "Bee", "Petals and glass in light we cannot see", OBS_FILM_AGX,
     {.contrast = 0.2f, .mono = 0.8f, .weights = {-0.35f, 0.25f, 1.25f}, .ramp = 0.8f, .stops = {{0.008f, 0.004f, 0.05f}, {0.07f, 0.02f, 0.27f}, {0.30f, 0.05f, 0.62f}, {0.85f, 0.28f, 0.80f}, {1.0f, 0.92f, 0.85f}}, .bloom = 0.09f}},
    {'D', EYES, "Deep", "From thirty metres down", OBS_FILM_AGX,
     {.exposure = -0.35f, .contrast = 0.05f, .saturation = -0.15f, .warmth = -0.85f, .tint = -0.32f, .toning = 0.6f, .dark = {0.28f, 0.50f, 0.66f}, .bright = {0.40f, 0.55f, 0.55f}, .bloom = 0.18f, .vignette = 0.9f, .fringe = 0.2f}},

    {'7', OWN, "First", "Change anything below, then keep it here", OBS_FILM_OWN, {0}},
    {'9', OWN, "Second", "Change anything below, then keep it here", OBS_FILM_OWN, {0}},
    {'0', OWN, "Third", "Change anything below, then keep it here", OBS_FILM_OWN, {0}},
};
#define COUNT ((int)(sizeof(LOOKS) / sizeof(LOOKS[0])))
_Static_assert(COUNT <= OBS_LOOK_MOST && COUNT <= OBS_LOOK_COLUMNS * OBS_LOOK_ROWS, "every look has a small picture");

int obs_look_count(void) { return COUNT; }
const ObsLookInfo *obs_look_info(int index) { return index >= 0 && index < COUNT ? &LOOKS[index] : NULL; }
int obs_look_of_key(char key) {
  for (int i = 0; key && i < COUNT; ++i)
    if (LOOKS[i].key == key)
      return i;
  return -1;
}

/// The one that is on

ObsLook obsLook;
static struct {
  int current, last;
  ObsLook now;
  ObsFilm film[2];
  float part;
  bool any, own[OBS_LOOK_OWN];
  uint64_t wanted, painted;
  int turn;
} l = {.current = -1, .last = -1, .film = {OBS_FILM_OWN, OBS_FILM_OWN}, .part = 1.0f};

int obs_look_current(void) { return l.current; }
void obs_look_show(int index) {
  if (index >= COUNT || index < -1 || index == l.current)
    return;
  const ObsLookInfo *info = obs_look_info(index);
  if (l.current >= 0)
    l.last = l.current;
  l.current = index;
  obsLook = info ? info->look : (ObsLook){0};
  if (l.part > 0.5f)
    l.film[0] = l.film[1];
  l.film[1] = info ? info->film : OBS_FILM_OWN;
  l.part = 0.0f;
}
void obs_look_toggle(int index) { obs_look_show(index == l.current ? -1 : index); }
void obs_look_step_by(int way) {
  const int all = COUNT + 1;
  obs_look_show(((l.current + 1 + way) % all + all) % all - 1);
}
void obs_look_again(void) { obs_look_show(l.current >= 0 ? -1 : l.last >= 0 ? l.last : obs_look_of_key('g')); }

/* Colours that only count as much as something else does. */
static const struct { size_t how_much, first, count; } COLORS[] = {
#define AT(field) (offsetof(ObsLook, field) / sizeof(float))
    {AT(mono), AT(weights), 3}, {AT(toning), AT(dark), 6}, {AT(lines), AT(ink), 3}, {AT(sheet), AT(paper), 3}, {AT(ramp), AT(stops), 15}};

void obs_look_step(float dt) {
  static bool asked;
  if (!asked) { /* for pictures of it */
    asked = true;
    const char *key = getenv("OBSIDIAN_LOOK");
    if (key && *key)
      obs_look_show(obs_look_of_key(*key));
  }
  const float near = 1.0f - expf(-fminf(fmaxf(dt, 0.0f), 0.1f) * 6.5f);
  float *now = (float *)&l.now;
  const float *want = (const float *)&obsLook;
  bool moves[OBS_LOOK_FLOATS];
  memset(moves, true, sizeof(moves));
  for (size_t c = 0; c < sizeof(COLORS) / sizeof(COLORS[0]); ++c)
    for (size_t i = COLORS[c].first; i < COLORS[c].first + COLORS[c].count; ++i) {
      if (want[COLORS[c].how_much] == 0.0f)
        moves[i] = false; /* fades in the colour it has */
      else if (now[COLORS[c].how_much] < 0.02f)
        now[i] = want[i];
    }
  l.any = false;
  for (size_t i = 0; i < OBS_LOOK_FLOATS; ++i) {
    if (moves[i])
      now[i] = fabsf(want[i] - now[i]) < 1e-3f * (0.02f + fabsf(want[i])) ? want[i] : now[i] + (want[i] - now[i]) * near;
    if (moves[i] && now[i] != 0.0f)
      l.any = true;
  }
  l.part = fminf(l.part + dt / 0.45f, 1.0f);
}
bool obs_look_now(ObsLook *look, ObsFilm film[2], float *part) {
  *look = l.now;
  film[0] = l.film[0];
  film[1] = l.film[1];
  *part = l.part * l.part * (3.0f - 2.0f * l.part);
  return l.any || l.film[1] != OBS_FILM_OWN || (l.part < 1.0f && l.film[0] != OBS_FILM_OWN);
}

/// Your own

static int own_index(int slot) { return slot >= 0 && slot < OBS_LOOK_OWN ? COUNT - OBS_LOOK_OWN + slot : -1; }
bool obs_look_own(int slot) { return own_index(slot) >= 0 && l.own[slot]; }
bool obs_look_keep(int slot) {
  const int index = own_index(slot);
  if (index < 0)
    return false;
  LOOKS[index].look = obsLook;
  LOOKS[index].film = l.film[1];
  LOOKS[index].note = "Kept by you";
  l.own[slot] = true;
  l.painted &= ~((uint64_t)1 << index);
  obs_look_show(index);
  return true;
}

/* A line each: the slot, how many numbers follow, the film, and the numbers. */
bool obs_look_save(const char *path) {
  char next[1024];
  if (!path || snprintf(next, sizeof(next), "%s.new", path) >= (int)sizeof(next))
    return false;
  for (char *slash = next + 1; (slash = strchr(slash, '/')); ++slash) {
    *slash = 0;
    const bool made = mkdir(next, 0755) == 0 || errno == EEXIST;
    *slash = '/';
    if (!made)
      return false;
  }
  FILE *f = fopen(next, "w");
  if (!f)
    return false;
  for (int s = 0; s < OBS_LOOK_OWN; ++s) {
    if (!l.own[s])
      continue;
    const ObsLookInfo *info = &LOOKS[own_index(s)];
    fprintf(f, "%d %zu %d", s, OBS_LOOK_FLOATS, info->film);
    for (size_t i = 0; i < OBS_LOOK_FLOATS; ++i)
      fprintf(f, " %.6g", (double)((const float *)&info->look)[i]);
    fputc('\n', f);
  }
  const bool ok = !ferror(f);
  if (fclose(f) != 0 || !ok || rename(next, path) != 0) {
    (void)remove(next);
    return false;
  }
  return true;
}
bool obs_look_load(const char *path) {
  FILE *f = path ? fopen(path, "r") : NULL;
  if (!f)
    return false;
  int slot, film;
  size_t count;
  bool ok = true;
  while (ok && fscanf(f, "%d %zu %d", &slot, &count, &film) == 3) {
    const int index = own_index(slot);
    ok = index >= 0 && count == OBS_LOOK_FLOATS && film >= OBS_FILM_OWN && film < OBS_FILM_COUNT;
    ObsLook look = {0};
    for (size_t i = 0; ok && i < OBS_LOOK_FLOATS; ++i)
      ok = fscanf(f, "%f", &((float *)&look)[i]) == 1 && isfinite(((float *)&look)[i]);
    if (!ok)
      break;
    LOOKS[index].look = look;
    LOOKS[index].film = (ObsFilm)film;
    LOOKS[index].note = "Kept by you";
    l.own[slot] = true;
  }
  fclose(f);
  return ok;
}

/// Small pictures of all of them

void obs_look_want(int index) {
  if (index >= 0 && index < COUNT)
    l.wanted |= (uint64_t)1 << index;
}
int obs_look_next(int *painted) {
  const uint64_t fresh = l.wanted & ~l.painted;
  int found = -1;
  if (fresh)
    found = __builtin_ctzll(fresh);
  else if (*painted < 3)
    for (int i = 1; i <= COUNT && found < 0; ++i)
      if (l.wanted >> ((l.turn + i) % COUNT) & 1)
        found = (l.turn + i) % COUNT;
  if (found < 0) {
    l.wanted = 0;
    return -1;
  }
  if (!fresh)
    l.turn = found;
  l.painted |= (uint64_t)1 << found;
  l.wanted &= ~((uint64_t)1 << found);
  ++*painted;
  return found;
}
