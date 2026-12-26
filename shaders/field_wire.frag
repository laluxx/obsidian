#version 460
/// Wire of a brick, in a colour of its own
#extension GL_GOOGLE_include_directive : require
#include "field_common.glsl"
#include "scene_color.glsl"
layout(push_constant) uniform Push { Field field; mat4 before; vec4 eye; float hzb, tall; } pc;
layout(location = 0) in vec3 inPos;
layout(location = 1) flat in uint inSlot;
layout(location = 0) out vec4 outColor;
void main() {
    if (distance(inPos, pc.eye.xyz) > pc.field.reach) discard;
    uint h = (inSlot & 0x7fffffffu) * 2654435761u;
    vec3 c = 0.55 + 0.45 * cos(6.2832 * (float(h >> 16) / 65536.0 + vec3(0.0, 0.33, 0.67)));
    outColor = vec4(encodeDisplay(c), 0.75);
}
