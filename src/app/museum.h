/// museum — walkable showcase of the engine's features
#pragma once
#include "font.h"
#include <GLFW/glfw3.h>
#include <stdbool.h>

/// Public interface

typedef struct {
  float move[2];     /* strafe, forward */
  float look[2];     /* yaw, pitch change in degrees */
  bool jump, sprint, crouch;
  bool toggle_focus; /* pressed this frame */
  bool click;        /* presses the button in view, or throws a ball */
  float focus, lens; /* wheel steps: focus distance, and lens opening */
} ObsMuseumInput;

/* `--museum` as the only argument, or OBSIDIAN_MUSEUM=1. */
bool obs_museum_requested(int argc, char **argv);
/* Needs a renderer and physics, windowed or headless. */
bool obs_museum_init(void);
void obs_museum_shutdown(void);
/* Reads keyboard and mouse. Escape frees the cursor, then closes the window. */
ObsMuseumInput obs_museum_poll(GLFWwindow *window);
void obs_museum_update(const ObsMuseumInput *input, float delta_time);
void obs_museum_draw(void);
/* Places the visitor; used by the headless capture tool. */
void obs_museum_place(const float feet[3], float yaw, float pitch);
/* Every control in the building, for tests that press them all. */
int obs_museum_button_count(void);
const char *obs_museum_button_label(int index);
void obs_museum_press(int index);
