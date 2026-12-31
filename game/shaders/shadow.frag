#version 450
#extension GL_GOOGLE_include_directive : require
// Only the stencil counts
layout(set = 0, binding = 0) uniform View {
    vec4 row[4];
    vec4 eye;
    vec4 light;
    vec4 outline;
} view;
layout(set = 0, binding = 1) uniform Shadow { vec4 end; vec4 times; } shadow;
layout(location = 0) out vec4 result;
#include "fade.glsl"

void main() {
    if (faded(int(shadow.times.w), view.outline.z)) discard;
    result = vec4(0.0);
}
