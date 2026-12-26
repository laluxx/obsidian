/// spatial_audio — foley synthesis and the positioned mixer, without a device
/// OBSIDIAN_AUDIO_DUMP=DIR also writes what it renders as WAV files.
#include "audio.h"
#include "foley.h"
#include "liquid.h"
#include "spatial.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static float s_mono[OBS_FOLEY_FRAMES], s_other[OBS_FOLEY_FRAMES];

static void dump(const char *name, const float *samples, uint32_t frames,
                 uint16_t channels) {
    const char *dir = getenv("OBSIDIAN_AUDIO_DUMP");
    if (!dir) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.wav", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const uint32_t bytes = frames * channels * 4u, rate = AUDIO_SAMPLE_RATE;
    const uint32_t head[] = {0x46464952u, 36u + bytes, 0x45564157u, 0x20746d66u,
                             16u, 3u | (uint32_t)channels << 16, rate,
                             rate * channels * 4u,
                             channels * 4u | 32u << 16, 0x61746164u, bytes};
    fwrite(head, 1, sizeof(head), f);
    fwrite(samples, 4, (size_t)frames * channels, f);
    fclose(f);
}

static float level(const float *x, uint32_t count, uint32_t stride) {
    double sum = 0;
    for (uint32_t i = 0; i < count; ++i) sum += (double)x[i * stride] * x[i * stride];
    return (float)sqrt(sum / count);
}

/* Zero crossings of the first difference follow the spectral centre. */
static float brightness(const float *x, uint32_t frames) {
    double change = 0, total = 0;
    for (uint32_t i = 1; i < frames; ++i) {
        change += ((double)x[i] - x[i - 1]) * ((double)x[i] - x[i - 1]);
        total += (double)x[i] * x[i];
    }
    return (float)(sqrt(change / total) * AUDIO_SAMPLE_RATE / 6.2831853);
}

/// Synthesis

static void check(const float *x, uint32_t frames, float lowest) {
    float peak = 0;
    double sum = 0;
    assert(frames && frames <= OBS_FOLEY_FRAMES);
    for (uint32_t i = 0; i < frames; ++i) {
        assert(isfinite(x[i]));
        peak = fmaxf(peak, fabsf(x[i]));
        sum += x[i];
    }
    assert(peak > lowest && peak < 1.6f);
    assert(fabs(sum / frames) < 2e-3);
    assert(fabsf(x[frames - 1]) < 1e-4f && fabsf(x[0]) < 0.2f);
}

static float strike_of(ObsPbr look, ObsSurface hint, float *centre) {
    const ObsAir air = OBS_AIR_DEFAULT;
    const ObsGround plate = {{obs_matter_from_pbr(&look, hint), {0.5f, 0.4f, 0.006f}, 0, 0.8f},
                             OBS_SURFACE_COUNT};
    const ObsBody ball = {obs_matter_from_pbr(&(ObsPbr){.roughness = 0.3f}, OBS_SURFACE_STONE),
                          {0.05f, 0.05f, 0.05f}, 0, 0};
    ObsFoleySeed seed = {21};
    const uint32_t n = obs_foley_hit(&plate, &ball, &air, 4.0f, &seed, s_mono);
    check(s_mono, n, 0.1f);
    *centre = brightness(s_mono, n);
    /* Seconds until 30 dB are gone, tilted towards the pitches ears care for. */
    double left = 0, all = 0;
    for (uint32_t i = 1; i < n; ++i) all += pow((double)s_mono[i] - s_mono[i - 1], 2);
    uint32_t end = n;
    while (end > 1 && left < all * 1e-3) --end, left += pow((double)s_mono[end] - s_mono[end - 1], 2);
    return (float)end / AUDIO_SAMPLE_RATE;
}

