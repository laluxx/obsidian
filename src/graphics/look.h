/// look — what is done to the finished picture: film, paper, screens and other eyes
#pragma once
#include <stdbool.h>
#include <stddef.h>

/// One look

/* Nothing but floats, and all of them 0 leaves the picture alone; so two looks
 * have a middle. Lies on top of what a world set in ObsPostSettings. Mirrors
 * Look in shaders/look.glsl. */
typedef struct {
  float exposure;             /* in stops */
  float contrast, saturation; /* more than there is, or less */
  float lift;                 /* how grey the blackest black is */
  float warmth, tint;         /* yellow against blue, magenta against green */
  float mono, weights[3];     /* how colourless, and what each colour counts for */
  float toning, dark[3], bright[3]; /* as in ObsPostSettings */
  float bloom, vignette, grain, paint;
  float fringe, bulge;        /* colours apart at the edges; a round glass */
  float lines, ink[3];        /* drawn around everything */
  float sheet, paper[3];      /* how much of the colour the paper takes over */
  float flat;                 /* few tones instead of many */
  float dots, hatch;          /* tones as dots, as pencil lines */
  float scan, pixel, tape, flicker, bars;
  float ramp, steps, stops[5][3]; /* dark to bright through colours of its own */
} ObsLook;

#define OBS_LOOK_FLOATS (sizeof(ObsLook) / sizeof(float))

typedef enum {
  OBS_FILM_OWN = -1, /* whatever the world has */
  OBS_FILM_ACES, OBS_FILM_AGX, OBS_FILM_NEUTRAL, OBS_FILM_FILMIC, OBS_FILM_REINHARD, OBS_FILM_PLAIN,
  OBS_FILM_COUNT
} ObsFilm;

/// All of them

typedef struct {
  char key; /* after p in the editor, with P held in play; upper case is another */
  const char *group, *name, *note;
  ObsFilm film;
  ObsLook look;
} ObsLookInfo;

#define OBS_LOOK_MOST 40
int obs_look_count(void);
const ObsLookInfo *obs_look_info(int index); /* NULL for none */
int obs_look_of_key(char key);               /* -1 for none */

/// The one that is on

int obs_look_current(void); /* -1 for the picture as it is */
void obs_look_show(int index);
void obs_look_toggle(int index); /* the same one again takes it off */
void obs_look_step_by(int way);  /* through all of them and none */
void obs_look_again(void);       /* off, or the last one back on */
void obs_look_step(float dt);

/* What is shown now, somewhere between two of them; false if that is nothing. */
bool obs_look_now(ObsLook *look, ObsFilm film[2], float *part);
/* What it goes to. Changing it changes the picture until another is chosen. */
extern ObsLook obsLook;

/// Your own

/* Slots 0..2 are empty until something is kept in them. */
#define OBS_LOOK_OWN 3
bool obs_look_keep(int slot); /* as it is now, for good */
bool obs_look_own(int slot);
bool obs_look_save(const char *path);
bool obs_look_load(const char *path);

/// Small pictures of all of them

#define OBS_LOOK_COLUMNS 6
#define OBS_LOOK_ROWS 7
#define OBS_LOOK_WIDTH 208
#define OBS_LOOK_HEIGHT 117
/* Somebody wants to see it, this frame. */
void obs_look_want(int index);
/* The next one to paint, or -1; `most` new ones a frame, else the oldest. */
int obs_look_next(int *painted);
