/// model_drop — a model from a file, carried over the surfaces under the pointer and let go there
#pragma once
#include "scene.h"
#include <stdbool.h>

/// Carrying

bool model_drop_takes(const char *path); /* .gltf, .glb and .obj */
/* It is loaded meanwhile, and appears under the pointer once it is there. */
bool model_drop_begin(const char *path);
bool model_drop_carried(void); /* from then until it is let go */
/* Framebuffer pixels from the top left; negative for nowhere, as over a panel. */
void model_drop_aim(double x, double y);
/* Stays where it is, or goes there once it is loaded. Over nowhere it is put
 * away again. */
void model_drop_release(void);
void model_drop_cancel(void);
/* Both at once. Several wait for each other. */
bool model_drop_place(const char *path, double x, double y);

/* Turns it around, or with Shift changes its size, by teeth of the wheel. */
bool model_drop_scroll(double teeth, bool size);
bool model_drop_key(int key, int action); /* Escape */

/// Every frame

void model_drop_step(float dt);
/* A line on how large it is and what else can be done; false for nothing. */
bool model_drop_told(char *text, size_t size);
void model_drop_render(void); /* over the picture, under the panels */
/* From whoever loads: `mesh` is its first one, or -1 when that failed. True
 * when it was asked for here. */
bool model_drop_arrived(Scene *target, int mesh);

/// Taking it back

bool model_drop_undo_available(double *when);
bool model_drop_undo(void);
bool model_drop_redo_available(double *when);
bool model_drop_redo(void);
void model_drop_forget(void);
