/// character — first-person character controller on Jolt's CharacterVirtual
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "surface.h"

/// Public interface

/* Metres, seconds, radians. Defaults suit an adult walking pace. */
typedef struct {
    float radius;
    float stand_height, crouch_height;
    float walk_speed, sprint_speed, crouch_speed;
    float acceleration, deceleration, air_acceleration;
    float gravity, jump_height;
    float coyote_time;  /* jump still allowed this long after leaving a ledge */
    float jump_buffer;  /* early jump presses are remembered this long */
    float step_height;
    float max_slope;
    float bob;          /* head-bob strength; 0 disables it */
    float swim_speed;   /* 0 is 1.9 */
} ObsCharacterTuning;

extern const ObsCharacterTuning OBS_CHARACTER_TUNING_DEFAULT;

typedef struct {
    float move[2];      /* strafe (right +), forward (+); clamped to length 1 */
    float yaw;          /* same convention as Camera.yaw, in radians */
    float pitch;        /* up is positive, in radians; only swimmers use it */
    bool jump, sprint, crouch; /* held state; press edges are detected here */
} ObsCharacterInput;

typedef enum {
    OBS_CHARACTER_FOOTSTEP,
    OBS_CHARACTER_JUMP,
    OBS_CHARACTER_LAND,
    OBS_CHARACTER_TREAD /* on something loose and small; `mass` and `at` say what */
} ObsCharacterEventType;

typedef struct {
    ObsCharacterEventType type;
    ObsSurface surface;
    int foot;           /* 0 left, 1 right */
    float intensity;    /* 0..1 */
    float mass;         /* kg, of what was trodden on */
    float at[3];
} ObsCharacterEvent;

typedef struct {
    float eye[3];       /* interpolated, with step smoothing, bob and landing */
    float feet[3];
    float roll;         /* radians, tiny lean while strafing */
    float speed;        /* measured horizontal speed */
    float eye_height;
    bool grounded, crouched, swimming;
    ObsSurface surface;
} ObsCharacterView;

typedef struct ObsCharacter ObsCharacter;

/* Whether something that can move is too slight to stand on or stumble over:
 * light, and either small all round or lying flat. Feet pass through it and push
 * it aside; everything else still collides with it. `size` is its box, y up. */
bool obs_character_ignores(float mass, const float size[3]);

/* Requires physics_init(). Destroy before physics_cleanup(). */
ObsCharacter *obs_character_create(const float feet[3],
                                   const ObsCharacterTuning *tuning);
/* Walks and falls differently from now on; its size stays what it was. */
void obs_character_tune(ObsCharacter *character, const ObsCharacterTuning *tuning);
void obs_character_destroy(ObsCharacter *character);
void obs_character_teleport(ObsCharacter *character, const float feet[3]);
/* Moves everything by `delta` without a stop, as if the world had been swapped. */
void obs_character_shift(ObsCharacter *character, const float delta[3]);
/* Height of the water surface where the character is; -INFINITY for none. Out
 * of its depth it swims: where it looks, up with jump and down with crouch. */
void obs_character_set_water(ObsCharacter *character, float surface);
/* Runs whole 120 Hz ticks and keeps the remainder, so motion, step cadence and
 * jump height do not depend on the frame rate. */
void obs_character_update(ObsCharacter *character,
                          const ObsCharacterInput *input, float delta_time);
void obs_character_view(const ObsCharacter *character, ObsCharacterView *out);
bool obs_character_poll_event(ObsCharacter *character, ObsCharacterEvent *out);
