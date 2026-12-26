/// museum_ambience — what is heard where nobody does anything
#include "museum_ambience.h"
#include "museum_kit.h"
#include "museum_rooms.h"
#include "museum_sound.h"

#include <math.h>
#include <string.h>

/// The places

typedef enum { ALWAYS, BY_DAY, AT_NIGHT, IN_RAIN } When;
typedef struct {
  ObsMuseumCall call;
  float from, till;      /* seconds between two of them */
  float near, far, rise; /* metres away, and up to how high */
  float gain, hz;        /* 0 where it has no pitch to choose */
  When when;
} Call;
#define CALLS 5
typedef struct {
  const char *name;
  ObsAirTone air;
  float shore, crickets; /* loops that belong to it wherever it is played */
  Call calls[CALLS];
} Place;

#define BIRD OBS_CALL_BIRD
#define OWL OBS_CALL_OWL
#define GULL OBS_CALL_GULL
#define BELL OBS_CALL_BELL
#define GROAN OBS_CALL_GROAN
#define CREAK OBS_CALL_CREAK
#define THUNDER OBS_CALL_THUNDER
#define SHIMMER OBS_CALL_SHIMMER
#define DROP OBS_CALL_DROP
#define TAP OBS_CALL_TAP
#define STRING OBS_CALL_STRING

/* D is home. The halls stand on its fifth, the baths lean a half step beside
 * it, the town lifts it to a major ninth, and the dark hangs over it without
 * ever coming down. */
