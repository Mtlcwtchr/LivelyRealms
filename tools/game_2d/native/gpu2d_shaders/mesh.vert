#version 450
// LR-194: a static mesh (the ground of a chunk) made once with the camera at the origin: the camera's
// shift comes in as an offset, its depth gives the depth buffer z = 0.5 - (d + od) * kz.
layout(location = 0) in vec3 a_pos;   // x, y in pixels; z the depth (nearer = larger)
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_uv;
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out int v_slot;
layout(set = 1, binding = 0) uniform Target { vec4 u_size; vec4 u_off; };   // u_size: 2/w, 2/h, kz; u_off: ox, oy, od
void main() {
    vec2 p = a_pos.xy + u_off.xy;
    float z = clamp(0.5 - (a_pos.z + u_off.z) * u_size.z, 0.0001, 0.9999);
    gl_Position = vec4(p.x * u_size.x - 1.0, 1.0 - p.y * u_size.y, z, 1.0);
    v_color = a_color;
    v_uv = a_uv;
    v_slot = 0;
}
