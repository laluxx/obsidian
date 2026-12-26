/// liquid — what liquids sound like, bubble by bubble
#include "liquid.h"
#include "audio.h"
#include <math.h>
#include <string.h>

#define RATE ((float)AUDIO_SAMPLE_RATE)
#define TAU 6.28318531f
#define FRAMES OBS_FOLEY_FRAMES
#define GRAVITY 9.81f

/// Primitives

static float unit(ObsFoleySeed *n) {
    if (!n->state) n->state = 0x9E3779B9u;
    n->state ^= n->state << 13;
    n->state ^= n->state >> 17;
    n->state ^= n->state << 5;
    return (float)(n->state >> 8) / 16777216.0f;
}
static float bipolar(ObsFoleySeed *n) { return unit(n) * 2.0f - 1.0f; }
static float mix(float a, float b, float t) { return a + (b - a) * t; }
static float clamp01(float x) { return fminf(fmaxf(x, 0.0f), 1.0f); }

/// Bubbles

float obs_bubble_hz(const ObsLiquid *l, const ObsAir *air, float radius, float depth) {
    radius = fmaxf(radius, 2.0e-5f);
    const float outside = air->pressure * 1000.0f + l->density * GRAVITY * fmaxf(depth, 0.0f);
    /* Tension squeezes small ones; heat leaks from them, so they give more. */
    const float inside = outside + 2.0f * l->tension / radius;
    const float stiff = 3.0f * mix(1.0f, 1.4f, radius / (radius + 6.0e-5f)) * inside;
    return sqrtf(fmaxf(stiff, 1.0f) / l->density) / (TAU * radius);
}

float obs_bubble_decay(const ObsLiquid *l, float hz, float radius) {
    const float w = TAU * hz;
    const float sound = w * radius / l->sound;
    const float heat = 4.41e-4f * sqrtf(hz);
    const float drag = 4.0f * l->viscosity / (l->density * w * radius * radius);
    return 0.5f * w * (sound + heat + drag);
}

float obs_bubble_radius(float most, ObsFoleySeed *seed) {
    /* Above a millimetre turbulence tears them apart, and few are left. */
    const float hinze = 1.0e-3f, least = 2.5e-4f;
    if (most <= least) return most;
    const float u = unit(seed);
    /* The integral of r^-3/2 up to the Hinze scale, then of r^-10/3. */
    const float a = 2.0f * (powf(least, -0.5f) - powf(fminf(hinze, most), -0.5f));
    const float k = powf(hinze, 10.0f / 3.0f - 1.5f) * 3.0f / 7.0f;
    const float top = powf(hinze, -7.0f / 3.0f);
    const float b = most > hinze ? k * (top - powf(most, -7.0f / 3.0f)) : 0.0f;
    const float x = u * (a + b);
    if (x < a) return powf(powf(least, -0.5f) - 0.5f * x, -2.0f);
    return fminf(powf(top - (x - a) / k, -3.0f / 7.0f), most);
}

/* Loudness by size: the larger the jolt, the more sound comes out of it. */
static float bubble_gain(float radius) { return powf(radius / 4.0e-3f, 0.75f); }

static void ring_bubble(float *out, uint32_t start, const ObsLiquid *l, const ObsAir *air,
                        float radius, float depth, float rise, float gain) {
    const float hz = obs_bubble_hz(l, air, radius, depth);
    if (hz > 0.42f * RATE || start >= FRAMES) return;
    const float decay = obs_bubble_decay(l, hz, radius);
    const uint32_t end = start + (uint32_t)(7.0f / decay * RATE) + 8u;
    const float attack = fminf(0.35f / hz, 0.004f) * RATE; /* it closes, then swings */
    const float fade = expf(-decay / RATE);
    float phase = 0.0f, level = gain;
    for (uint32_t i = start; i < end && i < FRAMES; ++i) {
        const float t = (float)(i - start);
        phase += TAU * hz * (1.0f + rise * decay * t / RATE) / RATE;
        if (phase > TAU) phase -= TAU;
        level *= fade;
        out[i] += sinf(phase) * level * fminf(t / attack, 1.0f);
    }
}

