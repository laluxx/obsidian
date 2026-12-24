/// foley — sounds computed from material, force and size as they happen
#include "foley.h"
#include "audio.h"
#include <math.h>
#include <string.h>

#define RATE ((float)AUDIO_SAMPLE_RATE)
#define TAU 6.28318531f
#define FRAMES OBS_FOLEY_FRAMES
#define MODES 7

/// Primitives

static float unit(ObsFoleySeed *n) {
    if (!n->state) n->state = 0x9E3779B9u;
    n->state ^= n->state << 13;
    n->state ^= n->state >> 17;
    n->state ^= n->state << 5;
    return (float)(n->state >> 8) / 16777216.0f;
}

static float bipolar(ObsFoleySeed *n) { return unit(n) * 2.0f - 1.0f; }

/* Scale by a random factor within +-amount. */
static float vary(ObsFoleySeed *n, float value, float amount) {
    return value * (1.0f + bipolar(n) * amount);
}

static float mix(float a, float b, float t) { return a + (b - a) * t; }
static float clamp01(float x) { return fminf(fmaxf(x, 0.0f), 1.0f); }
static uint32_t at_time(float seconds) {
    return (uint32_t)(fmaxf(seconds, 0.0f) * RATE);
}

/* One resonance ringing after a contact that lasted `contact` seconds: long,
 * soft contacts cannot excite modes much faster than themselves. */
static void ring(float *out, uint32_t start, float hz, float decay, float gain,
                 float contact) {
    if (hz >= 0.45f * RATE || start >= FRAMES) return;
    const float x = 1.7f * hz * contact;
    gain *= expf(-x * x);
    if (gain < 1.0e-5f) return;
    const float r = expf(-1.0f / (decay * RATE));
    const float c = 2.0f * r * cosf(TAU * hz / RATE), rr = r * r;
    const float attack = fmaxf(contact, 0.0002f) * RATE;
    uint32_t left = (uint32_t)(logf(gain / 1.0e-5f) * decay * RATE) + 1u;
    if (left > FRAMES - start) left = FRAMES - start;
    float y1 = 0.0f, y2 = -gain * sinf(TAU * hz / RATE) / r;
    for (uint32_t i = 0; i < left; ++i) {
        const float y = c * y1 - rr * y2;
        y2 = y1;
        y1 = y;
        out[start + i] += (float)i < attack ? y * (float)i / attack : y;
    }
}

/* Weight settling: a low sine whose pitch sags. */
static void thump(float *out, uint32_t start, float hz, float decay, float gain) {
    float phase = 0.0f;
    const uint32_t end = start + at_time(decay * 14.0f);
    for (uint32_t i = start; i < end && i < FRAMES; ++i) {
        const float t = (float)(i - start) / RATE;
        phase += TAU * hz * (0.62f + 0.38f * exp2f(-t / 0.018f)) / RATE;
        out[i] += sinf(phase) * exp2f(-t / decay) * fminf(t / 0.0025f, 1.0f) * gain;
    }
}

/* Band-passed noise with an attack and an exponential release. */
static void hiss(float *out, uint32_t start, float hz, float width, float attack,
                 float decay, float gain, ObsFoleySeed *n) {
    const float f = 2.0f * sinf(TAU * 0.5f * fminf(hz, 7800.0f) / RATE);
    const uint32_t end = start + at_time(attack + decay * 9.0f);
    float low = 0.0f, band = 0.0f;
    for (uint32_t i = start; i < end && i < FRAMES; ++i) {
        const float t = (float)(i - start) / RATE;
        const float envelope =
            t < attack ? t / attack : expf(-(t - attack) / decay);
        const float high = bipolar(n) - low - width * band;
        band += f * high;
        low += f * band;
        out[i] += band * envelope * gain;
    }
}

/* Many tiny collisions, spread over the time a foot takes to roll. */
static void grains(float *out, uint32_t start, float spread, int count,
                   float low_hz, float high_hz, float decay, float gain,
                   ObsFoleySeed *n) {
    for (int i = 0; i < count; ++i) {
        const float when = unit(n);
        const float size = unit(n);
        const uint32_t at = start + at_time(when * sqrtf(when) * spread);
        /* Big grains are rare, loud and low. */
        const float force = size * size * size;
        ring(out, at, mix(high_hz, low_hz, sqrtf(force)) * vary(n, 1.0f, 0.2f),
             decay * mix(0.5f, 1.6f, force), gain * (0.10f + force), 0.00004f);
    }
}

