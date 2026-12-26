/// field_march.glsl — where a ray meets the surface in one brick
layout(location = 0) in vec3 inPos;
layout(location = 1) flat in uint inSlot;
// Never nearer than the box it is in: what lies behind something stays unmarched.
layout(depth_greater) out float gl_FragDepth;

vec3 atlasAt(int slot, vec3 local) { return (vec3(slotOrigin(slot)) + 0.5 + clamp(local, 0.0, 7.0)) / vec3(ATLAS * 8); }

struct Met { int slot, steps; Brick b; float v, t; vec3 base, way, p; };
Met march() {
    Met   m;
    int   slot = int(inSlot & 0x7fffffffu);
    Brick b = pc.field.bricks.brick[slot];
    float v = pc.field.level[b.at.w].voxel.x;
    bool  tuck = inSlot >> 31 != 0u; // where the finer grid takes over, that one is to be seen
    vec3  base = vec3(b.at.xyz * 7) * v, eye = ubo.cameraPos.xyz, way = normalize(inPos - eye);
    vec3  low = base + vec3(b.low & 255u, b.low >> 8 & 255u, b.low >> 16) * v;
    vec3  high = base + vec3(b.high & 255u, b.high >> 8 & 255u, b.high >> 16) * v;
    vec3  x = (low - eye) / way, y = (high - eye) / way, near3 = min(x, y), far3 = max(x, y);
    float t = max(max(near3.x, max(near3.y, near3.z)), 0.0), end = min(far3.x, min(far3.y, far3.z));
    float wide = 2.0 / (abs(ubo.proj[1][1]) * float(pc.tall)); // of a pixel, a metre away

    /// March
    float last = 0.0, before = t, close = 1e9, at = t;
    bool  met = false;
    int   steps = 0;
    for (; steps < 40; ++steps) {
        float d = textureLod(distances, atlasAt(slot, (eye + way * t - base) / v), 0.0).r * v;
        if (d <= 0.0) {
            if (steps > 0) t = mix(before, t, last / max(last - d, 1e-6));
            met = true;
            break;
        }
        float px = d / (wide * t + 1e-6);
        if (px < close) { close = px; at = t; }
        before = t;
        last = d;
        if (t >= end) break;
        t = min(t + max(d * 0.92, 0.04 * v), end);
    }
    if (!met && steps == 40 && close < 1.0) { met = true; t = at; } // along the surface for so long that it is one
    if (!met) { // a near miss covers part of the pixel
        int samples = int(pc.eye.w), part = int(round(clamp(0.5 - close, 0.0, 0.5) * float(samples)));
        if (part == 0) discard;
        gl_SampleMask[0] = (1 << part) - 1;
        t = at;
    } else gl_SampleMask[0] = -1;
    vec3 p = eye + way * t;
    vec4 clip = ubo.vp * vec4(p, 1.0);
    float z = clip.z / clip.w;
    if (tuck) z += (1.0 - z) * min(0.7 * v / max(t, 0.1), 0.5);
#ifdef DEPTH_ONLY
    // Further by three thousandths of the way, so that the same surface passes afterwards:
    // compiled twice, the march may stop a few millimetres apart where it grazes.
    // Lighting writes the depth itself, so the room this leaves is never seen.
    z += (1.0 - z) * 3e-3;
#endif
    gl_FragDepth = max(z, gl_FragCoord.z);
    m.slot = slot; m.steps = steps; m.b = b; m.v = v; m.t = t; m.base = base; m.way = way; m.p = p;
    return m;
}
