#version 460
/// Applies shafts, haze and ambient occlusion to the scene
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
#include "scene_color.glsl"

layout(push_constant) uniform CompositePush {
    vec4 sun;     // rgb radiance, w = occlusion strength
    vec4 haze;    // rgb radiance, w = density per metre
    vec2 depth;   // view distance = depth.y / (d + depth.x)
} pc;

/// Shader entry
void main() {
    vec3  light = decodeScene(texelFetch(sourceMap, ivec2(gl_FragCoord.xy), 0).rgb);
    float raw   = texelFetch(depthMap, ivec2(gl_FragCoord.xy), 0).r;
    float z     = pc.depth.y / (raw + pc.depth.x);
    // Average the 4x4 dither tile, skipping samples from other surfaces.
    ivec2 size = textureSize(airMap, 0);
    ivec2 base = ivec2(gl_FragCoord.xy * 0.5 - 1.5);
    vec4  sum = vec4(0.0);
    float total = 1e-4;
    vec4  nearest = vec4(0.0, 0.0, 0.0, 1.0);
    float gap = 1e9;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            ivec2 p = clamp(base + ivec2(x, y), ivec2(0), size - 1);
            vec4  s = texelFetch(airMap, p, 0);
            // The depth it was made for, read the same way.
            float there = pc.depth.y / (textureLod(depthMap, (vec2(p) + 0.5) / vec2(size), 0.0).r + pc.depth.x);
            float d = abs(there - z) / z;
            float w = max(1.0 - d * 12.0, 0.0);
            sum   += s * w;
            total += w;
            if (d < gap) { gap = d; nearest = s; }
        }
    vec4 air = total > 0.01 ? sum / total : nearest;

    if (raw < 1.0) {
        // Occlusion belongs to ambient light, so sunlit surfaces keep theirs.
        float bright = dot(light, vec3(0.2126, 0.7152, 0.0722));
        float ao     = mix(1.0, air.a, pc.sun.w * mix(1.0, 0.35, smoothstep(0.4, 1.8, bright)));
        light *= ao;
        light  = mix(pc.haze.rgb, light, exp(-max(z - 6.0, 0.0) * pc.haze.w));
    }
    light += pc.sun.rgb * air.rgb;
    outColor = vec4(encodeScene(light), 1.0);
}