/* A bubble closing rings at a pitch that rises as it nears the surface. */
static void bubble(float *out, uint32_t start, float hz, float decay, float gain) {
    float phase = 0.0f;
    const uint32_t end = start + at_time(decay * 7.0f);
    for (uint32_t i = start; i < end && i < FRAMES; ++i) {
        const float t = (float)(i - start) / RATE;
        phase += TAU * hz * (1.0f + 1.6f * t / decay * 0.25f) / RATE;
        out[i] += sinf(phase) * expf(-t / decay) * fminf(t / 0.0008f, 1.0f) * gain;
    }
}

/* Remove rumble and offset, fade the end to silence, keep peaks in range. */
static uint32_t finish(float *out, float seconds, float level) {
    uint32_t frames = at_time(seconds);
    if (frames > FRAMES) frames = FRAMES;
    const float hp = expf(-TAU * 32.0f / RATE);
    const float fade = 0.012f * RATE;
    float last = 0.0f, held = 0.0f;
    for (uint32_t i = 0; i < frames; ++i) {
        held = hp * (held + out[i] - last);
        last = out[i];
        const float x = held * level * fminf((float)(frames - 1 - i) / fade, 1.0f);
        out[i] = x / (1.0f + fabsf(x) * 0.35f);
    }
    return frames;
}

/// Materials

typedef struct {
    float hz[MODES], decay[MODES], level[MODES];
    float hardness;  /* scales how briefly things touch it */
    float weight_hz, weight, weight_decay;
    float grit_hz, grit; /* sole or skin rubbing across it */
} Material;

static const Material MATERIALS[OBS_SURFACE_COUNT] = {
    [OBS_SURFACE_STONE] = {{410, 690, 1240, 2130, 3480, 5200, 7100},
                           {.013f, .010f, .0075f, .0052f, .0036f, .0024f, .0016f},
                           {.28f, .34f, .38f, .36f, .26f, .16f, .09f},
                           1.30f, 92, .52f, .012f, 3900, .060f},
    /* A board over an air gap: low, quickly damped modes. */
    [OBS_SURFACE_WOOD] = {{112, 196, 318, 545, 910, 1520, 2600},
                          {.060f, .052f, .036f, .024f, .014f, .008f, .005f},
                          {.70f, .66f, .52f, .36f, .24f, .15f, .08f},
                          0.95f, 74, .34f, .020f, 2300, .050f},
    [OBS_SURFACE_GRASS] = {{0}, {0}, {0}, 0.35f, 62, .40f, .022f, 900, .10f},
    /* A plate on a frame: dense, inharmonic and slow to die. */
    [OBS_SURFACE_METAL] = {{183, 397, 742, 1289, 2075, 3310, 5230},
                           {.150f, .230f, .190f, .140f, .095f, .060f, .035f},
                           {.34f, .40f, .36f, .30f, .22f, .15f, .08f},
                           1.60f, 82, .30f, .016f, 4600, .035f},
    [OBS_SURFACE_GLASS] = {{640, 1130, 1985, 3170, 4720, 6650, 9100},
                           {.060f, .075f, .060f, .045f, .030f, .020f, .012f},
                           {.24f, .34f, .34f, .27f, .18f, .11f, .06f},
                           1.70f, 118, .34f, .012f, 5600, .040f},
    [OBS_SURFACE_CARPET] = {{96, 170, 0}, {.020f, .013f}, {.30f, .16f},
                            0.30f, 70, .46f, .020f, 1300, .085f},
    [OBS_SURFACE_GRAVEL] = {{0}, {0}, {0}, 0.80f, 68, .34f, .018f, 3000, .05f},
    [OBS_SURFACE_WATER] = {{0}, {0}, {0}, 0.50f, 58, .22f, .030f, 1400, .06f},
};

