#version 460
/// fluid_tank.vert — the box a tank is, to be looked into
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference_uvec2 : require
#include "water_common.glsl"
#include "fluid_common.glsl"
layout(location = 0) out vec3 outPos;
layout(location = 1) flat out vec3 outFace;
layout(location = 2) flat out int outTank;

/// Shader entry
void main() {
    const vec2 corner[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));
    int  face = (gl_VertexIndex / 6) % 6, a = face / 2;
    vec2 q = corner[gl_VertexIndex % 6];
    vec3 p;
    p[a] = float(face & 1);
    p[(a + 1) % 3] = q.x;
    p[(a + 2) % 3] = q.y;
    outFace = vec3(0.0);
    outFace[a] = float(face & 1) * 2.0 - 1.0;
    outTank = gl_VertexIndex / 36;
    Tank t = Tanks(floatBitsToUint(pc.spare)).tank[outTank];
    outPos = t.at.xyz + (vec3(1.0) + p * (vec3(NX, NY, NZ) - 2.0)) * H;
    gl_Position = t.count.z == 0 ? vec4(2.0, 2.0, 2.0, 1.0) : ubo.vp * vec4(outPos, 1.0);
}
