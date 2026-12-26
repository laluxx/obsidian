/// instruments — strings, pipes, calls, air and clocks sound as high as they should,
/// stay in range, end in silence, and loops have no seam
#include "air.h"
#include "audio.h"
#include "foley.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int s_failed;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++s_failed; } } while (0)

static float s_mono[AUDIO_SAMPLE_RATE * 8 > OBS_FOLEY_FRAMES ? AUDIO_SAMPLE_RATE * 8 : OBS_FOLEY_FRAMES];

/* How much of a frequency there is in a stretch, by one bin of a transform. */
static double tone(const float *x, uint32_t n, double hz) {
  double re = 0, im = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * cos(6.283185307 * i / n), a = 6.283185307 * hz * i / AUDIO_SAMPLE_RATE;
    re += w * (double)x[i] * cos(a);
    im += w * (double)x[i] * sin(a);
  }
  return hypot(re, im) / n;
}
/* The strongest frequency within a semitone and a half of `hz`, in cents off. */
static double off(const float *x, uint32_t n, double hz) {
  double best = -1, at = 0;
  for (double c = -150; c <= 150; c += 2) {
    const double v = tone(x, n, hz * exp2(c / 1200));
    if (v > best) best = v, at = c;
  }
  return at;
}
static float peak(uint32_t n) {
  float p = 0;
  for (uint32_t i = 0; i < n; ++i) p = fmaxf(p, isfinite(s_mono[i]) ? fabsf(s_mono[i]) : 99.0f);
  return p;
}
static float loud(uint32_t from, uint32_t n) {
  double s = 0;
  for (uint32_t i = from; i < from + n; ++i) s += (double)s_mono[i] * (double)s_mono[i];
  return (float)sqrt(s / n);
}

/* What calls from somewhere: heard, in range, over in the end, and the same
 * again from the same seed. */
static uint32_t call(int which, ObsFoleySeed *seed) {
  static const float chord[3] = {220.0f, 330.0f, 440.0f};
  switch (which) {
  case 0: return obs_foley_gull(seed, s_mono);
  case 1: return obs_foley_owl(seed, s_mono);
  case 2: return obs_foley_bell(196.0f, seed, s_mono);
  case 3: return obs_foley_groan(48.0f, seed, s_mono);
  case 4: return obs_foley_creak(seed, s_mono);
  case 5: return obs_foley_thunder(0.0f, seed, s_mono);
  case 6: return obs_foley_thunder(1.0f, seed, s_mono);
  case 7: return obs_foley_shimmer(880.0f, seed, s_mono);
  default: return obs_foley_passage(chord, 3, seed, s_mono);
  }
}
static void calls(void) {
  static const char *const names[] = {"gull", "owl", "bell", "groan", "creak", "far thunder", "near thunder", "shimmer", "passage"};
  for (int k = 0; k < 9; ++k)
    for (uint32_t s = 1; s < 6; ++s) {
      const uint32_t n = call(k, &(ObsFoleySeed){s});
      const float p = peak(n), end = n ? fabsf(s_mono[n - 1]) : 1.0f, first = n ? loud(0, n) : 0.0f;
      const uint32_t again = call(k, &(ObsFoleySeed){s});
      if (n > 2400 && n <= OBS_FOLEY_FRAMES && p > 0.02f && p <= 1.0f && end < 0.004f && again == n && loud(0, n) == first)
        continue;
      printf("%s, seed %u: %u frames, peak %g, ends at %g\n", names[k], s, n, (double)p, (double)end);
      ++s_failed;
    }
  const uint32_t n = AUDIO_SAMPLE_RATE * 8;
  obs_foley_shore((ObsFoleySeed){4u}, s_mono, n);
  float step = 0;
  for (uint32_t i = 1; i < n; ++i) step = fmaxf(step, fabsf(s_mono[i] - s_mono[i - 1]));
  CHECK(peak(n) > 0.02f && peak(n) <= 1.0f && fabsf(s_mono[0] - s_mono[n - 1]) <= step);
}

