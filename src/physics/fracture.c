/// fracture — a closed mesh cut into the pieces it would break into
#include "fracture.h"
#include "flat_fill.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/// Chance

static float chance(uint32_t *state) {
  *state ^= *state << 13;
  *state ^= *state >> 17;
  *state ^= *state << 5;
  return (float)(*state >> 8) / 16777216.0f;
}

/// Triangles

typedef struct {
  Vertex *items;
  uint32_t count, room;
} Soup;

static bool soup_room(Soup *s, uint32_t more) {
  if (s->count + more <= s->room)
    return true;
  uint32_t room = s->room ? s->room : 384;
  while (room < s->count + more)
    room *= 2;
  Vertex *items = realloc(s->items, room * sizeof(*items));
  if (!items)
    return false;
  s->items = items;
  s->room = room;
  return true;
}

static void between(const Vertex *a, const Vertex *b, float t, Vertex *out) {
  *out = *a;
  glm_vec3_lerp((float *)a->pos, (float *)b->pos, t, out->pos);
  glm_vec4_lerp((float *)a->color, (float *)b->color, t, out->color);
  glm_vec3_lerp((float *)a->normal, (float *)b->normal, t, out->normal);
  glm_vec3_normalize(out->normal);
  glm_vec2_lerp((float *)a->texCoord, (float *)b->texCoord, t, out->texCoord);
  glm_vec3_lerp((float *)a->tangent, (float *)b->tangent, t, out->tangent);
}

/// Cutting

/* The new face lies in this plane; `u` and `v` run along it. */
typedef struct {
  vec3 normal, u, v, origin;
  float fine; /* metres to a unit of height */
  const Vertex *like;
  Soup *into;
} Face;

static bool put(void *user, float x, float y) {
  const Face *f = user;
  if (!soup_room(f->into, 1))
    return false;
  Vertex *p = &f->into->items[f->into->count++];
  *p = *f->like;
  y *= f->fine;
  for (int a = 0; a < 3; ++a)
    p->pos[a] = f->origin[a] + f->u[a] * x + f->v[a] * y;
  glm_vec3_copy((float *)f->normal, p->normal);
  glm_vec4((float *)f->u, 1.0f, p->tangent);
  p->texCoord[0] = x;
  p->texCoord[1] = y;
  return true;
}

typedef struct { vec3 normal; float away; } Plane;

/* The part of `t` behind the plane, as a polygon; `ends` is where it leaves and
 * returns, when the plane goes through. Returns its corners. */
static int behind(const Vertex *t, const Plane *plane, Vertex left[4],
                  Vertex ends[2], bool *through) {
  float d[3];
  int n = 0;
  *through = false;
  for (int k = 0; k < 3; ++k)
    d[k] = glm_vec3_dot((float *)plane->normal, (float *)t[k].pos) - plane->away;
  for (int k = 0; k < 3; ++k) {
    const int next = (k + 1) % 3;
    if (d[k] <= 0.0f)
      left[n++] = t[k];
    if ((d[k] <= 0.0f) == (d[next] <= 0.0f))
      continue;
    /* Always from the kept side, so that neighbours find the same point. */
    const int a = d[k] <= 0.0f ? k : next, b = a == k ? next : k;
    between(&t[a], &t[b], d[a] / (d[a] - d[b]), &left[n]);
    if (ends)
      ends[a == k ? 0 : 1] = left[n];
    ++n;
    *through = true;
  }
  return n;
}

static bool clip(const Soup *from, const Plane *plane, Soup *to) {
  to->count = 0;
  if (!soup_room(to, from->count * 2))
    return false;
  for (uint32_t i = 0; i + 2 < from->count; i += 3) {
    Vertex left[4];
    bool through;
    const int n = behind(&from->items[i], plane, left, NULL, &through);
    for (int k = 2; k < n; ++k) {
      to->items[to->count++] = left[0];
      to->items[to->count++] = left[k - 1];
      to->items[to->count++] = left[k];
    }
  }
  return true;
}

/* What the plane shows of the inside of the whole. */
static bool section(const Soup *whole, const Plane *plane, float size,
                    ObsFlatEdges *lines, Soup *to) {
  Face face = {.fine = size / 65536.0f, .into = to, .like = &whole->items[0]};
  glm_vec3_copy((float *)plane->normal, face.normal);
  glm_vec3_scale((float *)plane->normal, plane->away, face.origin);
  glm_vec3_ortho((float *)plane->normal, face.u);
  glm_vec3_normalize(face.u);
  glm_vec3_cross((float *)plane->normal, face.u, face.v);
  to->count = 0;
  lines->count = 0;
  for (uint32_t i = 0; i + 2 < whole->count; i += 3) {
    Vertex left[4], ends[2];
    bool through;
    (void)behind(&whole->items[i], plane, left, ends, &through);
    if (!through)
      continue;
    float flat[2][2];
    for (int e = 0; e < 2; ++e) {
      vec3 at;
      glm_vec3_sub(ends[e].pos, face.origin, at);
      flat[e][0] = glm_vec3_dot(at, face.u);
      flat[e][1] = roundf(glm_vec3_dot(at, face.v) / face.fine);
    }
    obs_flat_line(lines, flat[1][0], flat[1][1], flat[0][0], flat[0][1]);
  }
  return obs_flat_fill(lines, put, &face);
}

