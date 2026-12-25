/// shatter — things that break under a blow or a weight, and are mended again
#include "shatter.h"
#include "context.h"
#include "fracture.h"
#include "physics.h"
#include "vulkan_setup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern bool scene_topology_dirty;

#define PIECES 26u     /* unless told otherwise */
#define MOST 96u
#define SHARDS 384u    /* lying about; the oldest make room for new ones */
#define EVENTS 16u
#define PUT_AWAY UINT32_MAX

/// Kits

/* The pieces of one geometry, uploaded once and used by all that share it. */
typedef struct {
  Mesh geometry;   /* only where it lives, and its bounds */
  float centre[3];
  float share;     /* of the volume */
  void *hull;
} Part;

typedef struct {
  uint32_t vertex, index, count; /* geometry it was cut from */
  float scale[3];
  Part *parts;
  uint32_t part_count;
  float volume;
} Kit;

static struct {
  Kit *kits;
  size_t count, room;
  uint32_t breaks;
  ObsShatterEvent events[EVENTS];
  uint32_t head, tail;
} s_shatter;

static void size_of(const Mesh *m, float size[3]) {
  for (int a = 0; a < 3; ++a)
    size[a] = fabsf(m->aabbMax[a] - m->aabbMin[a]) *
              glm_vec3_norm((float *)m->model[a]);
}

static Kit *kit_of(const Mesh *m);

ObsBody obs_shatter_body(const Mesh *m) {
  const ObsPbr look = {
      .color = {m->baseColorFactor[0], m->baseColorFactor[1], m->baseColorFactor[2]},
      .metallic = m->metallicFactor,
      .roughness = m->roughnessFactor,
      .transmission = m->transmissionFactor,
      .ior = m->ior};
  ObsBody body = {.matter = obs_matter_from_pbr(&look, physics_mesh_surface(m)),
                  .damping = 6.0f};
  size_of(m, body.size);
  /* Much smaller than its bounds, yet not flat: a shell. A tube says how thick. */
  const Kit *kit = kit_of(m);
  const float *s = body.size, thin = fminf(fminf(s[0], s[1]), s[2]);
  const float large = fmaxf(fmaxf(s[0], s[1]), s[2]);
  const float filled = kit ? kit->volume * kit->scale[0] * kit->scale[1] * kit->scale[2] /
                                 (s[0] * s[1] * s[2]) : 1.0f;
  if (filled < 0.35f && thin > 0.12f * large)
    body.wall = filled * thin / GLM_PIf;
  return body;
}

static Kit *kit_of(const Mesh *m) {
  for (size_t i = 0; i < s_shatter.count; ++i) {
    Kit *k = &s_shatter.kits[i];
    bool same = k->vertex == m->megaBaseVertex && k->index == m->megaBaseIndex &&
                k->count == m->indexCount;
    for (int a = 0; same && a < 3; ++a) {
      const float s = glm_vec3_norm((float *)m->model[a]);
      same = fabsf(s - k->scale[a]) <= 0.01f * s;
    }
    if (same)
      return k;
  }
  return NULL;
}

/* Few enough corners for the physics, spread over the piece. */
static void *hull_of(const ObsPiece *p, const float scale[3]) {
  float points[96][3];
  uint32_t n = 0;
  const uint32_t step = p->count / 96u + 1u;
  for (uint32_t i = 0; i < p->count && n < 90u; i += step, ++n)
    for (int a = 0; a < 3; ++a)
      points[n][a] = p->vertices[i].pos[a] * scale[a];
  for (int side = 0; side < 6; ++side) { /* never without its far ends */
    const int a = side / 2;
    const float sign = side % 2 ? 1.0f : -1.0f;
    uint32_t far = 0;
    for (uint32_t i = 1; i < p->count; ++i)
      if (p->vertices[i].pos[a] * sign > p->vertices[far].pos[a] * sign)
        far = i;
    for (int b = 0; b < 3; ++b)
      points[n][b] = p->vertices[far].pos[b] * scale[b];
    ++n;
  }
  return physics_hull_create((const float(*)[3])points, n);
}