/* Band-passed noise; `drop` lowers its pitch as it dies away. */
static void rush(float *out, uint32_t start, float hz, float width, float attack,
                 float decay, float gain, float drop, ObsFoleySeed *n) {
    const uint32_t end = start + (uint32_t)((attack + 7.0f * decay) * RATE);
    float low = 0.0f, band = 0.0f;
    for (uint32_t i = start; i < end && i < FRAMES; ++i) {
        const float t = (float)(i - start) / RATE;
        const float e = t < attack ? t / attack : expf(-(t - attack) / decay);
        const float f = 2.0f * sinf(0.5f * TAU * fminf(hz * (1.0f - drop * (1.0f - e)), 7800.0f) / RATE);
        const float high = bipolar(n) - low - width * band;
        band += f * high;
        low += f * band;
        out[i] += band * e * gain;
    }
}

static uint32_t finish(float *out, float seconds, float level) {
    uint32_t frames = (uint32_t)(seconds * RATE);
    if (frames > FRAMES) frames = FRAMES;
    const float fade = 0.02f * RATE;
    float last = 0.0f, held = 0.0f;
    const float hp = expf(-TAU * 28.0f / RATE);
    for (uint32_t i = 0; i < frames; ++i) {
        held = hp * (held + out[i] - last);
        last = out[i];
        const float x = held * level * fminf((float)(frames - 1 - i) / fade, 1.0f);
        out[i] = x / (1.0f + 0.35f * fabsf(x));
    }
    return frames;
}

/// One-shots

uint32_t obs_liquid_bubble(const ObsLiquid *l, const ObsAir *air, float radius,
                           float depth, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    radius = fminf(fmaxf(radius, 3.0e-4f), 0.12f);
    const float gain = fminf(0.5f * bubble_gain(radius), 1.1f);
    ring_bubble(mono, 0, l, air, radius, depth, 0.10f, gain);
    /* It rises (slowly in what is thick) and bursts: film, neck and jet drop. */
    const float drag = 1.0f + l->viscosity / (l->density * 2.0e-4f);
    const float speed = fmaxf(0.7f * sqrtf(GRAVITY * radius * 2.0f) / drag, 0.05f);
    const float wait = fminf(depth / speed, 1.6f);
    const uint32_t at = (uint32_t)(wait * RATE);
    ring_bubble(mono, at, l, air, radius * 0.72f, 0.0f, 0.5f, 0.55f * gain);
    const float lively = 1.0f / (1.0f + 6.0f * l->viscosity);
    for (int i = 0; i < 4; ++i)
        ring_bubble(mono, at + (uint32_t)((0.02f + 0.10f * unit(seed)) * RATE), l, air,
                    radius * (0.12f + 0.2f * unit(seed)), 0.0f, 0.2f, 0.12f * gain * lively);
    return finish(mono, wait + fminf(0.3f + 40.0f * radius, 0.8f), 0.9f);
}

uint32_t obs_liquid_drop(const ObsLiquid *l, const ObsAir *air, float radius,
                         float speed, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float weber = l->density * speed * speed * 2.0f * radius / l->tension;
    const float froude = speed * speed / (GRAVITY * 2.0f * radius);
    const float lively = 1.0f / (1.0f + 6.0f * l->viscosity);
    /* The blow itself is short and faint. */
    rush(mono, 0, 5200.0f, 1.2f, 0.0003f, 0.0018f, 0.05f * clamp01(speed / 5.0f) * lively, 0, seed);
    /* The crater is deepest after this long; then it pinches off its tip. */
    const float crater = radius * 2.2f * powf(fmaxf(froude, 0.01f), 0.25f);
    const float wait = 0.9f * sqrtf(crater / GRAVITY);
    if (weber > 25.0f) {
        const float caught = crater * mix(0.13f, 0.22f, unit(seed));
        ring_bubble(mono, (uint32_t)(wait * RATE), l, air, caught, crater, 0.16f, 0.42f);
        if (unit(seed) < 0.6f * lively) /* its little brother */
            ring_bubble(mono, (uint32_t)((wait + 0.03f + 0.05f * unit(seed)) * RATE), l, air,
                        caught * mix(0.3f, 0.6f, unit(seed)), crater * 0.4f, 0.2f, 0.16f);
    }
    return finish(mono, wait + 0.35f, 1.0f);
}

