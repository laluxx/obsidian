/// look.glsl — film, paper, screens and other eyes; mirrors src/graphics/look.h
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Look {
    vec4  place;     // first pixel of the output; source pixels for each; pixels in 1/1080 of the height
    vec4  film;      // from, to, how far; seconds
    vec4  depth;     // as projected: view distance is y / (depth + x); z = 1 for a small picture
    float exposure, contrast, saturation, lift, warmth, tint;
    float mono, weights[3];
    float toning, dark[3], bright[3];
    float bloom, vignette, grain, paint; // already in the push constants
    float fringe, bulge;
    float lines, ink[3];
    float sheet, paper[3];
    float flat_;
    float dots, hatch;
    float scan, pixel, tape, flicker, bars;
    float ramp, steps, stops[15];
};
#define RGB(a) vec3(a[0], a[1], a[2])

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

/// Film

vec3 neutral(vec3 c) { // Khronos PBR neutral
    float low = min(c.r, min(c.g, c.b));
    float off = low < 0.08 ? low - 6.25 * low * low : 0.04;
    c -= off;
    float top = max(c.r, max(c.g, c.b));
    if (top < 0.76) return c;
    float to = 1.0 - 0.24 * 0.24 / (top + 0.24 - 0.76);
    c *= to / top;
    return mix(c, vec3(to), 1.0 - 1.0 / (0.15 * (top - to) + 1.0));
}
vec3 hable(vec3 x) {
    return (x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.50) + 0.06) - 0.0666667;
}
vec3 developed(int film, vec3 c, float colour) {
    if (film == 1) return agx(c, colour);
    if (film == 2) return neutral(c);
    if (film == 3) return hable(c * 3.2) / hable(vec3(11.2));
    if (film == 4) {
        float l = dot(c, LUMA);
        return c * ((1.0 + l / 9.0) / (1.0 + l));
    }
    if (film == 5) return c;
    return tonemapACES(c);
}

/// Noise

float dice(uvec2 q) {
    q *= uvec2(1597334677u, 3812015801u);
    uint h = (q.x ^ q.y) * 1597334677u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return float(h >> 8) / 16777215.0;
}
float wobble(vec2 p) { // smooth, 0..1
    vec2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    uvec2 q = uvec2(ivec2(i) + 32768);
    return mix(mix(dice(q), dice(q + uvec2(1, 0)), f.x), mix(dice(q + uvec2(0, 1)), dice(q + uvec2(1, 1)), f.x), f.y);
}

/// Where to look