static void part_free(Part *p) { physics_hull_free(p->hull); }

static bool part_make(Part *part, const ObsPiece *p, const float scale[3],
                      float volume, bool inward) {
  *part = (Part){.share = p->volume / volume};
  memcpy(part->centre, p->centre, sizeof(part->centre));
  uint32_t *index = malloc(p->count * sizeof(*index));
  if (!index)
    return false;
  for (uint32_t i = 0; i < p->count; ++i)
    index[i] = inward && i % 3 ? i + (i % 3 == 1 ? 1 : -1) : i;
  const bool ok = obs_renderer_upload(&part->geometry, p->vertices, p->count, index,
                                      p->count);
  free(index);
  glm_vec3_copy((float *)p->low, part->geometry.aabbMin);
  glm_vec3_copy((float *)p->high, part->geometry.aabbMax);
  if (ok)
    part->hull = hull_of(p, scale);
  return ok;
}

static Kit *kit_make(const Mesh *m, uint32_t wanted) {
  if (m->megaBaseVertex == UINT32_MAX || m->megaBaseIndex == UINT32_MAX ||
      !m->indexCount || m->jointCount || m->morphCount)
    return NULL; /* what bends has no one shape to cut */
  if (s_shatter.count == s_shatter.room) {
    const size_t room = s_shatter.room ? s_shatter.room * 2 : 16;
    Kit *more = realloc(s_shatter.kits, room * sizeof(*more));
    if (!more)
      return NULL;
    s_shatter.kits = more;
    s_shatter.room = room;
  }
  Kit kit = {.vertex = m->megaBaseVertex, .index = m->megaBaseIndex,
             .count = m->indexCount};
  for (int a = 0; a < 3; ++a)
    kit.scale[a] = glm_vec3_norm((float *)m->model[a]);
  Vertex *vertices = malloc((size_t)m->vertexCount * sizeof(*vertices));
  uint32_t *indices = malloc((size_t)m->indexCount * sizeof(*indices));
  ObsPiece pieces[MOST];
  uint32_t n = 0;
  if (vertices && indices &&
      megaBufferReadbackRange(&context, context.megaVertexBuffer,
                              (VkDeviceSize)m->megaBaseVertex * sizeof(*vertices),
                              (VkDeviceSize)m->vertexCount * sizeof(*vertices),
                              vertices) &&
      megaBufferReadbackRange(&context, context.megaIndexBuffer,
                              (VkDeviceSize)m->megaBaseIndex * sizeof(*indices),
                              (VkDeviceSize)m->indexCount * sizeof(*indices),
                              indices)) {
    /* Timber splits along its length, everything else any way it likes. */
    const ObsBody body = obs_shatter_body(m);
    const bool fibrous = body.matter.density < 1000.0f && body.matter.young > 2.0e9f;
    int grain = 0;
    for (int a = 1; a < 3; ++a)
      if (body.size[a] > body.size[grain])
        grain = a;
    n = obs_fracture(vertices, m->vertexCount, indices, m->indexCount,
                     wanted ? (wanted < MOST ? wanted : MOST) : PIECES,
                     fibrous ? grain : -1, 6.0f, 7u + m->indexCount, pieces);
  }
  float six = 0.0f; /* which way its triangles face */
  for (uint32_t i = 0; n && i + 2 < m->indexCount; i += 3) {
    vec3 c;
    glm_vec3_cross(vertices[indices[i + 1]].pos, vertices[indices[i + 2]].pos, c);
    six += glm_vec3_dot(vertices[indices[i]].pos, c);
  }
  free(vertices);
  free(indices);
  kit.volume = fabsf(six) / 6.0f;
  kit.parts = n ? calloc(n, sizeof(*kit.parts)) : NULL;
  bool ok = kit.parts != NULL;
  for (uint32_t i = 0; ok && i < n; ++i) {
    ok = part_make(&kit.parts[i], &pieces[i], kit.scale, kit.volume, six < 0.0f);
    kit.part_count += ok;
  }
  obs_fracture_free(pieces, n);
  if (kit.part_count)
    flushUploadStagingBuffer(&context);
  if (!ok) {
    for (uint32_t i = 0; i < kit.part_count; ++i)
      part_free(&kit.parts[i]);
    free(kit.parts);
    return NULL;
  }
  s_shatter.kits[s_shatter.count] = kit;
  return &s_shatter.kits[s_shatter.count++];
}

