/// pool — waves run at their true speed, water is kept, wood floats and iron sinks
#include "pool.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
#define DT (1.0f / 60.0f)

static ObsPool *basin(float side, float depth, float calm) {
    return obs_pool_open(&(ObsPoolDesc){.max = {side, side}, .depth = depth,
                                        .columns = 128, .rows = 128, .calm = calm});
}
static double mean(const ObsPool *p) {
    double sum = 0;
    for (int i = 0; i < 128 * 128; ++i) sum += obs_pool_cells(p)[i][0];
    return sum / (128 * 128);
}

/* One standing wave, set up cell by cell, must come back after its period. */
static void test_dispersion(void) {
    const float side = 4.0f;
    const struct { int mode; float depth; } cases[] = {{1, 0.3f}, {3, 0.3f}, {8, 2.0f}, {40, 2.0f}};
    for (int c = 0; c < 4; ++c) {
        ObsPool *p = basin(side, cases[c].depth, 1e-6f);
        const float k = 3.14159265f * (float)cases[c].mode / side;
        const float exact = sqrtf((9.81f * k + 0.0728f / 998.0f * k * k * k) * tanhf(k * cases[c].depth));
        CHECK(fabsf(obs_pool_rate(p, k) / exact - 1) < 1e-4f, "rate of mode %d", cases[c].mode);
        /* Pushes far narrower than the wave build it closely enough. */
        for (int i = -8; i < 136; ++i) /* the walls mirror it */
            for (int j = -8; j < 136; j += 2)
                obs_pool_push(p, ((float)i + .5f) * side / 128, ((float)j + .5f) * side / 128,
                              side / 80, 0.001f * cosf(k * ((float)i + .5f) * side / 128));
        obs_pool_step(p, 1e-6f);
        const float start = obs_pool_cells(p)[64 * 128][0];
        float before = start, crossed = 0;
        for (int i = 1; i < 4000 && !crossed; ++i) { /* a quarter turn to zero */
            obs_pool_step(p, 0.0005f);
            const float now = obs_pool_cells(p)[64 * 128][0];
            if (now <= 0) crossed = 0.0005f * ((float)i - now / (now - before));
            before = now;
        }
        CHECK(fabsf(crossed * exact / 1.5707963f - 1) < 0.02f,
              "mode %d crosses at %g s, not %g", cases[c].mode, (double)crossed, 1.5707963 / (double)exact);
        obs_pool_close(p);
    }
}

static void test_keeping(void) {
    ObsPool *p = basin(6, 0.8f, 1e-6f);
    obs_pool_push(p, 1.5f, 2, 0.4f, 0.2f);
    obs_pool_strike(p, 4, 4.5f, 0.3f, -1.0f);
    obs_pool_step(p, DT);
    const double first = obs_pool_energy(p);
    for (int i = 0; i < 600; ++i) obs_pool_step(p, DT);
    CHECK(fabs(mean(p)) < 1e-5, "the level crept to %g", mean(p));
    CHECK(obs_pool_energy(p) > 0.90 * first && obs_pool_energy(p) <= first * 1.0001,
          "of %g J, %g were left", first, obs_pool_energy(p));
    obs_pool_close(p);
    p = basin(6, 0.8f, 0); /* the walls of a real one calm it */
    obs_pool_push(p, 1.5f, 2, 0.4f, 0.2f);
    for (int i = 0; i < 60 * 60; ++i) obs_pool_step(p, DT);
    float most = 0;
    for (int i = 0; i < 128 * 128; ++i) most = fmaxf(most, fabsf(obs_pool_cells(p)[i][0]));
    CHECK(most < 0.002f, "still %g m high after a minute", (double)most);
    /* Steps of any length agree, and hostile numbers are refused. */
    obs_pool_push(p, NAN, 2, 1, 1);
    obs_pool_push(p, 2, 2, 1, INFINITY);
    obs_pool_push(p, 900, -900, 1, 1);
    obs_pool_step(p, 3.0f);
    CHECK(isfinite(obs_pool_height(p, 3, 3)) && obs_pool_height(p, 99, 0) == 0, "bad input got in");
    obs_pool_close(p);
}

static float drop(float density, bool round, float *lowest, float *entry) {
    ObsPool *p = basin(6, 2.0f, 0);
    ObsPoolBody b = {.position = {3, 1.0f, 3}, .axis = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                     .half = {.2f, .2f, .2f}, .round = round};
    b.mass = density * (round ? 4.18879f * .008f : 8 * .008f);
    float sunk = 0;
    *lowest = 9;
    *entry = 0;
    for (int i = 0; i < 60 * 25; ++i) {
        const ObsPoolLift l = obs_pool_carry(p, &b, sunk, DT);
        sunk = l.sunk;
        *entry = fmaxf(*entry, l.entry);
        for (int a = 0; a < 3; ++a) {
            b.velocity[a] += (l.force[a] / b.mass - (a == 1 ? 9.81f : 0)) * DT;
            b.position[a] += b.velocity[a] * DT;
        }
        if (b.position[1] < -1.8f) b.position[1] = -1.8f, b.velocity[1] = 0;
        *lowest = fminf(*lowest, b.position[1]);
        obs_pool_step(p, DT);
    }
    CHECK(isfinite(b.position[1]) && fabsf(b.position[0] - 3) < 1.0f, "it was thrown out");
    obs_pool_close(p);
    return b.position[1] < -1.75f ? 1.0f : sunk;
}

