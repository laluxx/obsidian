/// museum_sound — what the museum sounds like
#pragma once
#include "character.h"
#include "spatial.h"
#include "surface.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

typedef struct {
  float breeze[3][3];  /* where wind is heard from, outside */
  float crickets[3];
  float flame[3];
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
} ObsMuseumScene;
void obs_museum_sound_update(const ObsMuseumScene *scene, float dt);

/* Feet, computed from the ground they meet. */
void obs_museum_sound_character(const ObsCharacterEvent *event,
                                const ObsCharacterView *view);
void obs_museum_sound_impact(ObsSurface surface, float speed, float size,
                             const float at[3]);
void obs_museum_sound_bar(ObsSurface material, float hz, float force,
                          const float at[3]);
void obs_museum_sound_button(bool down, const float at[3]);
void obs_museum_sound_throw(void);
void obs_museum_sound_swell(float hz);

/* A tone that can be carried around the room. */
void obs_museum_sound_hum(bool on, const float at[3]);
