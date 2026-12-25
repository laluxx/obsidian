/// acoustics — how things sound, worked out from how they look and the air
#pragma once
#include "surface.h"
#include <stdint.h>

/// Matter

/* What a renderer knows about a material. */
typedef struct {
    float color[3];     /* linear; for metals this tells gold from steel */
    float metallic, roughness, transmission, ior;
} ObsPbr;

typedef struct {
    float density;      /* kg/m3 */
    float young;        /* stiffness, Pa */
    float loss;         /* share of energy lost per radian; low values ring */
    float grit;         /* 0 polished .. 1 coarse: how much it scratches */
    float crack;        /* J for each m2 of a thing that has to break */
} ObsMatter;

/* The hint settles what light cannot: painted steel and painted wood look the
 * same. Metal and clear materials override it, and OBS_SURFACE_COUNT is none. */
ObsMatter obs_matter_from_pbr(const ObsPbr *pbr, ObsSurface hint);
/* Waves along a rod of it, m/s. */
float obs_matter_speed(const ObsMatter *matter);

/// Bodies

typedef struct {
    ObsMatter matter;
    float size[3];      /* metres, in any order */
    float wall;         /* thickness of its shell; 0 when solid */
    float damping;      /* 1/s taken by whatever holds it; 0 hangs free */
} ObsBody;

typedef struct { float hz, decay, level; } ObsMode;
#define OBS_BODY_MODES 12

typedef struct ObsAir ObsAir;
/* Resonances from low to high: bars, plates, shells and lumps are told apart by
 * their proportions. Levels squared add up to 1. Returns how many. */
uint32_t obs_body_modes(const ObsBody *body, const ObsAir *air,
                        ObsMode modes[OBS_BODY_MODES]);
float obs_body_mass(const ObsBody *body);
/* Energy of a blow that breaks it, J. */
float obs_body_toughness(const ObsBody *body);
/* Weight it bears, N, when a blow of `toughness` breaks it. Thin things bend, so
 * they take far less than lumps, which have to be crushed. */
float obs_body_strength(const ObsBody *body, float toughness);
/* Seconds two bodies touch when they meet at a speed (Hertz). */
float obs_contact_time(const ObsBody *a, const ObsBody *b, float speed);
/* A typical floor of each kind. */
ObsBody obs_ground_body(ObsSurface surface);

/// Air

struct ObsAir {
    float temperature;  /* Celsius */
    float humidity;     /* 0..1 */
    float pressure;     /* kPa */
};
#define OBS_AIR_DEFAULT ((ObsAir){.temperature = 20.0f, .humidity = 0.5f, .pressure = 101.325f})

float obs_air_speed(const ObsAir *air);    /* of sound, m/s */
float obs_air_density(const ObsAir *air);  /* kg/m3 */
/* What a pure tone loses on its way, dB per metre (ISO 9613-1). */
float obs_air_absorption(const ObsAir *air, float hz);
/* Frequency that has lost 3 dB after so many metres; at most 20 kHz. */
float obs_air_cutoff(const ObsAir *air, float metres);
