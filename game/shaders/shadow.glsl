// The dark space behind a thing (0x1169f0), made here in place of the processor. The light's side of its faces is the lid; from the
// edges between a lit face and one that is not, walls go to a single point behind the thing.
// An edge a-b has the faces a b c and b a d; a lid's corner has its face a b c. What is not needed falls together to nothing.
layout(location = 0) in vec3 a;
layout(location = 1) in vec3 b;
layout(location = 2) in vec3 c;
layout(location = 3) in vec3 d;
layout(location = 4) in uvec4 bone;  // of a, b, c, d
layout(location = 5) in uvec4 kind;  // corner 0 to 2; 1: of a lid; 1: the edge has a second face
layout(location = 6) in vec3 nextA;  // of the film's next picture
layout(location = 7) in vec3 nextB;
layout(location = 8) in vec3 nextC;
layout(location = 9) in vec3 nextD;
layout(set = 0, binding = 0) uniform View { vec4 row[4]; } view;
layout(set = 0, binding = 1) uniform Shadow { vec4 end; vec4 times; } shadow;  // the point; of a film, and the steps of fading

#include "film.glsl"
#include "frames.glsl"

vec3 at(vec3 now, vec3 next, uint which) { return placed(which, mix(now, next, between(shadow.times))); }
bool lit(vec3 p, vec3 q, vec3 r) { return dot(p - shadow.end.xyz, cross(q - p, r - p)) <= 0.0; }

void main() {
    vec3 pa = at(a, nextA, bone.x), pb = at(b, nextB, bone.y), pc = at(c, nextC, bone.z);
    bool first = lit(pa, pb, pc);
    vec3 corner = pa;
    if (kind.y == 1u) {
        if (first) corner = kind.x == 0u ? pa : kind.x == 1u ? pb : pc;
    } else {
        bool second = kind.z == 1u && lit(pb, pa, at(d, nextD, bone.w));
        if (first != second) corner = kind.x == 0u ? shadow.end.xyz : (kind.x == 1u) == first ? pa : pb;
    }
    vec4 p = vec4(corner, 1.0);
    gl_Position = vec4(dot(view.row[0], p), dot(view.row[1], p), dot(view.row[2], p), dot(view.row[3], p));
}
