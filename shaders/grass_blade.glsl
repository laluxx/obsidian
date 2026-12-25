/// grass_blade.glsl — how one blade of grass grows, bends and is shaped
// Shared by the mesh shader and the WebGL edition's vertex shader. The includer
// provides `pc` (GrassPush), `ubo.cameraPos` and grassSample().

const int BLADES_PER_GROUP = 32;
const int GROUPS_PER_PATCH = 4;

#ifndef GRASS_SHARE
#define GRASS_SHARE 1.0 // of all blades, for machines that cannot draw them
#endif

// Blades a patch keeps at a distance. Fewer, wider blades cover the same area.
float grassCount(float dist) {
    float keep = mix(1.0, 0.09, smoothstep(5.0, 38.0, dist));
    return float(BLADES_PER_GROUP * GROUPS_PER_PATCH) * keep * GRASS_SHARE;
}

uint hash(uint x) { // pcg
    x = x * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28) + 4u)) ^ x) * 277803737u;
    return (x >> 22) ^ x;
}
float unit(inout uint state) {
    state = hash(state);
    return float(state >> 8) / 16777216.0;
}
float lattice(ivec2 p) { return float(hash(uint(p.x) * 73856093u ^ uint(p.y) * 19349663u) >> 8) / 16777216.0; }
float valueNoise(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(lattice(i), lattice(i + ivec2(1, 0)), f.x),
               mix(lattice(i + ivec2(0, 1)), lattice(i + ivec2(1, 1)), f.x), f.y);
}

// Grass grows in tufts: every blade follows the nearest tuft's direction,
// height and colour, which is what keeps a field from looking like noise.
struct Tuft { vec2 away; float reach; float a, b; };
Tuft nearestTuft(vec2 xz) {
    const float CELL = 0.62;
    vec2  p = xz / CELL;
    ivec2 i = ivec2(floor(p));
    Tuft  best = Tuft(vec2(0.0), 9.0, 0.0, 0.0);
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            uint  h = hash(uint(i.x + x) * 73856093u ^ uint(i.y + y) * 19349663u);
            vec2  c = vec2(i + ivec2(x, y)) + vec2(h & 1023u, (h >> 10) & 1023u) / 1023.0;
            float d = distance(p, c);
            if (d < best.reach)
                best = Tuft((p - c) * CELL, d, float(h >> 20) / 4095.0, float(hash(h) >> 20) / 4095.0);
        }
    return best;
}

struct Blade {
    vec3  root, tip, mid, side;
    float width, head, hue, shade;
    uint  petal;
    bool  alive;
};
struct BladePoint { vec3 position, normal; vec4 look; uint petal; };

