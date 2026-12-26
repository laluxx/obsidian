/// fluid — tanks of real liquid: water, honey, lava and mercury, on the GPU
#pragma once
#include "context.h"

/// Tanks

#define OBS_FLUID_TANKS 4
#define OBS_FLUID_CELL 0.03f /* metres */
/* The box itself, with a cell of wall all round. Agrees with fluid_common.glsl. */
#define OBS_FLUID_SIZE ((const float[3]){64 * 0.03f, 36 * 0.03f, 16 * 0.03f})

typedef enum { OBS_FLUID_WATER, OBS_FLUID_HONEY, OBS_FLUID_LAVA, OBS_FLUID_MERCURY } ObsFluidKind;
typedef struct {
  float at[3];      /* lowest corner */
  bool lit_north;   /* side of its lit wall: towards +z, or else -z */
  ObsFluidKind kind;
  float fill;       /* 0..0.45 of the box */
  float viscosity;  /* kinematic, m2/s: water 1e-6 */
  float density;    /* kg/m3 */
  float gravity[3]; /* m/s2; tilt it and the liquid thinks the tank tilts */
  float absorb[3], scatter[3], panel[3]; /* 1/m; colour of its body; light behind */
  float pour;       /* 0..1: how hard a pump feeds the spout */
  float unlit;      /* 0 the light behind is on .. 1 it is off */
} ObsFluidTank;

/* The look may be changed at any time; `fill` counts from the next reset. */
int obs_fluid_open(const ObsFluidTank *tank); /* -1 when all are taken */
ObsFluidTank *obs_fluid_tank(int id);
ObsFluidTank *obs_fluid_tank_near(const float point[3]); /* NULL without any */
/* How bright the lamps of the room are that shows in the glass, 0..1. */
void obs_fluid_set_room(float light);
void obs_fluid_reset(int id); /* a dam at one end, breaking now */
void obs_fluid_close(void);

/* Lets a ball fall in; what it weighs against the liquid decides the rest. */
void obs_fluid_drop(int id, float radius, float density);
/* Its place in the box, in metres; false when there is none. `entered` is the
 * speed at which it broke the surface since the last call, else 0. */
bool obs_fluid_ball(int id, float at[3], float *entered);
/* How fast the liquid moves on average, m/s. */
float obs_fluid_speed(int id);
/* What share of the box it fills, to be compared with `fill`. */
float obs_fluid_level(int id);

/* Once a frame. Tanks further than a room away stand still, at no cost. */
void obs_fluid_advance(float seconds, const float eye[3]);

/// A ball in a liquid, on its own for tests

typedef struct { float at[3], speed[3]; } ObsFluidBall;
/* `sunk` is the share of it in the liquid, which itself moves at `flow`. */
void obs_fluid_ball_step(ObsFluidBall *ball, float radius, float density,
                         const ObsFluidTank *tank, float sunk, const float flow[3], float seconds);
/* The share of it below a surface `above` metres higher than its middle. */
float obs_fluid_ball_sunk(float radius, float above);

/// Renderer hooks: water.c lends its copy of the scene

void obs_fluid_pipeline_create(VulkanContext *ctx, VkDescriptorSetLayout scene_set);
void obs_fluid_pipeline_destroy(VulkanContext *ctx);
/* A bit for each tank that is behind a wall: neither moved nor drawn. */
void obs_fluid_set_hidden(uint32_t which);
bool obs_fluid_visible(void);
void obs_fluid_simulate(VulkanContext *ctx, VkCommandBuffer cmd); /* outside rendering */
void obs_fluid_draw(VulkanContext *ctx, VkCommandBuffer cmd, const VkDescriptorSet sets[3],
                    const float viewport[4], const float target[2]);
void obs_fluid_shutdown(VulkanContext *ctx);
