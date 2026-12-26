/// heat — warmth creeping along a rod, and the light it gives when there is enough of it
#pragma once
#include <stdint.h>

/// Public interface

typedef struct {
    float conductivity; /* W/(m K) */
    float density;      /* kg/m3 */
    float capacity;     /* J/(kg K) */
} ObsHeatMatter;
extern const ObsHeatMatter OBS_HEAT_COPPER, OBS_HEAT_IRON, OBS_HEAT_STAINLESS, OBS_HEAT_QUARTZ;

#define OBS_HEAT_CELLS 24
typedef struct {
    ObsHeatMatter matter;
    float length, radius;          /* m */
    float kelvin[OBS_HEAT_CELLS];  /* from the end in the fire to the other */
} ObsHeatRod;

void obs_heat_start(ObsHeatRod *rod, const ObsHeatMatter *matter, float length, float radius, float kelvin);
/* One end stands in a flame of so many kelvin, or in none (0); all of it loses
 * warmth to air and by shining. Stable however long `seconds` is. */
void obs_heat_step(ObsHeatRod *rod, float flame, float air, float seconds);
/* Under water for so long; returns the joules that boil some of it away. */
float obs_heat_quench(ObsHeatRod *rod, float water, float seconds);
/* All it holds over `air`, J. */
float obs_heat_stored(const ObsHeatRod *rod, float air);
/* What a black thing of that temperature shines with, against one of 1300 K:
 * its colour with the largest part at 1, and how much. Nothing below 750 K. */
float obs_heat_glow(float kelvin, float color[3]);
