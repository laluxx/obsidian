#version 450
/// Shader declarations
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
layout(location = 0) in vec3 inUVW;
layout(location = 0) out vec4 outColor;

#define LIGHTING_SET 1
#include "lighting.glsl"
#include "dream_sky.glsl"

/// Clouds
float hash(vec2 p) {
    uvec2 q = uvec2(ivec2(p) + 32768) * uvec2(1597334677u, 3812015801u);
    return float((q.x ^ q.y) * 1597334677u >> 8) / 16777216.0;
}
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
// A low ceiling, drawn as if on a plane overhead, over whatever was bright.
vec3 closed(vec3 sky, vec3 d, float cover) {
    vec2 p = d.xz / (max(d.y, 0.0) + 0.16);
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 5; ++i, a *= 0.5, p = mat2(1.6, 1.2, -1.2, 1.6) * p + 3.1)
        v += a * noise(p);
    vec3 cloud = mix(vec3(0.20, 0.225, 0.26), vec3(0.50, 0.53, 0.57), smoothstep(0.28, 0.72, v));
    // The sun is thousands of times brighter: it drowns first.
    sky = min(sky, vec3(60.0 * (1.0 - cover) * (1.0 - cover) / max(cover, 1e-3) + 0.8));
    // Trees stand in the photograph too, and stay before it.
    float open = max(smoothstep(0.10, 0.45, dot(sky, vec3(0.2126, 0.7152, 0.0722))),
                     smoothstep(0.005, 0.05, sky.b - sky.g)) * smoothstep(-0.02, 0.10, d.y);
    return mix(sky * (1.0 - 0.45 * cover * (1.0 - open)), cloud, open * cover);
}

/// Shader entry
void main() {
    // Vulkan Y-flip for Cubemaps
    vec3 uvw = inUVW;
    uvw.y *= -1.0;
    vec3 color = textureLod(skyboxMap, uvw, 0.0).rgb;

    if (lighting.skyShade.w < 0.0)
        color = closed(color, normalize(inUVW), min(-lighting.skyShade.w, 1.0));
    color *= 1.0 - lighting.skyShade.rgb;
    if (lighting.skyShade.w > 0.0)
        color = mix(color, dreamSky(normalize(inUVW), normalize(-lighting.sun.direction.xyz), 1.0), lighting.skyShade.w);
    outColor = vec4(encodeScene(color), 1.0);
}
