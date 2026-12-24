#version 450
/// Shader declarations
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
layout(location = 0) in vec3 inUVW;
layout(location = 0) out vec4 outColor;

struct PointLight { vec4 position; vec4 color; };
layout(set = 1, binding = 0) uniform LightingUBO {
    vec4       sun[2];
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
    int        hzbValid;
    int        multiViewCullingDisabled;
    int        _pad2;
    vec4       cascadeTexelWorld;
    vec4       cascadeDepthRange;
    vec4       shadowParams;
    vec4       skyVolumeMin;
    vec4       skyVolumeSize;
    vec4       skyShade;          // rgb=share of sky light removed
} lighting;
layout(set = 1, binding = 4) uniform samplerCube skyboxMap;

/// Shader entry
void main() {
    // Vulkan Y-flip for Cubemaps
    vec3 uvw = inUVW;
    uvw.y *= -1.0;
    vec3 color = textureLod(skyboxMap, uvw, 0.0).rgb;

    outColor = vec4(encodeScene(color * (1.0 - lighting.skyShade.rgb)), 1.0);
}
