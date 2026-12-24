#version 460
/// Shader declarations
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"

layout(push_constant) uniform DofPush {
    float depthA, depthB;   // view distance = depthB / (depth + depthA)
    float focus, cocScale;  // blur radius in pixels per unit of defocus
    float maxRadius;
} pc;

#ifndef LENS_TAPS
#define LENS_TAPS 56
#endif
const int   TAPS   = LENS_TAPS;
const float GOLDEN = 2.39996323;

float viewDistance(vec2 uv) {
    return pc.depthB / (textureLod(depthMap, uv, 0.0).r + pc.depthA);
}
float blurRadius(float z) {
    return min(pc.cocScale * abs(z - pc.focus) / (z * pc.focus), pc.maxRadius);
}
// Undo most of the scene encoding so small lights form discs, but not all of
// it, or one stray highlight would sparkle through the sparse kernel.
vec3 expand(vec3 c)   { return c / (1.06 - max(c.r, max(c.g, c.b))); }
vec3 compress(vec3 c) { return c * 1.06 / (1.0 + max(c.r, max(c.g, c.b))); }

/// Shader entry
void main() {
    vec2  texel  = 1.0 / vec2(textureSize(sourceMap, 0));
    vec3  center = textureLod(sourceMap, inUV, 0.0).rgb;
    float z      = viewDistance(inUV);
    float own    = blurRadius(z);
    float noise  = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

    // A blurred foreground spreads over sharp pixels, so look around for one
    // before deciding how wide to gather.
    float reach = own;
    for (int i = 0; i < 12; i++) {
        float a  = (float(i) + noise) * GOLDEN;
        vec2  o  = vec2(cos(a), sin(a)) * pc.maxRadius * sqrt((float(i) + 0.5) / 12.0);
        float zs = viewDistance(inUV + o * texel);
        if (zs < z && zs < pc.focus) reach = max(reach, blurRadius(zs));
    }
    if (reach < 0.6) {
        outColor = vec4(center, 1.0);
        return;
    }

    vec3  sum   = expand(center);
    float total = 1.0;
    for (int i = 0; i < TAPS; i++) {
        float r  = sqrt((float(i) + 0.5 + noise * 0.5) / float(TAPS)) * reach;
        float a  = float(i) * GOLDEN + noise * 6.2831853;
        vec2  uv = inUV + vec2(cos(a), sin(a)) * r * texel;
        float zs = viewDistance(uv);
        float c  = blurRadius(zs);
        // Background may not bleed over anything sharper in front of it.
        if (zs > z) c = min(c, own * 2.0);
        float covers = smoothstep(r - 0.75, r + 0.75, c);
        sum   += mix(sum / total, expand(textureLod(sourceMap, uv, 0.0).rgb), covers);
        total += 1.0;
    }
    outColor = vec4(compress(sum / total), 1.0);
}