static const Place PLACES[OBS_AMBIENCE_COUNT] = {
    [OBS_AMBIENCE_MEADOW] = {"The meadow", {{0}, 0.0f, 0.30f, 0.42f, 5.0f}, 0, 0.22f,
        {{BIRD, 1.6f, 8.0f, 9.0f, 20.0f, 6.0f, 1.1f, 0, BY_DAY}, {BIRD, 5.0f, 16.0f, 16.0f, 34.0f, 9.0f, 1.0f, 0, BY_DAY},
         {OWL, 16.0f, 44.0f, 22.0f, 45.0f, 9.0f, 0.65f, 0, AT_NIGHT}, {THUNDER, 14.0f, 38.0f, 60.0f, 120.0f, 40.0f, 0.9f, 0, IN_RAIN}}},
    [OBS_AMBIENCE_HALLS] = {"The halls", {{73.42f, 110.0f, 146.83f, 220.0f}, 0.20f, 0.09f, 0.10f, 3.0f}, 0, 0,
        {{CREAK, 24.0f, 70.0f, 6.0f, 12.0f, 4.0f, 0.16f, 0, ALWAYS}, {THUNDER, 20.0f, 50.0f, 70.0f, 120.0f, 40.0f, 0.8f, 0, IN_RAIN}}},
    [OBS_AMBIENCE_BREAKING] = {"The breaking room", {{55.0f, 82.41f, 87.31f, 110.0f, 164.81f}, 0.30f, 0.10f, 0.16f, 2.5f}, 0, 0,
        {{TAP, 7.0f, 22.0f, 4.0f, 10.0f, 1.5f, 0.20f, 0, ALWAYS}, {SHIMMER, 18.0f, 45.0f, 4.0f, 9.0f, 2.0f, 0.10f, 1318.5f, ALWAYS},
         {THUNDER, 20.0f, 50.0f, 70.0f, 120.0f, 40.0f, 0.8f, 0, IN_RAIN}}},
    [OBS_AMBIENCE_LIQUIDS] = {"Four liquids", {{49.0f, 73.42f, 77.78f, 98.0f, 146.83f}, 0.42f, 0.16f, 0.06f, 3.5f}, 0, 0,
        {{GROAN, 17.0f, 40.0f, 5.0f, 10.0f, 1.0f, 0.24f, 62.0f, ALWAYS}, {DROP, 6.0f, 17.0f, 2.5f, 5.0f, 0.5f, 0.5f, 0, ALWAYS}}},
    [OBS_AMBIENCE_MUSIC] = {"The music room", {{73.42f, 110.0f, 146.83f, 220.0f, 293.66f, 369.99f}, 0.26f, 0.12f, 0.22f, 3.0f}, 0, 0,
        {{STRING, 14.0f, 34.0f, 4.0f, 7.0f, 2.0f, 0.10f, 293.66f, ALWAYS}}},
    [OBS_AMBIENCE_PLANETS] = {"The planetarium", {{55.0f, 82.41f, 123.47f, 164.81f, 246.94f, 369.99f}, 0.52f, 0.05f, 0.08f, 2.0f}, 0, 0,
        {{SHIMMER, 5.0f, 15.0f, 3.5f, 5.0f, 3.5f, 0.15f, 987.8f, ALWAYS}, {SHIMMER, 17.0f, 40.0f, 3.5f, 5.0f, 3.5f, 0.12f, 1975.5f, ALWAYS}}},
    [OBS_AMBIENCE_STUDY] = {"The study", {{73.42f, 87.31f, 110.0f, 146.83f, 174.61f}, 0.16f, 0.07f, 0.12f, 3.0f}, 0, 0,
        {{CREAK, 15.0f, 40.0f, 2.5f, 4.5f, 1.8f, 0.22f, 0, ALWAYS}, {THUNDER, 20.0f, 50.0f, 60.0f, 100.0f, 40.0f, 0.8f, 0, IN_RAIN},
         {OWL, 40.0f, 90.0f, 15.0f, 26.0f, 5.0f, 0.5f, 0, AT_NIGHT}}},
    [OBS_AMBIENCE_LISTENING] = {"The listening room", {{0}, 0.0f, 0.02f, 0.05f, 3.0f}, 0, 0, {{0}}},
    [OBS_AMBIENCE_TERRACE] = {"The roof", {{146.83f, 220.0f, 293.66f}, 0.10f, 0.10f, 0.42f, 3.0f}, 0, 0,
        {{BIRD, 3.0f, 12.0f, 14.0f, 30.0f, 2.0f, 0.55f, 0, BY_DAY}, {BELL, 45.0f, 110.0f, 150.0f, 200.0f, 8.0f, 6.0f, 293.66f, ALWAYS},
         {OWL, 16.0f, 40.0f, 16.0f, 34.0f, 4.0f, 0.65f, 0, AT_NIGHT}, {THUNDER, 14.0f, 36.0f, 50.0f, 100.0f, 40.0f, 1.0f, 0, IN_RAIN}}},
    [OBS_AMBIENCE_WORKSHOP] = {"The workshop", {{65.41f, 98.0f, 130.81f, 196.0f}, 0.20f, 0.16f, 0.20f, 3.0f}, 0, 0,
        {{TAP, 8.0f, 26.0f, 3.0f, 8.0f, 2.0f, 0.32f, 0, ALWAYS}, {GROAN, 30.0f, 80.0f, 8.0f, 14.0f, 4.0f, 0.18f, 96.0f, ALWAYS}}},

    [OBS_AMBIENCE_NAVE] = {"The nave", {{36.71f, 73.42f, 110.0f, 164.81f, 220.0f, 329.63f}, 0.40f, 0.16f, 0.20f, 2.0f}, 0, 0,
        {{SHIMMER, 14.0f, 36.0f, 9.0f, 15.0f, 9.0f, 0.13f, 587.33f, ALWAYS}, {GROAN, 40.0f, 95.0f, 12.0f, 15.0f, 11.0f, 0.22f, 55.0f, ALWAYS},
         {BIRD, 9.0f, 28.0f, 24.0f, 40.0f, 10.0f, 0.5f, 0, BY_DAY}, {THUNDER, 16.0f, 40.0f, 60.0f, 110.0f, 40.0f, 0.9f, 0, IN_RAIN},
         {OWL, 30.0f, 70.0f, 24.0f, 40.0f, 10.0f, 0.5f, 0, AT_NIGHT}}},

    [OBS_AMBIENCE_BATHS] = {"The baths", {{69.30f, 103.83f, 110.0f, 138.59f, 207.65f}, 0.40f, 0.22f, 0.13f, 2.6f}, 0, 0,
        {{TAP, 6.0f, 21.0f, 8.0f, 20.0f, 2.0f, 0.55f, 0, ALWAYS}, {GROAN, 15.0f, 42.0f, 14.0f, 26.0f, 3.0f, 0.55f, 78.0f, ALWAYS},
         {DROP, 3.0f, 10.0f, 3.0f, 10.0f, 0.0f, 0.7f, 0, ALWAYS}}},
    [OBS_AMBIENCE_DEEP] = {"The deep room", {{34.65f, 51.91f, 69.30f, 73.42f, 103.83f}, 0.42f, 0.18f, 0.05f, 2.0f}, 0, 0,
        {{GROAN, 12.0f, 32.0f, 10.0f, 18.0f, -3.0f, 0.75f, 41.0f, ALWAYS}, {DROP, 2.0f, 7.0f, 4.0f, 10.0f, 0.0f, 0.8f, 0, ALWAYS},
         {TAP, 20.0f, 60.0f, 14.0f, 22.0f, 2.0f, 0.5f, 0, ALWAYS}}},
    [OBS_AMBIENCE_HAMMAM] = {"The hammam", {{69.30f, 103.83f, 138.59f, 174.61f, 207.65f}, 0.34f, 0.30f, 0.50f, 4.5f}, 0, 0,
        {{DROP, 1.4f, 5.0f, 1.5f, 4.5f, 0.0f, 0.6f, 0, ALWAYS}, {STRING, 20.0f, 55.0f, 9.0f, 14.0f, 1.0f, 0.10f, 207.65f, ALWAYS}}},
    [OBS_AMBIENCE_ROOFLESS] = {"A room without a roof", {{103.83f, 138.59f, 207.65f}, 0.16f, 0.12f, 0.45f, 3.0f}, 0, 0,
        {{THUNDER, 13.0f, 34.0f, 50.0f, 100.0f, 40.0f, 1.0f, 0, ALWAYS}, {GULL, 40.0f, 100.0f, 60.0f, 90.0f, 30.0f, 0.5f, 0, ALWAYS}}},

    [OBS_AMBIENCE_TOWN] = {"The rose town", {{73.42f, 110.0f, 146.83f, 185.0f, 277.18f, 329.63f}, 0.40f, 0.10f, 0.40f, 4.0f}, 0, 0,
        {{GULL, 5.0f, 18.0f, 16.0f, 42.0f, 14.0f, 0.9f, 0, ALWAYS}, {BELL, 26.0f, 62.0f, 26.0f, 40.0f, 16.0f, 1.2f, 293.66f, ALWAYS},
         {CREAK, 11.0f, 30.0f, 5.0f, 12.0f, 2.0f, 0.22f, 0, ALWAYS}, {GULL, 23.0f, 60.0f, 50.0f, 90.0f, 20.0f, 0.9f, 0, ALWAYS}}},
    [OBS_AMBIENCE_HILL] = {"The rose hill", {{146.83f, 185.0f, 220.0f, 277.18f, 329.63f, 440.0f}, 0.50f, 0.12f, 0.46f, 4.0f}, 0, 0,
        {{GULL, 7.0f, 20.0f, 14.0f, 36.0f, 2.0f, 0.8f, 0, ALWAYS}, {BELL, 22.0f, 50.0f, 24.0f, 40.0f, 10.0f, 1.2f, 293.66f, ALWAYS},
         {SHIMMER, 9.0f, 26.0f, 2.0f, 5.0f, 2.5f, 0.12f, 880.0f, ALWAYS}}},

    [OBS_AMBIENCE_HARP] = {"The harp", {{73.42f, 110.0f, 164.81f, 220.0f, 277.18f, 415.30f}, 0.44f, 0.03f, 0.10f, 2.5f}, 0, 0,
        {{STRING, 9.0f, 24.0f, 5.0f, 9.0f, 4.0f, 0.14f, 440.0f, ALWAYS}}},
    [OBS_AMBIENCE_GATES] = {"Nine gates", {{73.42f, 146.83f, 220.0f, 329.63f, 440.0f}, 0.36f, 0.03f, 0.10f, 3.5f}, 0, 0,
        {{SHIMMER, 5.0f, 13.0f, 6.0f, 14.0f, 1.0f, 0.14f, 587.33f, ALWAYS}}},
    [OBS_AMBIENCE_LAMPS] = {"Two hundred lamps", {{55.0f, 73.42f, 146.83f, 220.0f, 277.18f, 329.63f}, 0.55f, 0.05f, 0.07f, 5.7f}, 0, 0,
        {{SHIMMER, 3.0f, 9.0f, 3.0f, 10.0f, 2.0f, 0.15f, 880.0f, ALWAYS}, {DROP, 5.0f, 14.0f, 4.0f, 9.0f, -1.5f, 0.6f, 0, ALWAYS}}},
    [OBS_AMBIENCE_COLOR] = {"Colour", {{146.83f, 185.0f, 220.0f}, 0.62f, 0.02f, 0.10f, 2.0f}, 0, 0, {{0}}},
    [OBS_AMBIENCE_SKYSPACE] = {"A piece of sky", {{110.0f, 164.81f, 246.94f}, 0.16f, 0.08f, 0.45f, 2.0f}, 0, 0.35f,
        {{OWL, 14.0f, 36.0f, 24.0f, 40.0f, 14.0f, 0.55f, 0, ALWAYS}, {BELL, 50.0f, 120.0f, 120.0f, 160.0f, 20.0f, 5.0f, 220.0f, ALWAYS}}},
    [OBS_AMBIENCE_SOFT] = {"The soft world", {{73.42f, 110.0f, 164.81f, 246.94f, 369.99f}, 0.34f, 0.24f, 0.22f, 4.5f}, 0, 0,
        {{STRING, 4.0f, 13.0f, 8.0f, 26.0f, 6.0f, 0.22f, 293.66f, ALWAYS}, {SHIMMER, 6.0f, 18.0f, 14.0f, 34.0f, 12.0f, 0.16f, 739.99f, ALWAYS},
         {GROAN, 22.0f, 55.0f, 40.0f, 70.0f, -2.0f, 0.7f, 36.7f, ALWAYS}, {DROP, 5.0f, 15.0f, 5.0f, 14.0f, 0.0f, 0.35f, 0, ALWAYS},
         {BELL, 40.0f, 95.0f, 60.0f, 110.0f, 30.0f, 2.2f, 146.83f, ALWAYS}}},
    [OBS_AMBIENCE_UNDER] = {"Inside the hill", {{36.71f, 73.42f, 110.0f, 174.61f}, 0.52f, 0.05f, 0.05f, 6.5f}, 0, 0,
        {{DROP, 1.6f, 6.0f, 3.0f, 9.0f, 1.0f, 0.8f, 0, ALWAYS}, {SHIMMER, 5.0f, 14.0f, 3.0f, 9.0f, 3.0f, 0.22f, 1174.66f, ALWAYS},
         {GROAN, 18.0f, 44.0f, 12.0f, 24.0f, -4.0f, 0.7f, 36.7f, ALWAYS}}},
    /* What it sounds like to see through things. */
    [OBS_AMBIENCE_XRAY] = {"Behind the picture", {{36.71f, 55.0f, 146.83f, 220.0f, 659.26f, 880.0f}, 0.44f, 0.02f, 0.30f, 3.8f}, 0, 0,
        {{SHIMMER, 1.4f, 4.5f, 3.0f, 12.0f, 4.0f, 0.12f, 1760.0f, ALWAYS}, {TAP, 0.9f, 3.2f, 3.0f, 10.0f, 2.0f, 0.10f, 0, ALWAYS},
         {STRING, 6.0f, 15.0f, 6.0f, 15.0f, 4.0f, 0.12f, 587.33f, ALWAYS}}},
    [OBS_AMBIENCE_SILENCE] = {"Nothing", {{0}, 0, 0, 0.1f, 3.0f}, 0, 0, {{0}}}};

