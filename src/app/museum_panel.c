/// museum_panel — push buttons standing next to the exhibits
#include "museum_panel.h"
#include "museum_build.h"
#include "museum_sound.h"

#include "authored.h"
#include "context.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <math.h>
#include <string.h>

#define MAX_BUTTONS 384
#define ARM_REACH 3.6f
#define CAP 0.030f     /* button radius */
#define SPACING 0.095f
#define TILT 0.96f     /* radians the plate leans back from upright */

typedef struct {
  ObsPanelButton action;
  float center[3], normal[3], radius;
  size_t mesh; /* SIZE_MAX for bare targets */
  float travel, glow, shown_travel, shown_glow;
  bool down;
} Button;

static struct {
  Button buttons[MAX_BUTTONS];
  int count;
} panel;

static const float PLATE[3] = {0.20f, 0.20f, 0.21f};
static const float IDLE[3] = {0.88f, 0.87f, 0.84f};
static const float LIT[3] = {1.0f, 0.30f, 0.08f};

/// Building

static bool add_button(const float center[3], const float normal[3],
                       float radius, size_t mesh, const ObsPanelButton *action) {
  if (panel.count >= MAX_BUTTONS)
    return false;
  Button *b = &panel.buttons[panel.count++];
  *b = (Button){.action = *action, .radius = radius, .mesh = mesh,
                .shown_travel = -1.0f};
  memcpy(b->center, center, sizeof(b->center));
  memcpy(b->normal, normal, sizeof(b->normal));
  return true;
}

bool obs_panel_add(const ObsPanelPlace *place, const ObsPanelButton *buttons,
                   size_t count) {
  if (!place || !buttons || !count)
    return false;
  const float turn = place->facing * 0.0174532925f;
  vec3 out = {cosf(turn), 0.0f, sinf(turn)};
  vec3 right = {out[2], 0.0f, -out[0]}; /* of someone reading the plate */
  vec3 normal = {out[0] * cosf(TILT), sinf(TILT), out[2] * cosf(TILT)};
  vec3 up;
  glm_vec3_cross(normal, right, up);
  mat4 frame = GLM_MAT4_IDENTITY_INIT;
  glm_vec3_copy(right, frame[0]);
  glm_vec3_copy(up, frame[1]);
  glm_vec3_copy(normal, frame[2]);
  versor q;
  glm_mat4_quat(frame, q);
  const float width = SPACING * (float)count + 0.035f;
  (void)obs_build_box(place->position, (float[]){width, 0.115f, 0.016f}, q, PLATE,
                      0.45f, OBS_FINISH_PLAIN);
  if (place->floor < place->position[1]) {
    const float top = place->position[1] - 0.012f, height = top - place->floor;
    const float stand[3] = {place->position[0] - out[0] * 0.012f,
                            place->floor + height / 2,
                            place->position[2] - out[2] * 0.012f};
    (void)obs_build_box(stand, (float[]){0.035f, height, 0.035f}, NULL, PLATE,
                        0.45f, OBS_FINISH_PLAIN);
    physics_static_box_create(stand, (float[]){0.03f, height / 2, 0.03f}, NULL,
                              OBS_SURFACE_METAL);
  }
  for (size_t i = 0; i < count; ++i) {
    const float along = ((float)i - (float)(count - 1) / 2) * SPACING;
    float at[3];
    for (int a = 0; a < 3; ++a)
      at[a] = place->position[a] + right[a] * along + normal[a] * 0.008f;
    uv_sphere((vec3){0, 0, 0}, CAP, 12, 24, (Color){1, 1, 1, 1});
    Mesh *m = &scene->meshes.items[scene->meshes.count - 1];
    glm_mat4_copy(frame, m->local_transform);
    glm_vec3_copy(at, m->local_transform[3]);
    glm_scale(m->local_transform, (vec3){1.0f, 1.0f, 0.55f});
    glm_mat4_copy(m->local_transform, m->model);
    m->roughnessFactor = 0.32f;
    if (!add_button(at, normal, CAP * 1.55f, scene->meshes.count - 1, &buttons[i]))
      return false;
  }
  return true;
}

