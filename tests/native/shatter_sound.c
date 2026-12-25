/* What breaking sounds like must follow from what broke. */
#include "audio.h"
#include "foley.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static float s_mono[OBS_FOLEY_FRAMES], s_other[OBS_FOLEY_FRAMES];

/* Mean pitch of its energy, from how fast it changes. */
static float brightness(const float *x, uint32_t n) {
  double change = 0.0, all = 1e-12;
  for (uint32_t i = 1; i < n; ++i) {
    change += (double)(x[i] - x[i - 1]) * (double)(x[i] - x[i - 1]);
    all += (double)x[i] * (double)x[i];
  }
  return (float)(sqrt(change / all) * AUDIO_SAMPLE_RATE / 6.2831853);
}

static float energy(const float *x, uint32_t from, uint32_t to) {
  double all = 0.0;
  for (uint32_t i = from; i < to; ++i)
    all += (double)x[i] * (double)x[i];
  return (float)all;
}

static uint32_t broken(ObsPbr look, ObsSurface hint, float scale, const ObsAir *air,
                       float violence, float *out, const char *name) {
  const ObsBody whole = {.matter = obs_matter_from_pbr(&look, hint),
                         .size = {0.6f * scale, 0.5f * scale, 0.012f * scale}, .damping = 6};
  ObsBody pieces[10];
  for (int i = 0; i < 10; ++i) {
    pieces[i] = whole;
    pieces[i].size[0] *= 0.45f / (1.0f + 0.4f * (float)i);
    pieces[i].size[1] *= 0.40f / (1.0f + 0.5f * (float)i);
  }
  ObsFoleySeed seed = {11u};
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  const uint32_t n = obs_foley_shatter(&whole, pieces, 10, 30, air, violence, &seed, out);
  clock_gettime(CLOCK_MONOTONIC, &to);
  float peak = 0.0f;
  for (uint32_t i = 0; i < n; ++i) {
    assert(isfinite(out[i]));
    peak = fmaxf(peak, fabsf(out[i]));
  }
  if (name)
    printf("%-10s %.2f s, peak %.2f, around %5.0f Hz, %.2f ms to compute\n", name,
           (double)n / AUDIO_SAMPLE_RATE, (double)peak, (double)brightness(out, n),
           (double)(to.tv_nsec - from.tv_nsec) / 1e6 + (double)(to.tv_sec - from.tv_sec) * 1e3);
  assert(n > AUDIO_SAMPLE_RATE / 4 && n <= OBS_FOLEY_FRAMES && peak > 0.1f && peak < 3.0f);
  return n;
}

int main(int argc, char **argv) {
  const ObsAir air = OBS_AIR_DEFAULT;
  const ObsPbr clear = {.color = {1, 1, 1}, .roughness = 0.05f, .transmission = 1, .ior = 1.5f};
  const ObsPbr china = {.color = {0.85f, 0.85f, 0.82f}, .roughness = 0.12f};
  const ObsPbr dull = {.color = {0.5f, 0.45f, 0.4f}, .roughness = 0.85f};
  const struct { const char *name; ObsPbr look; ObsSurface hint; } all[] = {
      {"glass", clear, OBS_SURFACE_GLASS}, {"porcelain", china, OBS_SURFACE_COUNT},
      {"stone", dull, OBS_SURFACE_STONE},  {"timber", dull, OBS_SURFACE_WOOD}};
  float bright[4];
  for (int i = 0; i < 4; ++i) {
    const uint32_t n = broken(all[i].look, all[i].hint, 1.0f, &air, 2.0f, s_mono, all[i].name);
    bright[i] = brightness(s_mono, n);
    if (argc > 1) { /* to be listened to */
      char path[512];
      snprintf(path, sizeof(path), "%s/%s.f32", argv[1], all[i].name);
      FILE *f = fopen(path, "wb");
      if (f) {
        fwrite(s_mono, sizeof(float), n, f);
        fclose(f);
      }
    }
  }
  assert(bright[0] > bright[2] && bright[1] > bright[2] && bright[2] > bright[3]);
  assert(bright[0] > 2.0f * bright[3]); /* glass tinkles, timber tears */

  /* Same seed, same sound; another size or force, another one. */
  uint32_t n = broken(clear, OBS_SURFACE_GLASS, 1, &air, 2, s_mono, NULL);
  assert(n == broken(clear, OBS_SURFACE_GLASS, 1, &air, 2, s_other, NULL));
  assert(!memcmp(s_mono, s_other, n * sizeof(float)));
  const float soft_n = (float)broken(clear, OBS_SURFACE_GLASS, 1, &air, 1, s_other, NULL);
  assert(energy(s_other, 0, (uint32_t)soft_n) < energy(s_mono, 0, n));
  const uint32_t small = broken(china, OBS_SURFACE_COUNT, 0.35f, &air, 2, s_other, NULL);
  const float small_bright = brightness(s_other, small);
  const uint32_t large = broken(china, OBS_SURFACE_COUNT, 2.5f, &air, 2, s_other, NULL);
  assert(small_bright > brightness(s_other, large)); /* small things sound small */

  /* Thick air takes more from what rings. */
  const ObsAir deep = {.temperature = 20, .humidity = 0.5f, .pressure = 900.0f};
  const uint32_t m = broken(clear, OBS_SURFACE_GLASS, 1, &deep, 2, s_other, NULL);
  const uint32_t from = AUDIO_SAMPLE_RATE / 20, end = AUDIO_SAMPLE_RATE / 3;
  assert(n > end && m > end && energy(s_other, from, end) < 0.97f * energy(s_mono, from, end));

  /* Landing: silent for nothing, louder when faster, never out of range. */
  ObsBody shard = {.matter = obs_matter_from_pbr(&clear, OBS_SURFACE_GLASS),
                   .size = {0.08f, 0.05f, 0.006f}, .damping = 6};
  const ObsBody things[10] = {shard, shard, shard, shard, shard, shard, shard, shard, shard, shard};
  const float slow[10] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1}, fast[10] = {6, 6, 6, 6, 6, 6, 6, 6, 6, 6};
  const ObsGround floor = obs_foley_ground(OBS_SURFACE_STONE);
  ObsFoleySeed seed = {5u};
  n = obs_foley_landings(things, slow, 6, &floor, &air, &seed, s_mono);
  const float quiet = energy(s_mono, 0, n);
  seed.state = 5u;
  struct timespec begun, to;
  clock_gettime(CLOCK_MONOTONIC, &begun);
  n = obs_foley_landings(things, fast, 6, &floor, &air, &seed, s_mono);
  clock_gettime(CLOCK_MONOTONIC, &to);
  printf("six shards land: %.2f ms to compute\n", (double)(to.tv_nsec - begun.tv_nsec) / 1e6);
  assert(energy(s_mono, 0, n) > 3.0f * quiet);
  for (uint32_t i = 0; i < n; ++i)
    assert(isfinite(s_mono[i]) && fabsf(s_mono[i]) < 3.0f);
  n = obs_foley_landings(things, fast, 0, &floor, &air, &seed, s_mono);
  assert(energy(s_mono, 0, n) == 0.0f);
  puts("shatter sound: matter, size, force, air and landings PASS");
  return 0;
}
