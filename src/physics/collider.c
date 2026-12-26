/// collider — which simple shape a mesh is closest to, and where it sits
#include "collider.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265358979f
#define THIN 0.004f /* a sheet, compared with how wide it is */

ObsColliderForm obs_collider_form(ObsColliderKind kind, const float low[3], const float high[3],
                                  const float scale[3]) {
    ObsColliderForm f = {0};
    for (int a = 0; a < 3; ++a) {
        const float s = scale ? scale[a] : 1.0f;
        f.centre[a] = 0.5f * (low[a] + high[a]) * s;
        f.half[a] = fmaxf(0.5f * fabsf((high[a] - low[a]) * s), 1.0e-4f);
    }
    /* Round things turn about the axis whose other two sides are most alike; a
     * pill can only be longer than it is wide. */
    float best = -1.0f;
    for (int a = 0; a < 3; ++a) {
        const float u = f.half[(a + 1) % 3], v = f.half[(a + 2) % 3];
        float alike = fminf(u, v) / fmaxf(u, v);
        if (kind == OBS_COLLIDER_PILL && f.half[a] < 0.999f * fmaxf(u, v)) alike *= 0.1f;
        /* A cube is as round one way as another: then the one that stands up. */
        if (alike > best + 0.01f || (a == 1 && alike > best - 0.01f)) best = alike, f.axis = a;
    }
    const float u = f.half[(f.axis + 1) % 3], v = f.half[(f.axis + 2) % 3];
    f.radius = kind == OBS_COLLIDER_BALL ? fmaxf(f.half[0], fmaxf(f.half[1], f.half[2])) : fmaxf(u, v);
    f.reach = kind == OBS_COLLIDER_PILL ? fmaxf(f.half[f.axis] - f.radius, 0.0f) : f.half[f.axis];
    return f;
}

static float volume_of(ObsColliderKind kind, const ObsColliderForm *f) {
    const float r = f->radius;
    switch (kind) {
    case OBS_COLLIDER_BOX: return 8.0f * f->half[0] * f->half[1] * f->half[2];
    case OBS_COLLIDER_BALL: return 4.0f / 3.0f * PI * r * r * r;
    case OBS_COLLIDER_PILL: return PI * r * r * (4.0f / 3.0f * r + 2.0f * f->reach);
    case OBS_COLLIDER_CYLINDER: return 2.0f * PI * r * r * f->reach;
    default: return 0.0f;
    }
}

/* How far a point is from the skin of the form, metres. */
static float off(ObsColliderKind kind, const ObsColliderForm *f, const float p[3]) {
    float d[3];
    for (int a = 0; a < 3; ++a) d[a] = p[a] - f->centre[a];
    const float along = fabsf(d[f->axis]), u = d[(f->axis + 1) % 3], v = d[(f->axis + 2) % 3];
    const float out = sqrtf(u * u + v * v);
    switch (kind) {
    case OBS_COLLIDER_BOX:
        return fabsf(fminf(f->half[0] - fabsf(d[0]), fminf(f->half[1] - fabsf(d[1]), f->half[2] - fabsf(d[2]))));
    case OBS_COLLIDER_BALL: return fabsf(f->radius - sqrtf(along * along + out * out));
    case OBS_COLLIDER_PILL: return fabsf(f->radius - hypotf(fmaxf(along - f->reach, 0.0f), out));
    default: return fabsf(fminf(f->radius - out, f->reach - along));
    }
}

bool obs_collider_match(const float (*p)[3], uint32_t count, const uint32_t *index,
                        uint32_t index_count, float match[OBS_COLLIDER_COUNT]) {
    memset(match, 0, OBS_COLLIDER_COUNT * sizeof(*match));
    if (!p || !index || count < 3 || index_count < 3) return false;
    float low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (uint32_t i = 0; i < count; ++i)
        for (int a = 0; a < 3; ++a) {
            if (!isfinite(p[i][a])) return false;
            low[a] = fminf(low[a], p[i][a]);
            high[a] = fmaxf(high[a], p[i][a]);
        }
    const ObsColliderForm bounds = obs_collider_form(OBS_COLLIDER_BOX, low, high, NULL);
    double six = 0.0;
    for (uint32_t i = 0; i + 2 < index_count; i += 3) {
        if (index[i] >= count || index[i + 1] >= count || index[i + 2] >= count) return false;
        double t[3][3];
        for (int k = 0; k < 3; ++k)
            for (int a = 0; a < 3; ++a) t[k][a] = (double)(p[index[i + (uint32_t)k]][a] - bounds.centre[a]);
        six += t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) -
               t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) +
               t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0]);
    }
    const float volume = (float)fabs(six / 6.0);
    match[OBS_COLLIDER_HULL] = volume;
    match[OBS_COLLIDER_EXACT] = 1.0f;
    /* A sheet has no volume to compare: a thin box is all it can be. */
    const float widest = fmaxf(high[0] - low[0], fmaxf(high[1] - low[1], high[2] - low[2]));
    for (int a = 0; a < 3; ++a)
        if (high[a] - low[a] < THIN * widest) {
            match[OBS_COLLIDER_BOX] = 1.0f;
            return true;
        }
    const uint32_t step = count / 4096u + 1u; /* a few thousand points tell enough */
    for (int k = OBS_COLLIDER_BOX; k <= OBS_COLLIDER_CYLINDER; ++k) {
        const ObsColliderForm f = obs_collider_form((ObsColliderKind)k, low, high, NULL);
        const float room = volume_of((ObsColliderKind)k, &f);
        const float small = fminf(f.half[0], fminf(f.half[1], f.half[2]));
        double away = 0.0;
        uint32_t seen = 0;
        for (uint32_t i = 0; i < count; i += step, ++seen) away += (double)off((ObsColliderKind)k, &f, p[i]);
        /* It must fill as much, and its points must lie on the skin. */
        const float fill = fminf(volume, room) / fmaxf(volume, room);
        match[k] = fill * fmaxf(1.0f - 1.5f * (float)(away / seen) / small, 0.0f);
    }
    return true;
}
