#version 450
// A thing in the room around the television: its own picture in the light of the lamp and of the film.
layout(set = 0, binding = 2) uniform Look {
    vec4 colour;    // in the evening's light; a: how much of the film's light it takes
    vec4 film;      // the glass: left, top, 1 / width, 1 / height, in pixels of the target
    vec4 lamp;      // place, 1 / reach, how much of its light the thing takes
    vec4 glow;      // the lamp's colour; a: 1 / the reach of the film's light
} look;
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(set = 1, binding = 1) uniform sampler2D light;  // the film, four parts across and three down
layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vPlace;
layout(location = 0) out vec4 result;
void main() {
    vec4 own = texture(picture, vUv);
    vec2 on = (vPlace - look.film.xy) * look.film.zw;
    vec2 beside = clamp(on, vec2(0.0), vec2(1.0));
    float away = length((on - beside) / look.film.zw) * look.glow.a;
    // Near the glass the part of the film beside it counts, farther away all of it together
    vec3 near = texture(light, beside).rgb;
    vec3 all = texture(light, vec2(0.25, 0.33)).rgb + texture(light, vec2(0.75, 0.33)).rgb + texture(light, vec2(0.25, 0.67)).rgb + texture(light, vec2(0.75, 0.67)).rgb;
    vec3 shine = mix(near, all * 0.25, clamp(0.25 + away, 0.0, 1.0)) / (1.0 + away * away);
    vec2 from = (vPlace - look.lamp.xy) * look.lamp.z;
    vec3 warm = look.glow.rgb * look.lamp.w / (1.0 + dot(from, from));
    result = vec4(own.rgb * (look.colour.rgb + shine * look.colour.a + warm), own.a);
}
