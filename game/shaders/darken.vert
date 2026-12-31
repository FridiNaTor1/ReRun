#version 450
// The whole picture
layout(location = 0) in vec2 corner;
void main() { gl_Position = vec4(corner, 0.5, 1.0); }
