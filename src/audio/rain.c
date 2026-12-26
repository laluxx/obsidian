/// rain — the sound of drops that landed, one by one, and of nothing else
#include "rain.h"
#include "audio.h"
#include <math.h>
#include <string.h>

#define RATE ((float)AUDIO_SAMPLE_RATE)
/* Seconds over which what one frame saw is spread, thickest in the middle: laid
 * end to end, the frames then leave no beat. */
#define SCATTER 0.045f

static float random01(ObsRain *r) {
    r->random = r->random * 1664525u + 1013904223u;
    return (float)(r->random >> 8) / 16777216.0f;
}

/* What each surface answers with: a tone if it can ring, and a touch. */
typedef struct {
    float hz, spread;    /* of the tone, and by how many octaves drops differ */
    float seconds, tone; /* how long it rings, how loudly */
    float hush, hush_seconds, dull; /* noise: level, length, 0 bright .. 1 dull */
} Answer;
static const Answer ANSWERS[OBS_SURFACE_COUNT] = {
    [OBS_SURFACE_STONE] = {1500.0f, 1.1f, 0.0040f, 0.12f, 0.62f, 0.0034f, 0.87f},
    [OBS_SURFACE_WOOD] = {420.0f, 0.9f, 0.0140f, 0.42f, 0.16f, 0.0030f, 0.84f},
    [OBS_SURFACE_GRASS] = {260.0f, 0.8f, 0.0045f, 0.14f, 0.30f, 0.0085f, 0.95f},
    [OBS_SURFACE_METAL] = {1150.0f, 1.4f, 0.0550f, 0.26f, 0.12f, 0.0020f, 0.60f},
    [OBS_SURFACE_GLASS] = {1900.0f, 0.9f, 0.0260f, 0.26f, 0.14f, 0.0018f, 0.60f},
    [OBS_SURFACE_CARPET] = {180.0f, 0.6f, 0.0050f, 0.10f, 0.12f, 0.0060f, 0.94f},
    [OBS_SURFACE_GRAVEL] = {1800.0f, 1.2f, 0.0028f, 0.10f, 0.55f, 0.0044f, 0.83f},
    [OBS_SURFACE_WATER] = {0.0f, 0.0f, 0.0f, 0.60f, 0.05f, 0.0016f, 0.80f}};

float obs_rain_note(float radius, float chance) {
    /* Minnaert: a bubble of 3.26 mm sings at 1 kHz. A drop leaves one of about
     * its own size, now and then a much larger one. */
    const float bubble = fminf(fmaxf(radius, 0.0004f), 0.004f) * (0.75f + 1.6f * chance * chance);
    return fminf(3.26f / bubble, 5200.0f);
}

void obs_rain_start(ObsRain *rain, uint32_t seed) {
    memset(rain, 0, sizeof(*rain));
    rain->random = seed ? seed : 1u;
    rain->loud = 1.0f;
    rain->crowd = 1.0f;
}

bool obs_rain_land(ObsRain *rain, const ObsRainDrop *drop) {
    if (!(drop->radius > 0.0f) || !(drop->speed > 0.0f) || !(drop->gain > 0.0f) ||
        !isfinite(drop->radius + drop->speed + drop->gain) || (unsigned)drop->on >= OBS_SURFACE_COUNT)
        return false;
    const uint32_t head = atomic_load_explicit(&rain->head, memory_order_relaxed);
    if (head - atomic_load_explicit(&rain->tail, memory_order_acquire) == OBS_RAIN_POSTED)
        return false;
    rain->posted[head % OBS_RAIN_POSTED] = *drop;
    atomic_store_explicit(&rain->head, head + 1, memory_order_release);
    return true;
}