bool obs_shatter_prepare(size_t mesh, uint32_t pieces) {
  if (!scene || mesh >= scene->meshes.count)
    return false;
  const Mesh *m = &scene->meshes.items[mesh];
  return kit_of(m) || kit_make(m, pieces);
}

/// Shards

static int32_t shelf(void) {
  for (int32_t i = 0; i < scene->tree.count; ++i)
    if (!strcmp(scene->tree.nodes[i].name, "Shards"))
      return i;
  return scene_tree_add_node(&scene->tree, "Shards", scene->tree.root, -1);
}

/* A mesh to be a shard: one put away, else a new one, else the oldest. */
static size_t shard_take(const Mesh *like) {
  size_t live = 0, oldest = SIZE_MAX;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    if (!m->shard_of)
      continue;
    if (m->shard_of == PUT_AWAY)
      return i;
    ++live;
    if (oldest == SIZE_MAX || m->shard_of < scene->meshes.items[oldest].shard_of)
      oldest = i;
  }
  const int32_t under = live < SHARDS && scene->tree.count < SCENE_TREE_MAX_NODES - 64
                            ? shelf() : -1;
  if (under < 0 || !meshes_reserve(&scene->meshes, scene->meshes.count + 1))
    return oldest;
  Mesh fresh = *like;
  fresh.name = strdup("Shard");
  fresh.foreign_identity = 0;
  fresh.physics_body_id = 0;
  if (!fresh.name || !meshes_append_prepared(&scene->meshes, &fresh, 1)) {
    free(fresh.name);
    return oldest;
  }
  const size_t at = scene->meshes.count - 1;
  const int32_t node = scene_tree_add_node(&scene->tree, "Shard", under, (int32_t)at);
  scene->meshes.items[at].node = node < 0 ? NULL : (void *)(uintptr_t)node;
  return at;
}

static void shard_put_away(Mesh *m) {
  physics_destroy_body(m);
  m->visible = false;
  m->shard_of = PUT_AWAY;
}

static void shard_dress(Mesh *m, const Mesh *whole, const Part *part,
                        uint32_t number) {
  physics_destroy_body(m);
  const Mesh was = *m;
  *m = *whole;
  m->name = was.name;
  m->node = was.node;
  m->foreign_identity = was.foreign_identity;
  m->texture = whole->texture;
  m->looseEdges = NULL;
  m->looseEdgeCount = 0;
  m->morph_data = NULL;
  m->bone_overrides = NULL;
  m->bone_override_capacity = 0;
  m->physics_body_id = 0;
  m->toughness = 0.0f;
  m->broken = 0;
  m->shard_of = number;
  m->visible = true;
  m->outlined = false;
  const Mesh *g = &part->geometry;
  m->megaBaseVertex = g->megaBaseVertex;
  m->megaBaseIndex = g->megaBaseIndex;
  m->vertexCount = g->vertexCount;
  m->indexCount = g->indexCount;
  m->meshletCount = g->meshletCount;
  m->megaBaseMeshlet = g->megaBaseMeshlet;
  m->megaBaseMeshletVertex = g->megaBaseMeshletVertex;
  m->megaBaseMeshletTriangle = g->megaBaseMeshletTriangle;
  glm_vec3_copy((float *)g->aabbMin, m->aabbMin);
  glm_vec3_copy((float *)g->aabbMax, m->aabbMax);
  glm_translate(m->model, (float *)part->centre);
  glm_mat4_copy(m->model, m->local_transform);
}

