#version 460
/// water_fall.vert — a sheet of falling water
#extension GL_GOOGLE_include_directive : require
#include "water_common.glsl"
layout(location = 0) out vec3 outPos;
layout(location = 1) out vec4 outSheet; // metres across, seconds fallen, 0..1 down, thickness
layout(location = 2) out vec3 outNormal;
layout(location = 3) out vec3 outAcross;

const int ACROSS = 24, DOWN = 48;

/// Shader entry
void main() {
    const ivec2 corner[6] = ivec2[6](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    int   quad = gl_VertexIndex / 6;
    ivec2 at = ivec2(quad % ACROSS, quad / ACROSS) + corner[gl_VertexIndex % 6];
    vec2  uv = vec2(at) / vec2(ACROSS, DOWN);
    float speed = max(length(pc.way.xy), 0.3);
    vec2  dir = length(pc.way.xy) > 0.01 ? normalize(pc.way.xy) : vec2(0.0, 1.0);
    vec3  side = vec3(-dir.y, 0.0, dir.x);
    float drop = pc.from.y - pc.way.w;
    float whole = sqrt(2.0 * drop / 9.81);
    float t = whole * uv.y;
    // Surface tension draws a sheet in as it thins; a wide one hardly.
    float half_ = 0.5 * pc.from.w * (1.0 - min(0.10 / pc.from.w, 0.45) * uv.y * uv.y * drop * 0.6);
    float x = (uv.x * 2.0 - 1.0) * half_;
    // Ripples made at the lip travel down with the water, and grow.
    float born = pc.time - t;
    float sway = (sin(born * 9.0 + x * 5.0) + 0.6 * sin(born * 15.0 - x * 11.0)) * 0.012 * uv.y * min(drop, 3.0);
    vec2  run = dir * (speed * t + sway);
    outPos = vec3(pc.from.x + run.x, pc.from.y - 4.905 * t * t, pc.from.z + run.y) + side * x;
    vec3  along = normalize(vec3(dir.x * speed, -9.81 * t - 1e-3, dir.y * speed));
    outNormal = normalize(cross(side, along));
    outAcross = side;
    // What passes is always the same: faster is thinner.
    float thick = pc.way.z * 1e-3 / (pc.from.w * length(vec2(speed, 9.81 * t)));
    outSheet = vec4(x, born, uv.y, thick);
    gl_Position = ubo.vp * vec4(outPos, 1.0);
}
