#version 450
// What stands in the air: corners that are already where they belong in the world
layout(location = 0) in vec3 aPlace;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;
layout(set = 0, binding = 0) uniform View { vec4 row[4]; } view;  // of the matrix from the world to the picture
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColour;
void main() {
    vUv = aUv;
    vColour = aColour;
    vec4 p = vec4(aPlace, 1.0);
    gl_Position = vec4(dot(view.row[0], p), dot(view.row[1], p), dot(view.row[2], p), dot(view.row[3], p));
}
