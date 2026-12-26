/// dream_sky.glsl — the sky of a world that has no photograph of one
float dreamHash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float dreamNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(dreamHash(i), dreamHash(i + vec2(1, 0)), f.x),
               mix(dreamHash(i + vec2(0, 1)), dreamHash(i + vec2(1, 1)), f.x), f.y);
}
float dreamClouds(vec2 p) {
    float sum = 0.0, weight = 0.5;
    for (int i = 0; i < 6; i++) {
        sum += weight * dreamNoise(p);
        p = mat2(1.6, 1.2, -1.2, 1.6) * p + 5.3;
        weight *= 0.5;
    }
    return sum;
}
// The same sky with everything blurred away, ground included: what lights things.
vec3 dreamGlow(vec3 d, vec3 L) {
    float mu = max(dot(d, L), 0.0), h = d.y * 0.5 + 0.5;
    vec3  up = mix(vec3(1.05, 0.62, 0.66), vec3(0.40, 0.40, 0.72), smoothstep(0.50, 1.0, h));
    vec3  low = mix(vec3(0.42, 0.13, 0.20), vec3(0.80, 0.40, 0.42), smoothstep(0.0, 0.5, h));
    return (d.y > 0.0 ? up : low) + vec3(0.9, 0.42, 0.20) * mu * mu * 0.8;
}
// Towards `d`, with the sun towards `L`; `fine` 0 leaves out what blurs away.
vec3 dreamSky(vec3 d, vec3 L, float fine) {
    float h = max(d.y, 0.0), mu = dot(d, L);
    vec3  sky = mix(vec3(1.22, 0.70, 0.56), vec3(0.78, 0.44, 0.66), smoothstep(0.0, 0.20, h));
    sky = mix(sky, vec3(0.20, 0.27, 0.58), smoothstep(0.12, 0.85, h));
    sky += vec3(1.0, 0.52, 0.28) * (0.55 * pow(max(mu, 0.0), 5.0) + 1.6 * pow(max(mu, 0.0), 60.0));
    if (fine > 0.0) {
        // A pale moon with a ring, always there by day.
        vec3  m = normalize(vec3(-0.35, 0.42, -0.84));
        vec3  a = normalize(cross(m, vec3(0.35, 1.0, 0.1))), b = cross(a, m);
        vec2  q = vec2(dot(d, a), dot(d, b)) / 0.115;
        if (dot(d, m) > 0.0) {
            float r = length(q);
            float disc = 1.0 - smoothstep(0.985, 1.015, r);
            vec3  n = vec3(q, sqrt(max(1.0 - r * r, 0.0)));
            float day = max(dot(n, normalize(vec3(dot(L, a), dot(L, b), 0.35))), 0.0);
            float mark = dreamClouds(q * 2.3 + 11.0);
            vec3  pale = mix(vec3(0.95, 0.72, 0.78), vec3(1.05, 0.95, 0.88), mark);
            vec2  t = vec2(q.x, q.y * 3.6 + q.x * 0.5);
            float ring = length(t);
            float band = smoothstep(1.45, 1.5, ring) * (1.0 - smoothstep(2.25, 2.3, ring)) *
                         (0.55 + 0.45 * dreamNoise(vec2(ring * 24.0, 3.0))) * (1.0 - 0.8 * smoothstep(1.86, 1.89, ring) * (1.0 - smoothstep(1.93, 1.96, ring)));
            float front = q.y * 3.6 + q.x * 0.5 < 0.0 ? 1.0 : 1.0 - disc;
            sky = mix(sky, sky * 0.45 + pale * day * 0.95, disc * 0.85);
            sky += vec3(1.0, 0.80, 0.78) * band * front * 0.42;
        }
        // The first stars, high up.
        vec2  s = d.xz / (0.35 + h) * 90.0;
        float star = dreamHash(floor(s));
        sky += smoothstep(0.988, 1.0, star) * smoothstep(0.55, 0.9, h) * (1.0 - smoothstep(0.05, 0.35, length(fract(s) - 0.5))) * 0.8;
    }
    if (d.y > 0.005) {
        vec2  p = d.xz / (d.y + 0.10) * 0.85;
        float n = dreamClouds(p), lit = dreamClouds(p + normalize(L.xz + 1e-4) * 0.16);
        float cover = smoothstep(0.50, 0.70, n) * smoothstep(0.0, 0.10, d.y);
        float shade = clamp(0.55 + (n - lit) * 3.4, 0.0, 1.0);
        vec3  cloud = mix(vec3(0.62, 0.40, 0.62), vec3(1.65, 1.05, 0.85), shade);
        cloud += vec3(1.2, 0.6, 0.35) * pow(max(mu, 0.0), 8.0) * (1.0 - cover);
        sky = mix(sky, cloud, cover * 0.88);
    }
    return sky;
}
