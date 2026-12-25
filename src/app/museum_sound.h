/// museum_sound — what the museum sounds like
#pragma once
#include "character.h"
#include "foley.h"
#include "shatter.h"
#include "spatial.h"
#include "surface.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

typedef struct {
  float breeze[3][3];  /* where wind is heard from, outside */
  float crickets[3];
  float flame[3];
  float coals[3];
} ObsMuseumPlaces;

/* Silent, but harmless, without an audio device. */
void obs_museum_sound_init(const ObsMuseumPlaces *places);
void obs_museum_sound_shutdown(void);

typedef struct {
  ObsListener ears;
  float outside; /* 0 indoors .. 1 in the open */
  float wind;    /* 0 still .. 1 gale */
  float night;   /* 0 day .. 1 night */
  float flame;   /* lantern, 0 out .. 1 lit */
  float embers;  /* the same for the coals */
} ObsMuseumScene;
void obs_museum_sound_update(const ObsMuseumScene *scene, float dt);

/* Feet, computed from the ground they meet. */
void obs_museum_sound_character(const ObsCharacterEvent *event,
                                const ObsCharacterView *view,
                                const ObsGround *ground);
void obs_museum_sound_hit(const ObsGround *struck, const ObsBody *striker,
                          float speed, const float at[3]);
void obs_museum_sound_bar(const ObsMatter *matter, float hz, float force,
                          const float at[3]);
/* What broke, and what lands together. */
void obs_museum_sound_shatter(const ObsShatterEvent *broke);
void obs_museum_sound_landings(const ObsBody *things, const float *speeds, uint32_t count,
                               const ObsGround *on, const float at[3]);
void obs_museum_sound_button(bool down, const float at[3]);
void obs_museum_sound_throw(float speed, float size);
void obs_museum_sound_swell(float hz);

/* A tone that can be carried around the room. */
void obs_museum_sound_hum(bool on, const float at[3]);
/* A small groove, playing out of a small box. */
void obs_museum_sound_music(bool on, const float at[3]);
/* rev: 0 idles; higher is faster, down to -1 while it dies. */
void obs_museum_sound_engine(bool on, float rev, const float at[3]);
