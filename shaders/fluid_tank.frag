#version 460
/// fluid_tank.frag — looks through liquid: in, along, perhaps back, and out
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference_uvec2 : require
#include "scene_color.glsl"
#include "water_common.glsl"
#include "fluid_common.glsl"
layout(set = 3, binding = 0) uniform sampler3D density;
layout(location = 0) in vec3 inPos;
layout(location = 1) flat in vec3 inFace;
layout(location = 2) flat in int inTank;
layout(location = 0) out vec4 outColor;

Tank tank;
const float SURFACE = 0.36;
const vec3  LO = vec3(1.0), HI = vec3(NX, NY, NZ) - 1.0;

/// The liquid

vec2 sampled(vec3 p) { // cells
    p = clamp(p, LO + 0.02, HI - 0.02);
    return textureLod(density, vec3(p.xy / vec2(NX, NY), (p.z / float(NZ) + float(inTank)) / float(TANKS)), 0.0).xy;
}
float full(vec3 p) { return sampled(p).x - SURFACE; }
vec3 outward(vec3 p) {
    vec2 e = vec2(int(tank.absorb.w) == 3 ? 1.6 : 0.8, 0.0); // tension keeps mercury smooth
    vec3 g = vec3(full(p + e.xyy) - full(p - e.xyy), full(p + e.yxy) - full(p - e.yxy), full(p + e.yyx) - full(p - e.yyx));
    return dot(g, g) > 1e-8 ? -normalize(g) : vec3(0.0, 1.0, 0.0);
}
float boxExit(vec3 p, vec3 d, out vec3 wall) {
    vec3 t = max((LO - p) / d, (HI - p) / d);
    float m = min(t.x, min(t.y, t.z));
    wall = m == t.x ? vec3(sign(d.x), 0, 0) : m == t.y ? vec3(0, sign(d.y), 0) : vec3(0, 0, sign(d.z));
    return m;
}
// Goes on until it is no longer `wet`. Below 0 when the box ends first.
float march(vec3 p, vec3 d, float most, bool wet) {
    float before = 0.0;
    for (float t = 0.35; t < most; t += 0.6) {
        if ((full(p + d * t) > 0.0) != wet) {
            float lo = before, hi = t;
            for (int k = 0; k < 6; k++) {
                float m = 0.5 * (lo + hi);
                if ((full(p + d * m) > 0.0) != wet) hi = m; else lo = m;
            }
            return hi;
        }
        before = t;
    }
    return -1.0;
}
float ballAt(vec3 p, vec3 d) {
    if (tank.ball.w <= 0.0) return 1e9;
    vec3  o = p - tank.ball.xyz;
    float b = dot(o, d), c = dot(o, o) - tank.ball.w * tank.ball.w, q = b * b - c;
    if (q < 0.0) return 1e9;
    float t = -b - sqrt(q);
    return t > 0.0 ? t : 1e9;
}

/// The room, as far as one sees it in here

