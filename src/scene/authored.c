/// authored — what was edited by hand stays, whatever scripts write over it
#include "authored.h"
#include "physics.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/// Fields

/* Numbers a script may keep writing. Everything else about a mesh belongs to
 * whoever set it last. */
enum {
  PLACE = 0,        /* 3 */
  TINT = 3,         /* 4 */
  GLOW = 7,         /* 3 */
  STRENGTH = 10,
  ROUGHNESS = 11,
  METAL = 12,
  THROUGH = 13,     /* how much light passes */
  THICKNESS = 14,
  FIELDS = 15
};

typedef struct {
  size_t mesh;
  /* What the script had when it was chosen, the choice, what was put into the
   * mesh last, and what the script had written there. */
  float scripted[FIELDS], chosen[FIELDS], shown[FIELDS], raw[FIELDS];
  uint32_t mask; /* the fields that were chosen */
  mat3 axes_raw, axes_shown, turn; /* turn * raw = shown */
  bool turned;
  bool visible_left, hidden_set, hidden;
} Authored;

static struct {
  Authored *items; /* the edited ones; while editing, every mesh */
  size_t count;
  ObsMeshLinks links;
} s_all;

static float *field(Mesh *m, int i) {
  if (i < TINT)
    return &m->model[3][i];
  if (i < GLOW)
    return &m->baseColorFactor[i - TINT];
  if (i < STRENGTH)
    return &m->emissiveFactor[i - GLOW];
  switch (i) {
  case STRENGTH:  return &m->emissiveStrength;
  case ROUGHNESS: return &m->roughnessFactor;
  case METAL:     return &m->metallicFactor;
  case THROUGH:   return &m->transmissionFactor;
  default:        return &m->thicknessFactor;
  }
}

/* `from` is what the script had when `to` was chosen instead. A place shifts;
 * more of something adds to it, and less of it scales it, down to nothing. */
static float carry(int i, float now, float from, float to) {
  if (now == from)
    return to;
  if (i < TINT)
    return now + (to - from);
  const float value =
      to >= from || from <= 0.0f ? now + (to - from) : now * (to / from);
  const bool share = i < GLOW || (i >= ROUGHNESS && i < THICKNESS);
  return share ? fminf(fmaxf(value, 0.0f), fmaxf(to, 1.0f)) : fmaxf(value, 0.0f);
}

/* Physics and models put their meshes where they themselves are, and those are
 * what gets moved in the editor. */
static bool placed_by_other(const Scene *s, size_t mesh) {
  if (physics_mesh_has_body(&s->meshes.items[mesh]))
    return true;
  for (size_t i = 0; i < s->gltf_instance_count; ++i)
    if (mesh - s->gltf_instances[i].mesh_start_index <
        s->gltf_instances[i].mesh_count)
      return true;
  return false;
}

/// Editing

static void clear_items(void) {
  free(s_all.items);
  s_all.items = NULL;
  s_all.count = 0;
  obs_mesh_links_clear(&s_all.links);
}

bool obs_authored_begin(Scene *s) {
  Authored *all = calloc(s->meshes.count ? s->meshes.count : 1, sizeof(*all));
  if (!all)
    return false;
  /* `mask` keeps meaning "chosen before" until the end is known. */
  for (size_t i = 0; i < s_all.count; ++i)
    if (s_all.items[i].mesh < s->meshes.count)
      all[s_all.items[i].mesh] = s_all.items[i];
  for (size_t i = 0; i < s->meshes.count; ++i) {
    Authored *a = &all[i];
    Mesh *m = &s->meshes.items[i];
    a->mesh = i;
    a->visible_left = m->visible;
    for (int f = 0; f < FIELDS; ++f) {
      a->shown[f] = *field(m, f);
      if (!(a->mask >> f & 1u))
        a->raw[f] = a->shown[f];
    }
    glm_mat4_pick3(m->model, a->axes_shown);
    if (!a->turned)
      glm_mat3_copy(a->axes_shown, a->axes_raw);
  }
  const size_t count = s->meshes.count;
  clear_items();
  s_all.items = all;
  s_all.count = count;
  for (size_t i = 0; i < count; ++i)
    if (!obs_mesh_links_add(&s_all.links, s, &all[i].mesh)) {
      clear_items();
      return false;
    }
  return true;
}