/* The same shape, told apart by nothing but how it looks. */
static void test_acoustics(void) {
    static const struct { const char *name; ObsPbr look; ObsSurface hint; } LOOKS[] = {
        {"steel", {{.56f, .57f, .58f}, 1, .2f, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"gold", {{1, .77f, .34f}, 1, .2f, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"rust", {{.56f, .57f, .58f}, 1, 1, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"crystal", {{1, 1, 1}, 0, 0, 1, 1.8f}, OBS_SURFACE_COUNT},
        {"glass", {{1, 1, 1}, 0, 0, 1, 1.52f}, OBS_SURFACE_COUNT},
        {"glaze", {{.8f, .8f, .8f}, 0, .1f, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"plaster", {{.8f, .8f, .8f}, 0, .9f, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"timber", {{.34f, .15f, .06f}, 0, .5f, 0, 1.5f}, OBS_SURFACE_COUNT},
        {"carpet", {{.5f, .2f, .2f}, 0, 1, 0, 1.5f}, OBS_SURFACE_CARPET}};
    enum { STEEL, GOLD, RUST, CRYSTAL, GLASS, GLAZE, PLASTER, TIMBER, CARPET, LOOK_COUNT };
    float centre[LOOK_COUNT], rings[LOOK_COUNT];
    for (int i = 0; i < LOOK_COUNT; ++i) {
        rings[i] = strike_of(LOOKS[i].look, LOOKS[i].hint, &centre[i]);
        printf("  %-7s centre %5.0f Hz  rings %.2f s\n", LOOKS[i].name, centre[i], rings[i]);
        dump(LOOKS[i].name, s_mono, 48000, 1);
    }
    assert(rings[STEEL] > rings[GOLD] && rings[STEEL] > rings[RUST]);
    assert(rings[CRYSTAL] > rings[GLASS] && rings[GLASS] > rings[GLAZE]);
    assert(rings[GLAZE] > rings[PLASTER] && rings[PLASTER] > rings[TIMBER]);
    assert(rings[GOLD] > 2 * rings[TIMBER]);
    assert(centre[GOLD] < centre[STEEL] && centre[CARPET] < centre[TIMBER]);

    /* Halving a plate raises it, thinning it lowers it, and more air ends it. */
    const ObsMatter steel = obs_matter_from_pbr(&LOOKS[STEEL].look, OBS_SURFACE_COUNT);
    ObsAir air = OBS_AIR_DEFAULT;
    ObsMode big[OBS_BODY_MODES], small[OBS_BODY_MODES], thin[OBS_BODY_MODES], dense[OBS_BODY_MODES];
    assert(obs_body_modes(&(ObsBody){steel, {.6f, .5f, .004f}, 0, 0}, &air, big) > 6);
    assert(obs_body_modes(&(ObsBody){steel, {.004f, .25f, .3f}, 0, 0}, &air, small) > 4);
    assert(obs_body_modes(&(ObsBody){steel, {.6f, .5f, .002f}, 0, 0}, &air, thin) > 6);
    assert(fabsf(small[0].hz / big[0].hz - 4.0f) < 0.1f);
    assert(fabsf(thin[0].hz / big[0].hz - 0.5f) < 0.02f || thin[0].hz < big[0].hz);
    air.pressure *= 6.0f;
    obs_body_modes(&(ObsBody){steel, {.6f, .5f, .004f}, 0, 0}, &air, dense);
    assert(dense[2].decay < big[2].decay);
    /* Any proportions give something audible and finite. */
    for (float a = 0.001f; a < 40.0f; a *= 3.0f)
        for (float b = 0.001f; b < 40.0f; b *= 3.0f)
            for (float w = 0.0f; w < 0.02f; w += 0.009f) {
                const uint32_t n = obs_body_modes(
                    &(ObsBody){steel, {a, b, 0.03f}, w, 1.0f}, &OBS_AIR_DEFAULT, big);
                for (uint32_t i = 0; i < n; ++i)
                    assert(isfinite(big[i].hz + big[i].decay + big[i].level) &&
                           big[i].decay > 0 && big[i].hz > 20 && big[i].hz < 20000);
            }

    /* Textbook air: ISO 9613-1 gives 22.9 dB/km at 4 kHz, 20 C and 70 %. */
    air = (ObsAir){20, 0.7f, 101.325f};
    printf("  air: %.1f m/s, %.3f kg/m3, %.1f dB/km at 4 kHz\n", obs_air_speed(&air),
           obs_air_density(&air), 1000 * obs_air_absorption(&air, 4000));
    assert(fabsf(obs_air_speed(&air) - 343.8f) < 1.0f);
    assert(fabsf(obs_air_density(&air) - 1.204f) < 0.01f);
    assert(fabsf(1000 * obs_air_absorption(&air, 4000) - 22.9f) < 1.5f);
    assert(obs_air_cutoff(&(ObsAir){20, 0.1f, 101.325f}, 40) < obs_air_cutoff(&air, 40));
}

static void test_foley(void) {
    const ObsAir air = OBS_AIR_DEFAULT;
    static const char *name[OBS_SURFACE_COUNT] = {
        "stone", "wood", "grass", "metal", "glass", "carpet", "gravel", "water"};
    float centre[OBS_SURFACE_COUNT];
    const ObsBody ball = {obs_ground_body(OBS_SURFACE_WOOD).matter,
                          {0.2f, 0.2f, 0.2f}, 0.012f, 0.0f};
    for (int s = 0; s < OBS_SURFACE_COUNT; ++s) {
        const ObsGround ground = obs_foley_ground(s);
        float soft = 0, hard = 0, peak_step = 0;
        static float walk[AUDIO_SAMPLE_RATE * 5];
        memset(walk, 0, sizeof(walk));
        for (uint32_t k = 0; k < 8; ++k) {
            ObsFoleySeed a = {100 + k}, b = {100 + k}, c = {900 + k};
            const uint32_t n = obs_foley_step(&ground, &air, 0.5f, &a, s_mono);
            check(s_mono, n, 0.03f);
            assert(obs_foley_step(&ground, &air, 0.5f, &b, s_other) == n);
            assert(!memcmp(s_mono, s_other, n * sizeof(float)));
            obs_foley_step(&ground, &air, 0.5f, &c, s_other);
            assert(memcmp(s_mono, s_other, n * sizeof(float)));
            for (uint32_t i = 0; i < n && k * 26400 + i < AUDIO_SAMPLE_RATE * 5; ++i)
                walk[k * 26400 + i] += s_mono[i];
            for (uint32_t i = 0; i < n; ++i) peak_step = fmaxf(peak_step, fabsf(s_mono[i]));
            uint32_t m = obs_foley_step(&ground, &air, 0.0f, &a, s_mono);
            soft += level(s_mono, m, 1);
            m = obs_foley_step(&ground, &air, 1.0f, &a, s_mono);
            hard += level(s_mono, m, 1);
        }
        centre[s] = brightness(walk, AUDIO_SAMPLE_RATE * 4);
        char file[64];
        snprintf(file, sizeof(file), "walk-%s", name[s]);
        dump(file, walk, AUDIO_SAMPLE_RATE * 5, 1);
        printf("  %-7s centre %5.0f Hz  peak %.2f  sprint/creep %.1fx\n", name[s],
               centre[s], peak_step, hard / soft);
        assert(hard > 2.0f * soft);
        ObsFoleySeed seed = {7};
        check(s_mono, obs_foley_land(&ground, &air, 0.6f, &seed, s_mono), 0.1f);
        check(s_mono, obs_foley_jump(&ground, &air, &seed, s_mono), 0.02f);
        check(s_mono, obs_foley_hit(&ground, &ball, &air, 6.0f, &seed, s_mono), 0.1f);
        snprintf(file, sizeof(file), "impact-%s", name[s]);
        dump(file, s_mono, AUDIO_SAMPLE_RATE, 1);
    }
    assert(centre[OBS_SURFACE_WOOD] < centre[OBS_SURFACE_STONE]);
    assert(centre[OBS_SURFACE_CARPET] < centre[OBS_SURFACE_GLASS]);
    assert(centre[OBS_SURFACE_WOOD] < centre[OBS_SURFACE_GRAVEL]);
    ObsFoleySeed seed = {3};
    const ObsMatter brass = obs_matter_from_pbr(
        &(ObsPbr){{.89f, .79f, .43f}, 1, .2f, 0, 1.5f}, OBS_SURFACE_COUNT);
    const uint32_t bar = obs_foley_bar(&brass, 523.25f, 0.8f, &seed, s_mono);
    check(s_mono, bar, 0.1f);
    dump("bar", s_mono, bar, 1);
    check(s_mono, obs_foley_button(true, &seed, s_mono), 0.05f);
    dump("button", s_mono, 9600, 1);
    check(s_mono, obs_foley_swell(220, 2.0f, &seed, s_mono), 0.05f);
    dump("swell", s_mono, 96000, 1);
    check(s_mono, obs_foley_flight(9.0f, 0.2f, &air, &seed, s_mono), 0.02f);
    for (int i = 0; i < 12; ++i) check(s_mono, obs_foley_bird(&seed, s_mono), 0.03f);
    dump("bird", s_mono, OBS_FOLEY_FRAMES, 1);
    void (*loops[])(ObsFoleySeed, float *, uint32_t) = {
        obs_foley_wind, obs_foley_crickets, obs_foley_flame, obs_foley_room,
        obs_foley_engine, obs_foley_groove};
    const char *loop_name[] = {"wind", "crickets", "flame", "room", "engine", "groove"};
    for (int i = 0; i < 6; ++i) {
        loops[i]((ObsFoleySeed){11}, s_mono, OBS_FOLEY_FRAMES);
        const float rms = level(s_mono, OBS_FOLEY_FRAMES, 1);
        printf("  %-8s level %.4f\n", loop_name[i], rms);
        assert(isfinite(rms) && rms > 1e-4f && rms < 0.4f);
        /* The seam is no rougher than the noise around it. */
        float rough = 0;
        for (uint32_t k = 1; k < OBS_FOLEY_FRAMES; ++k)
            rough = fmaxf(rough, fabsf(s_mono[k] - s_mono[k - 1]));
        assert(fabsf(s_mono[0] - s_mono[OBS_FOLEY_FRAMES - 1]) <= rough);
        dump(loop_name[i], s_mono, OBS_FOLEY_FRAMES, 1);
    }
}

/// Mixer

static float s_out[AUDIO_SAMPLE_RATE * 3 * 2];

static void render(uint32_t frames) {
    memset(s_out, 0, sizeof(s_out));
    /* An odd callback size exercises the block queue. */
    for (uint32_t at = 0; at < frames;) {
        const uint32_t n = frames - at < 441 ? frames - at : 441;
        obs_spatial_render(s_out + at * 2, n);
        at += n;
    }
}

static void settle(const ObsListener *ears) {
    for (int i = 0; i < 3; ++i) {
        obs_spatial_update(ears, 0.1f);
        nanosleep(&(struct timespec){.tv_nsec = 120000000}, NULL);
    }
}

static void hear(const ObsListener *ears, const float at[3], float reverb,
                 float out[2]) {
    render(AUDIO_SAMPLE_RATE * 2); /* flush what came before */
    const ObsVoice v = obs_voice_play(s_mono, 24000,
                                      &(ObsVoiceDesc){.position = {at[0], at[1], at[2]},
                                                      .gain = 1.0f,
                                                      .reverb = reverb});
    assert(v && obs_voice_playing(v));
    obs_spatial_update(ears, 0.0f);
    render(24000);
    out[0] = level(s_out, 24000, 2);
    out[1] = level(s_out + 1, 24000, 2);
}

static void test_mixer(bool steam) {
    obs_spatial_init_offline(steam);
    printf("  backend: %s\n", obs_spatial_backend());
    /* A closed stone room around the origin and a wall outside it. */
    const ObsAcousticBox room[] = {
        {{-6, -1, -6}, {6, 0, 6}, OBS_SURFACE_STONE},
        {{-6, 4, -6}, {6, 5, 6}, OBS_SURFACE_STONE},
        {{-7, 0, -7}, {-6, 4, 7}, OBS_SURFACE_STONE},
        {{6, 0, -7}, {7, 4, 7}, OBS_SURFACE_STONE},
        {{-7, 0, -7}, {7, 4, -6}, OBS_SURFACE_STONE},
        {{-7, 0, 6}, {7, 4, 7}, OBS_SURFACE_STONE},
    };
    obs_spatial_set_world(room, 6);
    ObsListener ears = {{0, 1.6f, 0}, {0, 0, -1}, {0, 1, 0}};
    settle(&ears);
    ObsFoleySeed seed = {5};
    for (uint32_t i = 0; i < 24000; ++i) { /* a burst of steady noise */
        seed.state = seed.state * 1664525u + 1013904223u;
        s_mono[i] = ((float)(seed.state >> 8) / 8388608.0f - 1.0f) * 0.2f;
    }
    float right[2], left[2], far_[2], hidden[2], inside[2], open[2];
    hear(&ears, (float[]){2, 1.6f, 0}, -1, right);
    hear(&ears, (float[]){-2, 1.6f, 0}, -1, left);
    hear(&ears, (float[]){5.5f, 1.6f, 0}, -1, far_);
    hear(&ears, (float[]){12, 1.6f, 0}, -1, hidden);
    printf("  right %.3f/%.3f left %.3f/%.3f far %.3f behind wall %.4f\n",
           right[0], right[1], left[0], left[1], far_[1], hidden[1]);
    assert(right[1] > 1.3f * right[0] && left[0] > 1.3f * left[1]);
    assert(far_[1] < 0.55f * right[1]);
    assert(hidden[1] < 0.35f * far_[1]);

    hear(&ears, (float[]){0, 1.6f, -2}, 1, inside);
    render(600); /* the last of the direct sound is still arriving */
    render(24000);
    const float tail = level(s_out, 24000, 2);
    obs_spatial_set_world(NULL, 0);
    settle(&ears);
    hear(&ears, (float[]){0, 1.6f, -2}, 1, open);
    render(600);
    render(24000);
    const float outdoors = level(s_out, 24000, 2);
    printf("  direct+room %.3f, tail after it stops %.4f, in the open %.5f\n",
           inside[0], tail, outdoors);
    assert(tail > 0.002f && outdoors < 0.35f * tail);

    /* Sound takes its time: 34 m is a tenth of a second. */
    memset(s_out, 0, sizeof(s_out));
    for (int i = 0; i < 48000; ++i) s_mono[i] = 0.4f * sinf(6.2831853f * 1000 * (float)i / 48000);
    const ObsVoice distant = obs_voice_play(
        s_mono, 48000, &(ObsVoiceDesc){.position = {0, 1.6f, -34.3f}, .gain = 1, .reverb = -1, .reach = 30});
    obs_spatial_render(s_out, 9600);
    int first_heard = 0;
    while (first_heard < 9600 && fabsf(s_out[2 * first_heard]) < 1e-3f) ++first_heard;
    printf("  heard after %.1f ms\n", (double)first_heard / 48);
    assert(first_heard > 4300 && first_heard < 6200);
    /* Approaching raises the pitch by v/c. */
    float at_z = -34.3f;
    for (int k = 0; k < 24; ++k) {
        at_z += 0.02f * 20.0f;
        obs_voice_move(distant, (float[]){0, 1.6f, at_z});
        obs_spatial_update(&ears, 0.02f);
        memset(s_out, 0, 960 * 2 * sizeof(float));
        obs_spatial_render(s_out, 960);
    }
    memset(s_out, 0, 4800 * 2 * sizeof(float));
    obs_spatial_render(s_out, 4800);
    int crossings = 0;
    for (int i = 1; i < 4800; ++i) crossings += s_out[2 * i - 2] < 0 && s_out[2 * i] >= 0;
    printf("  1000 Hz closing at 20 m/s is heard at %d Hz\n", crossings * 10);
    assert(crossings >= 104 && crossings <= 108);
    obs_voice_stop(distant);
    render(2000);

    /* Finished voices end, stale handles do nothing, overload steals. */
    const ObsVoice first = obs_voice_play(s_mono, 100, &(ObsVoiceDesc){.gain = 1});
    render(2000);
    assert(!obs_voice_playing(first));
    obs_voice_stop(first);
    obs_spatial_update(&ears, 0.0f);
    const ObsVoice loop = obs_voice_play(
        s_mono, 24000, &(ObsVoiceDesc){.gain = 0.1f, .loop = true, .local = true});
    ObsVoice last = 0;
    for (int i = 0; i < 200; ++i)
        assert((last = obs_voice_play(s_mono, 24000, &(ObsVoiceDesc){.gain = 0.01f})));
    assert(obs_voice_playing(loop) && obs_voice_playing(last));
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    render(24000);
    clock_gettime(CLOCK_MONOTONIC, &b);
    const double ms = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
    printf("  48 voices: %.1f%% of real time\n", ms / 5.0);
    for (int i = 0; i < 48000; ++i) assert(isfinite(s_out[i]));
    obs_voice_stop(loop);
    render(2000);
    assert(!obs_voice_playing(loop));
    obs_spatial_shutdown();
    assert(!obs_voice_play(s_mono, 100, &(ObsVoiceDesc){.gain = 1}));
}

/* Wind off to one side reaches both ears about equally, and not as one signal. */
static void test_spread(void) {
    enum { N = AUDIO_SAMPLE_RATE };
    static float out[N * 2];
    assert(obs_spatial_init_offline(false));
    obs_foley_wind((ObsFoleySeed){7}, s_mono, N);
    const ObsListener ears = {.forward = {0, 0, -1}, .up = {0, 1, 0}};
    const ObsVoiceDesc d = {.loop = true, .gain = 1, .reach = 7, .reverb = -1,
                            .spread = 0.85f, .position = {12, 0, 0}};
    assert(obs_voice_play(s_mono, N, &d));
    obs_spatial_update(&ears, 0.016f);
    memset(out, 0, sizeof(out));
    obs_spatial_render(out, N);
    obs_spatial_shutdown();
    const float l = level(out, N, 2), r = level(out + 1, N, 2);
    double both = 0;
    for (uint32_t i = 0; i < N; ++i) both += (double)out[2 * i] * out[2 * i + 1];
    assert(l > 1.0e-3f && r / l < 1.6f && l / r < 1.6f);
    assert(fabs(both / N) < 0.7 * l * r);
}

/// Water

typedef struct { uint32_t at, calls; } Tone;
static void tone(void *state, float *mono, uint32_t frames) {
    Tone *t = state;
    assert(frames <= OBS_VOICE_CHUNK);
    for (uint32_t i = 0; i < frames; ++i)
        mono[i] = 0.5f * sinf(6.2831853f * 3000.0f * (float)(t->at++ % 48000u) / 48000.0f);
    ++t->calls;
}

static void test_live(bool steam) {
    static float mix[2 * 48000];
    assert(obs_spatial_init_offline(steam));
    obs_spatial_set_reverb(0.0f);
    const ObsListener ears = {.forward = {0, 0, -1}, .up = {0, 1, 0}};
    Tone state = {0};
    float heard[2][2];
    for (int wet = 0; wet < 2; ++wet) {
        const ObsVoice v = obs_voice_stream(tone, &state, &(ObsVoiceDesc){
            .position = {0, 0, -1}, .gain = 0.5f, .reverb = -1.0f, .wet = wet});
        assert(v);
        for (int under = 0; under < 2; ++under) {
            obs_spatial_set_immersed((float)under);
            for (int i = 0; i < 60; ++i) {
                obs_spatial_update(&ears, 1.0f / 60.0f);
                memset(mix, 0, 1600 * sizeof(float));
                obs_spatial_render(mix, 800);
            }
            memset(mix, 0, sizeof(mix));
            obs_spatial_render(mix, 24000);
            heard[wet][under] = level(mix, 24000, 2);
            for (int i = 0; i < 24000; ++i) /* no seam where chunks or the ring meet */
                assert(fabsf(mix[2 * i + 2] - mix[2 * i]) < 0.35f || i == 23999);
        }
        assert(obs_voice_playing(v));
        obs_voice_end(v);
        assert(!obs_voice_playing(v));
        const uint32_t calls = state.calls;
        obs_spatial_render(mix, 4096);
        assert(state.calls == calls); /* its state is the caller's again */
    }
    printf("%s: air %.3f -> %.4f under water, water %.4f -> %.3f\n", obs_spatial_backend(),
           (double)heard[0][0], (double)heard[0][1], (double)heard[1][0], (double)heard[1][1]);
    assert(heard[0][0] > 6.0f * heard[0][1]); /* the surface keeps them apart */
    assert(heard[1][1] > 6.0f * heard[1][0]);

    /* Every slot a live waterfall, in a room: what one block costs. */
    static ObsStream falls[48];
    obs_spatial_set_immersed(0.0f);
    obs_spatial_set_reverb(1.0f);
    const ObsAcousticBox room[] = {{{-6, -1.2f, -6}, {6, -1, 6}, OBS_SURFACE_STONE},
                                   {{-6, 3, -6}, {6, 3.2f, 6}, OBS_SURFACE_STONE},
                                   {{-6, -1, -6.2f}, {6, 3, -6}, OBS_SURFACE_GLASS},
                                   {{-6, -1, 6}, {6, 3, 6.2f}, OBS_SURFACE_WOOD}};
    obs_spatial_set_world(room, 4);
    const ObsFlow flow = obs_flow_fall(&OBS_LIQUID_WATER, 12.0f, 2.4f);
    for (uint32_t i = 0; i < 48; ++i) {
        obs_stream_start(&falls[i], &OBS_LIQUID_WATER, i + 1);
        obs_stream_set(&falls[i], &flow);
        assert(obs_voice_stream(obs_stream_fill, &falls[i], &(ObsVoiceDesc){
            .position = {sinf((float)i) * 3, 0, cosf((float)i) * 3}, .gain = 0.05f, .spread = 0.5f}));
    }
    double worst = 0, sum = 0;
    for (int i = 0; i < 200; ++i) {
        struct timespec from, to;
        if (i % 2 == 0) obs_spatial_update(&ears, 1.0f / 60.0f);
        memset(mix, 0, 1024 * sizeof(float));
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &from);
        obs_spatial_render(mix, 512);
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &to);
        const double ms = (double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6;
        if (i > 20) worst = fmax(worst, ms), sum += ms;
    }
    printf("%s: 48 live waterfalls: %.2f ms a block, worst %.2f, of 10.67\n",
           obs_spatial_backend(), sum / 179, worst);
    assert(sum / 179 < 8.0);
    obs_spatial_shutdown(); /* with all of them still running */
}

int main(void) {
    test_acoustics();
    test_foley();
    test_mixer(false);
    test_mixer(true);
    puts("ok: foley and spatial audio");
    test_spread();
    test_live(false);
    test_live(true);
    return 0;
}