float soft(float x, float a, float b, float w) { return smoothstep(a - w, a + w, x) * smoothstep(b + w, b - w, x); }
vec3 room(vec3 from, vec3 d) { // world
    float back = tank.at.w > 0.5 ? 1.0 : -1.0;
    float wall = back > 0.0 ? tank.at.z + float(NZ) * H + 0.20 : tank.at.z - 0.20;
    vec3  mid = tank.at.xyz + 0.5 * vec3(NX, NY, NZ) * H;
    if (d.z * back > 1e-3) {
        vec3 hit = from + d * ((wall - from.z) / d.z);
        vec3 s = project(hit);
        vec2 q = abs(hit.xy - mid.xy) / vec2(1.10, 0.68);
        float lit = (1.0 - smoothstep(0.97, 1.0, q.x)) * (1.0 - smoothstep(0.97, 1.0, q.y));
        vec3 guess = tank.panel.rgb * mix(0.35, 1.15, clamp((hit.y - mid.y) / 1.3 + 0.5, 0.0, 1.0)) * lit + 0.010;
        if (s.z > 0.05 && insideView(s.xy)) {
            float there = viewDistance(rawDepth(s.xy));
            if (abs(there - s.z) < 0.12) return decodeScene(textureLod(sceneMap, s.xy, 0.0).rgb);
        }
        return guess;
    }
    // Two lines of light under the ceiling, and the tanks across the aisle.
    vec3 c = vec3(0.045, 0.046, 0.052) * (0.7 + 0.6 * d.y);
    if (d.y < -0.02) { // the floor, brighter under the lines
        vec3 hit = from - d * (from.y / d.y);
        float under = exp(-0.45 * abs(hit.z + 3.15)) * soft(hit.x, -30.0, -21.4, 0.4);
        c += vec3(0.30, 0.29, 0.28) * tank.room.x * under * mix(1.0, 0.45, step(abs(hit.z + 3.15), 0.3) * soft(hit.x, -27.4, -24.4, 0.02));
    }
    if (d.y > 0.02) {
        vec3 hit = from + d * ((3.35 - from.y) / d.y);
        float z = abs(hit.z + 3.15);
        c += vec3(5.5, 5.2, 4.8) * tank.room.x * soft(z, 0.55, 0.67, 0.02 + 0.01 * distance(hit, from)) * soft(hit.x, -29.4, -22.0, 0.1);
    }
    if (d.z * back < -1e-3) {
        vec3 hit = from + d * ((mid.z - back * 7.8 - from.z) / d.z);
        bool west = hit.x < -25.9;
        vec3 there = back > 0.0 ? (west ? vec3(0.55, 0.95, 1.05) : vec3(1.15, 0.72, 0.25))
                                : (west ? vec3(1.30, 0.42, 0.10) : vec3(0.85, 0.90, 1.00));
        float high = smoothstep(1.20, 1.28, hit.y); // liquid below, bare light above
        c += mix(there, vec3(0.95), 0.6 * high) * soft(hit.y, 0.75, 1.95, 0.03) * soft(abs(hit.x + 25.9), 0.90, 2.92, 0.03);
    }
    return c;
}
float fresnel(float c, float eta) {
    float g2 = eta * eta - 1.0 + c * c;
    if (g2 <= 0.0) return 1.0;
    float g = sqrt(g2), a = (g - c) / (g + c), b = (c * (g + c) - 1.0) / (c * (g - c) + 1.0);
    return 0.5 * a * a * (1.0 + b * b);
}
vec3 metal(vec3 from, vec3 d, vec3 n, vec3 tint) {
    vec3 r = reflect(d, n);
    float f = pow(1.0 - max(dot(-d, n), 0.0), 5.0);
    return room(from, r) * mix(tint, vec3(1.0), f);
}
vec3 worldOf(vec3 p) { return tank.at.xyz + p * H; }

