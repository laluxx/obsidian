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
    vec3  sky = skyLight(inPos), lamps = lampLight(inPos);
    vec3  sun = sunLight() * sunSeen(inPos);
    float mu = dot(-V, L); // looking into the sun they shine
    vec3  clear = decodeScene(textureLod(sceneMap, here, 0.0).rgb);
    vec3  hue = huesOf(clear);
    if (inWhat.y > 0.5) {
        float behind = viewDistance(rawDepth(here)) - viewDistance(gl_FragCoord.z);
        float soft_ = smoothstep(0.0, 0.25, behind);
        float life = smoothstep(0.0, 0.15, inWhat.z) * (1.0 - smoothstep(0.5, 1.8, inWhat.z));
        float phase = 0.10 + 0.9 * pow(max(mu, 0.0), 6.0);
        // Not a disc: it hangs in shreds that drift apart.
        float shred = cloudy(inOn * 1.4 + inWhat.w * 61.0 + inWhat.z * 0.5);
        float a = (1.0 - r2) * (1.0 - r2) * soft_ * life * smoothstep(0.25, 0.75, shred) * 0.20;
        vec3  air = mix(hue, vec3(1.0), 0.35) * (sky * 1.05 + lamps * 1.6) + sun * phase * 0.32;
        outColor = vec4(encodeScene(air), a);
        return;
    }
    // A drop in flight is never quite round, and sways between flat and tall.
    float turn = atan(inOn.y, inOn.x);
    float edge = 1.0 - 0.16 * (0.5 + 0.5 * sin(turn * 2.0 + inWhat.w * 40.0 + inWhat.z * 31.0)) -
                 0.07 * (0.5 + 0.5 * sin(turn * 3.0 - inWhat.w * 90.0 + inWhat.z * 47.0));
    float r = sqrt(r2) / edge;
    if (r > 1.0) discard;
    float z = sqrt(max(1.0 - r * r, 0.0));
    vec3  side = transpose(mat3(ubo.view))[0], up = transpose(mat3(ubo.view))[1];
    vec3  N = normalize(side * inOn.x * 0.9 + up * inOn.y * 0.9 + V * max(z, 0.05));
    // All it is made of is the picture behind it, upside down and squeezed.
    vec2  uv = here - inOn * vec2(0.05, 0.09) * (0.4 + 0.6 * r);
    if (!insideView(uv)) uv = here;
    vec3  through = decodeScene(textureLod(sceneMap, uv, 0.0).rgb);
    float F = 0.02 + 0.98 * pow(1.0 - z, 5.0);
    vec3  R = reflect(-V, N);
    vec3  above = sky * mix(0.25, 1.3, smoothstep(-0.3, 0.8, R.y)); // the room it mirrors at its rim
    float ring = 1.0 - 0.45 * smoothstep(0.55, 0.92, r);             // total reflection darkens it there
    float spot = pow(max(dot(R, L), 0.0), 260.0) * 14.0 + pow(max(mu, 0.0), 12.0) * 0.9 * r;
    vec3  light = mix(through * ring + hue * (sky + lamps * 1.5) * 0.10, above + lamps, F) + sun * spot;
    light += (sky + lamps * 2.0) * pow(max(dot(N, normalize(V + vec3(0, 1, 0))), 0.0), 90.0) * 1.2;
    // Too small for a lens, it is only a glimmer.
    vec3  speck = clear * 0.6 + hue * (sky + lamps * 1.5) * 0.45 + sun * (0.05 + pow(max(mu, 0.0), 8.0));
    float lens = smoothstep(0.25, 0.9, inWhat.x);
    outColor = vec4(encodeScene(mix(speck, light, lens)), clamp(inWhat.x, 0.0, 1.0) * smoothstep(1.0, 0.86, r));
}
