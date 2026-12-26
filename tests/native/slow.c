/// slow — what is seen of a sound is that sound, at its own length
#include "slow.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int s_failed;
static void check(int ok, const char *what, double got) {
    if (!ok) {
        ++s_failed;
        printf("FAILED: %s (%g)\n", what, got);
    }
}

/* A frame at 120 a second, of which 400 samples were heard. */
static void play(ObsSlow *s, double hz, float loud, int frames, uint64_t *at) {
    float mono[400];
    for (int f = 0; f < frames; ++f) {
        for (int i = 0; i < 400; ++i, ++*at)
            mono[i] = loud * (float)sin(6.283185307 * hz * (double)*at / 48000.0);
        obs_slow_hear(s, mono, 400);
        obs_slow_travel(s, 3.43f / 120.0f, 1.0f / 120.0f);
    }
}
static double metres_a_wave(const ObsSlow *s) {
    int first = -1, last = -1, n = 0;
    for (int i = 1; i < OBS_SLOW_LINE; ++i)
        if (s->line[i - 1] < 0.0f && s->line[i] >= 0.0f) {
            if (first < 0)
                first = i;
            last = i;
            ++n;
        }
    return n > 1 ? (double)(last - first) / (n - 1) * OBS_SLOW_STEP : 0.0;
}

int main(void) {
    static ObsSlow s;
    static float rays[OBS_SLOW_RAYS][2];
    uint64_t at = 0;
    play(&s, 200.0, 0.3f, 900, &at);
    check(fabs(metres_a_wave(&s) - 343.0 / 200.0) < 0.06, "200 Hz is 1.7 m long", metres_a_wave(&s));
    check(s.leaps > 5, "it keeps up with what is played", s.leaps);
    float jump = 0.0f, most = 0.0f;
    for (int i = 1; i < OBS_SLOW_LINE; ++i) {
        jump = fmaxf(jump, fabsf(s.line[i] - s.line[i - 1]));
        most = fmaxf(most, fabsf(s.line[i]));
    }
    check(jump < 0.2f * most, "and one does not see where it leapt", jump / most);
    obs_slow_rays(&s, rays);
    float bent = 0.0f;
    for (int i = 0; i < OBS_SLOW_RAYS; ++i)
        bent = fmaxf(bent, fabsf(rays[i][0]));
    check(bent > 0.05f && isfinite(bent), "light is bent by it", bent);

    /* A travelling front moves outwards by what it travels. */
    const float before = obs_slow_at(&s, 2.0f);
    obs_slow_travel(&s, 0.35f * OBS_SLOW_STEP, 0.0f);
    check(fabsf(obs_slow_at(&s, 2.0f + 0.35f * OBS_SLOW_STEP) - before) < 1e-3f, "it moves in less than whole steps", before);

    play(&s, 500.0, 0.3f, 900, &at);
    check(fabs(metres_a_wave(&s) - 343.0 / 500.0) < 0.05, "500 Hz is 69 cm long", metres_a_wave(&s));
    play(&s, 500.0, 0.0f, 1200, &at);
    obs_slow_rays(&s, rays);
    float still = 0.0f;
    for (int i = 0; i < OBS_SLOW_RAYS; ++i)
        still = fmaxf(still, fabsf(rays[i][0]));
    check(still < 1e-3f, "silence is still air", still);
    puts(s_failed ? "FAILED" : "PASS: sound as it stands in the air");
    return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
