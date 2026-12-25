/// lens — the engine's exposure and autofocus, compiled for browsers
#include "autofocus.h"
#include "exposure.h"
#include <stddef.h>

#define EXPORT(name) __attribute__((export_name(#name)))
#define MOST 4096

__attribute__((no_builtin)) void *memset(void *to, int value, size_t n) {
    for (unsigned char *p = to; n--;) *p++ = (unsigned char)value;
    return to;
}

/* What the page measured: distances first, then the smallest bloom level. */
static float measured[OBS_FOCUS_POINTS + MOST * 3];
static float offsets[OBS_FOCUS_POINTS][2];
static ObsExposure eye;
static ObsAutofocus lens = OBS_AUTOFOCUS_DEFAULT;
static bool seen;

EXPORT(measured) float *measured_at(void) { return measured; }
EXPORT(lens) float *lens_at(void) { return &lens.dioptres; }
EXPORT(points) float *points(void) {
    for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i) obs_focus_point(i, offsets[i]);
    return offsets[0];
}
EXPORT(count) uint32_t count(void) { return OBS_FOCUS_POINTS; }

EXPORT(meter) void meter(uint32_t texels) {
    const float *light = measured + OBS_FOCUS_POINTS;
    float sum = 0.0f;
    seen = true;
    for (uint32_t i = 0; i < texels; ++i)
        sum += obs_exposure_texel(light[3 * i], light[3 * i + 1], light[3 * i + 2]);
    if (texels) obs_exposure_measured(&eye, sum / (float)texels);
}
EXPORT(settle) float settle(float elapsed) { return obs_exposure_settle(&eye, elapsed); }
EXPORT(focus) void focus(float motion, float blur, float dt) {
    if (seen) obs_autofocus_update(&lens, measured, motion, blur, dt);
}
