/// sky_volume.glsl — interior ambient occlusion and one-bounce fill
// The includer declares `lighting`, `skyVisibility` and `skyBounce`.

struct SkyAmbient {
    float diffuse;  // unobstructed sky fraction around the normal
    float specular; // and around the reflection vector
    vec3  bounce;   // average radiance of whatever hides the sky
};

// A polished thing sees either the sky or what hides it, hardly ever half of each.
float skySeen(float specular, float roughness) {
    return mix(smoothstep(0.36, 0.94, specular), specular, smoothstep(0.15, 0.75, roughness));
}

// Share of `p` inside a volume, fading over its outermost metre.
float skyInside(vec3 p, vec4 low, vec4 size, out vec3 uvw) {
    uvw = (p - low.xyz) / size.xyz;
    vec3 rim = min(uvw, 1.0 - uvw) * size.xyz;
    return low.w <= 0.0 ? 0.0 : clamp(min(rim.x, min(rim.y, rim.z)), 0.0, 1.0);
}

// Buried probes are zero with zero weight: renormalise by what is open.
SkyAmbient skyDecode(vec4 visible, vec4 fill, vec3 N, vec3 R) {
    vec4 sh = visible / max(fill.a, 1e-3);
    return SkyAmbient(clamp(sh.x + dot(sh.yzw, N), 0.0, 1.0), clamp(sh.x + dot(sh.yzw, R) * 1.5, 0.0, 1.0),
                      fill.rgb / max(fill.a, 1e-3));
}

SkyAmbient skyMix(SkyAmbient a, SkyAmbient b, float w) {
    return SkyAmbient(mix(a.diffuse, b.diffuse, w), mix(a.specular, b.specular, w), mix(a.bounce, b.bounce, w));
}

SkyAmbient skyAmbient(vec3 worldPos, vec3 Ng, vec3 N, vec3 R) {
    SkyAmbient a = SkyAmbient(1.0, 1.0, vec3(0.0));
    vec3 uvw;
    // Step off the surface so interpolation reaches probes on its open side.
    float w = skyInside(worldPos + Ng * 0.6 * lighting.skyVolumeSize.w, lighting.skyVolumeMin, lighting.skyVolumeSize, uvw);
    if (w > 0.0) a = skyMix(a, skyDecode(texture(skyVisibility, uvw), texture(skyBounce, uvw), N, R), w);
#if SHADOW_CASCADES > 1
    w = skyInside(worldPos + Ng * 0.6 * lighting.annexSize.w, lighting.annexMin, lighting.annexSize, uvw);
    if (w > 0.0) a = skyMix(a, skyDecode(texture(annexVisibility, uvw), texture(annexBounce, uvw), N, R), w);
#endif
    return a;
}
