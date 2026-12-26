#version 460
/// Marches through one brick, and lights what it meets
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : enable
layout(set = 0, binding = 0) uniform UBO { mat4 vp; mat4 view; mat4 proj; vec4 cameraPos; float time; } ubo;
#include "field_common.glsl"
layout(set = 1, binding = 0) uniform sampler3D distances;
layout(set = 1, binding = 1) uniform sampler3D colors;
layout(set = 1, binding = 2) uniform sampler3D stuffs;
#define LIGHTING_SET 2
#include "lighting.glsl"
#include "shadow_sampling.glsl"
#include "sky_volume.glsl"
layout(push_constant) uniform Push { Field field; mat4 before; vec4 eye; float hzb, tall; } pc;
layout(location = 0) out vec4 outColor;

#include "field_march.glsl"

/// Anywhere
// Metres to the nearest surface, from the finest grid that has the place. Where
// that holds no brick it is only what one can go without meeting anything.
bool known;
float distanceAt(vec3 p, int first, out float v) {
    known = false;
    for (int l = first; l < LEVELS; ++l) {
        v = pc.field.level[l].voxel.x;
        vec3  g = p / (7.0 * v);
        ivec3 b = ivec3(floor(g));
        if (any(lessThan(b, pc.field.level[l].low.xyz)) || any(greaterThanEqual(b, pc.field.level[l].low.xyz + SIDE))) continue;
        uint cell = pc.field.cells.cell[cellOf(l, b)];
        known = (cell & HAS_BRICK) != 0u;
        if (known)
            return textureLod(distances, atlasAt(int(cell & 0xffffffu), (g - vec3(b)) * 7.0), 0.0).r * v;
        float d = unpackHalf2x16(cell).x, off = length(g - vec3(b) - 0.5) * 7.0 * v;
        return d >= 0.0 ? max(d - off, 0.5 * v) : min(d + off, -0.5 * v);
    }
    v = pc.field.level[LEVELS - 1].voxel.x;
    return 20.0;
}
// How much of the sun gets past everything else, softer the further it is.
int from_ = 0; // the grid the surface itself is of: a finer one has it elsewhere
float fieldShade(vec3 p, vec3 Ng, vec3 L) {
    float v = pc.field.level[from_].voxel.x, seen = 1.0, t = v * 1.5;
    p += Ng * v * 1.2;
    for (int i = 0; i < 44 && t < 90.0; ++i) {
        float d = distanceAt(p + L * t, from_, v);
        if (known || d < 0.0) seen = min(seen, 0.5 + 0.5 * d / (0.030 * t + 0.02));
        if (seen <= 0.0) return 0.0;
        t += clamp(d * 0.95, v * 0.6, 8.0);
    }
    return seen * seen * (3.0 - 2.0 * seen);
}
float fieldOpen(vec3 p, vec3 N) { // of the sky, by a few steps outwards
    float lost = 0.0, much = 1.0, v;
    for (int i = 1; i <= 4; ++i) {
        float h = 0.10 * float(i * i);
        float d = distanceAt(p + N * h, from_, v);
        if (known || d < 0.0) lost += max(h - d, 0.0) * much / h;
        much *= 0.62;
    }
    return clamp(1.0 - 0.46 * lost, 0.05, 1.0);
}

#include "scene_color.glsl"
#include "dream_sky.glsl"
#define DREAM_WORLD
#define MIRRORED(from, Ng, R, roughness) vec4(0.0)
#define ALSO_SHADED(p, Ng, L) fieldShade(p, Ng, L)
#define SURFACE_OPAQUE
#include "pbr_shading.glsl"

vec3 anyColor(uint i) {
    i = i * 2654435761u;
    return 0.55 + 0.45 * cos(6.2832 * (float(i >> 16) / 65536.0 + vec3(0.0, 0.33, 0.67)));
}
vec3 heat(float x) { return clamp(vec3(1.5) - abs(4.0 * clamp(x, 0.0, 1.0) - vec3(3.0, 2.0, 1.0)), 0.0, 1.0); }

