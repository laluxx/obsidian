/// museum_sound — what the museum sounds like
#include "museum_sound.h"
#include "audio.h"
#include "foley.h"

#include <math.h>
#include <stddef.h>

#define LOOP_FRAMES (AUDIO_SAMPLE_RATE * 8)

static struct {
  bool ready;
  ObsFoleySeed seed;
  ObsVoice breeze[3], crickets, room, flame, coals, hum, music, engine;
  float next_bird, eased_wind;
  float right[2]; /* of the listener, on the ground */
} sound;

/* Owner thread only, so one buffer serves every sound. */
static float s_mono[LOOP_FRAMES > OBS_FOLEY_FRAMES ? LOOP_FRAMES
                                                   : OBS_FOLEY_FRAMES];

static float random01(void) {
  sound.seed.state = sound.seed.state * 1664525u + 1013904223u;
  return (float)(sound.seed.state >> 8) / 16777216.0f;
}

static void emit(uint32_t frames, const float at[3], float gain, float reach,
                 float reverb) {
  if (!frames)
    return;
  ObsVoiceDesc d = {.gain = gain, .reach = reach, .reverb = reverb};
  if (at)
    for (int a = 0; a < 3; ++a)
      d.position[a] = at[a];
  else
    d.local = true;
  (void)obs_voice_play(s_mono, frames, &d);
}

static ObsVoice loop_wide(const float at[3], float reach, float spread) {
  ObsVoiceDesc d = {.loop = true, .reach = reach, .local = !at, .reverb = -1.0f,
                    .spread = spread};
  for (int a = 0; at && a < 3; ++a)
    d.position[a] = at[a];
  return obs_voice_play(s_mono, LOOP_FRAMES, &d);
}

static ObsVoice loop_at(const float at[3], float reach) {
  return loop_wide(at, reach, 0.0f);
}

/// Lifecycle

void obs_museum_sound_init(const ObsMuseumPlaces *places) {
  sound.seed.state = 0x6d757365u;
  sound.ready = obs_spatial_init();
  if (!sound.ready || !places)
    return;
  for (int i = 0; i < 3; ++i) {
    obs_foley_wind((ObsFoleySeed){17u + 31u * (uint32_t)i}, s_mono, LOOP_FRAMES);
    sound.breeze[i] = loop_wide(places->breeze[i], 7.0f, 0.85f);
  }
  obs_foley_crickets((ObsFoleySeed){5u}, s_mono, LOOP_FRAMES);
  sound.crickets = loop_at(places->crickets, 6.0f);
  obs_foley_flame((ObsFoleySeed){9u}, s_mono, LOOP_FRAMES);
  sound.flame = loop_at(places->flame, 1.2f);
  obs_foley_flame((ObsFoleySeed){23u}, s_mono, LOOP_FRAMES);
  sound.coals = loop_at(places->coals, 0.9f);
  obs_foley_room((ObsFoleySeed){3u}, s_mono, LOOP_FRAMES);
  sound.room = loop_at(NULL, 1.0f);
  sound.next_bird = 4.0f;
}

void obs_museum_sound_shutdown(void) {
  if (sound.ready)
    obs_spatial_shutdown();
  sound.ready = false;
  sound.hum = sound.music = sound.engine = 0;
}

/// Ambience

void obs_museum_sound_update(const ObsMuseumScene *s, float dt) {
  if (!sound.ready)
    return;
  const float *f = s->ears.forward;
  const float flat = fmaxf(hypotf(f[0], f[2]), 1.0e-3f);
  sound.right[0] = -f[2] / flat;
  sound.right[1] = f[0] / flat;
  /* Gusts swell and pass on their own, slower than a breath. */
  sound.eased_wind += (s->wind - sound.eased_wind) * (1.0f - expf(-0.8f * dt));
  const float w = sound.eased_wind;
  static const float pitch[3] = {0.9f, 1.0f, 1.13f};
  for (int i = 0; i < 3; ++i)
    obs_voice_set(sound.breeze[i], 0.25f + 1.9f * w * w,
                  pitch[i] * (0.82f + 0.45f * w));
  /* Dolbear's law: crickets count the degrees. */
  const float degrees = obs_spatial_air().temperature;
  const float haste = fminf(fmaxf((7.2f * degrees - 32.0f) / 112.0f, 0.35f), 1.8f);
  obs_voice_set(sound.crickets, 0.9f * s->night, 1.0f + 0.5f * (haste - 1.0f));
  obs_voice_set(sound.flame, 1.1f * s->flame, 1.0f);
  obs_voice_set(sound.coals, 0.8f * s->embers, 0.85f + 0.3f * s->embers);
  obs_voice_set(sound.room, 0.16f * (1.0f - s->outside), 1.0f);

  sound.next_bird -= dt * (1.0f - s->night);
  if (sound.next_bird <= 0.0f) {
    sound.next_bird = 3.0f + 9.0f * random01();
    const float around = random01() * 6.2831853f;
    const float away = 11.0f + 12.0f * random01();
    const float at[3] = {18.0f + away * cosf(around), 3.0f + 4.0f * random01(),
                         -10.0f + away * sinf(around)};
    emit(obs_foley_bird(&sound.seed, s_mono), at, 0.55f * (1.0f - s->night),
         6.0f, 0.5f);
  }
  obs_spatial_update(&s->ears, dt);
}

/// Events

