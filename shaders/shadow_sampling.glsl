/// shadow_sampling.glsl — cascaded directional shadow lookup
// The includer must first include lighting.glsl.

#ifndef SHADOW_FILTER_TAPS
#define SHADOW_BLOCKER_TAPS 16
#define SHADOW_FILTER_TAPS  32
#endif
const float SHADOW_MIN_RADIUS   = 1.5;  // texels
const float SHADOW_MAX_RADIUS   = 40.0; // texels

// Interleaved gradient noise (Jimenez 2014): decorrelates neighbouring kernels.
float shadowNoise(vec2 pixel) {
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

vec2 shadowVogel(int i, int count, float phi) {
    float r     = sqrt((float(i) + 0.5) / float(count));
    float theta = float(i) * 2.39996323 + phi;
    return r * vec2(cos(theta), sin(theta));
}

vec2 shadowTile(int cascade) {
    return vec2(cascade % SHADOW_GRID, cascade / SHADOW_GRID) / float(SHADOW_GRID);
}

// For things too small or too many for a penumbra: atlas position and depth of a
// point in the finest map that holds it, z >= 1 where nothing can shade it.
vec3 shadowAtlas(vec3 p, out int cascade) {
    for (cascade = 0; cascade < SHADOW_CASCADES; cascade++) {
        vec3 s = (lighting.cascadeSpace[cascade] * vec4(p, 1.0)).xyz;
        if (max(abs(s.x), abs(s.y)) <= 0.97 && (s.z < 1.0 || cascade == SHADOW_CASCADES - 1))
            return vec3((s.xy * 0.5 + 0.5) / float(SHADOW_GRID) + shadowTile(cascade), s.z);
    }
    cascade = 0;
    return vec3(0.0, 0.0, 1.0);
}

float sampleShadowCascade(int cascade, vec3 worldPos, vec3 Ng, float NdotL) {
    mat4  M        = lighting.cascadeSpace[cascade];
    float texel    = lighting.cascadeTexelWorld[cascade];
    float range    = lighting.cascadeDepthRange[cascade];
    float atlasPx  = lighting.shadowParams.y; // 1 / atlas resolution
    float tilePx   = float(SHADOW_GRID) * atlasPx; // 1 / tile resolution

    // Offset along the geometric normal by a texel-proportional distance only:
    // small scenes keep contact shadows because no world-space constant exists.
    float sinTheta = sqrt(clamp(1.0 - NdotL * NdotL, 0.0, 1.0));
    vec3  p = (M * vec4(worldPos + Ng * texel * (0.5 + 1.5 * sinTheta), 1.0)).xyz;
    if (p.z >= 1.0) return 1.0;

    // Receiver plane in tile UV space, so wide kernels do not self-shadow.
    vec3 rowX = vec3(M[0].x, M[1].x, M[2].x);
    vec3 rowY = vec3(M[0].y, M[1].y, M[2].y);
    vec3 rowZ = vec3(M[0].z, M[1].z, M[2].z);
    vec3 n = vec3(dot(rowX, Ng) / dot(rowX, rowX),
                  dot(rowY, Ng) / dot(rowY, rowY),
                  dot(rowZ, Ng) / dot(rowZ, rowZ));
    vec2 dzduv = -2.0 * n.xy / min(n.z, -1e-6);
    // Limit to a ~80 degree plane; steeper receivers are nearly unlit anyway.
    float maxSlope = 6.0 * texel / (tilePx * range);
    float slope    = length(dzduv);
    dzduv *= min(1.0, maxSlope / max(slope, 1e-9));

    vec2 uv    = p.xy * 0.5 + 0.5;
    const float SIDE = 1.0 / float(SHADOW_GRID);
    vec2 tile  = shadowTile(cascade);
    vec2 lo    = tile + 1.5 * atlasPx;
    vec2 hi    = tile + SIDE - 1.5 * atlasPx;
    float phi  = shadowNoise(gl_FragCoord.xy) * 6.28318531;
    float zRef = p.z - 0.5 * texel / range;

    float radius = SHADOW_MIN_RADIUS;
    const int FEW = min(16, SHADOW_FILTER_TAPS); // enough for a narrow edge
    int   taps   = FEW;
    if (lighting.shadowParams.z > 0.5) {
        // Contact hardening: penumbra grows with receiver-to-blocker distance.
        float tanHalf = lighting.shadowParams.x;
        float search  = clamp(p.z * range * tanHalf / texel,
                              SHADOW_MIN_RADIUS, SHADOW_MAX_RADIUS);
        float sum = 0.0, count = 0.0;
        // Straight ahead first: a wide search may step over a thin thing.
        float ahead = textureLod(shadowDepthMap, clamp(tile + uv * SIDE, lo, hi), 0.0).r;
        if (ahead < zRef) { sum = ahead; count = 1.0; }
        for (int i = 0; i < SHADOW_BLOCKER_TAPS; i++) {
            vec2  d = shadowVogel(i, SHADOW_BLOCKER_TAPS, phi) * search * tilePx;
            float z = textureLod(shadowDepthMap,
                                 clamp(tile + (uv + d) * SIDE, lo, hi), 0.0).r;
            if (z < zRef + dot(d, dzduv)) { sum += z; count += 1.0; }
        }
        if (count == 0.0) return 1.0;
        float gap = max(p.z - sum / count, 0.0) * range;
        radius = clamp(gap * tanHalf / texel, SHADOW_MIN_RADIUS, search);
        taps   = radius > 3.0 ? SHADOW_FILTER_TAPS : FEW;
    }

    float vis = 0.0;
    for (int i = 0; i < taps; i++) {
        vec2 d = shadowVogel(i, taps, phi) * radius * tilePx;
        vis += textureLod(shadowMap, vec3(clamp(tile + (uv + d) * SIDE, lo, hi),
                                          zRef + dot(d, dzduv)), 0.0);
    }
    return vis / float(taps);
}

// Ng is the geometric (not normal-mapped) surface normal.
float shadowVisibility(vec3 worldPos, vec3 Ng, vec3 L) {
    float NdotL  = dot(Ng, L);
    float facing = smoothstep(0.0, 0.05, NdotL); // back faces shadow themselves
    if (facing <= 0.0) return 1.0 - lighting.shadowParams.w;

    // Pick the finest map containing the point. This is independent of view
    // depth, so split viewports sharing one atlas resolve correctly too.
    const float BAND = 0.1;
    float vis = 1.0;
    for (int i = 0; i < SHADOW_CASCADES; i++) {
        vec3  c    = (lighting.cascadeSpace[i] * vec4(worldPos, 1.0)).xyz;
        // Behind the last thing a map was drawn for it knows nothing: ask the next.
        if (c.z >= 0.9999 && i < SHADOW_CASCADES - 1) continue;
        float edge = max(abs(c.x), abs(c.y)) + 2.0 * SHADOW_MAX_RADIUS * float(SHADOW_GRID) * lighting.shadowParams.y;
        if (edge >= 1.0) continue;
        vis = sampleShadowCascade(i, worldPos, Ng, NdotL);
        float blend = smoothstep(1.0 - BAND, 1.0, edge);
        if (blend > 0.0) {
            float next = 1.0; // past the last cascade shadows fade to lit
            if (i < SHADOW_CASCADES - 1) next = sampleShadowCascade(i + 1, worldPos, Ng, NdotL);
            vis = mix(vis, next, blend);
        }
        break;
    }
    return mix(1.0, vis * facing, lighting.shadowParams.w);
}

#if SHADOW_CASCADES > 1
/// Glass
// What is left of white sunlight after the glass between it and a point.
vec3 glassTint(vec3 worldPos, float taps) {
    if (lighting.reflections.y <= 0.0) return vec3(1.0);
    int  cascade;
    vec3 s = shadowAtlas(worldPos, cascade);
    if (s.z >= 1.0) return vec3(1.0);
    float texel = lighting.cascadeTexelWorld[cascade], range = lighting.cascadeDepthRange[cascade];
    float px = lighting.shadowParams.y, near = s.z - 0.02 / range;
    vec4  here = textureLod(glassMap, s.xy, 0.0);
    if (taps < 2.0) return here.a < near ? here.rgb : vec3(1.0);
    float gap = here.a < 1.0 ? max(s.z - here.a, 0.0) * range : 3.0;
    float radius = clamp(gap * lighting.shadowParams.x / texel, 1.0, 14.0);
    float phi = shadowNoise(gl_FragCoord.xy) * 6.28318531;
    vec2  tile = shadowTile(cascade), lo = tile + px, hi = tile + 1.0 / float(SHADOW_GRID) - px;
    vec3  sum = vec3(0.0);
    for (float i = 0.0; i < taps; i++) {
        vec4 g = textureLod(glassMap, clamp(s.xy + shadowVogel(int(i), int(taps), phi) * radius * px, lo, hi), 0.0);
        sum += g.a < near ? g.rgb : vec3(1.0);
    }
    return sum / taps;
}
#endif
