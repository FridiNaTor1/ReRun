#version 450
// The film on the curved glass. The curve stretches it by up to a fiftieth: a cubic filter (Catmull-Rom) keeps the lines as sharp as
// they were drawn, and nothing gets brighter or darker than the pixels around it.
layout(set = 1, binding = 0) uniform sampler2D film;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 result;
void main() {
    vec2 size = vec2(textureSize(film, 0));
    vec2 at = vUv * size - 0.5;
    vec2 whole = floor(at), f = at - whole;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 p0 = (whole - 0.5) / size, p12 = (whole + 0.5 + w2 / w12) / size, p3 = (whole + 2.5) / size;
    vec3 sum = texture(film, vec2(p12.x, p0.y)).rgb * (w12.x * w0.y) + texture(film, vec2(p0.x, p12.y)).rgb * (w0.x * w12.y) +
               texture(film, p12).rgb * (w12.x * w12.y) + texture(film, vec2(p3.x, p12.y)).rgb * (w3.x * w12.y) +
               texture(film, vec2(p12.x, p3.y)).rgb * (w12.x * w3.y);
    sum /= w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;  // without the four corners
    ivec2 here = ivec2(whole), last = ivec2(size) - 1;
    vec3 a = texelFetch(film, clamp(here, ivec2(0), last), 0).rgb, b = texelFetch(film, clamp(here + ivec2(1, 0), ivec2(0), last), 0).rgb;
    vec3 c = texelFetch(film, clamp(here + ivec2(0, 1), ivec2(0), last), 0).rgb, d = texelFetch(film, clamp(here + ivec2(1, 1), ivec2(0), last), 0).rgb;
    result = vec4(clamp(sum, min(min(a, b), min(c, d)), max(max(a, b), max(c, d))), 1.0);
}
