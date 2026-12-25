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

/* Builds one plate with its buttons in a row, read from left to right. */
bool obs_panel_add(const ObsPanelPlace *place, const ObsPanelButton *buttons,
                   size_t count);
/* Anything else that can be pressed, drawn by someone else. */
bool obs_panel_add_target(const float position[3], float radius,
                          const ObsPanelButton *button);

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
