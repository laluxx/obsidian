/// foley — sounds computed from material, force and size as they happen
#include "foley.h"
#include "audio.h"
#include <math.h>
#include <string.h>

#define RATE ((float)AUDIO_SAMPLE_RATE)
#define TAU 6.28318531f
#define FRAMES OBS_FOLEY_FRAMES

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
static void ring_until(float *out, uint32_t start, float hz, float decay, float gain,
                       float contact, float least) {
    if (hz >= 0.45f * RATE || start >= FRAMES) return;
    const float x = 1.7f * hz * contact;
    gain *= expf(-x * x);
    if (gain < least) return;
    const float r = expf(-1.0f / (decay * RATE));
    const float c = 2.0f * r * cosf(TAU * hz / RATE), rr = r * r;
    const float attack = fmaxf(contact, 0.0002f) * RATE;
    uint32_t left = (uint32_t)(logf(gain / least) * decay * RATE) + 1u;
    if (left > FRAMES - start) left = FRAMES - start;
    float y1 = 0.0f, y2 = -gain * sinf(TAU * hz / RATE) / r;
    for (uint32_t i = 0; i < left; ++i) {
        const float y = c * y1 - rr * y2;
        y2 = y1;
        y1 = y;
        out[start + i] += (float)i < attack ? y * (float)i / attack : y;
    }
}

