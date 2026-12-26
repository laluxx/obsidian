#version 460
/// A bent pane of frosted glass over the finished picture
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
#include "scene_color.glsl"
layout(push_constant) uniform GlassPush {
    vec4 pane;  // middle and half size, in pixels from the top left
    vec4 shape; // bend, lean, how much of it is there, corner
    vec4 look;  // seconds, style of a lens or 0, exposure, bloom is there
    vec4 lens;  // see xray.glsl
} pc;
#include "xray.glsl"

vec2 flat_(vec2 p) { // on the pane, -1 to 1, upwards
    float u = (p.x - pc.pane.x) / pc.pane.z, v = (pc.pane.y - p.y) / pc.pane.w;
    return vec2(u, (v - pc.shape.y * u) / (1.0 + pc.shape.x * u * u));
}
vec3 seen(vec2 uv) { return tonemapACES(decodeScene(textureLod(sourceMap, uv, 0.0).rgb) * pc.look.z); }

/// Shader entry
void main() {
    vec2  size = vec2(textureSize(sourceMap, 0)), p = gl_FragCoord.xy;
    float grown = 0.86 + 0.14 * pc.shape.z, a = pc.shape.z;
    vec2  q = flat_(pc.pane.xy + (p - pc.pane.xy) / grown) * pc.pane.zw;
    vec2  d2 = abs(q) - pc.pane.zw + pc.shape.w;
    float d = length(max(d2, 0.0)) + min(max(d2.x, d2.y), 0.0) - pc.shape.w;
    if (d > 60.0) discard;
    if (d > 0.75) { // its shadow, lower than itself
        vec2 s = abs(q + vec2(0.0, 12.0)) - pc.pane.zw + pc.shape.w;
        float e = length(max(s, 0.0)) + min(max(s.x, s.y), 0.0) - pc.shape.w;
        outColor = vec4(0.0, 0.0, 0.0, 0.42 * a * exp(-max(e, 0.0) * 0.055));
        return;
    }
    // Near its edge the pane is thick and bends light inwards.
    vec2  n = normalize(q / pc.pane.zw + 1e-5) * vec2(1.0, -1.0);
    float edge = exp(d * 0.11), thin = exp(d * 0.5);
    vec2  bent = p - n * edge * 26.0;
    vec3  color;
    if (pc.look.y > 0.0) { // clear, and it shows what the picture is made of
        vec4 sweep = vec4(1e9, pc.look.y, pc.look.y, 1.0);
        color = xray(seen(p / size), vec3(0.0), sweep, pc.lens);
        color += 0.05 * edge;
    } else {
        vec3  sum = vec3(0.0);
        float turn = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))) * 6.2832, much = 0.0;
        for (int i = 0; i < 20; ++i) {
            float r = sqrt((float(i) + 0.5) / 20.0) * size.y * 0.022, t = float(i) * 2.39996 + turn;
            sum += seen((bent + r * vec2(cos(t), sin(t))) / size);
            much += 1.0;
        }
        color = sum / much;
        if (pc.look.w > 0.0)
            color = mix(color, tonemapACES(textureLod(bloomMap, bent / size, 0.0).rgb * pc.look.z), 0.5);
        float grey = dot(color, vec3(0.2126, 0.7152, 0.0722));
        color = mix(vec3(grey), color, 1.35);
        color = color * 0.30 / (0.55 + grey) + vec3(0.007, 0.009, 0.014);
    }
    // Light along the rim, a band that wanders over it, and colours where it is thickest.
    vec2  u = q / pc.pane.zw;
    float bow = u.x * u.x;
    float sheen = pow(max(1.0 - abs(u.x * 0.8 + u.y * 0.35 - 1.5 * sin(pc.look.x * 0.22)), 0.0), 6.0);
    color += (pc.look.y > 0.0 ? 0.02 : 0.045) * sheen + 0.03 * bow * smoothstep(-1.0, 1.0, u.y);
    vec3 rainbow = 0.5 + 0.5 * cos(6.2832 * (u.x * 0.55 + u.y * 0.35 + pc.look.x * 0.03 + vec3(0.0, 0.33, 0.67)));
    color += rainbow * edge * edge * 0.16;
    color += thin * (0.12 + 0.55 * smoothstep(0.0, 1.0, u.y * 0.8 - u.x * 0.3) + 0.10 * smoothstep(0.2, 1.0, -u.y));
    outColor = vec4(color, a * clamp(0.75 - d, 0.0, 1.0));
}
