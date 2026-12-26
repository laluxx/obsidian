#version 460
/// water_spray.vert — a drop is a streak as long as the shutter is open
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference_uvec2 : require
#include "water_common.glsl"
struct Drop { vec4 at; vec4 speed; }; // w: radius, mist when negative; age
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Drops { Drop drop_[]; };
layout(location = 0) out vec3 outPos;
layout(location = 1) out vec2 outOn;    // -1..1 across and along
layout(location = 2) out vec4 outWhat;  // share of a pixel it fills, 1 for mist, age, seed

/// Shader entry
void main() {
    const vec2 corner[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
    Drop  d = Drops(floatBitsToUint(pc.spare)).drop_[gl_InstanceIndex];
    vec2  on = corner[gl_VertexIndex];
    vec3  to = ubo.cameraPos.xyz - d.at.xyz;
    float away = max(length(to), 0.05);
    bool  mist = d.at.w < 0.0;
    float r = abs(d.at.w);
    // Never thinner than a pixel: it fades instead.
    float pixel = away * 2.0 / (abs(ubo.proj[1][1]) * pc.viewport.w);
    float wide = mist ? r : max(r, 0.75 * pixel);
    vec3  up = mist ? vec3(0.0, 1.0, 0.0) : d.speed.xyz * (1.0 / 70.0);
    vec3  across = cross(up, to / away);
    float side = length(across);
    across = side > 1e-4 ? across / side : vec3(1.0, 0.0, 0.0);
    vec3  along = cross(to / away, across);
    float reach = mist ? wide : wide + 0.5 * side;
    outPos = d.at.xyz + across * on.x * wide + along * on.y * reach;
    outOn = on;
    // A streak spreads the same drop over more of the picture.
    float thin = r / wide;
    float fill = mist ? 1.0 : clamp(thin * thin * 1.5 * sqrt(wide / reach) + thin * 0.55, 0.0, 1.0);
    outWhat = vec4(fill, mist ? 1.0 : 0.0, d.speed.w, fract(float(gl_InstanceIndex) * 0.618));
    gl_Position = ubo.vp * vec4(outPos, 1.0);
}
