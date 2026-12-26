#version 460
/// water_spray.frag — small lenses that show the world upside down, and white air
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
#define LIGHTING_SET 2
#include "lighting.glsl"
#include "shadow_sampling.glsl"
#include "sky_volume.glsl"
#include "water_common.glsl"
#include "dream_sky.glsl"
#include "water_light.glsl"
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inOn;
layout(location = 2) in vec4 inWhat;
layout(location = 0) out vec4 outColor;

/// Shader entry
void main() {
    float r2 = dot(inOn, inOn);
    if (r2 > 1.0) discard;
    vec2  here = gl_FragCoord.xy / pc.target;
    vec3  L = toSun(), V = normalize(ubo.cameraPos.xyz - inPos);
    vec3  sky = skyLight(inPos);
    vec3  sun = sunLight() * sunSeen(inPos);
    float mu = dot(-V, L); // looking into the sun they shine
    if (inWhat.y > 0.5) {
        float behind = viewDistance(rawDepth(here)) - viewDistance(gl_FragCoord.z);
        float soft = smoothstep(0.0, 0.25, behind);
        float life = smoothstep(0.0, 0.15, inWhat.z) * (1.0 - smoothstep(0.5, 1.8, inWhat.z));
        float phase = 0.10 + 0.9 * pow(max(mu, 0.0), 6.0);
        float a = (1.0 - r2) * (1.0 - r2) * soft * life * 0.13;
        outColor = vec4(encodeScene(sky * 1.25 + lampLight(inPos) * 1.6 + sun * phase * 0.32), a);
        return;
    }
    float z = sqrt(1.0 - r2);
    vec2  uv = here - vec2(inOn.x, inOn.y) * 0.05;
    if (!insideView(uv)) uv = here;
    vec3  through = decodeScene(textureLod(sceneMap, uv, 0.0).rgb);
    float F = 0.03 + 0.97 * pow(1.0 - z, 5.0);
    float shine = pow(max(mu, 0.0), 10.0) * 2.2 + 0.10 + 1.2 * pow(max(dot(normalize(L + V), vec3(0, 1, 0)), 0.0), 24.0);
    vec3  light = mix(through * 0.80 + (sky + lampLight(inPos)) * 0.60, sky * 1.4, F) + sun * shine * 0.55;
    outColor = vec4(encodeScene(light), clamp(inWhat.x * smoothstep(1.0, 0.45, r2), 0.0, 1.0));
}
