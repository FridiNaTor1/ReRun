#version 450
#extension GL_GOOGLE_include_directive : require
// Xbox materials: lit (0x123e00) (ramp + own light) * picture, not lit (0x124e90) own light * picture. A colour takes
// the place of a picture that is missing.
// The original looks the ramp up in a cube map that it makes from it (0x16cc60, 0x16d130): step 63 where the light shines
// straight on it, 0 on the side away from it.
layout(location = 4) noperspective in vec3 vertexLight;
layout(location = 0) in vec3 worldNormal;  // on fire: the place in its own picture, which stands where the ramp does
layout(location = 1) in vec2 texturePlace;
layout(location = 2) in vec3 thrownBack;
layout(location = 3) in vec3 sight;
layout(set = 0, binding = 0) uniform View {
    vec4 row[4];
    vec4 eye;
    vec4 light;
    vec4 outline;
} view;
layout(set = 0, binding = 2) uniform Look { vec4 colour; vec4 mode; vec4 plain; vec4 shine; vec4 pencil; } look;  // mode: lit, picture, mixed, steps of fading; lit 2: on fire, 3: ash. plain.w: the ramp doesn't follow the light
layout(set = 1, binding = 0) uniform sampler2D ramp;
layout(set = 1, binding = 1) uniform sampler2D picture;
layout(set = 1, binding = 4) uniform samplerCube directions;
layout(push_constant) uniform Push { float alphaReference; } pc;
layout(location = 0) out vec4 result;

#include "fade.glsl"
#include "pencil.glsl"

// In Pencil. What light falls on is white where its shape is flat and dark where it turns away from the eye. The directions are the camera's, and the
// size of their picture goes by the pixels of the original
vec4 pencilled() {
    vec2 at = texturePlace;
    float cover = 1.0;
    if (look.mode.y > 0.5) cover = texture(picture, at + 0.5 / vec2(textureSize(picture, 0))).a;
    int way = int(look.pencil.x);
    if (way == 1) {  // PS_SketchShade.xpu, PS_SketchTexShade.xpu
        mat3 turn = transpose(mat3(normalize(view.row[0].xyz), normalize(view.row[1].xyz), normalize(view.row[3].xyz)));
        vec3 back = -(turn * worldNormal);
        vec4 found = textureGrad(directions, back, dFdx(back) * view.outline.w, dFdy(back) * view.outline.w);
        float towards = clamp(dot(2.0 * found.rgb - 1.0, normalize(turn * sight)), 0.0, 1.0);
        float shade = mix(1.0, towards, found.a);
        return vec4(vec3(look.mode.y > 0.5 ? shade * strokesInLight(picture, at) : shade), cover);
    }
    if (way == 2) return vec4(vec3(strokes(picture, at)), cover);  // PS_SketchTex.xpu
    if (way == 3) return vec4(vec3(pencilGrey(texture(picture, at + 0.5 / vec2(textureSize(picture, 0))).rgb, look.pencil.yz)), cover);  // PS_BWTex.xpu
    return look.colour;  // PS_Sketch.xpu
}

void main() {
    if (faded(int(look.mode.w), view.outline.z)) discard;
    if (look.pencil.x > 0.5) {
        result = pencilled();
        if (kHoles && look.mode.z > 0.5 && result.a * 255.0 < pc.alphaReference) discard;
        return;
    }
    if (look.mode.x > 1.5) {  // 0x123310
        vec4 fire = texture(picture, texturePlace);
        result = vec4(min(2.0 * texture(ramp, worldNormal.xy).rgb * look.colour.rgb * fire.rgb, 1.0), fire.a);
        if (kHoles && look.mode.x > 2.5 && fire.a * 255.0 >= 220.0) discard;  // 0x8fb30: of ash only what covers less than 0xdc
        return;
    }
    vec4 colour = look.colour;
    float solid = colour.a;  // what a shadow takes from it
    vec4 texel = look.mode.y > 0.5 ? texture(picture, texturePlace) : vec4(look.plain.rgb, 1.0);
    if (look.shine.z > 0.0) {
        colour.rgb = vertexLight;
        if (look.mode.y < 0.5) texel.rgb = vec3(1);
    } else if (look.mode.x > 0.5) {
        vec3 n = normalize(worldNormal);
        float t = (1.0 - dot(n, view.light.xyz)) * 0.5;
        // The place in the cube map is the normal turned so that z is the light's way and y as near to the world's as can be. A ramp that is no
        // cube map gets the x of that
        vec4 step = texture(ramp, vec2(look.plain.w > 0.5 ? dot(n, normalize(cross(vec3(0.0, 1.0, 0.0), view.light.xyz))) : (t * 63.0 + 0.5) / 64.0, 0.5));
        vec3 shade = step.rgb;
        solid *= step.a;
        // HD ToonTex (0x634570, 0x6345e0) multiplies both samples
        // and the material colour before the framebuffer clamps.
        colour.rgb = look.shine.w > 0.0 ? shade * colour.rgb : min(shade + colour.rgb, 1.0);
    }
    vec3 seen = colour.rgb * texel.rgb;
    if (look.shine.x + look.shine.y > 0.0) {
        // 0x1251b0. The original has this in a cube map, too (0x124ab0, 0x123920)
        float towards = max(-dot(normalize(thrownBack), view.light.xyz), 0.0);
        vec3 shine = vec3(0.75, 0.75, 1.0) * pow(towards, 25.0);
        seen = min(seen + shine * (look.shine.x + look.shine.y * seen), 1.0);
    }
    result = vec4(seen, look.mode.z > 0.5 ? colour.a * texel.a : solid);
    if (kHoles && look.mode.z > 0.5 && result.a * 255.0 < pc.alphaReference) discard;
}
