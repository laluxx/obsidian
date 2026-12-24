/// synth — the engine's own sound code, compiled for browsers
/* Nothing here makes sound: it hands arguments to src/audio/foley.c and reports
 * what acoustics.c worked out, so a page can show the physics it hears. */
#include "foley.h"
#include "audio.h"
#include <math.h>
#include <string.h>

#define EXPORT(name) __attribute__((export_name(#name)))
#define LOOP (AUDIO_SAMPLE_RATE * 8u)

/* Bulk memory instructions; without the attribute these would call themselves. */
__attribute__((no_builtin)) void *memset(void *to, int value, size_t n) {
    for (unsigned char *p = to; n--;) *p++ = (unsigned char)value;
    return to;
}
__attribute__((no_builtin)) void *memcpy(void *to, const void *from, size_t n) {
    unsigned char *p = to;
    for (const unsigned char *q = from; n--;) *p++ = *q++;
    return to;
}

static float mono[LOOP + LOOP / 6u];
static const ObsAir air = OBS_AIR_DEFAULT;

/// What a page may show

static struct {
    float density, young, loss, grit;   /* of what was struck */
    float mass, count;                  /* of the striker; resonances below */
    ObsMode modes[OBS_BODY_MODES];      /* levels as measured in the sound */
} report;

EXPORT(samples) float *samples(void) { return mono; }
EXPORT(report) float *report_at(void) { return &report.density; }
EXPORT(rate) uint32_t rate(void) { return AUDIO_SAMPLE_RATE; }

/* How much of one pitch the first 60 ms hold (Goertzel). */
static float heard(float hz, uint32_t frames) {
    const uint32_t n = frames < 2880u ? frames : 2880u;
    const float w = 6.28318531f * hz / (float)AUDIO_SAMPLE_RATE, c = 2.0f * cosf(w);
    float a = 0.0f, b = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        const float s = mono[i] + c * a - b;
        b = a;
        a = s;
    }
    return 2.0f * sqrtf(fmaxf(a * a + b * b - c * a * b, 0.0f)) / (float)n;
}

static void describe(const ObsMatter *matter, const ObsMode *modes, uint32_t count,
                     uint32_t frames) {
    report.density = matter->density;
    report.young = matter->young;
    report.loss = matter->loss;
    report.grit = matter->grit;
    if (count > OBS_BODY_MODES) count = OBS_BODY_MODES;
    report.count = (float)count;
    for (uint32_t i = 0; i < count; ++i)
        report.modes[i] = (ObsMode){modes[i].hz, modes[i].decay, heard(modes[i].hz, frames)};
}

static void describe_ground(const ObsGround *ground, uint32_t frames) {
    ObsMode modes[OBS_BODY_MODES];
    const uint32_t count = obs_body_modes(&ground->body, &air, modes);
    describe(&ground->body.matter, modes, count, frames);
}

/// Sounds: each returns how many frames of `samples` it filled

EXPORT(step) uint32_t step(uint32_t surface, float effort, uint32_t seed) {
    const ObsGround ground = obs_foley_ground((ObsSurface)surface);
    const uint32_t frames = obs_foley_step(&ground, &air, effort, &(ObsFoleySeed){seed}, mono);
    report.mass = 0.0f;
    describe_ground(&ground, frames);
    return frames;
}
EXPORT(land) uint32_t land(uint32_t surface, float fall, uint32_t seed) {
    const ObsGround ground = obs_foley_ground((ObsSurface)surface);
    const uint32_t frames = obs_foley_land(&ground, &air, fall, &(ObsFoleySeed){seed}, mono);
    report.mass = 0.0f;
    describe_ground(&ground, frames);
    return frames;
}

static ObsMatter ball_matter(ObsSurface of) {
    static const ObsPbr steel = {{0.56f, 0.57f, 0.58f}, 1.0f, 0.15f, 0.0f, 1.5f};
    static const ObsPbr glass = {{1.0f, 1.0f, 1.0f}, 0.0f, 0.05f, 1.0f, 1.52f};
    static const ObsPbr other = {{0.8f, 0.2f, 0.1f}, 0.0f, 0.4f, 0.0f, 1.5f};
    return of == OBS_SURFACE_METAL   ? obs_matter_from_pbr(&steel, OBS_SURFACE_COUNT)
           : of == OBS_SURFACE_GLASS ? obs_matter_from_pbr(&glass, OBS_SURFACE_COUNT)
                                     : obs_matter_from_pbr(&other, of);
}
/* A solid ball `size` metres wide, thrown at the ground at a speed in m/s. */
EXPORT(hit) uint32_t hit(uint32_t surface, uint32_t ball, float size, float speed, uint32_t seed) {
    const ObsGround ground = obs_foley_ground((ObsSurface)surface);
    const ObsBody body = {.matter = ball_matter((ObsSurface)ball), .size = {size, size, size}};
    const uint32_t frames =
        obs_foley_hit(&ground, &body, &air, speed, &(ObsFoleySeed){seed}, mono);
    report.mass = obs_body_mass(&body);
    describe_ground(&ground, frames);
    return frames;
}
/* A bar of the same matter, tuned to a pitch. */
EXPORT(bar) uint32_t bar(uint32_t surface, float hz, float force, uint32_t seed) {
    const ObsMatter matter = obs_ground_body((ObsSurface)surface).matter;
    ObsMode modes[OBS_BAR_MODES];
    obs_foley_bar_modes(&matter, hz, modes);
    const uint32_t frames =
        obs_foley_bar(&matter, hz, force, &(ObsFoleySeed){seed}, mono);
    report.mass = 0.0f;
    describe(&matter, modes, OBS_BAR_MODES, frames);
    return frames;
}

EXPORT(button) uint32_t button(uint32_t down, uint32_t seed) {
    return obs_foley_button(down != 0, &(ObsFoleySeed){seed}, mono);
}
EXPORT(swell) uint32_t swell(float hz, float seconds, uint32_t seed) {
    return obs_foley_swell(hz, seconds, &(ObsFoleySeed){seed}, mono);
}
EXPORT(flight) uint32_t flight(float speed, float size, uint32_t seed) {
    return obs_foley_flight(speed, size, &air, &(ObsFoleySeed){seed}, mono);
}
EXPORT(bird) uint32_t bird(uint32_t seed) {
    return obs_foley_bird(&(ObsFoleySeed){seed}, mono);
}

/// Seamless loops

EXPORT(loop) uint32_t loop(uint32_t kind, uint32_t seconds, uint32_t seed) {
    static void (*const make[])(ObsFoleySeed, float *, uint32_t) = {
        obs_foley_wind, obs_foley_crickets, obs_foley_flame, obs_foley_room, obs_foley_groove};
    const uint32_t frames = seconds * AUDIO_SAMPLE_RATE;
    if (kind >= sizeof(make) / sizeof(make[0]) || frames > LOOP) return 0;
    make[kind]((ObsFoleySeed){seed}, mono, frames);
    return frames;
}
