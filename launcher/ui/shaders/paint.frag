#version 450
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColour;
layout(location = 2) flat in vec4 vKind;  // 0 one colour, 1 a letter (channel, edge), 2 a picture, 3 a picture's shape in one colour
layout(location = 0) out vec4 result;
void main() {
    vec4 seen = texture(picture, vUv);
    result = vColour;
    if (vKind.x == 1.0) {
        // How far it is to the letter's edge: 0.5 stands on it, more is inside
        float away = seen[int(vKind.y)];
        float soft = max(fwidth(away), 1e-4);
        result.a *= smoothstep(vKind.z - soft * 0.6, vKind.z + soft * 0.6, away);
    } else if (vKind.x == 2.0) {
        result *= seen;
    } else if (vKind.x == 3.0) {
        result.a *= seen.a;
    }
}
