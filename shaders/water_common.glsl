/// water_common.glsl — what every water pass knows of a body and of the scene
#extension GL_EXT_buffer_reference : require

layout(set = 0, binding = 0) uniform UBO {
    mat4  vp;
    mat4  view;
    mat4  proj;
    vec4  cameraPos;
    float time;
} ubo;

layout(set = 1, binding = 0) uniform sampler2D sceneMap;  // what lies behind, encoded
layout(set = 1, binding = 1) uniform sampler2D depthMap;
layout(set = 1, binding = 2) uniform sampler2DArray waveMap;  // xyz moved by, w foam
layout(set = 1, binding = 3) uniform sampler2DArray slopeMap; // xy slope, z fold
layout(set = 1, binding = 4) uniform sampler2DArray causticMap;

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Cells { vec4 cell[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Bed { float height[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Body {
    vec4  bounds;   // min x z, max x z
    vec4  shape;    // level, depth, roughness, ripples
    vec4  absorb;   // 1/m; w = foam strength
    vec4  scatter;  // colour of the light it gives back; w = turbidity 1/m
    ivec4 grid;     // columns, rows, layer of its caustics, sea
    vec4  tiles;    // metres each cascade spans; w = how high waves stand, or the rain on a pool
    vec4  bed;      // origin x z, cell; w = 1 when there is one
    ivec4 bedSize;
    vec4  sun;      // towards it
    vec4  room;     // min x z, max x z: walls its light does not pass
    vec4  spring;   // water that wells up here and spreads: x z, speed, radius
    Cells cells;
    Bed   floor_;
};

layout(push_constant) uniform WaterPush {
    Body  body;
    float below;    // the eye is in it
    float time;
    vec4  viewport; // of this view, in pixels
    vec2  target;   // of the whole image
    vec2  spare;
    vec4  from;     // of falling water; w = width of the lip
    vec4  way;      // x z thrown, litres a second, height of the floor
} pc;

const float WATER_IOR = 1.333;
#define SEA (pc.body.grid.w != 0)

/// Noise

// Of whole numbers only: a rounding error in one cell, multiplied up by a hash
// in floating point, shows as a seam once the clock has run for a few minutes.
uint  mixed(uvec2 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * 1664525u; v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    return v.x ^ (v.x >> 16u);
}
float hash(ivec2 i) { return float(mixed(uvec2(i)) >> 8u) / 16777216.0; }
vec2  hash2(ivec2 i) { uint h = mixed(uvec2(i)); return vec2(h & 0xffffu, h >> 16u) / 65536.0; }
float soft(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(hash(i), hash(i + ivec2(1, 0)), f.x), mix(hash(i + ivec2(0, 1)), hash(i + ivec2(1, 1)), f.x), f.y);
}
float cloudy(vec2 p) { // 0..1, four sizes of it
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; i++) { v += a * soft(p); p = mat2(1.6, 1.2, -1.2, 1.6) * p + 7.3; a *= 0.5; }
    return v / 0.9375;
}

/// Scene

vec2 toTarget(vec2 ndc) { return (pc.viewport.xy + (ndc * 0.5 + 0.5) * pc.viewport.zw) / pc.target; }
vec2 toNdc(vec2 uv) { return (uv * pc.target - pc.viewport.xy) / pc.viewport.zw * 2.0 - 1.0; }
bool insideView(vec2 uv) { vec2 n = abs(toNdc(uv)); return max(n.x, n.y) < 0.995; }
float rawDepth(vec2 uv) { return textureLod(depthMap, uv, 0.0).r; }
float viewDistance(float raw) { return ubo.proj[3][2] / (raw + ubo.proj[2][2]); }
vec3 viewRay(vec2 uv) { // one metre deep, in the world
    vec2 n = toNdc(uv);
    vec3 v = vec3(n.x / ubo.proj[0][0], n.y / ubo.proj[1][1], -1.0);
    return transpose(mat3(ubo.view)) * v;
}
vec3 worldAt(vec2 uv, float raw) { return ubo.cameraPos.xyz + viewRay(uv) * viewDistance(raw); }
vec3 project(vec3 p) { // uv, distance
    vec4 c = ubo.vp * vec4(p, 1.0);
    return vec3(toTarget(c.xy / max(c.w, 1e-4)), c.w);
}

/// Bed

// Metres of water over the bed; deep where nothing is known.
float bedDepth(vec2 xz) {
    if (pc.body.bed.w == 0.0) return 60.0;
    vec2  g = (xz - pc.body.bed.xy) / pc.body.bed.z;
    vec2  most = vec2(pc.body.bedSize.xy) - 1.001;
    vec2  c = clamp(g, vec2(0.0), most);
    ivec2 i = ivec2(c);
    vec2  t = c - vec2(i);
    int   w = pc.body.bedSize.x;
    #define H(across, along) pc.body.floor_.height[(i.y + along) * w + i.x + across]
    float h = mix(mix(H(0, 0), H(1, 0), t.x), mix(H(0, 1), H(1, 1), t.x), t.y);
    #undef H
    return pc.body.shape.x - h + length(g - c) * pc.body.bed.z * 0.25;
}
// Waves feel the ground: they shrink as it comes up.
float standing(vec2 xz) { return pc.body.tiles.w * smoothstep(-0.1, 5.0, bedDepth(xz)); }

/// Pools

vec4 cellAt(ivec2 i) {
    i = clamp(i, ivec2(0), pc.body.grid.xy - 1);
    return pc.body.cells.cell[i.y * pc.body.grid.x + i.x];
}
vec2 cellSize() { return (pc.body.bounds.zw - pc.body.bounds.xy) / vec2(pc.body.grid.xy); }
// Cubic, so that the light it throws has no creases: value and slope at once.
vec4 poolSurface(vec2 xz, out vec2 slope) {
    vec2  size = cellSize();
    vec2  g = (xz - pc.body.bounds.xy) / size - 0.5;
    ivec2 i = ivec2(floor(g));
    vec2  t = g - vec2(i);
    vec4  wx = vec4((1.0 - t.x) * (1.0 - t.x) * (1.0 - t.x), 3.0 * t.x * t.x * t.x - 6.0 * t.x * t.x + 4.0,
                    -3.0 * t.x * t.x * t.x + 3.0 * t.x * t.x + 3.0 * t.x + 1.0, t.x * t.x * t.x) / 6.0;
    vec4  wy = vec4((1.0 - t.y) * (1.0 - t.y) * (1.0 - t.y), 3.0 * t.y * t.y * t.y - 6.0 * t.y * t.y + 4.0,
                    -3.0 * t.y * t.y * t.y + 3.0 * t.y * t.y + 3.0 * t.y + 1.0, t.y * t.y * t.y) / 6.0;
    vec4  dx = vec4(-(1.0 - t.x) * (1.0 - t.x), 3.0 * t.x * t.x - 4.0 * t.x,
                    -3.0 * t.x * t.x + 2.0 * t.x + 1.0, t.x * t.x) * 0.5;
    vec4  dy = vec4(-(1.0 - t.y) * (1.0 - t.y), 3.0 * t.y * t.y - 4.0 * t.y,
                    -3.0 * t.y * t.y + 2.0 * t.y + 1.0, t.y * t.y) * 0.5;
    vec4 sum = vec4(0.0);
    slope = vec2(0.0);
    for (int y = 0; y < 4; y++) {
        vec4 row = vec4(0.0);
        float along = 0.0;
        for (int x = 0; x < 4; x++) {
            vec4 c = cellAt(i + ivec2(x - 1, y - 1));
            row   += c * wx[x];
            along += c.x * dx[x];
        }
        sum     += row * wy[y];
        slope.x += along * wy[y];
        slope.y += row.x * dy[y];
    }
    slope /= size;
    return sum;
}

vec3 toSun() { return pc.body.sun.xyz; }
