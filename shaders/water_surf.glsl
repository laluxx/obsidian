/// water_surf.glsl — src/physics/surf.c again, over the bed; needs water_common
const float SURF_DEEP = 9.0, SURF_RUN = 0.20;
float surfShape(float f, float face) {
    float g = f < face ? 0.5 * f / face : 0.5 + 0.5 * (f - face) / (1.0 - face);
    float s = 0.5 - 0.5 * cos(6.28318531 * g);
    return s * s;
}
float surfSize(float which) { return 0.62 + 0.38 * fract(sin(which * 12.9898) * 43758.547); }
// Height, foam, and 1 on a face that is falling over.
vec3 surf(vec2 xz, float deep) {
    const float RATE = 6.28318531 / 7.5;
    if (deep >= SURF_DEEP || deep < -1.0 || pc.body.bed.w == 0.0) return vec3(0.0);
    float d = max(deep, 0.03);
    float bent = 1.1 * sin(xz.x * 0.061 + 1.3) * sin(xz.y * 0.053 + 0.4);
    float face = mix(0.5, 0.13, 1.0 - smoothstep(0.7, 3.2, d));
    float turn = (RATE * pc.time + 2.0 * RATE * sqrt(d / 9.81) / 0.20) / 6.28318531 + bent + face - 0.5;
    float which = floor(turn), f = turn - which, big = surfSize(which);
    float wants = 0.52 * big * pow(max(d, 0.05), -0.25), most = 0.72 * d;
    float tall = min(wants, most) * (1.0 - smoothstep(5.0, SURF_DEEP, d));
    float broken = smoothstep(0.75, 1.15, wants / most);
    float roll = broken * smoothstep(0.55, 1.0, f / face) * (f < face ? 1.0 : 1.0 - smoothstep(face, face + 0.06, f));
    float foam = broken * (f < face ? roll : exp(-3.2 * (f - face)));
    float high = tall * (surfShape(f, face) - 0.375) +
                 SURF_RUN * big * (1.0 - smoothstep(0.0, 0.9, d)) * (surfShape(f, 0.30) - 0.1);
    return vec3(high, foam, roll);
}
// The bed without the creases between its samples.
float bedSmooth(vec2 xz) {
    if (pc.body.bed.w == 0.0) return 60.0;
    vec2  g = (xz - pc.body.bed.xy) / pc.body.bed.z;
    ivec2 i = ivec2(round(g));
    if (any(lessThan(i, ivec2(1))) || any(greaterThan(i, pc.body.bedSize.xy - 2))) return bedDepth(xz);
    vec2  t = g - vec2(i);
    vec3  wx = vec3(0.5 * (0.5 - t.x) * (0.5 - t.x), 0.75 - t.x * t.x, 0.5 * (0.5 + t.x) * (0.5 + t.x));
    vec3  wy = vec3(0.5 * (0.5 - t.y) * (0.5 - t.y), 0.75 - t.y * t.y, 0.5 * (0.5 + t.y) * (0.5 + t.y));
    float h = 0.0;
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
            h += wx[x] * wy[y] * pc.body.floor_.height[(i.y + y - 1) * pc.body.bedSize.x + i.x + x - 1];
    return pc.body.shape.x - h;
}