/// Pieces

float obs_fracture_volume(const Vertex *v, uint32_t count) {
  float six = 0.0f;
  for (uint32_t i = 0; i + 2 < count; i += 3) {
    vec3 c;
    glm_vec3_cross((float *)v[i + 1].pos, (float *)v[i + 2].pos, c);
    six += glm_vec3_dot((float *)v[i].pos, c);
  }
  return six / 6.0f;
}

static bool finish(const Soup *s, const vec3 around, float least, ObsPiece *out) {
  if (s->count < 12)
    return false;
  vec3 low, high, centre = {0.0f, 0.0f, 0.0f};
  float volume = 0.0f;
  glm_vec3_fill(low, FLT_MAX);
  glm_vec3_fill(high, -FLT_MAX);
  /* Measured from nearby, where small volumes are not lost in large numbers. */
  for (uint32_t i = 0; i < s->count; i += 3) {
    vec3 p[3], c;
    for (int k = 0; k < 3; ++k) {
      glm_vec3_minv(low, s->items[i + k].pos, low);
      glm_vec3_maxv(high, s->items[i + k].pos, high);
      glm_vec3_sub(s->items[i + k].pos, (float *)around, p[k]);
    }
    glm_vec3_cross(p[1], p[2], c);
    const float part = glm_vec3_dot(p[0], c) / 6.0f;
    volume += part;
    for (int k = 0; k < 3; ++k)
      glm_vec3_muladds(p[k], part / 4.0f, centre);
  }
  if (volume < least)
    return false;
  glm_vec3_divs(centre, volume, centre);
  glm_vec3_add(centre, (float *)around, centre);
  *out = (ObsPiece){.vertices = malloc(s->count * sizeof(Vertex)),
                    .count = s->count, .volume = volume};
  if (!out->vertices)
    return false;
  memcpy(out->vertices, s->items, s->count * sizeof(Vertex));
  for (uint32_t i = 0; i < s->count; ++i)
    glm_vec3_sub(out->vertices[i].pos, centre, out->vertices[i].pos);
  glm_vec3_copy(centre, out->centre);
  glm_vec3_sub(low, centre, out->low);
  glm_vec3_sub(high, centre, out->high);
  return true;
}

void obs_fracture_free(ObsPiece *pieces, uint32_t count) {
  for (uint32_t i = 0; i < count; ++i) {
    free(pieces[i].vertices);
    pieces[i] = (ObsPiece){0};
  }
}

/* Somewhere on the mesh, any part of its area as likely as any other. */
static void on_mesh(const Soup *whole, const float *areas, uint32_t *state,
                    vec3 out) {
  const uint32_t n = whole->count / 3;
  const float at = chance(state) * areas[n - 1];
  uint32_t low = 0, high = n - 1;
  while (low < high) {
    const uint32_t middle = (low + high) / 2;
    if (areas[middle] < at)
      low = middle + 1;
    else
      high = middle;
  }
  const Vertex *t = &whole->items[low * 3];
  float a = chance(state), b = chance(state);
  if (a + b > 1.0f) {
    a = 1.0f - a;
    b = 1.0f - b;
  }
  for (int k = 0; k < 3; ++k)
    out[k] = t[0].pos[k] + a * (t[1].pos[k] - t[0].pos[k]) +
             b * (t[2].pos[k] - t[0].pos[k]);
}

typedef struct { float away; uint32_t site; } Near;

static int by_distance(const void *a, const void *b) {
  const float x = ((const Near *)a)->away, y = ((const Near *)b)->away;
  return (x > y) - (x < y);
}

