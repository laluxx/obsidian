/// editor_fields — inspector rows for code outside editor.c
#pragma once
#include "renderer.h"
#include <stdbool.h>

/// Public interface

typedef struct {
  double x, y; /* framebuffer pixels, origin at the bottom left */
  bool clicked, down;
  float dt;
} EditorPointer;
EditorPointer editor_pointer(void);

/* Lays rows out from the top down; each call draws one and moves on. */
typedef struct {
  float x, width;  /* of the whole row */
  float label;     /* width of the label column */
  float row, step; /* baseline of the next row, and distance between rows */
} EditorFields;

/* False while folded: skip the rows. */
bool editor_field_section(EditorFields *f, const char *label, bool *open);
bool editor_field_number(EditorFields *f, const char *label, float *value,
                         float speed, float low, float high);
bool editor_field_switch(EditorFields *f, const char *label, bool *value);
/* Only the first three components are shown and picked. */
bool editor_field_color(EditorFields *f, const char *label, float *rgb);
bool editor_field_choice(EditorFields *f, const char *label, int *value,
                         const char *const *options, int count);