/* What stands open in the middle of a passage, by world. */
static const float OPENS[OBS_WORLD_COUNT][4] = {[OBS_WORLD_MUSEUM] = {146.83f, 220.0f, 293.66f, 440.0f},
                                                [OBS_WORLD_BATHS] = {69.30f, 103.83f, 207.65f, 220.0f},
                                                [OBS_WORLD_TOWN] = {146.83f, 277.18f, 369.99f, 659.26f},
                                                [OBS_WORLD_GLOW] = {73.42f, 220.0f, 415.30f, 554.37f},
                                                [OBS_WORLD_FIELD] = {73.42f, 164.81f, 246.94f, 369.99f}};
static const ObsAmbience FACE[OBS_WORLD_COUNT] = {[OBS_WORLD_MUSEUM] = OBS_AMBIENCE_MEADOW, [OBS_WORLD_BATHS] = OBS_AMBIENCE_BATHS,
                                                  [OBS_WORLD_TOWN] = OBS_AMBIENCE_TOWN, [OBS_WORLD_GLOW] = OBS_AMBIENCE_HARP, [OBS_WORLD_FIELD] = OBS_AMBIENCE_SOFT};

static struct {
  ObsAmbience here, borrowed;
  bool lends, behind;
  float due[CALLS], leak_due;
  int calls;
  float held; /* nothing calls while one is still arriving */
  uint32_t random;
} now = {.here = OBS_AMBIENCE_COUNT, .random = 4021u};

