#version 460
/// One step of the bloom pyramid, downwards or back up
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
#include "scene_color.glsl"

layout(push_constant) uniform BloomPush {
    int   up;
    int   first;  // reads the encoded scene and suppresses fireflies
    float spread; // blend weight on the way up
} pc;

vec3 tap(vec2 offset) {
    vec2 texel = 1.0 / vec2(textureSize(sourceMap, 0));
    vec3 c = textureLod(sourceMap, inUV + offset * texel, 0.0).rgb;
    return pc.first != 0 ? decodeScene(c) : c;
}
float weight(vec3 c) {
    return pc.first != 0 ? 1.0 / (1.0 + max(c.r, max(c.g, c.b))) : 1.0;
}
vec4 box(vec3 a, vec3 b, vec3 c, vec3 d, float w) {
    vec3 m = (a + b + c + d) * 0.25;
    return vec4(m, 1.0) * weight(m) * w;
}

/// Shader entry
void main() {
    if (pc.up != 0) {
        vec3 c = tap(vec2(0.0)) * 4.0 +
                 (tap(vec2(-1, 0)) + tap(vec2(1, 0)) + tap(vec2(0, -1)) + tap(vec2(0, 1))) * 2.0 +
                 tap(vec2(-1, -1)) + tap(vec2(1, -1)) + tap(vec2(-1, 1)) + tap(vec2(1, 1));
        outColor = vec4(c / 16.0, pc.spread);
        return;
    }
    // Thirteen bilinear taps as five overlapping boxes (Jimenez 2014).
    vec3 a = tap(vec2(-2, -2)), b = tap(vec2(0, -2)), c = tap(vec2(2, -2));
    vec3 d = tap(vec2(-2, 0)),  e = tap(vec2(0, 0)),  f = tap(vec2(2, 0));
    vec3 g = tap(vec2(-2, 2)),  h = tap(vec2(0, 2)),  i = tap(vec2(2, 2));
    vec4 sum = box(tap(vec2(-1, -1)), tap(vec2(1, -1)), tap(vec2(-1, 1)), tap(vec2(1, 1)), 0.5) +
               box(a, b, d, e, 0.125) + box(b, c, e, f, 0.125) +
               box(d, e, g, h, 0.125) + box(e, f, h, i, 0.125);
    outColor = vec4(min(sum.rgb / sum.w, vec3(200.0)), 1.0);
}
