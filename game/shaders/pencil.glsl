// The pencil's pixel programs (PS_Sketch, PS_SketchTex, PS_SketchShade, PS_SketchTexShade, PS_BWTex .xpu)
const vec3 kPencilTakes = vec3(0.15, 0.29, 0.08);  // 0x2aa338

// How much changes in the picture from one corner of a pixel of its own to the opposite one (0x138690): `way` 1 and 1, or -1 and 1
vec3 change(sampler2D picture, vec2 at, vec2 way) {
    vec2 aside = way * 0.5 / vec2(textureSize(picture, 0));
    return clamp(4.0 * (texture(picture, at + aside).rgb - texture(picture, at - aside).rgb), -1.0, 1.0);
}
// 1 on white paper, less where there is a line in the picture
float strokes(sampler2D picture, vec2 at) {
    vec3 a = change(picture, at, vec2(-1.0, 1.0)), b = change(picture, at, vec2(1.0, 1.0));
    vec3 both = min(min(4.0 * a * a, 1.0) + min(4.0 * b * b, 1.0), 1.0);
    return 1.0 - min(dot(both, kPencilTakes), 1.0);
}
// The same on what light falls on: one way only, but twice as strong
float strokesInLight(sampler2D picture, vec2 at) {
    vec3 a = clamp(2.0 * change(picture, at, vec2(1.0, 1.0)), -1.0, 1.0);
    return 1.0 - min(dot(min(4.0 * a * a, 1.0), kPencilTakes), 1.0);
}
float pencilGrey(vec3 colour, vec2 grey) { return min(dot(colour, kPencilTakes) * grey.x + grey.y, 1.0); }
