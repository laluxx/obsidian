/// grass_common.glsl — field data shared by the grass task and mesh stages

layout(set = 0, binding = 0) uniform UBO {
    mat4  vp;
    mat4  view;
    mat4  proj;
    vec4  cameraPos;
    float time;
} ubo;

layout(buffer_reference, std430, buffer_reference_align = 8) readonly buffer GrassGrid {
    vec2 samples[]; // ground height, cover
};

layout(push_constant) uniform GrassPush {
    GrassGrid grid;
    vec2  origin;
    float cell;
    float patchSize;
    uvec2 size;
    uvec2 patches;
    float bladeHeight;
    float bladeWidth;
    float time;
    uint  foot, middle, tip; // 0 is meadow green
    vec4  wind;    // direction x, z; strength
    vec4  visitor; // xyz, radius
} pc;

struct GrassPayload { uint groups[32 * 4]; };

vec2 grassSample(vec2 xz) {
    vec2  p = clamp((xz - pc.origin) / pc.cell, vec2(0.0), vec2(pc.size - 1u) - 1e-3);
    uvec2 i = uvec2(p);
    vec2  f = p - vec2(i);
    uint  a = i.y * pc.size.x + i.x;
    return mix(mix(pc.grid.samples[a],              pc.grid.samples[a + 1u], f.x),
               mix(pc.grid.samples[a + pc.size.x],  pc.grid.samples[a + pc.size.x + 1u], f.x), f.y);
}
