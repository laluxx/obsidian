#version 460
/// water.frag — the surface, from either side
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
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inFlat;
layout(location = 2) in float inStand;
layout(location = 0) out vec4 outColor;

/// Shape

// Rafts of bubbles: distance to the nearest walls between random cells.
float bubbles(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    float a = 8.0, b = 8.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            ivec2 o = ivec2(x, y);
            vec2  d = vec2(o) + hash2(i + o) - f;
            float l = dot(d, d);
            if (l < a) { b = a; a = l; } else b = min(b, l);
        }
    return sqrt(b) - sqrt(a);
}
// How thick foam lies: it tears from rafts to lace to threads as `amount` goes.
float foamThick(vec2 xz, float amount, float away) {
    float t = pc.time;
    // Pulled about by what is under it, so that no two holes are of one size.
    vec2  pull = vec2(cloudy(xz * 0.55 + t * 0.021), cloudy(xz * 0.55 + 31.0 - t * 0.017)) - 0.5;
    vec2  tug = vec2(soft(xz * 3.1 + t * 0.06), soft(xz * 3.1 + 11.0 - t * 0.05)) - 0.5;
    vec2  p = xz + pull * 1.1 + tug * 0.15;
    float fine = 1.0 - smoothstep(6.0, 34.0, away), finer = 1.0 - smoothstep(1.5, 9.0, away);
    float patchy = cloudy(p * 0.9 + 3.0);
    float lace = 1.0 - smoothstep(0.0, 0.55, bubbles(p * 2.3));
    float mesh = 1.0 - smoothstep(0.0, 0.60, bubbles(p * 7.1 + pull * 4.0));
    float fizz = finer > 0.0 ? 1.0 - smoothstep(0.0, 0.7, bubbles(p * 31.0)) : 0.4;
    float body = 0.40 * patchy + mix(0.15, 0.30 * lace, fine) + mix(0.12, 0.24 * mesh, fine) +
                 mix(0.05, 0.12 * fizz, finer);
    // Walls between bubbles stand highest, and last longest.
    return max(body - (1.0 - clamp(amount, 0.0, 1.0)) * 0.90, 0.0) * smoothstep(0.0, 0.25, amount);
}
// The same, carried off by the current: two copies, each let go in turn.
float foamCarried(vec2 xz, float amount, float away) {
    vec2  d = xz - pc.body.spring.xy;
    float r = pc.body.spring.w;
    vec2  flow = SEA ? vec2(0.0) : d * 2.0 * pc.body.spring.z * r / (dot(d, d) + r * r);
    if (dot(flow, flow) < 1e-3) return foamThick(xz, amount, away);
    const float LIFE = 0.9;
    float turn = pc.time / LIFE, a = fract(turn), b = fract(turn + 0.5);
    float one = foamThick(xz - flow * a * LIFE + 13.7 * mod(floor(turn), 32.0), amount, away);
    float two = foamThick(xz - flow * b * LIFE + 5.3 * mod(floor(turn + 0.5), 32.0) + 71.0, amount, away);
    float w = abs(2.0 * a - 1.0);
    return mix(one, two, w);
}

// Rings where drops have just fallen: the slope they give.
vec2 rings(vec2 xz, float rain) {
    vec2 sum = vec2(0.0);
    for (int layer = 0; layer < 4; layer++) {
        float size = 0.15 + 0.07 * float(layer), life = 0.75;
        vec2  p = xz / size + float(layer) * 17.3;
        ivec2 i = ivec2(floor(p));
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++) {
                ivec2 c = i + ivec2(x, y);
                float t = pc.time / life + hash(c + 311);
                float age = fract(t);
                ivec2 now = c + int(mod(floor(t), 4096.0)) * ivec2(7919, 104729);
                if (hash(now) > rain * 0.85) continue;
                vec2  d = (p - vec2(c) - 0.2 - 0.6 * hash2(now + 57)) * size;
                float r = length(d), front = age * life * 0.27, off = r - front;
                float wave = sin(off * 420.0) * exp(-off * off * 5200.0);
                sum += d / max(r, 1e-3) * wave * (1.0 - age) * (1.0 - age) * smoothstep(0.0, 0.05, age);
            }
    }
    return sum * 0.55;
}

/// Optics

float fresnel(float c, float eta) { // unpolarised, exact; eta = n through / n from
    float g2 = eta * eta - 1.0 + c * c;
    if (g2 <= 0.0) return 1.0;
    float g = sqrt(g2);
    float a = (g - c) / (g + c), b = (c * (g + c) - 1.0) / (c * (g - c) + 1.0);
    return 0.5 * a * a * (1.0 + b * b);
}