/* One contact. bend detunes the body; ringing lengthens its resonances. */
static void strike(float *out, uint32_t at, ObsSurface surface, float force,
                   float contact, float bend, float ringing, ObsFoleySeed *n) {
    const Material *m = &MATERIALS[surface];
    contact /= m->hardness;
    for (int i = 0; i < MODES; ++i)
        if (m->level[i] > 0.0f)
            ring(out, at, vary(n, m->hz[i] * bend, 0.045f),
                 m->decay[i] * ringing * vary(n, 1.0f, 0.15f),
                 force * vary(n, m->level[i], 0.35f), contact);
    thump(out, at, vary(n, m->weight_hz * bend, 0.08f), m->weight_decay,
          force * m->weight);
}

/* What a foot does beyond its impact: rubs, folds, crunches or splashes. */
static void texture(float *out, uint32_t at, ObsSurface surface, float force,
                    float spread, ObsFoleySeed *n) {
    const Material *m = &MATERIALS[surface];
    hiss(out, at, vary(n, m->grit_hz, 0.25f), 1.1f, 0.10f * spread, 0.28f * spread,
         force * m->grit, n);
    switch (surface) {
    case OBS_SURFACE_GRASS:
        grains(out, at, spread, 42, 1500, 7600, 0.0016f, force * 0.20f, n);
        hiss(out, at, vary(n, 5200, 0.2f), 1.5f, 0.3f * spread, 0.35f * spread,
             force * 0.075f, n);
        break;
    case OBS_SURFACE_GRAVEL:
        grains(out, at, spread, 74, 750, 6200, 0.0034f, force * 0.62f, n);
        hiss(out, at, vary(n, 1500, 0.2f), 0.9f, 0.12f * spread, 0.30f * spread,
             force * 0.22f, n);
        break;
    case OBS_SURFACE_WATER:
        for (int i = 0; i < 11; ++i)
            bubble(out, at + at_time(spread * (0.15f + 1.7f * unit(n))),
                   mix(380.0f, 1900.0f, unit(n) * unit(n)),
                   0.010f + 0.022f * unit(n), force * 0.17f * (0.3f + unit(n)));
        hiss(out, at, vary(n, 3400, 0.2f), 1.3f, 0.10f * spread, 0.55f * spread,
             force * 0.17f, n);
        break;
    case OBS_SURFACE_CARPET:
        grains(out, at, spread, 16, 900, 3000, 0.0018f, force * 0.07f, n);
        break;
    default:
        /* Sand caught under the sole. */
        grains(out, at, spread, 7, 2600, 7800, 0.0011f, force * 0.055f, n);
        break;
    }
}

static void cloth(float *out, uint32_t at, float gain, ObsFoleySeed *n) {
    hiss(out, at, vary(n, 2700, 0.25f), 1.6f, 0.045f, 0.040f, gain, n);
}

/// Movement

uint32_t obs_foley_step(ObsSurface surface, float effort, ObsFoleySeed *seed,
                        float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    effort = clamp01(effort);
    ObsFoleySeed *n = seed;
    /* Hurried feet land flatter, harder and closer together. */
    const float force = mix(0.20f, 1.0f, effort) * vary(n, 1.0f, 0.14f);
    const float contact = mix(0.00075f, 0.00022f, effort);
    const float roll = vary(n, mix(0.128f, 0.050f, effort), 0.12f);
    const float bend = vary(n, 1.0f, 0.05f);
    strike(mono, 0, surface, force, contact, bend, 1.0f, n);
    texture(mono, 0, surface, force * 0.75f, roll * 0.9f, n);
    const float toe = force * vary(n, mix(0.42f, 0.70f, effort), 0.15f);
    strike(mono, at_time(roll), surface, toe, contact * 1.5f, bend * 1.13f, 0.9f, n);
    texture(mono, at_time(roll * 0.8f), surface, toe, roll * 1.1f, n);
    /* The push that ends the stride. */
    const float off = roll + mix(0.12f, 0.05f, effort);
    texture(mono, at_time(off), surface, force * mix(0.10f, 0.42f, effort), 0.07f, n);
    cloth(mono, at_time(roll * 0.4f), 0.010f + 0.022f * effort, n);
    return finish(mono, surface == OBS_SURFACE_METAL ? 1.3f : 0.7f, 0.85f);
}

