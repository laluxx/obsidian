/// museum_sound — what the museum sounds like
#pragma once
#include "air.h"
#include "character.h"
#include "foley.h"
#include "liquid.h"
#include "rain.h"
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
  bool elsewhere; /* the wind comes along */
  float hum;      /* of old lamps and pumps behind the wall, 0..1 */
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
/* The same, hardly touched: `level` is how loud it is, all the way to nothing. */
void obs_museum_sound_chime(const ObsMatter *matter, float hz, float level, const float at[3]);
/* The faders of the listening room: how loud each kind of sound is, 0..2. */
typedef enum { OBS_BUS_STEPS, OBS_BUS_THINGS, OBS_BUS_MUSIC, OBS_BUS_WEATHER, OBS_BUS_LIFE, OBS_BUS_WATER, OBS_BUS_ROOMS, OBS_BUS_COUNT } ObsMuseumBus;
void obs_museum_sound_set_bus(ObsMuseumBus bus, float gain);
/* Walls that keep out weather, water and the hum of the house: 0 none .. 1 all. */
void obs_museum_sound_hush(float how, float dt);
float obs_museum_sound_bus(ObsMuseumBus bus);
/* What the place itself sounds like, all around `ears`; it glides there. */
void obs_museum_sound_tone(const ObsAirTone *tone, const float ears[3]);
/* The tone of somewhere else, heard through an opening; NULL when none is near. */
void obs_museum_sound_leak(const ObsAirTone *tone, const float at[3]);
/* Surf and crickets that a place brings along wherever it is played, 0..1. */
void obs_museum_sound_borrowed(float shore, float crickets, const float ears[3]);
/* Something that happens somewhere, now and then. */
typedef enum { OBS_CALL_BIRD, OBS_CALL_OWL, OBS_CALL_GULL, OBS_CALL_BELL, OBS_CALL_GROAN, OBS_CALL_CREAK, OBS_CALL_THUNDER, OBS_CALL_SHIMMER, OBS_CALL_DROP, OBS_CALL_TAP, OBS_CALL_STRING } ObsMuseumCall;
void obs_museum_sound_call(ObsMuseumCall call, float hz, float gain, const float at[3]);
/* One goes over into another place, whose chord this is. */
void obs_museum_sound_passage(const float *hz, uint32_t count);
/* A knob passes one of its marks. */
void obs_museum_sound_notch(float value, const float at[3]);
/* Of the boom box: how loud, 0..1, and how fast its tape runs. */
void obs_museum_sound_tape(float gain, float speed);
/* A fire one may sit at, 0..1, and one beat of a clock. */
void obs_museum_sound_hearth(float level, const float at[3]);
void obs_museum_sound_tick(bool tock, const float at[3]);
/* A string of a harp, and a pipe of an organ. */
void obs_museum_sound_string(float hz, float force, const float at[3]);
void obs_museum_sound_pipe(float hz, float seconds, float force, const float at[3]);
/* What broke, and what lands together. */
void obs_museum_sound_shatter(const ObsShatterEvent *broke);
void obs_museum_sound_landings(const ObsBody *things, const float *speeds, uint32_t count,
                               const ObsGround *on, const float at[3]);
/* Something falls into water, or one drop of it does. */
void obs_museum_sound_plunge(float radius, float density, float speed, const float at[3]);
void obs_museum_sound_drop(float radius, float speed, const float at[3]);
/* Water that keeps moving, synthesised as it goes; slot 0..OBS_MUSEUM_FLOWS-1.
 * `wide` is 0 for a spout and 1 for rain all around. A level of 0 is silence. */
#define OBS_MUSEUM_FLOWS 12
void obs_museum_sound_flow(int slot, const ObsFlow *flow, const float at[3], float wide);
/* The same for other liquids; a slot keeps the first it was given. */
void obs_museum_sound_flow_of(int slot, const ObsLiquid *liquid, const ObsFlow *flow,
                              const float at[3], float wide);
void obs_museum_sound_plunge_in(const ObsLiquid *liquid, float radius, float density,
                                float speed, const float at[3]);
/* A raindrop that has just landed, heard with the others of its place; slot
 * 0..OBS_MUSEUM_RAINS-1. Without a drop the place falls silent and is free. */
#define OBS_MUSEUM_RAINS 6
void obs_museum_sound_rain(int slot, const ObsRainDrop *drop, const float at[3]);
/* 1 with the ears under water. */
void obs_museum_sound_immersed(float amount);
void obs_museum_sound_button(bool down, const float at[3]);
/* A pull switch, or the relay and the starter of a tube. */
void obs_museum_sound_switch(bool on, bool tube, const float at[3]);
void obs_museum_sound_throw(float speed, float size);
void obs_museum_sound_swell(float hz);

/* A plate kept singing by a bow: one tone, 0..1, and how high. */
void obs_museum_sound_plate(float level, float hz, const float at[3]);
/* Hot metal goes into water, 0 hardly warm .. 1 white. */
void obs_museum_sound_quench(float heat, const float at[3]);

/* A tone that can be carried around the room. */
void obs_museum_sound_hum(bool on, const float at[3]);
/* A small groove, playing out of a small box. */
void obs_museum_sound_music(bool on, const float at[3]);
/* rev: 0 idles; higher is faster, down to -1 while it dies. */
void obs_museum_sound_engine(bool on, float rev, const float at[3]);