const char *obs_ambience_name(ObsAmbience p) { return p < OBS_AMBIENCE_COUNT ? PLACES[p].name : ""; }
ObsAmbience obs_ambience_here(void) { return now.here; }
void obs_ambience_borrow(ObsAmbience p) { now.lends = p < OBS_AMBIENCE_COUNT; now.borrowed = p; }
ObsAmbience obs_ambience_borrowed(void) { return now.lends ? now.borrowed : OBS_AMBIENCE_COUNT; }
void obs_ambience_behind(bool behind) { now.behind = behind; }
int obs_ambience_calls(void) { return now.calls; }
void obs_ambience_clear(void) {
  memset(&now, 0, sizeof(now));
  now.here = OBS_AMBIENCE_COUNT;
  now.random = 4021u;
}

/// What happens now and then

static float some(float from, float till) { return from + (till - from) * obs_random01(&now.random); }

static void sound_off(const Call *c, const float around[3], const ObsRoom *room) {
  /* Notes of the place's own scale, so that chance never sounds wrong. */
  static const float scale[7] = {0.5f, 0.75f, 1.0f, 1.125f, 1.25f, 1.5f, 2.0f};
  const float turn = some(0.0f, 6.2831853f), away = some(c->near, c->far);
  float at[3] = {around[0] + away * cosf(turn), around[1] + (c->rise < 0.0f ? c->rise : some(0.0f, c->rise)),
                 around[2] + away * sinf(turn)};
  if (room && away < 16.0f) { /* it is in the room, not behind its walls */
    at[0] = fminf(fmaxf(at[0], room->x0 + 0.4f), room->x1 - 0.4f);
    at[1] = fminf(fmaxf(at[1], room->y0 + 0.6f), room->y1 - 0.8f);
    at[2] = fminf(fmaxf(at[2], room->z0 + 0.4f), room->z1 - 0.4f);
  }
  const float hz = c->call == GROAN || c->call == BELL ? c->hz * (obs_random01(&now.random) < 0.3f ? 0.75f : 1.0f)
                                                       : c->hz * scale[(int)some(0.0f, 6.99f)];
  obs_museum_sound_call(c->call, hz, c->gain * some(0.6f, 1.0f), at);
  ++now.calls;
}

