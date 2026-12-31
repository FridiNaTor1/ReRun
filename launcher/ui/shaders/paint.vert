#version 450
// The launcher's shapes, letters and pictures, in pixels of the target
layout(location = 0) in vec4 aPlace;   // x, y, u, v
layout(location = 1) in vec4 aColour;
layout(location = 2) in vec4 aKind;    // what it is (paint.frag), and three numbers for it
layout(set = 0, binding = 0) uniform Target { vec4 scale; } target;
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColour;
layout(location = 2) flat out vec4 vKind;
void main() {
    vUv = aPlace.zw;
    vColour = aColour;
    vKind = aKind;
    gl_Position = vec4(aPlace.xy * target.scale.xy + target.scale.zw, 0.0, 1.0);
}