/// Shader entry
void main() {
    Met   m = march();
    int   slot = m.slot, steps = m.steps;
    Brick b = m.b;
    float v = m.v, t = m.t;
    vec3  base = m.base, way = m.way, p = m.p;

    /// Shape
    float u;
    vec3  N = vec3(0.0);
    for (int i = 0; i < 4; ++i) { // the slope, asked at the corners of a tetrahedron
        vec3 e = vec3((i + 3 >> 1 & 1) * 2 - 1, (i >> 1 & 1) * 2 - 1, (i & 1) * 2 - 1);
        N += e * distanceAt(p + e * 0.55 * v, b.at.w, u);
    }
    N = dot(N, N) > 1e-12 ? normalize(N) : -way;
    if (dot(N, way) > 0.0) N = normalize(N - way * dot(N, way) * 1.02);
    vec3 where = atlasAt(slot, (p - base) / v);
    vec3 paint = textureLod(colors, where, 0.0).rgb, stuff = textureLod(stuffs, where, 0.0).rgb;
    paint *= paint;

    /// Looks behind it
    int view = distance(p, ubo.cameraPos.xyz) < pc.field.reach ? pc.field.view & 255 : pc.field.view >> 8;
    if (view > 0) {
        float lit = 0.35 + 0.65 * clamp(dot(N, normalize(vec3(0.4, 0.8, 0.3))), 0.0, 1.0);
        vec3  c = paint;
        if (view == 1) c = anyColor(uint(slot)) * lit;
        else if (view == 2) c = heat(1.0 - float(b.at.w) / float(LEVELS - 1)) * lit;
        else if (view == 3) c = mix(vec3(0.10, 0.11, 0.13) * (0.5 + lit), vec3(1.0, 0.45, 0.08), exp(-float(pc.field.frame - b.born) * 0.06));
        else if (view == 4) c = heat(float(steps) / 24.0);
        else if (view == 5) c = N * 0.5 + 0.5;
        else if (view == 6) { // level lines of the distances themselves, on a cut that sweeps through
            float d = distanceAt(p + N * 0.25, 0, u);
            c = mix(vec3(0.12, 0.25, 0.45), vec3(0.95, 0.80, 0.45), smoothstep(0.1, 0.3, d)) * (0.6 + 0.4 * smoothstep(0.3, 0.5, abs(fract(d * 40.0) - 0.5) * 2.0)) * lit;
        }
        outColor = vec4(encodeDisplay(c), 1.0);
        return;
    }

    /// Light
    from_ = b.at.w;
    // Grain finer than the grid, so that nothing looks moulded from soap.
    float grain = dreamNoise(p.xz * 9.0 + p.y * 7.0) - 0.5, fine = dreamNoise(p.zy * 37.0 + p.x * 29.0) - 0.5;
    float nearby = 1.0 - smoothstep(4.0, 22.0, t);
    Surface s;
    s.position = p; s.Ng = N;
    s.N = normalize(N + nearby * 0.10 * vec3(grain, fine, dreamNoise(p.yx * 31.0 + p.z * 23.0) - 0.5));
    s.albedo = paint * (1.0 + nearby * (0.16 * grain + 0.12 * fine));
    s.metallic = stuff.g; s.roughness = clamp(stuff.r + 0.12 * grain * nearby, 0.06, 1.0);
    s.ao = fieldOpen(p, N);
    s.emissive = paint * stuff.b * stuff.b * 16.0;
    s.reflects = lighting.iblEnabled != 0;
    s.transmission = 0.0; s.pathLength = 0.0; s.ior = 1.5; s.dispersion = 0.0;
    s.attenuationColor = vec3(1.0); s.attenuationDistance = 0.0;
    s.T = vec3(1, 0, 0); s.coat = pc.field.gloss; s.combed = 0.0; s.glow = 0.0;
    vec3 light = shadeSurface(s);
    // Valleys glow with what their walls throw at each other.
    light += s.albedo * s.albedo * (1.0 - s.ao) * skyDiffuse(N) * lighting.ambientIntensity * 0.5 * (1.0 - lighting.skyShade.rgb);
    outColor = vec4(encodeScene(light), 1.0);
}
