/// museum — walkable showcase of the engine's features
#pragma once
#include "font.h"
#include "glass.h"
#include <GLFW/glfw3.h>
#include <stdbool.h>

/// Public interface

typedef struct {
  float move[2];     /* strafe, forward */
  float look[2];     /* yaw, pitch change in degrees */
  bool jump, sprint, crouch;
  bool toggle_focus; /* pressed this frame */
  bool click;        /* presses the button in view, or throws a ball */
  bool hold;         /* the same button, still down: turns what it was pressed on */
  int place;         /* 1..9 to go there, 10 for the beginning, 0 to stay */
  float focus, lens; /* wheel steps: focus distance, and lens opening */
  float zoom;        /* wheel steps: how close everything is */
  bool dig, rewind;  /* the other button, and Z; where ground can be dug */
  int tool;          /* -1 or 1: what the hand holds there */
  char view;         /* the key of a debug view, pressed this frame */
  bool looks;        /* P is held: the looks have the wheel and the letters */
  char look_key;
  ObsGlassPointer glass; /* while the pane has the pointer */
} ObsMuseumInput;

/* `--museum` as the only argument, or OBSIDIAN_MUSEUM=1. */
bool obs_museum_requested(int argc, char **argv);
/* Needs a renderer and physics, windowed or headless. */
bool obs_museum_init(void);
void obs_museum_shutdown(void);
/* Reads keyboard and mouse. Escape leaves play mode when the host has one, else
 * it frees the cursor and then closes the window. */
ObsMuseumInput obs_museum_poll(GLFWwindow *window);
void obs_museum_update(const ObsMuseumInput *input, float delta_time);
void obs_museum_draw(void);
void obs_museum_hide_hints(bool hidden); /* only the world and what is written in it, for pictures */
/* The host calls this when it enters or leaves play mode (window.h). Edits are
 * kept: exhibits stay where they were put and what was deleted stays away. */
void obs_museum_play(bool playing);
/* In place of obs_museum_update() while editing: air, light and distant sound
 * go on, but nothing falls, turns or listens to the visitor. */
void obs_museum_edit_update(float delta_time);
/* Places the visitor; used by the headless capture tool. */
void obs_museum_place(const float feet[3], float yaw, float pitch);
/* Every control in the building, for tests that press them all. */
int obs_museum_button_count(void);
const char *obs_museum_button_label(int index);
void obs_museum_press(int index);
/* Writes what the web edition (web/) is built from into an existing folder:
 * museum.json, geometry.bin, field.f32, light.f16 and finishes.rgba. */
bool obs_museum_export(const char *dir);
