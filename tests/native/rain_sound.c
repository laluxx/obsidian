/// rain_sound — every drop is heard, as what it fell on; without drops, nothing
#include "rain.h"
#include "audio.h"
#include <math.h>
#include <pthread.h>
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

enum { BLOCK = 256, SECOND = AUDIO_SAMPLE_RATE / BLOCK };
static ObsRain rain;
static float heard[(SECOND + 1) * BLOCK * 4];

static double energy(const float *x, uint32_t n) {
    double s = 0;
    for (uint32_t i = 0; i < n; ++i) s += (double)x[i] * x[i];
    return s;
}
/* Crossings of zero, weighted by nothing: the note of what rings longest. */
static double centre_hz(const float *x, uint32_t n) {
    double s = 0, d = 0;
    for (uint32_t i = 1; i < n; ++i) {
        s += (double)x[i] * x[i];
        d += (double)(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
    }
    return s > 0 ? sqrt(d / s) * AUDIO_SAMPLE_RATE / 6.283185307 : 0;
}
static double length_of(const float *x, uint32_t n) { /* seconds that hold it */
    const double all = energy(x, n);
    double s = 0;
    uint32_t from = 0, to = n;
    for (uint32_t i = 0; i < n; ++i) {
        const double before = s;
        s += (double)x[i] * x[i];
        if (before < 0.02 * all && s >= 0.02 * all) from = i;
        if (before < 0.95 * all && s >= 0.95 * all) to = i;
    }
    return (double)(to - from) / AUDIO_SAMPLE_RATE;
}

typedef struct { double loud, hz, seconds; } Heard;
static Heard one(ObsSurface on, float radius, float speed) { /* averaged over many */
    Heard sum = {0};
    enum { MANY = 60 };
    for (uint32_t k = 0; k < MANY; ++k) {
        obs_rain_start(&rain, 1 + 77 * k);
        CHECK(obs_rain_land(&rain, &(ObsRainDrop){radius, speed, 1.0f, on}), "refused");
        for (int i = 0; i < SECOND / 2; ++i) obs_rain_fill(&rain, heard + i * BLOCK, BLOCK);
        const uint32_t n = SECOND / 2 * BLOCK;
        sum.loud += sqrt(energy(heard, n)) / MANY;
        sum.hz += centre_hz(heard, n) / MANY;
        sum.seconds += length_of(heard, n) / MANY;
        CHECK(energy(heard + n - BLOCK, BLOCK) < 1e-4 * energy(heard, n), "it never ends");
        float step = 0;
        for (uint32_t i = 1; i < n; ++i) step = fmaxf(step, fabsf(heard[i] - heard[i - 1]));
        CHECK(step < 0.35f, "it clicks: %g", (double)step);
    }
    return sum;
}

static void *pour(void *unused) {
    (void)unused;
    for (int i = 0; i < 200000; ++i)
        (void)obs_rain_land(&rain, &(ObsRainDrop){0.001f, 6.0f, 1.0f, (ObsSurface)(i % OBS_SURFACE_COUNT)});
    return NULL;
}

int main(void) {
    obs_rain_start(&rain, 1);
    for (int i = 0; i < SECOND; ++i) obs_rain_fill(&rain, heard + i * BLOCK, BLOCK);
    CHECK(energy(heard, SECOND * BLOCK) == 0, "dry weather makes a sound");

    const Heard water = one(OBS_SURFACE_WATER, 0.0010f, 6), big = one(OBS_SURFACE_WATER, 0.0018f, 8);
    const Heard stone = one(OBS_SURFACE_STONE, 0.0010f, 6), grass = one(OBS_SURFACE_GRASS, 0.0010f, 6);
    const Heard metal = one(OBS_SURFACE_METAL, 0.0010f, 6), wood = one(OBS_SURFACE_WOOD, 0.0010f, 6);
    printf("a drop on  water %.0f Hz %.0f ms, larger %.0f Hz, stone %.0f Hz %.1f ms, wood %.0f Hz, "
           "metal %.0f ms, grass %.0f Hz\n", water.hz, water.seconds * 1e3, big.hz, stone.hz,
           stone.seconds * 1e3, wood.hz, metal.seconds * 1e3, grass.hz);
    CHECK(water.hz > 1200 && water.hz < 5000, "a bubble of %g Hz", water.hz);
    CHECK(big.hz < 0.8 * water.hz && big.loud > 1.5 * water.loud, "a larger drop is not deeper and louder");
    CHECK(stone.seconds < 0.6 * water.seconds, "stone rings");
    CHECK(metal.seconds > 3 * stone.seconds, "metal does not");
    CHECK(wood.hz < stone.hz && grass.loud < stone.loud, "all grounds sound alike");

    /* From drizzle to downpour: louder, never harsh, never over full scale. */
    double level[3];
    const int each[3] = {1, 6, 40};
    for (int k = 0; k < 3; ++k) {
        obs_rain_start(&rain, 5);
        for (int i = 0; i < SECOND * 4; ++i) {
            for (int j = 0; j < each[k]; ++j)
                (void)obs_rain_land(&rain, &(ObsRainDrop){0.0005f + 0.0010f * (float)((i * 7 + j * 13) % 10) / 10, 6, 0.6f,
                                                          (i + j) % 3 ? OBS_SURFACE_WATER : OBS_SURFACE_STONE});
            obs_rain_fill(&rain, heard + i * BLOCK, BLOCK);
        }
        const uint32_t n = SECOND * 4 * BLOCK;
        float peak = 0;
        for (uint32_t i = 0; i < n; ++i) peak = fmaxf(peak, fabsf(heard[i]));
        level[k] = sqrt(energy(heard, n) / n);
        CHECK(isfinite(level[k]) && peak <= 0.55f, "peak of %g", (double)peak);
        CHECK(centre_hz(heard, n) < 5000, "it hisses: %g Hz", centre_hz(heard, n));
        /* Drops come in frames; that must not be heard as a hum. */
        double beat = 0, all = 0;
        for (int i = 0; i + 1 < SECOND * 4; ++i) {
            const double a = energy(heard + i * BLOCK, BLOCK / 2), b = energy(heard + i * BLOCK + BLOCK / 2, BLOCK / 2);
            beat += a - b;
            all += a + b;
        }
        CHECK(k == 0 || fabs(beat) < 0.15 * all, "%d a block beat with the frames: %g", each[k], beat / all);
        char path[256];
        const char *keep = getenv("OBSIDIAN_SOUND_KEEP");
        FILE *f = keep && snprintf(path, sizeof(path), "%s/rain-%d.f32", keep, k) > 0 ? fopen(path, "wb") : NULL;
        if (f) { fwrite(heard, sizeof(float), n, f); fclose(f); }
    }
    CHECK(level[1] > 1.4 * level[0] && level[2] > level[1] && level[2] < 8 * level[0], "levels %g %g %g",
          level[0], level[1], level[2]);

    /* Nonsense, a full queue, and two threads at once. */
    CHECK(!obs_rain_land(&rain, &(ObsRainDrop){NAN, 1, 1, OBS_SURFACE_WATER}) &&
          !obs_rain_land(&rain, &(ObsRainDrop){0.001f, 1, 1, (ObsSurface)99}), "nonsense is heard");
    obs_rain_start(&rain, 9);
    uint32_t taken = 0;
    for (uint32_t i = 0; i < 1000; ++i) taken += obs_rain_land(&rain, &(ObsRainDrop){0.001f, 6, 1, OBS_SURFACE_WATER});
    CHECK(taken == OBS_RAIN_POSTED, "%u drops wait", taken);
    pthread_t cloud;
    CHECK(!pthread_create(&cloud, NULL, pour, NULL), "no thread");
    for (int i = 0; i < SECOND * 4; ++i) obs_rain_fill(&rain, heard + i * BLOCK, BLOCK);
    pthread_join(cloud, NULL);
    CHECK(isfinite(energy(heard, SECOND * 4 * BLOCK)), "threads disagree");
    if (!failures) puts("rain sound: PASS");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