static bool fits(When when, const ObsAmbienceNow *n) {
  switch (when) {
  case BY_DAY: return n->night < 0.5f && n->rain < 0.3f;
  case AT_NIGHT: return n->night >= 0.5f;
  case IN_RAIN: return n->rain > 0.45f;
  default: return true;
  }
}

static ObsAmbience place_of(const ObsAmbienceNow *n) {
  if (now.behind)
    return OBS_AMBIENCE_XRAY;
  const ObsRoom *room = obs_room(n->room);
  if (room)
    return now.lends && room->sounds == OBS_AMBIENCE_LISTENING ? now.borrowed : room->sounds;
  if (n->world != OBS_WORLD_MUSEUM)
    return FACE[n->world];
  return n->outside > 0.5f ? OBS_AMBIENCE_MEADOW : OBS_AMBIENCE_HALLS;
}

/* Through every corridor one hears a little of where it leads. */
static void leak(const ObsAmbienceNow *n, float dt) {
  int nearest = -1;
  float at[3] = {0}, best = 15.0f;
  for (int w = OBS_WORLD_BATHS; w < OBS_WORLD_COUNT; ++w) {
    if (n->world != OBS_WORLD_MUSEUM && n->world != (ObsWorld)w)
      continue;
    float door[3];
    obs_worlds_opening((ObsWorld)w, n->world != OBS_WORLD_MUSEUM, door);
    const float d = hypotf(door[0] - n->ears[0], door[2] - n->ears[2]);
    if (d < best) {
      best = d;
      nearest = n->world == OBS_WORLD_MUSEUM ? w : OBS_WORLD_MUSEUM;
      memcpy(at, door, sizeof(at));
    }
  }
  if (nearest < 0) {
    obs_museum_sound_leak(NULL, at);
    return;
  }
  const Place *p = &PLACES[FACE[nearest]];
  ObsAirTone tone = p->air;
  const float close = obs_smooth(15.0f, 3.0f, best);
  tone.tone = 1.3f * close * fmaxf(tone.tone, 0.25f);
  tone.breath = close * (0.10f + tone.breath);
  if (tone.hz[0] <= 0.0f) /* home is heard as its own chord */
    memcpy(tone.hz, OPENS[OBS_WORLD_MUSEUM], sizeof(OPENS[0]));
  at[1] += 1.4f;
  obs_museum_sound_leak(&tone, at);
  now.leak_due -= dt;
  if (now.leak_due <= 0.0f && best < 9.0f) {
    now.leak_due = some(3.5f, 9.0f);
    Call c = p->calls[0];
    c.gain *= 0.7f;
    c.near = c.far = 0.0f;
    c.rise = 0.0f;
    sound_off(&c, at, NULL);
  }
}