uint32_t obs_foley_jump(ObsSurface surface, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    texture(mono, 0, surface, 0.85f, 0.075f, seed);
    strike(mono, at_time(0.02f), surface, 0.30f, 0.0007f, 1.1f, 0.8f, seed);
    cloth(mono, at_time(0.01f), 0.060f, seed);
    return finish(mono, 0.6f, 0.8f);
}

uint32_t obs_foley_land(ObsSurface surface, float fall, ObsFoleySeed *seed,
                        float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    fall = clamp01(fall);
    const float force = mix(0.65f, 1.5f, fall);
    /* Two feet never arrive together. */
    const float second = vary(seed, 0.024f, 0.5f);
    strike(mono, 0, surface, force, 0.0003f, 0.92f, 1.2f, seed);
    strike(mono, at_time(second), surface, force * 0.8f, 0.0004f, 0.97f, 1.1f, seed);
    texture(mono, 0, surface, force, 0.09f, seed);
    texture(mono, at_time(second), surface, force * 0.7f, 0.12f, seed);
    thump(mono, 0, 52.0f, 0.035f, 0.35f * force);
    cloth(mono, at_time(0.015f), 0.07f * force, seed);
    return finish(mono, surface == OBS_SURFACE_METAL ? 1.6f : 0.9f, 0.85f);
}

/// Objects

uint32_t obs_foley_impact(ObsSurface surface, float speed, float size,
                          ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    const float force = clamp01(speed / 9.0f);
    const float push = powf(force, 0.7f);
    size = fminf(fmaxf(size, 0.05f), 1.0f);
    const float body = powf(0.2f / size, 0.6f);
    strike(mono, 0, surface, 1.15f * push, mix(0.0009f, 0.0002f, force),
           mix(1.0f, body, 0.3f), 1.9f, seed);
    /* The object answers with its own, smaller voice. */
    ring(mono, 0, vary(seed, 520.0f * body, 0.04f), 0.022f, 0.42f * push, 0.0004f);
    ring(mono, 0, vary(seed, 1370.0f * body, 0.04f), 0.011f, 0.22f * push, 0.0003f);
    if (surface == OBS_SURFACE_GRASS || surface == OBS_SURFACE_GRAVEL ||
        surface == OBS_SURFACE_WATER || surface == OBS_SURFACE_CARPET)
        texture(mono, 0, surface, 0.9f * push, 0.06f, seed);
    const bool rings = surface == OBS_SURFACE_METAL || surface == OBS_SURFACE_GLASS;
    return finish(mono, rings ? 1.8f : 0.6f, 0.9f);
}

uint32_t obs_foley_bar(ObsSurface material, float hz, float force,
                       ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    /* Transverse modes of a bar free at both ends, undercut so the second
     * sits two octaves up, as on a vibraphone. */
    static const float ratio[5] = {1.0f, 3.98f, 9.2f, 16.4f, 24.8f};
    static const float level[5] = {0.60f, 0.26f, 0.12f, 0.06f, 0.03f};
    const bool wood = material == OBS_SURFACE_WOOD;
    const float decay = wood ? 0.085f : material == OBS_SURFACE_GLASS ? 0.42f : 0.62f;
    force = clamp01(force);
    const float contact = mix(0.0007f, 0.00012f, force);
    for (int i = 0; i < 5; ++i) {
        const float d = decay * powf(ratio[i], -0.55f) * powf(440.0f / hz, 0.35f);
        const float g = level[i] * mix(0.35f, 0.95f, force);
        /* Two near-equal modes beat slowly, like any real bar. */
        ring(mono, 0, hz * ratio[i], d, g, contact);
        ring(mono, 0, hz * ratio[i] * vary(seed, 1.0016f, 0.0008f), d * 0.9f,
             g * 0.4f, contact);
    }
    hiss(mono, 0, 3200, 1.0f, 0.0006f, 0.004f, 0.10f * force, seed);
    return finish(mono, wood ? 0.8f : 2.5f, 0.8f);
}

