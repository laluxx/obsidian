/// museum_panel — push buttons standing next to the exhibits
#include "museum_panel.h"
#include "museum_build.h"
#include "museum_kit.h"
#include "museum_sound.h"
#include "text_shape.h"

#include "authored.h"
#include "context.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BUTTONS 768
#define ARM_REACH 3.6f
#define CAP 0.030f     /* button radius */
#define SPACING 0.086f /* at least; a long name takes more */
#define LETTER 0.0135f /* height of a capital */
#define TILT 0.96f     /* radians the plate leans back from upright */
#define MAX_DIALS 128
#define KNOB 0.024f    /* radius */
#define SWEEP 2.36f    /* radians to either side of the top */
#define SLIP 0.12f     /* seconds within which a hold is still a click */

typedef struct {
  ObsPanelButton action;
  float center[3], normal[3], radius;
  size_t mesh; /* SIZE_MAX for bare targets */
  float travel, glow, shown_travel, shown_glow;
  bool down;
  float idle[3], big; /* its own colour; radius of a large one, or 0 */
} Button;

typedef struct {
  ObsPanelDial does;
  int button;          /* -1 until it is built */
  size_t pointer;
  mat4 frame;
  float rest, value, shown, glow;
  int notch;
  bool springs;
} Dial;

static struct {
  Button buttons[MAX_BUTTONS];
  Dial dials[MAX_DIALS];
  int count, dial_count;
  int held; /* one more than the dial in the hand */
  int grabbed;    /* the button it was taken by */
  float held_for, turned, scale;
  char hint[96];
} panel;

static const float INK[3] = {0.80f, 0.78f, 0.73f};
static const float PLATE[3] = {0.20f, 0.20f, 0.21f};
static const float IDLE[3] = {0.88f, 0.87f, 0.84f};
static const float LIT[3] = {1.0f, 0.30f, 0.08f};

/// Building

void obs_panel_scale(float scale) { panel.scale = scale; }

static bool add_button(const float center[3], const float normal[3],
                       float radius, size_t mesh, const ObsPanelButton *action) {
  if (panel.count >= MAX_BUTTONS)
    return false;
  Button *b = &panel.buttons[panel.count++];
  *b = (Button){.action = *action, .radius = radius, .mesh = mesh,
                .shown_travel = -1.0f};
  memcpy(b->idle, IDLE, sizeof(b->idle));
  memcpy(b->center, center, sizeof(b->center));
  memcpy(b->normal, normal, sizeof(b->normal));
  return true;
}

static Dial *dial_of(const Button *b) {
  return b->action.press == obs_panel_grab && b->action.argument >= 0 && b->action.argument < panel.dial_count
             ? &panel.dials[b->action.argument] : NULL;
}

int obs_panel_dial(const ObsPanelDial *does) {
  if (!does || !does->get || !does->set || panel.dial_count >= MAX_DIALS)
    return -1;
  panel.dials[panel.dial_count] = (Dial){.does = *does, .button = -1, .pointer = SIZE_MAX, .shown = -1.0f};
  return panel.dial_count++;
}

/* A turned cap with a line that shines, in a ring of marks. */
static size_t build_knob(Dial *d, mat4 frame, const float at[3], float scale) {
  static const float line[][2] = {{0, -0.004f}, {KNOB * 1.12f, -0.004f}, {KNOB * 1.12f, 0.002f}, {KNOB, 0.005f},
                                  {KNOB * 0.92f, 0.021f}, {KNOB * 0.84f, 0.024f}, {0, 0.024f}};
  glm_mat4_copy(frame, d->frame);
  for (int a = 0; a < 3; ++a)
    glm_vec3_scale(d->frame[a], scale, d->frame[a]);
  glm_vec3_copy((float *)at, d->frame[3]);
  ObsCrate marks[11];
  for (int i = 0; i < 11; ++i) {
    const float a = SWEEP * (0.2f * (float)i - 1.0f), r = KNOB * 1.42f, wide = i % 5 ? 0.0026f : 0.0044f;
    marks[i] = (ObsCrate){{r * sinf(a), r * cosf(a), 0.0008f}, {wide, wide, 0.0016f}, {INK[0], INK[1], INK[2]}};
  }
  const size_t ring = obs_build_crates("Marks", marks, 11, 0.6f);
  obs_build_move(ring, d->frame);
  const size_t cap = obs_build_lathe(line, 7, 36);
  if (cap != SIZE_MAX) {
    mat4 m;
    glm_mat4_copy(d->frame, m);
    glm_rotate_x(m, GLM_PI_2f, m);
    obs_build_move(cap, m);
    scene->meshes.items[cap].roughnessFactor = 0.28f;
  }
  d->pointer = obs_build_box((float[]){0, 0, 0}, (float[]){0.0042f, KNOB * 0.62f, 0.003f}, NULL, LIT, 0.4f, OBS_FINISH_PLAIN);
  return cap;
}

