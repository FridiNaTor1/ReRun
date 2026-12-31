#version 450
#extension GL_GOOGLE_include_directive : require
// What stands in the air, in Pencil: the corners' colours do not count
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 2) uniform Pencil { vec4 grey; } pencil;  // times, and more; z: solid, then only its lines
layout(push_constant) uniform Push { float alphaReference; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 result;
#include "pencil.glsl"

void main() {
    vec2 at = vUv + 0.5 / vec2(textureSize(picture, 0));  // PS_BWTex looks where the third place of VS_SketchTexAffine is
    vec4 texel = texture(picture, at);
    result = vec4(vec3(pencil.grey.z > 0.5 ? strokes(picture, vUv) : pencilGrey(texel.rgb, pencil.grey.xy)), texel.a);
    if (pencil.grey.z < 0.5 && texel.a * 255.0 < pc.alphaReference) discard;
}