static void ring(float *out, uint32_t start, float hz, float decay, float gain,
                 float contact) {
    ring_until(out, start, hz, decay, gain, contact, 1.0e-5f);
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

/// Bodies

/* Everything about a body that does not change from one contact to the next. */
typedef struct {
    ObsMode modes[OBS_BODY_MODES];
    uint32_t count;
    float hardness; /* divides the time things touch it */
    float weight_hz, weight, weight_decay;
    float grit;
    ObsSurface surface;
} Struck;

ObsGround obs_foley_ground(ObsSurface surface) {
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    return (ObsGround){obs_ground_body(surface), surface};
}

static Struck study(const ObsGround *ground, const ObsAir *air) {
    Struck s = {.surface = ground->surface, .grit = ground->body.matter.grit};
    s.count = obs_body_modes(&ground->body, air, s.modes);
    /* Soft things give way: the blow is longer, lower and swallowed. */
    const float firm = powf(ground->body.matter.young / 20.0e9f, 0.12f);
    s.hardness = fminf(fmaxf(firm, 0.30f), 1.7f);
    s.weight_hz = 78.0f * powf(s.hardness, 0.35f);
    s.weight = mix(0.44f, 0.32f, clamp01(s.hardness));
    s.weight_decay = 0.014f / powf(s.hardness, 0.6f);
    return s;
}

/* One contact. bend detunes the body; ringing lengthens its resonances. */
static void strike(float *out, uint32_t at, const Struck *s, float force,
                   float contact, float bend, float ringing, ObsFoleySeed *n) {
    contact /= s->hardness;
    for (uint32_t i = 0; i < s->count; ++i)
        ring(out, at, vary(n, s->modes[i].hz * bend, 0.045f),
             s->modes[i].decay * ringing * vary(n, 1.0f, 0.15f),
             0.85f * force * vary(n, s->modes[i].level, 0.35f), contact);
    thump(out, at, vary(n, s->weight_hz * bend, 0.08f), s->weight_decay,
          force * s->weight);
}

/* The jolt of being stopped, heard even from things too stiff to ring: one
 * swing of pressure as long as the contact. */
static void jolt(float *out, uint32_t start, float contact, float gain) {
    const uint32_t frames = (uint32_t)(fmaxf(contact, 0.00008f) * 2.0f * RATE) + 2u;
    for (uint32_t i = 0; i < frames && start + i < FRAMES; ++i) {
        const float t = (float)i / (float)frames;
        out[start + i] += sinf(TAU * t) * sinf(0.5f * TAU * t) * gain;
    }
}

/* What a foot does beyond its impact: rubs, folds, crunches or splashes. */
static void texture(float *out, uint32_t at, const Struck *s, float force,
                    float spread, ObsFoleySeed *n) {
    /* A sole rubs louder over a coarse skin, and higher over a hard one. */
    hiss(out, at, vary(n, 3200.0f * s->hardness, 0.25f), 1.1f, 0.10f * spread,
         0.28f * spread, force * mix(0.022f, 0.115f, s->grit), n);
    switch (s->surface) {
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
        grains(out, at, spread, 3 + (int)(10.0f * s->grit), 2600, 7800, 0.0011f,
               force * 0.055f, n);
        break;
    }
}

static void cloth(float *out, uint32_t at, float gain, ObsFoleySeed *n) {
    hiss(out, at, vary(n, 2700, 0.25f), 1.6f, 0.045f, 0.040f, gain, n);
}

/* Long enough for the slowest resonance to fade. */
static float tail(const Struck *s, float ringing, float least) {
    float longest = 0.0f;
    for (uint32_t i = 0; i < s->count; ++i)
        longest = fmaxf(longest, s->modes[i].decay);
    return fminf(fmaxf(least, 6.0f * ringing * longest + 0.15f), 2.5f);
}

/// Movement

uint32_t obs_foley_step(const ObsGround *ground, const ObsAir *air, float effort,
                        ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const Struck s = study(ground, air);
    effort = clamp01(effort);
    ObsFoleySeed *n = seed;
    /* Hurried feet land flatter, harder and closer together. */
    const float force = mix(0.20f, 1.0f, effort) * vary(n, 1.0f, 0.14f);
    const float contact = mix(0.00075f, 0.00022f, effort);
    const float roll = vary(n, mix(0.128f, 0.050f, effort), 0.12f);
    const float bend = vary(n, 1.0f, 0.05f);
    strike(mono, 0, &s, force, contact, bend, 1.0f, n);
    texture(mono, 0, &s, force * 0.75f, roll * 0.9f, n);
    const float toe = force * vary(n, mix(0.42f, 0.70f, effort), 0.15f);
    strike(mono, at_time(roll), &s, toe, contact * 1.5f, bend * 1.13f, 0.9f, n);
    texture(mono, at_time(roll * 0.8f), &s, toe, roll * 1.1f, n);
    /* The push that ends the stride. */
    const float off = roll + mix(0.12f, 0.05f, effort);
    texture(mono, at_time(off), &s, force * mix(0.10f, 0.42f, effort), 0.07f, n);
    cloth(mono, at_time(roll * 0.4f), 0.010f + 0.022f * effort, n);
    return finish(mono, tail(&s, 1.0f, 0.7f), 0.85f);
}

uint32_t obs_foley_jump(const ObsGround *ground, const ObsAir *air,
                        ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const Struck s = study(ground, air);
    texture(mono, 0, &s, 0.85f, 0.075f, seed);
    strike(mono, at_time(0.02f), &s, 0.30f, 0.0007f, 1.1f, 0.8f, seed);
    cloth(mono, at_time(0.01f), 0.060f, seed);
    return finish(mono, tail(&s, 0.8f, 0.6f), 0.8f);
}

uint32_t obs_foley_land(const ObsGround *ground, const ObsAir *air, float fall,
                        ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const Struck s = study(ground, air);
    fall = clamp01(fall);
    const float force = mix(0.65f, 1.5f, fall);
    /* Two feet never arrive together. */
    const float second = vary(seed, 0.024f, 0.5f);
    strike(mono, 0, &s, force, 0.0003f, 0.92f, 1.2f, seed);
    strike(mono, at_time(second), &s, force * 0.8f, 0.0004f, 0.97f, 1.1f, seed);
    texture(mono, 0, &s, force, 0.09f, seed);
    texture(mono, at_time(second), &s, force * 0.7f, 0.12f, seed);
    thump(mono, 0, 52.0f, 0.035f, 0.35f * force);
    cloth(mono, at_time(0.015f), 0.07f * force, seed);
    return finish(mono, tail(&s, 1.2f, 0.9f), 0.85f);
}

/// Objects

uint32_t obs_foley_hit(const ObsGround *struck, const ObsBody *striker,
                       const ObsAir *air, float speed, ObsFoleySeed *seed,
                       float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const Struck a = study(struck, air);
    const Struck b = study(&(ObsGround){*striker, OBS_SURFACE_COUNT}, air);
    const float contact = obs_contact_time(&struck->body, striker, speed);
    const float weight = powf(obs_body_mass(striker) / 1.5f, 0.18f);
    const float push = powf(clamp01(speed / 9.0f), 0.7f) *
                       fminf(fmaxf(weight, 0.4f), 1.4f);
    const Struck *both[2] = {&a, &b};
    for (int k = 0; k < 2; ++k)
        for (uint32_t i = 0; i < both[k]->count; ++i)
            ring(mono, 0, vary(seed, both[k]->modes[i].hz, 0.02f),
                 both[k]->modes[i].decay * vary(seed, 1.0f, 0.1f),
                 (k ? 0.55f : 1.0f) * push * vary(seed, both[k]->modes[i].level, 0.35f),
                 contact);
    thump(mono, 0, vary(seed, a.weight_hz, 0.08f), a.weight_decay, 0.8f * push * a.weight);
    jolt(mono, 0, contact, 0.45f * push);
    hiss(mono, 0, 4200.0f * a.hardness, 1.2f, 0.0008f, 0.006f,
         push * 0.30f * a.grit * b.hardness, seed);
    if (struck->surface == OBS_SURFACE_GRASS || struck->surface == OBS_SURFACE_GRAVEL ||
        struck->surface == OBS_SURFACE_WATER || struck->surface == OBS_SURFACE_CARPET)
        texture(mono, 0, &a, 0.9f * push, 0.06f, seed);
    return finish(mono, fmaxf(tail(&a, 1.0f, 0.4f), tail(&b, 1.0f, 0.4f)), 0.9f);
}

/* The few resonances that make a small thing known. Returns the longest. */
static float clink(float *out, uint32_t at, const ObsMode *modes, uint32_t count,
                   float gain, float contact, float ringing, ObsFoleySeed *n) {
    float longest = 0.0f;
    for (uint32_t i = 0; i < count && i < 5u; ++i) {
        const float decay = modes[i].decay * ringing * vary(n, 1.0f, 0.2f);
        /* Among so many, what has faded to a thousandth is not heard. */
        ring_until(out, at, vary(n, modes[i].hz, 0.05f), decay,
                   gain * vary(n, modes[i].level, 0.4f), contact, 6.0e-4f);
        longest = fmaxf(longest, decay);
    }
    return longest;
}

uint32_t obs_foley_shatter(const ObsBody *whole, const ObsBody *pieces, uint32_t count,
                           uint32_t all, const ObsAir *air, float violence,
                           ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const ObsMatter *m = &whole->matter;
    const Struck s = study(&(ObsGround){*whole, OBS_SURFACE_COUNT}, air);
    violence = fminf(fmaxf(violence, 1.0f), 4.0f);
    const float force = mix(0.55f, 1.0f, (violence - 1.0f) / 3.0f);
    const float mass = obs_body_mass(whole);
    const float weight = fminf(fmaxf(powf(mass / 2.0f, 0.2f), 0.45f), 1.5f);
    /* Brittle things let go at once, tough ones tear from fibre to fibre. */
    const float tough = clamp01(logf(fmaxf(m->crack, 1.0f) / 60.0f) / 2.76f);
    const float crisp = 1.0f - tough;
    const float across = fmaxf(fmaxf(whole->size[0], whole->size[1]), whole->size[2]);
    const float running = across / (0.38f * obs_matter_speed(m)); /* of the crack */

    /* The body sounds once more, cut short by its own end. */
    strike(mono, 0, &s, 0.8f * force * weight, 0.00012f, 1.0f, 0.10f + 0.25f * tough, seed);
    jolt(mono, 0, 0.00012f + 0.0008f * tough, 0.9f * force * weight);
    thump(mono, 0, vary(seed, s.weight_hz, 0.1f), s.weight_decay * (1.0f + 1.5f * tough),
          0.7f * force * weight);
    /* The crack itself: branches by the hundred, at the speed it runs. */
    const int branches = (int)(40.0f + 5.0f * (float)all * crisp);
    const float spread = running + mix(0.010f, 0.16f, tough);
    const float top = fminf(16000.0f * s.hardness, 15000.0f);
    grains(mono, 0, spread, branches, mix(2600.0f, 380.0f, tough), top,
           mix(0.0011f, 0.0030f, tough), force * mix(0.42f, 0.55f, tough), seed);
    hiss(mono, 0, mix(7400.0f, 1700.0f, tough), 1.0f, 0.0006f + 0.004f * tough,
         mix(0.016f, 0.05f, tough), force * mix(0.42f, 0.30f, tough), seed);
    /* Fibres snap one after another, each a small crack of its own. */
    const int tears = (int)(9.0f * tough * violence + 0.5f);
    for (int i = 0; i < tears; ++i) {
        const float u = unit(seed);
        const uint32_t at = at_time(0.006f + 0.24f * u * u);
        const float g = force * (0.25f + 0.55f * unit(seed)) * (1.0f - 0.6f * u);
        strike(mono, at, &s, 0.45f * g, 0.0004f, vary(seed, 1.9f, 0.5f), 0.35f, seed);
        hiss(mono, at, vary(seed, 2400.0f, 0.4f), 1.1f, 0.0008f, 0.007f, 0.8f * g, seed);
    }
    /* What was stone comes down as grit. */
    grains(mono, at_time(0.02f), 0.55f, (int)(130.0f * m->grit * weight), 420.0f, 5200.0f,
           0.0028f, 0.40f * force * m->grit, seed);
    /* Pieces ring as they part, and once more where they touch each other. */
    float longest = s.count ? s.modes[0].decay * 0.35f : 0.0f;
    const float each = force * mix(0.55f, 0.30f, tough) / sqrtf(fmaxf((float)count, 1.0f));
    for (uint32_t i = 0; i < count; ++i) {
        ObsMode modes[OBS_BODY_MODES];
        const uint32_t known = obs_body_modes(&pieces[i], air, modes);
        for (int again = 0; again < 2; ++again) {
            const float u = unit(seed);
            const uint32_t at = at_time(again ? 0.03f + 0.32f * u : running * u);
            longest = fmaxf(longest,
                            clink(mono, at, modes, known, each * (again ? 0.6f : 1.6f),
                                  0.00004f / s.hardness, again ? 0.9f : 0.5f, seed));
        }
    }
    return finish(mono, fminf(0.75f + 5.0f * longest, 2.5f), 0.95f);
}

uint32_t obs_foley_landings(const ObsBody *things, const float *speeds, uint32_t count,
                            const ObsGround *on, const ObsAir *air, ObsFoleySeed *seed,
                            float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const Struck floor = study(on, air);
    float longest = 0.0f;
    for (uint32_t i = 0; i < count && i < OBS_FOLEY_LANDINGS; ++i) {
        const uint32_t at = at_time(unit(seed) / 60.0f); /* somewhere in the frame */
        const float weight = fminf(powf(obs_body_mass(&things[i]) / 0.4f, 0.28f), 1.3f);
        const float push = powf(clamp01(speeds[i] / 8.0f), 0.8f) * weight;
        const float contact = obs_contact_time(&on->body, &things[i], speeds[i]);
        ObsMode modes[OBS_BODY_MODES];
        const uint32_t known = obs_body_modes(&things[i], air, modes);
        longest = fmaxf(longest, clink(mono, at, modes, known, 0.8f * push, contact, 0.8f,
                                       seed));
        strike(mono, at, &floor, 0.30f * push * weight, contact * floor.hardness, 1.0f,
               0.6f, seed);
    }
    return finish(mono, fminf(0.12f + 6.0f * longest, 1.6f), 0.9f);
}

void obs_foley_bar_modes(const ObsMatter *matter, float hz, ObsMode modes[OBS_BAR_MODES]) {
    /* Transverse modes of a bar free at both ends, undercut so the second
     * sits two octaves up, as on a vibraphone. */
    static const float ratio[OBS_BAR_MODES] = {1.0f, 3.98f, 9.2f, 16.4f, 24.8f};
    static const float level[OBS_BAR_MODES] = {0.60f, 0.26f, 0.12f, 0.06f, 0.03f};
    for (int i = 0; i < OBS_BAR_MODES; ++i)
        /* The cord it hangs from takes a little; its own matter the rest. */
        modes[i] = (ObsMode){.hz = hz * ratio[i],
                             .decay = 1.0f / (1.15f * powf(hz / 440.0f, 0.35f) *
                                                  powf(ratio[i], 0.55f) +
                                              0.95f * hz * ratio[i] * matter->loss),
                             .level = level[i]};
}

uint32_t obs_foley_bar(const ObsMatter *matter, float hz, float force,
                       ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    ObsMode modes[OBS_BAR_MODES];
    obs_foley_bar_modes(matter, hz, modes);
    const float firm = fminf(fmaxf(powf(matter->young / 60.0e9f, 0.2f), 0.2f), 1.4f);
    force = clamp01(force);
    const float contact = mix(0.0007f, 0.00012f, force) / firm;
    float longest = 0.0f;
    for (int i = 0; i < OBS_BAR_MODES; ++i) {
        const float d = modes[i].decay, g = modes[i].level * mix(0.35f, 0.95f, force);
        longest = fmaxf(longest, d);
        /* Two near-equal modes beat slowly, like any real bar. */
        ring(mono, 0, modes[i].hz, d, g, contact);
        ring(mono, 0, modes[i].hz * vary(seed, 1.0016f, 0.0008f), d * 0.9f, g * 0.4f, contact);
    }
    hiss(mono, 0, 3200, 1.0f, 0.0006f, 0.004f, 0.10f * force, seed);
    return finish(mono, fminf(6.0f * longest + 0.2f, 2.5f), 0.8f);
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

uint32_t obs_foley_tick(bool tock, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float p = tock ? 0.79f : 1.0f;
    static const float modes[5][3] = {{410, 0.030f, 0.40f}, {905, 0.016f, 0.45f}, {1720, 0.010f, 0.35f}, {3150, 0.006f, 0.25f}, {5400, 0.003f, 0.16f}};
    for (int k = 0; k < 2; ++k) { /* the tooth drops, then the pallet follows */
        const uint32_t from = at_time(k ? 0.0085f : 0.0f);
        for (int m = 0; m < 5; ++m) {
            const float hz = modes[m][0] * p * (1.0f + 0.01f * bipolar(seed));
            for (uint32_t i = from; i < at_time(0.2f); ++i) {
                const float t = (float)(i - from) / RATE;
                mono[i] += (k ? 0.45f : 1.0f) * modes[m][2] * expf(-t / modes[m][1]) * sinf(TAU * hz * t);
            }
        }
    }
    return finish(mono, 0.2f, 0.5f);
}

uint32_t obs_foley_string(float hz, float force, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    force = clamp01(force);
    hz = fminf(fmaxf(hz, 40.0f), 4000.0f);
    /* A loop as long as one swing. What does not fit into whole samples, and the
     * half sample its own average takes, an all-pass makes up for. */
    const float swing = RATE / hz;
    const uint32_t length = (uint32_t)(swing - 0.5f - 0.2f);
    const float rest = swing - 0.5f - (float)length, c = (1.0f - rest) / (1.0f + rest);
    float line[2048];
    if (length < 2 || length > 2048)
        return 0;
    /* Plucked a seventh along: every seventh partial is missing. */
    float soft = 0.0f, mean = 0.0f;
    const float dull = mix(0.92f, 0.25f, force); /* a soft finger is a wide one */
    for (uint32_t i = 0; i < length; ++i) {
        soft += (bipolar(seed) - soft) * (1.0f - dull);
        line[i] = soft;
    }
    float raw[2048];
    memcpy(raw, line, length * sizeof(*raw));
    for (uint32_t i = 0; i < length; ++i) {
        line[i] = raw[i] - raw[(i + length - length / 7) % length];
        mean += line[i] / (float)length;
    }
    float most = 1.0e-6f;
    for (uint32_t i = 0; i < length; ++i) {
        line[i] -= mean;
        most = fmaxf(most, fabsf(line[i]));
    }
    for (uint32_t i = 0; i < length; ++i) line[i] /= most;
    const float seconds = fminf(2.4f, (float)FRAMES / RATE), lasts = 1.9f * powf(220.0f / hz, 0.45f);
    const float keep = expf(-6.9f / (lasts * hz));
    float x1 = 0.0f, y1 = 0.0f, last = line[length - 1];
    uint32_t at = 0;
    for (uint32_t i = 0; i < at_time(seconds) && i < FRAMES; ++i) {
        const float now = line[at], x = keep * 0.5f * (now + last), y = c * (x - y1) + x1;
        last = now;
        x1 = x;
        y1 = y;
        line[at] = y;
        at = at + 1 == length ? 0 : at + 1;
        mono[i] = now;
    }
    return finish(mono, seconds, mix(0.35f, 0.8f, force));
}

uint32_t obs_foley_pipe(float hz, float seconds, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    seconds = fminf(fmaxf(seconds, 0.15f), (float)FRAMES / RATE - 0.3f);
    const float rise = 0.035f + 6.0f / hz, end = seconds + 0.22f;
    float phase[7], breath = 0.0f, narrow = 0.0f;
    for (int h = 0; h < 7; ++h) phase[h] = TAU * unit(seed);
    const float turn = TAU * hz / RATE;
    for (uint32_t i = 0; i < at_time(end) && i < FRAMES; ++i) {
        const float t = (float)i / RATE;
        const float stands = (1.0f - expf(-t / rise)) * (t > seconds ? expf(-(t - seconds) / 0.05f) : 1.0f);
        /* Higher partials speak first, and weaken as the tone settles. */
        const float chiff = expf(-t / (1.2f * rise));
        const float wave = 0.0012f * sinf(TAU * 5.1f * t) * clamp01((t - 0.4f) * 2.0f);
        float v = 0.0f;
        for (int h = 0; h < 7; ++h) {
            static const float level[7] = {1.0f, 0.42f, 0.23f, 0.10f, 0.06f, 0.03f, 0.02f};
            phase[h] += turn * (float)(h + 1) * (1.0f + wave);
            if (hz * (float)(h + 1) < 0.45f * RATE)
                v += level[h] * (h ? 1.0f + 1.6f * chiff : 1.0f) * sinf(phase[h]);
        }
        /* Air at the lip, tuned a little by the pipe. */
        breath += (bipolar(seed) - breath) * 0.30f;
        narrow += (breath - narrow) * fminf(3.0f * turn, 0.9f);
        mono[i] = stands * v * 0.5f + (0.05f + 0.35f * chiff) * stands * (breath - narrow);
    }
    return finish(mono, end + 0.12f, 0.6f);
}

uint32_t obs_foley_quench(float heat, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    /* First steam keeps the water off and it only hisses; then the film breaks,
     * and it boils in bursts, lower and lower as the metal cools. */
    const float film = 0.10f + 0.32f * heat;
    hiss(mono, 0, 5200.0f, 1.1f, 0.03f, 0.18f + 0.22f * heat, 0.10f + 0.16f * heat, seed);
    hiss(mono, at_time(0.4f * film), 2300.0f, 0.9f, 0.08f, 0.24f + 0.20f * heat, 0.16f * heat, seed);
    const int bursts = (int)(20.0f + 90.0f * heat);
    for (int i = 0; i < bursts; ++i) {
        const float t = unit(seed), when = film + (1.8f - film) * t * t;
        ring(mono, at_time(when), vary(seed, 1500.0f - 1050.0f * t, 0.5f), 0.004f + 0.010f * unit(seed), (0.05f + 0.10f * heat) * (1.0f - 0.8f * t), 0.0003f);
    }
    thump(mono, 0, 95.0f, 0.05f, 0.10f + 0.10f * heat);
    return finish(mono, 2.2f, 0.5f + 0.3f * heat);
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

uint32_t obs_foley_flight(float speed, float size, const ObsAir *air,
                          ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    /* Eddies leave a body 0.2 v/d times a second and break into ever smaller
     * ones; what is heard is that cascade, much higher and much noisier. */
    const float shed = 0.2f * speed / fmaxf(size, 0.02f);
    const float hz = fminf(fmaxf(60.0f * shed, 180.0f), 4200.0f);
    const float loud = fminf(powf(speed / 9.0f, 2.5f), 2.0f) *
                       obs_air_density(air) / 1.2f;
    hiss(mono, 0, hz, 0.9f, 0.055f, 0.050f, 0.24f * loud, seed);
    hiss(mono, at_time(0.02f), 2.6f * hz, 1.3f, 0.045f, 0.040f, 0.06f * loud, seed);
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

/// Far away

/* A tone whose pitch, loudness and rasp follow a line through a few points. */
typedef struct { float at, hz, level; } Bend;
static void glide(float *mono, float when, const Bend *line, int points, float rasp, float bright,
                  float gain, ObsFoleySeed *n) {
    const uint32_t start = at_time(when), count = at_time(line[points - 1].at);
    float phase = 0.0f, rough = 0.0f;
    int k = 0;
    for (uint32_t i = 0; i < count && start + i < FRAMES; ++i) {
        const float t = (float)i / RATE;
        while (k < points - 2 && t > line[k + 1].at) ++k;
        float u = clamp01((t - line[k].at) / (line[k + 1].at - line[k].at));
        u = u * u * (3.0f - 2.0f * u);
        rough += (bipolar(n) - rough) * 0.02f;
        phase = fmodf(phase + TAU * mix(line[k].hz, line[k + 1].hz, u) * (1.0f + rasp * rough) / RATE, TAU);
        const float level = mix(line[k].level, line[k + 1].level, u);
        float x = 0.0f, h = 1.0f;
        for (int p = 1; p <= 5; ++p, h *= bright) x += h * sinf((float)p * phase);
        mono[start + i] += gain * level * x * (1.0f + 2.0f * rasp * rough);
    }
}

uint32_t obs_foley_gull(ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float p = mix(0.85f, 1.15f, unit(seed));
    const int cries = 1 + (int)(4.0f * unit(seed));
    float when = 0.0f;
    for (int i = 0; i < cries && when < 1.7f; ++i) {
        const float last = vary(seed, i ? 0.24f : 0.55f, 0.2f), high = p * vary(seed, 1180.0f, 0.06f);
        const Bend cry[4] = {{0, 0.72f * high, 0}, {0.18f * last, high, 1}, {0.6f * last, 0.86f * high, 0.7f}, {last, 0.55f * high, 0}};
        glide(mono, when, cry, 4, 0.10f, 0.62f, 0.20f, seed);
        when += last + mix(0.05f, 0.14f, unit(seed));
    }
    return finish(mono, fminf(when + 0.05f, 2.4f), 0.8f);
}

uint32_t obs_foley_owl(ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float hz = mix(330.0f, 400.0f, unit(seed));
    /* Hoo ... hu, hu-hoooo. */
    static const float at[4] = {0.0f, 1.05f, 1.27f, 1.46f}, last[4] = {0.42f, 0.13f, 0.12f, 0.80f};
    for (int i = 0; i < 4; ++i) {
        const Bend hoot[4] = {{0, 0.94f * hz, 0}, {0.25f * last[i], hz, 1}, {0.7f * last[i], 0.99f * hz, 0.8f}, {last[i], 0.92f * hz, 0}};
        glide(mono, at[i], hoot, 4, i == 3 ? 0.05f : 0.02f, 0.10f, 0.32f, seed);
    }
    return finish(mono, 2.35f, 0.8f);
}

uint32_t obs_foley_bell(float hz, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    static const float part[7][3] = {{0.5f, 2.6f, 0.30f}, {1.0f, 1.5f, 0.32f}, {1.19f, 1.1f, 0.26f}, {1.5f, 0.8f, 0.14f},
                                     {2.0f, 0.7f, 0.24f}, {2.66f, 0.3f, 0.12f}, {4.1f, 0.14f, 0.07f}};
    for (int i = 0; i < 7; ++i)
        for (int twin = 0; twin < 2; ++twin) /* no casting is quite round: each one beats */
            ring(mono, 0, hz * part[i][0] * (twin ? 1.0023f : 1.0f) * vary(seed, 1.0f, 0.0008f), part[i][1], 0.5f * part[i][2], 0.0012f);
    const uint32_t end = at_time(0.5f); /* cut short by the buffer, not by the bell */
    for (uint32_t i = 0; i < end; ++i) {
        const float left = (float)i / (float)end;
        mono[FRAMES - 1 - i] *= left * left;
    }
    return finish(mono, (float)FRAMES / RATE, 0.75f);
}

uint32_t obs_foley_groan(float hz, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float a = vary(seed, hz, 0.12f), b = a * mix(0.72f, 1.25f, unit(seed)), last = mix(1.5f, 2.35f, unit(seed));
    const Bend line[4] = {{0, a, 0}, {0.3f * last, 0.5f * (a + b), 0.8f}, {0.62f * last, b, 1}, {last, 0.93f * b, 0}};
    glide(mono, 0, line, 4, 0.14f, 0.55f, 0.20f, seed);
    /* It sets the rest of the pipe going. */
    for (int i = 0; i < 4; ++i)
        ring(mono, at_time(last * mix(0.1f, 0.7f, unit(seed))), hz * mix(2.5f, 7.0f, unit(seed)), 0.16f, 0.05f, 0.002f);
    return finish(mono, fminf(last + 0.1f, 2.48f), 0.75f);
}

uint32_t obs_foley_creak(ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    /* It sticks and slips, faster while it is leant on. */
    const float last = mix(0.35f, 0.9f, unit(seed)), body = mix(260.0f, 420.0f, unit(seed));
    for (float t = 0.0f; t < last;) {
        const float push = sinf(0.5f * TAU * t / last), force = 0.10f + 0.30f * push * unit(seed);
        ring(mono, at_time(t), vary(seed, body, 0.03f), 0.018f, 0.6f * force, 0.0004f);
        ring(mono, at_time(t), vary(seed, 2.7f * body, 0.05f), 0.009f, 0.5f * force, 0.0002f);
        ring(mono, at_time(t), vary(seed, 6.1f * body, 0.08f), 0.004f, 0.35f * force, 0.0001f);
        t += vary(seed, mix(0.040f, 0.011f, push), 0.35f);
    }
    return finish(mono, last + 0.15f, 0.7f);
}

uint32_t obs_foley_thunder(float near, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    near = clamp01(near);
    /* The bolt is kilometres long: its parts arrive one after the other. */
    float slow = 0.0f, slower = 0.0f, roll = 0.0f, want = 0.0f;
    const float cut = 1.0f - expf(-TAU * mix(70.0f, 420.0f, near) / RATE);
    for (uint32_t i = 0; i < FRAMES; ++i) {
        const float t = (float)i / (float)FRAMES;
        if (i % 4096 == 0) want = powf(unit(seed), 1.5f);
        roll += (want - roll) * 0.0004f;
        slow += (bipolar(seed) - slow) * cut;
        slower += (slow - slower) * cut;
        const float shape = fminf(t / mix(0.25f, 0.02f, near), 1.0f) * (1.0f - t) * (1.0f - t);
        mono[i] = slower * shape * (0.35f + 1.3f * roll) * mix(9.0f, 4.0f, near);
    }
    if (near > 0.6f) hiss(mono, 0, 1800.0f, 0.8f, 0.002f, 0.12f, 0.8f * near, seed);
    return finish(mono, (float)FRAMES / RATE, 0.9f);
}

uint32_t obs_foley_shimmer(float hz, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    static const float part[4][2] = {{1.0f, 0.26f}, {2.0f, 0.10f}, {2.76f, 0.06f}, {5.4f, 0.025f}};
    const float peak = mix(0.25f, 0.55f, unit(seed)), last = 2.45f;
    for (int i = 0; i < 4; ++i)
        for (int twin = -1; twin <= 1; twin += 2) {
            const float f = hz * part[i][0] * (1.0f + 0.0011f * (float)twin * vary(seed, 1.0f, 0.5f)), start = TAU * unit(seed);
            for (uint32_t k = 0; k < at_time(last); ++k) {
                const float t = (float)k / (last * RATE), up = t < peak ? t / peak : (1.0f - t) / (1.0f - peak);
                mono[k] += 0.5f * part[i][1] * up * up * up * sinf(start + TAU * fmodf(f * (float)k / RATE, 1.0f));
            }
        }
    return finish(mono, last, 0.8f);
}

uint32_t obs_foley_passage(const float *hz, uint32_t count, ObsFoleySeed *seed, float *mono) {
    memset(mono, 0, FRAMES * sizeof(*mono));
    const float opens = 0.62f, last = 2.45f;
    float low = 0.0f, band = 0.0f;
    for (uint32_t i = 0; i < at_time(last); ++i) {
        const float t = (float)i / RATE;
        const float in = t < opens ? powf(t / opens, 3.0f) : expf(-(t - opens) * 3.4f);
        const float f = 2.0f * sinf(0.5f * TAU * (160.0f + 1500.0f * in) / RATE), x = bipolar(seed);
        low += f * band; /* a filter that opens with the gust */
        band += f * (x - low - 1.1f * band);
        mono[i] = 0.34f * in * (band + 0.5f * low);
    }
    for (uint32_t v = 0; v < count; ++v) {
        const float start = TAU * unit(seed), from = opens - 0.10f + 0.07f * (float)v;
        for (uint32_t i = at_time(from); i < at_time(last); ++i) {
            const float t = (float)i / RATE - from, left = (last - from - t) / (last - from);
            mono[i] += 0.42f / (float)count * (1.0f - expf(-7.0f * t)) * left * left *
                       (sinf(start + TAU * fmodf(hz[v] * t, 1.0f)) + 0.25f * sinf(TAU * fmodf(2.003f * hz[v] * t, 1.0f)));
        }
    }
    return finish(mono, last, 0.85f);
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

static float shore_sample(ObsFoleySeed *n, float *s, float phase) {
    /* It rises slowly, breaks, and the foam sinks into the sand. */
    const float turn = phase / TAU * 2.0f, t = turn - floorf(turn), late = floorf(turn) > 0.0f ? 0.72f : 1.0f;
    const float up = t < 0.38f ? powf(t / 0.38f, 2.4f) : expf(-(t - 0.38f) * 5.2f);
    const float foam = t > 0.36f ? (1.0f - expf(-(t - 0.36f) * 22.0f)) * expf(-(t - 0.36f) * 3.0f) : 0.0f;
    const float x = bipolar(n);
    s[0] += (x - s[0]) * (0.020f + 0.055f * up);
    s[1] += (s[0] - s[1]) * 0.05f;
    s[2] += (x - s[2]) * 0.34f;
    return late * (s[1] * (0.35f + 3.4f * up) + (s[2] - s[0]) * (0.010f + 0.16f * foam));
}

void obs_foley_shore(ObsFoleySeed seed, float *mono, uint32_t frames) {
    make_loop(seed, mono, frames, shore_sample);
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

/// Machines

/* Adds a decaying partial that wraps round the end of a loop. */
static void pluck(float *mono, uint32_t frames, float when, float hz, float decay,
                  float gain, float droop) {
    const uint32_t start = at_time(when), count = at_time(6.0f * decay);
    float phase = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float t = (float)i / RATE;
        phase += TAU * hz * (1.0f + droop * expf(-t / 0.018f)) / RATE;
        mono[(start + i) % frames] +=
            sinf(phase) * expf(-t / decay) * fminf(t / 0.001f, 1.0f) * gain;
    }
}

static void puff(float *mono, uint32_t frames, float when, float smooth, float decay,
                 float gain, ObsFoleySeed *n) {
    const uint32_t start = at_time(when), count = at_time(6.0f * decay);
    float low = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float x = bipolar(n);
        low += (x - low) * smooth;
        const float y = smooth < 0.5f ? low : x - low;
        mono[(start + i) % frames] += y * expf(-(float)i / (decay * RATE)) * gain;
    }
}

void obs_foley_engine(ObsFoleySeed seed, float *mono, uint32_t frames) {
    memset(mono, 0, frames * sizeof(*mono));
    /* Eight fires in two turns. A cross-plane crank sends them unevenly down
     * two pipes, which is the burble. */
    static const float pipe[8] = {1.0f, 0.55f, 0.95f, 0.62f, 0.50f, 1.05f, 0.58f, 0.90f};
    const float seconds = (float)frames / RATE;
    const float cycles = floorf(seconds * 5.9f);
    for (float c = 0.0f; c < cycles; ++c)
        for (int k = 0; k < 8; ++k) {
            const float when = (c + ((float)k + 0.05f * bipolar(&seed)) / 8.0f) /
                               cycles * seconds;
            const float gain = 0.30f * pipe[k] * vary(&seed, 1.0f, 0.18f);
            pluck(mono, frames, when, 74.0f, 0.020f, gain, 0.8f);
            pluck(mono, frames, when, 158.0f, 0.013f, 0.5f * gain, 0.4f);
            pluck(mono, frames, when, 391.0f, 0.007f, 0.22f * gain, 0.2f);
            puff(mono, frames, when, 0.10f, 0.009f, 1.1f * gain, &seed);
            if (k % 2) /* valves */
                pluck(mono, frames, when + 0.006f, 2350.0f, 0.0016f, 0.03f, 0.0f);
        }
    for (uint32_t i = 0; i < frames; ++i) mono[i] = mono[i] / (1.0f + fabsf(mono[i]));
}

void obs_foley_groove(ObsFoleySeed seed, float *mono, uint32_t frames) {
    memset(mono, 0, frames * sizeof(*mono));
    static const float root[4] = {55.0f, 65.41f, 73.42f, 49.0f}; /* Am C Dm G */
    static const float third[4] = {1.189f, 1.26f, 1.189f, 1.26f};
    static const uint8_t kick[2] = {0x49, 0x11}, bass[2] = {0x5B, 0x6D};
    const int steps = (int)((float)frames / RATE * 8.0f);
    for (int i = 0; i < steps; ++i) {
        const int in_bar = i % 16, bar = (i / 16) % 4;
        const float when = (float)i / 8.0f + (i % 2 ? 0.018f : 0.0f); /* swing */
        if (kick[in_bar / 8] >> (in_bar % 8) & 1)
            pluck(mono, frames, when, 52.0f, 0.085f, 0.50f, 2.6f);
        if (in_bar % 8 == 4) {
            pluck(mono, frames, when, 186.0f, 0.045f, 0.20f, 0.5f);
            puff(mono, frames, when, 0.60f, 0.055f, 0.22f, &seed);
        }
        puff(mono, frames, when, 0.86f, i % 4 == 2 ? 0.040f : 0.012f,
             i % 2 ? 0.05f : 0.10f, &seed);
        if (bass[in_bar / 8] >> (in_bar % 8) & 1) {
            const float hz = root[bar] * (in_bar == 14 ? 1.5f : 1.0f);
            pluck(mono, frames, when, hz, 0.16f, 0.22f, 0.0f);
            pluck(mono, frames, when, 2.0f * hz, 0.10f, 0.14f, 0.0f);
            pluck(mono, frames, when, 3.0f * hz, 0.06f, 0.07f, 0.0f);
        }
        if (in_bar == 2 || in_bar == 7 || in_bar == 10) {
            const float note[4] = {1.0f, third[bar], 1.498f, 1.782f};
            for (int k = 0; k < 4; ++k)
                for (int h = 1; h < 4; ++h)
                    pluck(mono, frames, when, 4.0f * root[bar] * note[k] * (float)h,
                          0.17f / (float)h, 0.055f / (float)(h * h), 0.0f);
        }
    }
    /* A palm-sized speaker has no bass and a hard edge. */
    float low = 0.0f;
    const float k = 1.0f - expf(-TAU * 95.0f / RATE);
    for (int pass = 0; pass < 2; ++pass) /* the first settles the filter */
        for (uint32_t i = 0; i < frames; ++i) {
            const float x = mono[i];
            low += (x - low) * k;
            if (pass) mono[i] = 1.3f * (x - low) / (1.0f + 0.8f * fabsf(x - low));
        }
}