static void test_floating(void) {
    float lowest, entry;
    for (int round = 0; round < 2; ++round) {
        const float half = drop(500, round, &lowest, &entry);
        CHECK(fabsf(half - 0.5f) < 0.06f, "wood floats %g deep", (double)half);
        CHECK(lowest < -0.1f, "it never dipped");
        CHECK(fabsf(entry - 4.0f) < 0.6f, "it entered at %g m/s", (double)entry);
        CHECK(fabsf(drop(900, round, &lowest, &entry) - 0.9f) < 0.08f, "ice floats wrongly");
        CHECK(drop(7800, round, &lowest, &entry) == 1.0f, "iron floats");
    }
}

static void test_cost(void) {
    ObsPool *p = basin(8, 1, 0);
    struct timespec a, b;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
    for (int i = 0; i < 300; ++i) {
        obs_pool_push(p, 3, 3, 0.2f, 0.01f);
        obs_pool_step(p, DT);
    }
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    printf("pool: %.2f ms a step of 128 x 128\n",
           ((double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6) / 300);
    obs_pool_close(p);
}

static double sum_of(const ObsPool *p, int channel) {
    double s = 0;
    for (int i = 0; i < 128 * 128; ++i) s += (double)obs_pool_cells(p)[i][channel];
    return s;
}

/* What is let in gently only makes waves; what is driven in makes a cloud that
 * rises first and floats white afterwards. */
static void test_white(void) {
    ObsPool *p = basin(4.0f, 1.0f, 0);
    ObsPoolBody ball = {.position = {2, 0.10f, 2}, .velocity = {0, -0.7f, 0}, .axis = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                        .half = {0.12f, 0.12f, 0.12f}, .round = true, .mass = 1.5f};
    float sunk = 0, entry = 0, highest = 0;
    for (int i = 0; i < 240; ++i) { /* it bobs, held by nothing */
        const ObsPoolLift l = obs_pool_carry(p, &ball, sunk, DT);
        sunk = l.sunk;
        entry = fmaxf(entry, l.entry);
        ball.velocity[1] += (l.force[1] / ball.mass - 9.81f) * DT;
        ball.position[1] += ball.velocity[1] * DT;
        obs_pool_step(p, DT);
        highest = fmaxf(highest, (float)sum_of(p, 2));
    }
    CHECK(entry > 0.3f && entry < 2.0f, "it went in at %g m/s", (double)entry);
    CHECK(highest < 0.5f, "a ball let go of leaves foam: %g", (double)highest);
    obs_pool_close(p);

    p = basin(4.0f, 1.0f, 0);
    obs_pool_aerate(p, 2, 2, 0.4f, 1.0f);
    obs_pool_step(p, DT);
    const double air = sum_of(p, 3), at_once = sum_of(p, 2);
    for (int i = 0; i < 90; ++i) obs_pool_step(p, DT);
    const double later = sum_of(p, 2);
    CHECK(air > 1 && at_once < 0.1 * air, "foam before the air is up: %g of %g", at_once, air);
    CHECK(later > 2 * at_once && sum_of(p, 3) < 0.4 * air, "the cloud never surfaces: %g, %g", later, sum_of(p, 3));
    for (int i = 0; i < 60 * 25; ++i) obs_pool_step(p, DT);
    CHECK(sum_of(p, 2) < 0.1 * later, "foam stays for ever: %g", sum_of(p, 2));

    /* A spring drives everything outwards, and says how fast. */
    obs_pool_spring(p, 2, 2, 0.8f, 0.5f);
    float east[2], west[2];
    obs_pool_flow(p, 2.5f, 2, east);
    obs_pool_flow(p, 1.5f, 2, west);
    CHECK(east[0] > 0.5f && fabsf(east[0] + west[0]) < 0.05f && fabsf(east[1]) < 0.05f, "the current is %g and %g",
          (double)east[0], (double)west[0]);
    obs_pool_close(p);
}

int main(void) {
    test_white();
    CHECK(!obs_pool_open(&(ObsPoolDesc){.max = {1, 1}, .depth = 1, .columns = 100, .rows = 128}), "100 columns");
    test_dispersion();
    test_keeping();
    test_floating();
    test_cost();
    if (!failures) puts("pool: PASS");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