void obs_museum_sound_character(const ObsCharacterEvent *e,
                                const ObsCharacterView *view,
                                const ObsGround *ground) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  /* Feet sit slightly to each side, so a walk sways between the ears. */
  const float side = e->type == OBS_CHARACTER_FOOTSTEP
                         ? (e->foot ? 0.11f : -0.11f) : 0.0f;
  float at[3] = {view->feet[0], view->feet[1] + 0.03f, view->feet[2]};
  at[0] += side * sound.right[0];
  at[2] += side * sound.right[1];
  uint32_t n = 0;
  switch (e->type) {
  case OBS_CHARACTER_FOOTSTEP:
    n = obs_foley_step(ground, &air, e->intensity, &sound.seed, s_mono);
    break;
  case OBS_CHARACTER_JUMP:
    n = obs_foley_jump(ground, &air, &sound.seed, s_mono);
    break;
  case OBS_CHARACTER_LAND:
    n = obs_foley_land(ground, &air, e->intensity, &sound.seed, s_mono);
    break;
  }
  emit(n, at, 0.85f, 1.7f, 0.8f);
}

void obs_museum_sound_hit(const ObsGround *struck, const ObsBody *striker,
                          float speed, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(obs_foley_hit(struck, striker, &air, speed, &sound.seed, s_mono), at, 0.9f,
       1.5f, 1.0f);
}

void obs_museum_sound_bar(const ObsMatter *matter, float hz, float force,
                          const float at[3]) {
  if (sound.ready)
    emit(obs_foley_bar(matter, hz, force, &sound.seed, s_mono), at, 0.8f, 2.2f,
         1.2f);
}

void obs_museum_sound_shatter(const ObsShatterEvent *e) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  const float violence = sqrtf(e->energy / fmaxf(e->toughness, 0.1f));
  emit(obs_foley_shatter(&e->whole, e->pieces, e->count, e->all, &air, violence,
                         &sound.seed, s_mono), e->at, 1.0f, 2.6f, 1.0f);
}

void obs_museum_sound_landings(const ObsBody *things, const float *speeds, uint32_t count,
                               const ObsGround *on, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(obs_foley_landings(things, speeds, count, on, &air, &sound.seed, s_mono), at, 0.85f,
       1.6f, 1.0f);
}

void obs_museum_sound_button(bool down, const float at[3]) {
  if (sound.ready)
    emit(obs_foley_button(down, &sound.seed, s_mono), at, 0.8f, 1.2f, 0.6f);
}

void obs_museum_sound_throw(float speed, float size) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(obs_foley_flight(speed, size, &air, &sound.seed, s_mono), NULL, 0.45f, 1.0f,
       0.2f);
}

void obs_museum_sound_swell(float hz) {
  if (sound.ready)
    emit(obs_foley_swell(hz, 2.2f, &sound.seed, s_mono), NULL, 0.30f, 1.0f, 0.8f);
}

void obs_museum_sound_hum(bool on, const float at[3]) {
  if (!sound.ready)
    return;
  if (!on) {
    if (sound.hum)
      obs_voice_stop(sound.hum);
    sound.hum = 0;
    return;
  }
  if (!sound.hum) {
    /* A slow arpeggio with bright onsets: easy for ears to locate. */
    static const float step[8] = {1.0f, 1.5f, 2.0f, 2.25f, 3.0f, 2.25f, 2.0f, 1.5f};
    for (uint32_t i = 0; i < LOOP_FRAMES; ++i) {
      const float t = (float)i / AUDIO_SAMPLE_RATE;
      const uint32_t n = (uint32_t)(t * 2.0f);
      const float local = t - (float)n * 0.5f;
      const float f = 220.0f * step[n % 8];
      const float body = expf(-7.0f * local) * (1.0f - expf(-400.0f * local));
      const float p = 6.2831853f * f * local;
      s_mono[i] = 0.22f * body *
                  (sinf(p) + 0.5f * sinf(2.0f * p) * expf(-9.0f * local) +
                   0.35f * sinf(5.4f * p) * expf(-22.0f * local));
    }
    ObsVoiceDesc d = {.loop = true, .gain = 1.0f, .reach = 1.6f, .reverb = 1.0f,
                      .position = {at[0], at[1], at[2]}};
    sound.hum = obs_voice_play(s_mono, LOOP_FRAMES, &d);
  }
  obs_voice_move(sound.hum, at);
}

static bool silence(bool on, ObsVoice *voice) {
  if (!on && *voice) {
    obs_voice_stop(*voice);
    *voice = 0;
  }
  return !on || !sound.ready;
}

void obs_museum_sound_music(bool on, const float at[3]) {
  if (silence(on, &sound.music) || sound.music)
    return;
  obs_foley_groove((ObsFoleySeed){41u}, s_mono, LOOP_FRAMES);
  sound.music = loop_at(at, 1.8f);
  obs_voice_set(sound.music, 0.9f, 1.0f);
}

void obs_museum_sound_engine(bool on, float rev, const float at[3]) {
  if (!on && rev > -0.95f && sound.engine) { /* coughing out */
    obs_voice_set(sound.engine, 1.0f + rev, fmaxf(1.0f + 0.6f * rev, 0.3f));
    return;
  }
  if (silence(on, &sound.engine))
    return;
  if (!sound.engine) {
    obs_foley_engine((ObsFoleySeed){77u}, s_mono, LOOP_FRAMES);
    sound.engine = loop_at(at, 2.6f);
  }
  const float r = fmaxf(rev, -0.3f);
  obs_voice_set(sound.engine, 0.75f + 0.5f * fmaxf(r, 0.0f), 1.0f + 0.95f * r);
}