/* Nothing keeps asleep on what is no longer there. */
static void wake_around(const float at[3], float reach) {
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    Mesh *m = &scene->meshes.items[i];
    if (m->physics_body_id && m->mass > 0.0f &&
        glm_vec3_distance2((float *)at, m->model[3]) < reach * reach)
      (void)physics_mesh_set_active(m, true);
  }
}

/// Breaking

static bool break_it(size_t index, const float at[3], const float blow[3],
                     float energy) {
  if (!scene || index >= scene->meshes.count || scene->meshes.items[index].broken)
    return false;
  const Kit *found = kit_of(&scene->meshes.items[index]);
  if (!found)
    found = kit_make(&scene->meshes.items[index], 0);
  if (!found)
    return false;
  const Kit kit = *found;
  const uint32_t number = ++s_shatter.breaks;
  Mesh whole = scene->meshes.items[index]; /* the array may move below */
  const ObsBody body = obs_shatter_body(&whole);
  const ObsSurface surface = physics_mesh_surface(&whole);
  float v[3] = {0}, spin[3] = {0}, size[3];
  (void)physics_mesh_get_velocity(&whole, false, v);
  (void)physics_mesh_get_velocity(&whole, true, spin);
  size_of(&whole, size);
  const float across = glm_vec3_norm(size);
  const float volume = kit.volume * kit.scale[0] * kit.scale[1] * kit.scale[2];
  const float mass = whole.mass > 0.0f ? whole.mass : volume * body.matter.density;
  vec3 middle, hit;
  glm_vec3_center(whole.aabbMin, whole.aabbMax, middle);
  glm_mat4_mulv3(whole.model, middle, 1.0f, middle);
  glm_vec3_copy(at ? (float *)at : middle, hit);

  Mesh *source = &scene->meshes.items[index];
  source->broken = number;
  source->visible = false;
  (void)physics_mesh_set_present(source, false);

  ObsShatterEvent event = {.energy = energy, .toughness = whole.toughness,
                           .whole = body, .all = kit.part_count};
  glm_vec3_copy(hit, event.at);
  float heard[OBS_SHATTER_HEARD] = {0};
  for (uint32_t i = 0; i < kit.part_count; ++i) {
    const Part *part = &kit.parts[i];
    const size_t slot = shard_take(&whole);
    if (slot == SIZE_MAX)
      break;
    Mesh *m = &scene->meshes.items[slot];
    shard_dress(m, &whole, part, number);
    m->mass = fmaxf(mass * part->share, 0.002f);
    m->friction = 0.55f;
    m->restitution = fminf(0.12f + 0.5f * expf(-120.0f * body.matter.loss), 0.45f);
    if (!physics_mesh_set_hull(m, part->hull, surface)) {
      /* Too thin for a hull: a box that is as large. */
      m->collider_type = 1;
      if (physics_rebuild_mesh(m))
        (void)physics_mesh_set_surface(m, surface);
    }
    /* So thin that it could be on either side of a floor from step to step. */
    (void)physics_mesh_set_motion_quality(m, 1);
    m->collider_type = 0; /* its body is made here, not from numbers */

    /* Those near the blow fly with it, the others just come apart. */
    vec3 away, arm, turning, speed;
    glm_vec3_sub(m->model[3], hit, away);
    glm_vec3_sub(m->model[3], middle, arm);
    glm_vec3_cross(spin, arm, turning);
    glm_vec3_add(v, turning, speed);
    const float far = glm_vec3_norm(away);
    const float near = expf(-3.5f * far / across);
    const float force = blow ? glm_vec3_norm((float *)blow) : 0.0f;
    if (blow)
      glm_vec3_muladds((float *)blow, 0.55f * near, speed);
    if (far > 1.0e-4f)
      glm_vec3_muladds(away, (0.25f + 0.16f * force * near) / far, speed);
    const float most = 14.0f, now = glm_vec3_norm(speed);
    if (now > most)
      glm_vec3_scale(speed, most / now, speed);
    (void)physics_mesh_set_velocity(m, false, speed);
    const float tumble = fminf(0.6f * force * near, 9.0f);
    (void)physics_mesh_set_velocity(
        m, true,
        (float[]){spin[0] + tumble * sinf(5.1f * (float)i),
                  spin[1] + tumble * sinf(3.7f * (float)i + 1.0f),
                  spin[2] + tumble * sinf(4.3f * (float)i + 2.0f)});
    markMeshDirty(&context, (uint32_t)slot);

    uint32_t k = OBS_SHATTER_HEARD; /* keep the largest, in order */
    while (k && part->share > heard[k - 1])
      --k;
    if (k < OBS_SHATTER_HEARD) {
      for (uint32_t j = OBS_SHATTER_HEARD - 1; j > k; --j) {
        heard[j] = heard[j - 1];
        event.pieces[j] = event.pieces[j - 1];
      }
      heard[k] = part->share;
      event.pieces[k] = body;
      size_of(m, event.pieces[k].size);
      event.count += event.count < OBS_SHATTER_HEARD;
    }
  }
  wake_around(middle, across + 0.6f);
  scene_bump_mesh_revision(scene);
  markMeshesSSBODirty(&context);
  scene_topology_dirty = true;
  if (s_shatter.head - s_shatter.tail == EVENTS)
    ++s_shatter.tail;
  s_shatter.events[s_shatter.head++ % EVENTS] = event;
  return true;
}

