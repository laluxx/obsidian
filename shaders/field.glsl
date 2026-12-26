/// field.glsl — the shapes themselves; the same as src/physics/field.c, line for line
// The includer declares `field` (a Field) and brings `near`, `near_count` in order.

const uint BALL = 0u, BOX = 1u, TERRAIN = 2u, CAPSULE = 3u, RING = 4u, CYLINDER = 5u, LAND = 6u, THINGS = 7u;
const uint ADD = 0u, MELT = 1u, CUT = 2u, STAIN = 3u;
#ifndef NEAR
#define NEAR 96
#endif
shared uint near[NEAR];
shared uint near_count;
shared int  stack_[96];

/// Noise
uint hash3(int x, int y, int z) {
    uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u ^ uint(z) * 0xcb1ab31fu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    return h ^ (h >> 15);
}
float unit(uint h) { return float(h >> 8) * (1.0 / 16777216.0); }
vec3 noised(vec2 p) { // value, slope
    vec2  i = floor(p), f = p - i;
    vec2  u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    ivec2 n = ivec2(i);
    float a = 2.0 * unit(hash3(n.x, n.y, 7)) - 1.0, b = 2.0 * unit(hash3(n.x + 1, n.y, 7)) - 1.0;
    float c = 2.0 * unit(hash3(n.x, n.y + 1, 7)) - 1.0, d = 2.0 * unit(hash3(n.x + 1, n.y + 1, 7)) - 1.0;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + (a - b - c + d) * u.x * u.y,
                du.x * (b - a + (a - b - c + d) * u.y), du.y * (c - a + (a - b - c + d) * u.x));
}
float octaves(vec2 p, int count, float gain, float lacunarity) {
    float a = 0.0, b = 1.0;
    vec2  d = vec2(0.0);
    for (int i = 0; i < count; ++i) {
        vec3 n = noised(p);
        d += n.yz;
        a += b * n.x / (1.0 + dot(d, d));
        p = vec2(0.8 * p.x + 0.6 * p.y, -0.6 * p.x + 0.8 * p.y) * lacunarity;
        b *= gain;
    }
    return a;
}
float hills(Edit e, vec2 p) { return e.size.y * octaves(p * e.size.x, 4, 0.5, 2.0); }
float lowOf(float a, float b, float k) {
    float h = max(k - abs(a - b), 0.0) / max(k, 1e-4);
    return min(a, b) - h * h * k * 0.25;
}
float highOf(float a, float b, float k) { return -lowOf(-a, -b, k); }
float balls(vec3 p) {
    vec3  i = floor(p), f = p - i;
    ivec3 n = ivec3(i);
    float d = 10.0;
    for (int k = 0; k < 8; ++k) {
        ivec3 o = ivec3(k & 1, k >> 1 & 1, k >> 2);
        d = min(d, length(f - vec3(o)) - 0.5 * unit(hash3(n.x + o.x, n.y + o.y, n.z + o.z)));
    }
    return d;
}
float land(Edit e, vec3 p, float fine) {
    float steep = 2.2 * e.size.x * e.size.y;
    float d = (p.y - hills(e, p.xz)) / sqrt(1.0 + steep * steep), s = e.size.z;
    vec3  q = p / max(s, 1e-3);
    int   count = int(e.op >> 8 & 255u);
    for (int i = 0; i < count && s > fine && abs(d) < 2.0 * s + 1.0; ++i) {
        float n = highOf(s * balls(q), d - 0.1 * s, 0.3 * s);
        d = lowOf(n, d, 0.3 * s);
        q = vec3(1.60 * q.y + 1.20 * q.z, -1.60 * q.x + 0.72 * q.y - 0.96 * q.z, -1.20 * q.x - 0.96 * q.y + 1.28 * q.z);
        s *= 0.5;
    }
    return d;
}

