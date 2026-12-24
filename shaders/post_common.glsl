/// post_common.glsl — bindings shared by the passes after the scene
layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D sourceMap; // scene colour or a bloom level
layout(set = 0, binding = 1) uniform sampler2D depthMap;
layout(set = 0, binding = 2) uniform sampler2D airMap;    // shafts, occlusion, view distance
layout(set = 0, binding = 3) uniform sampler2D bloomMap;
layout(set = 0, binding = 4) uniform sampler2D selectionMap; // depth of outlined meshes alone