/* The air has no end: it is given a chord, another one, and then nothing. */
static void air(void) {
  static ObsAirStream a;
  const uint32_t block = 480, second = AUDIO_SAMPLE_RATE;
  obs_air_start(&a, 9u);
#define PLAY(seconds) for (uint32_t i = 0; i < (seconds) * second; i += block) obs_air_fill(&a, s_mono + i % (8 * second), block)
  PLAY(1);
  CHECK(peak(second) < 1e-4f); /* silent until told */
  const ObsAirTone low = {{110.0f, 165.0f, 220.0f}, 0.8f, 0.0f, 0.3f, 6.0f}, high = {{146.83f, 293.66f, 440.0f}, 0.8f, 0.0f, 0.3f, 6.0f};
  obs_air_set(&a, &low);
  PLAY(16);
  const uint32_t all = 8 * second;
  CHECK(peak(all) > 0.02f && peak(all) < 1.0f);
  double here = tone(s_mono, all, 110.0), there = tone(s_mono, all, 146.83);
  CHECK(here > 5 * there);
  float step = 0;
  obs_air_set(&a, &high);
  PLAY(8);
  for (uint32_t i = 1; i < all; ++i) step = fmaxf(step, fabsf(s_mono[i] - s_mono[i - 1]));
  CHECK(step < 0.05f); /* it changes without a click */
  PLAY(16);
  here = tone(s_mono, all, 110.0), there = tone(s_mono, all, 146.83);
  CHECK(there > 5 * here);
  obs_air_set(&a, &(ObsAirTone){{0}, 0.0f, 0.8f, 0.5f, 4.0f});
  PLAY(16);
  CHECK(loud(0, all) > 0.002f && peak(all) < 1.0f); /* only wind */
  obs_air_set(&a, NULL);
  PLAY(16);
  PLAY(8);
  CHECK(loud(all - second, second) < 1e-3f);
}

int main(void) {
  calls();
  air();
  ObsFoleySeed seed = {7u};
  static const float notes[] = {110.0f, 146.83f, 261.63f, 440.0f, 659.3f, 987.8f};
  for (int i = 0; i < 6; ++i) {
    uint32_t n = obs_foley_string(notes[i], 0.7f, &seed, s_mono);
    CHECK(n > AUDIO_SAMPLE_RATE && peak(n) > 0.05f && peak(n) < 1.0f);
    const double cents = off(s_mono + 2400, 24000, notes[i]);
    if (fabs(cents) > 8) printf("string %g is %g cents off\n", (double)notes[i], cents);
    CHECK(fabs(cents) <= 8);
    CHECK(loud(0, 4800) > 3.0f * loud(n - 4800, 4800)); /* it dies away */
    n = obs_foley_pipe(notes[i], 1.0f, &seed, s_mono);
    CHECK(n > AUDIO_SAMPLE_RATE && peak(n) > 0.05f && peak(n) < 1.0f);
    CHECK(fabs(off(s_mono + 9600, 24000, notes[i])) <= 6);
    CHECK(loud(24000, 4800) > 0.6f * loud(12000, 4800)); /* it does not */
    CHECK(fabsf(s_mono[n - 1]) < 0.001f);
  }
  /* A soft pluck is duller, not only quieter. */
  uint32_t n = obs_foley_string(220.0f, 0.1f, &(ObsFoleySeed){3u}, s_mono);
  const double soft = tone(s_mono, 9600, 1760.0) / tone(s_mono, 9600, 220.0);
  n = obs_foley_string(220.0f, 1.0f, &(ObsFoleySeed){3u}, s_mono);
  CHECK(tone(s_mono, 9600, 1760.0) / tone(s_mono, 9600, 220.0) > 1.2 * soft);
  CHECK(!obs_foley_string(-5.0f, 9.0f, &seed, s_mono) || peak(n) < 1.0f);

  n = obs_foley_tick(false, &seed, s_mono);
  CHECK(n && peak(n) > 0.02f && peak(n) < 1.0f && loud(0, 960) > 8.0f * loud(n - 960, 960));
  printf("instruments: %s\n", s_failed ? "FAILED" : "PASS");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