uint32_t obs_foley_button(bool down, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float bend = down ? 1.0f : 1.22f, force = down ? 0.55f : 0.32f;
    ring(mono, 0, vary(seed, 2350 * bend, 0.02f), 0.0045f, force * 0.5f, 0.0001f);
    ring(mono, 0, vary(seed, 4100 * bend, 0.02f), 0.0028f, force * 0.35f, 0.0001f);
    ring(mono, 0, vary(seed, 430 * bend, 0.02f), 0.012f, force * 0.55f, 0.0004f);
    thump(mono, 0, 150.0f * bend, 0.010f, force * 0.5f);
    hiss(mono, 0, 5200, 1.2f, 0.0008f, 0.003f, force * 0.10f, seed);
    return finish(mono, 0.12f, 0.9f);
}

uint32_t obs_foley_swell(float hz, float seconds, ObsFoleySeed *seed,
                         float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    seconds = fminf(fmaxf(seconds, 0.3f), (float)FRAMES / RATE);
    static const float ratio[6] = {1.0f, 1.498f, 2.0f, 2.52f, 3.0f, 4.0f};
    static const float level[6] = {0.30f, 0.20f, 0.16f, 0.10f, 0.05f, 0.03f};
    const uint32_t frames = at_time(seconds);
    for (int i = 0; i < 6; ++i) {
        const float f = hz * ratio[i] * vary(seed, 1.0f, 0.002f);
        const float phase = unit(seed) * TAU, peak = 0.22f + 0.05f * (float)i;
        for (uint32_t k = 0; k < frames && k < FRAMES; ++k) {
            const float t = (float)k / (float)frames;
            const float rise = t < peak ? t / peak : (1.0f - t) / (1.0f - peak);
            mono[k] += sinf(phase + TAU * f * (float)k / RATE) * level[i] * rise * rise;
        }
    }
    return finish(mono, seconds, 0.6f);
}

uint32_t obs_foley_whoosh(float effort, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float e = clamp01(effort);
    hiss(mono, 0, mix(420, 900, e), 0.9f, 0.055f, 0.050f, 0.16f + 0.14f * e, seed);
    hiss(mono, at_time(0.02f), mix(1200, 2200, e), 1.3f, 0.045f, 0.040f, 0.06f, seed);
    cloth(mono, 0, 0.05f, seed);
    return finish(mono, 0.5f, 0.8f);
}

/// Nature

uint32_t obs_foley_bird(ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    /* A phrase repeats one or two syllables with small changes. */
    const float base = mix(2300.0f, 4600.0f, unit(seed));
    const int kinds = unit(seed) < 0.5f ? 1 : 2;
    float from[2], to[2], length[2], trill[2];
    for (int k = 0; k < 2; ++k) {
        from[k] = base * mix(0.80f, 1.45f, unit(seed));
        to[k] = base * mix(0.70f, 1.35f, unit(seed));
        length[k] = mix(0.045f, 0.17f, unit(seed));
        trill[k] = unit(seed) < 0.35f ? mix(24.0f, 60.0f, unit(seed)) : 0.0f;
    }
    const int notes = 2 + (int)(unit(seed) * 6.0f);
    float when = 0.0f;
    for (int i = 0; i < notes; ++i) {
        const int k = i % kinds;
        const float dur = vary(seed, length[k], 0.12f);
        const float gain = 0.30f * mix(0.6f, 1.0f, unit(seed));
        const uint32_t start = at_time(when), count = at_time(dur);
        float phase = 0.0f;
        for (uint32_t s = 0; s < count && start + s < FRAMES; ++s) {
            const float t = (float)s / (float)count;
            const float arch = sinf(t * TAU * 0.5f);
            const float hz = mix(from[k], to[k], t) * (1.0f + 0.10f * arch) *
                             (1.0f + (trill[k] > 0.0f
                                          ? 0.05f * sinf(TAU * trill[k] * dur * t)
                                          : 0.0f));
            phase += TAU * hz / RATE;
            mono[start + s] +=
                (sinf(phase) + 0.12f * sinf(2.0f * phase)) * arch * arch * gain;
        }
        when += dur + mix(0.03f, 0.13f, unit(seed));
    }
    return finish(mono, fminf(when + 0.05f, 2.4f), 0.8f);
}

/* Runs a generator past the end and folds the tail onto the head. */
typedef float (*LoopFn)(ObsFoleySeed *n, float *state, float phase);

