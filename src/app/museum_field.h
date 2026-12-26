/// museum_field — a world that is one single shape: whatever is put there becomes part of it
#pragma once
#include "field.h"
#include "museum_sound.h"
#include <stdbool.h>

#define OBS_FIELD_WORLD_X -1400.0f

typedef enum { OBS_HAND_CLAY, OBS_HAND_CUBE, OBS_HAND_TUNNEL, OBS_HAND_PAINT, OBS_HAND_BOMB, OBS_HAND_COUNT } ObsFieldHand;

/* Its shapes, into the scene; before the corridors, which stand on it. */
void obs_field_world_build(void);
float obs_field_world_door(void); /* height of the floor where one comes in */
void obs_field_world_panels(void);
void obs_field_world_clear(void);

/* What the visitor does this frame. */
typedef struct {
  float eye[3], aim[3], feet[3];
  bool click, hold, dig, rewind;
  int tool;    /* steps through what the hand holds */
  float wheel; /* larger or smaller */
  bool free;   /* nothing else is under the reticle */
} ObsFieldActs;
typedef void (*ObsFieldLight)(const float at[3], float radius, const float color[3], float power);
void obs_field_world_update(const ObsFieldActs *acts, float dt, ObsFieldLight light);
/* Nothing of it is near: it neither moves nor is drawn. */
void obs_field_world_leave(void);
/* While editing: shapes follow the scene, nothing else happens. */
void obs_field_world_edit(const float eye[3]);
/* The visitor is about to stand here: there has to be ground. */
void obs_field_world_ready(const float feet[3]);
/* 0..1 of the wandering hole swallowing whoever stands there; and out of its depth. */
bool obs_field_world_lost(const float feet[3]);
/* True when he is in the stone: he belongs at `to`. Each frame, after he moved. */
bool obs_field_world_keep(const float feet[3], bool stood, float to[3]);

/* What is in the hand, for the edge of the picture; NULL for nothing to say. */
const char *obs_field_world_hint(float *alpha);
const ObsField *obs_field_world_field(void);
int obs_field_world_edits(void); /* what visitors did and is still there; for tests */
int obs_field_world_pieces(void); /* of ground that bodies can stand on right now */
void obs_field_world_hold(ObsFieldHand what);
