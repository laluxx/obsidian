#version 460
/// Half-resolution sun shafts and ambient occlusion
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"

struct DirLight { vec4 direction; vec4 color; };
struct PointLight { vec4 position; vec4 color; };
layout(set = 1, binding = 0) uniform LightingUBO {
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
} lighting;
layout(set = 1, binding = 5) uniform sampler2DShadow shadowMap;

layout(push_constant) uniform AirPush {
    vec4 right;   // camera basis in world space, scaled to the view edge
    vec4 up;
    vec4 forward;
    vec4 eye;     // w = shaft strength
    vec2 depth;   // view distance = depth.y / (d + depth.x)
    float aoRadius;
    float density;
} pc;

const int   STEPS = 20;
const float REACH = 36.0;

float viewDistance(vec2 uv) {
    return pc.depth.y / (textureLod(depthMap, uv, 0.0).r + pc.depth.x);
}
vec3 ray(vec2 uv) { // unit view depth
    vec2 ndc = uv * 2.0 - 1.0;
    return pc.forward.xyz + pc.right.xyz * ndc.x + pc.up.xyz * ndc.y;
}
// A 4x4 tile the composite's 4x4 filter averages away exactly.
float bayer(ivec2 p) {
    const float tile[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (tile[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}
float sunlit(vec3 p) {
    for (int c = 0; c < 4; c++) {
        vec3 s = (lighting.cascadeSpace[c] * vec4(p, 1.0)).xyz;
        if (max(abs(s.x), abs(s.y)) > 0.97) continue;
        if (s.z >= 1.0) return 1.0;
        return textureLod(shadowMap, vec3((s.xy * 0.5 + 0.5) * 0.5 + vec2(c & 1, c >> 1) * 0.5, s.z), 0.0);
    }
    return 1.0;
}
float shafts(vec3 dir, float distance_, float noise) {
    if (pc.eye.w <= 0.0 || lighting.sun.color.w <= 0.0 || lighting.shadowsEnabled == 0) return 0.0;
    float len  = min(distance_, REACH);
    float mu   = dot(dir, normalize(-lighting.sun.direction.xyz));
    const float g = 0.62;
    float phase = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5) * 0.0796 + 0.015;
    float sum = 0.0;
    for (int i = 0; i < STEPS; i++) {
        // Steps lengthen with distance, where the eye resolves less.
        float a = (float(i) + noise) / float(STEPS);
        float t = len * a * a;
        vec3  p = pc.eye.xyz + dir * t;
        sum += sunlit(p) * exp(-max(p.y, 0.0) * 0.16 - t * pc.density) * 2.0 * a * len / float(STEPS);
    }
    return sum * phase * pc.density * pc.eye.w;
}
// Horizon-based occlusion over two slices, in view space.
float occlusion(vec2 uv, float z, float noise) {
    if (pc.aoRadius <= 0.0 || z > 60.0) return 1.0;
    vec2  texel = 1.0 / vec2(textureSize(depthMap, 0));
    vec2  tan_  = vec2(length(pc.right.xyz), length(pc.up.xyz));
    #define VIEW(u, d) vec3(((u) * 2.0 - 1.0) * tan_ * (d), (d))
    vec3 P = VIEW(uv, z);
    // The smaller of the two differences stays on this surface at edges.
    vec2 dx = vec2(texel.x * 2.0, 0.0), dy = vec2(0.0, texel.y * 2.0);
    vec3 xa = VIEW(uv + dx, viewDistance(uv + dx)) - P, xb = P - VIEW(uv - dx, viewDistance(uv - dx));
    vec3 ya = VIEW(uv + dy, viewDistance(uv + dy)) - P, yb = P - VIEW(uv - dy, viewDistance(uv - dy));
    vec3 N  = normalize(cross(abs(xa.z) < abs(xb.z) ? xa : xb, abs(ya.z) < abs(yb.z) ? ya : yb));
    if (dot(N, P) > 0.0) N = -N;
    vec2 radius = min(pc.aoRadius / (z * tan_ * 2.0), vec2(0.18));
    float open = 0.0, total = 0.0;
    for (int slice = 0; slice < 4; slice++) {
        float a   = (float(slice) + noise) * 1.5707963;
        vec2  dir = vec2(cos(a), sin(a)) * radius;
        for (int i = 0; i < 4; i++) {
            float s  = (float(i) + fract(noise * 7.0 + float(slice) * 0.37)) / 4.0;
            vec2  u  = uv + dir * (s * s + 0.02);
            vec3  d  = VIEW(u, viewDistance(u)) - P;
            float l  = length(d);
            float sn = max(dot(d, N) / max(l, 1e-4) - 0.10, 0.0);
            open    += sn * clamp(1.0 - l / pc.aoRadius, 0.0, 1.0);
            total   += 1.0;
        }
    }
    return clamp(1.0 - 3.4 * open / total, 0.0, 1.0);
}

/// Shader entry
void main() {
    float noise = bayer(ivec2(gl_FragCoord.xy));
    float raw   = textureLod(depthMap, inUV, 0.0).r;
    float z     = pc.depth.y / (raw + pc.depth.x);
    vec3  along = ray(inUV);
    float unit_ = length(along);
    outColor = vec4(shafts(along / unit_, z * unit_, noise),
                    raw >= 1.0 ? 1.0 : occlusion(inUV, z, noise), z, 1.0);
}
