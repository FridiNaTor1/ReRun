// VS_TexShadeAffine.xvu and its kin: a vertex moves with one frame of its pack
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in uvec4 bone;
layout(location = 4) in vec3 nextPosition;  // of the film's next picture
layout(location = 5) in vec3 nextNormal;
layout(set = 0, binding = 0) uniform View {
    vec4 row[4];   // of the matrix from the world to the picture
    vec4 eye;
    vec4 light;    // where the light goes to
    vec4 outline;  // half the picture for a width of 1, to the side and up; samples of a pixel
} view;
layout(set = 0, binding = 1) uniform Film {
    vec4 times;
    vec4 middle;  // of a thing on fire (0x90f30); w: 1 for one
    vec4 plane;   // goes through it: how far from the middle along xyz, and w
    vec4 along;
} film;
layout(set = 0, binding = 2) uniform Look { vec4 colour; vec4 mode; vec4 plain; vec4 shine; vec4 pencil; } look;
layout(location = 4) noperspective out vec3 vertexLight;
layout(location = 0) out vec3 worldNormal;
layout(location = 1) out vec2 texturePlace;
layout(location = 2) out vec3 thrownBack;  // where a look from the eye goes on from here
layout(location = 3) out vec3 sight;       // from the eye to here

#include "film.glsl"
#include "frames.glsl"

void main() {
    float next = between(film.times);
    vec3 n = mix(normal, nextNormal, next);
    worldNormal = turned(bone.x, n);
    // PS2 VU1 0x31d490. A lit vertex gets half the base times
    // the cosine towards the light. Colours interpolate in screen space.
    vertexLight = vec3(0);
    if (look.shine.z > 0.0) {
        float cosine = look.mode.x > 0.5 ? -dot(worldNormal, view.light.xyz) : 0.0;
        vec3 base = look.colour.rgb * (look.mode.y > 0.5 ? vec3(1) : look.plain.rgb);
        // The base is already rounded when the vector unit adds the directional term.
        vertexLight = roundEven(roundEven(base) + 0.5 * base * cosine) / look.shine.z;
    }
    texturePlace = uv;
    vec4 p = vec4(placed(bone.x, mix(position, nextPosition, next)), 1.0);
    sight = p.xyz - view.eye.xyz;
    vec3 way = normalize(sight);  // VS_SpecularAffine.xvu
    thrownBack = way - 2.0 * dot(way, worldNormal) * worldNormal;
    if (film.middle.w > 0.5) {
        // The fire lies by the plane and along the thing's shapes. The place in its own picture goes where the others have the normal, as the original does it
        worldNormal = vec3(uv, 1.0);
        texturePlace = vec2(dot(film.plane.xyz, p.xyz - film.middle.xyz) + film.plane.w, dot(film.along.xyz, mix(position, nextPosition, next)));
    }
    gl_Position = vec4(dot(view.row[0], p), dot(view.row[1], p), dot(view.row[2], p), dot(view.row[3], p));
}