vec2 through(Look k, vec2 uv, vec2 size, out float glass) {
    glass = 1.0;
    if (k.bulge > 0.0) {
        vec2 c = uv * 2.0 - 1.0;
        c *= 1.0 + k.bulge * c.yx * c.yx * 1.4;
        c *= 1.0 - 0.25 * k.bulge;
        vec2 edge = (1.0 - abs(c)) * size * 0.5;
        glass = smoothstep(-1.0, 3.0, min(edge.x, edge.y) - k.bulge * 40.0 * smoothstep(0.90, 1.0, abs(c.x)) * smoothstep(0.90, 1.0, abs(c.y)));
        uv = c * 0.5 + 0.5;
    }
    if (k.tape > 0.0) {
        float t = k.film.w, line = floor(uv.y * 270.0);
        float tear = smoothstep(0.965, 1.0, wobble(vec2(uv.y * 5.0 - t * 1.3, floor(t * 9.0) * 3.1)));
        uv.x += k.tape * ((dice(uvec2(line, uint(t * 30.0))) - 0.5) * 0.0011 + (wobble(vec2(uv.y * 34.0, t * 5.0)) - 0.5) * 0.0024 +
                          tear * 0.02 * (wobble(vec2(line * 0.35, t * 40.0)) - 0.3));
    }
    return uv;
}
vec3 taken(Look k, vec2 uv, vec2 size) {
    if (k.depth.z > 0.0) { // a small picture: an even share of what it covers
        vec3 sum = vec3(0.0);
        vec2 step_ = k.place.z / size / 4.0;
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                sum += textureLod(sourceMap, uv + (vec2(x, y) - 1.5) * step_, 0.0).rgb;
        return sum / 16.0;
    }
    float cell = k.pixel * k.place.w * k.place.z;
    if (cell > 1.5) {
        vec2 at = (floor(uv * size / cell) + 0.5) * cell / size, step_ = cell / size / 3.0;
        vec3 sum = vec3(0.0);
        for (int y = -1; y < 2; ++y)
            for (int x = -1; x < 2; ++x)
                sum += textureLod(sourceMap, at + vec2(x, y) * step_, 0.0).rgb;
        return sum / 9.0;
    }
    return textureLod(sourceMap, uv, 0.0).rgb;
}
vec3 source(Look k, vec2 uv, vec2 size) {
    vec3 c = taken(k, uv, size);
    if (k.fringe > 0.0) {
        vec2 out_ = (uv - 0.5) * dot(uv - 0.5, uv - 0.5) * 0.022 * k.fringe;
        c.r = mix(c.r, taken(k, uv - out_, size).r, 1.0);
        c.b = mix(c.b, taken(k, uv + out_, size).b, 1.0);
    }
    if (k.tape > 0.0) { // colour is recorded at a tenth of the sharpness
        vec3 smear = vec3(0.0);
        for (int i = -3; i < 4; ++i)
            smear += textureLod(sourceMap, uv + vec2(0.0022 * float(i) + 0.0022, 0.0), 0.0).rgb;
        smear /= 7.0;
        c = mix(c, smear + dot(c - smear, LUMA), k.tape * 0.9);
    }
    return c;
}

/// Light before the film

vec3 lit(Look k, vec3 c) {
    c *= exp2(k.exposure) * (1.0 + vec3(0.30, 0.02, -0.34) * k.warmth + vec3(0.12, -0.16, 0.12) * k.tint);
    c = max(c, 0.0);
    float l = max(dot(c, LUMA), 1e-5);
    // Around middle grey, so that contrast is not brightness.
    c *= pow(l / 0.18, k.contrast * 0.62);
    c = mix(vec3(dot(c, LUMA)), c, 1.0 + k.saturation);
    if (k.mono > 0.0)
        c = mix(c, vec3(max(dot(c, RGB(k.weights)), 0.0)), k.mono);
    return max(c, 0.0);
}

/// Paper and screens after it

float raw(vec2 uv) { return textureLod(depthMap, uv, 0.0).r; }
// Depth is even across anything flat, so whatever bends it is an edge.
float edges(Look k, vec2 uv, vec2 size, vec3 middle) {
    vec2  reach = max(1.15 * k.place.w * k.place.z, k.place.z) / size;
    float d = raw(uv), near = d + k.depth.x, bend = 0.0, least = 1.0, step_ = 0.0;
    vec3  l = decodeScene(middle);
    float own = dot(l / (1.0 + l), LUMA);
    for (int i = 0; i < 4; ++i) {
        vec2 way = i == 0 ? vec2(1, 0) : i == 1 ? vec2(0, 1) : i == 2 ? vec2(0.7, 0.7) : vec2(0.7, -0.7);
        vec2 a = uv + way * reach, b = uv - way * reach;
        float here = abs(raw(a) + raw(b) - 2.0 * d) / abs(near);
        bend = max(bend, here);
        least = min(least, here);
        vec3 p = decodeScene(textureLod(sourceMap, a, 0.0).rgb), q = decodeScene(textureLod(sourceMap, b, 0.0).rgb);
        step_ = max(step_, abs(dot(p / (1.0 + p) - q / (1.0 + q), LUMA)) / (own + 0.10));
    }
    // An edge runs somewhere, and along it nothing changes; grass changes every way.
    float clutter = smoothstep(0.45, 0.80, least / max(bend, 1e-6)) * smoothstep(0.004, 0.02, least);
    return clamp(max(smoothstep(0.012, 0.045, bend) * (1.0 - 0.9 * clutter), 0.75 * smoothstep(0.45, 1.0, step_) * (1.0 - clutter)), 0.0, 1.0);
}

