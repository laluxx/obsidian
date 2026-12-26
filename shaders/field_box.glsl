/// field_box.glsl — bricks as boxes: the faces towards the eye, or with WIRES the edges
#extension GL_EXT_mesh_shader : require
#extension GL_GOOGLE_include_directive : require
#include "field_common.glsl"
layout(local_size_x = 16) in;
#ifdef WIRES
layout(lines, max_vertices = 128, max_primitives = 192) out;
#else
layout(triangles, max_vertices = 128, max_primitives = 96) out;
#endif
layout(set = 0, binding = 0) uniform UBO { mat4 vp; mat4 view; mat4 proj; vec4 cameraPos; float time; } ubo;
layout(push_constant) uniform Push { Field field; mat4 before; vec4 eye; float hzb; } pc;
struct Payload { uint count; uint slot[32]; };
taskPayloadSharedEXT Payload payload;
layout(location = 0) out vec3 outPos[];
layout(location = 1) flat out uint outSlot[];

/// Shader entry
void main() {
    uint first = gl_WorkGroupID.x * 16u, n = min(payload.count - first, 16u), i = gl_LocalInvocationIndex;
    const uint EACH =
#ifdef WIRES
        12u;
#else
        6u;
#endif
    SetMeshOutputsEXT(n * 8u, n * EACH);
    if (i >= n) return;
    uint  slot = payload.slot[first + i];
    Brick b = pc.field.bricks.brick[slot & 0x7fffffffu];
    float v = pc.field.level[b.at.w].voxel.x;
    vec3  base = vec3(b.at.xyz * 7) * v;
#ifdef WIRES
    vec3  low = base + v * 0.06, high = base + 6.94 * v;
#else
    vec3  low = base + vec3(b.low & 255u, b.low >> 8 & 255u, b.low >> 16) * v;
    vec3  high = base + vec3(b.high & 255u, b.high >> 8 & 255u, b.high >> 16) * v;
#endif
    vec3  eye = ubo.cameraPos.xyz;
    // From within, the far sides stand in, moved up to the lens.
    float slack = 0.15;
    bool  within = all(greaterThan(eye, low - slack)) && all(lessThan(eye, high + slack));
    for (uint k = 0u; k < 8u; ++k) {
        vec3 p = mix(low, high, vec3(k & 1u, k >> 1 & 1u, k >> 2));
        vec4 c = ubo.vp * vec4(p, 1.0);
#ifndef WIRES
        if (within) c.z = 0.0;
#endif
        gl_MeshVerticesEXT[i * 8u + k].gl_Position = c;
        outPos[i * 8u + k] = p;
        outSlot[i * 8u + k] = slot;
    }
#ifdef WIRES
    const uvec2 edge[12] = uvec2[12](uvec2(0, 1), uvec2(2, 3), uvec2(4, 5), uvec2(6, 7), uvec2(0, 2), uvec2(1, 3),
                                     uvec2(4, 6), uvec2(5, 7), uvec2(0, 4), uvec2(1, 5), uvec2(2, 6), uvec2(3, 7));
    for (uint k = 0u; k < 12u; ++k) gl_PrimitiveLineIndicesEXT[i * 12u + k] = edge[k] + i * 8u;
#else
    for (uint a = 0u; a < 3u; ++a) {
        uint u = 1u << a, s = 1u << ((a + 1u) % 3u), t = 1u << ((a + 2u) % 3u);
        bool top = (eye[a] > 0.5 * (low[a] + high[a])) != within;
        uint o = i * 8u + (top ? u : 0u);
        gl_PrimitiveTriangleIndicesEXT[i * 6u + a * 2u] = uvec3(o, o + s, o + s + t);
        gl_PrimitiveTriangleIndicesEXT[i * 6u + a * 2u + 1u] = uvec3(o, o + s + t, o + t);
    }
#endif
}
