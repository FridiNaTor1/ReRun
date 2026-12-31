#version 450
// As flat.vert; the place in the target goes along
layout(location = 0) in vec2 aPlace;
layout(location = 1) in vec2 aUv;
layout(set = 0, binding = 0) uniform Target { vec4 scale; } target;
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec2 vPlace;
void main() {
    vUv = aUv;
    vPlace = aPlace;
    gl_Position = vec4(aPlace * target.scale.xy + target.scale.zw, 0.0, 1.0);
}