/// Noise, for crusts
float hash(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
vec3 glowing(float heat) { // red, orange, nearly white
    return vec3(1.0, 0.24, 0.035) * pow(heat, 2.2) * 5.0 + vec3(1.0, 0.62, 0.22) * pow(heat, 7.0) * 7.0;
}

/// Shader entry
void main() {
    vec3 eye = ubo.cameraPos.xyz;
    if (dot(inFace, eye - inPos) <= 0.0) discard;
    tank = Tanks(floatBitsToUint(pc.spare)).tank[inTank];
    int  what = int(tank.absorb.w);
    vec3 d = normalize(inPos - eye), p = (inPos - tank.at.xyz) / H, wall;
    float most = boxExit(p, d, wall), ball = ballAt(p, d);
    vec3 n = inFace, color;
    float start = 0.0;
    if (full(p + d * 0.05) <= 0.0) {
        start = march(p, d, most, false);
        if (start < 0.0 || ball < start) {
            if (ball > most) discard;
            start = -1.0;
        }
    }
    if (start < 0.0) { // steel, out in the air
        p += d * ball;
        n = normalize(p - tank.ball.xyz);
        color = metal(worldOf(p), d, n, vec3(0.62, 0.61, 0.60));
    } else {
        bool glass = start == 0.0;
        p += d * start;
        if (!glass) n = outward(p);
        if (dot(n, d) > 0.0) n = normalize(n - d * (dot(n, d) + 0.02));
        vec2 here = sampled(p);
        vec3 w = worldOf(p);
        if (what == 3) { // mercury
            color = metal(w, d, n, vec3(0.78, 0.77, 0.76));
        } else if (what == 2) { // lava
            float heat = here.y;
            vec3  q = p * 0.55 + vec3(0.0, 0.0, tank.ball_v.w * 0.05);
            float plates = noise(q) * 0.55 + noise(q * 2.7) * 0.30 + noise(q * 7.0) * 0.15;
            float crust = smoothstep(0.30, 0.62, plates + (glass ? 0.10 : 0.22) - heat * 0.42);
            vec3  rock = vec3(0.030, 0.024, 0.022) * (0.4 + 0.6 * max(n.y, 0.0)) * (0.5 + plates);
            color = mix(glowing(clamp(0.45 + 0.60 * heat - 0.25 * plates, 0.0, 1.0)), rock + glowing(0.30 * heat), crust);
            color += room(w, reflect(d, n)) * 0.03;
        } else {
            float eta = what == 1 ? 1.49 : 1.333;
            float F = fresnel(max(dot(-d, n), 0.0), eta);
            vec3  mirrored = room(w, reflect(d, n)), clear = vec3(1.0), light = vec3(0.0), r = refract(d, n, 1.0 / eta);
            vec3  sigma = tank.absorb.rgb * H;
            // Up to three stretches inside; each may end in a mirror.
            for (int leg = 0; leg < 3; leg++) {
                p += r * 0.12;
                float to = boxExit(p, r, wall), hit = ballAt(p, r), end = march(p, r, min(to, hit), true);
                bool  open = end >= 0.0;
                float len = open ? end : min(to, hit);
                vec3  dim = exp(-sigma * len);
                light += clear * tank.scatter.rgb * tank.panel.rgb * (1.0 - dim);
                clear *= dim;
                p += r * len;
                if (!open && hit <= to) {
                    light += clear * metal(worldOf(p), r, normalize(p - tank.ball.xyz), vec3(0.62, 0.61, 0.60));
                    clear = vec3(0.0);
                    break;
                }
                vec3 m = open ? outward(p) : wall;
                if (dot(m, r) < 0.0) m = normalize(m - r * (dot(m, r) - 0.02));
                if (!open && wall.y < -0.5) { clear *= 0.0; light += dim * 0.012; break; } // the dark base
                vec3 o = refract(r, -m, eta);
                if (dot(o, o) > 0.01) {
                    // Back into the air of the tank; it may meet liquid again, which is let pass.
                    light += clear * room(worldOf(p), o);
                    clear = vec3(0.0);
                    break;
                }
                r = reflect(r, m);
            }
            light += clear * tank.panel.rgb * 0.25;
            color = mix(light, mirrored, F);
            if (what == 0) {
                float foam = smoothstep(0.10, 0.75, here.y + (noise(p * 2.3) - 0.5) * 0.35);
                color = mix(color, tank.panel.rgb * 0.75 + 0.05, foam * 0.8);
            }
        }
        if (glass) color = mix(color, room(w, reflect(d, inFace)), fresnel(max(dot(-d, inFace), 0.0), 1.45) * 0.7);
    }
    vec4 c = ubo.vp * vec4(worldOf(p), 1.0);
    gl_FragDepth = start < 0.0 || start > 0.0 ? clamp(c.z / c.w, 0.0, 1.0) : gl_FragCoord.z;
    outColor = vec4(encodeScene(color), 1.0);
}
