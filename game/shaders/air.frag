#version 450
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColour;
layout(location = 0) out vec4 result;
void main() { result = texture(picture, vUv) * vColour; }
