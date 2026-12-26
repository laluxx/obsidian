#version 460
/// water_box.vert — a box around something wet, to ask whether any of it shows
#extension GL_GOOGLE_include_directive : require
#include "water_common.glsl"

/// Shader entry
void main() {
    int  face = gl_VertexIndex / 6, axis = face >> 1;
    vec2 q = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1))[gl_VertexIndex % 6];
    vec3 p;
    p[axis] = float(face & 1);
    p[(axis + 1) % 3] = q.x;
    p[(axis + 2) % 3] = q.y;
    gl_Position = ubo.vp * vec4(mix(pc.from.xyz, pc.way.xyz, p), 1.0);
}
