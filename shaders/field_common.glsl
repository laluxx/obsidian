/// field_common.glsl — where the distances of the SDF world are kept
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

// Nested grids around the eye, each twice as coarse as the one inside it. A cell
// of a grid holds a brick, 8 samples a side and 7 cells wide so that neighbours
// share a face, or only how far the nearest surface is.
const int LEVELS = 5, SIDE = 48, BLOCK = 4, CAPACITY = 65536;
const ivec3 ATLAS = ivec3(64, 32, 32); // bricks
const uint HAS_BRICK = 0x80000000u;

struct Edit {
    vec4 row0, row1, row2, size;
    vec3 color; float rough;
    vec3 glow;  float metal;
    float soft_, scale;
    uint kind, op;
};
struct Node { vec3 low; int left; vec3 high; int right; };
struct Brick { ivec4 at; uint low, high, born, live; }; // w = level; cells its surface runs through
struct Level { ivec4 low; vec4 voxel; };                // in bricks; metres

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Edits { Edit edit[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Nodes { Node node[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Bricks { Brick brick[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Cells_ { uint cell[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Spare { int top, lost, pad0, pad1; uint slot[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer List { uint x, y, z, count; ivec4 item[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Field { // mirrors GpuField in field_gpu.c
    Level  level[LEVELS];
    Edits  edits;  Nodes nodes;
    Bricks bricks; Cells_ cells;
    Spare  spare;  List  wants;
    List   fills;  List  work; // blocks to look at again
    int    root;   int   wide_count;
    int    view;   int   wires;
    uint   wide[8];
    uint   frame;  float gloss, wet, reach; // of the view, in its low byte; beyond, the one in the next
};

// % means nothing below zero in GLSL, so lift it first.
int wrap(int a, int n) { return int(uint(a + n * 0x10000) % uint(n)); }
int cellOf(int level, ivec3 b) {
    return ((level * SIDE + wrap(b.z, SIDE)) * SIDE + wrap(b.y, SIDE)) * SIDE + wrap(b.x, SIDE);
}
ivec3 slotOrigin(int slot) {
    return ivec3(slot % ATLAS.x, slot / ATLAS.x % ATLAS.y, slot / (ATLAS.x * ATLAS.y)) * 8;
}
