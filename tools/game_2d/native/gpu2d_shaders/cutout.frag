#version 450
// LR-194: a picture that writes the depth where it is solid (the grass): see-through pixels are dropped
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in int v_slot;
layout(set = 2, binding = 0) uniform sampler2D t0;
layout(location = 0) out vec4 o_color;
void main() {
    vec4 c = texture(t0, v_uv) * v_color;
    if (c.a < 0.5) discard;
    o_color = c;
}
