#version 450
/// Shader declarations
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
layout(location = 0) in vec3 inUVW;
layout(location = 0) out vec4 outColor;

#define LIGHTING_SET 1
#include "lighting.glsl"

/// Shader entry
void main() {
    // Vulkan Y-flip for Cubemaps
    vec3 uvw = inUVW;
    uvw.y *= -1.0;
    vec3 color = textureLod(skyboxMap, uvw, 0.0).rgb;

    outColor = vec4(encodeScene(color * (1.0 - lighting.skyShade.rgb)), 1.0);
}
