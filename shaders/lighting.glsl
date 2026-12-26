/// lighting.glsl — the lighting set as every fragment shader sees it
// The includer defines LIGHTING_SET. The WebGL edition fills the same structure,
// with one shadow map for the whole house instead of four cascades.
#ifndef SHADOW_CASCADES
#define SHADOW_CASCADES 4
#define SHADOW_GRID 2 // tiles along one side of the atlas
#endif

struct PointLight {
    vec4 position; // xyz=pos, w=radius
    vec4 color;    // xyz=color, w=intensity
};
struct DirLight {
    vec4 direction;
    vec4 color; // w=intensity
};
layout(set = LIGHTING_SET, binding = 0) uniform LightingUBO {
    DirLight   sun;
    PointLight pointLights[8];
    int        pointLightCount;
    float      ambientIntensity;
    int        iblEnabled;
    int        shadowsEnabled;
    vec4       cameraPos;
    mat4       cascadeSpace[SHADOW_CASCADES];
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
    vec4       skyShade;          // rgb=share of sky light removed (night); w=how far dream_sky replaces it
} lighting;

layout(set = LIGHTING_SET, binding = 1) uniform samplerCube irradianceMap;
layout(set = LIGHTING_SET, binding = 2) uniform samplerCube prefilterMap;
layout(set = LIGHTING_SET, binding = 3) uniform sampler2D   brdfLUT;
layout(set = LIGHTING_SET, binding = 4) uniform samplerCube skyboxMap;
layout(set = LIGHTING_SET, binding = 5) uniform sampler2DShadow shadowMap;
layout(set = LIGHTING_SET, binding = 8) uniform sampler2D        shadowDepthMap;
layout(set = LIGHTING_SET, binding = 9) uniform sampler3D        skyVisibility;
layout(set = LIGHTING_SET, binding = 10) uniform sampler3D       skyBounce;
