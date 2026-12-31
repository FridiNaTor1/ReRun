#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform View {
    vec4 row[4];
    vec4 eye;
    vec4 light;
    vec4 outline;
} view;
layout(set = 0, binding = 2) uniform Look { vec4 colour; vec4 width; } look;
layout(location = 0) out vec4 result;
#include "fade.glsl"

void main() {
    if (faded(int(look.width.y), view.outline.z)) discard;
    result = vec4(look.colour.rgb, 1.0);
}
