#version 450
// Flat things in pixels of the target
layout(location = 0) in vec2 aPlace;
layout(location = 1) in vec2 aUv;
layout(set = 0, binding = 0) uniform Target { vec4 scale; } target;
layout(location = 0) out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPlace * target.scale.xy + target.scale.zw, 0.0, 1.0);
}
