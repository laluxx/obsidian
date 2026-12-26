/// spray — drops fall as drops do, and waves break where the sand says
#include "spray.h"
#include "surf.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static int s_landed;
static float s_fastest;
static float pond(const float at[3]) { return fabsf(at[0]) < 50.0f ? 0.0f : -INFINITY; }
static int s_on;
static void landed(const ObsDrop *drop, int on) {
    s_on = on;
    ++s_landed;
    s_fastest = fmaxf(s_fastest, -drop->speed[1]);
}
static uint32_t alive(void) {
    uint32_t n;
    const ObsDrop *d = obs_spray_drops(&n);
    for (uint32_t i = 0; i < n; ++i)
        assert(isfinite(d[i].at[0] + d[i].at[1] + d[i].at[2] + d[i].size) && d[i].size != 0.0f);
    return n;
}

int main(void) {
    const float still[2] = {0}, dt = 1.0f / 120.0f;
    /* A heavy drop falls as a stone does; a fine one is held back by the air. */
    obs_spray_drop((float[]){0, 5, 0}, (float[]){0, 0, 0}, 0.02f);
    float seconds = 0;
    while (alive()) obs_spray_step(dt, still, pond, landed), seconds += dt;
    assert(s_landed == 1 && fabsf(seconds - sqrtf(10.0f / 9.81f)) < 0.05f);
    s_fastest = 0;
    obs_spray_drop((float[]){0, 20, 0}, (float[]){0, 0, 0}, 0.001f);
    while (alive()) obs_spray_step(dt, still, pond, landed);
    assert(fabsf(s_fastest - sqrtf(9.81f * 0.001f / 2.0e-4f)) < 0.3f);

    /* Rain knows the ground it falls to, and falls into water when that is higher. */
    s_landed = 0;
    obs_spray_rain((float[]){200, 5, 0}, (float[]){0, -7, 0}, 0.001f, 2.0f, 3);
    for (seconds = 0; alive() && seconds < 3; seconds += dt) obs_spray_step(dt, still, pond, landed);
    assert(s_landed == 1 && s_on == 3 && fabsf(seconds - 3.0f / 7.0f) < 0.06f);
    obs_spray_rain((float[]){0, 5, 0}, (float[]){0, -7, 0}, 0.001f, -1.0f, 3);
    while (alive()) obs_spray_step(dt, still, pond, landed);
    assert(s_landed == 2 && s_on == -1);

    /* More speed, more water in the air; all of it comes down or is forgotten. */
    obs_spray_crown((float[]){0, 0, 0}, 0.1f, 0.3f);
    assert(!alive());
    obs_spray_crown((float[]){0, 0, 0}, 0.1f, 2.0f);
    const uint32_t few = alive();
    obs_spray_crown((float[]){0, 0, 0}, 0.1f, 8.0f);
    assert(few > 5 && alive() - few > 2 * few);
    obs_spray_crown((float[]){200, 0, 0}, 0.1f, 8.0f); /* over dry land */
    for (int i = 0; i < 600; ++i) obs_spray_step(dt, (float[]){3, 1}, pond, landed);
    assert(!alive());

    /* Full, nonsense, and a very long frame. */
    for (uint32_t i = 0; i < OBS_SPRAY_MOST + 50u; ++i)
        obs_spray_drop((float[]){0, 1, 0}, (float[]){1e4f, 1e4f, 0}, 0.0001f);
    assert(alive() == OBS_SPRAY_MOST);
    obs_spray_step(9.0f, still, pond, NULL);
    assert(alive() == OBS_SPRAY_MOST);
    obs_spray_clear();
    obs_spray_drop((float[]){NAN, 0, 0}, (float[]){0, 0, 0}, 0.1f);
    obs_spray_mist((float[]){0, 0, 0}, (float[]){INFINITY, 0, 0}, 0.1f);
    assert(!alive());

    /* Surf. Nothing happens in the open sea, nor up on the grass. */
    assert(obs_surf(OBS_SURF_DEEP, 0, 0, 5).height == 0 && obs_surf(-2, 0, 0, 5).height == 0);
    float highest = 0, run = 0, far_roll = 0;
    int breaks = 0;
    for (float t = 0; t < 60; t += 0.05f)
        for (float deep = -0.4f; deep < 8.9f; deep += 0.05f) {
            const ObsSurf s = obs_surf(deep, 3, 4, t);
            assert(isfinite(s.height) && s.foam >= 0 && s.foam <= 1.001f && s.roll >= 0 && s.roll <= 1.001f);
            if (deep > 0.9f) {
                highest = fmaxf(highest, s.height);
                /* From trough to crest never more than the water can carry. */
                assert(s.height <= OBS_SURF_BREAKS * deep * 0.63f && s.height >= -0.4f * OBS_SURF_BREAKS * deep);
            }
            if (deep > 3) far_roll = fmaxf(far_roll, s.roll);
            if (deep < 0) run = fmaxf(run, s.height);
            breaks += s.roll > 0.5f;
        }
    assert(highest > 0.15f && far_roll == 0 && breaks > 50 && run > 0.08f && run < OBS_SURF_RUN);
    /* Crests come in: the highest place moves to shallower water. */
    float last_seen = -1;
    for (float deep = 5; deep > 1; deep -= 1) { /* each depth sees the same one later */
        float best = -9, at = 0;
        const float from = last_seen < 0 ? 20 : last_seen;
        for (float t = from; t < from + (last_seen < 0 ? 7.5f : 3.0f); t += 0.01f) {
            const float h = obs_surf(deep, 3, 4, t).height;
            if (h > best) best = h, at = t;
        }
        /* A metre up a beach of one in five, at the speed of a long wave. */
        const float takes = 5.0f / sqrtf(9.81f * (deep + 0.5f));
        assert(last_seen < 0 || fabsf(at - last_seen - takes) < 0.5f);
        last_seen = at;
    }
    puts("ok: drops fall, crowns rise, and waves break in the shallows");
}
