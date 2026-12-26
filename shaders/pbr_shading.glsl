/// pbr_shading.glsl — how a surface turns light into radiance
// Shared with the WebGL edition. The includer provides `ubo` with view, proj and
// cameraPos, lighting.glsl, shadow_sampling.glsl, sky_volume.glsl and
// `opaqueScreenMap`, which holds the scene behind glass. SURFACE_OPAQUE leaves
// glass out, for programs that can only draw solid things.

#ifndef SCREEN_SIZE
#define SCREEN_SIZE vec2(textureSize(opaqueScreenMap, 0))
#endif

/// Constants
const float PI          = 3.14159265358979;
const float INV_PI      = 1.0 / PI;
const float IBL_MAX_LOD = 4.0;

/// BRDF
// GGX normal distribution function
float D_GGX(float NdotH, float roughness) {
    float a  = roughness * roughness;
    float a2 = a * a;
    float d  = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Height-correlated Smith visibility: G / (4 NdotV NdotL) (Heitz 2014).
float V_SmithGGX(float NdotV, float NdotL, float roughness) {
    float a2 = roughness * roughness * roughness * roughness;
    float v  = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float l  = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(v + l, 1e-4);
}

// The same two for a surface combed along T (Burley 2012).
float D_Combed(float NdotH, float TdotH, float BdotH, float at, float ab) {
    vec3  d = vec3(TdotH / at, BdotH / ab, NdotH);
    float k = dot(d, d);
    return 1.0 / (PI * at * ab * k * k);
}
float V_Combed(vec3 v, vec3 l, float at, float ab) { // x along T, y across, z along N
    float a = l.z * length(vec3(at * v.x, ab * v.y, v.z));
    float b = v.z * length(vec3(at * l.x, ab * l.y, l.z));
    return 0.5 / max(a + b, 1e-4);
}

// Rough matter scatters back what grazes it, smooth matter less than Lambert
// says; normalised so that nothing is gained (Burley, Lagarde).
float diffuseShape(float NdotV, float NdotL, float LdotH, float roughness) {
    float f90 = mix(0.0, 0.5, roughness) + 2.0 * LdotH * LdotH * roughness;
    float a   = 1.0 + (f90 - 1.0) * pow(1.0 - NdotL, 5.0);
    float b   = 1.0 + (f90 - 1.0) * pow(1.0 - NdotV, 5.0);
    return a * b * mix(1.0, 1.0 / 1.51, roughness);
}

vec3 F_Schlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Fresnel with roughness attenuation — used for IBL where we don't have a half-vector
vec3 F_SchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0)
              * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Accumulates one direct light contribution into separate diffuse and specular terms.
// Keeping them separate lets the transmission path blend only the diffuse component.
void lightContrib(
    vec3 L, vec3 lightColor, float attenuation,
    vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, vec3 F0,
    vec4 combed, // xyz = direction of the brush, w = how strongly; 0 for none
    inout vec3 outDiffuse, inout vec3 outSpecular)
{
    vec3  H_dir = V + L;
    // Guard against degenerate half-vector when L and V are exactly opposite
    vec3  H     = dot(H_dir, H_dir) < 1e-4 ? N : normalize(H_dir);
    float NdotL = max(dot(N, L), 1e-4);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float DV;
    if (combed.w > 0.0) {
        vec3  T  = normalize(combed.xyz - N * dot(combed.xyz, N)), B = cross(N, T);
        float a  = roughness * roughness;
        float at = max(a * (1.0 + combed.w), 1e-3), ab = max(a * (1.0 - combed.w), 1e-3);
        DV = D_Combed(NdotH, dot(T, H), dot(B, H), at, ab) *
             V_Combed(vec3(dot(T, V), dot(B, V), NdotV), vec3(dot(T, L), dot(B, L), NdotL), at, ab);
    } else {
        DV = D_GGX(NdotH, roughness) * V_SmithGGX(NdotV, NdotL, roughness);
    }
    vec3  F   = F_Schlick(HdotV, F0);
    vec3  kD  = (vec3(1.0) - F) * (1.0 - metallic);
    vec3  rad = lightColor * attenuation * NdotL;

    outDiffuse  += kD * albedo * INV_PI * diffuseShape(NdotV, NdotL, HdotV, roughness) * rad;
    outSpecular += DV * F * rad;
}

