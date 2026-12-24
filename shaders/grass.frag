#version 460
/// Shader declarations
#extension GL_GOOGLE_include_directive : require
#include "scene_color.glsl"
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inBlade;
layout(location = 3) in flat uint inPetal;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform UBO {
    mat4  vp;
    mat4  view;
    mat4  proj;
    vec4  cameraPos;
    float time;
} ubo;

struct DirLight { vec4 direction; vec4 color; };
struct PointLight { vec4 position; vec4 color; };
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
    int        hzbValid;
    int        multiViewCullingDisabled;
    int        _pad2;
    vec4       cascadeTexelWorld;
    vec4       cascadeDepthRange;
    vec4       shadowParams;
    vec4       skyVolumeMin;
    vec4       skyVolumeSize;
    vec4       skyShade;
} lighting;
layout(set = 3, binding = 1) uniform samplerCube     irradianceMap;
layout(set = 3, binding = 5) uniform sampler2DShadow shadowMap;
layout(set = 3, binding = 9)  uniform sampler3D      skyVisibility;
layout(set = 3, binding = 10) uniform sampler3D      skyBounce;

#include "sky_volume.glsl"

// Blades overlap many times per pixel, so four jittered taps stand in for the
// full penumbra search that ordinary surfaces use.
float bladeShadow(vec3 p) {
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    for (int c = 0; c < 4; c++) {
        vec3 s = (lighting.cascadeSpace[c] * vec4(p, 1.0)).xyz;
        if (max(abs(s.x), abs(s.y)) > 0.97) continue;
        if (s.z >= 1.0) return 1.0;
        vec2  uv  = (s.xy * 0.5 + 0.5) * 0.5 + vec2(c & 1, c >> 1) * 0.5;
        float bias = 1.5 * lighting.cascadeTexelWorld[c] / lighting.cascadeDepthRange[c];
        float lit = 0.0;
        for (int i = 0; i < 4; i++) {
            float a = (float(i) + noise) * 1.5707963;
            lit += textureLod(shadowMap, vec3(uv + vec2(cos(a), sin(a)) * 1.8 * lighting.shadowParams.y,
                                              s.z - bias), 0.0);
        }
        return mix(1.0, lit * 0.25, lighting.shadowParams.w);
    }
    return 1.0;
}

/// Shader entry
void main() {
    float t = inBlade.x;
    vec3  V = normalize(ubo.cameraPos.xyz - inPos);
    vec3  N = normalize(inNormal);
    if (dot(N, V) < 0.0) N = -N;
    // Distant blades are smaller than a pixel; lean on the field's normal.
    float dist = distance(ubo.cameraPos.xyz, inPos);
    float far  = smoothstep(4.0, 40.0, dist);
    N = normalize(mix(N, vec3(0.0, 1.0, 0.0), mix(0.30, 0.85, far)));

    // Cool shaded bases, saturated middles, sun-bleached tips.
    vec3 fresh = mix(vec3(0.012, 0.040, 0.010), vec3(0.085, 0.215, 0.028), smoothstep(0.0, 0.6, t));
    fresh      = mix(fresh, vec3(0.200, 0.310, 0.060), smoothstep(0.55, 1.0, t));
    vec3 dry   = mix(vec3(0.050, 0.055, 0.016), vec3(0.390, 0.340, 0.120), t);
    vec3 albedo = mix(fresh, dry, inBlade.z * inBlade.z * 0.75);
    albedo *= 1.0 - 0.16 * (1.0 - abs(inBlade.y)) * (1.0 - far); // midrib

    float occlusion = mix(0.16, 1.0, smoothstep(0.0, 0.80, t)) * inBlade.w;
    occlusion = mix(occlusion, 0.8, smoothstep(15.0, 45.0, dist));
    float translucent = 0.9;
    if (inPetal != 0u) {
        const vec3 petals[4] = vec3[4](vec3(0.88, 0.86, 0.80), vec3(0.90, 0.58, 0.05),
                                       vec3(0.42, 0.22, 0.72), vec3(0.46, 0.36, 0.17));
        albedo      = petals[inPetal - 1u];
        occlusion   = 1.0;
        translucent = 0.6;
    }

    vec3 light = vec3(0.0);
    if (lighting.sun.color.w > 0.0) {
        vec3  L   = normalize(-lighting.sun.direction.xyz);
        vec3  sun = lighting.sun.color.rgb * lighting.sun.color.w;
        float vis = lighting.shadowsEnabled != 0 ? bladeShadow(inPos) : 1.0;
        float NdotL   = dot(N, L);
        float diffuse = clamp(NdotL * 0.8 + 0.2, 0.0, 1.0);
        // Light leaking through thin blades glows when looking at the sun.
        float through = pow(clamp(dot(V, -L), 0.0, 1.0), 3.0) * translucent + 0.16;
        vec3  filtered = albedo * (inPetal != 0u ? vec3(1.0) : vec3(1.25, 1.15, 0.35));
        // Waxy blades mirror the sun along their length.
        vec3  H     = normalize(L + V);
        float F     = 0.04 + 0.96 * pow(1.0 - max(dot(V, H), 0.0), 5.0);
        float sheen = pow(max(dot(N, H), 0.0), 42.0) * 3.4 * F * smoothstep(0.2, 0.9, t);
        light += sun * vis * occlusion *
                 ((albedo * diffuse + filtered * through * t) * 0.318 * 1.7 + sheen * (1.0 - 0.7 * far));
    }
    vec3 ambient = lighting.iblEnabled != 0
                 ? texture(irradianceMap, vec3(N.x, -N.y, N.z)).rgb : vec3(1.0);
    SkyAmbient sky = skyAmbient(inPos, vec3(0.0, 1.0, 0.0), N, N);
    ambient = ambient * sky.diffuse + sky.bounce * (1.0 - sky.diffuse);
    light  += ambient * albedo * occlusion * lighting.ambientIntensity * 1.2 *
              (1.0 - lighting.skyShade.rgb);
    // Lanterns and lamps; blades are thin enough to be lit from both sides.
    for (int i = 0; i < lighting.pointLightCount; ++i) {
        vec3  to   = lighting.pointLights[i].position.xyz - inPos;
        float d    = length(to);
        float fall = clamp(1.0 - pow(d / max(lighting.pointLights[i].position.w, 1e-3), 4.0), 0.0, 1.0);
        light += lighting.pointLights[i].color.rgb * lighting.pointLights[i].color.w * albedo * occlusion *
                 (0.35 + 0.65 * abs(dot(N, to / d))) * 0.318 * fall * fall / (d * d + 0.05);
    }
    outColor = vec4(encodeScene(light), 1.0);
}
