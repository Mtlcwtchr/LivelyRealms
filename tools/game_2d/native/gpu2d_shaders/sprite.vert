#version 450
// LR-194: the one vertex shader of the 2D client's GPU layer: a vertex in target pixels, and which of the
// batch's textures it samples (a draw call binds up to 8, so draws of different atlases still merge).
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in float a_slot;
layout(location = 4) in float a_z;   // depth: 0 in front of everything, 1 the farthest
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out int v_slot;
layout(set = 1, binding = 0) uniform Target { vec4 u_size; vec4 u_off; };   // u_size.xy: 2/w, 2/h
// u_off: a recording drawn again (gpu2d g2_DrawRecord): shifted by xy, at the depth z when w = 1; else 0
void main() {
    vec2 p = a_pos + u_off.xy;
    gl_Position = vec4(p.x * u_size.x - 1.0, 1.0 - p.y * u_size.y, u_off.w > 0.5 ? u_off.z : a_z, 1.0);
    v_color = a_color;
    v_uv = a_uv;
    v_slot = int(a_slot + 0.5);
}
