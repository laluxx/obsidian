/// liquid_sound — bubbles ring as the physics says, flows never end or click
#include "liquid.h"
#include "audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(ok, ...)                                                         \
    do {                                                                       \
        if (!(ok)) {                                                           \
            fprintf(stderr, "FAIL %d: ", __LINE__);                            \
            fprintf(stderr, __VA_ARGS__);                                      \
            fputc('\n', stderr);                                               \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

/// Measuring

static float power_at(const float *x, uint32_t n, float hz) { /* Goertzel */
    const double w = 6.283185307 * hz / AUDIO_SAMPLE_RATE, c = 2.0 * cos(w);
    double a = 0, b = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const double t = x[i] + c * a - b;
        b = a;
        a = t;
    }
    return (float)((a * a + b * b - c * a * b) / n);
}
static float loudest_hz(const float *x, uint32_t n, float from, float to) {
    float best = 0, at = 0;
    for (float hz = from; hz < to; hz *= 1.01f) {
        const float p = power_at(x, n, hz);
        if (p > best) best = p, at = hz;
    }
    return at;
}
static float rms(const float *x, uint32_t n) {
    double s = 0;
    for (uint32_t i = 0; i < n; ++i) s += (double)x[i] * x[i];
    return (float)sqrt(s / n);
}
static float bright(const float *x, uint32_t n) { /* share above roughly 3 kHz */
    double s = 0, d = 0;
    for (uint32_t i = 1; i < n; ++i) {
        s += (double)x[i] * x[i];
        d += (double)(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
    }
    return s > 0 ? (float)(d / s) : 0;
}
static void sane(const char *what, const float *x, uint32_t n) {
    float peak = 0;
    bool finite = true;
    for (uint32_t i = 0; i < n; ++i) {
        finite = finite && isfinite(x[i]);
        peak = fmaxf(peak, fabsf(x[i]));
    }
    CHECK(finite, "%s is not finite", what);
    CHECK(peak > 0.005f && peak < 2.5f, "%s peaks at %g", what, (double)peak);
}
static void keep(const char *name, const float *x, uint32_t n) {
    const char *folder = getenv("OBSIDIAN_SOUND_OUT");
    if (!folder) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.f32", folder, name);
    FILE *f = fopen(path, "wb");
    if (f) fwrite(x, sizeof(*x), n, f), fclose(f);
}

/// Tests

int main(void) {
    static float a[OBS_FOLEY_FRAMES], b[OBS_FOLEY_FRAMES];
    const ObsLiquid water = OBS_LIQUID_WATER, honey = OBS_LIQUID_HONEY;
    const ObsAir air = OBS_AIR_DEFAULT;
    ObsFoleySeed seed = {7};

    /* Minnaert: a bubble one millimetre in radius rings near 3.26 kHz. */
    const float one = obs_bubble_hz(&water, &air, 1.0e-3f, 0.0f);
    CHECK(fabsf(one - 3260.0f) < 160.0f, "1 mm rings at %g Hz", (double)one);
    CHECK(fabsf(obs_bubble_hz(&water, &air, 1.0e-2f, 0.0f) * 10.0f / one - 1.0f) < 0.06f,
          "pitch is not one over radius");
    CHECK(fabsf(obs_bubble_hz(&water, &air, 1e-2f, 30.99f) /
                    obs_bubble_hz(&water, &air, 1e-2f, 0) - 2.0f) < 0.03f,
          "four times the pressure is not twice the pitch");
    CHECK(obs_bubble_decay(&honey, 1000, 3e-3f) > 10.0f * obs_bubble_decay(&water, 1000, 3e-3f),
          "honey does not smother bubbles");

    /* Bubble sizes: many small, few large, and none beyond the limit. */
    int small = 0, large = 0;
    for (int i = 0; i < 20000; ++i) {
        const float r = obs_bubble_radius(8.0e-3f, &seed);
        CHECK(r >= 2.4e-4f && r <= 8.0e-3f, "radius %g", (double)r);
        small += r < 1.0e-3f;
        large += r > 4.0e-3f;
    }
    CHECK(small > 12000 && small < 17500, "%d of 20000 are small", small);
    CHECK(large > 60 && large < 900, "%d of 20000 are large", large);

    /* A bubble's own sound has the pitch asked of it (it rises a little). */
    uint32_t n = obs_liquid_bubble(&water, &air, 8.0e-3f, 0.0f, &seed, a);
    sane("bubble", a, n);
    const float want = obs_bubble_hz(&water, &air, 8.0e-3f, 0.0f);
    const float got = loudest_hz(a, 4096, 120.0f, 4000.0f);
    CHECK(got > want * 0.93f && got < want * 1.45f, "8 mm rang at %g, not %g",
          (double)got, (double)want);
    keep("bubble", a, n);

    ObsFoleySeed x = {11}, y = {11};
    n = obs_liquid_drop(&water, &air, 2.0e-3f, 3.0f, &x, a);
    CHECK(n == obs_liquid_drop(&water, &air, 2.0e-3f, 3.0f, &y, b) &&
              !memcmp(a, b, n * sizeof(*a)), "one seed gives two drops");
    sane("drop", a, n);
    keep("drop", a, n);

    /* A boulder is lower and louder than a pebble; honey swallows the splash. */
    n = obs_liquid_plunge(&water, &air, 0.25f, 2600, 6.0f, &seed, a);
    uint32_t m = obs_liquid_plunge(&water, &air, 0.02f, 2600, 6.0f, &seed, b);
    sane("boulder", a, n);
    sane("pebble", b, m);
    CHECK(rms(a, 24000) > 1.5f * rms(b, 24000), "a boulder is no louder");
    CHECK(bright(a, 24000) < 0.7f * bright(b, 24000), "a boulder is no lower");
    keep("boulder", a, n);
    keep("pebble", b, m);
    m = obs_liquid_plunge(&honey, &air, 0.05f, 2600, 3.0f, &seed, b);
    n = obs_liquid_plunge(&water, &air, 0.05f, 2600, 3.0f, &seed, a);
    CHECK(bright(b, 24000) < 0.6f * bright(a, 24000), "honey splashes like water");

    /* Live flows: silent, then steady, then silent, without a click or a loop. */
    static ObsStream s;
    enum { SECOND = 188, BLOCK = 256 };
    static float flow[SECOND * BLOCK * 6];
    const ObsFlow fall = obs_flow_fall(&water, 12.0f, 2.4f);
    const ObsFlow kinds[] = {obs_flow_fall(&water, 0.05f, 0.4f), fall,
                             obs_flow_surf(1.5f, 0.1f), obs_flow_surf(1.5f, 0.9f)};
    const char *names[] = {"trickle", "fall", "lull", "breaker"};
    float level[4];
    for (int k = 0; k < 4; ++k) {
        obs_stream_start(&s, &water, 3u + (unsigned)k);
        obs_stream_fill(&s, flow, BLOCK);
        CHECK(rms(flow, BLOCK) == 0.0f, "%s starts before it is set", names[k]);
        obs_stream_set(&s, &kinds[k]);
        for (int i = 0; i < SECOND * 6; ++i) {
            if (i == SECOND * 4) obs_stream_set(&s, &(ObsFlow){0});
            obs_stream_fill(&s, flow + i * BLOCK, BLOCK);
        }
        sane(names[k], flow, SECOND * BLOCK * 4);
        level[k] = rms(flow + SECOND * BLOCK, SECOND * BLOCK * 3);
        CHECK(rms(flow + SECOND * BLOCK * 5 + SECOND * BLOCK / 2, SECOND * BLOCK / 2) < 1e-3f,
              "%s does not stop", names[k]);
        double same = 0, all = 0;
        for (int i = 0; i < SECOND * BLOCK; ++i) {
            same += (double)flow[SECOND * BLOCK + i] * flow[2 * SECOND * BLOCK + i];
            all += (double)flow[SECOND * BLOCK + i] * flow[SECOND * BLOCK + i];
        }
        CHECK(fabs(same) < 0.3 * all, "%s repeats itself", names[k]);
        printf("%-9s rms %.3f brightness %.2f\n", names[k], (double)level[k],
               (double)bright(flow + SECOND * BLOCK, SECOND * BLOCK));
        keep(names[k], flow, SECOND * BLOCK * 6);
    }
    CHECK(level[1] > 2 * level[0] && level[3] > 2 * level[2],
          "more water is not louder");
    if (!failures) puts("liquid sound: PASS");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
