#version 460
/// The depth of a brick's surface, before anything is lit
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform UBO { mat4 vp; mat4 view; mat4 proj; vec4 cameraPos; float time; } ubo;
#include "field_common.glsl"
layout(set = 1, binding = 0) uniform sampler3D distances;
layout(push_constant) uniform Push { Field field; mat4 before; vec4 eye; float hzb, tall; } pc;
#define DEPTH_ONLY
#include "field_march.glsl"
void main() { march(); }
