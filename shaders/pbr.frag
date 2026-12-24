#version 450
#extension GL_GOOGLE_include_directive : require
/// Shader declarations
#extension GL_EXT_nonuniform_qualifier : enable
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_buffer_reference2    : require

/// Descriptor sets
layout(set = 0, binding = 0) uniform UBO {
    mat4  vp;
    mat4  view;
    mat4  proj;
    vec4  cameraPos;
    float time;
} ubo;

layout(set = 1, binding = 0) uniform sampler2D textures[];

struct PointLight {
    vec4 position; // xyz=pos, w=radius
    vec4 color;    // xyz=color, w=intensity
};
struct DirLight {
    vec4 direction;
    vec4 color; // w=intensity
};
layout(set = 3, binding = 0) uniform LightingUBO {
    DirLight   sun;
    PointLight pointLights[8];
    int        pointLightCount;
    float      ambientIntensity;
    int        iblEnabled;
    int        shadowsEnabled;
    vec4       cameraPos;
    mat4       cascadeSpace[4];
    vec4       cascadeSplits;
    mat4       cullSpace;
    vec4       cullCameraPos;
    mat4       prev_vp;
    int        freezeCulling;
    int        hzbValid;            // scalars: std140 int arrays stride 16 bytes
    int        multiViewCullingDisabled;
    int        _pad2;
    vec4       cascadeTexelWorld; // world size of one shadow texel
    vec4       cascadeDepthRange; // world length of shadow depth [0,1]
    vec4       shadowParams;      // x=tan(half light angle) y=1/atlas z=PCSS w=strength
    vec4       skyVolumeMin;      // xyz=corner w=1 when bound
    vec4       skyVolumeSize;     // xyz=extent w=probe spacing
    vec4       skyShade;          // rgb=share of sky light removed (night)
} lighting;

layout(set = 3, binding = 1) uniform samplerCube irradianceMap;
layout(set = 3, binding = 2) uniform samplerCube prefilterMap;
layout(set = 3, binding = 3) uniform sampler2D   brdfLUT;
layout(set = 3, binding = 4) uniform samplerCube skyboxMap;
layout(set = 3, binding = 5) uniform sampler2DShadow shadowMap;
layout(set = 3, binding = 8) uniform sampler2D        shadowDepthMap;
layout(set = 3, binding = 9) uniform sampler3D        skyVisibility;
layout(set = 3, binding = 10) uniform sampler3D       skyBounce;
#include "shadow_sampling.glsl"
#include "sky_volume.glsl"
layout(set = 3, binding = 6) uniform sampler2D        opaqueScreenMap;