/* False when all ring already: that drop is lost among them. */
static bool strike(ObsRain *r, const ObsRainDrop *d) {
    uint32_t at = OBS_RAIN_RINGING;
    for (uint32_t i = 0; i < OBS_RAIN_RINGING && at == OBS_RAIN_RINGING; ++i) {
        const uint32_t k = (r->next + i) % OBS_RAIN_RINGING;
        if (r->ringing[k].wait < 0 || r->ringing[k].fade == 0.0f) at = k;
    }
    if (at == OBS_RAIN_RINGING) return false;
    r->next = (at + 1) % OBS_RAIN_RINGING;
    const Answer *a = &ANSWERS[d->on];
    const float mm = fminf(d->radius * 1000.0f, 4.0f), fast = fminf(d->speed, 10.0f) / 7.0f;
    const float energy = mm * sqrtf(mm) * fast; /* loudness, not joules */
    const float chance = random01(r);
    float hz, seconds, tone = a->tone * energy * (0.5f + 0.8f * random01(r)), bend = 0.0f;
    if (d->on == OBS_SURFACE_WATER) {
        hz = obs_rain_note(d->radius, chance);
        seconds = 0.35f * (0.6f + 0.8f * random01(r)) * 13.0f / hz + 0.008f;
        bend = 0.10f * random01(r); /* it rises as the hole above it closes */
        if (random01(r) < 0.45f) tone *= 0.15f; /* many trap no bubble at all */
    } else {
        hz = a->hz * exp2f(a->spread * (random01(r) - 0.5f)) / cbrtf(fmaxf(mm, 0.5f));
        seconds = a->seconds * (0.7f + 0.6f * random01(r));
    }
    const float turn = 6.2831853f * fminf(hz, 0.3f * RATE) / RATE;
    const float gain = 0.16f * fminf(d->gain, 1.5f) * r->crowd;
    r->ringing[at].re = 0.0f;
    r->ringing[at].im = gain * tone;
    r->ringing[at].turn = turn;
    r->ringing[at].fade = expf(-1.0f / (seconds * RATE));
    r->ringing[at].bend = bend * turn / (seconds * RATE);
    r->ringing[at].rise = 1.0f;
    r->ringing[at].soon = expf(-1.0f / (0.0006f * RATE));
    r->ringing[at].hush = gain * a->hush * energy;
    r->ringing[at].hush_fade = expf(-1.0f / (a->hush_seconds * sqrtf(fmaxf(mm, 0.3f)) * RATE));
    r->ringing[at].dull = a->dull;
    r->ringing[at].low = 0.0f;
    r->ringing[at].wait = (int32_t)(0.5f * (random01(r) + random01(r)) * SCATTER * RATE);
    return true;
}

void obs_rain_fill(void *state, float *mono, uint32_t frames) {
    ObsRain *r = state;
    memset(mono, 0, frames * sizeof(*mono));
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed);
    const uint32_t head = atomic_load_explicit(&r->head, memory_order_acquire);
    const uint32_t fell = head - tail;
    uint32_t heard = 0;
    for (; tail != head; ++tail) heard += strike(r, &r->posted[tail % OBS_RAIN_POSTED]);
    /* Those that are heard speak for those that are not. */
    if (fell) {
        const float many = fminf(sqrtf((float)fell / (float)(heard ? heard : 1u)), 2.0f);
        r->crowd += (many - r->crowd) * 0.1f;
    }
    atomic_store_explicit(&r->tail, tail, memory_order_release);
    for (uint32_t k = 0; k < OBS_RAIN_RINGING; ++k) {
        if (r->ringing[k].wait < 0 || r->ringing[k].fade == 0.0f) {
            r->ringing[k].wait = -1;
            continue;
        }
        uint32_t i = 0;
        if (r->ringing[k].wait > 0) {
            i = (uint32_t)r->ringing[k].wait < frames ? (uint32_t)r->ringing[k].wait : frames;
            r->ringing[k].wait -= (int32_t)i;
        }
        if (i == frames) continue;
        const float turn = r->ringing[k].turn, c = cosf(turn) * r->ringing[k].fade,
                    s = sinf(turn) * r->ringing[k].fade;
        float re = r->ringing[k].re, im = r->ringing[k].im, rise = r->ringing[k].rise;
        float hush = r->ringing[k].hush, low = r->ringing[k].low;
        const float soon = r->ringing[k].soon, hf = r->ringing[k].hush_fade, dull = r->ringing[k].dull;
        for (; i < frames; ++i) {
            const float next = re * c - im * s;
            im = re * s + im * c;
            re = next;
            rise *= soon;
            low += (1.0f - dull) * (hush * (2.0f * random01(r) - 1.0f) - low);
            hush *= hf;
            mono[i] += (re + 1.8f * low) * (1.0f - rise);
        }
        r->ringing[k].re = re;
        r->ringing[k].im = im;
        r->ringing[k].rise = rise;
        r->ringing[k].hush = hush;
        r->ringing[k].low = low;
        r->ringing[k].turn = turn + r->ringing[k].bend * (float)frames;
        if (fabsf(re) + fabsf(im) + hush + fabsf(low) < 1.0e-6f) r->ringing[k].wait = -1;
    }
    /* Ears close a little in a downpour, and it never adds up to a roar. */
    float peak = 0.0f;
    for (uint32_t i = 0; i < frames; ++i) peak = fmaxf(peak, fabsf(mono[i]));
    const float wanted = peak > 0.5f ? 0.5f / peak : 1.0f, before = r->loud;
    r->loud = wanted < before ? wanted : before + (wanted - before) * 0.02f;
    for (uint32_t i = 0; i < frames; ++i)
        mono[i] *= before + (r->loud - before) * (float)(i + 1) / (float)frames;
}
