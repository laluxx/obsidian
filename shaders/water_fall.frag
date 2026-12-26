#version 460
/// water_fall.frag — glass at the lip, threads below, spray at the end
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
layout(location = 1) in vec4 inSheet;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec3 inAcross;
layout(location = 0) out vec4 outColor;

/// Shape

// An octave that fades to its mean before it gets finer than a pixel.
float streak(vec2 p, vec2 often, float pixel) {
    return mix(soft(p * often), 0.5, smoothstep(0.25, 0.9, pixel * often.x));
}
// Water let go together stays together: heads that lead, with tails behind.
float clumps(vec2 p, vec2 often, float pixel) {
    vec2  q = p * often;
    q.y += soft(vec2(q.x * 1.3, 3.0)) * 2.7; // neighbours never fall in step
    ivec2 i = ivec2(floor(q));
    vec2  f = fract(q);
    float most = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            ivec2 o = ivec2(x, y);
            vec2  r = hash2(i + o), d = f - vec2(o) - r;
            // Fallen for longer is further down: ahead it ends sharply.
            float tail = d.y > 0.0 ? d.y * 0.85 : -d.y * 2.6;
            float wide = 0.62 - 0.42 * clamp(d.y, 0.0, 1.0);
            most = max(most, (1.0 - smoothstep(0.0, 1.0, tail)) * (1.0 - smoothstep(0.0, wide, abs(d.x))));
        }
    return mix(most, 0.42, smoothstep(0.25, 0.9, pixel * often.x));
}
// What stays with the water: across in metres, along in seconds since the lip.
// It is wavy glass at first; as it falls it gathers in ropes, then it is torn.
vec2 sheet(vec2 p, float down, float pixel) { // height, share that is broken up
    float wander = (soft(vec2(p.x * 1.9, p.y * 2.3)) - 0.5) * 0.34 + (soft(p * vec2(6.0, 9.0) + 9.0) - 0.5) * 0.10;
    vec2  q = vec2(p.x + wander * down, p.y);
    float ropes = streak(q, vec2(5.0, 6.0), pixel);
    float strands = streak(q + 17.0, vec2(17.0, 15.0), pixel);
    float big = clumps(q, vec2(6.5, 8.0), pixel), small = clumps(q + 31.0, vec2(19.0, 21.0), pixel);
    float beads = streak(q + 5.0, vec2(70.0, 60.0), pixel);
    float torn = 0.22 * ropes + 0.12 * strands + 0.36 * big + 0.24 * small + 0.14 * beads;
    return vec2(mix(0.6 * ropes + 0.4 * strands, torn, smoothstep(0.02, 0.45, down)), torn);
}

/// Shader entry
void main() {
    vec2  p = vec2(inSheet.x + 40.0, mod(inSheet.y, 512.0));
    float down = inSheet.z, thick = inSheet.w;
    float pixel = fwidth(inSheet.x) + 1e-5;
    float e = 0.010;
    vec2  s = sheet(p, down, pixel);
    vec2  back = sheet(p * vec2(1.0, 0.93) + vec2(23.0, 7.0), down, pixel); // the sheet has a far side
    float hx = sheet(p + vec2(e, 0.0), down, pixel).x - s.x, hy = sheet(p + vec2(0.0, e), down, pixel).x - s.x;
    // The thinner it is, the more of it has let go.
    float tearing = smoothstep(0.010, 0.0010, thick) * smoothstep(0.10, 1.0, down);
    float half_ = 0.5 * pc.from.w;
    float rim = smoothstep(half_, half_ - 0.03 - 0.22 * down * s.y, abs(inSheet.x));
    float hold = 0.46 * tearing;
    float near = smoothstep(hold - 0.10, hold + 0.16, s.y), far = smoothstep(hold - 0.10, hold + 0.16, back.y);
    float body = (1.0 - (1.0 - near) * (1.0 - 0.6 * far)) * rim;
    if (body < 0.01) discard;
    vec3  V = normalize(ubo.cameraPos.xyz - inPos);
    vec3  N = normalize(inNormal);
    vec3  along = cross(N, inAcross);
    N = normalize(N - (inAcross * hx * 2.4 + along * hy) * (0.5 + 1.1 * down));
    if (dot(N, V) < 0.0) N = -N;
    float NdotV = max(dot(N, V), 0.03);
    float F = 0.02 + 0.98 * pow(1.0 - NdotV, 5.0);

    vec2  here = gl_FragCoord.xy / pc.target;
    vec3  bent = mat3(ubo.view) * N;
    float away = distance(ubo.cameraPos.xyz, inPos);
    vec2  uv = here + vec2(bent.x, -bent.y) * vec2(ubo.proj[0][0], abs(ubo.proj[1][1])) * 0.05 / max(away, 0.6);
    if (!insideView(uv) || viewDistance(rawDepth(uv)) < away * 0.92) uv = here;
    vec3  behind = decodeScene(textureLod(sceneMap, uv, 0.0).rgb);
    vec3  clear = decodeScene(textureLod(sceneMap, here, 0.0).rgb);

    vec3  L = toSun();
    vec3  sky = skyLight(inPos);
    vec3  sun = sunLight() * sunSeen(inPos);
    float most = float(textureQueryLevels(prefilterMap) - 1);
    vec3  R = reflect(-V, N);
    SkyAmbient a = skyAmbient(inPos, N, N, R);
    vec3  seen = textureLod(prefilterMap, vec3(R.x, -R.y, R.z), 0.15 * most).rgb;
    if (lighting.skyShade.w > 0.0) seen = mix(seen, dreamSky(R, L, 0.0), dreamPart());
    vec3  mirrored = (seen * a.specular +
                      a.bounce * (1.0 - a.specular)) * lighting.ambientIntensity * (1.0 - lighting.skyShade.rgb);
    vec3  light = mix(behind * vec3(0.90, 0.95, 0.95), mirrored, F);

    /// Air
    // Beaten in as it falls: ropes turn white first, and hide what is behind.
    float beaten = smoothstep(0.04, 0.60, down);
    float dense = beaten * (2.4 * smoothstep(0.22, 0.62, s.y) + 1.0 * smoothstep(0.25, 0.70, back.y) + 0.20);
    float air = 1.0 - exp(-1.5 * dense);
    float front = abs(dot(N, L)), through = 0.35 + 0.65 * pow(max(dot(-V, L), 0.0), 3.0);
    float pit = mix(0.50, 1.15, smoothstep(0.15, 0.62, s.y)); // between ropes it is darker
    vec3  lamps = lampLight(inPos);
    vec3  white = mix(huesOf(behind), vec3(1.0), 0.45) * 0.90 * pit *
                  (sky * 1.10 + a.bounce * 0.55 + lamps * 1.6 + sun * mix(through, front, 0.6) * 0.32);
    light = mix(light, white, air);
    float glint = pow(max(dot(N, normalize(V + L)), 0.0), 180.0) * 12.0;
    light += sun * glint * (1.0 - 0.8 * air);
    outColor = vec4(encodeScene(mix(clear, light, body)), 1.0);
}
