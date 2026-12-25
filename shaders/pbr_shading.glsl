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

// Smith-GGX masking-shadowing term for direct lights (Disney k remapping)
float G_SmithGGX(float NdotV, float NdotL, float roughness) {
    float r  = roughness + 1.0;
    float k  = (r * r) * 0.125;
    float gV = NdotV / (NdotV * (1.0 - k) + k);
    float gL = NdotL / (NdotL * (1.0 - k) + k);
    return gV * gL;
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
    inout vec3 outDiffuse, inout vec3 outSpecular)
{
    vec3  H_dir = V + L;
    // Guard against degenerate half-vector when L and V are exactly opposite
    vec3  H     = dot(H_dir, H_dir) < 1e-4 ? N : normalize(H_dir);
    float NdotL = max(dot(N, L), 1e-4);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float D   = D_GGX(NdotH, roughness);
    float G   = G_SmithGGX(NdotV, NdotL, roughness);
    vec3  F   = F_Schlick(HdotV, F0);
    vec3  kD  = (vec3(1.0) - F) * (1.0 - metallic);
    vec3  rad = lightColor * attenuation * NdotL;

    outDiffuse  += kD * albedo * INV_PI * rad;
    outSpecular += (D * G * F) / max(4.0 * NdotV * NdotL, 1e-3) * rad;
}

/// IBL
void iblAmbient(
    vec3 N, vec3 V, vec3 albedo, float metallic, float roughness,
    vec3 F0, float ao, float visibility, SkyAmbient sky,
    inout vec3 outDiffuse, inout vec3 outSpecular)
{
    vec3 F  = F_SchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

    // Cubemaps are sampled with Y flipped to match Vulkan's clip-space convention
    vec3 sampleN = vec3(N.x, -N.y, N.z);
    outDiffuse  += kD * albedo * ao *
                   (texture(irradianceMap, sampleN).rgb * sky.diffuse +
                    sky.bounce * (1.0 - sky.diffuse));

    vec3 R       = reflect(-V, N);
    vec3 sampleR = vec3(R.x, -R.y, R.z);
    vec3 prefilteredColor = textureLod(prefilterMap, sampleR, roughness * IBL_MAX_LOD).rgb;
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
    outSpecular += (prefilteredColor * specOcclusion * sky.specular +
                    sky.bounce * (1.0 - sky.specular)) * (F * brdf.x + brdf.y) * ao;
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
        worldR.y   *= -1.0;
        return textureLod(prefilterMap, worldR, roughness * IBL_MAX_LOD).rgb;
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
};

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

    float vis = 1.0;
    if (lighting.sun.color.w > 0.0) {
        vec3 sunL = normalize(-lighting.sun.direction.xyz);
        if (lighting.shadowsEnabled != 0)
            vis = shadowVisibility(s.position, s.Ng, sunL);

        vec3 sunColor = lighting.sun.color.rgb * lighting.sun.color.w;
        lightContrib(sunL, sunColor, vis, N, V, albedo, metallic, roughness, F0,
                     diffuseLight, specularLight);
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

        lightContrib(Lv, lc, atten, N, V, albedo, metallic, roughness, F0,
                     diffuseLight, specularLight);
    }

    bool useIBL = (lighting.iblEnabled != 0 && s.reflects);
    if (useIBL) {
        vec3 directDiffuse = diffuseLight, directSpecular = specularLight;
        SkyAmbient sky = skyAmbient(s.position, s.Ng, N, reflect(-V, N));
        iblAmbient(N, V, albedo, metallic, roughness, F0, ao, vis, sky,
                   diffuseLight, specularLight);
        // Night dims the sky and what it bounces, never the lamps.
        vec3 skyLeft = 1.0 - lighting.skyShade.rgb;
        diffuseLight  = lighting.ambientIntensity * mix(directDiffuse, diffuseLight, skyLeft);
        specularLight = lighting.ambientIntensity * mix(directSpecular, specularLight, skyLeft);
    } else {
        diffuseLight += lighting.ambientIntensity * albedo * ao * mix(0.5, 1.0, vis);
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
        vec3  worldRefl = vec3(reflect(-V, N).x, -reflect(-V, N).y, reflect(-V, N).z);
        transmittedLight = mix(transmittedLight,
                               textureLod(prefilterMap, worldRefl, roughness * IBL_MAX_LOD).rgb,
                               F_glass);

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
        localLinear = diffuseLight + specularLight + emissive;
    }
    return localLinear;
}