/// Time

void obs_ambience_arrive(ObsWorld world) {
  obs_museum_sound_passage(OPENS[world], 4);
  now.held = 2.2f;
}

void obs_ambience_update(const ObsAmbienceNow *n, float dt) {
  const ObsAmbience here = place_of(n);
  const Place *p = &PLACES[here];
  if (here != now.here) {
    now.here = here;
    for (int i = 0; i < CALLS; ++i) /* the first one comes sooner than the rest */
      now.due[i] = some(0.25f, 0.8f) * p->calls[i].from + 0.5f;
  }
  const ObsRoom *in = obs_room(n->room);
  const bool studio = in && in->sounds == OBS_AMBIENCE_LISTENING;
  obs_museum_sound_hush(!studio ? 0.0f : here == OBS_AMBIENCE_SILENCE ? 1.0f : 0.7f, dt);
  obs_museum_sound_tone(&p->air, n->ears);
  obs_museum_sound_borrowed(p->shore, p->crickets, n->ears);
  now.held = fmaxf(now.held - dt, 0.0f);
  const ObsRoom *room = obs_room(n->room);
  for (int i = 0; now.held <= 0.0f && i < CALLS; ++i) {
    const Call *c = &p->calls[i];
    if (c->till <= 0.0f || !fits(c->when, n))
      continue;
    now.due[i] -= dt;
    if (now.due[i] > 0.0f)
      continue;
    now.due[i] = some(c->from, c->till);
    sound_off(c, n->ears, room);
  }
  if (!now.behind)
    leak(n, dt);
  else
    obs_museum_sound_leak(NULL, n->ears);
}
