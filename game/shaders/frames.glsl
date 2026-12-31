// How the frames of a thing stand, three rows of a matrix each. With BENT also how those of them bend that do (physics/soft_body.h):
// sums of the powers 0 to 2 of the place's three coordinates, 27 of them, and one number for the third power of the first
layout(set = 0, binding = 3) uniform Bones {
    vec4 row[384];
#ifdef BENT
    uvec4 bend[32];   // of each frame, four in one: which bend it has, from 1 on, or 0
    vec4 sum[3456];   // of each bend: by the powers of the first, the second, the third coordinate. The first one's w tells which
                      // coordinate is the first; the next three's are for its third power
#endif
} bones;

vec3 placed(uint frame, vec3 p) {
#ifdef BENT
    uint bend = bones.bend[frame >> 2][frame & 3u];
    if (bend != 0u) {
        int at = int(bend - 1u) * 27;
        int axis = int(bones.sum[at].w);
        float u = p[axis], v = p[(axis + 1) % 3], w = p[(axis + 2) % 3];
        vec3 of[3];
        for (int i = 0; i < 3; i++) {
            vec3 k[3];
            for (int j = 0; j < 3; j++, at += 3) k[j] = (bones.sum[at + 2].xyz * w + bones.sum[at + 1].xyz) * w + bones.sum[at].xyz;
            of[i] = (k[2] * v + k[1]) * v + k[0];
        }
        at -= 27;
        vec3 cubic = vec3(bones.sum[at + 1].w, bones.sum[at + 2].w, bones.sum[at + 3].w);
        return ((cubic * u + of[2]) * u + of[1]) * u + of[0];
    }
#endif
    int first = int(frame) * 3;
    vec4 at = vec4(p, 1.0);
    return vec3(dot(bones.row[first], at), dot(bones.row[first + 1], at), dot(bones.row[first + 2], at));
}
// Normals only turn with their frame, however it bends (0x162dc0, 0x163f00, 0x164c00; the rows behind the bend in 0x1563a0 and its kin)
// A frame may be bigger or smaller than its file has it, its normals stay as long as they are
vec3 turned(uint frame, vec3 n) {
    int first = int(frame) * 3;
    float size = length(vec3(bones.row[first].x, bones.row[first + 1].x, bones.row[first + 2].x));
    return vec3(dot(bones.row[first].xyz, n), dot(bones.row[first + 1].xyz, n), dot(bones.row[first + 2].xyz, n)) / size;
}