// Follows a ray through what the screen shows. a = 1 when it met something.
vec4 screenTrace(vec3 from, vec3 dir, float reach) {
    float before = 0.0;
    const int STEPS = 36;
    for (int i = 0; i < STEPS; i++) {
        float a = (float(i) + 0.68) / float(STEPS);
        float t = reach * a * a;
        vec3  s = project(from + dir * t);
        if (s.z < 0.05 || !insideView(s.xy)) return vec4(0.0);
        float raw = rawDepth(s.xy);
        float behind = s.z - viewDistance(raw);
        if (raw < 1.0 && behind > 0.0 && behind < max((t - before) * 1.6, 0.12)) {
            float lo = before, hi = t;
            for (int k = 0; k < 6; k++) {
                float m = 0.5 * (lo + hi);
                vec3  q = project(from + dir * m);
                if (q.z > viewDistance(rawDepth(q.xy))) hi = m; else lo = m;
            }
            s = project(from + dir * hi);
            vec2  edge = abs(toNdc(s.xy));
            float sure = 1.0 - smoothstep(0.80, 0.98, max(edge.x, edge.y));
            return vec4(decodeScene(textureLod(sceneMap, s.xy, 0.0).rgb), sure);
        }
        before = t;
    }
    return vec4(0.0);
}

vec3 skyIn(vec3 p, vec3 dir, float rough) {
    float most = float(textureQueryLevels(prefilterMap) - 1);
    vec3  e = textureLod(prefilterMap, vec3(dir.x, -dir.y, dir.z), rough * most).rgb;
    SkyAmbient sky = skyAmbient(p, vec3(0.0, 1.0, 0.0), vec3(0.0, 1.0, 0.0), dir);
    vec3 seen = e * lighting.ambientIntensity * (1.0 - lighting.skyShade.rgb);
    if (lighting.skyShade.w > 0.0)
        seen = mix(seen, dreamSky(dir, toSun(), rough < 0.08 ? 1.0 : 0.0), dreamPart());
    return seen * sky.specular + sky.bounce * (1.0 - sky.specular) * lighting.ambientIntensity * (1.0 - lighting.skyShade.rgb);
}