Blade growBlade(uint patchId, uint index) {
    uint  rng    = hash(patchId * 1973u ^ index * 9277u ^ 0x5bd1e995u);
    vec2  corner = pc.origin + vec2(patchId % pc.patches.x, patchId / pc.patches.x) * pc.patchSize;
    vec2  xz     = corner + vec2(unit(rng), unit(rng)) * pc.patchSize;
    vec2  ground = grassSample(xz);
    vec3  root   = vec3(xz.x, ground.x - 0.02, xz.y);

    vec3  toCamera = ubo.cameraPos.xyz - root;
    float dist     = length(toCamera);
    vec2  center   = corner + 0.5 * pc.patchSize;
    float patchDist = distance(ubo.cameraPos.xyz, vec3(center.x, ground.x + 0.5 * pc.bladeHeight, center.y));
    float count    = grassCount(patchDist);
    // The last blades shrink away instead of popping as density drops.
    float grow     = clamp(count - float(index), 0.0, 1.0);
    float cover    = ground.y;
    Blade b;
    b.alive        = grow > 0.0 && unit(rng) < cover * 1.6;
    if (!b.alive) return b; // nobody looks at the rest

    Tuft  tuft   = nearestTuft(xz);
    float broad  = valueNoise(xz * 0.16 + 40.0);
    float clump  = tuft.a * 0.55 + broad * 0.45;
    float height = pc.bladeHeight * mix(0.45, 1.45, clump) * mix(0.62, 1.18, unit(rng)) *
                   mix(0.45, 1.0, cover) * grow;
    float angle  = unit(rng) * 6.2831853;
    // Blades splay outwards from the heart of their tuft.
    vec2  facing = normalize(vec2(cos(angle), sin(angle)) * 0.75 +
                             tuft.away / 0.3 + vec2(1e-4, 0.0));
    float lean   = mix(0.10, 0.62, unit(rng)) * mix(0.7, 1.25, tuft.b);
    float hue    = clamp(unit(rng) * 0.35 + tuft.b * 0.45 + broad * 0.45 - 0.15, 0.0, 1.0);

    // Wildflowers and seed heads stand above drifts of their own.
    float drift  = valueNoise(xz * 0.33 + 90.0);
    float pick   = unit(rng);
    uint  petal  = 0u;
    if (cover > 0.55 && pick < 0.020 * smoothstep(0.52, 0.80, drift))
        petal = 1u + uint(valueNoise(xz * 0.21 + 7.0) * 2.999);
    else if (pick > 1.0 - 0.030 * smoothstep(0.35, 0.75, broad))
        petal = 4u;
    if (petal != 0u) {
        height *= petal == 4u ? 1.38 : 1.12;
        lean   *= 0.55;
    }

    // Gusts travel along the wind; each blade adds its own flutter.
    vec2  along  = pc.wind.xy;
    float gust   = valueNoise(xz * 0.13 - along * pc.time * 1.5);
    gust         = gust * gust * 1.3 + 0.30 * valueNoise(xz * 0.55 - along * pc.time * 2.6);
    float flutter = sin(pc.time * (3.2 + 2.0 * unit(rng)) + unit(rng) * 6.28) * (0.25 + gust);
    vec2  bend   = facing * lean + along * pc.wind.z * (0.15 + 1.5 * gust) +
                   vec2(-along.y, along.x) * pc.wind.z * 0.22 * flutter;

    // Step aside for the visitor.
    vec2  away   = xz - pc.visitor.xz;
    float gap    = length(away);
    float press  = pc.visitor.w > 0.0 && abs(root.y - pc.visitor.y) < 1.0
                 ? 1.0 - smoothstep(0.35 * pc.visitor.w, pc.visitor.w, gap) : 0.0;
    bend = mix(bend, away / max(gap, 1e-3) * 1.7, press);

    // Quadratic Bezier with roughly constant arc length.
    float reach = length(bend);
    float rise  = inversesqrt(1.0 + reach * reach);
    b.tip       = vec3(bend.x * rise, rise, bend.y * rise) * height;
    b.mid       = vec3(b.tip.x * 0.22, height * mix(0.62, 0.45, clamp(reach, 0.0, 1.0)), b.tip.z * 0.22);

    // Turn edge-on blades slightly towards the viewer so none degenerate.
    vec3 side = normalize(vec3(-facing.y, 0.0, facing.x));
    vec3 view = toCamera / max(dist, 1e-3);
    vec3 flat_ = normalize(cross(vec3(0.0, 1.0, 0.0), view) + vec3(1e-4, 0.0, 0.0));
    side = normalize(mix(side, flat_ * (dot(side, flat_) < 0.0 ? -1.0 : 1.0), 0.45));
    float sparse = sqrt(float(BLADES_PER_GROUP * GROUPS_PER_PATCH) / count);
    float width  = pc.bladeWidth * mix(0.70, 1.25, unit(rng)) * sparse * (1.0 + dist * 0.012);
    // A flower is a thin stalk whose last row opens into a small head.
    float head   = petal == 0u ? 0.0 : petal == 4u ? 0.011 : mix(0.022, 0.034, unit(rng));
    head        *= 1.0 + dist * 0.03;

    b.root  = root;
    b.side  = side;
    b.width = width;
    b.head  = head;
    b.hue   = hue;
    b.shade = mix(1.0, 0.75, press) * mix(0.72, 1.0, smoothstep(0.1, 0.7, tuft.reach));
    b.petal = petal;
    return b;
}

// Points come in pairs from the ground up; the last one is the tip.
BladePoint bladePoint(Blade b, uint i, uint rows) {
    vec3 tip = b.tip, mid = b.mid, side = b.side;
    uint petal = b.petal, verts = rows * 2u + 1u;
    float width = b.width, head = b.head;
    bool  isTip = i == verts - 1u;
    float t     = isTip ? 1.0 : float(i >> 1) / float(rows);
    float s     = isTip ? 0.0 : (i & 1u) == 0u ? -1.0 : 1.0;
    vec3  p     = 2.0 * (1.0 - t) * t * mid + t * t * tip;
    vec3  tangent = normalize(2.0 * (1.0 - t) * mid + 2.0 * t * (tip - mid) + vec3(0.0, 1e-4, 0.0));
    float taper = 1.0 - 0.30 * t - 0.50 * t * t;
    float half_ = 0.5 * width * taper;
    if (petal != 0u) {
        half_ *= 0.40;
        // The stalk spends one row; what is left opens above it.
        float size = petal == 4u ? head * 6.0 : head * 1.3;
        if (rows > 1u && (i >> 1) >= 1u) {
            float up = isTip ? 1.0 : (i >> 1) == 1u ? 0.0 : 0.55;
            p     = tip + vec3(0.0, up * size, 0.0);
            half_ = isTip ? 0.0 : (i >> 1) == 1u ? 0.4 * half_ : head;
            if (rows == 2u) half_ = isTip ? 0.0 : head * 0.7;
        }
    }
    vec3  world = b.root + p + side * s * half_;
    vec3  n     = normalize(cross(side, tangent));
    n = normalize(n + side * s * 0.55); // rounded cross-section
    return BladePoint(world, n, vec4(t, s, b.hue, b.shade),
                      petal != 0u && rows > 1u && i >= 2u ? petal : 0u);
}