uint32_t obs_liquid_plunge(const ObsLiquid *l, const ObsAir *air, float radius,
                           float density, float speed, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    radius = fminf(fmaxf(radius, 0.004f), 0.6f);
    speed = fmaxf(speed, 0.0f);
    const float lively = 1.0f / (1.0f + 4.0f * l->viscosity);
    const float force = clamp01(powf(speed / 9.0f, 0.8f)) * powf(radius / 0.1f, 0.35f);
    /* The slap: a jolt as long as it takes to wet the front of it. */
    const float wetting = fminf(fmaxf(0.35f * radius / fmaxf(speed, 0.3f), 0.0004f), 0.03f);
    const uint32_t jolt = (uint32_t)(2.0f * wetting * RATE) + 2u;
    for (uint32_t i = 0; i < jolt; ++i) {
        const float t = (float)i / (float)jolt;
        mono[i] += sinf(TAU * t) * sinf(0.5f * TAU * t) * 0.7f * force;
    }
    rush(mono, 0, 2600.0f, 0.9f, 0.002f, 0.02f + 0.15f * radius, 0.42f * force * lively, 0.5f, seed);
    /* A crown rises and rains down over the following moments. */
    rush(mono, (uint32_t)(0.012f * RATE), 5200.0f, 1.3f, 0.05f, 0.10f + 0.9f * radius,
         0.20f * force * lively, 0.35f, seed);
    /* The cavity behind it closes under water at a time set by its size alone
     * (Duclaux 2007), unless it was too slow to open one. */
    const float froude = speed * speed / (GRAVITY * radius);
    const float open = clamp01((froude - 2.0f) / 8.0f);
    const float closing = fminf(1.75f * sqrtf(radius / GRAVITY) * mix(0.7f, 1.0f, open), 0.6f);
    const uint32_t seal = (uint32_t)(closing * RATE);
    const float heavy = clamp01(density / l->density); /* light things bob, and seal shallow */
    if (froude > 1.0f) {
        const float air_kept = radius * mix(0.20f, 0.42f, open * mix(0.5f, 1.0f, heavy));
        const float depth = radius * fminf(1.0f + 0.6f * sqrtf(froude), 6.0f) * heavy;
        ring_bubble(mono, seal, l, air, air_kept, depth, 0.05f,
                    fminf(0.55f * force * (0.4f + 0.6f * open) + 0.12f, 0.9f));
        /* It cannot stay whole: it rips, twice or three times. */
        for (int i = 0; i < 3; ++i)
            ring_bubble(mono, seal + (uint32_t)((0.02f + 0.11f * unit(seed)) * RATE), l, air,
                        air_kept * mix(0.3f, 0.65f, unit(seed)), depth * unit(seed), 0.1f,
                        0.26f * force);
    }
    /* A cloud of all sizes, as many as the energy pays for. */
    const float energy = density * 4.19f * radius * radius * radius * 0.5f * speed * speed;
    const int count = (int)fminf(12.0f + 60.0f * powf(energy, 0.45f), 420.0f);
    const float spread = 0.22f + 1.1f * sqrtf(radius);
    for (int i = 0; i < count; ++i) {
        const float u = unit(seed);
        const float r = obs_bubble_radius(radius * 0.16f, seed);
        ring_bubble(mono, (uint32_t)((0.01f + closing * 0.4f + spread * u * sqrtf(u)) * RATE), l,
                    air, r, radius * unit(seed), 0.12f * unit(seed),
                    (0.10f + 0.10f * unit(seed)) * bubble_gain(r) * fminf(force + 0.2f, 1.1f));
    }
    return finish(mono, closing + 2.2f * spread + 0.35f, 0.85f);
}

/// Flowing

#define FLOW_FIELDS (sizeof(ObsFlow) / sizeof(float))

