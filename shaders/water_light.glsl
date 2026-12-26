/// water_light.glsl — sun, sky and murk under water; fragment shaders only
float sunSeen(vec3 p) {
    int  c;
    vec3 s = shadowAtlas(p, c);
    return s.z >= 1.0 || lighting.shadowsEnabled == 0 ? 1.0 : textureLod(shadowMap, vec3(s.xy, s.z - 0.0006), 0.0);
}
// How much brighter than even the sun lands at a point under water.
vec3 caustics(vec3 p) {
    float down = pc.body.shape.x - p.y;
    if (down <= 0.02) return vec3(1.0);
    vec3  L = refract(-toSun(), vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    vec2  uv;
    float full = pc.body.shape.y;
    if (SEA) {
        full = 1.6;
        uv = (p.xz - L.xz / -L.y * down + L.xz / -L.y * full) / pc.body.tiles.z;
    } else {
        vec2 floor_ = p.xz + L.xz / -L.y * max(full - down, 0.0);
        uv = (floor_ - pc.body.bounds.xy) / (pc.body.bounds.zw - pc.body.bounds.xy);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec3(1.0);
    }
    float layer = float(pc.body.grid.z);
    // Blue bends more than red, by about a hundredth.
    vec2  split = L.xz / -L.y * 0.011 * down /
                  (SEA ? vec2(pc.body.tiles.z) : pc.body.bounds.zw - pc.body.bounds.xy);
    vec3  c = vec3(textureLod(causticMap, vec3(uv - split, layer), 0.0).r,
                   textureLod(causticMap, vec3(uv, layer), 0.0).r,
                   textureLod(causticMap, vec3(uv + split, layer), 0.0).r);
    // Not yet focused near the surface, blurred again far below.
    float focus = smoothstep(0.0, 0.7 * full, down) * exp(-max(down - full, 0.0) * 0.12);
    return mix(vec3(1.0), min(c, vec3(6.0)), focus);
}
vec3 sunLight() { return lighting.sun.color.rgb * lighting.sun.color.w; }
vec3 skyLight(vec3 p) { // what a level surface receives from above
    vec3 up = vec3(0.0, 1.0, 0.0);
    vec3 e = lighting.iblEnabled != 0 ? textureLod(irradianceMap, vec3(0.0, -1.0, 0.0), 0.0).rgb : vec3(1.0);
    SkyAmbient sky = skyAmbient(p, up, up, up);
    if (lighting.skyShade.w > 0.0) e = mix(e, dreamGlow(up, toSun()), dreamPart());
    return (e * sky.diffuse + sky.bounce * (1.0 - sky.diffuse)) * lighting.ambientIntensity *
           (1.0 - lighting.skyShade.rgb);
}
// Light the water itself gives back along `path` metres.
vec3 glow(vec3 sky, vec3 sun, float mu) {
    const float g = 0.55;
    float phase = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5) * 0.25 + 0.25;
    return pc.body.scatter.rgb * (sky + sun * phase * 0.5);
}
vec3 lampLight(vec3 p) { // of all the lamps, on something that scatters every way
    vec3 sum = vec3(0.0);
    for (int i = 0; i < lighting.pointLightCount; ++i) {
        vec3  to = lighting.pointLights[i].position.xyz - p;
        float d2 = dot(to, to), range = max(lighting.pointLights[i].position.w, 1e-3);
        float fall = clamp(1.0 - d2 * d2 / (range * range * range * range), 0.0, 1.0);
        sum += lighting.pointLights[i].color.rgb * lighting.pointLights[i].color.w * fall * fall / (d2 + 0.25);
    }
    return sum * 0.12;
}
// The colour of a place, without its brightness: what the water gives back, and
// what stands behind it. White things that float there are never whiter than it.
vec3 huesOf(vec3 behind) {
    vec3  own = pc.body.scatter.rgb, far = behind + 1e-4;
    own /= max(own.r, max(own.g, max(own.b, 1e-4)));
    far /= max(far.r, max(far.g, far.b));
    return mix(own, far, 0.5);
}
vec3 extinction() { return pc.body.absorb.rgb + pc.body.scatter.w; }
