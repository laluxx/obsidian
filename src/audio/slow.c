/// slow — sound at a hundredth of its speed
#include "slow.h"
#include <math.h>

#define LEAP_SAMPLES 24  /* over which one place passes into the other */
#define ALIKE 96         /* samples that are compared */
#define SEARCH 480       /* 40 ms: a whole period of all that can be seen */

static float heard_at(const ObsSlow *s, uint64_t i) { return s->heard[i % OBS_SLOW_HEARD]; }

/// Emission

void obs_slow_hear(ObsSlow *s, const float *mono, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        /* Shorter waves than a hand is wide would only shimmer. */
        s->low += 0.16f * ((isfinite(mono[i]) ? mono[i] : 0.0f) - s->low);
        if (++s->thin < 48000 / OBS_SLOW_RATE)
            continue;
        s->thin = 0;
        const float x = s->low, power = x * x;
        s->heard[s->written++ % OBS_SLOW_HEARD] = x;
        s->now += (power - s->now) * (1.0f / (0.015f * OBS_SLOW_RATE));
        s->usual += (power - s->usual) * (1.0f / (0.8f * OBS_SLOW_RATE));
    }
}

/* The place among the newest that goes on as this one did. */
static uint64_t alike(const ObsSlow *s, uint64_t head) {
    const uint64_t newest = s->written - LEAP_SAMPLES - 4;
    float best = -INFINITY;
    uint64_t at = newest;
    for (uint64_t k = 0; k < SEARCH; ++k) {
        const uint64_t to = newest - k;
        float same = 0.0f, size = 1e-7f;
        for (int i = 1; i <= ALIKE; ++i) {
            const float a = heard_at(s, to - (uint64_t)i), b = heard_at(s, head - (uint64_t)i);
            same += a * b;
            size += a * a;
        }
        const float fit = same / sqrtf(size);
        if (fit > best) {
            best = fit;
            at = to;
        }
    }
    return at;
}

static void leap(ObsSlow *s) {
    const uint64_t head = (uint64_t)s->head;
    s->from = head;
    s->blend = LEAP_SAMPLES;
    s->head = (double)alike(s, head);
    s->since = 0.0f;
    ++s->leaps;
}

static void send(ObsSlow *s) {
    float x = 0.0f;
    const uint64_t head = (uint64_t)s->head;
    if (head < s->written) {
        x = heard_at(s, head);
        s->head += 1.0;
    }
    if (s->blend > 0) {
        const float old = (float)s->blend-- / (LEAP_SAMPLES + 1);
        x += (heard_at(s, s->from++) - x) * old;
    }
    /* As the ear does: quiet music is still seen, and loud music is more. */
    const float gain = powf(0.006f + sqrtf(s->usual), -0.8f);
    for (int i = OBS_SLOW_LINE - 1; i > 0; --i)
        s->line[i] = s->line[i - 1];
    x *= gain;
    s->line[0] = x / (1.0f + 0.35f * fabsf(x));
}

void obs_slow_travel(ObsSlow *s, float metres, float seconds) {
    s->since += seconds;
    const uint64_t need = OBS_SLOW_HEARD / 2;
    if (s->written < need) {
        s->head = (double)s->written;
    } else {
        const double late = (double)s->written - s->head;
        const int struck = s->now > 5.0f * s->usual && s->now > 1e-5f && s->since > 0.12f;
        if (late > OBS_SLOW_HEARD - 2.0 * ALIKE - SEARCH) { /* so old that it is gone */
            s->head = (double)(s->written - LEAP_SAMPLES - 4);
            s->blend = 0;
            s->since = 0.0f;
        } else if (s->since > 0.30f || struck)
            leap(s);
    }
    for (s->part += metres / OBS_SLOW_STEP; s->part >= 1.0f; s->part -= 1.0f)
        send(s);
}

/// Light

float obs_slow_at(const ObsSlow *s, float metres) {
    const float t = metres / OBS_SLOW_STEP - s->part;
    if (t <= 0.0f)
        return s->line[0];
    if (t >= OBS_SLOW_LINE - 1.001f)
        return 0.0f;
    const int i = (int)t;
    return s->line[i] + (s->line[i + 1] - s->line[i]) * (t - (float)i);
}

void obs_slow_rays(const ObsSlow *s, float rays[OBS_SLOW_RAYS][2]) {
    enum { STEPS = 96 };
    const float dz = 0.055f, far = STEPS * dz;
    for (int k = 0; k < OBS_SLOW_RAYS; ++k) {
        const float b = (float)k * OBS_SLOW_RAY_STEP;
        float bend = 0.0f, dense = 0.0f;
        for (int i = 0; i < STEPS; ++i) {
            const float z = ((float)i + 0.5f) * dz, r = sqrtf(b * b + z * z), end = 1.0f - z / far;
            const float near = r < 0.35f ? r * r / (0.35f * 0.35f) : 1.0f, a = near * end * end * (3.0f - 2.0f * end) / (1.0f + 0.55f * r);
            const float in = obs_slow_at(s, r - 0.5f * OBS_SLOW_STEP), out = obs_slow_at(s, r + 0.5f * OBS_SLOW_STEP);
            bend += (out - in) / OBS_SLOW_STEP * b / fmaxf(r, 0.02f) * a;
            dense += 0.5f * (in + out) * a;
        }
        rays[k][0] = 2.0f * bend * dz;
        rays[k][1] = 2.0f * dense * dz;
    }
}