void obs_stream_start(ObsStream *s, const ObsLiquid *liquid, uint32_t seed) {
    memset(s, 0, sizeof(*s));
    s->liquid = *liquid;
    s->air = OBS_AIR_DEFAULT;
    s->seed.state = seed * 2654435761u + 1u;
    s->swell = s->swell_goal = 1.0f;
}

void obs_stream_set(ObsStream *s, const ObsFlow *flow) {
    const float *from = (const float *)flow;
    float *to = (float *)&s->wanted;
    for (size_t i = 0; i < FLOW_FIELDS; ++i)
        __atomic_store(&to[i], &from[i], __ATOMIC_RELAXED);
}

/* A resonance that needs two multiplications a sample. */
static void add_bubble(ObsStream *s, float largest) {
    ObsFoleySeed *n = &s->seed;
    const float r = obs_bubble_radius(largest, n);
    const float hz = obs_bubble_hz(&s->liquid, &s->air, r, 0.15f * unit(n));
    if (hz > 0.40f * RATE) return;
    const float decay = obs_bubble_decay(&s->liquid, hz, r);
    const float pole = expf(-decay / RATE), w = TAU * hz / RATE;
    const uint32_t k = s->next++ % OBS_STREAM_BUBBLES;
    s->ring[k].c = 2.0f * pole * cosf(w);
    s->ring[k].rr = pole * pole;
    /* What still rings here is far below what starts now; let it go on. */
    s->ring[k].y1 = 0.0f;
    s->ring[k].y2 = 0.0f;
    s->ring[k].in = bubble_gain(r) * (0.4f + 0.6f * unit(n)) * sinf(w) * 0.45f;
    s->ring[k].bend = 1.0f - 0.10f * unit(n) * decay * w * w / RATE; /* it rises */
}