/// Mesh data (buffer device address)
struct MeshData {
    mat4  model;
    int   albedoIndex;
    int   normalMapIndex;
    int   metallicRoughIndex;
    int   aoIndex;
    int   emissiveIndex;
    int   isUnlit;
    int   alphaMode;
    float alphaCutoff;
    vec4  baseColorFactor;
    float metallicFactor;
    float roughnessFactor;
    float emissiveStrength;
    int   displacementIndex;
    vec3  emissiveFactor;
    float displacementScale;
    vec4  aabbMin;
    vec4  aabbMax;
    int   jointOffset;
    int   morphDeltaOffset;
    int   morphWeightOffset;
    int   morphCount;
    int   meshletOffset;
    int   meshletCount;
    int   meshletVertexOffset;
    int   meshletTriangleOffset;
    float transmissionFactor;
    float ior;
    float thicknessFactor;
    int   transmissionIndex;
    int   thicknessIndex;
    float attenuationColorR;
    float attenuationColorG;
    float attenuationColorB;
    float attenuationDistance;
    float dispersion;
    int   isVisible;
    int   isWireframe;
    int   vertexOffset;
    int   matcapMode;
    float aoStrength;
    int   _pad3;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshBuffer {
    MeshData meshes[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer VertexBuffer {
    float data[];
};
struct PackedJoint { vec4 row0; vec4 row1; vec4 row2; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer JointBuffer {
    PackedJoint joints[];
};

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer DummyBuffer { uint dummy[]; };

layout(push_constant) uniform PC {
    int          ambientOcclusionEnabled;
    int          iblEnabled;
    int          meshIndex;
    int          cascadeIndex;
    MeshBuffer   meshData;
    VertexBuffer vertexData;
    JointBuffer  jointData;
    DummyBuffer  morphData;
    DummyBuffer  weightData;
    DummyBuffer  meshletData;
    DummyBuffer  boundsData;
    DummyBuffer  meshletSkinData;
    DummyBuffer  dynamicBoundsData;
    DummyBuffer  meshletVertexAddr;
    DummyBuffer  meshletTriangleAddr;
    DummyBuffer  sdfBufferAddr;
    int          sdfCount;
    int          _pad1;
} pc;

/// Vertex shader outputs
layout(location = 0) in vec3        inWorldPos;
layout(location = 1) in vec2        inTexCoord;
layout(location = 2) in vec4        inColor;
layout(location = 3) in mat3        inTBN;     // occupies locations 3, 4, 5
layout(location = 6) in flat int    inMeshIndex;

layout(location = 0) out vec4 outColor;

#include "scene_color.glsl"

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

    vec2 screenUV = gl_FragCoord.xy / vec2(textureSize(opaqueScreenMap, 0));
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

/// Main
/// Shader entry
void main() {
    MeshData m = pc.meshData.meshes[inMeshIndex];

    if (m.isVisible == 0) {
        discard;
    }

    // ── Albedo ────────────────────────────────────────────────────────────────
    vec4 albedoSample = (m.albedoIndex >= 0)
        ? texture(textures[nonuniformEXT(m.albedoIndex)], inTexCoord)
        : vec4(1.0);
    // Textures are loaded as UNORM; decode gamma manually for colour maps
    albedoSample.rgb = pow(albedoSample.rgb, vec3(2.2));
    vec4 baseColor   = albedoSample * m.baseColorFactor * inColor;

    if (m.alphaMode == 1 && baseColor.a < m.alphaCutoff) discard;

    // ── Normal ────────────────────────────────────────────────────────────────
    vec3 N;
    float lost = 0.0; // roughness of the detail that a distant normal map averages away
    if (m.normalMapIndex >= 0) {
        vec3 n  = texture(textures[nonuniformEXT(m.normalMapIndex)], inTexCoord).rgb * 2.0 - 1.0;
        n.y     = -n.y; // OpenGL-convention normal maps need Y flipped for Vulkan
        float len = clamp(length(n), 0.3, 1.0);
        lost    = max(0.985 - len, 0.0) / len;
        N       = normalize(inTBN * n);
    } else {
        N = normalize(inTBN[2]);
    }

    // ── Metallic / Roughness ──────────────────────────────────────────────────
    float metallic  = m.metallicFactor;
    float roughness = m.roughnessFactor;
    if (m.metallicRoughIndex >= 0) {
        vec4 mr   = texture(textures[nonuniformEXT(m.metallicRoughIndex)], inTexCoord);
        metallic  *= mr.b; // glTF packs metallic in B, roughness in G
        roughness *= mr.g;
    }
    roughness = clamp(roughness, 0.04, 1.0);
    // What is smaller than a pixel widens the highlight instead of flickering
    // in it: averaged normals (Toksvig) and how the surface turns in between.
    vec3  turnX = dFdx(N), turnY = dFdy(N);
    float turned = min(0.5 * (dot(turnX, turnX) + dot(turnY, turnY)), 0.18);
    roughness = pow(min(pow(roughness, 4.0) + min(2.0 * lost, 0.5) + turned, 1.0), 0.25);
    metallic  = clamp(metallic,  0.00, 1.0);

    // ── AO ────────────────────────────────────────────────────────────────────
    float ao = 1.0;
    if (m.aoIndex >= 0 && pc.ambientOcclusionEnabled != 0)
        ao = mix(1.0, texture(textures[nonuniformEXT(m.aoIndex)], inTexCoord).r,
                 clamp(m.aoStrength, 0.0, 1.0));

    // ── Unlit / Wireframe early-out ───────────────────────────────────────────
    if (m.isUnlit != 0 || m.isWireframe != 0) {
        // Render wireframes completely unlit so they pop out against the geometry
        outColor = vec4(encodeDisplay(baseColor.rgb), baseColor.a);
        return;
    }

    if (m.matcapMode != 0) {
        vec3 viewNormal = normalize(mat3(ubo.view) * N);
        if (m.matcapMode == 2) {
            outColor = vec4(encodeDisplay(viewNormal * 0.5 + 0.5), baseColor.a);
            return;
        }
        vec2 matcapUv = viewNormal.xy /
            (2.0 * sqrt(max(1e-5, viewNormal.z + 1.0))) + 0.5;
        float keyLight = exp(-dot((matcapUv - vec2(0.34, 0.68)) *
                                  vec2(2.2, 2.8),
                                  (matcapUv - vec2(0.34, 0.68)) *
                                  vec2(2.2, 2.8)) * 2.0);
        float rim = pow(1.0 - clamp(viewNormal.z, 0.0, 1.0), 2.0);
        vec3 studio = baseColor.rgb *
            (0.22 + 0.52 * max(viewNormal.z, 0.0)) +
            vec3(0.92, 0.96, 1.0) * keyLight * 0.62 +
            vec3(0.12, 0.28, 0.48) * rim * 0.24;
        outColor = vec4(encodeDisplay(studio), baseColor.a);
        return;
    }

    // ── Lighting accumulation ─────────────────────────────────────────────────
    vec3 albedo = baseColor.rgb;
    vec3 V      = normalize(ubo.cameraPos.xyz - inWorldPos);
    vec3 F0     = mix(vec3(0.04), albedo, metallic);

    vec3 diffuseLight  = vec3(0.0);
    vec3 specularLight = vec3(0.0);

    float vis = 1.0;
    if (lighting.sun.color.w > 0.0) {
        vec3 sunL = normalize(-lighting.sun.direction.xyz);
        if (lighting.shadowsEnabled != 0)
            vis = shadowVisibility(inWorldPos, normalize(inTBN[2]), sunL);

        vec3 sunColor = lighting.sun.color.rgb * lighting.sun.color.w;
        lightContrib(sunL, sunColor, vis, N, V, albedo, metallic, roughness, F0,
                     diffuseLight, specularLight);
    }

    for (int i = 0; i < lighting.pointLightCount; i++) {
        vec3  lpos   = lighting.pointLights[i].position.xyz;
        float radius = lighting.pointLights[i].position.w;
        vec3  lc     = lighting.pointLights[i].color.rgb * lighting.pointLights[i].color.w;
        vec3  Lv     = lpos - inWorldPos;
        float dist   = length(Lv);
        Lv /= dist;

        float atten   = 1.0 / (dist * dist + 1e-4);
        float falloff = clamp(1.0 - pow(dist / max(radius, 1e-3), 4.0), 0.0, 1.0);
        atten        *= falloff * falloff;

        lightContrib(Lv, lc, atten, N, V, albedo, metallic, roughness, F0,
                     diffuseLight, specularLight);
    }

    bool useIBL = (lighting.iblEnabled != 0 && pc.iblEnabled != 0);
    if (useIBL) {
        vec3 directDiffuse = diffuseLight, directSpecular = specularLight;
        SkyAmbient sky = skyAmbient(inWorldPos, normalize(inTBN[2]), N, reflect(-V, N));
        iblAmbient(N, V, albedo, metallic, roughness, F0, ao, vis, sky,
                   diffuseLight, specularLight);
        // Night dims the sky and what it bounces, never the lamps.
        vec3 skyLeft = 1.0 - lighting.skyShade.rgb;
        diffuseLight  = lighting.ambientIntensity * mix(directDiffuse, diffuseLight, skyLeft);
        specularLight = lighting.ambientIntensity * mix(directSpecular, specularLight, skyLeft);
    } else {
        diffuseLight += lighting.ambientIntensity * albedo * ao * mix(0.5, 1.0, vis);
    }

    // ── Emissive ──────────────────────────────────────────────────────────────
    vec3 emissive = m.emissiveFactor * m.emissiveStrength;
    if (m.emissiveIndex >= 0)
        emissive *= pow(texture(textures[nonuniformEXT(m.emissiveIndex)], inTexCoord).rgb, vec3(2.2));

    // ── Transmission (KHR_materials_transmission + volume + dispersion) ───────
    float transmission = m.transmissionFactor;
    if (m.transmissionIndex >= 0)
        transmission *= texture(textures[nonuniformEXT(m.transmissionIndex)], inTexCoord).r;

    vec3 localLinear;

    if (transmission > 0.0 && useIBL) {
        // Extract uniform scale from the model matrix to convert object-space
        // thickness to world-space path length
        float scaleX = length(m.model[0].xyz);
        float scaleY = length(m.model[1].xyz);
        float scaleZ = length(m.model[2].xyz);
        float worldScale = (scaleX + scaleY + scaleZ) * (1.0 / 3.0);

        float thickness = m.thicknessFactor;
        if (m.thicknessIndex >= 0)
            thickness *= texture(textures[nonuniformEXT(m.thicknessIndex)], inTexCoord).g;
        float pathLength = thickness * worldScale; // 0 if no thickness data

        vec4  viewPos4 = ubo.view * vec4(inWorldPos, 1.0);
        vec3  viewPos  = viewPos4.xyz;
        vec3  viewN    = normalize(mat3(ubo.view) * N);
        vec3  viewV    = normalize(-viewPos);
        float ior      = max(m.ior, 1.001);

        vec3 transmittedLight;
        if (m.dispersion > 0.0) {
            // glTF spec: dispersion is the IOR difference between the red and blue
            // wavelengths, split symmetrically around the base IOR
            float half_d = m.dispersion * 0.5;
            transmittedLight = vec3(
                getTransmittedColor(viewPos, viewN, viewV, max(1.001, ior - half_d), pathLength, 0.2, roughness).r,
                getTransmittedColor(viewPos, viewN, viewV, ior,                       pathLength, 0.2, roughness).g,
                getTransmittedColor(viewPos, viewN, viewV, max(1.001, ior + half_d), pathLength, 0.2, roughness).b
            );
        } else {
            transmittedLight = getTransmittedColor(viewPos, viewN, viewV, ior, pathLength, 0.2, roughness);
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
        if (pathLength > 0.0 && m.attenuationDistance > 0.0 && m.attenuationDistance < 99999.0) {
            vec3 attColor = clamp(
                vec3(m.attenuationColorR, m.attenuationColorG, m.attenuationColorB),
                vec3(1e-3), vec3(0.999));
            vec3  sigma_a    = -log(attColor) / max(m.attenuationDistance, 1e-4);
            float clampedPath = min(pathLength, m.attenuationDistance * 4.0);
            absorption        = exp(-sigma_a * clampedPath);
        }

        vec3 transmissionColor = transmittedLight * albedo * absorption;

        // Mix diffuse and transmission in linear space; specular and emissive always add on top
        localLinear = mix(diffuseLight, transmissionColor, transmission * (1.0 - metallic))
                    + specularLight + emissive;
    } else {
        localLinear = diffuseLight + specularLight + emissive;
    }

    vec3 color = encodeScene(localLinear);

    // ── Alpha ─────────────────────────────────────────────────────────────────
    // OPAQUE and MASK modes: alpha is always 1. BLEND keeps baseColor.a.
    // Transmission overwrites the background via refraction, so also force alpha=1.
    float finalAlpha = (m.alphaMode == 0 || m.alphaMode == 1 || transmission > 0.0)
                     ? 1.0
                     : baseColor.a;

    outColor = vec4(color, finalAlpha);
}
