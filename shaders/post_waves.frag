#version 460
/// Air that sound shakes: what lies behind it moves, as over a hot road
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#include "post_common.glsl"
#include "scene_color.glsl"

const int   RAYS = 256, LINE = 512, SOURCES = 4;
const float STEP = 343.0 / 12000.0; // OBS_SLOW_STEP
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Waves { // mirrors WavesGpu in post.c
    vec4  at[SOURCES]; // where it comes from, or is thrown back from; w = how loud
    vec4  low, high;   // the room; w = how much one sees, steps on the way
    vec2  ray[RAYS];   // passing a source so far away: turned, thickened
    float line[LINE];  // pressure, outwards
};
layout(push_constant) uniform WavesPush {
    vec4  right, up, forward, eye; // as in post_air.frag
    vec2  depth;
    Waves w;
} pc;

vec2 passing(float b) {
    float t = min(b / (2.0 * STEP), float(RAYS) - 1.001);
    int   i = int(t);
    return mix(pc.w.ray[i], pc.w.ray[i + 1], smoothstep(0.0, 1.0, t - float(i)));
}
float pressure(float r) {
    float t = clamp(r / STEP - pc.w.high.w, 0.0, float(LINE) - 1.001);
    int   i = int(t);
    return mix(pc.w.line[i], pc.w.line[i + 1], t - float(i));
}

/// Shader entry
void main() {
    vec2  ndc = inUV * 2.0 - 1.0;
    vec3  way = pc.forward.xyz + pc.right.xyz * ndc.x + pc.up.xyz * ndc.y;
    float raw = textureLod(depthMap, inUV, 0.0).r, metre = length(way);
    float hit = min(pc.depth.y / (raw + pc.depth.x), 1e3) * metre;
    way /= metre;

    // The part of the ray that is in the room and in front of things.
    vec3  a = (pc.w.low.xyz - pc.eye.xyz) / way, b = (pc.w.high.xyz - pc.eye.xyz) / way;
    vec3  lo = min(a, b), hi = max(a, b);
    float t0 = max(max(lo.x, max(lo.y, lo.z)), 0.0), t1 = min(min(hi.x, min(hi.y, hi.z)), hit);
    vec4  plain = texelFetch(sourceMap, ivec2(gl_FragCoord.xy), 0);
    if (t1 <= t0) { outColor = plain; return; }

    vec3  bend = vec3(0.0);
    float dense = 0.0;
    for (int s = 0; s < SOURCES; s++) {
        vec3  from = pc.w.at[s].xyz;
        float loud = pc.w.at[s].w;
        // As much of the whole ray's sum as lies between here and the wall.
        float t = dot(from - pc.eye.xyz, way);
        vec3  v = pc.eye.xyz + way * t - from;
        float r = max(length(v), 1e-3), wide = 0.35 + 0.30 * r;
        float share = clamp(0.5 + 0.5 * (t1 - t) / wide, 0.0, 1.0) - clamp(0.5 + 0.5 * (t0 - t) / wide, 0.0, 1.0);
        vec2  sum = passing(r) * loud * smoothstep(0.0, 1.0, share);
        bend  += v / r * sum.x;
        dense += sum.y;
        // On a wall the front itself is seen, faint as breath on it.
        r = length(pc.eye.xyz + way * t1 - from);
        if (hit < t1 + 0.02) dense += 0.5 * pressure(r) * loud / (1.0 + 0.55 * r);
    }

    float much = pc.w.low.w;
    vec2  shift = vec2(dot(bend, pc.right.xyz) / dot(pc.right.xyz, pc.right.xyz),
                       dot(bend, pc.up.xyz) / dot(pc.up.xyz, pc.up.xyz)) * 0.5 * 0.030 * much;
    shift /= 1.0 + length(shift) / 0.012; // never so much that a thing comes apart
    // What stands before the air stays whole.
    float near = pc.depth.y / (textureLod(depthMap, inUV + shift, 0.0).r + pc.depth.x) * metre;
    shift *= smoothstep(0.55, 0.85, near / max(hit, 0.01)) * smoothstep(t0 - 0.05, t0 + 0.3, near + 0.05);
    vec3 light = decodeScene(textureLod(sourceMap, inUV + shift, 0.0).rgb);
    dense *= much;
    light *= 1.0 + 0.16 * dense / (1.0 + abs(dense)); // denser air gathers light, thinner air spreads it
    // A front catches what light there is, as the rim of a glass does.
    vec3 round_ = decodeScene(textureLod(sourceMap, inUV + 6.0 * shift, 0.0).rgb);
    light += (0.010 + 0.10 * max(round_ - light, vec3(0.0))) * smoothstep(0.10, 1.2, length(bend) * much);
    outColor = vec4(encodeScene(light), plain.a);
}
