/// debug_view — how the engine sees the world, drawn over it: one view at a time, and gently
#pragma once
#include "context.h"
#include <stdbool.h>
#include <stdint.h>

/// Views

typedef enum {
  OBS_DEBUG_NONE,
  OBS_DEBUG_TREE,    /* the boxes everything is found through */
  OBS_DEBUG_NORMALS,
  OBS_DEBUG_GAUGE,   /* how far away */
  OBS_DEBUG_BRICKS,  /* the pieces the GPU keeps or throws away */
  OBS_DEBUG_LEVELS,  /* the rest is of the soft world alone */
  OBS_DEBUG_MARCH,
  OBS_DEBUG_REFRESH,
  OBS_DEBUG_ISO,
  OBS_DEBUG_XRAY,
  OBS_DEBUG_ONCE,
  OBS_DEBUG_COUNT
} ObsDebugView;

typedef struct {
  char key;           /* in play, and after v in the editor */
  const char *name, *note, *icon;
  bool soft;          /* shows the grid of the soft world, plain shapes elsewhere */
} ObsDebugViewInfo;
const ObsDebugViewInfo *obs_debug_view_info(ObsDebugView view); /* NULL for none */
ObsDebugView obs_debug_view_of_key(char key);

/* It spreads from the eye, and what was shown before gives way to it. */
void obs_debug_view_show(ObsDebugView view);
void obs_debug_view_toggle(ObsDebugView view);
ObsDebugView obs_debug_view_current(void);
float obs_debug_view_presence(void); /* 0 the world as it is .. 1 all drawing */
void obs_debug_view_step(float dt);

/// Tree

/* What the gold path leads to: a mesh, or -1 for whatever is looked at. */
void obs_debug_view_follow(int mesh);
typedef struct { int nodes, leaves, levels, depth, item; } ObsDebugTree; /* depth and item of the path's end; -1 */
void obs_debug_view_tree(ObsDebugTree *tree);

/// Boxes one can touch

/* A mesh of the scene, or a shape of the soft world. */
typedef struct { int item; bool field; float middle[3], size; } ObsDebugBox;
/* The nearest box in front of a ray, which warms up under it; NULL for no ray.
 * False when none is there, or none are shown. */
bool obs_debug_view_point(const float eye[3], const float way[3], ObsDebugBox *box);
/* Those that are on glow, and give a little when that changes. */
void obs_debug_view_on(const int *items, int count);
bool obs_debug_view_has_boxes(void); /* now, on the screen */

/// Renderer hooks

/* Settings of the lens and the air give way as much as `presence` says. */
bool obs_debug_view_sweep(float sweep[4]); /* radius, style outside, style inside, sky */
void obs_debug_view_prepare(VulkanContext *ctx); /* before recording */
/* What debug_tree.vert draws this frame; 0 instances for nothing. */
uint32_t obs_debug_view_boxes(VulkanContext *ctx, VkExtent2D extent, VkDeviceAddress *address);
void obs_debug_view_shutdown(VulkanContext *ctx);
