/// cue — small warm sounds of the interface: on, off, a step, a touch
#include "cue.h"
#include "audio.h"
#include "spatial.h"
#include <math.h>
#include <string.h>

bool obsCueOn = true;

/// Notes

static const float TURN = 6.28318531f;

/* A felt mallet on something round: a slow edge, a little body below, and the
 * bright part gone long before the rest. */
static void mallet(float *mono, uint32_t most, float from, float hz, float level, float edge, float ring) {
    const uint32_t first = (uint32_t)(from * AUDIO_SAMPLE_RATE);
    for (uint32_t i = first; i < most; ++i) {
        const float t = (float)(i - first) / AUDIO_SAMPLE_RATE;
        const float rise = t < edge ? 0.5f - 0.5f * cosf(0.5f * TURN * t / edge) : 1.0f;
        const float body = expf(-t / ring);
        if (body < 1e-4f) break;
        const float phase = TURN * hz * t;
        /* Two that are not quite the same: it breathes instead of standing. */
        const float round_ = 0.62f * sinf(phase) + 0.38f * sinf(phase * 1.0031f + 0.6f);
        mono[i] += level * rise * (body * round_ + 0.20f * expf(-t / (0.35f * ring)) * sinf(2.0f * phase) +
                                   0.07f * expf(-t / (0.12f * ring)) * sinf(3.01f * phase) +
                                   0.24f * expf(-t / (0.5f * ring)) * sinf(0.5f * phase));
    }
}

uint32_t obs_cue_write(ObsCue cue, float hz, float *mono) {
    static const float SECONDS[OBS_CUE_COUNT] = {0.72f, 0.72f, 0.10f, 0.045f, 0.24f};
    const uint32_t n = (uint32_t)(SECONDS[cue] * AUDIO_SAMPLE_RATE);
    memset(mono, 0, n * sizeof(*mono));
    switch (cue) {
    case OBS_CUE_ON: /* a fifth up, the second a little fuller */
        mallet(mono, n, 0.0f, hz, 0.42f, 0.010f, 0.13f);
        mallet(mono, n, 0.105f, 1.5f * hz, 0.50f, 0.014f, 0.19f);
        break;
    case OBS_CUE_OFF:
        mallet(mono, n, 0.0f, 1.5f * hz, 0.42f, 0.010f, 0.12f);
        mallet(mono, n, 0.105f, hz, 0.50f, 0.016f, 0.17f);
        break;
    case OBS_CUE_TOUCH: mallet(mono, n, 0.0f, hz, 0.35f, 0.006f, 0.022f); break;
    case OBS_CUE_STEP: mallet(mono, n, 0.0f, 2.0f * hz, 0.30f, 0.0015f, 0.007f); break;
    case OBS_CUE_SEAT: /* something soft that is put down */
        for (uint32_t i = 0; i < n; ++i) {
            const float t = (float)i / AUDIO_SAMPLE_RATE;
            mono[i] = 0.7f * fminf(t / 0.003f, 1.0f) * expf(-t / 0.045f) * sinf(TURN * (0.36f * hz * t + 0.9f * (1.0f - expf(-t / 0.02f))));
        }
        mallet(mono, n, 0.012f, hz, 0.18f, 0.006f, 0.05f);
        break;
    default: break;
    }
    const uint32_t end = AUDIO_SAMPLE_RATE / 100; /* it never ends with a click */
    for (uint32_t i = 0; i < end && i < n; ++i)
        mono[n - 1 - i] *= (float)i / end;
    return n;
}

/// Playing

float obs_cue_note(int step) {
    static const float SCALE[5] = {1.0f, 1.125f, 1.25f, 1.5f, 1.66667f};
    const int octave = step >= 0 ? step / 5 : -((4 - step) / 5);
    return 196.0f * exp2f((float)octave) * SCALE[step - 5 * octave];
}

void obs_cue_play(ObsCue cue, float hz, float level, const float at[3]) {
    static float mono[OBS_CUE_MOST];
    if (!obsCueOn || cue >= OBS_CUE_COUNT || !(level > 0.0f)) return;
    static const float LEVEL[OBS_CUE_COUNT] = {0.34f, 0.34f, 0.12f, 0.11f, 0.30f};
    ObsVoiceDesc d = {.gain = level * LEVEL[cue], .local = !at, .reach = 4.0f, .reverb = at ? 0.7f : 0.25f};
    for (int a = 0; at && a < 3; ++a) d.position[a] = at[a];
    (void)obs_voice_play(mono, obs_cue_write(cue, hz, mono), &d);
}
