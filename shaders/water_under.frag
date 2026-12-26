#version 460
/// water_under.frag — everything seen from inside the water, shafts and all
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
#define LIGHTING_SET 2
#include "lighting.glsl"
#include "shadow_sampling.glsl"
#include "sky_volume.glsl"
#include "water_common.glsl"
#include "dream_sky.glsl"
#include "water_light.glsl"
#include "water_surf.glsl"
layout(location = 0) out vec4 outColor;

float surfaceAt(vec2 xz) {
    if (!SEA) { vec2 s; return pc.body.shape.x + poolSurface(xz, s).x; }
    float h = 0.0;
    for (int c = 0; c < 3; c++) h += textureLod(waveMap, vec3(xz / pc.body.tiles[c], c), 0.0).y;
    return pc.body.shape.x + h * standing(xz) + surf(xz, bedDepth(xz)).x;
}

/// Shader entry
void main() {
    vec2 uv = gl_FragCoord.xy / pc.target;
    vec3 eye = ubo.cameraPos.xyz;
    vec3 ray = viewRay(uv);
    // The lens is a small window; the water may cross it.
    vec3 lens = eye + ray * 0.06;
    float wet = surfaceAt(lens.xz) - lens.y;
    if (wet < 0.0) discard;
    float raw = rawDepth(uv), unit_ = length(ray);
    vec3  dir = ray / unit_;
    float t = raw >= 1.0 ? 400.0 : viewDistance(raw) * unit_;
    vec3  Q = eye + dir * t;
    float leaves = t;
    if (!SEA) { // it ends at the basin's walls
        vec3 lo = vec3(pc.body.bounds.x, pc.body.shape.x - pc.body.shape.y - 1.0, pc.body.bounds.y);
        vec3 hi = vec3(pc.body.bounds.z, pc.body.shape.x + 1.0, pc.body.bounds.w);
        vec3 far = max((lo - eye) / dir, (hi - eye) / dir);
        leaves = min(t, min(far.x, min(far.y, far.z)));
    }
    vec3  sky = skyLight(vec3(eye.x, pc.body.shape.x + 0.2, eye.z));
    float below = pc.body.shape.x - Q.y;
    vec3  light = decodeScene(textureLod(sceneMap, uv, 0.0).rgb);
    vec3  sigma = extinction();
    vec3  L = toSun();
    if (raw < 1.0 && below > 0.05 && leaves >= t)
        light *= mix(vec3(1.0), caustics(Q), 0.8 * sunSeen(Q + vec3(0.0, 0.04, 0.0)) * smoothstep(0.02, 0.2, L.y)) *
                 exp(-pc.body.absorb.rgb * 0.8 * below);
    /// Shafts: the pattern on the floor, seen from the side
    const int STEPS = 18;
    float noise = shadowNoise(gl_FragCoord.xy);
    float len = min(leaves, 24.0);
    vec3  sum = vec3(0.0);
    vec3  bent = refract(-L, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    float mu = dot(dir, -bent);
    for (int i = 0; i < STEPS; i++) {
        float a = (float(i) + noise) / float(STEPS);
        float s = len * a * a;
        vec3  p = eye + dir * s;
        float d = max(pc.body.shape.x - p.y, 0.0);
        vec3  top = p - bent * d / max(-bent.y, 0.2); // where its light came in
        vec3  c = caustics(p);
        vec3  sun = sunLight() * sunSeen(top + vec3(0.0, 0.05, 0.0)) * mix(vec3(1.0), c * c, 0.75) * exp(-sigma * d);
        sum += glow(sky * exp(-sigma * d * 0.6), sun, mu) * sigma * exp(-sigma * s) * 2.0 * a * len / float(STEPS);
    }
    sum += glow(sky * 0.35, vec3(0.0), 0.0) * exp(-sigma * len);
    light = light * exp(-sigma * leaves) + sum * (1.0 - exp(-sigma * leaves * 4.0));
    // The line where it wets the lens is a bright bend.
    light *= mix(1.35, 1.0, smoothstep(0.0, 0.0025, wet));
    outColor = vec4(encodeScene(light), 1.0);
}
