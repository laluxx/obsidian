#version 460
/// water_shore.frag — what water does to dry things beside it: added to them
// Sunlight and lamps thrown up from the surface, and the dark band it wets.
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

// The light a moving surface gathers, 1 on average, softer the further it goes.
float pattern(vec2 w, float far) {
    vec2  uv = SEA ? w / pc.body.tiles.z : (w - pc.body.bounds.xy) / (pc.body.bounds.zw - pc.body.bounds.xy);
    float layer = float(pc.body.grid.z), wide = 0.004 + 0.006 * far;
    float sum = 0.0;
    for (int i = 0; i < 6; i++) {
        float a = float(i) * 2.4;
        sum += textureLod(causticMap, vec3(uv + vec2(cos(a), sin(a)) * wide * sqrt(float(i) / 5.0), layer), 0.0).r;
    }
    return pow(clamp(sum / 6.0, 0.0, 5.0), 1.0 + 1.0 / (1.0 + 0.4 * far));
}
// Lamps lie close under it, so what they throw is spread before it gets far: a
// net near the water, a slow shimmer above, and never rays.
float shimmer(vec2 w, float high) {
    vec2  size = pc.body.bounds.zw - pc.body.bounds.xy;
    float wide = 0.07 + 0.30 * high, sum = 0.0;
    for (int i = 0; i < 14; i++) {
        float a = float(i) * 2.39996;
        vec2  uv = (w + vec2(cos(a), sin(a)) * wide * sqrt((float(i) + 0.5) / 14.0) - pc.body.bounds.xy) / size;
        sum += min(textureLod(causticMap, vec3(uv, float(pc.body.grid.z)), 0.0).r, 4.0);
    }
    return mix(1.0, sum / 14.0, exp(-0.8 * high));
}
bool over(vec2 w) {
    return SEA || (all(greaterThan(w, pc.body.bounds.xy)) && all(lessThan(w, pc.body.bounds.zw)));
}

