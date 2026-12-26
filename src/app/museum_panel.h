/// museum_panel — push buttons standing next to the exhibits
#pragma once
#include "mesh_links.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// Public interface

typedef struct {
  const char *label;
  void (*press)(int argument);
  bool (*lit)(int argument); /* NULL for buttons without a state */
  int argument;
} ObsPanelButton;

typedef struct {
  float position[3]; /* middle of the plate */
  float facing;      /* degrees; 0 looks along +x, 90 along +z */
  float floor;       /* a stand reaches down to here; >= position[1]: none */
} ObsPanelPlace;

/* What a knob sets, 0..1. `says` writes its value in words; NULL gives percents. */
typedef struct {
  float (*get)(int argument);
  void (*set)(int argument, float value);
  void (*says)(int argument, float value, char *line, size_t size);
  int argument;
} ObsPanelDial;
/* {"Wind", obs_panel_grab, NULL, obs_panel_dial(&dial)} is a knob where other
 * buttons are buttons. It is held and turned, or scrolled over; a mere click
 * lets it spring back to where it was when the museum opened. */
void obs_panel_grab(int dial);
int obs_panel_dial(const ObsPanelDial *dial);
/* The hand of whoever holds one. True while it does: then neither the head
 * turns nor does the wheel mean anything else. */
bool obs_panel_turn(bool hold, const float look[2], float wheel, int hovered, float dt);
int obs_panel_held(void);              /* the button, or -1 */
const char *obs_panel_hint(int index); /* "Wind  40 %", or NULL */

/* Plates built from now on are so many times larger; 1 is what a hand needs. */
void obs_panel_scale(float scale);
/* Builds one plate with its buttons in a row, read from left to right. */
bool obs_panel_add(const ObsPanelPlace *place, const ObsPanelButton *buttons,
                   size_t count);
/* One large button on its own, looking along `normal`, with its name below. */
bool obs_panel_add_big(const float position[3], const float normal[3], float radius, const float color[3],
                       const ObsPanelButton *button);
/* Anything else that can be pressed, drawn by someone else. */
bool obs_panel_add_target(const float position[3], float radius,
                          const ObsPanelButton *button);
/* Moves a target, or a button without its cap. */
void obs_panel_move(int index, const float position[3]);

/* The button under the reticle, or -1. `clear` is how far one can see. */
int obs_panel_pick(const float eye[3], const float aim[3], float clear);
void obs_panel_press(int index);
/* Glow, travel and release. */
void obs_panel_update(int hovered, float dt);

/* Nobody near: no hover, nothing pressed. */
void obs_panel_rest(void);

int obs_panel_count(void);
const ObsPanelButton *obs_panel_button(int index);
void obs_panel_position(int index, float out[3]);
void obs_panel_clear(void);
/* Keeps button caps true while the scene is edited. */
void obs_panel_link(ObsMeshLinks *links);