size_t obs_authored_end(Scene *s) {
  (void)obs_mesh_links_resolve(&s_all.links, s, SIZE_MAX);
  size_t kept = 0;
  for (size_t i = 0; i < s_all.count; ++i) {
    Authored a = s_all.items[i];
    if (a.mesh >= s->meshes.count)
      continue; /* taken out of the scene */
    Mesh *m = &s->meshes.items[a.mesh];
    const bool elsewhere = placed_by_other(s, a.mesh);
    for (int f = elsewhere ? TINT : 0; f < FIELDS; ++f) {
      const float now = *field(m, f);
      if (now == a.shown[f])
        continue;
      a.chosen[f] = a.shown[f] = now;
      a.scripted[f] = a.raw[f];
      a.mask = now == a.scripted[f] ? a.mask & ~(1u << f) : a.mask | 1u << f;
    }
    mat3 axes;
    glm_mat4_pick3(m->model, axes);
    if (!elsewhere && memcmp(axes, a.axes_shown, sizeof(axes))) {
      glm_mat3_copy(axes, a.axes_shown);
      a.turned = memcmp(axes, a.axes_raw, sizeof(axes)) != 0 &&
                 fabsf(glm_mat3_det(a.axes_raw)) > 1.0e-12f;
      if (a.turned) {
        mat3 back;
        glm_mat3_inv(a.axes_raw, back);
        glm_mat3_mul(axes, back, a.turn);
      }
    }
    if (m->visible != a.visible_left) {
      a.hidden_set = !a.hidden_set; /* put back: the script decides again */
      a.hidden = !m->visible;
    }
    if (a.mask || a.turned || a.hidden_set)
      s_all.items[kept++] = a;
  }
  obs_mesh_links_clear(&s_all.links);
  s_all.count = kept;
  if (!kept)
    clear_items();
  else {
    Authored *less = realloc(s_all.items, kept * sizeof(*less));
    if (less)
      s_all.items = less;
  }
  return kept;
}

/// Playing

void obs_authored_apply(Scene *s, void (*changed)(size_t mesh)) {
  for (size_t i = 0; i < s_all.count; ++i) {
    Authored *a = &s_all.items[i];
    if (a->mesh >= s->meshes.count)
      continue;
    Mesh *m = &s->meshes.items[a->mesh];
    bool wrote = false, moved = false;
    for (int f = 0; f < FIELDS; ++f) {
      float *value = field(m, f);
      if (!(a->mask >> f & 1u) || *value == a->shown[f])
        continue; /* the script left it alone */
      a->raw[f] = *value;
      a->shown[f] = carry(f, *value, a->scripted[f], a->chosen[f]);
      wrote |= *value != a->shown[f];
      moved |= f < TINT;
      *value = a->shown[f];
    }
    if (a->turned) {
      mat3 axes;
      glm_mat4_pick3(m->model, axes);
      if (memcmp(axes, a->axes_shown, sizeof(axes))) {
        glm_mat3_copy(axes, a->axes_raw);
        glm_mat3_mul(a->turn, axes, a->axes_shown);
        glm_mat4_ins3(a->axes_shown, m->model);
        wrote = moved = true;
      }
    }
    if (a->hidden_set && m->visible == a->hidden) {
      m->visible = !a->hidden;
      wrote = true;
    }
    if (moved)
      glm_mat4_copy(m->model, m->local_transform);
    if (wrote && changed)
      changed(a->mesh);
  }
}

static Authored *find(size_t mesh) {
  for (size_t i = 0; i < s_all.count; ++i)
    if (s_all.items[i].mesh == mesh)
      return &s_all.items[i];
  return NULL;
}

void obs_authored_follow(size_t mesh, float position[3], float glow[3],
                         float *strength) {
  const Authored *a = find(mesh);
  if (!a)
    return;
  for (int i = 0; i < 3; ++i) {
    if (position && a->mask >> (PLACE + i) & 1u)
      position[i] = carry(PLACE + i, position[i], a->scripted[PLACE + i],
                          a->chosen[PLACE + i]);
    if (glow && a->mask >> (GLOW + i) & 1u)
      glow[i] = carry(GLOW + i, glow[i], a->scripted[GLOW + i],
                      a->chosen[GLOW + i]);
  }
  /* What comes from the script is brighter than the mesh by some factor. */
  if (strength && a->mask >> STRENGTH & 1u && a->scripted[STRENGTH] > 0.0f)
    *strength *= a->chosen[STRENGTH] / a->scripted[STRENGTH];
}

void obs_authored_repaint(size_t mesh) {
  Authored *a = find(mesh);
  if (!a)
    return;
  a->hidden_set = false;
  a->mask &= ~(15u << TINT | 1u << ROUGHNESS | 1u << METAL | 1u << THROUGH |
               1u << THICKNESS);
}

void obs_authored_clear(void) { clear_items(); }
