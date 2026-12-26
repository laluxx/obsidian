/// xray.glsl — the world as a drawing on black, made from depth alone
// It works on everything that is on screen, whoever drew it.

vec3 xrayAt(ivec2 p, vec4 lens, ivec2 size, out float raw) {
    raw = texelFetch(depthMap, clamp(p, ivec2(0), size - 1), 0).r;
    float z = lens.w / (raw + lens.z);
    vec2  ndc = (vec2(p) + 0.5) / vec2(size) * 2.0 - 1.0;
    return vec3(ndc * lens.xy, -1.0) * z;
}
vec3 xrayStyle(int style, vec3 world, vec3 drawn, vec3 at, vec3 N, float metres, bool sky) {
    if (style == 0) return world;
    if (style == 4) return sky ? vec3(0.0) : drawn;
    if (sky) return vec3(0.0);
    vec3  key = normalize(vec3(-0.45, 0.70, 0.55));
    float lit = 0.10 + 0.72 * max(dot(N, key), 0.0) + 0.18 * max(N.z, 0.0);
    if (style == 2) return pow(N * 0.5 + 0.5, vec3(2.2)) * (0.55 + 0.45 * lit);
    if (style == 3) {
        float wide = max(fwidth(metres), 1e-4), t = clamp(log2(1.0 + metres) / 6.0, 0.0, 1.0);
        vec3  c = mix(mix(vec3(1.0, 0.36, 0.05), vec3(0.62, 0.05, 0.40), smoothstep(0.0, 0.5, t)), vec3(0.02, 0.07, 0.30), smoothstep(0.45, 1.0, t));
        float one = abs(fract(metres + 0.5) - 0.5) / wide, ten = abs(fract(metres * 0.1 + 0.5) - 0.5) * 10.0 / wide;
        float thin = (1.0 - smoothstep(0.5, 1.5, one)) * (1.0 - smoothstep(0.15, 0.5, wide));
        float bold = (1.0 - smoothstep(1.0, 2.2, ten)) * (1.0 - smoothstep(1.0, 4.0, wide));
        return c * (0.35 + 0.65 * lit) + vec3(0.30) * thin + vec3(0.9, 0.85, 0.7) * bold;
    }
    // Its own colour, but not its own light.
    float top = max(world.r, max(world.g, world.b));
    vec3  own = mix(vec3(0.42), pow(world / max(top, 1e-3), vec3(1.3)) * 0.62, 0.80 * smoothstep(0.004, 0.05, top));
    return own * lit * 0.62 * mix(1.0, 0.20, smoothstep(15.0, 120.0, metres));
}

// `lens`: what a pixel is in metres at one metre, and depth to metres.
vec3 xray(vec3 world, vec3 drawn, vec4 sweep, vec4 lens) {
    ivec2 p = ivec2(gl_FragCoord.xy), size = textureSize(depthMap, 0);
    float raw, a, b;
    vec3  at = xrayAt(p, lens, size, raw);
    vec3  l = xrayAt(p - ivec2(1, 0), lens, size, a), r = xrayAt(p + ivec2(1, 0), lens, size, b);
    vec3  dx = abs(a - raw) < abs(b - raw) ? at - l : r - at;
    vec3  d = xrayAt(p - ivec2(0, 1), lens, size, a), u = xrayAt(p + ivec2(0, 1), lens, size, b);
    vec3  dy = abs(a - raw) < abs(b - raw) ? at - d : u - at;
    vec3  N = cross(dx, dy);
    N = dot(N, N) > 0.0 ? normalize(N) : vec3(0.0, 0.0, 1.0);
    if (dot(N, at) > 0.0) N = -N;
    bool  sky = raw >= 1.0;
    float metres = length(at);
    float in_ = sky ? sweep.w : 1.0 - smoothstep(sweep.x * 0.94, sweep.x, metres);
    vec3  color = mix(xrayStyle(int(sweep.y), world, drawn, at, N, metres, sky), xrayStyle(int(sweep.z), world, drawn, at, N, metres, sky), in_);
    // The edge it comes with.
    float edge = sky ? 0.0 : exp(-abs(metres - sweep.x * 0.97) / (0.015 * sweep.x + 0.02)) * smoothstep(300.0, 60.0, sweep.x);
    float rim = sky ? 0.0 : smoothstep(0.80, 1.0, metres / max(sweep.x, 1e-3)) * in_ * smoothstep(300.0, 60.0, sweep.x);
    return color + vec3(0.30, 0.75, 1.0) * edge * 0.9 + vec3(0.10, 0.25, 0.45) * rim;
}