/// Sky
// What comes from the sky, sharp or blurred: the photograph, or in a world that
// has none (DREAM_WORLD, skyShade.w) the painted one.
vec3 skyDiffuse(vec3 n) {
    vec3 e = texture(irradianceMap, vec3(n.x, -n.y, n.z)).rgb; // Y flipped as Vulkan wants it
#ifdef DREAM_WORLD
    if (lighting.skyShade.w > 0.0)
        e = mix(e, dreamGlow(n, normalize(-lighting.sun.direction.xyz)), dreamPart());
#endif
    return e;
}
vec3 skyAlong(vec3 r, float roughness) {
    vec3 e = textureLod(prefilterMap, vec3(r.x, -r.y, r.z), roughness * IBL_MAX_LOD).rgb;
#ifdef DREAM_WORLD
    if (lighting.skyShade.w > 0.0) {
        vec3 L = normalize(-lighting.sun.direction.xyz);
        vec3 d = roughness < 0.45 ? mix(dreamSky(r, L, 0.0), dreamGlow(r, L), max(roughness / 0.45, 1.0 - smoothstep(0.0, 0.15, r.y))) : dreamGlow(r, L);
        e = mix(e, d, dreamPart());
    }
#endif
    return e;
}

/// IBL
#ifndef MIRRORED
#define MIRRORED(from, Ng, R, roughness) vec4(0.0)
#endif
// `outMirrored` is lamplight and daylight alike, so night does not dim it.
void iblAmbient(
    vec3 N, vec3 V, vec3 albedo, float metallic, float roughness,
    vec3 F0, float ao, float visibility, SkyAmbient sky, vec4 combed, vec3 from, vec3 Ng,
    inout vec3 outDiffuse, inout vec3 outSpecular, inout vec3 outMirrored)
{
    vec3 F  = F_SchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

    outDiffuse  += kD * albedo * ao *
                   (skyDiffuse(N) * sky.diffuse +
                    sky.bounce * (1.0 - sky.diffuse));

    vec3 M = N; // a brushed surface mirrors as if it leant across the brush
    if (combed.w > 0.0)
        M = normalize(mix(N, normalize(cross(cross(combed.xyz, V), combed.xyz)), 0.6 * combed.w * clamp(3.0 * roughness, 0.0, 1.0)));
    vec3 R       = reflect(-V, M);
    vec4 near    = MIRRORED(from, Ng, R, roughness);
    vec3 prefilteredColor = skyAlong(R, roughness);
    vec2 brdf         = texture(brdfLUT, vec2(max(dot(N, V), 0.0), roughness)).rg;

    // Reduce specular contribution when the reflection vector points toward a shadow.
    // Rough surfaces spread the reflection lobe enough that the sun disc is diffused out,
    // so we only occlude for low roughness.
    float specOcclusion = 1.0;
    if (lighting.shadowsEnabled != 0) {
        float RdotSun = max(dot(R, normalize(-lighting.sun.direction.xyz)), 0.0);
        specOcclusion = mix(1.0, visibility,
                            smoothstep(0.5, 1.0, RdotSun) * (1.0 - roughness));
    }
    vec3 back = F * brdf.x + brdf.y;
    float open = skySeen(sky.specular, roughness);
    outSpecular += (prefilteredColor * specOcclusion * open +
                    sky.bounce * (1.0 - open)) * back * ao * (1.0 - near.a);
    outMirrored += near.rgb * near.a * back;
}

