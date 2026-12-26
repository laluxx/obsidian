/// spray — water in the air: drops that fall as drops do, and the mist they leave
#pragma once
#include <stdint.h>

#define OBS_SPRAY_MOST 6144u

/* As the shader reads it. A drop has its radius in metres; mist, which hangs
 * about and grows, has a negative one. */
typedef struct {
    float at[3], size;
    float speed[3], age;
} ObsDrop;

/* Owner thread; nothing is allocated. When the air is full, new ones are lost. */
void obs_spray_drop(const float at[3], const float speed[3], float radius);
void obs_spray_mist(const float at[3], const float speed[3], float radius);
/* Rain: falls at its own speed until it meets the ground `floor` metres high,
 * made of `on`, unless there is water in between. */
void obs_spray_rain(const float at[3], const float speed[3], float radius, float floor, int on);
/* What a body of `radius` throws up when it goes in at `speed`: a crown, then
 * the jet that fills the hole behind it. */
void obs_spray_crown(const float at[3], float radius, float speed);
/* Where water lies under a point, -INFINITY for nowhere; and what fell on it,
 * or on the ground: then `on` is what rain was told, else -1. */
typedef float (*ObsSpraySurface)(const float at[3]);
typedef void (*ObsSprayLanded)(const ObsDrop *drop, int on);
void obs_spray_step(float seconds, const float wind[2], ObsSpraySurface surface,
                    ObsSprayLanded landed);
const ObsDrop *obs_spray_drops(uint32_t *count);
void obs_spray_clear(void);
