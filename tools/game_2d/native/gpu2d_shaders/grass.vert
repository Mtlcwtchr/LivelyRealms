#version 450
// LR-194 step 3: the grass tufts of a chunk, one instance each (window2d drawGrassBand on the GPU):
// the wind's sway and gusts, the walkers' and the pointer's parting, all here instead of per tuft on the CPU.
layout(location = 0) in vec4 a_world;   // x, y, ground height (m), the sway's phase
layout(location = 1) in vec4 a_base;    // the foot on the screen with the camera at the origin (px), its depth, 1 = a flower
layout(location = 2) in vec4 a_color;   // the tuft's tint; a: 1 = an odd tuft of the chunk (thinned far out)
layout(location = 3) in vec4 a_uv;      // u0, v0, u1, v1
layout(location = 4) in vec2 a_size;    // the picture's size (art px)
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out int v_slot;
layout(set = 1, binding = 0) uniform Grass {
    vec4 u_size;    // 2/w, 2/h, kz, time (s)
    vec4 u_off;     // the camera's shift ox, oy, od; thin (every other tuft)
    vec4 u_jx;      // screen x per world x, y, height; k (px per art px)
    vec4 u_jy;      // screen y per world x, y, height; ppm (art px per m)
    vec4 u_wind;    // direction x, y; gust speed, gust scale
    vec4 u_sway;    // sway m, sway Hz, gust m, -
    vec4 u_mouse;   // x, y, strength, radius
    vec4 u_part;    // mouse push, mouse squash, bend radius, bend push
    vec4 u_bend;    // bend squash, feet
    vec4 u_feet[32];   // two feet each: x, y, x, y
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
    int corner = int[6](0, 1, 2, 0, 2, 3)[gl_VertexIndex % 6];
    if (u_off.w > 0.5 && a_color.a > 0.5) {   // thinned far out
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    float t = u_size.w;
    vec2 wd = u_wind.xy;
    float gust = noise2((a_world.xy - wd * t * u_wind.z) / u_wind.w) - 0.35;
    float lean = u_sway.x * sin(t * 6.2832 * u_sway.y + a_world.w) + u_sway.z * max(0.0, gust) * 1.6;
    vec2 o = wd * lean;
    float hk = 1.0, dark = 0.0;
    int nf = int(u_bend.y);
    for (int i = 0; i < nf; ++i) {
        vec4 f2 = u_feet[i >> 1];
        vec2 f = (i & 1) == 0 ? f2.xy : f2.zw;
        vec2 e = a_world.xy - f;
        float d = length(e);
        if (d >= u_part.z) continue;
        float p = 1.0 - d / u_part.z;
        vec2 n = d > 1e-4 ? e / d : vec2(0.0);
        o += n * u_part.w * p;
        hk = min(hk, 1.0 - u_bend.x * p);
    }
    if (u_mouse.z > 0.01) {
        vec2 e = a_world.xy - u_mouse.xy;
        float d = length(e);
        if (d < u_mouse.w) {
            float p = 1.0 - d / u_mouse.w;
            p = p * p * (3.0 - 2.0 * p) * u_mouse.z;
            vec2 n = d > 1e-4 ? e / d : vec2(0.0);
            o += n * u_part.x * p;
            hk = min(hk, 1.0 - u_part.y * p);
            dark = p * 0.28;
        }
    }
    float hm = a_size.y / u_jy.w * hk;
    vec3 dw = vec3(o, hm);
    vec2 base = a_base.xy + u_off.xy;
    vec2 top = round(base + vec2(dot(u_jx.xyz, dw), dot(u_jy.xyz, dw)));
    vec2 foot = round(base);
    float hw = a_size.x * u_jx.w * 0.5;
    vec2 p;
    vec2 uv;
    if (corner == 0) p = vec2(top.x - hw, top.y), uv = a_uv.xy;
    else if (corner == 1) p = vec2(top.x + hw, top.y), uv = a_uv.zy;
    else if (corner == 2) p = vec2(foot.x + hw, foot.y), uv = a_uv.zw;
    else p = vec2(foot.x - hw, foot.y), uv = a_uv.xw;
    float z = clamp(0.5 - (a_base.z + u_off.z) * u_size.z, 0.0001, 0.9999);
    gl_Position = vec4(p.x * u_size.x - 1.0, 1.0 - p.y * u_size.y, z, 1.0);
    float dk = 1.0 - dark;
    v_color = a_base.w > 0.5 ? vec4(dk, dk, dk, 1.0) : vec4(a_color.rgb * dk, 1.0);
    v_uv = uv;
    v_slot = 0;
}
