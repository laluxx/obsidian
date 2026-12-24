/// sky_volume.glsl — interior ambient occlusion and one-bounce fill
// The includer declares `lighting`, `skyVisibility` and `skyBounce`.

struct SkyAmbient {
    float diffuse;  // unobstructed sky fraction around the normal
    float specular; // and around the reflection vector
    vec3  bounce;   // average radiance of whatever hides the sky
};

SkyAmbient skyAmbient(vec3 worldPos, vec3 Ng, vec3 N, vec3 R) {
    SkyAmbient a = SkyAmbient(1.0, 1.0, vec3(0.0));
    if (lighting.skyVolumeMin.w <= 0.0) return a;
    // Step off the surface so interpolation reaches probes on its open side.
    vec3 p   = worldPos + Ng * 0.6 * lighting.skyVolumeSize.w;
    vec3 uvw = (p - lighting.skyVolumeMin.xyz) / lighting.skyVolumeSize.xyz;
    vec3 rim = min(uvw, 1.0 - uvw) * lighting.skyVolumeSize.xyz;
    float w  = clamp(min(rim.x, min(rim.y, rim.z)), 0.0, 1.0); // fade over 1 m
    if (w <= 0.0) return a;
    // Buried probes are zero with zero weight: renormalise by what is open.
    vec4 fill  = texture(skyBounce, uvw);
    vec4 sh    = texture(skyVisibility, uvw) / max(fill.a, 1e-3);
    a.diffuse  = mix(1.0, clamp(sh.x + dot(sh.yzw, N), 0.0, 1.0), w);
    a.specular = mix(1.0, clamp(sh.x + dot(sh.yzw, R) * 1.5, 0.0, 1.0), w);
    a.bounce   = fill.rgb / max(fill.a, 1e-3) * w;
    return a;
}
