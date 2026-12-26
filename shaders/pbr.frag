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

#define LIGHTING_SET 3
#include "lighting.glsl"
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
    uint  layers; // unorm: coat, combed, glow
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

#ifdef OBS_PICK
// The same surface asked for its name (see pick.c): what is thrown away here
// is what is thrown away there.
layout(location = 0) out uvec2 outPick;
vec4 outColor;
#else
layout(location = 0) out vec4 outColor;
#endif

#include "scene_color.glsl"

#include "dream_sky.glsl"
#define DREAM_WORLD
#include "screen_reflection.glsl"
#define MIRRORED(from, Ng, R, roughness) screenReflection(from, Ng, R, roughness)
#include "pbr_shading.glsl"

/// Main
/// Shader entry
void main() {
    MeshData m = pc.meshData.meshes[inMeshIndex & 0xffff];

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
#ifdef OBS_PICK
    if (m.alphaMode == 2 && baseColor.a < 0.02) discard;
    outPick = uvec2(uint((inMeshIndex & 0xffff) + 1) | (m.isWireframe != 0 ? 0x40000000u : 0u),
                    floatBitsToUint(gl_FragCoord.z));
    return;
#endif

    // ── Normal ────────────────────────────────────────────────────────────────
    vec3 N;
    float len = 1.0; // of the normal map: detail averaged away by distance shortens it
    if (m.normalMapIndex >= 0) {
        vec3 n  = texture(textures[nonuniformEXT(m.normalMapIndex)], inTexCoord).rgb * 2.0 - 1.0;
        n.y     = -n.y; // OpenGL-convention normal maps need Y flipped for Vulkan
        len     = length(n);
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
    roughness = settledRoughness(roughness, N, len);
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

    // ── Lighting ──────────────────────────────────────────────────────────────
    Surface s;
    s.position  = inWorldPos;
    s.Ng        = normalize(inTBN[2]);
    s.N         = N;
    s.albedo    = baseColor.rgb;
    s.metallic  = metallic;
    s.roughness = roughness;
    s.ao        = ao;
    s.reflects  = pc.iblEnabled != 0;
    vec4 layers = unpackUnorm4x8(m.layers);
    s.T         = normalize(inTBN[0]);
    s.coat      = layers.x;
    s.combed    = min(layers.y, 0.95);
    s.glow      = layers.z;

    // ── Emissive ──────────────────────────────────────────────────────────────
    s.emissive = m.emissiveFactor * m.emissiveStrength;
    if (m.emissiveIndex >= 0)
        s.emissive *= pow(texture(textures[nonuniformEXT(m.emissiveIndex)], inTexCoord).rgb, vec3(2.2));

    // ── Transmission (KHR_materials_transmission + volume + dispersion) ───────
    float transmission = m.transmissionFactor;
    if (m.transmissionIndex >= 0)
        transmission *= texture(textures[nonuniformEXT(m.transmissionIndex)], inTexCoord).r;
    s.transmission = transmission;
    s.pathLength   = 0.0;
    if (transmission > 0.0) {
        // Extract uniform scale from the model matrix to convert object-space
        // thickness to world-space path length
        float scaleX = length(m.model[0].xyz);
        float scaleY = length(m.model[1].xyz);
        float scaleZ = length(m.model[2].xyz);
        float worldScale = (scaleX + scaleY + scaleZ) * (1.0 / 3.0);

        float thickness = m.thicknessFactor;
        if (m.thicknessIndex >= 0)
            thickness *= texture(textures[nonuniformEXT(m.thicknessIndex)], inTexCoord).g;
        s.pathLength = thickness * worldScale; // 0 if no thickness data
    }
    s.ior                 = m.ior;
    s.dispersion          = m.dispersion;
    s.attenuationColor    = vec3(m.attenuationColorR, m.attenuationColorG, m.attenuationColorB);
    s.attenuationDistance = m.attenuationDistance;

    if (lighting.meshlets != 0.0) { // looking behind it: every cluster as a piece of its own
        float metres = distance(s.position, ubo.cameraPos.xyz);
        if (lighting.meshlets > 0.0 ? metres < lighting.meshlets : metres > -lighting.meshlets) {
            uint  h = uint(inMeshIndex) * 2654435761u + uint(inMeshIndex >> 16) * 40503u;
            vec3  c = 0.55 + 0.45 * cos(6.2832 * (float(h >> 16) / 65536.0 + vec3(0.0, 0.33, 0.67)));
            float lit = 0.35 + 0.65 * clamp(dot(N, normalize(vec3(0.4, 0.8, 0.3))), 0.0, 1.0);
            outColor = vec4(encodeDisplay(c * lit), m.alphaMode == 0 || m.alphaMode == 1 ? 1.0 : 0.5);
            return;
        }
    }
    vec3 color = encodeScene(shadeSurface(s));

    // ── Alpha ─────────────────────────────────────────────────────────────────
    // OPAQUE and MASK modes: alpha is always 1. BLEND keeps baseColor.a.
    // Transmission overwrites the background via refraction, so also force alpha=1.
    float finalAlpha = (m.alphaMode == 0 || m.alphaMode == 1 || transmission > 0.0)
                     ? 1.0
                     : baseColor.a;

    outColor = vec4(color, finalAlpha);
}