static void make_loop(ObsFoleySeed seed, float *mono, uint32_t frames, LoopFn fn) {
    const uint32_t overlap = frames / 6u;
    float state[8] = {0};
    for (uint32_t i = 0; i < frames + overlap; ++i) {
        const float x = fn(&seed, state, TAU * (float)(i % frames) / (float)frames);
        if (i < frames) {
            mono[i] = x;
        } else {
            const float t = (float)(i - frames) / (float)overlap;
            mono[i - frames] = mono[i - frames] * sqrtf(t) + x * sqrtf(1.0f - t);
        }
    }
}

/* Air over a rough field: rumble whose brightness follows the gusts, with
 * blades hissing on top once it blows hard enough. */
static float wind_sample(ObsFoleySeed *n, float *s, float phase) {
    if (s[0] == 0.0f) s[0] = 1.0f + 3.0f * unit(n);
    const float gust = 0.50f + 0.27f * sinf(phase * 2.0f + s[0] * 2.1f) +
                       0.17f * sinf(phase * 5.0f + s[0] * 4.7f) +
                       0.06f * sinf(phase * 11.0f + s[0]);
    const float k = 1.0f - expf(-TAU * (110.0f + 520.0f * gust * gust) / RATE);
    const float x = bipolar(n);
    s[1] += (x - s[1]) * k;
    s[2] += (s[1] - s[2]) * k;
    const float w = 1.0f - expf(-TAU * 2600.0f / RATE);
    s[3] += (x - s[3]) * w;
    s[4] += (s[3] - s[4]) * 0.72f;
    const float leaves = (x * 0.4f + s[3]) - s[4];
    return s[2] * (0.30f + 1.1f * gust) + leaves * 0.055f * gust * gust * gust;
}

void obs_foley_wind(ObsFoleySeed seed, float *mono, uint32_t frames) {
    make_loop(seed, mono, frames, wind_sample);
}

static float flame_sample(ObsFoleySeed *n, float *s, float phase) {
    (void)phase;
    const float x = bipolar(n);
    s[0] += (x - s[0]) * 0.045f;
    s[1] += (s[0] - s[1]) * 0.045f;
    if (unit(n) < 0.00011f) s[2] = 0.2f + 0.8f * unit(n); /* a crackle */
    s[2] *= 0.985f;
    s[3] += (unit(n) - 0.5f - s[3]) * 0.0004f;
    return s[1] * (0.5f + 14.0f * s[3]) + x * s[2] * s[2] * 0.35f;
}

void obs_foley_flame(ObsFoleySeed seed, float *mono, uint32_t frames) {
    make_loop(seed, mono, frames, flame_sample);
}

static float room_sample(ObsFoleySeed *n, float *s, float phase) {
    (void)phase;
    s[0] += (bipolar(n) - s[0]) * 0.012f;
    s[1] += (s[0] - s[1]) * 0.012f;
    return s[1] * 1.6f;
}

void obs_foley_room(ObsFoleySeed seed, float *mono, uint32_t frames) {
    make_loop(seed, mono, frames, room_sample);
}

void obs_foley_crickets(ObsFoleySeed seed, float *mono, uint32_t frames) {
    memset(mono, 0, frames * sizeof(*mono));
    /* Whole chirps only, so the loop has no seam. */
    for (int c = 0; c < 4; ++c) {
        const float hz = mix(3900.0f, 4900.0f, unit(&seed));
        const float level = mix(0.03f, 0.10f, unit(&seed));
        float when = unit(&seed) * 0.5f;
        const float period = mix(0.42f, 0.75f, unit(&seed));
        while (when + 0.2f < (float)frames / RATE) {
            for (int p = 0; p < 3; ++p) {
                const uint32_t start = at_time(when + 0.038f * (float)p);
                const uint32_t count = at_time(0.026f);
                for (uint32_t i = 0; i < count && start + i < frames; ++i) {
                    const float arch = sinf(0.5f * TAU * (float)i / (float)count);
                    mono[start + i] += sinf(TAU * hz * (float)i / RATE) * arch * level;
                }
            }
            when += vary(&seed, period, 0.06f);
        }
    }
}