// Ordered, 4 by 4: 0..1 in sixteen steps, evenly spread.
float ordered(vec2 pixel, float cell) {
    ivec2 q = ivec2(floor(pixel / max(cell, 1.0))) & 3;
    const float order[16] = float[](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (order[q.y * 4 + q.x] + 0.5) / 16.0;
}
vec3 screened(Look k, vec3 c, vec2 pixel, float unit) {
    // Newspaper: a turned grid of dots, larger where it is darker.
    float dark = 1.0 - sqrt(clamp(dot(c, LUMA), 0.0, 1.0));
    vec2  g = mat2(0.866, 0.5, -0.5, 0.866) * pixel / max(6.5 * unit, 3.5);
    float r = length(fract(g) - 0.5);
    float ink = 1.0 - smoothstep(-0.10, 0.10, r - 0.62 * sqrt(clamp(dark - 0.12, 0.0, 1.0)));
    vec3  light = mix(c, RGB(k.paper), 0.30) * 1.12, full = c * 0.72;
    return mix(c, mix(light, full, ink), k.dots);
}
float strokesOf(Look k, float tone, vec2 pixel, float unit) {
    float u = max(unit, 0.45), sum = 0.0;
    vec2  p = pixel / u;
    p += (vec2(wobble(p * 0.021), wobble(p * 0.021 + 71.0)) - 0.5) * 7.0;
    const vec2 ways[4] = vec2[](vec2(0.707, 0.707), vec2(0.64, -0.77), vec2(0.97, 0.26), vec2(0.17, -0.98));
    for (int i = 0; i < 4; ++i) {
        float depth = clamp((0.86 - 0.21 * float(i) - tone) * 4.2, 0.0, 1.0);
        float at = dot(p, ways[i]) / 6.0;
        float line = abs(fract(at) - 0.5) * 2.0;
        float press = 0.55 + 0.45 * wobble(vec2(dot(p, ways[i].yx * vec2(-1, 1)) * 0.03, floor(at) * 1.7 + float(i) * 13.0));
        sum += depth * press * (1.0 - smoothstep(0.16, 0.62, line));
    }
    return clamp(sum * 0.75, 0.0, 1.0);
}

vec3 seenThrough(Look k, vec3 c, vec3 raw_, vec2 uv, vec2 size, vec2 pixel, float glass) {
    float unit = k.place.w;
    c = clamp(c, 0.0, 1.0);
    if (k.toning > 0.0) {
        float high = smoothstep(0.02, 0.60, dot(c, LUMA));
        c = clamp(mix(c, c * 2.0 * mix(RGB(k.dark), RGB(k.bright), high), k.toning), 0.0, 1.0);
    }
    if (k.lift > 0.0)
        c = k.lift * 0.35 + c * (1.0 - k.lift * 0.6);
    if (k.flat_ > 0.0) { // few tones, as many as the eye tells apart
        vec3  shown = pow(c, vec3(1.0 / 2.2));
        float high = max(shown.r, max(shown.g, shown.b));
        float t = high * 5.0 + 0.5, f = fract(t);
        t = k.pixel > 1.0 ? floor(high * 5.0 + ordered(pixel, k.pixel * unit)) : floor(t) - 0.5 + smoothstep(0.0, 0.10, f) * 0.5 + smoothstep(0.90, 1.0, f) * 0.5;
        float to = max(t, 0.0) / 5.0;
        c = mix(c, pow(shown * (to / max(high, 0.02)), vec3(2.2)), k.flat_);
    }
    if (k.ramp > 0.0) {
        float t = pow(clamp(dot(c, vec3(0.30, 0.59, 0.11)), 0.0, 1.0), 1.0 / 2.2) * 4.0;
        t = mix(t, floor(t + ordered(pixel, k.pixel * unit)), k.steps);
        int  i = int(min(t, 3.0)) * 3, j = i + 3;
        float f = clamp(t - float(i / 3), 0.0, 1.0);
        c = mix(c, mix(vec3(k.stops[i], k.stops[i + 1], k.stops[i + 2]), vec3(k.stops[j], k.stops[j + 1], k.stops[j + 2]), f), k.ramp);
    }
    float tone = sqrt(clamp(dot(c, LUMA), 0.0, 1.0));
    if (k.dots > 0.0) c = screened(k, c, pixel, unit);
    if (k.sheet > 0.0) {
        vec3 sheet = RGB(k.paper) * (0.97 + 0.06 * wobble(pixel / max(unit, 0.5) * 0.45) - 0.02 * wobble(pixel / max(unit, 0.5) * 0.06));
        c = mix(c, sheet, k.sheet);
    }
    if (k.hatch > 0.0) c = mix(c, RGB(k.ink), k.hatch * strokesOf(k, tone, pixel, unit));
    if (k.lines > 0.0) c = mix(c, RGB(k.ink), k.lines * edges(k, uv, size, raw_));

    if (k.scan > 0.0) {
        float line = 0.5 + 0.5 * cos(6.2831853 * pixel.y / max(3.2 * unit, 2.0));
        int   dot_ = int(pixel.x / max(unit, 1.0)) % 3;
        vec3  phosphor = k.depth.z > 0.0 ? vec3(1.0) : mix(vec3(1.0), vec3(dot_ == 0, dot_ == 1, dot_ == 2) * 1.8 + 0.4, 0.30);
        float swell = 0.75 - 0.5 * sqrt(clamp(dot(c, LUMA), 0.0, 1.0)); // bright lines are thick
        c *= mix(vec3(1.0), phosphor * (1.0 - swell * line), k.scan);
    }
    if (k.tape > 0.0) {
        float t = k.film.w, foot = smoothstep(0.035, 0.0, 1.0 - uv.y);
        c += k.tape * foot * dice(uvec2(uint(pixel.x) / 6u, uint(pixel.y) * 7u + uint(t * 60.0))) * 0.5;
        c += k.tape * step(0.99985, dice(uvec2(uint(uv.x * 40.0), uint(pixel.y) * 131u + uint(t * 24.0) * 977u))) * 0.6;
    }
    if (k.flicker > 0.0) {
        float t = floor(k.film.w * 16.0), old = smoothstep(0.3, 1.0, k.flicker);
        c *= 1.0 - k.flicker * 0.16 * dice(uvec2(t, 3));
        for (int i = 0; i < 3; ++i) { // scratches run down the film
            float x = dice(uvec2(floor(t / 5.0), 11 + i)), on = step(0.55, dice(uvec2(floor(t / 5.0), 29 + i)));
            c += old * on * 0.16 * (1.0 - smoothstep(0.0, 0.0011, abs(uv.x - x - 0.0006 * sin(uv.y * 9.0 + t))));
        }
        vec2  spot = vec2(dice(uvec2(t, 41)), dice(uvec2(t, 43))) - uv;
        spot.x *= size.x / size.y;
        c *= 1.0 - old * 0.8 * (1.0 - smoothstep(0.003, 0.007, length(spot) + 0.004 * wobble(uv * 300.0)));
    }
    c *= glass;
    if (k.bars > 0.0) {
        float high = min(1.0, (size.x / size.y) / 2.39), bar = 0.5 * (1.0 - high) * k.bars;
        c *= smoothstep(-0.0006, 0.0006, min(uv.y, 1.0 - uv.y) - bar);
    }
    return clamp(c, 0.0, 1.0);
}