void obs_stream_fill(void *stream, float *mono, uint32_t frames) {
    ObsStream *s = stream;
    ObsFoleySeed *n = &s->seed;
    memset(mono, 0, frames * sizeof(*mono));
    float *now = (float *)&s->now, *to = (float *)&s->wanted;
    const float glide = 1.0f - expf(-(float)frames / (0.08f * RATE));
    const float before = s->now.level;
    for (size_t i = 0; i < FLOW_FIELDS; ++i) {
        float want;
        __atomic_load(&to[i], &want, __ATOMIC_RELAXED);
        now[i] += (want - now[i]) * glide;
    }
    const ObsFlow *f = &s->now;
    if (f->level < 1.0e-5f && before < 1.0e-5f) return;
    const float span = (float)frames / RATE;
    /* No flow is ever even: it leans one way and then another. */
    if (unit(n) < 2.2f * span) s->swell_goal = 0.72f + 0.56f * unit(n);
    const float swell_from = s->swell;
    s->swell += (s->swell_goal - s->swell) * (1.0f - expf(-3.0f * span));

    /* So many at once that they would crowd each other out become noise. */
    const float told = fminf(f->bubbles, 1500.0f);
    s->due += told * span * s->swell;
    uint32_t born = (uint32_t)s->due;
    s->due -= (float)born;
    if (told > 0.0f && unit(n) < 0.35f && born) --born; /* never on a beat */
    if (born > OBS_STREAM_BUBBLES / 2) born = OBS_STREAM_BUBBLES / 2;
    const float crowd = 1.0f / sqrtf(1.0f + told / 120.0f);

    uint32_t at = 0;
    s->drop_due += f->drops * span;
    uint32_t ticks = (uint32_t)s->drop_due;
    s->drop_due -= (float)ticks;
    const float dull = 0.55f, body = 0.09f; /* the band that hisses */
    const float low_k = 1.0f - expf(-TAU * 260.0f / RATE);
    const float thick = 1.0f / (1.0f + 3.0f * s->liquid.viscosity);
    for (uint32_t part = 0; part < 16 && at < frames; ++part) {
        /* Births and drops fall between slices rather than all at the start. */
        const uint32_t end = part == 15 ? frames : frames * (part + 1) / 16;
        const uint32_t left = 16 - part;
        for (uint32_t k = (born + unit(n) * left) / left; k && born; --k, --born)
            add_bubble(s, f->largest);
        for (uint32_t k = (ticks + unit(n) * left) / left; k && ticks; --k, --ticks) {
            const float hz = 1800.0f + 5200.0f * unit(n) * unit(n);
            const float pole = expf(-900.0f / RATE);
            s->tick_c = 2.0f * pole * cosf(TAU * hz / RATE);
            s->tick_rr = pole * pole;
            s->tick_in += 0.05f * (0.2f + unit(n) * unit(n));
        }
        for (uint32_t b = 0; b < OBS_STREAM_BUBBLES; ++b) {
            float y1 = s->ring[b].y1, y2 = s->ring[b].y2, c = s->ring[b].c;
            const float rr = s->ring[b].rr, bend = s->ring[b].bend;
            float in = s->ring[b].in * crowd;
            if (in == 0.0f && fabsf(y1) + fabsf(y2) < 2.0e-6f) {
                s->ring[b].y1 = s->ring[b].y2 = 0.0f;
                continue;
            }
            for (uint32_t i = at; i < end; ++i) {
                const float y = c * y1 - rr * y2 + in;
                in = 0.0f;
                y2 = y1;
                y1 = y;
                mono[i] += y;
            }
            s->ring[b].in = 0.0f;
            s->ring[b].y1 = y1;
            s->ring[b].y2 = y2;
            s->ring[b].c = c > 0.0f ? c * bend : c;
        }
        at = end;
    }
    for (uint32_t i = 0; i < frames; ++i) {
        const float t = (float)i / (float)frames;
        const float swell = swell_from + (s->swell - swell_from) * t;
        const float x = bipolar(n);
        s->low[0] += (x - s->low[0]) * dull;
        s->low[1] += (s->low[0] - s->low[1]) * body;
        s->low[2] += (x - s->low[2]) * low_k;
        s->low[3] += (s->low[2] - s->low[3]) * low_k;
        const float y = s->tick_c * s->tick[0] - s->tick_rr * s->tick[1] + s->tick_in;
        s->tick[1] = s->tick[0];
        s->tick[0] = y;
        s->tick_in = 0.0f;
        const float hiss = (s->low[0] - s->low[1]) * 0.30f * f->spray * thick;
        const float deep = s->low[3] * 2.6f * f->rush;
        const float level = before + (f->level - before) * t;
        mono[i] = (mono[i] + (hiss + deep) * swell + y) * level;
        mono[i] = mono[i] / (1.0f + 0.3f * fabsf(mono[i]));
    }
}

/// Flows

ObsFlow obs_flow_fall(const ObsLiquid *l, float litres, float height) {
    const float speed = sqrtf(2.0f * GRAVITY * fmaxf(height, 0.0f));
    const float power = l->density * litres * 1.0e-3f * GRAVITY * fmaxf(height, 0.0f); /* W */
    /* A jet drags its own volume of air along once it is fast enough. */
    const float share = clamp01((speed - 0.8f) / 6.0f);
    return (ObsFlow){.bubbles = fminf(700.0f * powf(fmaxf(litres, 0.0f), 0.6f) * (0.12f + share), 1500.0f),
                     .largest = fminf(0.0022f + 0.0032f * powf(fmaxf(litres, 0.0f), 0.4f), 0.022f),
                     .spray = clamp01(powf(power / 160.0f, 0.6f)),
                     .rush = clamp01(powf(power / 420.0f, 0.7f)),
                     .level = litres > 0.0f ? fminf(0.25f + 0.22f * powf(power, 0.28f), 1.3f) : 0.0f};
}

ObsFlow obs_flow_surf(float height, float crest) {
    crest = clamp01(crest);
    const float strong = clamp01(height / 2.5f);
    return (ObsFlow){.bubbles = 1400.0f * crest * sqrtf(strong) + 30.0f,
                     .largest = 0.002f + 0.016f * strong * crest,
                     .spray = clamp01(0.10f + 1.1f * crest * sqrtf(strong)),
                     .rush = clamp01(0.10f + 1.2f * strong * crest * crest),
                     .level = 0.12f + 1.1f * sqrtf(strong) * (0.25f + 0.75f * crest)};
}