bool obs_panel_add_target(const float position[3], float radius,
                          const ObsPanelButton *button) {
  return position && button &&
         add_button(position, (float[]){0, 0, 0}, radius, SIZE_MAX, button);
}

/// Use

int obs_panel_pick(const float eye[3], const float aim[3], float clear) {
  int best = -1;
  float best_miss = 1.0f;
  for (int i = 0; i < panel.count; ++i) {
    const Button *b = &panel.buttons[i];
    float to[3], along = 0.0f, square = 0.0f, center[3];
    memcpy(center, b->center, sizeof(center));
    obs_authored_follow(b->mesh, center, NULL, NULL);
    for (int a = 0; a < 3; ++a) {
      to[a] = center[a] - eye[a];
      along += to[a] * aim[a];
      square += to[a] * to[a];
    }
    /* Bars and other big targets can be reached from further away. */
    if (along <= 0.0f || along > ARM_REACH + 20.0f * (b->radius - CAP * 1.55f) ||
        along - b->radius - 0.06f > clear)
      continue;
    /* Small things stay easy to hit from arm's length. */
    const float allowed = b->radius + 0.006f * along;
    const float miss = sqrtf(fmaxf(square - along * along, 0.0f)) / allowed;
    if (miss < best_miss) {
      best_miss = miss;
      best = i;
    }
  }
  return best;
}

void obs_panel_press(int index) {
  if (index < 0 || index >= panel.count)
    return;
  Button *b = &panel.buttons[index];
  if (b->mesh != SIZE_MAX) {
    b->travel = 1.0f;
    b->down = true;
    obs_museum_sound_button(true, b->center);
  }
  if (b->action.press)
    b->action.press(b->action.argument);
}

void obs_panel_update(int hovered, float dt) {
  for (int i = 0; i < panel.count; ++i) {
    Button *b = &panel.buttons[i];
    if (b->mesh == SIZE_MAX)
      continue;
    b->travel *= expf(-9.0f * dt);
    if (b->down && b->travel < 0.45f) {
      b->down = false;
      obs_museum_sound_button(false, b->center);
    }
    const bool lit = b->action.lit && b->action.lit(b->action.argument);
    const float goal = (lit ? 1.0f : 0.0f) + (i == hovered ? 0.45f : 0.0f);
    b->glow += (goal - b->glow) * (1.0f - expf(-14.0f * dt));
    if (fabsf(b->travel - b->shown_travel) < 0.004f &&
        fabsf(b->glow - b->shown_glow) < 0.004f)
      continue;
    b->shown_travel = b->travel;
    b->shown_glow = b->glow;
    Mesh *m = &scene->meshes.items[b->mesh];
    const float on = fminf(b->glow, 1.0f), hover = fmaxf(b->glow - on, 0.0f);
    for (int a = 0; a < 3; ++a) {
      m->baseColorFactor[a] = IDLE[a] + (LIT[a] - IDLE[a]) * on;
      m->emissiveFactor[a] = LIT[a] * (1.3f * on + 1.6f * hover);
      m->model[3][a] = b->center[a] - b->normal[a] * 0.011f * b->travel;
    }
    glm_mat4_copy(m->model, m->local_transform);
    markMeshDirty(&context, (uint32_t)b->mesh);
  }
}

int obs_panel_count(void) { return panel.count; }

const ObsPanelButton *obs_panel_button(int index) {
  return index >= 0 && index < panel.count ? &panel.buttons[index].action : NULL;
}

void obs_panel_position(int index, float out[3]) {
  if (index >= 0 && index < panel.count)
    memcpy(out, panel.buttons[index].center, 3 * sizeof(float));
}

void obs_panel_rest(void) {
  for (int i = 0; i < panel.count; ++i)
    panel.buttons[i].down = false;
  obs_panel_update(-1, 10.0f);
}

void obs_panel_clear(void) { memset(&panel, 0, sizeof(panel)); }

void obs_panel_link(ObsMeshLinks *links) {
  for (int i = 0; i < panel.count; ++i)
    (void)obs_mesh_links_add(links, scene, &panel.buttons[i].mesh);
}