bool obs_shatter(size_t mesh, const float at[3], const float blow[3]) {
  if (!scene || mesh >= scene->meshes.count)
    return false;
  const Mesh *m = &scene->meshes.items[mesh];
  const ObsBody body = obs_shatter_body(m);
  const float usual = m->toughness > 0.0f ? m->toughness : obs_body_toughness(&body);
  return break_it(mesh, at, blow, usual * 1.5f);
}

bool obs_shatter_press(size_t mesh, float newtons) {
  if (!scene || mesh >= scene->meshes.count)
    return false;
  const Mesh *m = &scene->meshes.items[mesh];
  if (m->toughness <= 0.0f || m->broken)
    return false;
  const ObsBody body = obs_shatter_body(m);
  return newtons > obs_body_strength(&body, m->toughness) &&
         break_it(mesh, NULL, NULL, m->toughness);
}

bool obs_shatter_mend(size_t mesh) {
  if (!scene || mesh >= scene->meshes.count || !scene->meshes.items[mesh].broken)
    return false;
  Mesh *whole = &scene->meshes.items[mesh];
  for (size_t i = 0; i < scene->meshes.count; ++i)
    if (scene->meshes.items[i].shard_of == whole->broken)
      shard_put_away(&scene->meshes.items[i]);
  whole->broken = 0;
  whole->visible = true;
  (void)physics_mesh_set_present(whole, true);
  markMeshesSSBODirty(&context);
  scene_topology_dirty = true;
  return true;
}

/// Watching

static Mesh *fragile(uint32_t body, size_t *index) {
  for (size_t i = 0; body && i < scene->meshes.count; ++i) {
    Mesh *m = &scene->meshes.items[i];
    if (m->physics_body_id != body)
      continue;
    *index = i;
    return m->toughness > 0.0f && !m->broken ? m : NULL;
  }
  return NULL;
}