uint32_t obs_fracture(const Vertex *vertices, uint32_t vertex_count,
                      const uint32_t *indices, uint32_t index_count,
                      uint32_t sites, int grain, float stretch, uint32_t seed,
                      ObsPiece *pieces) {
  if (!vertices || !indices || index_count < 12 || !sites || !pieces)
    return 0;
  Soup whole = {0}, work[2] = {0}, piece = {0};
  ObsFlatEdges lines = {0};
  vec3 *seeds = malloc(sites * sizeof(*seeds));
  Near *near = malloc(sites * sizeof(*near));
  Plane *planes = malloc(sites * sizeof(*planes));
  float *areas = malloc(index_count / 3 * sizeof(*areas));
  uint32_t made = 0, state = seed * 2654435761u | 1u;
  bool ok = seeds && near && planes && areas && soup_room(&whole, index_count);
  vec3 low, high, extent, middle, squeeze = {1.0f, 1.0f, 1.0f};
  glm_vec3_fill(low, FLT_MAX);
  glm_vec3_fill(high, -FLT_MAX);
  float total = 0.0f;
  for (uint32_t i = 0; ok && i + 2 < index_count; i += 3) {
    Vertex *t = &whole.items[whole.count];
    for (int k = 0; ok && k < 3; ++k) {
      ok = indices[i + k] < vertex_count;
      if (!ok)
        break;
      t[k] = vertices[indices[i + k]];
      glm_vec3_minv(low, t[k].pos, low);
      glm_vec3_maxv(high, t[k].pos, high);
    }
    if (!ok)
      break;
    vec3 a, b, c;
    glm_vec3_sub(t[1].pos, t[0].pos, a);
    glm_vec3_sub(t[2].pos, t[0].pos, b);
    glm_vec3_cross(a, b, c);
    total += glm_vec3_norm(c);
    areas[whole.count / 3] = total;
    whole.count += 3;
  }
  if (!ok || total <= 0.0f)
    goto done;
  const float volume = obs_fracture_volume(whole.items, whole.count);
  if (volume < 0.0f) /* wound the other way round */
    for (uint32_t i = 0; i < whole.count; i += 3) {
      const Vertex swap = whole.items[i + 1];
      whole.items[i + 1] = whole.items[i + 2];
      whole.items[i + 2] = swap;
    }
  glm_vec3_sub(high, low, extent);
  glm_vec3_center(low, high, middle);
  const float size = fmaxf(glm_vec3_max(extent), 1.0e-6f);
  if (grain >= 0 && grain < 3)
    squeeze[grain] = 1.0f / fmaxf(stretch, 1.0f);

  /* Cracks crowd around a few places and are far apart elsewhere. */
  vec3 crowds[3];
  for (int i = 0; i < 3; ++i)
    on_mesh(&whole, areas, &state, crowds[i]);
  for (uint32_t i = 0; i < sites; ++i) {
    on_mesh(&whole, areas, &state, seeds[i]);
    if (i % 5 < 2)
      glm_vec3_lerp(seeds[i], crowds[i % 3], 0.72f, seeds[i]);
    const float u = chance(&state);
    glm_vec3_lerp(seeds[i], middle, 0.6f * u * u, seeds[i]);
    for (int a = 0; a < 3; ++a) /* cuts along a face would be ambiguous */
      seeds[i][a] += (chance(&state) - 0.5f) * 0.004f * size;
  }
  for (uint32_t i = 0; ok && i < sites; ++i) {
    for (uint32_t j = 0; j < sites; ++j) {
      vec3 way;
      glm_vec3_sub(seeds[j], seeds[i], way);
      glm_vec3_mul(way, squeeze, way);
      near[j] = (Near){glm_vec3_norm2(way), j};
    }
    qsort(near, sites, sizeof(*near), by_distance); /* the closest cut most */
    uint32_t count = 0;
    for (uint32_t j = 0; j < sites; ++j) {
      if (near[j].away <= 0.0f)
        continue;
      const float *a = seeds[i], *b = seeds[near[j].site];
      Plane *p = &planes[count++];
      p->away = 0.0f;
      for (int k = 0; k < 3; ++k) {
        p->normal[k] = (b[k] - a[k]) * squeeze[k] * squeeze[k];
        p->away += p->normal[k] * (b[k] + a[k]) * 0.5f;
      }
      const float length = glm_vec3_norm(p->normal);
      glm_vec3_divs(p->normal, length, p->normal);
      p->away /= length;
    }
    /* Its share of the outside first (f = -1), then every face it was cut by. */
    piece.count = 0;
    for (int f = -1; ok && f < (int)count; ++f) {
      const Soup *now = &whole;
      int next = 0;
      if (f >= 0) {
        ok = section(&whole, &planes[f], size, &lines, &work[1]);
        now = &work[1];
      }
      for (uint32_t j = 0; ok && j < count && now->count; ++j) {
        if ((int)j == f)
          continue;
        ok = clip(now, &planes[j], &work[next]);
        now = &work[next];
        next ^= 1;
      }
      if (!ok || !now->count)
        continue;
      ok = soup_room(&piece, now->count);
      if (ok)
        memcpy(&piece.items[piece.count], now->items, now->count * sizeof(Vertex));
      piece.count += ok ? now->count : 0;
    }
    if (ok)
      made += finish(&piece, seeds[i], fabsf(volume) * 1.0e-5f, &pieces[made]);
  }
done:
  if (!ok) {
    obs_fracture_free(pieces, made);
    made = 0;
  }
  obs_flat_free(&lines);
  free(whole.items);
  free(work[0].items);
  free(work[1].items);
  free(seeds);
  free(near);
  free(planes);
  free(piece.items);
  free(areas);
  return made;
}