/// Screen-space refraction
#ifndef SURFACE_OPAQUE
// Returns scene-linear HDR color seen through a refracting surface.
// viewPos, viewN, viewV are all in view space.
// roughness > 0 produces a cheap 5-tap cross blur for frosted glass.
vec3 getTransmittedColor(
    vec3 viewPos, vec3 viewN, vec3 viewV,
    float ior, float pathLength, float maxDistortion, float roughness)
{
    vec3 viewR = refract(-viewV, viewN, 1.0 / ior);
    // Total internal reflection — fall back to reflection direction
    if (dot(viewR, viewR) < 1e-3) viewR = reflect(-viewV, viewN);

    vec2 uvOffset;
    if (pathLength > 0.0) {
        // Clamp exit point so it never crosses the near plane (view-space z < -0.01)
        float safeLen = pathLength;
        if (viewPos.z + viewR.z * pathLength > -0.01) {
            safeLen = (viewR.z > 1e-4) ? (-0.01 - viewPos.z) / viewR.z : 0.0;
        }
        vec3 exitPos  = viewPos + viewR * safeLen;
        vec2 ndcEnter = (ubo.proj * vec4(viewPos,  1.0)).xy / (ubo.proj * vec4(viewPos,  1.0)).w;
        vec2 ndcExit  = (ubo.proj * vec4(exitPos,  1.0)).xy / (ubo.proj * vec4(exitPos,  1.0)).w;
        uvOffset      = (ndcExit - ndcEnter) * 0.5;
    } else {
        // No thickness data — use a simple normal-based screen-space nudge
        uvOffset = viewN.xy * (1.0 - 1.0 / ior) * 0.05;
    }

    if (length(uvOffset) > maxDistortion)
        uvOffset = normalize(uvOffset) * maxDistortion;

    vec2 screenUV = gl_FragCoord.xy / SCREEN_SIZE;
    vec2 refrUV   = screenUV + uvOffset;

    if (refrUV.x >= 0.0 && refrUV.x <= 1.0 && refrUV.y >= 0.0 && refrUV.y <= 1.0) {
        vec3 sampled;
        if (roughness > 0.05) {
            // 5-tap cross blur — cheap approximation of a frosted glass BSDF
            vec2 r = (roughness * 10.0) / vec2(textureSize(opaqueScreenMap, 0));
            sampled  = textureLod(opaqueScreenMap, refrUV,                        0.0).rgb * 0.3333;
            sampled += textureLod(opaqueScreenMap, refrUV + vec2( r.x,  r.y), 0.0).rgb * 0.1667;
            sampled += textureLod(opaqueScreenMap, refrUV + vec2(-r.x,  r.y), 0.0).rgb * 0.1667;
            sampled += textureLod(opaqueScreenMap, refrUV + vec2( r.x, -r.y), 0.0).rgb * 0.1667;
            sampled += textureLod(opaqueScreenMap, refrUV + vec2(-r.x, -r.y), 0.0).rgb * 0.1667;
        } else {
            sampled = textureLod(opaqueScreenMap, refrUV, 0.0).rgb;
        }

        return decodeScene(sampled);
    } else {
        // Off-screen: sample the prefiltered environment instead.
        // view transpose == view inverse for orthonormal matrices.
        vec3 worldR = transpose(mat3(ubo.view)) * viewR;
        return skyAlong(worldR, roughness);
    }
}
#endif

/// Surface

struct Surface {
    vec3  position, Ng, N;  // geometric and detailed normal
    vec3  albedo;
    float metallic, roughness, ao;
    vec3  emissive;
    bool  reflects;         // takes light from the sky
    float transmission, pathLength, ior, dispersion;
    vec3  attenuationColor;
    float attenuationDistance;
    vec3  T;                // along the grain or brush
    float coat;             // clear lacquer over everything, 0..1
    float combed;           // brushed along T, 0..1
    float glow;             // how much light from behind comes through, 0..1
};