static void take_blows(void) {
  const PhysicsImpact *impacts;
  const size_t count = physics_impacts(&impacts);
  for (size_t i = 0; i < count; ++i) {
    const PhysicsImpact hit = impacts[i];
    const float energy = physics_impact_energy(&hit);
    if (energy < 0.05f)
      continue;
    float spent = 0.0f;
    for (int side = 0; side < 2; ++side) {
      size_t index;
      const Mesh *m = fragile(hit.body[side], &index);
      if (!m || energy < m->toughness)
        continue;
      /* The other one was thrown back as if this had held; it did not. */
      const float sign = side ? 1.0f : -1.0f;
      const float heavy = hit.weighs[!side], own = hit.weighs[side];
      const float gain = isinf(heavy) ? 0.35f : heavy / (heavy + (isinf(own) ? 0.0f : own));
      vec3 blow;
      glm_vec3_scale((float *)hit.normal, sign * hit.speed * gain, blow);
      (void)physics_set_velocity(hit.body[side], hit.velocity[side]);
      const float toughness = m->toughness;
      if (break_it(index, hit.at, blow, energy))
        spent += toughness;
    }
    if (spent <= 0.0f)
      continue;
    const float left = sqrtf(fmaxf(1.0f - spent / energy, 0.0f));
    for (int side = 0; side < 2; ++side) {
      if (isinf(hit.weighs[side]))
        continue;
      const float share = isinf(hit.weighs[!side])
                              ? 1.0f : hit.weighs[!side] / (hit.weighs[0] + hit.weighs[1]);
      vec3 v;
      glm_vec3_copy((float *)hit.velocity[side], v);
      glm_vec3_muladds((float *)hit.normal,
                       (side ? 1.0f : -1.0f) * hit.speed * share * (1.0f - left), v);
      (void)physics_set_velocity(hit.body[side], v);
    }
  }
}

static int from_above(const void *a, const void *b) {
  const float x = ((const PhysicsRest *)a)->height, y = ((const PhysicsRest *)b)->height;
  return (x < y) - (x > y);
}

/* Everything hands its own weight, and what lies on it, to what it lies on. */
static void take_weights(void) {
  static struct { uint32_t body; float load; } s_load[2048];
  static PhysicsRest s_rests[1024];
  const PhysicsRest *rests;
  size_t count = physics_rests(&rests);
  if (!count)
    return;
  bool any = false;
  for (size_t i = 0; i < scene->meshes.count && !any; ++i)
    any = scene->meshes.items[i].toughness > 0.0f && !scene->meshes.items[i].broken;
  if (!any)
    return;
  float gravity[3];
  if (!physics_get_gravity(gravity))
    return;
  const float pull = glm_vec3_norm(gravity);
  count = count < 1024 ? count : 1024;
  memcpy(s_rests, rests, count * sizeof(*s_rests));
  qsort(s_rests, count, sizeof(*s_rests), from_above);
  memset(s_load, 0, sizeof(s_load));
#define SLOT(id) ({                                                            \
  uint32_t h = (id) * 2654435761u >> 21;                                       \
  while (s_load[h].body && s_load[h].body != (id))                             \
    h = (h + 1u) % 2048u;                                                      \
  s_load[h].body = (id);                                                       \
  h; })
  for (size_t i = 0; i < count;) {
    size_t end = i + 1; /* all that hold up the same one */
    while (end < count && s_rests[end].height == s_rests[i].height &&
           s_rests[end].upper == s_rests[i].upper)
      ++end;
    const float load = s_load[SLOT(s_rests[i].upper)].load + s_rests[i].weighs * pull;
    for (size_t k = i; k < end; ++k)
      s_load[SLOT(s_rests[k].lower)].load += load / (float)(end - i);
    i = end;
  }
#undef SLOT
  for (size_t i = 0; i < 2048; ++i) {
    size_t index;
    if (s_load[i].load > 0.0f && fragile(s_load[i].body, &index))
      (void)obs_shatter_press(index, s_load[i].load);
  }
}

void obs_shatter_update(void) {
  if (!scene || !physics_is_initialized())
    return;
  take_weights();
  take_blows();
}

bool obs_shatter_poll(ObsShatterEvent *event) {
  if (s_shatter.head == s_shatter.tail)
    return false;
  *event = s_shatter.events[s_shatter.tail++ % EVENTS];
  return true;
}

void obs_shatter_shutdown(void) {
  for (size_t i = 0; i < s_shatter.count; ++i) {
    for (uint32_t k = 0; k < s_shatter.kits[i].part_count; ++k)
      part_free(&s_shatter.kits[i].parts[k]);
    free(s_shatter.kits[i].parts);
  }
  free(s_shatter.kits);
  memset(&s_shatter, 0, sizeof(s_shatter));
}
