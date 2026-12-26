#version 460
/// water_caustic.frag — light gathered: how much smaller its patch has become
layout(location = 0) in vec2 inBefore;
layout(location = 1) in vec2 inAfter;
layout(location = 0) out vec4 outLight;

/// Shader entry
void main() {
    vec2  ax = dFdx(inBefore), ay = dFdy(inBefore), bx = dFdx(inAfter), by = dFdy(inAfter);
    float before = abs(ax.x * ay.y - ax.y * ay.x), after = abs(bx.x * by.y - bx.y * by.x);
    outLight = vec4(min(before / max(after, 1e-9), 12.0));
}
