#version 450
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in int v_slot;
layout(set = 2, binding = 0) uniform sampler2D t0;
layout(set = 2, binding = 1) uniform sampler2D t1;
layout(set = 2, binding = 2) uniform sampler2D t2;
layout(set = 2, binding = 3) uniform sampler2D t3;
layout(set = 2, binding = 4) uniform sampler2D t4;
layout(set = 2, binding = 5) uniform sampler2D t5;
layout(set = 2, binding = 6) uniform sampler2D t6;
layout(set = 2, binding = 7) uniform sampler2D t7;
layout(location = 0) out vec4 o_color;
vec4 pick(int s, vec2 uv) {
    // no mip levels and one filter for near and far: sampling in a branch is safe
    if (s < 4) {
        if (s < 2) return s == 0 ? texture(t0, uv) : texture(t1, uv);
        return s == 2 ? texture(t2, uv) : texture(t3, uv);
    }
    if (s < 6) return s == 4 ? texture(t4, uv) : texture(t5, uv);
    return s == 6 ? texture(t6, uv) : texture(t7, uv);
}
void main() { o_color = pick(v_slot, v_uv) * v_color; }