/// Shader entry
void main() {
    vec3  eye = ubo.cameraPos.xyz;
    vec3  V = normalize(eye - inPos);
    float away = distance(eye, inPos);
    vec2  slope = vec2(0.0);
    float foam = 0.0, air = 0.0, lost = 0.0, high = 0.0, crest = 0.0;
    float still = 60.0;
    if (SEA) {
        still = bedDepth(inFlat);
        if (still < -0.4) discard; // well inland
        float fold = 0.0;
        for (int c = 0; c < 3; c++) {
            vec3 uv = vec3(inFlat / pc.body.tiles[c], c);
            vec4 s = texture(slopeMap, uv);
            slope += s.xy * inStand;
            lost  += max(s.w - dot(s.xy, s.xy), 0.0); // slopes too fine for this distance
            foam  += texture(waveMap, uv).w;
        }
        high = inPos.y - pc.body.shape.x;
        foam *= inStand * pc.body.absorb.w;
        if (still < SURF_DEEP) { // it comes in, breaks, and leaves its lace behind
            const float e = 0.14;
            float bed = bedSmooth(inFlat);
            vec3  breaker = surf(inFlat, bed);
            slope += vec2(surf(inFlat + vec2(e, 0.0), bedSmooth(inFlat + vec2(e, 0.0))).x - breaker.x,
                          surf(inFlat + vec2(0.0, e), bedSmooth(inFlat + vec2(0.0, e))).x - breaker.x) / e;
            float film = max(still + high, 0.0);
            float torn = 0.75 + 0.5 * soft(inFlat * 0.8);
            foam = max(foam, breaker.y * torn * 0.86);
            foam = max(foam, (1.0 - smoothstep(0.0, 0.075, film)) * 0.95);  // the running edge
            foam = max(foam, (1.0 - smoothstep(0.1, 0.9, film)) * 0.42);
            crest = breaker.z;
        }
    } else {
        vec4 s = poolSurface(inFlat, slope);
        foam = s.z * pc.body.absorb.w;
        air = s.w * pc.body.absorb.w;
        high = s.x;
        vec3 uv = vec3(inFlat / pc.body.tiles.z, 2.0);
        // The wind comes in paws: here it is ruffled, there it lies like glass.
        float gust = 0.35 + 1.3 * smoothstep(0.25, 0.75, cloudy(inFlat * 0.42 - pc.time * vec2(0.16, 0.09)));
        float w = pc.body.shape.w * gust;
        vec4  d = texture(slopeMap, uv);
        mat2  turned = mat2(0.80, 0.60, -0.60, 0.80);
        vec4  fine = texture(slopeMap, vec3(turned * inFlat / (pc.body.tiles.z * 0.31), 2.0));
        vec2  small = d.xy + transpose(turned) * fine.xy * 0.55;
        slope += small * w;
        if (pc.body.tiles.w > 0.0)
            slope += rings(inFlat, pc.body.tiles.w) * (1.0 - smoothstep(6.0, 16.0, distance(ubo.cameraPos.xyz, inPos)));
        lost   = (max(d.w - dot(d.xy, d.xy), 0.0) + 0.3 * max(fine.w - dot(fine.xy, fine.xy), 0.0)) * w * w;
    }
    vec3  up = normalize(vec3(-slope.x, 1.0, -slope.y));
    bool  below = pc.below > 0.5;
    vec3  N = below ? -up : up;
    float NdotV = dot(N, V);
    if (NdotV < 0.02) { // a wave's far side is never seen; lean it back
        N = normalize(N + V * (0.02 - NdotV));
        NdotV = max(dot(N, V), 0.02);
    }
    float alpha = clamp(sqrt(pc.body.shape.z * pc.body.shape.z + 2.0 * lost), 0.012, 0.6);
    vec3  L = toSun();
    float seen = sunSeen(inPos + vec3(0.0, 0.03, 0.0));
    vec3  sky = skyLight(inPos);
    vec3  sun = sunLight() * seen;
    vec2  here = gl_FragCoord.xy / pc.target;
    vec3  R = reflect(-V, N);

    /// What comes through
    float F = fresnel(NdotV, below ? 1.0 / WATER_IOR : WATER_IOR);
    vec3  T = refract(-V, N, below ? WATER_IOR : 1.0 / WATER_IOR);
    vec3  through = vec3(0.0), mirrored;
    if (!below) {
        float raw = rawDepth(here);
        vec3  Q = worldAt(here, raw);
        float straight = raw >= 1.0 ? 200.0 : distance(Q, inPos);
        float guess = min(straight, max(inPos.y - Q.y, 0.05) / max(-T.y, 0.15));
        // Ask again where the bent ray lands: two rounds settle it.
        vec2 uv = here;
        for (int k = 0; k < 2; k++) {
            vec3  s = project(inPos + T * guess);
            if (!insideView(s.xy)) break;
            float r = rawDepth(s.xy);
            vec3  q = worldAt(s.xy, r);
            if (viewDistance(r) < viewDistance(gl_FragCoord.z) - 0.02 || q.y > inPos.y + 0.03) break; // in front
            uv = s.xy;
            Q = q;
            raw = r;
            guess = min(raw >= 1.0 ? 200.0 : distance(q, inPos), 200.0);
        }
        float path = raw >= 1.0 ? 200.0 : distance(Q, inPos);
        float down = max(pc.body.shape.x - Q.y, 0.0);
        // Deeper than the edge of a thin sheet, light has crossed twice.
        vec3  dim = exp(-extinction() * (path + 0.8 * down / max(L.y, 0.35)));
        vec3  light = decodeScene(textureLod(sceneMap, uv, 0.0).rgb);
        float lit = sunSeen(Q + vec3(0.0, 0.04, 0.0)) * step(0.001, lighting.sun.color.w) * smoothstep(0.02, 0.2, L.y);
        light *= mix(vec3(1.0), caustics(Q), max(0.80 * lit, 0.26)); // the sky gathers too, softly
        // Wet things are darker: light is caught under their film.
        light *= mix(1.0, 0.82, smoothstep(0.0, 0.05, down));
        vec3 body = glow(sky, sun, dot(-V, L));
        // Crests are thin, and glow with the sun behind them.
        if (SEA) body += pc.body.scatter.rgb * sun * (1.8 + 3.0 * crest) * max(high, 0.0) * pow(clamp(dot(-V, L) * 0.5 + 0.5, 0.0, 1.0), 4.0);
        through = light * dim + body * (1.0 - exp(-extinction() * path));
        vec3 dir = vec3(R.x, max(R.y, 0.015), R.z);
        mirrored = skyIn(inPos, dir, alpha * 0.7);
        if (alpha < 0.35) {
            vec4 met = screenTrace(inPos + N * 0.015, dir, clamp(away * 1.5, 6.0, 40.0));
            mirrored = mix(mirrored, met.rgb, met.a);
        }
    } else {
        // Snell's window: the whole world above within 48.6 degrees, squeezed.
        if (F < 0.999) {
            through = skyIn(inPos, T, 0.0);
            vec3 s = project(inPos + T * 6.0);
            if (s.z > 0.05 && insideView(s.xy)) {
                vec4 met = screenTrace(inPos + T * 0.03, T, 30.0);
                through = mix(through, met.rgb, met.a);
            }
            float d = clamp(dot(T, L), 0.0, 1.0);
            through += sun * (pow(d, 1800.0) * 40.0 + pow(d, 60.0) * 0.6);
        }
        vec4 met = screenTrace(inPos + N * 0.02, R, 20.0);
        // Off the screen: guess from the bed where the ray would land, as near as it shows.
        float drop = max(pc.body.shape.y, 0.1) / max(-R.y, 0.12);
        vec3  floor_ = project(inPos + R * min(drop, 25.0));
        vec2  shown = toTarget(clamp(toNdc(floor_.xy), vec2(-0.97), vec2(0.97)));
        vec3  bed = floor_.z > 0.05 ? decodeScene(textureLod(sceneMap, shown, 0.0).rgb) : sky * 0.4;
        vec3  dim = exp(-extinction() * min(drop, 25.0));
        vec3  guess = SEA ? glow(sky, sun, dot(R, L)) : mix(glow(sky, sun, dot(R, L)), bed, dim);
        mirrored = mix(guess, met.rgb, met.a);
    }

    /// Sun on the facets
    vec3  H = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0), NdotL = max(dot(N, L), 0.0);
    float a2 = alpha * alpha;
    float D = a2 / (3.14159 * pow(NdotH * NdotH * (a2 - 1.0) + 1.0, 2.0));
    float G = 0.5 / max(mix(2.0 * NdotL * NdotV, NdotL + NdotV, alpha), 1e-3);
    vec3  glint = below ? vec3(0.0) : sun * min(D * G * fresnel(max(dot(V, H), 0.0), WATER_IOR), 400.0) * NdotL;

    vec3 light = mix(through, mirrored, F) + glint;

    /// Foam
    if (foam > 0.004 || air > 0.004) {
        vec3  lamps = lampLight(inPos + vec3(0.0, 0.02, 0.0));
        // Air beaten under turns it milky, in billows that roll as they rise.
        float billow = cloudy(inFlat * 1.7 + slope * 0.5 + pc.time * vec2(0.13, -0.11)) * 0.9 +
                       cloudy(inFlat * 4.3 - pc.time * vec2(0.21, 0.17)) * 0.6;
        float cloud = 1.0 - exp(-(1.9 * air + 0.55 * min(foam, 1.0)) * billow * billow * (SEA ? 0.8 : 1.5));
        vec3  within = sky * 0.75 + sun * 0.22 * max(L.y, 0.0) + lamps * 0.8;
        vec3  hue = huesOf(through), bare = light;
        float grey = dot(pc.body.scatter.rgb, vec3(0.33)) * 2.4 + 0.30;
        light = mix(light, (pc.body.scatter.rgb * 1.6 + hue * grey) * within, cloud * (1.0 - 0.7 * F) * 0.8);
        // On top it floats as bubbles do: thick rafts are white, thin ones a veil.
        float thick = foamCarried(inFlat, foam, away);
        if (thick > 0.001) {
            vec2  lean = normalize(L.xz + vec2(1e-3, 0.0)) * (0.012 + 0.002 * away);
            float next = foamCarried(inFlat + lean, foam, away);
            float slant = clamp((thick - next) / length(lean) * 0.05, -0.8, 0.8); // towards the sun or away
            // Many walls scatter all colours alike; one or two still show the water.
            float walls = 1.0 - exp(-thick * 3.2), hide = 1.0 - exp(-thick * 6.0);
            vec3  tint = mix(hue * 0.72, mix(hue, vec3(1.0), 0.62) * 0.86, walls);
            float open_ = mix(0.62, 1.12, smoothstep(0.05, 0.70, thick)); // pits see less sky
            vec3  lit = (sky * 1.25 + lamps * 1.6) * open_ * (1.0 + 0.25 * slant) +
                        sun * 0.318 * clamp(0.25 + 0.75 * max(dot(up, L), 0.0) + 0.55 * slant, 0.0, 1.2);
            // Wet films mirror the room, and let through what glows beneath.
            vec3  raft = tint * lit + bare * 0.30 * (1.0 - walls) + mirrored * F * 0.6 + glint * 0.12;
            light = mix(light, raft, hide * (below ? 0.35 : mix(0.55, 0.88, walls)));
        }
    }
    // Where it touches something it climbs a little, and catches the sky.
    if (!SEA && !below) {
        float raw = rawDepth(here);
        float touch = distance(worldAt(here, raw), inPos) * NdotV;
        light += sky * 0.22 * smoothstep(0.012, 0.0, touch) * step(raw, 0.99999);
    }
    // It thins to nothing where it meets the sand.
    float edge = SEA ? smoothstep(-0.02, 0.05, still + high) : 1.0;
    if (edge < 1.0 && !below) light = mix(decodeScene(textureLod(sceneMap, here, 0.0).rgb), light, edge);
    outColor = vec4(encodeScene(light), 1.0);
}
