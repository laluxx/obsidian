/// screen_reflection.glsl — what a polished surface mirrors of the last frame
// The includer declares `ubo` and lighting.glsl. A ray is followed through the
// depth of the frame before; what it meets is read from that frame, the blurrier
// the rougher the surface and the longer the way.

const int   REFLECT_STEPS = 40;
const float REFLECT_REACH = 26.0; // metres
const float REFLECT_ROUGH = 0.52; // beyond this only the light volume answers

// The last ray of this pixel: lacquer mirrors along nearly the same one as what
// is under it, so it is followed once. xy = where on screen, z = how far away, w
// = pixels walked; w < 0 for nothing met.
vec3 metAlong = vec3(0.0);
vec4 met;
float metKnown;

vec4 reflected(float roughness, float known, float away) {
    if (met.w < 0.0 || known <= 0.0) return vec4(0.0);
    // The lobe of a rough surface, as wide as it has become by then.
    float wide = roughness * roughness * 1.5 * met.w * clamp(away / max(met.z, 0.1), 0.4, 1.5);
    float lod  = log2(max(wide, 0.5)); // the blurred picture starts at half size
    vec3  sharp = decodeScene(textureLod(lastScene, met.xy, 0.0).rgb);
    vec3  c = sharp;
    if (lighting.reflections.x > 1.5) {
        vec3 soft = textureLod(lastBlurred, met.xy, clamp(lod, 0.0, lighting.reflections.x - 2.0)).rgb;
        // A lamp in front of what was met is not beside it: its glow would ring a hole here.
        float own = max(sharp.r, max(sharp.g, sharp.b)), lent = max(soft.r, max(soft.g, soft.b));
        soft *= min(1.0, (own * 2.5 + 0.01) / max(lent, 1e-4));
        c = mix(sharp, soft, smoothstep(-0.8, 0.6, lod));
    }
    return vec4(min(c, vec3(24.0)), known * metKnown);
}

// rgb = radiance, a = how much of it is known.
vec4 screenReflection(vec3 from, vec3 Ng, vec3 R, float roughness) {
    if (lighting.reflections.x < 1.0 || lighting.hzbValid == 0 || roughness >= REFLECT_ROUGH) return vec4(0.0);
    vec3 V = normalize(ubo.cameraPos.xyz - from);
    float known = smoothstep(REFLECT_ROUGH, 0.36, roughness) * smoothstep(0.92, 0.6, dot(R, V)) * smoothstep(0.0, 0.03, dot(R, Ng));
    if (known <= 0.0) return vec4(0.0);

    float away = length(ubo.cameraPos.xyz - from);
    if (dot(metAlong, R) > 0.997) return reflected(roughness, known, away);
    metAlong = R;
    met = vec4(0.0, 0.0, 0.0, -1.0);
    metKnown = 0.0;
    vec3  o  = from + Ng * (0.004 + 0.0012 * away);
    vec4  c0 = lighting.prev_vp * vec4(o, 1.0);
    vec4  c1 = lighting.prev_vp * vec4(o + R * REFLECT_REACH, 1.0);
    if (c0.w < 0.05) return vec4(0.0);
    float reach = REFLECT_REACH;
    if (c1.w < 0.05) { // stop before the eye
        reach *= (c0.w - 0.05) / (c0.w - c1.w);
        c1 = mix(c0, c1, (c0.w - 0.05) / (c0.w - c1.w));
    }
    vec2 s0 = c0.xy / c0.w, along = c1.xy / c1.w - s0;
    // Leave where the picture ends.
    float whole = 1.0;
    for (int a = 0; a < 2; a++) {
        float end = s0[a] + along[a];
        if (abs(end) > 1.0) whole = min(whole, (sign(end) - s0[a]) / along[a]);
    }
    ivec2 size   = textureSize(lastDepth, 0);
    float pixels = length(along * whole * vec2(size)) * 0.5;
    if (whole <= 0.0 || pixels < 1.0) return vec4(0.0);

    float A = ubo.proj[2][2], B = ubo.proj[3][2];
    // No jitter: nothing averages it out afterwards, and what is met is found exactly below.
    float steps = clamp(pixels, 6.0, float(REFLECT_STEPS));
    float before = 0.0, hit = -1.0;
    float zBefore = c0.w;
    for (int i = 0; i < REFLECT_STEPS; i++) {
        float f = (float(i) + 0.7) / steps;
        if (f > 1.0) break;
        f = whole * f * mix(f, 1.0, 0.35); // finer near the contact
        float z  = 1.0 / mix(1.0 / c0.w, 1.0 / c1.w, f);
        vec2  uv = (s0 + along * f) * 0.5 + 0.5;
        float d  = texelFetch(lastDepth, ivec2(uv * vec2(size)), 0).r;
        float there = B / (d + A);
        float thick = 0.65 + 0.035 * there + abs(z - zBefore) * 1.2;
        if (z > there * 1.0015 && z - there < thick && d < 1.0) {
            // What is seen there has to stand out of the surface the ray left, or it is that surface.
            vec3 seen = ubo.cameraPos.xyz + (o + R * reach * f * z / c1.w - ubo.cameraPos.xyz) * there / z;
            if (dot(seen - from, Ng) > 0.004 + 0.002 * there) { hit = f; break; }
        }
        before  = f;
        zBefore = z;
    }
    if (hit < 0.0) return vec4(0.0);
    for (int i = 0; i < 5; i++) {
        float f  = 0.5 * (before + hit);
        float z  = 1.0 / mix(1.0 / c0.w, 1.0 / c1.w, f);
        vec2  uv = (s0 + along * f) * 0.5 + 0.5;
        float d  = texelFetch(lastDepth, ivec2(uv * vec2(size)), 0).r;
        if (z > B / (d + A) * 1.0015) hit = f; else before = f;
    }
    vec2  at     = s0 + along * hit, uv = at * 0.5 + 0.5;
    float z      = 1.0 / mix(1.0 / c0.w, 1.0 / c1.w, hit);
    float walked = length(along * hit * vec2(size)) * 0.5;
    vec2 edge = smoothstep(vec2(1.0), vec2(0.86), abs(at));
    // Passing far behind something is not meeting it: fade that out.
    float gap = z - B / (texelFetch(lastDepth, ivec2(uv * vec2(size)), 0).r + A);
    metKnown = edge.x * edge.y * smoothstep(1.0, 0.75, hit * float(whole >= 1.0)) *
               (1.0 - smoothstep(0.25, 0.65 + 0.035 * z, gap));
    met = vec4(uv, z, walked);
    return reflected(roughness, known, away);
}
