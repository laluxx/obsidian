/// view_boxes — the boxes of the tree under the hand: a click takes one on or off, and it sounds
#include "view_boxes.h"
#include "cue.h"
#include "debug_view.h"
#include "editor_internal.h"
#include "field_gpu.h"
#include "gizmo.h"
#include "sdf_world.h"

/// State

static ObsDebugBox s_box;
static bool s_there;

/// Implementation

/* Large ones are low, small ones are high, and all of them fit together. */
static float note(const ObsDebugBox *box) {
  const int down = (int)lroundf(1.6f * log2f(fmaxf(box->size, 0.05f)));
  return obs_cue_note((int)glm_clamp(6.0f - (float)down, 0.0f, 13.0f));
}

void view_boxes_hover(float x, float y) {
  const int before = s_there ? s_box.item : -1;
  s_there = false;
  if (x < 0.0f || !obs_debug_view_has_boxes()) {
    (void)obs_debug_view_point(NULL, NULL, &s_box);
    return;
  }
  vec3 eye, way;
  gizmo_pixel_ray(x, y, eye, way);
  s_there = obs_debug_view_point(eye, way, &s_box);
  if (s_there && s_box.item != before)
    obs_cue_play(OBS_CUE_TOUCH, note(&s_box), 0.8f, NULL);
}

/* What is selected is on, however it came to be. */
void view_boxes_step(void) {
  if (!obs_debug_view_has_boxes())
    return;
  static int items[SCENE_TREE_MAX_NODES];
  const bool field = obs_field_gpu_shown() != NULL;
  const int count = field ? editor_selected_fields(items, MAX_SDF_PRIMITIVES) : editor_selected_meshes(items, SCENE_TREE_MAX_NODES);
  obs_debug_view_on(items, count);
}

bool view_boxes_press(void) {
  if (!s_there || !obs_debug_view_has_boxes())
    return false;
  static int items[SCENE_TREE_MAX_NODES];
  const int count = s_box.field ? editor_selected_fields(items, MAX_SDF_PRIMITIVES) : editor_selected_meshes(items, SCENE_TREE_MAX_NODES);
  bool was = false;
  for (int i = 0; i < count; ++i)
    was |= items[i] == s_box.item;
  /* The first one begins a selection, the others join it. */
  if (count == 0 || (was && count == 1)) {
    if (was)
      inspector_deselect();
    else if (s_box.field)
      editor_select_sdf(s_box.item);
    else
      inspector_select_mesh(s_box.item);
  } else if (!(s_box.field ? hierarchy_select_additive_sdf(s_box.item) : hierarchy_select_additive_mesh(s_box.item))) {
    return false;
  }
  obs_cue_play(was ? OBS_CUE_OFF : OBS_CUE_ON, note(&s_box), 1.0f, NULL);
  view_boxes_step();
  return true;
}
