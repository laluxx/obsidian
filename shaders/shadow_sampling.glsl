/// shadow_sampling.glsl — cascaded directional shadow lookup
// Shared by pbr.frag and sdf.frag. The includer must first declare
// `lighting` (LightingUBO), `shadowMap` (comparison) and `shadowDepthMap`.

const int   SHADOW_BLOCKER_TAPS = 16;
const int   SHADOW_FILTER_TAPS  = 32;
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

float sampleShadowCascade(int cascade, vec3 worldPos, vec3 Ng, float NdotL) {
    mat4  M        = lighting.cascadeSpace[cascade];
    float texel    = lighting.cascadeTexelWorld[cascade];
    float range    = lighting.cascadeDepthRange[cascade];
    float atlasPx  = lighting.shadowParams.y; // 1 / atlas resolution
    float tilePx   = 2.0 * atlasPx;           // 1 / tile resolution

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
    vec2 tile  = vec2(cascade & 1, cascade >> 1) * 0.5;
    vec2 lo    = tile + 1.5 * atlasPx;
    vec2 hi    = tile + 0.5 - 1.5 * atlasPx;
    float phi  = shadowNoise(gl_FragCoord.xy) * 6.28318531;
    float zRef = p.z - 0.5 * texel / range;

    float radius = SHADOW_MIN_RADIUS;
    int   taps   = 16;
    if (lighting.shadowParams.z > 0.5) {
        // Contact hardening: penumbra grows with receiver-to-blocker distance.
        float tanHalf = lighting.shadowParams.x;
        float search  = clamp(p.z * range * tanHalf / texel,
                              SHADOW_MIN_RADIUS, SHADOW_MAX_RADIUS);
        float sum = 0.0, count = 0.0;
        for (int i = 0; i < SHADOW_BLOCKER_TAPS; i++) {
            vec2  d = shadowVogel(i, SHADOW_BLOCKER_TAPS, phi) * search * tilePx;
            float z = textureLod(shadowDepthMap,
                                 clamp(tile + (uv + d) * 0.5, lo, hi), 0.0).r;
            if (z < zRef + dot(d, dzduv)) { sum += z; count += 1.0; }
        }
        if (count == 0.0) return 1.0;
        float gap = max(p.z - sum / count, 0.0) * range;
        radius = clamp(gap * tanHalf / texel, SHADOW_MIN_RADIUS, search);
        taps   = radius > 3.0 ? SHADOW_FILTER_TAPS : 16;
    }

    float vis = 0.0;
    for (int i = 0; i < taps; i++) {
        vec2 d = shadowVogel(i, taps, phi) * radius * tilePx;
        vis += textureLod(shadowMap, vec3(clamp(tile + (uv + d) * 0.5, lo, hi),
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
    for (int i = 0; i < 4; i++) {
        vec2  c    = abs((lighting.cascadeSpace[i] * vec4(worldPos, 1.0)).xy);
        float edge = max(c.x, c.y) + 2.0 * SHADOW_MAX_RADIUS * 2.0 * lighting.shadowParams.y;
        if (edge >= 1.0) continue;
        vis = sampleShadowCascade(i, worldPos, Ng, NdotL);
        float blend = smoothstep(1.0 - BAND, 1.0, edge);
        if (blend > 0.0) {
            float next = 1.0; // past the last cascade shadows fade to lit
            if (i < 3) next = sampleShadowCascade(i + 1, worldPos, Ng, NdotL);
            vis = mix(vis, next, blend);
        }
        break;
    }
    return mix(1.0, vis * facing, lighting.shadowParams.w);
}