/// Shapes
float box(vec3 p, vec3 h, float round_) {
    vec3 q = abs(p) - h + round_;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0) - round_;
}
float things(Edit e, int under, vec3 world, vec3 p, float fine, out bool ball) {
    float away = length(p.xz) - e.size.x, gap = e.size.y, size = e.size.z;
    ball = false;
    if (size < 0.6 * fine || away > gap) return max(away, gap);
    vec2  shift = vec2(0.0);
    float base = 0.0;
    Edit  u;
    if (under >= 0) {
        u = field.edits.edit[under];
        shift = world.xz + vec2(u.row0.w, u.row2.w) - p.xz;
        base = -u.row1.w - (world.y - p.y);
    }
    float here = under >= 0 ? hills(u, p.xz + shift) + base : 0.0;
    if (abs(p.y - here) > 5.0 * size + gap) return abs(p.y - here) - 4.0 * size;
    ivec2 c0 = ivec2(floor(p.xz / gap));
    float d = gap;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            uint  h = hash3(c0.x + i, c0.y + j, 31), g = hash3(c0.x + i, c0.y + j, 57);
            vec2  at = (vec2(c0 + ivec2(i, j)) + 0.5 + 0.5 * (vec2(unit(h), unit(h * 1664525u)) - 0.5)) * gap;
            float rim = e.size.x - length(at);
            if (rim < e.size.x * 0.25 * unit(g * 1664525u)) continue;
            float up = under >= 0 ? hills(u, at + shift) + base : 0.0;
            vec3  v = p - vec3(at.x, up, at.y);
            if (unit(g) < e.size.w) {
                float r = size * (1.3 + 0.9 * unit(h * 22695477u));
                float n = length(vec3(v.x, v.y - 0.8 * r, v.z)) - r;
                if (n < d) { d = n; ball = true; }
                continue;
            }
            int high = unit(h * 22695477u) < 0.35 ? 2 : 1;
            for (int k = 0; k < high; ++k) {
                float turn = 6.2832 * unit(h * uint(48271 + k)), lean = 0.5 * (unit(g * uint(69621 + k)) - 0.5);
                float c = cos(turn), s = sin(turn), y = v.y - size * (0.55 + 1.75 * float(k));
                float a = c * v.x + s * v.z, b = -s * v.x + c * v.z;
                float n = 0.94 * box(vec3(a - lean * y, y + lean * a, b), vec3(size), 0.12 * size);
                if (n < d) { d = n; ball = false; }
            }
        }
    return d;
}
float terrain(Edit e, vec3 p, float fine) {
    int   count = int(e.op >> 8 & 255u);
    float wave = 1.0 / max(e.size.x, 1e-4);
    for (int i = 0; i < count; ++i, wave /= max(e.size.z, 1.0))
        if (wave < fine) count = i;
    float steep = 2.2 * e.size.x * e.size.w;
    return (p.y - e.size.w * octaves(p.xz * e.size.x, count, e.size.y, e.size.z)) / sqrt(1.0 + steep * steep);
}
float shape(Edit e, int under, vec3 world, float fine, out bool ball) {
    vec4 w = vec4(world, 1.0);
    vec3 p = vec3(dot(e.row0, w), dot(e.row1, w), dot(e.row2, w)) / e.scale;
    ball = false;
    fine /= e.scale;
    float d = 1e6;
    switch (e.kind) {
    case BALL: d = length(p) - e.size.x; break;
    case BOX: d = box(p, e.size.xyz, e.size.w); break;
    case TERRAIN: d = terrain(e, p, fine); break;
    case CAPSULE: d = length(vec3(p.x, p.y - clamp(p.y, -e.size.y, e.size.y), p.z)) - e.size.x; break;
    case RING: d = length(vec2(length(p.xz) - e.size.x, p.y)) - e.size.y; break;
    case CYLINDER: {
        vec2 q = vec2(length(p.xz) - e.size.x, abs(p.y) - e.size.y) + e.size.z;
        d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - e.size.z;
        break;
    }
    case LAND: d = land(e, p, fine); break;
    case THINGS: d = things(e, under, world, p, fine, ball); break;
    }
    return d * e.scale;
}
void strata(Edit e, vec3 world, inout vec3 color, inout float rough) {
    vec3  p = world + vec3(e.row0.w, e.row1.w, e.row2.w);
    float deep = hills(e, p.xz) - p.y + 0.35 * noised(0.7 * p.xz).x;
    float in_ = clamp((deep - 0.45) / 0.5, 0.0, 1.0), t = deep * 0.55;
    const vec3 bands[6] = vec3[6](vec3(0.80, 0.30, 0.12), vec3(0.86, 0.60, 0.20), vec3(0.74, 0.16, 0.20),
                                  vec3(0.16, 0.36, 0.42), vec3(0.88, 0.76, 0.58), vec3(0.32, 0.13, 0.38));
    float at = t - 6.0 * floor(t / 6.0);
    int   i = int(at) % 6;
    color = mix(color, mix(bands[i], bands[(i + 1) % 6], clamp((at - floor(at) - 0.8) / 0.2, 0.0, 1.0)), in_);
    rough = mix(rough, 0.55, in_);
}

struct At { float d; vec3 color; float rough; vec3 glow; float metal; };
At evalField(vec3 p, float fine) {
    At  at = At(1e6, vec3(0.0), 0.0, vec3(0.0), 0.0);
    int under = -1;
    for (uint n = 0u; n < near_count; ++n) {
        Edit  e = field.edits.edit[near[n]];
        bool  ball;
        float d = shape(e, under, p, fine, ball);
        uint  op = e.op & 255u;
        vec3  color = e.color, glow = e.glow;
        float rough = e.rough;
        if (e.kind == LAND) {
            under = int(near[n]);
            strata(e, p, color, rough);
        } else if (e.kind == THINGS) {
            if (ball) { color = glow; rough = 0.28; }
            glow = vec3(0.0);
        }
        float h = 0.0, k = max(e.soft_, 1e-4);
        if (op == ADD) { h = d < at.d ? 1.0 : 0.0; at.d = min(at.d, d); }
        else if (op == MELT) { h = clamp(0.5 + 0.5 * (at.d - d) / k, 0.0, 1.0); at.d = lowOf(at.d, d, k); }
        else if (op == CUT) at.d = highOf(at.d, -d, k);
        else h = clamp(0.5 - 0.5 * d / k, 0.0, 1.0);
        at.color = mix(at.color, color, h);
        at.glow  = mix(at.glow, glow, h);
        at.rough = mix(at.rough, rough, h);
        at.metal = mix(at.metal, e.metal, h);
    }
    return at;
}

// Every edit that can touch a box, in order. One invocation of a group asks.
void gather(vec3 low, vec3 high, float voxel) {
    uint n = 0u;
    for (int i = 0; i < field.wide_count; ++i) near[n++] = field.wide[i];
    int top = 0;
    if (field.root >= 0) stack_[top++] = field.root;
    while (top > 0 && n < NEAR) {
        Node k = field.nodes.node[stack_[--top]];
        if (any(greaterThan(k.low, high)) || any(lessThan(k.high, low))) continue;
        vec3 wide = k.high - k.low;
        if (max(wide.x, max(wide.y, wide.z)) < voxel * 0.7) continue; // too small to be seen at this level
        if (k.left >= 0) {
            if (top < 94) { stack_[top++] = k.left; stack_[top++] = k.right; }
            continue;
        }
        uint slot = uint(-1 - k.left), i = n++;
        for (; i > 0u && near[i - 1u] > slot; --i) near[i] = near[i - 1u];
        near[i] = slot;
    }
    near_count = n;
}
