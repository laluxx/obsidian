#version 460
/// Boxes in boxes as thin lines, with a dot in each and an arrow from what holds it
#extension GL_EXT_buffer_reference : require
struct Node { vec3 low; int parent; vec3 high; float depth; float lit, leaf, item, touch; }; // leaf: 1, and up to 1 more when it is on
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Tree { // mirrors Head and Node in debug_view.c
    mat4 vp;
    vec4 eye;  // w = seconds
    vec4 size; // pixels, sweep radius, which side of it
    vec4 grow; // levels that are out, of how many
    Node node[];
};
layout(push_constant) uniform Push { Tree tree; } pc;
layout(location = 0) out vec4 color;
layout(location = 1) out vec3 shape; // across, along, kind: 0 line, 1 dot, 2 arrow head
layout(location = 2) out vec3 where;

const int EDGE[24] = int[](0,1, 2,3, 4,5, 6,7, 0,2, 1,3, 4,6, 5,7, 0,4, 1,5, 2,6, 3,7);
const vec2 QUAD[6] = vec2[](vec2(0,-1), vec2(1,-1), vec2(1,1), vec2(0,-1), vec2(1,1), vec2(0,1));

void gone() { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); color = vec4(0.0); shape = where = vec3(0.0); }

void line(vec3 a, vec3 b, float wide, vec2 q) {
    vec4  ca = pc.tree.vp * vec4(a, 1.0), cb = pc.tree.vp * vec4(b, 1.0);
    const float NEAR = 0.05; // one stands inside of most of them
    if (ca.w < NEAR && cb.w < NEAR) { gone(); return; }
    if (ca.w < NEAR) { float t = (NEAR - ca.w) / (cb.w - ca.w); ca = mix(ca, cb, t); a = mix(a, b, t); }
    if (cb.w < NEAR) { float t = (NEAR - cb.w) / (ca.w - cb.w); cb = mix(cb, ca, t); b = mix(b, a, t); }
    vec2 half_ = pc.tree.size.xy * 0.5;
    vec2 way = (cb.xy / cb.w - ca.xy / ca.w) * half_;
    way = dot(way, way) > 1e-6 ? normalize(way) : vec2(1.0, 0.0);
    vec4 c = mix(ca, cb, q.x);
    c.xy += vec2(-way.y, way.x) * q.y * (wide + 1.0) / half_ * c.w;
    gl_Position = c;
    where = mix(a, b, q.x);
    shape = vec3(q.y * (wide + 1.0), wide, 0.0);
}

/// Shader entry
void main() {
    Node  n = pc.tree.node[gl_InstanceIndex];
    float t = clamp((pc.tree.grow.x - n.depth) * 0.75, 0.0, 1.0);
    t = 1.0 - pow(1.0 - t, 3.0);
    if (t <= 0.0) { gone(); return; }
    vec3 low = n.low, high = n.high, mid = (low + high) * 0.5, from = mid;
    if (n.parent >= 0) { // it comes out of the one that holds it
        Node p = pc.tree.node[n.parent];
        from = (p.low + p.high) * 0.5;
        low = mix(p.low, low, t);
        high = mix(p.high, high, t);
    }
    // Small and far ones fade, else a building is a white wall.
    float far = distance(clamp(pc.tree.eye.xyz, low, high), pc.tree.eye.xyz);
    float tall = length(high - low) / max(far, 0.05) * pc.tree.size.y;
    float seen = t * smoothstep(14.0, 120.0, tall) * mix(1.0, 0.05, smoothstep(5.0, 45.0, far));
    float deep = n.depth / max(pc.tree.grow.y, 1.0);
    vec3  tint = n.leaf > 0.0 ? vec3(0.92) : mix(vec3(0.30, 0.62, 1.0), vec3(0.75, 0.55, 1.0), deep);
    float strong = n.leaf > 0.0 ? 0.50 : 0.20;
    float px = pc.tree.size.y / 1080.0, wide = 0.55 * px;
    if (n.lit > 0.0) { // the path, with light running along it
        float beat = 0.65 + 0.35 * sin(pc.tree.eye.w * 5.0 - n.depth * 0.9);
        tint = vec3(1.0, 0.62, 0.12) * (0.8 + 0.5 * beat);
        strong = 1.0; wide = 1.0 * px; seen = t;
    }
    float on = clamp(n.leaf - 1.0, 0.0, 1.0), warmth = max(n.touch, on);
    if (warmth > 0.0) {
        tint = mix(mix(tint, vec3(1.0, 0.97, 0.90), n.touch), vec3(0.36, 1.0, 0.80) * (1.0 + 0.5 * n.touch), on);
        strong = mix(strong, 1.0, warmth);
        wide += (0.7 * on + 0.8 * n.touch) * px;
        seen = max(seen, t * warmth);
    }
    color = vec4(tint, strong * seen);
    if (color.a < 0.012) { gone(); return; }

    int v = gl_VertexIndex;
    if (v >= 90) { // its sides, when there is anything to them
        if (warmth <= 0.0) { gone(); return; }
        int  f = (v - 90) / 6, a = f >> 1;
        vec2 q = QUAD[(v - 90) % 6];
        q.x = q.x * 2.0 - 1.0;
        vec3 way = vec3(0.0);
        way[a] = (f & 1) == 0 ? -1.0 : 1.0;
        way[(a + 1) % 3] = q.x;
        way[(a + 2) % 3] = q.y;
        where = mix(low, high, way * 0.5 + 0.5);
        gl_Position = pc.tree.vp * vec4(where, 1.0);
        color = vec4(tint, t * (0.10 * n.touch + 0.16 * on));
        shape = vec3(q, -1.0);
        return;
    }
    if (v < 72) {
        int  e = v / 6, i = EDGE[e * 2], j = EDGE[e * 2 + 1];
        vec3 a = mix(low, high, vec3(i & 1, (i >> 1) & 1, i >> 2)), b = mix(low, high, vec3(j & 1, (j >> 1) & 1, j >> 2));
        line(a, b, wide, QUAD[v % 6]);
        return;
    }
    vec3 at = mix(from, mid, t);
    vec4 c = pc.tree.vp * vec4(at, 1.0);
    if (v < 78) { if (n.parent < 0) gone(); else line(from, at, wide, QUAD[v - 72]); return; }
    if (c.w < 0.05) { gone(); return; }
    vec2 q = QUAD[v < 84 ? v - 78 : v - 84], to = vec2(q.x * 2.0 - 1.0, q.y);
    float size = (n.lit > 0.0 ? 5.0 : 3.2) * px;
    where = at;
    if (v < 84) { // dot
        c.xy += to * (size + 1.0) / (pc.tree.size.xy * 0.5) * c.w;
        gl_Position = c;
        shape = vec3(to * (size + 1.0), 1.0 + size);
        color.a = min(color.a * 1.7, 1.0);
        return;
    }
    vec4 o = pc.tree.vp * vec4(from, 1.0);
    if (n.parent < 0 || o.w < 0.05) { gone(); return; }
    vec2 half_ = pc.tree.size.xy * 0.5, way = (c.xy / c.w - o.xy / o.w) * half_;
    float long_ = length(way);
    if (long_ < 26.0 * px) { gone(); return; }
    way /= long_;
    float head = 13.0 * px;
    vec2  p = -way * (size + 1.0 + head * (1.0 - q.x)) + vec2(-way.y, way.x) * q.y * head * 0.36 * (1.0 - q.x);
    c.xy += p / half_ * c.w;
    gl_Position = c;
    shape = vec3(0.0, 1.0, 0.0);
    color.a = min(color.a * 1.7, 1.0);
}
