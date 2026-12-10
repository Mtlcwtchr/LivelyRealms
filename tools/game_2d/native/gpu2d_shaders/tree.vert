#version 450
// LR-194 step 4: the scatter of a chunk (trees from parts, drawn pictures, rocks) on the GPU, one instance a
// part or a picture (window2d drawTree / drawUprightWind / drawBent): the wind's bend and the crowns' flutter
// here instead of a strip mesh per part on the CPU. An instance is a strip of up to 10 rows (60 vertices).
layout(location = 0) in vec4 a_world;   // x, y (m); the sway's phase; the flutter's phase
layout(location = 1) in vec4 a_base;    // the foot on the screen with the camera at the origin (px), depth, mode
layout(location = 2) in vec4 a_rect;    // left of the foot, top over the foot, width, height (m)
layout(location = 3) in vec4 a_uv;      // u0, v0, u1, v1 (u0 > u1: mirrored)
layout(location = 4) in vec4 a_extra;   // shade; suppleness; the whole tree's height (m); 1 = a crown's part
// LR-358: a picture's tight outline (src/client2d/tight2d.hpp): 10 bands under its top, each its left/right as
// bytes (fractions of the picture over 255), two bands a uint; a_t1.y = top | 1 << 8 (0: the whole square)
layout(location = 5) in uvec4 a_t0;
layout(location = 6) in uvec4 a_t1;
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out int v_slot;
layout(set = 1, binding = 0) uniform Tree {
    vec4 u_size;    // 2/w, 2/h, kz, time (s)
    vec4 u_off;     // the camera's shift ox, oy, od; px a metre
    vec4 u_wind;    // direction x, y; gust speed, gust scale
    vec4 u_tw;      // sway, bend, flutter, flutter Hz
    vec4 u_tw2;     // sway Hz; the foot's offset (px); 1 = the wind is on
};
uint hash2(int x, int y, uint seed) {
    uint h = uint(x) * 374761393u + uint(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float h01(int a, int b) { return float(hash2(a, b, 1841u) & 0xffffu) / 65535.0; }
float noise2(vec2 p) {
    vec2 f = floor(p);
    ivec2 i = ivec2(f);
    vec2 t = p - f, w = t * t * (3.0 - 2.0 * t);
    float a = mix(h01(i.x, i.y), h01(i.x + 1, i.y), w.x);
    float b = mix(h01(i.x, i.y + 1), h01(i.x + 1, i.y + 1), w.x);
    return mix(a, b, w.y);
}
void main() {
    const float k2pi = 6.2832;
    int q = gl_VertexIndex / 6, corner = int[6](0, 1, 3, 0, 3, 2)[gl_VertexIndex % 6];   // as drawBent's quads
    float tp = u_off.w, t = u_size.w;
    int mode = int(a_base.w + 0.5);   // 0 still, 1 a tree's part, 2 a whole picture
    vec2 foot = round(a_base.xy + u_off.xy);
    float footY = foot.y + u_tw2.y;
    float x0 = round(foot.x + a_rect.x * tp), y0 = round(footY - a_rect.y * tp);
    float w = round(a_rect.z * tp), h = round(a_rect.w * tp);
    bool bent = u_tw2.z > 0.5 && mode != 0 && h >= (mode == 1 ? 4.0 : 6.0);
    bool tight = mode != 1 && ((a_t1.y >> 8) & 1u) == 1u && w > 0.0 && h > 0.0;
    int rows = tight ? 10 : bent ? clamp(int(h / 6.0), 2, 10) : 1;
    if (q >= rows) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    int r = q + (corner >> 1);
    float f = float(r) / float(rows);
    float bl = 0.0, br = 1.0;
    if (tight) {
        float t = float(a_t1.y & 255u) / 255.0;
        f = t + (1.0 - t) * float(r) / 10.0;   // tight2d::bandEdge
        uint word = q < 8 ? a_t0[q >> 1] : a_t1.x;
        uint sh = uint(q & 1) * 16u;
        bl = float((word >> sh) & 255u) / 255.0, br = float((word >> (sh + 8u)) & 255u) / 255.0;
        if (a_uv.x > a_uv.z) {   // mirrored: the bands flip
            float m = bl;
            bl = 1.0 - br, br = 1.0 - m;
        }
        if (br <= bl) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
    }
    float y = y0 + h * f;
    float ox = 0.0;
    if (bent) {
        vec2 wd = u_wind.xy;
        float gust = max(0.0, noise2((a_world.xy - wd * t * u_wind.z) / u_wind.w) - 0.35);
        float sway = sin(t * k2pi * u_tw2.x + a_world.z);
        if (mode == 1) {
            float hpx = max(1.0, a_extra.z * tp), kk = a_extra.y;
            float top = (u_tw.x * sway + u_tw.y * gust * 2.2) * hpx * wd.x * kk;
            float v = clamp((footY - y) / hpx, 0.0, 1.0);
            float fl = a_extra.w > 0.5 ? u_tw.z * tp * kk * (0.4 + gust * 2.0) : 0.0;
            ox = top * pow(v, 1.6) + fl * v * sin(t * k2pi * u_tw.w + a_world.w);
        } else {
            float bottom = y0 + h;
            float top = (u_tw.x * sway + u_tw.y * gust * 2.2) * h * wd.x;
            float v = clamp((bottom - y) / max(1.0, h), 0.0, 1.0);
            ox = top * pow(v, 1.6) + u_tw.z * tp * v * v * sin(t * k2pi * u_tw.w + a_world.w + y * 0.08) * (0.4 + gust * 2.0);
        }
        ox = round(ox);
    }
    float right = float(corner & 1);
    vec2 p = vec2(x0 + w * right + ox, round(y));
    float u = mix(a_uv.x, a_uv.z, right), vv = mix(a_uv.y, a_uv.w, f);
    if (tight) {   // the band's own width; uv from the rounded place, as the whole square maps it
        float xe = (corner & 1) == 1 ? ceil(x0 + w * br) : floor(x0 + w * bl);
        p.x = xe + ox;
        u = mix(a_uv.x, a_uv.z, (xe - x0) / w), vv = mix(a_uv.y, a_uv.w, (p.y - y0) / h);
    }
    float z = clamp(0.5 - (a_base.z + u_off.z) * u_size.z, 0.0001, 0.9999);
    gl_Position = vec4(p.x * u_size.x - 1.0, 1.0 - p.y * u_size.y, z, 1.0);
    v_color = vec4(vec3(a_extra.x), 1.0);
    v_uv = vec2(u, vv);
    v_slot = 0;
}