/// Shader entry
void main() {
    vec2  uv = gl_FragCoord.xy / pc.target;
    float raw = rawDepth(uv);
    if (raw >= 1.0) discard;
    vec3  Q = worldAt(uv, raw);
    float high = Q.y - pc.body.shape.x;
    const float REACH = 7.0;
    if (high < -0.30 || high > REACH) discard;
    if (!SEA) {
        if (any(lessThan(Q.xz, pc.body.room.xy)) || any(greaterThan(Q.xz, pc.body.room.zw))) discard;
        vec2 out_ = max(max(pc.body.bounds.xy - Q.xz, Q.xz - pc.body.bounds.zw), vec2(0.0));
        if (max(out_.x, out_.y) > REACH) discard;
        vec2 slope;
        if (over(Q.xz)) high = Q.y - pc.body.shape.x - poolSurface(Q.xz, slope).x;
    }
    vec2  px = 1.0 / pc.target;
    float d = viewDistance(raw);
    // Of the two neighbours, the one on the same thing.
    float rx = rawDepth(uv + vec2(px.x, 0)), lx = rawDepth(uv - vec2(px.x, 0));
    float ry = rawDepth(uv + vec2(0, px.y)), ly = rawDepth(uv - vec2(0, px.y));
    vec3  dx = abs(viewDistance(rx) - d) < abs(viewDistance(lx) - d) ? worldAt(uv + vec2(px.x, 0), rx) - Q : Q - worldAt(uv - vec2(px.x, 0), lx);
    vec3  dy = abs(viewDistance(ry) - d) < abs(viewDistance(ly) - d) ? worldAt(uv + vec2(0, px.y), ry) - Q : Q - worldAt(uv - vec2(0, px.y), ly);
    vec3  N = normalize(cross(dx, dy) + vec3(0.0, 1e-9, 0.0));
    vec3  eye = ubo.cameraPos.xyz - Q;
    if (dot(N, eye) < 0.0) N = -N;

    vec3  was = decodeScene(textureLod(sceneMap, uv, 0.0).rgb), now = was;
    vec3  tint = was / max(max(was.r, max(was.g, was.b)), 1e-4);
    vec3  albedo = mix(vec3(0.55), tint * 0.75, 0.7);

    /// Thrown up
    if (high > 0.02) {
        vec3 L = toSun(), up = vec3(-L.x, L.y, -L.z), sum = vec3(0.0);
        float facing = max(dot(N, -up), 0.0);
        if (facing > 0.0 && L.y > 0.03 && lighting.sun.color.w > 0.0) {
            vec3 w = Q - up * (high / L.y);
            if (over(w.xz) && (!SEA || bedDepth(w.xz) > 0.05)) {
                float F = 0.02 + 0.98 * pow(1.0 - L.y, 5.0), far = high / L.y;
                float lit = sunSeen(vec3(w.x, pc.body.shape.x + 0.03, w.z));
                // Four times what a still surface gives: ripples lean into it.
                if (lit > 0.0) sum += sunLight() * lit * F * 4.0 * facing * pattern(w.xz, far) * exp(-0.16 * far);
            }
        }
        for (int i = 0; i < lighting.pointLightCount; ++i) { // lamps under water
            vec3  lamp = lighting.pointLights[i].position.xyz;
            float under = pc.body.shape.x - lamp.y;
            if (under < 0.0 || !over(lamp.xz) || SEA) continue;
            vec3  to = lamp - Q;
            float far = length(to), range = max(lighting.pointLights[i].position.w, 1e-3) * 1.6;
            vec2  w = Q.xz + to.xz * (high / (high + under));
            float fall = clamp(1.0 - pow(far / range, 4.0), 0.0, 1.0);
            if (fall <= 0.0 || !over(w)) continue;
            float n = max(dot(N, to / far), 0.0) * 0.8 + 0.2;
            sum += lighting.pointLights[i].color.rgb * lighting.pointLights[i].color.w * n * fall * fall /
                   (far * far + 0.3) * (shimmer(w, high) - 0.55) * 0.9;
        }
        now += max(albedo * sum * 0.318, -0.5 * was);
    }

    /// Wet
    vec2  grain = Q.xz * 3.0 + Q.yy;
    float creep = 0.5 + 0.25 * sin(grain.x * 2.1 + sin(grain.y * 1.7) * 1.3) + 0.25 * sin(grain.y * 5.3 + grain.x);
    if (SEA) {
        float reach = SURF_RUN * (0.80 + 0.25 * creep);
        float dry = -bedSmooth(Q.xz);
        if (abs(Q.y - pc.body.shape.x - dry) < 0.25) {
            float wet = 1.0 - smoothstep(reach * 0.75, reach * 1.12, dry);
            // Sand drinks: darker at once, and for a while it is a mirror.
            float sheet = wet * smoothstep(reach, 0.0, dry);
            vec3  R = reflect(-normalize(eye), vec3(0.0, 1.0, 0.0));
            float F = 0.03 + 0.97 * pow(1.0 - max(normalize(eye).y, 0.0), 5.0);
            vec3  sky = lighting.skyShade.w > 0.0 ? dreamSky(R, toSun(), 0.0) : skyLight(Q);
            now = mix(now * mix(vec3(1.0), vec3(0.50, 0.47, 0.46), wet), sky, F * sheet * 0.85);
        }
    } else if (abs(N.y) < 0.6 && high > -0.05) {
        vec2 at = clamp(Q.xz, pc.body.bounds.xy, pc.body.bounds.zw);
        float beside = 1.0 - smoothstep(0.02, 0.12, distance(at, Q.xz));
        // As high as waves have lately been, and drying upwards; not an outline
        // that follows each of them.
        float above = Q.y - pc.body.shape.x;
        now *= mix(1.0, 0.70, (1.0 - smoothstep(0.02 + 0.03 * creep, 0.10 + 0.09 * creep, above)) * beside);
    }
    vec3 change = encodeScene(now) - encodeScene(was);
    if (dot(abs(change), vec3(1.0)) < 0.0008) discard;
    outColor = vec4(change, 0.0);
}
