#version 460
/// water_caustic.vert — each patch of surface, laid where its sunlight lands
#extension GL_GOOGLE_include_directive : require
#include "water_common.glsl"
layout(location = 0) out vec2 outBefore;
layout(location = 1) out vec2 outAfter;

/// Shader entry
void main() {
    const ivec2 corner[6] = ivec2[6](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    const int N = 256;
    int   quad = gl_VertexIndex / 6;
    vec2  u = vec2(ivec2(quad % N, quad / N) + corner[gl_VertexIndex % 6]) / float(N);
    vec2  size, xz, slope;
    float depth = pc.body.shape.y, high = 0.0;
    if (SEA) { // one tile of the finest waves, with a margin that wraps round
        size  = vec2(pc.body.tiles.z);
        depth = 1.6;
        u = u * 1.3 - 0.15;
        xz = u * size;
        slope = textureLod(slopeMap, vec3(u, 2.0), 0.0).xy * 0.9;
    } else {
        size = pc.body.bounds.zw - pc.body.bounds.xy;
        xz = pc.body.bounds.xy + u * size;
        high = poolSurface(xz, slope).x;
        slope += textureLod(slopeMap, vec3(xz / pc.body.tiles.z, 2.0), 0.0).xy * pc.body.shape.w;
    }
    vec3 L = -toSun();
    vec3 flat_ = refract(L, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    vec3 bent  = refract(L, normalize(vec3(-slope.x, 1.0, -slope.y)), 1.0 / WATER_IOR);
    vec2 still = xz + flat_.xz / max(-flat_.y, 0.2) * depth;
    vec2 lands = xz + bent.xz / max(-bent.y, 0.2) * (depth + high);
    outBefore = still;
    outAfter  = lands;
    vec2 uv = SEA ? lands / size : (lands - pc.body.bounds.xy) / size;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.5, 1.0);
}
