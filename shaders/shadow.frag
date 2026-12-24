#version 450
/// shadow.frag — coverage for masked, blended and transmissive casters
// Opaque casters use the depth-only pipeline and never run this shader.
#extension GL_EXT_nonuniform_qualifier : enable
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_buffer_reference2    : require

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
layout(set = 1, binding = 0) uniform sampler2D textures[];

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshBuffer {
    MeshData meshes[];
};

layout(push_constant) uniform PC {
    int        ambientOcclusionEnabled;
    int        iblEnabled;
    int        meshIndex;
    int        cascadeIndex;
    MeshBuffer meshData;
} pc;

layout(location = 1) in vec2     inTexCoord;
layout(location = 2) in vec4     inColor;
layout(location = 6) in flat int inMeshIndex;

/// Shader entry
void main() {
    MeshData m = pc.meshData.meshes[inMeshIndex];
    float alpha = m.baseColorFactor.a * inColor.a;
    if (m.albedoIndex >= 0)
        alpha *= texture(textures[nonuniformEXT(m.albedoIndex)], inTexCoord).a;

    if (m.alphaMode == 1) {
        if (alpha < m.alphaCutoff) discard;
        return;
    }
    // Stochastic coverage: the shadow filter averages it into a soft tint.
    if (m.alphaMode != 2) alpha = 1.0;
    float coverage = alpha * (1.0 - 0.8 * clamp(m.transmissionFactor, 0.0, 1.0));
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    if (coverage <= noise) discard;
}
