/// pool — a basin of real water: waves, floating things, foam and splashes
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The surface is a sum of the basin's own standing waves, each turning at the
 * exact rate that gravity, surface tension and depth give it. So ripples outrun
 * nothing they should not, long waves slosh, and no step is ever too long.
 * Owner thread only; nothing is allocated after obs_pool_open. */

typedef struct {
    float min[2], max[2];  /* x and z of the basin */
    float level, depth;    /* the resting surface's height; metres of water */
    uint32_t columns, rows; /* powers of two, 16..512 */
    float density, viscosity, tension; /* 0 means water's */
    float calm;            /* extra damping, 1/s: walls and surface film; 0 is 0.12 */
} ObsPoolDesc;

typedef struct ObsPool ObsPool;
ObsPool *obs_pool_open(const ObsPoolDesc *desc);
void obs_pool_close(ObsPool *pool);
const ObsPoolDesc *obs_pool_desc(const ObsPool *pool);

/// Disturbing it

/* Pushes the surface: a round dent (or hill) `radius` metres wide. Water is
 * conserved: what leaves one place comes up in another. */
void obs_pool_push(ObsPool *pool, float x, float z, float radius, float height);
/* Gives it a vertical speed instead, as rain, wind or a falling stream does. */
void obs_pool_strike(ObsPool *pool, float x, float z, float radius, float speed);
void obs_pool_foam(ObsPool *pool, float x, float z, float radius, float amount);
/* Air driven under it instead: a pale cloud that rises for about a second and
 * only then floats as foam. */
void obs_pool_aerate(ObsPool *pool, float x, float z, float radius, float amount);
/* Water welling up at one place and spreading, as below a fall: fastest, at
 * `speed`, `radius` metres out. Foam and floating things drift with it. */
void obs_pool_spring(ObsPool *pool, float x, float z, float speed, float radius);
void obs_pool_step(ObsPool *pool, float seconds);

/// Asking it

bool obs_pool_over(const ObsPool *pool, float x, float z);
/* The surface's height now, or its resting level outside the basin. */
float obs_pool_height(const ObsPool *pool, float x, float z);
void obs_pool_slope(const ObsPool *pool, float x, float z, float slope[2]);
/* The current there, metres a second along x and z; and {x, z, speed, radius}
 * of what drives it, speed 0 for nothing. */
void obs_pool_flow(const ObsPool *pool, float x, float z, float flow[2]);
const float *obs_pool_spring_of(const ObsPool *pool);
/* rows * columns of {height above rest, upward speed, foam, air below}; the cell
 * centres are half a cell in from the walls. */
const float (*obs_pool_cells(const ObsPool *pool))[4];
double obs_pool_energy(const ObsPool *pool); /* joules above rest */
/* The rate in rad/s at which a wave of `k` rad/m turns in this water. */
float obs_pool_rate(const ObsPool *pool, float k);

/// Things in it

typedef struct {
    float position[3], velocity[3], spin[3];
    float axis[3][3];  /* its own x, y, z in the world */
    float half[3];     /* of its box, or radius three times */
    bool round;
    float mass;
} ObsPoolBody;
typedef struct {
    float force[3], torque[3];
    float sunk;        /* share of it under water */
    float entry;       /* m/s at which it broke the surface just now, else 0 */
} ObsPoolLift;
/* What the water does to a body for `seconds`, and the body to the water.
 * `sunk_before` is what the last call gave, 0 at first. */
ObsPoolLift obs_pool_carry(ObsPool *pool, const ObsPoolBody *body, float sunk_before,
                           float seconds);
