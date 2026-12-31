#version 450
layout(set = 0, binding = 2) uniform Look { vec4 colour; } look;
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 result;
void main() { result = texture(picture, vUv) * look.colour; }
