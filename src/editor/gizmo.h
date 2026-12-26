/// gizmo — handles on what is selected: pull it, turn it, stretch it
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

/* Known to Monad by these numbers; see gizmo-pointer-transition. */
typedef enum {
  GIZMO_PART_NONE = -1,
  GIZMO_PART_X = 0, /* arrows, or the arms that stretch */
  GIZMO_PART_Y = 1,
  GIZMO_PART_Z = 2,
  GIZMO_PART_XY = 3, /* two at once */
  GIZMO_PART_XZ = 4,
  GIZMO_PART_YZ = 5,
  GIZMO_PART_RX = 6, /* rings */
  GIZMO_PART_RY = 7,
  GIZMO_PART_RZ = 8,
  GIZMO_PART_SPHERE = 9, /* any way, like a ball under the hand */
  GIZMO_PART_XYZ = 10,   /* the middle: along the picture, or all sizes at once */
  GIZMO_PART_RV = 11,    /* the outer ring: around the way one looks */
  GIZMO_PART_COUNT = 12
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
  vec3 point;  /* where, in the world */
  vec3 normal; /* the way it faces there; 0 when nobody can say */
} GizmoTarget;

/// State

typedef struct {
  GizmoMode mode;
  GizmoPart hovered;
  GizmoPart dragging; /* from the press to the release */
  bool active;        /* one thing is selected, and it may be pulled at */
  bool snap;          /* move, turn and stretch in steps; Ctrl flips it */
  bool ground;        /* what is moved stands on what is below it; Ctrl does that too */
  bool own_axes;      /* those of the thing, not those of the world */
  bool plain;         /* thin lines and nothing else */
} GizmoState;
extern GizmoState gizmo;

#define GIZMO_STEP 0.25f               /* metres */
#define GIZMO_STEP_TURN (GLM_PIf / 12.0f)
#define GIZMO_STEP_SIZE 0.1f

/// Handles

void gizmo_init(void);
/* Every frame, before the panels: they lie on top of it. Takes the selection
 * from the editor; `mesh_index` says whose bounds and bones are shown. */
void gizmo_render(int mesh_index);
/* False while a modal transform owns the viewport; gizmo state is retained. */
bool gizmo_should_render(void);
/* Screen-space priority region for the uniform scale handle's center cube. */
bool gizmo_scale_center_hit_test(double mouse_x, double mouse_y,
                                 double center_x, double center_y);

/* Raw GLFW logical-window coordinates; mapped to render pixels inside. */
void gizmo_mouse_move(double xpos, double ypos);
void gizmo_mouse_button(int button, int action, int mods, double xpos,
                        double ypos);
/* Escape puts everything back while a handle is held. True when it was. */
bool gizmo_key(int key, int action);
void gizmo_cancel(void);
bool gizmo_is_dragging_mesh(int mesh_index);

/// Picking

/* Framebuffer pixels counted from the top left. The mesh that was hit, or -1;
 * selects what is there. */
int gizmo_pick_mesh(double mouse_x, double mouse_y);
int gizmo_pick_mesh_additive(double mouse_x, double mouse_y);
/* Pick a scene mesh without changing editor selection or gizmo state. */
int gizmo_hit_mesh(double mouse_x, double mouse_y);
/* Whatever gives a framebuffer pixel its colour; bounds decide only where the
 * renderer cannot say. */
GizmoTarget gizmo_hit_target(double mouse_x, double mouse_y);

/* From the near plane through a pixel counted from the bottom left. */
void gizmo_pixel_ray(double x, double y, vec3 origin, vec3 way);
/* The same way back; false behind the eye. */
bool gizmo_world_pixel(vec3 world, vec2 pixel);
/* From GLFW coordinates; `captured` lets it leave the pane during a drag. */
bool gizmo_cursor_ray(double x, double y, bool captured, vec3 origin, vec3 way);
bool gizmo_screen_ray(double x, double y, vec3 origin, vec3 way);
