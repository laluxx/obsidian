/// autofocus — decides what a lens should be sharp at, and how far to open
#include "autofocus.h"
#include <math.h>
#include <stddef.h>

#define NEAREST 0.25f        /* metres */
#define SOFT_FROM 1.5f       /* a subject this close may leave its room soft */
#define SHARP_FROM 5.0f      /* beyond this the picture stays sharp throughout */
#define LEAST_OPENING 0.10f
#define SUBJECT_BLUR 0.0011f /* image heights; about a pixel at 1080p */

static const struct { uint32_t count; float radius, weight; } RINGS[] = {
    {1, 0.0f, 3.0f}, {6, 0.022f, 1.0f}, {10, 0.055f, 0.45f}, {16, 0.105f, 0.16f}};
#define RING_COUNT (sizeof(RINGS) / sizeof(RINGS[0]))

static size_t ring_of(uint32_t index, uint32_t *within) {
  size_t r = 0;
  while (r + 1 < RING_COUNT && index >= RINGS[r].count)
    index -= RINGS[r++].count;
  *within = index;
  return r;
}

void obs_focus_point(uint32_t index, float offset[2]) {
  uint32_t k;
  const size_t r = ring_of(index, &k);
  const float turn = 6.2831853f * ((float)k + 0.5f * (float)(r & 1)) /
                     (float)RINGS[r].count;
  offset[0] = RINGS[r].radius * cosf(turn);
  offset[1] = RINGS[r].radius * sinf(turn);
}

/// Subject

/* Points sorted from near to far, as dioptres. */
typedef struct { float dioptres[OBS_FOCUS_POINTS], weight[OBS_FOCUS_POINTS], total; } Points;

static void sort_points(const float *distance, Points *p) {
  p->total = 0.0f;
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i) {
    uint32_t within;
    const float weight = RINGS[ring_of(i, &within)].weight;
    const float d = distance[i] > 0.0f ? 1.0f / fmaxf(distance[i], NEAREST) : 0.0f;
    uint32_t at = i;
    for (; at > 0 && p->dioptres[at - 1] < d; --at) {
      p->dioptres[at] = p->dioptres[at - 1];
      p->weight[at] = p->weight[at - 1];
    }
    p->dioptres[at] = d;
    p->weight[at] = weight;
    p->total += weight;
  }
}

/* The dioptres nearer than which lies this share of what was seen. */
static float nearer_than(const Points *p, float share) {
  float seen = 0.0f;
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i)
    if ((seen += p->weight[i]) >= share * p->total)
      return p->dioptres[i];
  return p->dioptres[OBS_FOCUS_POINTS - 1];
}

static float ramp(float a, float b, float x) {
  const float t = fminf(fmaxf((x - a) / (b - a), 0.0f), 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

/// Lens

void obs_autofocus_update(ObsAutofocus *lens, const float *distance,
                          float motion, float blur, float dt) {
  float opening = LEAST_OPENING, seen = lens->target;
  if (distance) {
    Points points;
    sort_points(distance, &points);
    /* What people look at is in front of what they do not, so lean towards the
     * near side, but never let a lone blade of grass steal the focus. */
    const float subject = nearer_than(&points, 0.36f);
    seen = subject;
    const float slack = 0.012f + 0.06f * lens->target;
    if (fabsf(subject - lens->target) <= slack) {
      lens->waited = 0.0f;
      lens->following = false;
    } else if (lens->following) {
      lens->target = subject;
    } else {
      /* Something else has to stay in view for a moment first. */
      const bool same = fabsf(subject - lens->rival) <= 2.0f * slack;
      lens->waited = same ? lens->waited + dt : 0.0f;
      lens->rival = subject;
      if (lens->waited >= 0.09f) {
        lens->target = subject;
        lens->following = true;
      }
    }
    /* A close subject may stand out from its room; a view may not blur. Nor may
     * the subject itself, however deep it is. */
    const float metres = 1.0f / fmaxf(lens->target, 0.01f);
    opening = 1.0f - (1.0f - LEAST_OPENING) * ramp(SOFT_FROM, SHARP_FROM, metres);
    const float depth = fmaxf(nearer_than(&points, 0.08f) - lens->target,
                              lens->target - nearer_than(&points, 0.62f));
    if (depth > 0.0f && blur > 0.0f)
      opening = fminf(opening, SUBJECT_BLUR / (depth * blur));
  } else if (lens->target > 0.0f) {
    opening = lens->opening;
  }
  const float off = fabsf(seen - lens->dioptres);
  lens->dioptres += (lens->target - lens->dioptres) * (1.0f - expf(-11.0f * dt));
  /* Never show a picture that is far out of focus: close down while hunting. */
  opening *= 1.0f - 0.8f * fminf(fmaxf(motion, 0.0f), 1.0f);
  if (blur > 0.0f && off > 0.0f)
    opening = fminf(opening, 2.0f * SUBJECT_BLUR / (off * blur));
  opening = fmaxf(opening, 0.02f);
  const float rate = opening < lens->opening ? 22.0f : 2.4f;
  lens->opening += (opening - lens->opening) * (1.0f - expf(-rate * dt));
}
