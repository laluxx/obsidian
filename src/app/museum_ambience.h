/// museum_ambience — what is heard where nobody does anything
#pragma once
#include "museum_worlds.h"
#include <stdbool.h>
#include <stddef.h>

/// Places

/* Each has a chord of its own, all of them from one family, so that walking
 * from one to the next is a change of harmony; and things that happen now and
 * then, near or far, never on the beat. */
typedef enum {
  OBS_AMBIENCE_MEADOW, OBS_AMBIENCE_HALLS, OBS_AMBIENCE_BREAKING, OBS_AMBIENCE_LIQUIDS, OBS_AMBIENCE_MUSIC,
  OBS_AMBIENCE_PLANETS, OBS_AMBIENCE_STUDY, OBS_AMBIENCE_LISTENING, OBS_AMBIENCE_TERRACE, OBS_AMBIENCE_WORKSHOP, OBS_AMBIENCE_NAVE,
  OBS_AMBIENCE_BATHS, OBS_AMBIENCE_DEEP, OBS_AMBIENCE_HAMMAM, OBS_AMBIENCE_ROOFLESS,
  OBS_AMBIENCE_TOWN, OBS_AMBIENCE_HILL,
  OBS_AMBIENCE_HARP, OBS_AMBIENCE_GATES, OBS_AMBIENCE_LAMPS, OBS_AMBIENCE_COLOR, OBS_AMBIENCE_SKYSPACE,
  OBS_AMBIENCE_SOFT, OBS_AMBIENCE_UNDER, OBS_AMBIENCE_XRAY,
  OBS_AMBIENCE_SILENCE, OBS_AMBIENCE_COUNT
} ObsAmbience;
const char *obs_ambience_name(ObsAmbience place);

/// Time

typedef struct {
  ObsWorld world;
  int room;          /* of museum_rooms, or -1 */
  float ears[3];
  float outside;     /* 0 indoors .. 1 in the open */
  float night, rain; /* 0..1 */
} ObsAmbienceNow;
void obs_ambience_update(const ObsAmbienceNow *now, float dt);
/* Somebody has just come through a door into `world`. */
void obs_ambience_arrive(ObsWorld world);
/* Lets one place sound like another for as long as one stays; COUNT for no. */
void obs_ambience_borrow(ObsAmbience place);
ObsAmbience obs_ambience_borrowed(void);
/* Behind the picture it sounds the same everywhere. */
void obs_ambience_behind(bool behind);
ObsAmbience obs_ambience_here(void);
int obs_ambience_calls(void); /* things that happened so far; for tests */
void obs_ambience_clear(void);