/// Brush
#ifdef DREAM_WORLD
// Light laid on in three washes with an uneven edge, violet where it is missing,
// and a rim where the sky gets round things. `lit` is what the materials say.
vec3 brushed(Surface s, vec3 V, float vis, vec3 lit) {
    vec3  L = normalize(-lighting.sun.direction.xyz), n = abs(s.Ng);
    vec2  at = n.y > max(n.x, n.z) ? s.position.xz : n.x > n.z ? s.position.zy : s.position.xy;
    float hand = dreamNoise(at * vec2(2.1, 5.5)) * 0.6 + dreamNoise(at * vec2(9.0, 23.0)) * 0.4 - 0.5;
    float full = dot(s.N, L) * mix(0.25, 1.0, vis) + hand * 0.22;
    float wash = 0.16 + 0.34 * smoothstep(0.02, 0.09, full) + 0.50 * smoothstep(0.42, 0.52, full);
    vec3  sun = lighting.sun.color.rgb * lighting.sun.color.w * INV_PI;
    vec3  glow = dreamGlow(s.N, L) * lighting.ambientIntensity;
    vec3  deep = pow(max(s.albedo, 1e-3), vec3(0.88, 1.10, 0.80)); // shade keeps its colour
    vec3  c = mix(deep * (glow * 1.15 + vec3(0.05, 0.03, 0.12)), s.albedo * (sun * 1.02 + glow * 0.6), wash);
    float rim = pow(1.0 - max(dot(s.N, V), 0.0), 3.0) * smoothstep(-0.3, 0.5, s.N.y + 0.3);
    c += vec3(1.0, 0.62, 0.55) * smoothstep(0.45, 0.62, rim + hand * 0.1) * 0.16;
    vec3  H = normalize(L + V);
    float shine = pow(max(dot(s.N, H), 0.0), mix(240.0, 12.0, s.roughness));
    c += sun * smoothstep(0.55, 0.65, shine) * vis * (1.0 - s.roughness) * 0.35;
    c *= 1.0 + hand * 0.16;
    return mix(lit, c, 0.85 * (1.0 - s.metallic * 0.7));
}
#endif

// What is smaller than a pixel widens the highlight instead of flickering in it:
// averaged normals (Toksvig) and how the surface turns in between. `len` is the
// length of the filtered normal map sample.
float settledRoughness(float roughness, vec3 N, float len) {
    len           = clamp(len, 0.3, 1.0);
    float lost    = max(0.985 - len, 0.0) / len;
    vec3  turnX   = dFdx(N), turnY = dFdy(N);
    float turned  = min(0.5 * (dot(turnX, turnX) + dot(turnY, turnY)), 0.18);
    return pow(min(pow(roughness, 4.0) + min(2.0 * lost, 0.5) + turned, 1.0), 0.25);
}

