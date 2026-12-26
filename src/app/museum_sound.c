/// museum_sound — what the museum sounds like
#include "museum_sound.h"
#include "audio.h"
#include "foley.h"

#include <math.h>
#include <string.h>
#include <stddef.h>

#define LOOP_FRAMES (AUDIO_SAMPLE_RATE * 8)

static struct {
  bool ready;
  ObsFoleySeed seed;
  ObsVoice breeze[3], crickets, room, flame, coals, hum, music, engine, plate;
  ObsVoice hearth, shore, night;       /* loops */
  struct { ObsAirStream stream; ObsVoice voice; } airs[2], leak;
  float shore_level, night_level, tape_gain, tape_speed;
  float bus[OBS_BUS_COUNT];
  float eased_wind, hush, ears[3];
  float right[2]; /* of the listener, on the ground */
  float breeze_home[3][3];
  struct { ObsStream stream; ObsVoice voice; } flows[OBS_MUSEUM_FLOWS];
  struct { ObsRain drops; ObsVoice voice; } rains[OBS_MUSEUM_RAINS];
} sound = {.tape_gain = 0.9f, .tape_speed = 1.0f, .bus = {1, 1, 1, 1, 1, 1, 1}};

/* Owner thread only, so one buffer serves every sound. */
static float s_mono[LOOP_FRAMES > OBS_FOLEY_FRAMES ? LOOP_FRAMES
                                                   : OBS_FOLEY_FRAMES];

static float random01(void) {
  sound.seed.state = sound.seed.state * 1664525u + 1013904223u;
  return (float)(sound.seed.state >> 8) / 16777216.0f;
}

/* What goes on anyway, as far as the walls let it through. */
static float from_outside(ObsMuseumBus bus) { return sound.bus[bus] * (1.0f - sound.hush); }

/* Reverberation knows nothing of the walls in between: from `near` on a sound
 * that never stops is let go, and at `far` it is gone. */