bool obs_panel_add(const ObsPanelPlace *place, const ObsPanelButton *buttons,
                   size_t count) {
  if (!place || !buttons || !count)
    return false;
  const float k = panel.scale > 0.0f ? panel.scale : 1.0f;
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
  /* Every button has its name engraved below, and as much room as that takes. */
  float room[16], width = 0.0f;
  ObsTextShape name[16] = {0};
  size_t letters = 0;
  if (count > 16)
    return false;
  for (size_t i = 0; i < count; ++i) {
    if (!obs_text_shape("sans", buttons[i].label, &name[i]))
      name[i].count = 0;
    room[i] = k * fmaxf(buttons[i].press == obs_panel_grab ? 0.108f : SPACING, (name[i].count ? name[i].high[0] - name[i].low[0] : 0.0f) * LETTER + 0.026f);
    width += room[i];
    letters += name[i].count;
  }
  (void)obs_build_box(place->position, (float[]){width + 0.02f * k, 0.128f * k, 0.016f}, q, PLATE,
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
  vec2 *ink = letters ? malloc(letters * sizeof(*ink)) : NULL;
  size_t inked = 0;
  float along = -0.5f * width;
  bool ok = true;
  for (size_t i = 0; i < count; ++i) {
    along += 0.5f * room[i];
    for (size_t v = 0; ink && v < name[i].count; ++v, ++inked) {
      ink[inked][0] = along + k * LETTER * name[i].points[v][0];
      ink[inked][1] = -0.040f * k + k * LETTER * name[i].points[v][1];
    }
    obs_text_shape_free(&name[i]);
    float at[3];
    for (int a = 0; a < 3; ++a)
      at[a] = place->position[a] + right[a] * along + up[a] * 0.018f * k + normal[a] * 0.008f;
    along += 0.5f * room[i];
    if (buttons[i].press == obs_panel_grab && buttons[i].argument >= 0) {
      ObsPanelButton knob = buttons[i];
      if (panel.dials[knob.argument].pointer != SIZE_MAX) { /* the same thing, turned from two places */
        const ObsPanelDial does = panel.dials[knob.argument].does;
        const int twin = obs_panel_dial(&does);
        if (twin < 0) {
          ok = false;
          continue;
        }
        knob.argument = twin;
      }
      Dial *d = &panel.dials[knob.argument];
      const size_t cap = build_knob(d, frame, at, k);
      d->button = panel.count;
      d->rest = d->value = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
      ok = ok && add_button(at, normal, k * KNOB * 1.7f, cap, &knob);
      memcpy(panel.buttons[panel.count - 1].idle, (float[]){0.30f, 0.30f, 0.32f}, 3 * sizeof(float));
      continue;
    }
    uv_sphere((vec3){0, 0, 0}, CAP, 12, 24, (Color){1, 1, 1, 1});
    Mesh *m = &scene->meshes.items[scene->meshes.count - 1];
    glm_mat4_copy(frame, m->local_transform);
    glm_vec3_copy(at, m->local_transform[3]);
    glm_scale(m->local_transform, (vec3){k, k, 0.55f * k});
    glm_mat4_copy(m->local_transform, m->model);
    m->roughnessFactor = 0.32f;
    ok = ok && add_button(at, normal, k * CAP * 1.55f, scene->meshes.count - 1, &buttons[i]);
  }
  if (inked) {
    glm_vec3_copy((float *)place->position, frame[3]);
    glm_vec3_muladds(normal, 0.0092f, frame[3]);
    const int text = obs_mesh_flat("Names", (vec2 const *)ink, inked, frame,
                                   (vec4){INK[0], INK[1], INK[2], 1.0f}, -1);
    (void)obs_build_glow(text < 0 ? SIZE_MAX : (size_t)text, INK, 0.35f); /* read in the dark */
  }
  free(ink);
  return ok;
}

bool obs_panel_add_big(const float position[3], const float normal[3], float radius, const float color[3],
                       const ObsPanelButton *button) {
  if (!button || panel.count >= MAX_BUTTONS)
    return false;
  vec3 out = {normal[0], normal[1], normal[2]}, right, up;
  glm_vec3_normalize(out);
  glm_vec3_crossn((vec3){0, 1, 0}, out, right);
  glm_vec3_cross(out, right, up);
  mat4 frame = GLM_MAT4_IDENTITY_INIT, stem;
  glm_vec3_copy(right, frame[0]);
  glm_vec3_copy(up, frame[1]);
  glm_vec3_copy(out, frame[2]);
  versor q;
  glm_mat4_quat(frame, q);
  const float box = 3.1f * radius;
  float at[3];
  for (int a = 0; a < 3; ++a)
    at[a] = position[a] + out[a] * 0.012f + up[a] * 0.32f * radius;
  (void)obs_build_box(at, (float[]){box, box + 0.5f * radius, 0.024f}, q, (float[]){0.93f, 0.78f, 0.10f}, 0.4f, OBS_FINISH_PLAIN);
  const float cap[][2] = {{0, -0.6f * radius}, {0.62f * radius, -0.6f * radius}, {0.62f * radius, 0.05f * radius},
                          {radius, 0.10f * radius}, {radius, 0.30f * radius}, {0.82f * radius, 0.46f * radius},
                          {0.45f * radius, 0.56f * radius}, {0, 0.60f * radius}};
  const size_t mesh = obs_build_lathe(cap, 8, 32);
  if (mesh == SIZE_MAX)
    return false;
  for (int a = 0; a < 3; ++a)
    at[a] = position[a] + out[a] * (0.024f + 0.45f * radius);
  Mesh *m = &scene->meshes.items[mesh];
  glm_mat4_copy(frame, stem);
  glm_vec3_copy(at, stem[3]);
  glm_rotate_x(stem, GLM_PI_2f, stem); /* turned things stand along y */
  glm_mat4_copy(stem, m->model);
  glm_mat4_copy(stem, m->local_transform);
  m->roughnessFactor = 0.3f;
  if (!add_button(at, out, 1.5f * radius, mesh, button))
    return false;
  Button *b = &panel.buttons[panel.count - 1];
  b->big = radius;
  memcpy(b->idle, color, sizeof(b->idle));
  for (int a = 0; a < 3; ++a)
    frame[3][a] = position[a] + out[a] * 0.0245f + up[a] * 1.45f * radius;
  (void)obs_build_text(button->label, frame, 0.30f * radius, (float[]){0.05f, 0.05f, 0.05f}, 0.0f);
  return true;
}

bool obs_panel_add_target(const float position[3], float radius,
                          const ObsPanelButton *button) {
  if (!position || !button || !add_button(position, (float[]){0, 0, 0}, radius, SIZE_MAX, button))
    return false;
  Dial *d = dial_of(&panel.buttons[panel.count - 1]); /* something large that is turned */
  if (d && d->button < 0) {
    d->button = panel.count - 1;
    d->rest = d->value = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
  }
  return true;
}

void obs_panel_move(int index, const float position[3]) {
  if (index >= 0 && index < panel.count)
    memcpy(panel.buttons[index].center, position, sizeof(panel.buttons[index].center));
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

/// Knobs

void obs_panel_grab(int dial) {
  if (dial < 0 || dial >= panel.dial_count)
    return;
  Dial *d = &panel.dials[dial];
  panel.held = dial + 1;
  panel.held_for = panel.turned = 0.0f;
  d->springs = false;
  d->value = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
}

int obs_panel_held(void) { return panel.held ? panel.grabbed : -1; }

static void turn(Dial *d, float by) {
  const float to = glm_clamp(d->value + by, 0.0f, 1.0f);
  if (to == d->value)
    return;
  d->value = to;
  d->does.set(d->does.argument, to);
  const int notch = (int)floorf(20.0f * to);
  if (notch != d->notch && panel.grabbed < panel.count)
    obs_museum_sound_notch(to, panel.buttons[panel.grabbed].center);
  d->notch = notch;
}

bool obs_panel_turn(bool hold, const float look[2], float wheel, int hovered, float dt) {
  Dial *d = panel.held ? &panel.dials[panel.held - 1] : NULL;
  if (d && !hold) {
    if (panel.turned < 0.004f && panel.held_for < 3.0f * SLIP)
      d->springs = true;
    panel.held = 0;
    d = NULL;
  }
  for (int i = 0; i < panel.dial_count; ++i) {
    Dial *s = &panel.dials[i];
    if (!s->springs)
      continue;
    const float left = s->rest - s->value;
    turn(s, fabsf(left) < 0.004f ? left : left * (1.0f - expf(-11.0f * dt)));
    s->springs = s->value != s->rest;
  }
  if (d) {
    /* To the right and upwards is more, a third of a turn of the head all of it. */
    const float by = (look[0] + look[1]) / 110.0f;
    panel.held_for += dt;
    panel.turned += fabsf(by);
    turn(d, by + 0.04f * wheel);
    return true;
  }
  d = wheel != 0.0f && hovered >= 0 && hovered < panel.count ? dial_of(&panel.buttons[hovered]) : NULL;
  if (!d)
    return false;
  panel.grabbed = hovered;
  d->springs = false;
  d->value = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
  turn(d, 0.04f * wheel);
  return true;
}

const char *obs_panel_hint(int index) {
  const Dial *d = index >= 0 && index < panel.count ? dial_of(&panel.buttons[index]) : NULL;
  if (!d)
    return NULL;
  char value[48];
  const float now = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
  if (d->does.says)
    d->does.says(d->does.argument, now, value, sizeof(value));
  else
    snprintf(value, sizeof(value), "%.0f %%", 100.0 * (double)now);
  snprintf(panel.hint, sizeof(panel.hint), "%s   %s", panel.buttons[index].action.label, value);
  return panel.hint;
}

/* The line follows whoever sets the value: a hand, or anything else. */
static void show_dial(Dial *d, bool hovered, float dt) {
  if (d->pointer == SIZE_MAX)
    return;
  const float now = glm_clamp(d->does.get(d->does.argument), 0.0f, 1.0f);
  const float bright = (hovered ? 5.0f : 1.6f) + 1.2f * now;
  if (fabsf(now - d->shown) < 0.0005f && fabsf(bright - d->glow) < 0.05f)
    return;
  d->shown = now;
  d->glow = obs_ease(d->glow, bright, 14.0f, dt);
  const float a = SWEEP * (2.0f * now - 1.0f);
  mat4 m;
  glm_mat4_copy(d->frame, m);
  glm_rotate_z(m, -a, m);
  glm_translate(m, (vec3){0.0f, KNOB * 0.50f, 0.0245f});
  obs_build_move(d->pointer, m);
  obs_build_shine(d->pointer, LIT, d->glow);
}

/// Pressing

void obs_panel_press(int index) {
  if (index < 0 || index >= panel.count)
    return;
  Button *b = &panel.buttons[index];
  if (dial_of(b))
    panel.grabbed = index;
  if (b->mesh != SIZE_MAX && !dial_of(b)) {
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
    Dial *d = dial_of(b);
    if (d) {
      show_dial(d, i == hovered || panel.held == b->action.argument + 1, dt);
      continue;
    }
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
      m->baseColorFactor[a] = b->idle[a] + (LIT[a] - b->idle[a]) * on * (b->big > 0.0f ? 0.0f : 1.0f);
      m->emissiveFactor[a] = LIT[a] * (1.3f * on + 1.6f * hover);
      m->model[3][a] = b->center[a] - b->normal[a] * (b->big > 0.0f ? 0.35f * b->big : 0.011f) * b->travel;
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
  panel.held = 0;
  obs_panel_update(-1, 10.0f);
}

void obs_panel_clear(void) { memset(&panel, 0, sizeof(panel)); }

void obs_panel_link(ObsMeshLinks *links) {
  for (int i = 0; i < panel.count; ++i)
    (void)obs_mesh_links_add(links, scene, &panel.buttons[i].mesh);
  for (int i = 0; i < panel.dial_count; ++i)
    (void)obs_mesh_links_add(links, scene, &panel.dials[i].pointer);
}