vec3 shadeSurface(Surface s) {
    // ── Lighting accumulation ─────────────────────────────────────────────────
    vec3  albedo = s.albedo, N = s.N, emissive = s.emissive;
    float metallic = s.metallic, roughness = s.roughness, ao = s.ao;
    vec3 V      = normalize(ubo.cameraPos.xyz - s.position);
    vec3 F0     = mix(vec3(0.04), albedo, metallic);

    vec3 diffuseLight  = vec3(0.0);
    vec3 specularLight = vec3(0.0);
    vec3 mirrored      = vec3(0.0);
    vec3 through       = vec3(0.0); // light that enters at the back
    vec3 coated        = vec3(0.0); // light that never gets past the lacquer
    vec4 combed        = vec4(s.T, s.combed);
    const float COAT_ROUGH = 0.07;

    float vis = 1.0;
    if (lighting.sun.color.w > 0.0) {
        vec3 sunL = normalize(-lighting.sun.direction.xyz);
        if (lighting.shadowsEnabled != 0)
            vis = shadowVisibility(s.position, s.Ng, sunL);
#ifdef ALSO_SHADED // by what no shadow map knows; asked of the surface, as its grain would flicker
        if (vis > 0.0 && dot(s.Ng, sunL) > 0.0) vis *= ALSO_SHADED(s.position, s.Ng, sunL);
#endif

        vec3 sunColor = lighting.sun.color.rgb * lighting.sun.color.w;
#if SHADOW_CASCADES > 1
        if (vis > 0.0 && lighting.shadowsEnabled != 0) sunColor *= glassTint(s.position + s.Ng * 0.02, 10.0);
#endif
        lightContrib(sunL, sunColor, vis, N, V, albedo, metallic, roughness, F0, combed,
                     diffuseLight, specularLight);
        vec3 none = vec3(0.0);
        if (s.coat > 0.0)
            lightContrib(sunL, sunColor, vis, s.Ng, V, vec3(0.0), 0.0, COAT_ROUGH, vec3(0.04), vec4(0.0), none, coated);
        if (s.glow > 0.0 && dot(s.Ng, sunL) < 0.0) {
            float reached = lighting.shadowsEnabled != 0 ? shadowVisibility(s.position + sunL * 0.12, -s.Ng, sunL) : 1.0;
            // Spread out inside: little depends on where one looks from.
            through += sunColor * reached * (0.35 - 0.65 * dot(s.Ng, sunL)) * INV_PI *
                       (0.8 + 0.5 * pow(max(dot(-V, sunL), 0.0), 4.0));
        }
    }

    for (int i = 0; i < lighting.pointLightCount; i++) {
        vec3  lpos   = lighting.pointLights[i].position.xyz;
        float radius = lighting.pointLights[i].position.w;
        vec3  lc     = lighting.pointLights[i].color.rgb * lighting.pointLights[i].color.w;
        vec3  Lv     = lpos - s.position;
        float dist   = length(Lv);
        Lv /= dist;

        float atten   = 1.0 / (dist * dist + 1e-4);
        float falloff = clamp(1.0 - pow(dist / max(radius, 1e-3), 4.0), 0.0, 1.0);
        atten        *= falloff * falloff;

        lightContrib(Lv, lc, atten, N, V, albedo, metallic, roughness, F0, combed,
                     diffuseLight, specularLight);
        vec3 none = vec3(0.0);
        if (s.coat > 0.0)
            lightContrib(Lv, lc, atten, s.Ng, V, vec3(0.0), 0.0, COAT_ROUGH, vec3(0.04), vec4(0.0), none, coated);
        if (s.glow > 0.0)
            through += lc * atten * max(0.25 - 0.75 * dot(s.Ng, Lv), 0.0) * INV_PI * 0.7;
    }

    bool useIBL = (lighting.iblEnabled != 0 && s.reflects);
    SkyAmbient sky = SkyAmbient(1.0, 1.0, vec3(0.0));
    if (useIBL) {
        vec3 directDiffuse = diffuseLight, directSpecular = specularLight;
        sky = skyAmbient(s.position, s.Ng, N, reflect(-V, N));
        iblAmbient(N, V, albedo, metallic, roughness, F0, ao, vis, sky, combed, s.position, s.Ng,
                   diffuseLight, specularLight, mirrored);
        // What bounces between the grains of rough metal comes out as well, and
        // takes on more of its colour each time (Fdez-Aguera, Turquin).
        vec2 single = texture(brdfLUT, vec2(max(dot(N, V), 0.0), roughness)).rg;
        vec3 again  = 1.0 + F0 * (1.0 / max(single.x + single.y, 0.35) - 1.0);
        specularLight *= again;
        directSpecular *= again;
        mirrored *= again;
        // Night dims the sky and what it bounces, never the lamps.
        vec3 skyLeft = 1.0 - lighting.skyShade.rgb;
        diffuseLight  = lighting.ambientIntensity * mix(directDiffuse, diffuseLight, skyLeft);
        specularLight = lighting.ambientIntensity * mix(directSpecular, specularLight, skyLeft) + mirrored;
        if (s.glow > 0.0) {
            // The far side of a thin wall sees its own share of the sky.
            SkyAmbient behind = skyAmbient(s.position - s.Ng * 0.45, -s.Ng, -s.Ng, -s.Ng);
            through += (skyDiffuse(-s.Ng) * behind.diffuse + behind.bounce * (1.0 - behind.diffuse)) *
                       skyLeft * 0.45;
        }
        if (s.coat > 0.0) {
            vec3  R = reflect(-V, s.Ng);
            vec4  near = MIRRORED(s.position, s.Ng, R, COAT_ROUGH);
            float Fc = 0.04 + 0.96 * pow(1.0 - max(dot(s.Ng, V), 0.0), 5.0);
            float open = skySeen(sky.specular, COAT_ROUGH);
            vec3  far = (skyAlong(R, COAT_ROUGH) * open + sky.bounce * (1.0 - open)) * skyLeft * lighting.ambientIntensity;
            coated += mix(far, near.rgb, near.a) * Fc;
        }
    } else {
        diffuseLight += lighting.ambientIntensity * albedo * ao * mix(0.5, 1.0, vis);
    }

    if (s.glow > 0.0)
        diffuseLight = diffuseLight * (1.0 - 0.6 * s.glow) + lighting.ambientIntensity * through * pow(max(albedo, 1e-3), vec3(1.0, 1.25, 1.6)) * s.glow;
    if (s.coat > 0.0) {
        float Fc = 0.04 + 0.96 * pow(1.0 - max(dot(s.Ng, V), 0.0), 5.0);
        diffuseLight  *= 1.0 - Fc * s.coat;
        specularLight  = specularLight * (1.0 - Fc * s.coat) + coated * s.coat;
    }

    // ── Transmission (KHR_materials_transmission + volume + dispersion) ───────
    vec3 localLinear;

#ifndef SURFACE_OPAQUE
    if (s.transmission > 0.0 && useIBL) {
        vec4  viewPos4 = ubo.view * vec4(s.position, 1.0);
        vec3  viewPos  = viewPos4.xyz;
        vec3  viewN    = normalize(mat3(ubo.view) * N);
        vec3  viewV    = normalize(-viewPos);
        float ior      = max(s.ior, 1.001);

        vec3 transmittedLight;
        if (s.dispersion > 0.0) {
            // glTF spec: dispersion is the IOR difference between the red and blue
            // wavelengths, split symmetrically around the base IOR
            float half_d = s.dispersion * 0.5;
            transmittedLight = vec3(
                getTransmittedColor(viewPos, viewN, viewV, max(1.001, ior - half_d), s.pathLength, 0.2, roughness).r,
                getTransmittedColor(viewPos, viewN, viewV, ior,                       s.pathLength, 0.2, roughness).g,
                getTransmittedColor(viewPos, viewN, viewV, max(1.001, ior + half_d), s.pathLength, 0.2, roughness).b
            );
        } else {
            transmittedLight = getTransmittedColor(viewPos, viewN, viewV, ior, s.pathLength, 0.2, roughness);
        }

        // Fresnel edge reflection — grazing angles should reflect the environment
        // rather than showing a pure refraction
        float R0      = pow((1.0 - ior) / (1.0 + ior), 2.0);
        float F_glass = R0 + (1.0 - R0) * pow(clamp(1.0 - dot(viewN, viewV), 0.0, 1.0), 5.0);
        vec3 R    = reflect(-V, N);
        vec4 near = MIRRORED(s.position, s.Ng, R, roughness);
        vec3 far  = skyAlong(R, roughness) * sky.specular + sky.bounce * (1.0 - sky.specular);
        transmittedLight = mix(transmittedLight, mix(far * (1.0 - lighting.skyShade.rgb), near.rgb, near.a), F_glass);

        // Beer-Lambert volume absorption (KHR_materials_volume)
        vec3 absorption = vec3(1.0);
        if (s.pathLength > 0.0 && s.attenuationDistance > 0.0 && s.attenuationDistance < 99999.0) {
            vec3 attColor = clamp(s.attenuationColor, vec3(1e-3), vec3(0.999));
            vec3  sigma_a    = -log(attColor) / max(s.attenuationDistance, 1e-4);
            float clampedPath = min(s.pathLength, s.attenuationDistance * 4.0);
            absorption        = exp(-sigma_a * clampedPath);
        }

        vec3 transmissionColor = transmittedLight * albedo * absorption;

        // Mix diffuse and transmission in linear space; specular and emissive always add on top
        localLinear = mix(diffuseLight, transmissionColor, s.transmission * (1.0 - metallic))
                    + specularLight + emissive;
    } else
#endif
    {
        localLinear = diffuseLight + specularLight;
#ifdef DREAM_WORLD
        if (lighting.skyShade.w > 0.0 && !softWorld())
            localLinear = mix(localLinear, brushed(s, V, vis, localLinear), dreamPart());
#endif
        localLinear += emissive;
    }
    return localLinear;
}