static float carries(const float at[3], float near, float far) {
  const float d = hypotf(at[0] - sound.ears[0], at[2] - sound.ears[2]);
  const float t = fminf(fmaxf((far - d) / (far - near), 0.0f), 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

static void emit(ObsMuseumBus bus, uint32_t frames, const float at[3], float gain, float reach,
                 float reverb) {
  if (!frames || sound.bus[bus] <= 0.0f)
    return;
  /* Behind good walls only what is close is heard at all. */
  const float kept = !at || hypotf(hypotf(at[0] - sound.ears[0], at[2] - sound.ears[2]), at[1] - sound.ears[1]) < 5.0f
                         ? 1.0f : 1.0f - sound.hush;
  ObsVoiceDesc d = {.gain = gain * sound.bus[bus] * kept, .reach = reach, .reverb = reverb};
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
    memcpy(sound.breeze_home[i], places->breeze[i], sizeof(sound.breeze_home[i])),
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
}

void obs_museum_sound_shutdown(void) {
  if (sound.ready)
    obs_spatial_shutdown(); /* the flows are ours again */
  for (int i = 0; i < OBS_MUSEUM_FLOWS; ++i)
    sound.flows[i].voice = 0;
  for (int i = 0; i < OBS_MUSEUM_RAINS; ++i)
    sound.rains[i].voice = 0;
  sound.airs[0].voice = sound.airs[1].voice = sound.leak.voice = 0;
  sound.hearth = sound.shore = sound.night = 0;
  sound.shore_level = sound.night_level = 0.0f;
  sound.ready = false;
  sound.hum = sound.music = sound.engine = sound.plate = 0;
}

/// Ambience

void obs_museum_sound_update(const ObsMuseumScene *s, float dt) {
  if (!sound.ready)
    return;
  const float *f = s->ears.forward;
  const float flat = fmaxf(hypotf(f[0], f[2]), 1.0e-3f);
  memcpy(sound.ears, s->ears.position, sizeof(sound.ears));
  sound.right[0] = -f[2] / flat;
  sound.right[1] = f[0] / flat;
  /* Gusts swell and pass on their own, slower than a breath. */
  sound.eased_wind += (s->wind - sound.eased_wind) * (1.0f - expf(-0.8f * dt));
  const float w = sound.eased_wind;
  static const float pitch[3] = {0.9f, 1.0f, 1.13f};
  for (int i = 0; i < 3; ++i)
    obs_voice_set(sound.breeze[i], (0.25f + 1.9f * w * w) * (s->elsewhere ? s->outside : 1.0f) * from_outside(OBS_BUS_WEATHER),
                  pitch[i] * (0.82f + 0.45f * w));
  for (int i = 0; i < 3; ++i) {
    const float turn = 2.0943951f * (float)i;
    const float at[3] = {s->ears.position[0] + 9.0f * cosf(turn), s->ears.position[1] + 2.0f,
                         s->ears.position[2] + 9.0f * sinf(turn)};
    obs_voice_move(sound.breeze[i], s->elsewhere ? at : sound.breeze_home[i]);
  }
  /* Dolbear's law: crickets count the degrees. */
  const float degrees = obs_spatial_air().temperature;
  const float haste = fminf(fmaxf((7.2f * degrees - 32.0f) / 112.0f, 0.35f), 1.8f);
  obs_voice_set(sound.crickets, 0.9f * s->night * sound.bus[OBS_BUS_LIFE], 1.0f + 0.5f * (haste - 1.0f));
  obs_voice_set(sound.flame, 1.1f * s->flame * sound.bus[OBS_BUS_THINGS], 1.0f);
  obs_voice_set(sound.coals, 0.8f * s->embers * sound.bus[OBS_BUS_THINGS], 0.85f + 0.3f * s->embers);
  obs_voice_set(sound.room, (0.16f + 0.55f * s->hum) * (1.0f - s->outside) * from_outside(OBS_BUS_ROOMS), 1.0f - 0.35f * s->hum);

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
  if (e->type == OBS_CHARACTER_TREAD) { /* what crunches is what was trodden on */
    ObsBody bits[4];
    float speeds[4];
    const float side_of = cbrtf(fmaxf(e->mass, 0.004f) / 2500.0f);
    for (int i = 0; i < 4; ++i) {
      const float part_of = 0.25f + 0.5f * random01();
      bits[i] = obs_ground_body(e->surface);
      bits[i].size[0] = bits[i].size[1] = part_of * fminf(side_of, 0.09f) * 1.4f;
      bits[i].size[2] = 0.004f;
      bits[i].wall = 0.0f;
      bits[i].damping = 60.0f + 90.0f * random01(); /* a shoe lies on them */
      speeds[i] = 0.35f + 0.6f * random01();
    }
    emit(OBS_BUS_STEPS, obs_foley_landings(bits, speeds, 4, ground, &air, &sound.seed, s_mono), e->at, 0.55f, 1.2f, 0.8f);
    return;
  }
  switch (e->type) {
  case OBS_CHARACTER_TREAD: break;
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
  emit(OBS_BUS_STEPS, n, at, 0.85f, 1.7f, 0.8f);
}

void obs_museum_sound_hit(const ObsGround *struck, const ObsBody *striker,
                          float speed, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(OBS_BUS_THINGS, obs_foley_hit(struck, striker, &air, speed, &sound.seed, s_mono), at, 0.9f,
       1.5f, 1.0f);
}

void obs_museum_sound_bar(const ObsMatter *matter, float hz, float force,
                          const float at[3]) {
  if (sound.ready)
    emit(OBS_BUS_MUSIC, obs_foley_bar(matter, hz, force, &sound.seed, s_mono), at, 0.8f, 2.2f,
         1.2f);
}

void obs_museum_sound_chime(const ObsMatter *matter, float hz, float level, const float at[3]) {
  if (sound.ready && level > 0.002f)
    emit(OBS_BUS_MUSIC, obs_foley_bar(matter, hz, 0.05f, &sound.seed, s_mono), at, level, 2.0f, 1.0f);
}

void obs_museum_sound_shatter(const ObsShatterEvent *e) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  const float violence = sqrtf(e->energy / fmaxf(e->toughness, 0.1f));
  emit(OBS_BUS_THINGS, obs_foley_shatter(&e->whole, e->pieces, e->count, e->all, &air, violence,
                         &sound.seed, s_mono), e->at, 1.0f, 2.6f, 1.0f);
}

void obs_museum_sound_landings(const ObsBody *things, const float *speeds, uint32_t count,
                               const ObsGround *on, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(OBS_BUS_THINGS, obs_foley_landings(things, speeds, count, on, &air, &sound.seed, s_mono), at, 0.85f,
       1.6f, 1.0f);
}

void obs_museum_sound_plunge(float radius, float density, float speed, const float at[3]) {
  obs_museum_sound_plunge_in(&OBS_LIQUID_WATER, radius, density, speed, at);
}

void obs_museum_sound_plunge_in(const ObsLiquid *liquid, float radius, float density,
                                float speed, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  const float gain = fminf(0.35f + 0.8f * sqrtf(radius) + 0.05f * speed, 1.2f);
  emit(OBS_BUS_WATER, obs_liquid_plunge(liquid, &air, radius, density, speed, &sound.seed, s_mono),
       at, gain, 1.6f + 3.0f * radius, 0.9f);
}

void obs_museum_sound_drop(float radius, float speed, const float at[3]) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(OBS_BUS_WATER, obs_liquid_drop(&OBS_LIQUID_WATER, &air, radius, speed, &sound.seed, s_mono), at, 0.6f,
       1.0f, 1.2f);
}

void obs_museum_sound_flow(int slot, const ObsFlow *flow, const float at[3], float wide) {
  obs_museum_sound_flow_of(slot, &OBS_LIQUID_WATER, flow, at, wide);
}

void obs_museum_sound_flow_of(int slot, const ObsLiquid *liquid, const ObsFlow *flow,
                              const float at[3], float wide) {
  if (!sound.ready || slot < 0 || slot >= OBS_MUSEUM_FLOWS)
    return;
  if (!sound.flows[slot].voice || !obs_voice_playing(sound.flows[slot].voice)) {
    if (!flow || flow->level <= 0.0f)
      return;
    obs_stream_start(&sound.flows[slot].stream, liquid, 101u + 13u * (uint32_t)slot);
    const ObsVoiceDesc d = {.gain = 1.0f, .reach = 1.6f + 2.5f * wide, .reverb = 0.7f,
                            .spread = wide, .position = {at[0], at[1], at[2]}};
    sound.flows[slot].voice =
        obs_voice_stream(obs_stream_fill, &sound.flows[slot].stream, &d);
  }
  obs_stream_set(&sound.flows[slot].stream, flow ? flow : &(ObsFlow){0});
  obs_voice_move(sound.flows[slot].voice, at);
  obs_voice_set(sound.flows[slot].voice, from_outside(OBS_BUS_WATER), 1.0f);
}

void obs_museum_sound_rain(int slot, const ObsRainDrop *drop, const float at[3]) {
  if (!sound.ready || slot < 0 || slot >= OBS_MUSEUM_RAINS)
    return;
  ObsVoice *voice = &sound.rains[slot].voice;
  if (!drop) {
    if (*voice)
      obs_voice_end(*voice);
    *voice = 0;
    return;
  }
  if (!*voice || !obs_voice_playing(*voice)) {
    if (*voice)
      obs_voice_end(*voice);
    obs_rain_start(&sound.rains[slot].drops, 71u + 17u * (uint32_t)slot);
    const ObsVoiceDesc d = {.gain = 1.0f, .reach = 3.0f, .reverb = 0.35f, .spread = 0.35f,
                            .position = {at[0], at[1], at[2]}};
    *voice = obs_voice_stream(obs_rain_fill, &sound.rains[slot].drops, &d);
  }
  (void)obs_rain_land(&sound.rains[slot].drops, drop);
  obs_voice_move(*voice, at);
  obs_voice_set(*voice, from_outside(OBS_BUS_WEATHER), 1.0f);
}

void obs_museum_sound_immersed(float amount) { obs_spatial_set_immersed(amount); }

void obs_museum_sound_button(bool down, const float at[3]) {
  if (sound.ready)
    emit(OBS_BUS_THINGS, obs_foley_button(down, &sound.seed, s_mono), at, 0.8f, 1.2f, 0.6f);
}

void obs_museum_sound_switch(bool on, bool tube, const float at[3]) {
  if (!sound.ready)
    return;
  emit(OBS_BUS_THINGS, obs_foley_button(on, &sound.seed, s_mono), at, 1.0f, 2.0f, 0.7f);
  if (!on || !tube)
    return;
  /* It pings each time the starter opens, then hums for a moment. */
  static const float tries[3] = {0.06f, 0.22f, 0.52f};
  const uint32_t frames = AUDIO_SAMPLE_RATE;
  memset(s_mono, 0, frames * sizeof(float));
  for (int k = 0; k < 3; ++k)
    for (uint32_t i = (uint32_t)(tries[k] * AUDIO_SAMPLE_RATE), j = 0; i < frames; ++i, ++j) {
      const float t = (float)j / AUDIO_SAMPLE_RATE, ring = expf(-t * 70.0f) * (1.0f - expf(-t * 4000.0f));
      s_mono[i] += ring * (0.16f * sinf(6.2831853f * 2140.0f * t) + 0.10f * sinf(6.2831853f * 3390.0f * t));
      if (k == 2)
        s_mono[i] += 0.035f * expf(-t * 6.0f) * sinf(6.2831853f * 100.0f * t);
    }
  emit(OBS_BUS_THINGS, frames, at, 0.8f, 1.6f, 0.8f);
}

void obs_museum_sound_throw(float speed, float size) {
  if (!sound.ready)
    return;
  const ObsAir air = obs_spatial_air();
  emit(OBS_BUS_THINGS, obs_foley_flight(speed, size, &air, &sound.seed, s_mono), NULL, 0.45f, 1.0f,
       0.2f);
}

/// The place itself

void obs_museum_sound_hush(float how, float dt) {
  sound.hush += (how - sound.hush) * (1.0f - expf(-1.6f * dt));
  if (sound.hush > 0.999f)
    sound.hush = 1.0f;
}
void obs_museum_sound_set_bus(ObsMuseumBus bus, float gain) {
  if (bus < OBS_BUS_COUNT)
    sound.bus[bus] = fminf(fmaxf(gain, 0.0f), 2.0f);
}
float obs_museum_sound_bus(ObsMuseumBus bus) { return bus < OBS_BUS_COUNT ? sound.bus[bus] : 0.0f; }

static void breathe(ObsAirStream *stream, ObsVoice *voice, uint32_t seed, float reach, float spread, float reverb,
                    const ObsAirTone *tone, const float at[3]) {
  if (!*voice || !obs_voice_playing(*voice)) {
    if (!tone)
      return;
    obs_air_start(stream, seed);
    const ObsVoiceDesc d = {.loop = true, .gain = 1.0f, .reach = reach, .spread = spread, .reverb = reverb,
                            .position = {at[0], at[1], at[2]}};
    *voice = obs_voice_stream(obs_air_fill, stream, &d);
  }
  obs_air_set(stream, tone);
  obs_voice_move(*voice, at);
  obs_voice_set(*voice, sound.bus[OBS_BUS_ROOMS], 1.0f);
}

void obs_museum_sound_tone(const ObsAirTone *tone, const float ears[3]) {
  if (!sound.ready)
    return;
  for (int i = 0; i < 2; ++i) { /* one to each side, and no two alike */
    const float side = i ? 3.0f : -3.0f;
    const float at[3] = {ears[0] + side * sound.right[0], ears[1] + 0.6f, ears[2] + side * sound.right[1]};
    breathe(&sound.airs[i].stream, &sound.airs[i].voice, 211u + 7u * (uint32_t)i, 6.0f, 0.9f, -1.0f, tone, at);
  }
}

void obs_museum_sound_leak(const ObsAirTone *tone, const float at[3]) {
  if (sound.ready)
    breathe(&sound.leak.stream, &sound.leak.voice, 97u, 2.6f, 0.2f, 0.6f, tone, at);
}

static void lend(ObsVoice *voice, float *level, float want, float gain, const float ears[3], bool shore) {
  *level += (want - *level) * 0.012f;
  if (*level < 0.004f && want <= 0.0f) {
    if (*voice)
      obs_voice_stop(*voice);
    *voice = 0;
    *level = 0.0f;
    return;
  }
  const float at[3] = {ears[0] + (shore ? -7.0f : 5.0f), ears[1], ears[2] + (shore ? 3.0f : -4.0f)};
  if (!*voice) {
    if (shore)
      obs_foley_shore((ObsFoleySeed){51u}, s_mono, LOOP_FRAMES);
    else
      obs_foley_crickets((ObsFoleySeed){15u}, s_mono, LOOP_FRAMES);
    *voice = loop_wide(at, 6.0f, shore ? 0.85f : 0.4f);
  }
  obs_voice_move(*voice, at);
  obs_voice_set(*voice, gain * *level, 1.0f);
}

void obs_museum_sound_borrowed(float shore, float crickets, const float ears[3]) {
  if (!sound.ready)
    return;
  lend(&sound.shore, &sound.shore_level, shore, 1.6f * sound.bus[OBS_BUS_WATER], ears, true);
  lend(&sound.night, &sound.night_level, crickets, 0.8f * sound.bus[OBS_BUS_LIFE], ears, false);
}

void obs_museum_sound_call(ObsMuseumCall call, float hz, float gain, const float at[3]) {
  if (!sound.ready)
    return;
  /* How far each carries before it fades, and how much of the room answers. */
  static const struct { float reach, reverb; ObsMuseumBus bus; } as[] = {
      [OBS_CALL_BIRD] = {6.0f, 0.5f, OBS_BUS_LIFE},      [OBS_CALL_OWL] = {11.0f, 0.9f, OBS_BUS_LIFE},
      [OBS_CALL_GULL] = {13.0f, 0.5f, OBS_BUS_LIFE},     [OBS_CALL_BELL] = {15.0f, 1.0f, OBS_BUS_MUSIC},
      [OBS_CALL_GROAN] = {7.0f, 1.6f, OBS_BUS_ROOMS},    [OBS_CALL_CREAK] = {2.4f, 0.8f, OBS_BUS_ROOMS},
      [OBS_CALL_THUNDER] = {55.0f, 0.6f, OBS_BUS_WEATHER}, [OBS_CALL_SHIMMER] = {4.0f, 1.8f, OBS_BUS_ROOMS},
      [OBS_CALL_DROP] = {1.4f, 1.8f, OBS_BUS_WATER},     [OBS_CALL_TAP] = {4.0f, 1.5f, OBS_BUS_ROOMS},
      [OBS_CALL_STRING] = {4.0f, 1.8f, OBS_BUS_MUSIC}};
  const ObsAir air = obs_spatial_air();
  const ObsMatter metal = obs_foley_ground(OBS_SURFACE_METAL).body.matter;
  uint32_t n = 0;
  switch (call) {
  case OBS_CALL_BIRD: n = obs_foley_bird(&sound.seed, s_mono); break;
  case OBS_CALL_OWL: n = obs_foley_owl(&sound.seed, s_mono); break;
  case OBS_CALL_GULL: n = obs_foley_gull(&sound.seed, s_mono); break;
  case OBS_CALL_BELL: n = obs_foley_bell(hz, &sound.seed, s_mono); break;
  case OBS_CALL_GROAN: n = obs_foley_groan(hz, &sound.seed, s_mono); break;
  case OBS_CALL_CREAK: n = obs_foley_creak(&sound.seed, s_mono); break;
  case OBS_CALL_THUNDER: n = obs_foley_thunder(hz > 0.0f ? fminf(hz, 1.0f) : 0.15f + 0.5f * random01(), &sound.seed, s_mono); break;
  case OBS_CALL_SHIMMER: n = obs_foley_shimmer(hz, &sound.seed, s_mono); break;
  case OBS_CALL_DROP: n = obs_liquid_drop(&OBS_LIQUID_WATER, &air, 0.0016f + 0.0016f * random01(), 3.0f + 3.0f * random01(), &sound.seed, s_mono); break;
  case OBS_CALL_TAP: n = obs_foley_bar(&metal, 240.0f + 700.0f * random01() * random01(), 0.10f + 0.12f * random01(), &sound.seed, s_mono); break;
  case OBS_CALL_STRING: n = obs_foley_string(hz, 0.25f, &sound.seed, s_mono); break;
  }
  /* Far or near, bright room or dull one: it stays in the background. Only
   * thunder may be more than that. */
  float peak = 0.0f, far = 0.0f;
  for (uint32_t i = 0; i < n; ++i)
    peak = fmaxf(peak, fabsf(s_mono[i]));
  for (int a = 0; a < 3; ++a)
    far += (at[a] - sound.ears[a]) * (at[a] - sound.ears[a]);
  const float carried = as[call].reach / fmaxf(sqrtf(far), as[call].reach);
  const float heard = peak * gain * fmaxf(carried, 0.6f * as[call].reverb * sqrtf(carried));
  /* What rings long gathers in the room. */
  const float most = call == OBS_CALL_THUNDER ? 0.45f : call == OBS_CALL_GROAN ? 0.028f : call == OBS_CALL_TAP || call == OBS_CALL_DROP ? 0.05f : 0.10f;
  emit(as[call].bus, n, at, heard > most ? gain * most / heard : gain, as[call].reach, as[call].reverb);
}

void obs_museum_sound_passage(const float *hz, uint32_t count) {
  if (sound.ready)
    emit(OBS_BUS_MUSIC, obs_foley_passage(hz, count, &sound.seed, s_mono), NULL, 0.42f, 1.0f, 0.9f);
}

void obs_museum_sound_notch(float value, const float at[3]) {
  if (!sound.ready)
    return;
  /* A small spring over a tooth, a little higher the further it is turned. */
  const uint32_t n = AUDIO_SAMPLE_RATE / 50;
  for (uint32_t i = 0; i < n; ++i) {
    const float t = (float)i / AUDIO_SAMPLE_RATE;
    s_mono[i] = 0.30f * expf(-t * 520.0f) * sinf(6.2831853f * (1500.0f + 900.0f * value) * t) +
                0.16f * expf(-t * 210.0f) * sinf(6.2831853f * 340.0f * t);
  }
  emit(OBS_BUS_THINGS, n, at, 0.35f, 1.0f, 0.3f);
}

void obs_museum_sound_tape(float gain, float speed) {
  sound.tape_gain = gain;
  sound.tape_speed = speed;
  if (sound.ready && sound.music)
    obs_voice_set(sound.music, gain * sound.bus[OBS_BUS_MUSIC], speed);
}

void obs_museum_sound_hearth(float level, const float at[3]) {
  if (!sound.ready)
    return;
  if (!sound.hearth && level > 0.0f) {
    obs_foley_flame((ObsFoleySeed){31u}, s_mono, LOOP_FRAMES);
    sound.hearth = loop_at(at, 1.6f);
  }
  if (sound.hearth)
    obs_voice_set(sound.hearth, 1.2f * level * sound.bus[OBS_BUS_THINGS], 0.92f);
}

void obs_museum_sound_tick(bool tock, const float at[3]) {
  if (sound.ready)
    emit(OBS_BUS_THINGS, obs_foley_tick(tock, &sound.seed, s_mono), at, 0.22f, 1.3f, 0.7f);
}

void obs_museum_sound_string(float hz, float force, const float at[3]) {
  if (sound.ready)
    emit(OBS_BUS_MUSIC, obs_foley_string(hz, force, &sound.seed, s_mono), at, 0.75f, 2.4f, 1.3f);
}
void obs_museum_sound_pipe(float hz, float seconds, float force, const float at[3]) {
  if (sound.ready)
    emit(OBS_BUS_MUSIC, obs_foley_pipe(hz, seconds, &sound.seed, s_mono), at, 0.55f * force, 3.0f, 1.5f);
}
void obs_museum_sound_swell(float hz) {
  if (sound.ready)
    emit(OBS_BUS_MUSIC, obs_foley_swell(hz, 2.2f, &sound.seed, s_mono), NULL, 0.30f, 1.0f, 0.8f);
}

#define PLATE_HZ 440.0f
void obs_museum_sound_plate(float level, float hz, const float at[3]) {
  if (!sound.ready || (!sound.plate && level < 0.01f))
    return;
  if (level < 0.004f) {
    obs_voice_stop(sound.plate);
    sound.plate = 0;
    return;
  }
  if (!sound.plate) {
    /* Nearly a sine: a bow adds a little rasp, and a slow beat of two modes that
     * are almost the same. Whole numbers of periods, so that it loops. */
    const float whole = floorf(PLATE_HZ * (float)LOOP_FRAMES / AUDIO_SAMPLE_RATE);
    for (uint32_t i = 0; i < LOOP_FRAMES; ++i) {
      const float p = 6.2831853f * (float)i / (float)LOOP_FRAMES, a = fmodf(whole * (float)i / (float)LOOP_FRAMES, 1.0f) * 6.2831853f;
      s_mono[i] = 0.16f * (0.86f + 0.14f * sinf(5.0f * p)) * (sinf(a) + 0.16f * sinf(2.0f * a + 1.0f) + 0.09f * sinf(3.0f * a) + 0.03f * sinf(5.0f * a + p));
    }
    ObsVoiceDesc d = {.loop = true, .gain = 0.0f, .reach = 1.8f, .reverb = 1.0f, .position = {at[0], at[1], at[2]}};
    sound.plate = obs_voice_play(s_mono, LOOP_FRAMES, &d);
  }
  /* Ears are less taken by what is low. */
  const float even = fminf(powf(420.0f / fmaxf(hz, 40.0f), 0.35f), 2.0f);
  obs_voice_set(sound.plate, level * even * sound.bus[OBS_BUS_MUSIC] * carries(at, 12.0f, 32.0f), hz / PLATE_HZ);
}

void obs_museum_sound_quench(float heat, const float at[3]) {
  if (sound.ready && heat > 0.02f)
    emit(OBS_BUS_THINGS, obs_foley_quench(heat, &sound.seed, s_mono), at, 0.9f, 2.0f, 1.0f);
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
  obs_voice_set(sound.hum, sound.bus[OBS_BUS_MUSIC] * carries(at, 9.0f, 24.0f), 1.0f);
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
  obs_museum_sound_tape(sound.tape_gain, sound.tape_speed);
}

void obs_museum_sound_engine(bool on, float rev, const float at[3]) {
  if (!on && rev > -0.95f && sound.engine) { /* coughing out */
    obs_voice_set(sound.engine, (1.0f + rev) * sound.bus[OBS_BUS_THINGS], fmaxf(1.0f + 0.6f * rev, 0.3f));
    return;
  }
  if (silence(on, &sound.engine))
    return;
  if (!sound.engine) {
    obs_foley_engine((ObsFoleySeed){77u}, s_mono, LOOP_FRAMES);
    sound.engine = loop_at(at, 2.6f);
  }
  const float r = fmaxf(rev, -0.3f);
  obs_voice_set(sound.engine, (0.75f + 0.5f * fmaxf(r, 0.0f)) * sound.bus[OBS_BUS_THINGS] * carries(at, 16.0f, 48.0f), 1.0f + 0.95f * r);
}
