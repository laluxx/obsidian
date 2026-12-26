/// fluid_common.glsl — tanks of particles on a grid; agrees with fluid.c
#extension GL_EXT_buffer_reference : require
const int NX = 64, NY = 36, NZ = 16, CELLS = NX * NY * NZ, TANKS = 4, MOST = 110592;
const int VX = NX * 2, VY = NY * 2, VZ = NZ * 2, VOXELS = VX * VY * VZ;
const float H = 0.03; // metres to a cell; the outermost ring of cells is wall
struct Tank {
    vec4 at;      // lowest corner in the world; w = 1 when its lit wall is north
    vec4 gravity; // m/s2; w = kinematic viscosity, m2/s
    vec4 ball;    // cells; w = radius, 0 for none
    vec4 ball_v;  // m/s; w = seconds since the start
    vec4 absorb;  // 1/m; w = kind: water, honey, lava, mercury
    vec4 scatter; // what it glows with; w = share poured each step
    vec4 panel;   // light of the wall behind; w = step, seconds
    vec4 room;    // how bright its lamps are
    ivec4 count;  // particles, 1 to start over, 1 while it runs, step
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Tanks { Tank tank[]; };
