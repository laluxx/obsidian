/// heat — warmth creeping along a rod, and the light it gives when there is enough of it
#include "heat.h"
#include <math.h>

/// Matter

const ObsHeatMatter OBS_HEAT_COPPER = {390.0f, 8940.0f, 385.0f}, OBS_HEAT_IRON = {55.0f, 7870.0f, 520.0f},
                    OBS_HEAT_STAINLESS = {20.0f, 7900.0f, 500.0f}, OBS_HEAT_QUARTZ = {1.6f, 2200.0f, 900.0f};

/// The rod

#define N OBS_HEAT_CELLS
#define SIGMA 5.670374e-8f /* Stefan and Boltzmann */
#define DRAFT 9.0f         /* W/(m2 K) taken by still air */
#define FLAME 900.0f       /* W/(m2 K) given by a hard one */
#define BOILING 6000.0f    /* W/(m2 K) taken by water that boils on it */

void obs_heat_start(ObsHeatRod *rod, const ObsHeatMatter *matter, float length, float radius, float kelvin) {
    rod->matter = *matter;
    rod->length = length;
    rod->radius = radius;
    for (int i = 0; i < N; ++i)
        rod->kelvin[i] = kelvin;
}

static float cell_capacity(const ObsHeatRod *rod) {
    const float cell = rod->length / N;
    return rod->matter.density * rod->matter.capacity * 3.14159265f * rod->radius * rod->radius * cell;
}

/* Implicit in time, so a step can be no matter how long; what it shines away is
 * taken as linear around the temperature it has now. */
static void advance(ObsHeatRod *rod, float flame, float around, float film, float black, float seconds) {
    const float cell = rod->length / N, area = 3.14159265f * rod->radius * rod->radius;
    const float skin = 6.2831853f * rod->radius * cell, holds = cell_capacity(rod) / seconds;
    const float along = rod->matter.conductivity * area / cell;
    float right[N], upper[N];
    for (int i = 0; i < N; ++i) {
        const float t = rod->kelvin[i], shines = black * SIGMA * (t * t + around * around) * (t + around);
        const float loses = skin * (film + shines);
        const float fired = i < 2 && flame > 0.0f ? FLAME * skin : 0.0f;
        const float left = i ? along : 0.0f, next = i + 1 < N ? along : 0.0f;
        const float middle = holds + loses + fired + left + next;
        const float gets = holds * t + loses * around + fired * flame;
        const float pivot = middle - (i ? left * upper[i - 1] : 0.0f);
        upper[i] = next / pivot;
        right[i] = (gets + (i ? left * right[i - 1] : 0.0f)) / pivot;
    }
    for (int i = N - 1; i >= 0; --i)
        rod->kelvin[i] = right[i] + (i + 1 < N ? upper[i] * rod->kelvin[i + 1] : 0.0f);
}

void obs_heat_step(ObsHeatRod *rod, float flame, float air, float seconds) {
    if (seconds > 0.0f)
        advance(rod, flame, air, DRAFT, 0.85f, seconds);
}

float obs_heat_quench(ObsHeatRod *rod, float water, float seconds) {
    const float before = obs_heat_stored(rod, water);
    if (seconds > 0.0f)
        advance(rod, 0.0f, water, BOILING, 0.0f, seconds);
    return before - obs_heat_stored(rod, water);
}

float obs_heat_stored(const ObsHeatRod *rod, float air) {
    float sum = 0.0f;
    for (int i = 0; i < N; ++i)
        sum += rod->kelvin[i] - air;
    return sum * cell_capacity(rod);
}

/// Its light

float obs_heat_glow(float kelvin, float color[3]) {
    static const float metres[3] = {611e-9f, 549e-9f, 465e-9f};
    color[0] = 1.0f;
    color[1] = color[2] = 0.0f;
    if (kelvin < 750.0f)
        return 0.0f;
    float shines[3];
    for (int a = 0; a < 3; ++a) { /* Planck, without what cancels */
        const float x = 0.014387769f / metres[a];
        shines[a] = powf(611e-9f / metres[a], 5.0f) * expf(0.014387769f / 611e-9f / 1300.0f - x / kelvin);
    }
    const float most = fmaxf(shines[0], fmaxf(shines[1], shines[2]));
    for (int a = 0; a < 3; ++a)
        color[a] = shines[a] / most;
    return most;
}
