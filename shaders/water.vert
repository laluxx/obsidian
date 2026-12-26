#version 460
/// water.vert — a basin's own grid, or rings around the eye for the sea
#extension GL_GOOGLE_include_directive : require
#include "water_common.glsl"
#include "water_surf.glsl"
layout(location = 0) out vec3 outPos;
layout(location = 1) out vec2 outFlat; // where it would be on still water
layout(location = 2) out float outStand;

const int SEA_AROUND = 384, SEA_RINGS = 220;

/// Shader entry
void main() {
    const ivec2 corner[6] = ivec2[6](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    ivec2 n = SEA ? ivec2(SEA_AROUND, SEA_RINGS) : pc.body.grid.xy;
    int   quad = gl_VertexIndex / 6;
    ivec2 at = ivec2(quad % n.x, quad / n.x) + corner[gl_VertexIndex % 6];
    vec3  p;
    outStand = 1.0;
    if (SEA) {
        float a = float(at.x) / float(n.x) * 6.28318531;
        float r = float(at.y) / float(n.y);
        float away = 0.02 + 30.0 * r * r + 2500.0 * pow(r, 9.0);
        vec2  xz = ubo.cameraPos.xz + away * vec2(cos(a), sin(a));
        outFlat = xz;
        // Only what this ring's spacing can carry.
        float gap = max(away * 6.28318531 / float(n.x), (60.0 * r + 22500.0 * pow(r, 8.0)) / float(n.y));
        vec3  moved = vec3(0.0);
        for (int c = 0; c < 3; c++) {
            float tile = pc.body.tiles[c];
            float lod = log2(max(gap * 256.0 / tile, 1.0));
            moved += textureLod(waveMap, vec3(xz / tile, c), lod).xyz;
        }
        outStand = standing(xz);
        p = vec3(xz.x, pc.body.shape.x + surf(xz, bedSmooth(xz)).x, xz.y) + moved * outStand;
    } else {
        vec2 xz = mix(pc.body.bounds.xy, pc.body.bounds.zw, vec2(at) / vec2(n));
        vec2 slope;
        outFlat = xz;
        p = vec3(xz.x, pc.body.shape.x + poolSurface(xz, slope).x, xz.y);
    }
    outPos = p;
    gl_Position = ubo.vp * vec4(p, 1.0);
}
