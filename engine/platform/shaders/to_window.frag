#version 450
// The finished picture into the window, where it can't be copied there (vk_gpu.cpp)
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Push {
    vec2 scale;  // texels for a pixel
    float coded;  // 1: the window's format makes display values of light itself, so it gets light
} pc;
layout(location = 0) out vec4 colour;
void main() {
    vec2 at = gl_FragCoord.xy * pc.scale - 0.5, part = fract(at);
    ivec2 one = ivec2(floor(at)), last = textureSize(picture, 0) - 1;
    vec3 c[4];
    for (int i = 0; i < 4; i++) c[i] = texelFetch(picture, clamp(one + ivec2(i & 1, i >> 1), ivec2(0), last), 0).rgb;
    vec3 now = mix(mix(c[0], c[1], part.x), mix(c[2], c[3], part.x), part.y);
    if (pc.coded > 0.5) now = mix(now / 12.92, pow((now + 0.055) / 1.055, vec3(2.4)), greaterThan(now, vec3(0.04045)));
    colour = vec4(now, 1.0);
}
