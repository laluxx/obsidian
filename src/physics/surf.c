/// surf — waves that feel the beach: they rise, lean over, break and run up it
#include "surf.h"
#include <math.h>

#define TAU 6.28318531f
#define RATE (TAU / 7.5f) /* one wave every seven and a half seconds */
#define BEACH 0.20f       /* its usual slope; sets how the crests close up */
#define SWELL 0.52f       /* height at a metre of depth */

static float ramp(float a, float b, float x) {
    x = fminf(fmaxf((x - a) / (b - a), 0.0f), 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

/* No two waves are alike; which one it is counts from the first. */
static float size_of(float which) {
    const float h = sinf(which * 12.9898f) * 43758.547f;
    return 0.62f + 0.38f * (h - floorf(h));
}

/* A face as steep as `lean` says, a long back: 0 in the trough, 1 at the crest. */
static float shape(float f, float face) {
    const float g = f < face ? 0.5f * f / face : 0.5f + 0.5f * (f - face) / (1.0f - face);
    const float s = 0.5f - 0.5f * cosf(TAU * g);
    return s * s;
}

ObsSurf obs_surf(float deep, float x, float z, float seconds) {
    ObsSurf out = {0};
    if (!(deep < OBS_SURF_DEEP) || deep < -1.0f) return out;
    const float d = fmaxf(deep, 0.03f);
    /* Crests travel at sqrt(g d): this is where one is after so long. */
    const float bent = 1.1f * sinf(x * 0.061f + 1.3f) * sinf(z * 0.053f + 0.4f);
    const float lean = ramp(3.2f, 0.7f, d), face = 0.5f + (0.13f - 0.5f) * lean;
    /* Leaning over, the crest keeps its time; only the trough before it nears. */
    const float turn = (RATE * seconds + 2.0f * RATE * sqrtf(d / 9.81f) / BEACH) / TAU + bent + face - 0.5f;
    const float which = floorf(turn), f = turn - which, big = size_of(which);
    const float wants = SWELL * big * powf(fmaxf(d, 0.05f), -0.25f), most = OBS_SURF_BREAKS * d;
    const float tall = fminf(wants, most) * ramp(OBS_SURF_DEEP, 5.0f, d);
    const float up = shape(f, face), broken = ramp(0.75f, 1.15f, wants / most);
    out.height = tall * (up - 0.375f);
    out.roll = broken * ramp(0.55f, 1.0f, f / face) * (f < face ? 1.0f : ramp(face + 0.06f, face, f));
    out.foam = broken * (f < face ? out.roll : expf(-3.2f * (f - face)));
    /* The last of it slides up the sand, and back more slowly. */
    out.height += OBS_SURF_RUN * big * ramp(0.9f, 0.0f, d) * (shape(f, 0.30f) - 0.1f);
    return out;
}
