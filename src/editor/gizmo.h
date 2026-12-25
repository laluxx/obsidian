#pragma once
#include "camera.h"
#include "context.h"
#include "renderer.h"
#include "scene.h"
#include <cglm/cglm.h>
#include <stdbool.h>

typedef enum {
  GIZMO_MODE_TRANSLATE = 0,
  GIZMO_MODE_ROTATE = 1,
  GIZMO_MODE_SCALE = 2,
  GIZMO_MODE_COUNT = 3
} GizmoMode;

//  Which part of the gizmo the user is hovering / dragging
typedef enum {
  GIZMO_PART_NONE = -1,
  // Translate / Scale axes
  GIZMO_PART_X = 0,
  GIZMO_PART_Y = 1,
  GIZMO_PART_Z = 2,
  // Plane handles (translate only)
  GIZMO_PART_XY = 3,
  GIZMO_PART_XZ = 4,
  GIZMO_PART_YZ = 5,
  // Rotation arcs
  GIZMO_PART_RX = 6,
  GIZMO_PART_RY = 7,
  GIZMO_PART_RZ = 8,
  // Trackball sphere (free 3D rotation inside the ring)
  GIZMO_PART_SPHERE = 9,
  // Uniform scale (center cube)
  GIZMO_PART_XYZ = 10,
} GizmoPart;

typedef enum {
  GIZMO_TARGET_NONE = 0,
  GIZMO_TARGET_MESH,
  GIZMO_TARGET_SDF
} GizmoTargetKind;

typedef struct {
  GizmoTargetKind kind;
  int index;
  float distance;
  vec3 point; /* where, in the world */
} GizmoTarget;

///  State

typedef struct {
  GizmoMode mode;
  GizmoPart hovered;  // updated every frame from mouse pos
  GizmoPart dragging; // set on mouse-down, cleared on mouse-up
  bool active;        // true when a mesh is selected
  bool snap;          // move, turn and scale in steps; Ctrl flips it

  // Drag bookkeeping
  double drag_start_x, drag_start_y; // screen coords where drag began
  mat4 drag_start_model;             // mesh transform at drag start
  vec3 drag_start_pivot;             // world-space gizmo origin at drag start

  // Hit-test circles (screen space) for each part — filled each frame
  // [0..2] = axis arrows/lines, [3..5] = plane squares, [6..8] = rotation arcs
  vec2 hit_centers[9];
  float hit_radii[9];
} GizmoState;

extern GizmoState gizmo;

/// API

// Call once at startup (binds keyboard shortcut for mode cycling)
void gizmo_init(void);

// Call every frame AFTER camera update, BEFORE endFrame()
// mesh_index: currently selected mesh index (-1 = no selection → no-op)
void gizmo_render(int mesh_index);
/* False while a modal transform owns the viewport; gizmo state is retained. */
bool gizmo_should_render(void);
/* Screen-space priority region for the uniform scale handle's center cube. */
bool gizmo_scale_center_hit_test(double mouse_x, double mouse_y,
                                 double center_x, double center_y);

// Feed raw GLFW logical-window coordinates. The gizmo maps them to render
// pixels before screen-space hit testing and drag updates.
void gizmo_mouse_move(double xpos, double ypos);
void gizmo_mouse_button(int button, int action, int mods, double xpos,
                        double ypos);

// Mesh selection via left-click raycast.
// Coordinates are framebuffer pixels with a top-left origin.
// Returns the mesh index that was hit, or -1 on miss.
// Also updates inspector_select_mesh() / inspector_deselect() automatically.
int gizmo_pick_mesh(double mouse_x, double mouse_y);
int gizmo_pick_mesh_additive(double mouse_x, double mouse_y);
/* Pick a scene mesh without changing editor selection or gizmo state. */
int gizmo_hit_mesh(double mouse_x, double mouse_y);
/* Whatever gives a framebuffer pixel its colour; bounds decide only where the
 * renderer cannot say. */
GizmoTarget gizmo_hit_target(double mouse_x, double mouse_y);

// Convenience: cycle gizmo mode (translate → rotate → scale → …)
void gizmo_cycle_mode(void);
void gizmo_render_overlay(void);

/* Unproject GLFW top-left pixel coordinates using the same camera matrices as
 * the production mesh gizmo; returns a unit world ray, rejects bad viewports.
 */
bool gizmo_screen_ray(double x, double y, vec3 out_origin, vec3 out_direction);
