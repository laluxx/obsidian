/// cue — the small sounds are soft, end by themselves, and go up for on and down for off
#undef NDEBUG
#include "audio.h"
#include "cue.h"
#include "spatial.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static ObsVoiceDesc s_last;
static uint32_t s_played;
ObsVoice obs_voice_play(const float *mono, uint32_t frames, const ObsVoiceDesc *desc) {
  assert(mono && frames && frames <= OBS_CUE_MOST);
  s_last = *desc;
  return ++s_played;
}

/* How much of one note there is between two moments. */
static float tone(const float *mono, float from, float to, float hz) {
  double re = 0.0, im = 0.0;
  const uint32_t a = (uint32_t)(from * AUDIO_SAMPLE_RATE), b = (uint32_t)(to * AUDIO_SAMPLE_RATE);
  for (uint32_t i = a; i < b; ++i) {
    const double p = 2.0 * M_PI * hz * i / AUDIO_SAMPLE_RATE;
    re += mono[i] * cos(p);
    im += mono[i] * sin(p);
  }
  return (float)(2.0 * hypot(re, im) / (b - a));
}

int main(void) {
  static float mono[OBS_CUE_MOST];
  for (int c = 0; c < OBS_CUE_COUNT; ++c)
    for (int n = -5; n < 16; ++n) {
      const uint32_t frames = obs_cue_write((ObsCue)c, obs_cue_note(n), mono);
      assert(frames > 0 && frames <= OBS_CUE_MOST);
      float peak = 0.0f, step = 0.0f;
      for (uint32_t i = 0; i < frames; ++i) {
        assert(isfinite(mono[i]));
        peak = fmaxf(peak, fabsf(mono[i]));
        step = fmaxf(step, fabsf(mono[i] - (i ? mono[i - 1] : 0.0f)));
      }
      assert(peak > 0.02f && peak < 1.0f);
      assert(fabsf(mono[0]) < 0.02f && fabsf(mono[frames - 1]) < 1e-3f); /* neither end clicks */
      assert(step < 0.45f * peak + 0.02f);
    }
  for (int n = 0; n < 14; ++n)
    assert(obs_cue_note(n + 1) > obs_cue_note(n) && fabsf(obs_cue_note(n + 5) / obs_cue_note(n) - 2.0f) < 1e-3f);

  const float low = 261.63f, high = 1.5f * low;
  (void)obs_cue_write(OBS_CUE_ON, low, mono);
  assert(tone(mono, 0.02f, 0.10f, low) > 2.0f * tone(mono, 0.02f, 0.10f, high));
  assert(tone(mono, 0.20f, 0.36f, high) > 2.0f * tone(mono, 0.20f, 0.36f, low));
  (void)obs_cue_write(OBS_CUE_OFF, low, mono);
  assert(tone(mono, 0.02f, 0.10f, high) > 2.0f * tone(mono, 0.02f, 0.10f, low));
  assert(tone(mono, 0.20f, 0.36f, low) > 2.0f * tone(mono, 0.20f, 0.36f, high));

  obs_cue_play(OBS_CUE_ON, low, 1.0f, NULL);
  assert(s_played == 1 && s_last.local);
  obs_cue_play(OBS_CUE_ON, low, 1.0f, (float[]){1, 2, 3});
  assert(s_played == 2 && !s_last.local && s_last.position[2] == 3.0f);
  obsCueOn = false;
  obs_cue_play(OBS_CUE_ON, low, 1.0f, NULL);
  assert(s_played == 2);
  puts("PASS: cues");
  return 0;
}
