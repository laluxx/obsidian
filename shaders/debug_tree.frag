#version 460
/// One line, dot or arrow of the tree; faint where something stands before it
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
layout(set = 0, binding = 1) uniform sampler2D depthMap;
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Tree { mat4 vp; vec4 eye, size, grow; };
layout(push_constant) uniform Push { Tree tree; } pc;
layout(location = 0) in vec4 color;
layout(location = 1) in vec3 shape;
layout(location = 2) in vec3 where;
layout(location = 0) out vec4 outColor;

/// Shader entry
void main() {
    float cover = shape.z < 0.0 ? mix(0.45, 2.2, pow(max(abs(shape.x), abs(shape.y)), 9.0)) // a side: more towards its edges
                : shape.z >= 1.0 ? clamp(shape.z - 1.0 + 0.5 - length(shape.xy), 0.0, 1.0)
                                 : clamp(shape.y + 0.5 - abs(shape.x), 0.0, 1.0);
    float metres = distance(where, pc.tree.eye.xyz), side = pc.tree.size.w;
    if (side != 0.0) {
        float in_ = 1.0 - smoothstep(pc.tree.size.z * 0.94, pc.tree.size.z, metres);
        cover *= side > 0.0 ? in_ : 1.0 - in_;
    }
    if (gl_FragCoord.z > texelFetch(depthMap, ivec2(gl_FragCoord.xy), 0).r + 1e-5) cover *= 0.28;
    outColor = vec4(color.rgb, color.a * cover);
}
