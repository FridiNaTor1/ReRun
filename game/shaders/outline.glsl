// VS_SiloAffine.xvu: the back sides, pushed outwards on the screen along their normals. Where the original has the processor do it
// (films: 0x164a20, 0x165170), look.width.z is not 0: along the whole normal in the world, and the zoom doesn't count
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 3) in uvec4 bone;
layout(location = 4) in vec3 nextPosition;
layout(location = 5) in vec3 nextNormal;
layout(set = 0, binding = 0) uniform View {
    vec4 row[4];
    vec4 eye;
    vec4 light;
    vec4 outline;
} view;
layout(set = 0, binding = 1) uniform Film { vec4 times; } film;
layout(set = 0, binding = 2) uniform Look { vec4 colour; vec4 width; } look;

#include "film.glsl"
#include "frames.glsl"

void main() {
    float next = between(film.times);
    vec3 way = mix(normal, nextNormal, next);
    vec3 n = turned(bone.x, way);
    vec4 p = vec4(placed(bone.x, mix(position, nextPosition, next)), 1.0);
    vec4 place = vec4(dot(view.row[0], p), dot(view.row[1], p), dot(view.row[2], p), dot(view.row[3], p));
    if (look.width.z > 0.0) {
        p.xyz += n * (look.width.x * look.width.z * place.w);
        gl_Position = vec4(dot(view.row[0], p), dot(view.row[1], p), dot(view.row[2], p), dot(view.row[3], p));
        return;
    }
    vec2 side = vec2(dot(view.row[0].xyz, n), dot(view.row[1].xyz, n));
    gl_Position = place + vec4(side * view.outline.xy * look.width.x * place.w, 0.0, 0.0);
}
