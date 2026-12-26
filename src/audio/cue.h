/// cue — small warm sounds of the interface: on, off, a step, a touch
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    OBS_CUE_ON,     /* two soft notes going up, like headphones put on */
    OBS_CUE_OFF,    /* the same two going down */
    OBS_CUE_TOUCH,  /* something can be pressed here */
    OBS_CUE_STEP,   /* one tooth further */
    OBS_CUE_SEAT,   /* it sits on something now */
    OBS_CUE_COUNT
} ObsCue;

/* Dry mono at AUDIO_SAMPLE_RATE for a note of `hz`; returns the frames. */
#define OBS_CUE_MOST 36000u
uint32_t obs_cue_write(ObsCue cue, float hz, float *mono);

/* 0 is silent, 1 is as meant; all of them are quiet. `at` may be NULL: then it
 * is in the ears. Never from the audio thread. */
void obs_cue_play(ObsCue cue, float hz, float level, const float at[3]);
/* A note of a scale without wrong ones: 0 is the lowest. */
float obs_cue_note(int step);
extern bool obsCueOn;
