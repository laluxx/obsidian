/// sounds — the engine's synthesiser, played into one file for the web edition
/* usage: web-sounds OUT.wav OUT.json. Each sound is [start, seconds, loops]. */
#include "../../src/audio/audio.h"
#include "../../src/audio/foley.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE AUDIO_SAMPLE_RATE
#define ROOM (RATE * 10)
#define LEAD (RATE / 20) /* silence that keeps encoded neighbours apart */

static FILE *wav, *list;
static uint32_t written;
static float mono[ROOM];
static int failures;

static void put(const float *samples, uint32_t count, float gain) {
    for (uint32_t i = 0; i < count; ++i) {
        const float s = samples ? fmaxf(fminf(samples[i] * gain, 1.0f), -1.0f) : 0.0f;
        const int16_t v = (int16_t)lrintf(s * 32767.0f);
        failures += fwrite(&v, sizeof(v), 1, wav) != 1;
    }
    written += count;
}

/* Everything is stored near full scale; the page sets its own levels. */
static void keep(const char *name, int index, uint32_t frames, bool loops) {
    float peak = 1e-4f;
    if (!loops) /* a tail nobody can hear costs as much as one they can */
        while (frames > RATE / 20 && fabsf(mono[frames - 1]) < 0.002f)
            --frames;
    for (uint32_t i = 0; i < frames; ++i)
        peak = fmaxf(peak, fabsf(mono[i]));
    const float gain = 0.89f / peak;
    if (loops) /* run in and out over the seam, wherever a decoder starts */
        put(mono + frames - LEAD, LEAD, gain);
    else
        put(NULL, LEAD, 0.0f);
    fprintf(list, "%s\n\"%s%d\":[%.5f,%.5f,%d]", written > LEAD ? "," : "", name, index,
            (double)written / RATE, (double)frames / RATE, loops);
    put(mono, frames, gain);
    if (loops)
        put(mono, LEAD, gain);
}

int main(int argc, char **argv) {
    if (argc != 3 || !(wav = fopen(argv[1], "wb")) || !(list = fopen(argv[2], "w"))) {
        fprintf(stderr, "usage: %s OUT.wav OUT.json\n", argv[0]);
        return EXIT_FAILURE;
    }
    uint8_t header[44] = {0};
    fwrite(header, sizeof(header), 1, wav);
    fputs("{", list);
    const ObsAir air = OBS_AIR_DEFAULT;
    ObsFoleySeed seed = {20261224u};
    for (int s = 0; s < OBS_SURFACE_COUNT; ++s) {
        const ObsGround ground = obs_foley_ground((ObsSurface)s);
        static const float efforts[4] = {0.35f, 0.4f, 0.45f, 0.75f};
        for (int i = 0; i < 4; ++i)
            keep("step", s * 4 + i, obs_foley_step(&ground, &air, efforts[i], &seed, mono), false);
        keep("land", s, obs_foley_land(&ground, &air, 0.4f, &seed, mono), false);
    }
    const ObsBody ball = {.matter = obs_matter_from_pbr(&(ObsPbr){.color = {0.8f, 0.2f, 0.1f},
                                                                  .roughness = 0.4f, .ior = 1.5f},
                                                        OBS_SURFACE_WOOD),
                          .size = {0.22f, 0.22f, 0.22f}};
    static const ObsSurface struck[3] = {OBS_SURFACE_STONE, OBS_SURFACE_WOOD, OBS_SURFACE_METAL};
    for (int i = 0; i < 3; ++i) {
        const ObsGround ground = obs_foley_ground(struck[i]);
        keep("hit", i, obs_foley_hit(&ground, &ball, &air, 4.0f, &seed, mono), false);
    }
    static const ObsSurface bars[3] = {OBS_SURFACE_METAL, OBS_SURFACE_WOOD, OBS_SURFACE_GLASS};
    for (int i = 0; i < 3; ++i) {
        const ObsMatter matter = obs_ground_body(bars[i]).matter;
        keep("bar", i, obs_foley_bar(&matter, 523.26f, 0.7f, &seed, mono), false);
    }
    keep("button", 0, obs_foley_button(true, &seed, mono), false);
    keep("button", 1, obs_foley_button(false, &seed, mono), false);
    keep("swell", 0, obs_foley_swell(220.0f, 1.6f, &seed, mono), false);
    keep("flight", 0, obs_foley_flight(16.0f, 0.22f, &air, &seed, mono), false);
    for (int i = 0; i < 3; ++i)
        keep("bird", i, obs_foley_bird(&seed, mono), false);
    static const struct { const char *name; void (*make)(ObsFoleySeed, float *, uint32_t); uint32_t seconds; }
        loops[] = {{"wind", obs_foley_wind, 8}, {"crickets", obs_foley_crickets, 5},
                   {"flame", obs_foley_flame, 4}, {"room", obs_foley_room, 5},
                   {"groove", obs_foley_groove, 8}};
    for (size_t i = 0; i < sizeof(loops) / sizeof(loops[0]); ++i) {
        loops[i].make(seed, mono, loops[i].seconds * RATE);
        keep(loops[i].name, 0, loops[i].seconds * RATE, true);
    }
    fputs("\n}\n", list);

    const uint32_t bytes = written * 2, riff = bytes + 36, sixteen = 16, rate = RATE, per = RATE * 2;
    const uint16_t pcm = 1, one = 1, align = 2, bits = 16;
    memcpy(header, "RIFF", 4), memcpy(header + 4, &riff, 4), memcpy(header + 8, "WAVEfmt ", 8);
    memcpy(header + 16, &sixteen, 4), memcpy(header + 20, &pcm, 2), memcpy(header + 22, &one, 2);
    memcpy(header + 24, &rate, 4), memcpy(header + 28, &per, 4), memcpy(header + 32, &align, 2);
    memcpy(header + 34, &bits, 2), memcpy(header + 36, "data", 4), memcpy(header + 40, &bytes, 4);
    rewind(wav);
    failures += fwrite(header, sizeof(header), 1, wav) != 1;
    failures += fclose(wav) != 0;
    failures += fclose(list) != 0;
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
