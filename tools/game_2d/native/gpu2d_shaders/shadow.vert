#version 450
// LR-194 step 4: the sun's shadows of a chunk's scatter (trees, rocks) on the GPU, one instance a picture
// (atmos2d shearQuad): its silhouette above the foot line sheared along the sun, into the shadow buffer.
layout(location = 0) in vec4 a_base;   // the foot on the screen with the camera at the origin (px); width, height (m)
layout(location = 1) in vec4 a_uv;     // u0, v0, u1, v1 of the whole picture
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out int v_slot;
layout(set = 1, binding = 0) uniform Shadow {
    vec4 u_size;   // 2/w, 2/h of the target
    vec4 u_off;    // the camera's shift ox, oy; px a metre; the foot's offset (px)
    vec4 u_sun;    // the shadow's end per metre of height: x, y (in metres a metre)
};
void main() {
    int corner = int[6](0, 1, 2, 0, 2, 3)[gl_VertexIndex % 6];
    vec2 foot = round(a_base.xy + u_off.xy);
    float tp = u_off.z, wpx = a_base.z * tp, hpx = a_base.w * tp;
    float x0 = foot.x - wpx / 2.0, y0 = foot.y - hpx + u_off.w;
    float vFoot = clamp((foot.y - y0) / max(1e-3, hpx), 0.0, 1.0);
    float v1 = a_uv.y + (a_uv.w - a_uv.y) * vFoot;
    vec2 o = u_sun.xy * a_base.w * tp;
    vec2 p;
    vec2 uv;
    if (corner == 0) p = vec2(x0, foot.y) + o, uv = a_uv.xy;
    else if (corner == 1) p = vec2(x0 + wpx, foot.y) + o, uv = vec2(a_uv.z, a_uv.y);
    else if (corner == 2) p = vec2(x0 + wpx, foot.y), uv = vec2(a_uv.z, v1);
    else p = vec2(x0, foot.y), uv = vec2(a_uv.x, v1);
    gl_Position = vec4(p.x * u_size.x - 1.0, 1.0 - p.y * u_size.y, 0.0, 1.0);
    v_color = vec4(0.0, 0.0, 0.0, 1.0);
    v_uv = uv;
    v_slot = 0;
}
