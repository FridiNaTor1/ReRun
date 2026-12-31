#version 450
// Distance from an outline or symbol, in pixels of the drawable. See Flat::Symbol.
layout(set = 0, binding = 2) uniform Badge { vec4 tint; vec4 shape; } badge;
layout(location = 0) in vec2 point;
layout(location = 0) out vec4 result;

float box(vec2 p, vec2 halfSize) {
    vec2 q = abs(p) - halfSize;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);
}

float arrow(vec2 p) {
    float tip = max(abs(p.x) - p.y - .62, p.y + .06);
    return min(tip, box(p - vec2(0,.18), vec2(.19,.33)));
}

float symbol(vec2 p, int kind) {
    vec2 q = abs(p);
    if (kind == 1) return box(vec2(q.x-.26, p.y), vec2(.14,.49));
    if (kind == 2) return arrow(p);
    if (kind == 3) return arrow(-p);
    if (kind == 4) return arrow(p.yx);
    if (kind == 5) return arrow(-p.yx);
    if (kind == 6) { // double chevron
        float v = p.y - .72*q.x;
        return max(q.x-.51, min(abs(v+.5), abs(v-.03))-.17);
    }
    if (kind == 7) { // horn and sound waves
        float bell = max(max(-p.x-.55,p.x-.13), q.y-.43-.55*p.x);
        float wave = max(abs(length(p)-.58)-.085, max(.32-p.x, q.y-.42));
        return min(min(bell, wave), length(p+vec2(.77,0))-.24);
    }
    if (kind == 8) { // speech balloon with a punch line
        float balloon = box(p+vec2(0,.1), vec2(.48,.19))-.25;
        float tail = max(max(-p.x-.38, p.x+p.y-.18), .19-p.y);
        float bang = min(box(p+vec2(0,.24), vec2(.085,.17)), length(p-vec2(0,.13))-.092);
        return max(min(balloon,tail), -bang);
    }
    if (kind == 9) {
        float ring = abs(length(p)-.43)-.069;
        return min(ring, box(vec2(max(q.x,q.y)-.44,min(q.x,q.y)),vec2(.22,.067)));
    }
    if (kind == 10) { // a throw, with three speed lines
        vec2 v = vec2(.8*p.x-.6*p.y, .6*p.x+.8*p.y);
        float ball = length(v-vec2(.25,0))-.34;
        float middle = box(v+vec2(.45,0), vec2(.23,.059));
        float sides = box(vec2(v.x+.32, abs(v.y)-.245), vec2(.21,.059));
        return min(ball, min(middle, sides));
    }
    if (kind == 11) return arrow(vec2(min(q.x,q.y),-max(q.x,q.y)+.69)*4.);
    if (kind == 12) { // camera body, finder and lens
        float body = box(p-vec2(0,.07),vec2(.59,.32))-.12;
        float finder = box(p+vec2(0,.38),vec2(.21,.11))-.08;
        return max(min(body,finder), .075-abs(length(p-vec2(0,.055))-.25));
    }
    return 2.;
}

void main() {
    vec2 size = badge.shape.xy;
    float radius = min(size.x, size.y);
    float edge = box(point, size-radius)-radius;
    float mark = symbol(point/radius, int(badge.shape.w))*radius;
    float ink = max(smoothstep(-.75,.75,edge+badge.shape.z), 1.-smoothstep(-.75,.75,mark));
    vec4 colour = mix(badge.tint, vec4(.035,.025,.05,min(1.,badge.tint.a+.23)), ink);
    colour.a *= 1.-smoothstep(-.75,.75,edge);
    result = colour;
}
