/// spray — water in the air: drops that fall as drops do, and the mist they leave
#include "spray.h"
#include <math.h>
#include <stdbool.h>

#define DRAG 2.0e-4f      /* 1/m for a radius of 1 m: a ball of water in air */
#define DROP_SECONDS 4.0f
#define MIST_SECONDS 1.8f

static ObsDrop s_drops[OBS_SPRAY_MOST];
static struct { float floor; int on; } s_fate[OBS_SPRAY_MOST];
static uint32_t s_count, s_random = 9u;

static float random01(void) {
    s_random = s_random * 1664525u + 1013904223u;
    return (float)(s_random >> 8) / 16777216.0f;
}

static void add(const float at[3], const float speed[3], float size) {
    if (s_count == OBS_SPRAY_MOST || !isfinite(at[0] + at[1] + at[2]) ||
        !isfinite(speed[0] + speed[1] + speed[2]) || size == 0.0f || !isfinite(size))
        return;
    s_fate[s_count].floor = -INFINITY;
    s_drops[s_count++] = (ObsDrop){.at = {at[0], at[1], at[2]}, .size = size,
                                   .speed = {speed[0], speed[1], speed[2]}};
}
void obs_spray_drop(const float at[3], const float speed[3], float radius) {
    add(at, speed, fabsf(radius));
}
void obs_spray_mist(const float at[3], const float speed[3], float radius) {
    add(at, speed, -fabsf(radius));
}

void obs_spray_rain(const float at[3], const float speed[3], float radius, float floor, int on) {
    const uint32_t before = s_count;
    add(at, speed, fabsf(radius));
    if (s_count == before) return;
    s_fate[before].floor = isfinite(floor) ? floor : -INFINITY;
    s_fate[before].on = on;
}

void obs_spray_crown(const float at[3], float radius, float speed) {
    /* Slower than this the surface closes round whatever comes, unbroken. */
    const float gentle = 1.3f;
    if (!(speed > gentle) || !(radius > 0.0f)) return;
    const float v = fminf(speed, 14.0f), r = fminf(radius, 0.8f);
    const int crown = (int)fminf(28.0f * (v - gentle) * sqrtf(r * 4.0f), 420.0f);
    for (int i = 0; i < crown; ++i) {
        const float a = 6.28318531f * random01(), u = random01();
        const float out = v * (0.10f + 0.26f * random01()), up = v * (0.20f + 0.42f * u * u);
        const float c = cosf(a), s = sinf(a), little = random01();
        obs_spray_drop((float[]){at[0] + c * r, at[1] + 0.01f, at[2] + s * r},
                       (float[]){c * out, up, s * out}, 0.0008f + 0.0050f * little * little * little);
    }
    const int jet = (int)fminf(10.0f * (v - gentle) * r * 4.0f, 60.0f);
    for (int i = 0; i < jet; ++i) {
        const float a = 6.28318531f * random01(), off = 0.06f * v * random01();
        const float up = v * (0.35f + 0.45f * random01());
        obs_spray_drop(at, (float[]){cosf(a) * off, up, sinf(a) * off}, 0.002f + 0.006f * random01());
    }
    for (int i = 0; v > 4.5f && i < (int)(v * 1.2f); ++i) {
        const float a = 6.28318531f * random01();
        obs_spray_mist((float[]){at[0] + cosf(a) * r, at[1] + 0.1f, at[2] + sinf(a) * r},
                       (float[]){cosf(a) * 0.12f * v, 0.18f * v, sinf(a) * 0.12f * v}, 0.10f + 0.4f * r);
    }
}

void obs_spray_step(float seconds, const float wind[2], ObsSpraySurface surface,
                    ObsSprayLanded landed) {
    if (!(seconds > 0.0f)) return;
    const float dt = fminf(seconds, 0.05f);
    /* What lands may throw up more: those wait for the next step. */
    const uint32_t before = s_count;
    for (uint32_t i = 0; i < before; ++i) {
        ObsDrop *d = &s_drops[i];
        const float air[3] = {d->speed[0] - wind[0], d->speed[1], d->speed[2] - wind[1]};
        const float fast = sqrtf(air[0] * air[0] + air[1] * air[1] + air[2] * air[2]);
        const bool mist = d->size < 0.0f;
        /* Implicit, so that not even a hard blow turns one around. */
        const float slow = 1.0f / (1.0f + dt * (mist ? 2.6f : DRAG / fmaxf(d->size, 2.0e-4f) * fast));
        d->speed[0] = wind[0] + air[0] * slow;
        d->speed[1] = air[1] * slow - (mist ? 0.35f : 9.81f) * dt;
        d->speed[2] = wind[1] + air[2] * slow;
        for (int a = 0; a < 3; ++a) d->at[a] += d->speed[a] * dt;
        d->age += dt;
        if (mist) d->size -= 0.32f * dt;
        if (d->age > (mist ? MIST_SECONDS : DROP_SECONDS)) d->size = 0.0f;
        else if (!mist && surface && d->speed[1] < 0.0f && surface(d->at) > d->at[1]) {
            if (landed) landed(d, -1);
            d->size = 0.0f;
        } else if (d->at[1] < s_fate[i].floor) {
            d->at[1] = s_fate[i].floor;
            if (landed) landed(d, s_fate[i].on);
            d->size = 0.0f;
        }
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s_count; ++i)
        if (s_drops[i].size != 0.0f) {
            s_fate[kept] = s_fate[i];
            s_drops[kept++] = s_drops[i];
        }
    s_count = kept;
}

const ObsDrop *obs_spray_drops(uint32_t *count) {
    *count = s_count;
    return s_drops;
}
void obs_spray_clear(void) { s_count = 0; }
