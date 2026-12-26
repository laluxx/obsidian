#version 460
/// Turns scene light into display colour
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
#include "scene_color.glsl"

layout(push_constant) uniform TonemapPush {
    float exposure;
    float bloom;
    float vignette;
    float grain;
    int   curve; // 0 ACES, 1 AgX
    float seed;
    float saturation;
    float outline; // width in pixels; 0 without a selection
    vec4  dark;    // what shadows lean to, grey for nowhere; w = how far
    vec4  bright;  // the same for lights; w = how much of a painting it is
} pc;

// AgX (Troy Sobotka), with Benjamin Wrensch's polynomial for its curve. It
// rolls saturated highlights off towards white instead of clipping their hue.
vec3 agx(vec3 c) {
    const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                            0.0784335999999992, 0.878468636469772, 0.0784336,
                            0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                             -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                             -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    vec3 x  = clamp((log2(max(inset * c, 1e-10)) + 12.47393) / (12.47393 + 4.026069), 0.0, 1.0);
    vec3 x2 = x * x, x4 = x2 * x2;
    x = 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
    // A little more slope and colour than the neutral base look.
    x = pow(max(x, 0.0), vec3(1.32));
    x = mix(vec3(dot(x, vec3(0.2126, 0.7152, 0.0722))), x, pc.saturation);
    return pow(max(outset * x, 0.0), vec3(2.2));
}

// Kuwahara: of four squares that meet here, the calmest one's colour. Edges stay,
// texture turns into strokes.
vec3 strokes(ivec2 at) {
    ivec2 last = textureSize(sourceMap, 0) - 1;
    int   step_ = max(1, (last.y + 360) / 1080);
    vec3  best = vec3(0.0);
    float weight = 0.0;
    for (int q = 0; q < 4; ++q) {
        ivec2 way = ivec2((q & 1) * 2 - 1, (q & 2) - 1);
        vec3  sum = vec3(0.0), square = vec3(0.0);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) {
                vec3 c = texelFetch(sourceMap, clamp(at + ivec2(x, y) * way * step_, ivec2(0), last), 0).rgb;
                sum += c;
                square += c * c;
            }
        sum /= 16.0;
        vec3  spread = abs(square / 16.0 - sum * sum);
        float calm = 1.0 / (1e-5 + pow(spread.r + spread.g + spread.b, 2.0) * 4e3);
        best += sum * calm;
        weight += calm;
    }
    return best / weight;
}

// How much of a thin line around the selection covers this pixel. Where
// something stands in front of it, the line is faint.
float outlineCoverage() {
    ivec2 at = ivec2(gl_FragCoord.xy), last = textureSize(selectionMap, 0) - 1;
    if (texelFetch(selectionMap, at, 0).r < 1.0) return 0.0;
    float line = 0.0;
    int reach = int(ceil(pc.outline)) + 1;
    for (int y = -reach; y <= reach; ++y)
        for (int x = -reach; x <= reach; ++x) {
            ivec2 p = clamp(at + ivec2(x, y), ivec2(0), last);
            float d = texelFetch(selectionMap, p, 0).r;
            if (d >= 1.0) continue;
            float cover = clamp(pc.outline + 0.5 - length(vec2(x, y)), 0.0, 1.0);
            bool hidden = texelFetch(depthMap, p, 0).r < d - 2e-5;
            line = max(line, cover * (hidden ? 0.35 : 1.0));
        }
    return line;
}

/// Shader entry
void main() {
    vec3 seen = texelFetch(sourceMap, ivec2(gl_FragCoord.xy), 0).rgb;
    if (pc.bright.w > 0.0)
        seen = mix(seen, strokes(ivec2(gl_FragCoord.xy)), pc.bright.w);
    vec3 light = decodeScene(seen);
    if (pc.bloom > 0.0)
        light = mix(light, textureLod(bloomMap, inUV, 0.0).rgb, pc.bloom);
    vec2  from = (inUV - 0.5) * 2.0;
    float edge = dot(from, from) * 0.5;
    light *= pc.exposure * SCENE_EXPOSURE * (1.0 - pc.vignette * edge * edge);

    vec3 color = clamp(pc.curve == 1 ? agx(light) : tonemapACES(light), 0.0, 1.0);
    if (pc.dark.w > 0.0) {
        float high = smoothstep(0.02, 0.60, dot(color, vec3(0.2126, 0.7152, 0.0722)));
        color = clamp(mix(color, color * 2.0 * mix(pc.dark.rgb, pc.bright.rgb, high), pc.dark.w), 0.0, 1.0);
    }
    if (pc.grain > 0.0) {
        // Hides banding too: about one display step, in display space.
        float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy + pc.seed * 5.588238, vec2(0.06711056, 0.00583715)))) - 0.5;
        vec3  s = pow(color, vec3(1.0 / 2.2)) + n * pc.grain;
        color   = pow(clamp(s, 0.0, 1.0), vec3(2.2));
    }
    if (pc.outline > 0.0)
        color = mix(color, vec3(1.0, 0.33, 0.03), outlineCoverage());
    outColor = vec4(color, 1.0);
}
