// LR-279: the look of an item made of parts (see craft3d.hpp).
#include "client2d/craft3d.hpp"

#include "sim/craft/assembly.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

namespace lr::craft3d {
namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- small maths (z up while building: x right, y away from the viewer, z up; a part's front faces -y) ----
struct V3 {
    double x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator-(V3 a) { return {-a.x, -a.y, -a.z}; }
V3 operator*(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a, V3 fb = {0, 0, 1}) {
    const double l = len(a);
    return l > 1e-12 ? a * (1.0 / l) : fb;
}
V3 of(const std::array<double, 3>& a) { return {a[0], a[1], a[2]}; }
std::array<double, 3> arr(V3 v) { return {v.x, v.y, v.z}; }

// a frame: origin and three unit axes (in the item)
struct F {
    V3 o, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    V3 at(V3 p) const { return o + x * p.x + y * p.y + z * p.z; }
    V3 dir(V3 d) const { return x * d.x + y * d.y + z * d.z; }
};
// rotate a frame's axes about its own x, y, z by degrees
F turned(F f, const std::array<double, 3>& deg) {
    auto rot = [](V3& a, V3& b, double r) {   // a, b turn in their plane
        const double c = std::cos(r), s = std::sin(r);
        const V3 na = a * c + b * s, nb = b * c - a * s;
        a = na, b = nb;
    };
    if (deg[0] != 0) rot(f.y, f.z, deg[0] * kPi / 180);
    if (deg[1] != 0) rot(f.z, f.x, deg[1] * kPi / 180);
    if (deg[2] != 0) rot(f.x, f.y, deg[2] * kPi / 180);
    return f;
}
// a right-handed frame from a z axis and a hint for x
F frameZ(V3 o, V3 z, V3 xHint) {
    F f;
    f.o = o;
    f.z = norm(z);
    V3 x = xHint - f.z * dot(xHint, f.z);
    if (len(x) < 1e-6) x = cross(std::abs(f.z.z) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0}, f.z);
    f.x = norm(x);
    f.y = cross(f.z, f.x);
    return f;
}

// ---- deterministic randomness and noise ----------------------------------------------------------------
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    std::uint64_t next() {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double u() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    double u(double a, double b) { return a + (b - a) * u(); }
};
std::uint32_t hash3(int x, int y, int z, std::uint32_t seed) {
    std::uint32_t h = seed ^ 0x27d4eb2du;
    h ^= std::uint32_t(x) * 0x8da6b343u, h = (h << 13) | (h >> 19);
    h ^= std::uint32_t(y) * 0xd8163841u, h = (h << 13) | (h >> 19);
    h ^= std::uint32_t(z) * 0xcb1ab31fu;
    h ^= h >> 16, h *= 0x7feb352du, h ^= h >> 15, h *= 0x846ca68bu, h ^= h >> 16;
    return h;
}
double rnd01(int x, int y, int z, std::uint32_t seed) { return double(hash3(x, y, z, seed) & 0xffffff) / double(0x1000000); }
double smoothstep(double t) { return t * t * (3 - 2 * t); }
double value(V3 p, std::uint32_t seed) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    const double fx = smoothstep(p.x - x), fy = smoothstep(p.y - y), fz = smoothstep(p.z - z);
    double c[2][2][2];
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b)
            for (int d = 0; d < 2; ++d) c[a][b][d] = rnd01(x + a, y + b, z + d, seed);
    auto l = [](double a, double b, double t) { return a + (b - a) * t; };
    return l(l(l(c[0][0][0], c[1][0][0], fx), l(c[0][1][0], c[1][1][0], fx), fy), l(l(c[0][0][1], c[1][0][1], fx), l(c[0][1][1], c[1][1][1], fx), fy), fz);
}
double fbm(V3 p, std::uint32_t seed) { return 0.68 * value(p, seed) + 0.32 * value(p * 2.03 + V3{17.1, 3.7, 9.3}, seed + 1); }
// voronoi F1 and the id of the nearest cell
double voronoi(V3 p, std::uint32_t seed, std::uint32_t& cell) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    double best = 9;
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
            for (int c = -1; c <= 1; ++c) {
                const int cx = x + a, cy = y + b, cz = z + c;
                const V3 f{cx + rnd01(cx, cy, cz, seed), cy + rnd01(cx, cy, cz, seed + 7), cz + rnd01(cx, cy, cz, seed + 13)};
                const double d = len(f - p);
                if (d < best) best = d, cell = hash3(cx, cy, cz, seed + 21);
            }
    return best;
}

// ---- colours -------------------------------------------------------------------------------------------
Rgba hex(const std::string& s) {
    std::string h = s;
    if (!h.empty() && h[0] == '#') h = h.substr(1);
    if (h.size() != 6) return 0xff808080u;
    try {
        return 0xff000000u | std::uint32_t(std::stoul(h, nullptr, 16));
    } catch (...) {
        return 0xff808080u;
    }
}
std::vector<Rgba> hexes(const Json& j) {
    std::vector<Rgba> out;
    if (j.is_array())
        for (const auto& v : j)
            if (v.is_string()) out.push_back(hex(v.get<std::string>()));
    return out;
}
Rgba scaleC(Rgba c, double k, double warm = 0) {
    auto ch = [&](int sh, double w) { return std::uint32_t(std::clamp(double((c >> sh) & 0xff) * k + w, 0.0, 255.0)); };
    return 0xff000000u | (ch(16, warm * 8) << 16) | (ch(8, warm * 3) << 8) | ch(0, -warm * 6);
}

double num(const Json& j, const char* k, double d) { return j.is_object() && j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; }
std::string str(const Json& j, const char* k, const std::string& d = "") { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : d; }
std::vector<std::string> strs(const Json& j) {
    std::vector<std::string> out;
    if (j.is_array())
        for (const auto& v : j)
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}
std::array<double, 3> tri(const Json& j, std::array<double, 3> d) {
    if (j.is_array() && j.size() == 3)
        for (int i = 0; i < 3; ++i)
            if (j[std::size_t(i)].is_number()) d[std::size_t(i)] = j[std::size_t(i)].get<double>();
    return d;
}
// a member by reference (a range-for over value(...) of a temporary dangles)
const Json& member(const Json& j, const char* k, bool array) {
    static const Json emptyObj = Json::object(), emptyArr = Json::array();
    if (j.is_object()) {
        const auto it = j.find(k);
        if (it != j.end() && (array ? it->is_array() : it->is_object())) return *it;
    }
    return array ? emptyArr : emptyObj;
}
std::uint64_t fnv(const std::string& s, std::uint64_t h = 1469598103934665603ull) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

// ---- meshes --------------------------------------------------------------------------------------------
struct Mesh {
    std::vector<V3> v;
    std::vector<std::array<std::uint32_t, 3>> t;
    void add(const Mesh& o) {
        const std::uint32_t b = std::uint32_t(v.size());
        v.insert(v.end(), o.v.begin(), o.v.end());
        for (auto tr : o.t) t.push_back({tr[0] + b, tr[1] + b, tr[2] + b});
    }
};
// a surface of revolution about z: profile (radius, z) pairs, seg around; caps close the ends when asked
Mesh lathe(const std::vector<std::pair<double, double>>& prof, int seg, bool capLo, bool capHi, double sx = 1, double sy = 1) {
    Mesh m;
    const std::size_t n = prof.size();
    for (const auto& [r, z] : prof)
        for (int k = 0; k < seg; ++k) {
            const double a = 2 * kPi * k / seg;
            m.v.push_back({r * std::sin(a) * sx, -r * std::cos(a) * sy, z});   // k = 0 faces the viewer (-y)
        }
    for (std::size_t i = 0; i + 1 < n; ++i)
        for (int k = 0; k < seg; ++k) {
            const std::uint32_t a = std::uint32_t(i * seg + k), b = std::uint32_t(i * seg + (k + 1) % seg);
            const std::uint32_t c = a + std::uint32_t(seg), d = b + std::uint32_t(seg);
            m.t.push_back({a, b, d}), m.t.push_back({a, d, c});
        }
    if (capLo) {
        const std::uint32_t c = std::uint32_t(m.v.size());
        m.v.push_back({0, 0, prof.front().second});
        for (int k = 0; k < seg; ++k) m.t.push_back({std::uint32_t(k), c, std::uint32_t((k + 1) % seg)});
    }
    if (capHi) {
        const std::uint32_t c = std::uint32_t(m.v.size());
        m.v.push_back({0, 0, prof.back().second});
        const std::uint32_t b0 = std::uint32_t((n - 1) * seg);
        for (int k = 0; k < seg; ++k) m.t.push_back({b0 + std::uint32_t(k), b0 + std::uint32_t((k + 1) % seg), c});
    }
    return m;
}
Mesh box(double wx, double wy, double z0, double z1) {
    Mesh m;
    const double x = wx / 2, y = wy / 2;
    m.v = {{-x, -y, z0}, {x, -y, z0}, {x, y, z0}, {-x, y, z0}, {-x, -y, z1}, {x, -y, z1}, {x, y, z1}, {-x, y, z1}};
    m.t = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    return m;
}
Mesh sphere(double r, int seg, int rings, double sz = 1) {
    std::vector<std::pair<double, double>> prof;
    for (int i = 0; i <= rings; ++i) {
        const double a = -kPi / 2 + kPi * i / rings;
        prof.push_back({std::max(1e-5, r * std::cos(a)), r * std::sin(a) * sz});
    }
    return lathe(prof, seg, true, true);
}
// a tube through points (cords, wraps)
Mesh tube(const std::vector<V3>& pts, double rad, int seg = 6) {
    Mesh m;
    const std::size_t n = pts.size();
    if (n < 2) return m;
    for (std::size_t i = 0; i < n; ++i) {
        const V3 d = norm(i + 1 < n ? pts[i + 1] - pts[i] : pts[i] - pts[i - 1]);
        const V3 a = norm(cross(d, std::abs(d.z) > 0.9 ? V3{1, 0, 0} : V3{0, 0, 1}));
        const V3 b = norm(cross(d, a));
        for (int k = 0; k < seg; ++k) {
            const double t = 2 * kPi * k / seg;
            m.v.push_back(pts[i] + (a * std::cos(t) + b * std::sin(t)) * rad);
        }
    }
    for (std::size_t i = 0; i + 1 < n; ++i)
        for (int k = 0; k < seg; ++k) {
            const std::uint32_t a = std::uint32_t(i * seg + k), b = std::uint32_t(i * seg + (k + 1) % seg);
            const std::uint32_t c = a + std::uint32_t(seg), d = b + std::uint32_t(seg);
            m.t.push_back({a, b, d}), m.t.push_back({a, d, c});
        }
    return m;
}

// The sizes of a part, clamped to its kind's range, defaults from the kind
struct Sz {
    std::map<std::string, double> v;
    double operator()(const char* k, double d) const {
        const auto it = v.find(k);
        return it != v.end() ? it->second : d;
    }
};
Sz sizesOf(const KindDef* kd, const Part& p) {
    Sz s;
    if (kd)
        for (const auto& [k, r] : kd->size) s.v[k] = r[2];
    for (const auto& [k, val] : p.size) {
        double x = val;
        if (kd)
            if (auto it = kd->size.find(k); it != kd->size.end()) x = std::clamp(x, it->second[0], it->second[1]);
        s.v[k] = x;
    }
    return s;
}

// the profile of a vessel (lathe): base, belly, shoulder, neck, lip
std::vector<std::pair<double, double>> vesselProfile(double R, double H, double grow) {
    return {{0.62 * R + grow, 0}, {0.9 * R + grow, 0.18 * H}, {R + grow, 0.42 * H}, {0.86 * R + grow, 0.7 * H}, {0.55 * R + grow, 0.86 * H}, {0.6 * R + grow, 0.96 * H},
            {0.66 * R + grow, H}};
}
double vesselRadiusAt(double R, double H, double h01) {
    const auto p = vesselProfile(R, H, 0);
    const double z = h01 * H;
    for (std::size_t i = 0; i + 1 < p.size(); ++i)
        if (z <= p[i + 1].second) {
            const double t = (z - p[i].second) / std::max(1e-9, p[i + 1].second - p[i].second);
            return p[i].first + (p[i + 1].first - p[i].first) * t;
        }
    return p.back().first;
}
// a shell round the body: an elliptic barrel, narrower at the waist and the neck
struct ShellDim {
    double rx, ry, H, t;
};
ShellDim shellDim(const Sz& s) {
    const double g = s("girth", 0.9), H = s("height", 0.5), t = s("thick", 0.004);
    const double r = g / (2 * kPi);
    return {s("rx", r * 1.18), s("ry", r * 0.8), H, t};
}
// the torso's section by height (share of the widest): the waist, the chest, the shoulders sloping in to the neck
double shellK(double h01) {
    static const double H[] = {0.0, 0.2, 0.5, 0.7, 0.84, 0.94, 1.0}, K[] = {0.88, 0.92, 1.0, 1.02, 0.94, 0.66, 0.46};
    const double h = std::clamp(h01, 0.0, 1.0);
    for (int i = 0; i < 6; ++i)
        if (h <= H[i + 1]) {
            const double t = (h - H[i]) / (H[i + 1] - H[i]);
            return K[i] + (K[i + 1] - K[i]) * smoothstep(t);
        }
    return K[6];
}

// The mesh of a part in its own axes. grow: thicker by this much all round (covers)
Mesh partMesh(const std::string& mesh, const Sz& s, double grow, std::uint32_t seed) {
    const int seg = 16;
    if (mesh == "disc") {
        const double R = s("radius", 0.3) + grow, t = s("thick", 0.02) + 2 * grow;
        Mesh m = lathe({{R, -t / 2}, {R, t / 2}}, 24, true, true);
        for (V3& p : m.v) std::swap(p.y, p.z), p.y = -p.y;   // the axis along y: front at -y (a proper turn: winding kept)
        return m;
    }
    if (mesh == "box") {
        if (s.v.count("height")) return box(s("width", 0.08) + 2 * grow, s("height", 0.08) + 2 * grow, -grow, s("length", 0.15) + grow);
        return box(s("width", 0.3) + 2 * grow, s("thick", 0.01) + 2 * grow, -grow, s("length", 0.4) + grow);
    }
    if (mesh == "rod") {
        const double r = s("radius", 0.015) + grow, L = s("length", 1.0);
        return lathe({{r * 0.92, 0}, {r, 0.02 * L}, {r, 0.98 * L}, {r * 0.85, L}}, 10, true, true);
    }
    if (mesh == "shell") {
        const ShellDim d = shellDim(s);
        std::vector<std::pair<double, double>> outer, inner;
        for (int i = 0; i <= 16; ++i) {
            const double h = double(i) / 16;
            outer.push_back({shellK(h) + (d.t + grow) / std::max(0.01, d.rx), h * d.H});
        }
        for (int i = 16; i >= 0; --i) {
            const double h = double(i) / 16;
            inner.push_back({shellK(h), h * d.H});
        }
        Mesh m = lathe(outer, 24, false, false, d.rx, d.ry);
        Mesh in = lathe(inner, 24, false, false, d.rx, d.ry);
        m.add(in);
        return m;
    }
    if (mesh == "band") {
        const double L = s("length", 0.6), w = s("width", 0.03) + 2 * grow, t = s("thick", 0.003) + 2 * grow, lift = s("lift", 0);
        Mesh m;
        const int n = 8;
        for (int i = 0; i <= n; ++i) {
            const double z = L * i / n, a = -std::sin(kPi * i / n) * lift;   // a strap arches off the surface (its front, -y, faces out)
            for (const V3 q : {V3{-w / 2, a - t / 2, z}, V3{w / 2, a - t / 2, z}, V3{w / 2, a + t / 2, z}, V3{-w / 2, a + t / 2, z}}) m.v.push_back(q);
        }
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t a = std::uint32_t(i * 4 + k), b = std::uint32_t(i * 4 + (k + 1) % 4);
                m.t.push_back({a, b, b + 4}), m.t.push_back({a, b + 4, a + 4});
            }
        m.t.push_back({0, 2, 1}), m.t.push_back({0, 3, 2});
        const std::uint32_t e = std::uint32_t(n * 4);
        m.t.push_back({e, e + 1, e + 2}), m.t.push_back({e, e + 2, e + 3});
        return m;
    }
    if (mesh == "sphere") return sphere(s("radius", 0.008) + grow, 10, 6);
    if (mesh == "cone") {
        const double L = s("length", 0.06), b = s("base", 0.015) + grow, c = s("curve", 0.2);
        std::vector<std::pair<double, double>> prof;
        for (int i = 0; i <= 6; ++i) prof.push_back({std::max(1e-4, b * (1 - double(i) / 6)), L * i / 6});
        Mesh m = lathe(prof, 10, true, false);
        for (V3& p : m.v) {   // a curved spike (a claw, a tusk) bends towards +x
            const double h = p.z / std::max(1e-6, L);
            p.x += c * L * 0.5 * h * h;
        }
        return m;
    }
    if (mesh == "torus") {
        const double R = s("radius", 0.03), r = std::max(0.0008, s("thick", 0.004) + grow);
        Mesh m;
        const int a = 20, b = 6;
        for (int i = 0; i < a; ++i)
            for (int k = 0; k < b; ++k) {
                const double u = 2 * kPi * i / a, w = 2 * kPi * k / b;
                const double rr = R + r * std::cos(w);
                m.v.push_back({rr * std::cos(u), r * std::sin(w), rr * std::sin(u)});   // lies in x-z, faces -y
            }
        for (int i = 0; i < a; ++i)
            for (int k = 0; k < b; ++k) {
                const std::uint32_t p0 = std::uint32_t(i * b + k), p1 = std::uint32_t(((i + 1) % a) * b + k), p2 = std::uint32_t(((i + 1) % a) * b + (k + 1) % b),
                                    p3 = std::uint32_t(i * b + (k + 1) % b);
                m.t.push_back({p0, p2, p1}), m.t.push_back({p0, p3, p2});
            }
        return m;
    }
    if (mesh == "sheet") return box(s("width", 0.8) + 2 * grow, s("thick", 0.003) + 2 * grow, -grow, s("length", 1.0) + grow);
    if (mesh == "tube") {
        const double L = s("length", 1.0), r = s("radius", 0.002) + grow;
        return tube({{0, 0, 0}, {0, 0, L}}, r, 6);
    }
    if (mesh == "lathe") {
        const double R = s("radius", 0.12), H = s("height", 0.2), t = s("thick", 0.008);
        auto out = vesselProfile(R, H, grow);
        auto in = vesselProfile(R, H, -t);
        std::reverse(in.begin(), in.end());
        in.back().second = std::max(t, in.back().second + t);   // the inner floor stands on the base
        std::vector<std::pair<double, double>> prof = out;
        prof.insert(prof.end(), in.begin(), in.end());
        return lathe(prof, seg + 4, true, true);
    }
    if (mesh == "blob") {
        const double r = s("radius", 0.05) + grow;
        Mesh m = sphere(r, 14, 9, 1.1);
        for (V3& p : m.v) {
            const V3 n = norm(p);
            const double d = (fbm(n * 2.2, seed) - 0.5) * 0.45 * r;
            p = p + n * d;
        }
        return m;
    }
    return {};
}

// The bounding "length" of a part along its own z (where tips are)
double lengthOf(const std::string& mesh, const Sz& s) {
    if (mesh == "rod" || mesh == "tube") return s("length", 1.0);
    if (mesh == "cone") return s("length", 0.06);
    if (mesh == "box") return s("length", s.v.count("height") ? 0.15 : 0.4);
    if (mesh == "sheet") return s("length", 1.0);
    if (mesh == "band") return s("length", 0.6);
    if (mesh == "shell") return s("height", 0.5);
    if (mesh == "lathe") return s("height", 0.2);
    if (mesh == "disc") return s("radius", 0.3);
    if (mesh == "torus") return s("radius", 0.03);
    return s("radius", 0.05);
}
double thickOf(const std::string& mesh, const Sz& s) {
    if (mesh == "disc" || mesh == "sheet" || mesh == "band") return s("thick", 0.01);
    if (mesh == "box") return s.v.count("height") ? s("height", 0.08) : s("thick", 0.01);
    if (mesh == "rod" || mesh == "tube") return 2 * s("radius", 0.01);
    if (mesh == "cone") return 2 * s("base", 0.015);
    if (mesh == "torus") return 2 * s("thick", 0.004);
    if (mesh == "sphere" || mesh == "blob") return 2 * s("radius", 0.01);
    return s("thick", 0.004);
}

// A spot on a surface or a point of a part, in its own axes: position, outward normal, "up" along the part
struct Spot {
    V3 p, n, t;
};
enum class Surf { Face, Round, Edge, End, None };
Surf surfClass(const std::string& mesh, const std::string& surf) {
    if (surf == "tip" || surf == "butt") return Surf::End;
    if (surf == "rim" || surf == "edge") return (mesh == "rod" || mesh == "tube") ? Surf::Round : Surf::Edge;
    if (mesh == "disc" || mesh == "box" || mesh == "sheet" || mesh == "band" || mesh == "torus") return Surf::Face;
    if (mesh == "rod" || mesh == "tube" || mesh == "shell" || mesh == "lathe" || mesh == "sphere" || mesh == "blob" || mesh == "cone") return Surf::Round;
    return Surf::None;
}
// face (a, b) in [-1, 1]^2; round (angle 0..1 from the front, h 0..1 along); edge t 0..1 round
Spot spotOn(const std::string& mesh, const Sz& s, const std::string& surf, double a, double b) {
    const Surf c = surfClass(mesh, surf);
    const bool backside = surf == "back" || surf == "bottom" || surf == "inner";
    if (c == Surf::End) {
        const double L = lengthOf(mesh, s);
        if (mesh == "disc") return {{0, 0, surf == "tip" ? s("radius", 0.3) : -s("radius", 0.3)}, {0, 0, surf == "tip" ? 1.0 : -1.0}, {1, 0, 0}};
        return surf == "tip" ? Spot{{0, 0, L}, {0, 0, 1}, {1, 0, 0}} : Spot{{0, 0, 0}, {0, 0, -1}, {1, 0, 0}};
    }
    if (c == Surf::Face) {
        const double side = backside ? 1.0 : -1.0;   // front faces -y
        if (mesh == "disc") {
            const double R = s("radius", 0.3), t = s("thick", 0.02);
            double x = a, z = b;
            const double r = std::sqrt(x * x + z * z);
            if (r > 1) x /= r, z /= r;
            return {{x * R, side * t / 2, z * R}, {0, side, 0}, {0, 0, 1}};
        }
        if (mesh == "torus") return {{a * s("radius", 0.03), side * s("thick", 0.004), b * s("radius", 0.03)}, {0, side, 0}, {0, 0, 1}};
        const double L = lengthOf(mesh, s), W = s("width", 0.3), T = thickOf(mesh, s);
        return {{a * W / 2, side * T / 2, L * (0.5 + b / 2)}, {0, side, 0}, {0, 0, 1}};
    }
    if (c == Surf::Edge) {
        const double u = 2 * kPi * a;
        if (mesh == "disc") {
            const double R = s("radius", 0.3);
            return {{R * std::sin(u), 0, R * std::cos(u)}, {std::sin(u), 0, std::cos(u)}, {0, -1, 0}};
        }
        if (mesh == "lathe") {
            const double R = s("radius", 0.12) * 0.66, H = s("height", 0.2);
            return {{R * std::sin(u), -R * std::cos(u), H}, {0, 0, 1}, {std::sin(u), -std::cos(u), 0}};
        }
        if (mesh == "shell") {
            const ShellDim d = shellDim(s);
            const double top = b > 0 ? d.H : 0;
            return {{d.rx * shellK(top / d.H) * std::sin(u), -d.ry * shellK(top / d.H) * std::cos(u), top}, {std::sin(u), -std::cos(u), 0}, {0, 0, 1}};
        }
        // a box's rim: round its front outline
        const double L = lengthOf(mesh, s), W = s("width", 0.3), per = 2 * (L + W);
        double d = a * per;
        if (d < W) return {{-W / 2 + d, 0, L}, {0, 0, 1}, {1, 0, 0}};
        d -= W;
        if (d < L) return {{W / 2, 0, L - d}, {1, 0, 0}, {0, 0, 1}};
        d -= L;
        if (d < W) return {{W / 2 - d, 0, 0}, {0, 0, -1}, {1, 0, 0}};
        d -= W;
        return {{-W / 2, 0, d}, {-1, 0, 0}, {0, 0, 1}};
    }
    if (c == Surf::Round) {
        const double u = 2 * kPi * a;
        const V3 radial{std::sin(u), -std::cos(u), 0};   // a = 0 faces the viewer
        const double h = std::clamp(b, 0.0, 1.0), L = lengthOf(mesh, s);
        if (mesh == "rod" || mesh == "tube") {
            const double r = s("radius", 0.015);
            return {radial * r + V3{0, 0, h * L}, radial, {0, 0, 1}};
        }
        if (mesh == "cone") {
            const double r = s("base", 0.015) * (1 - h);
            return {radial * r + V3{0, 0, h * L}, radial, {0, 0, 1}};
        }
        if (mesh == "shell") {
            const ShellDim d = shellDim(s);
            const double k = shellK(h) + (backside ? 0.0 : d.t / d.rx);
            const V3 p{d.rx * k * radial.x, d.ry * k * radial.y, h * d.H};
            const V3 n = norm({radial.x / d.rx, radial.y / d.ry, 0});
            return {p, backside ? -n : n, {0, 0, 1}};
        }
        if (mesh == "lathe") {
            const double R = s("radius", 0.12), H = s("height", 0.2);
            const double r = vesselRadiusAt(R, H, h) - (backside ? s("thick", 0.008) : 0);
            return {radial * r + V3{0, 0, h * H}, backside ? -radial : radial, {0, 0, 1}};
        }
        // sphere / blob: h is the latitude
        const double r = s("radius", 0.05), lat = (h - 0.5) * kPi;
        const V3 n{radial.x * std::cos(lat), radial.y * std::cos(lat), std::sin(lat)};
        return {n * r, n, {0, 0, 1}};
    }
    return {{0, 0, 0}, {0, -1, 0}, {0, 0, 1}};
}
// a named attach point
Spot pointOf(const std::string& mesh, const Sz& s, const std::string& pt, double at) {
    const double L = lengthOf(mesh, s);
    if (pt == "tip" || pt == "butt") return spotOn(mesh, s, pt, 0, 0);
    if (pt == "mid") return {{0, 0, (at >= 0 ? at : 0.5) * L}, {0, -1, 0}, {0, 0, 1}};
    if (pt == "rim") {
        if (mesh == "disc") return spotOn(mesh, s, "rim", 0.5, 0);   // the top of the rim (a = 0.5: up)
        if (mesh == "lathe" || mesh == "shell") return {{0, 0, L}, {0, 0, 1}, {1, 0, 0}};
        return spotOn(mesh, s, "tip", 0, 0);
    }
    if (mesh == "shell") {
        const ShellDim d = shellDim(s);
        if (pt == "shoulder_l") return {{-d.rx * 0.6, 0, d.H}, {0, 0, 1}, {1, 0, 0}};
        if (pt == "shoulder_r") return {{d.rx * 0.6, 0, d.H}, {0, 0, 1}, {1, 0, 0}};
        if (pt == "neck") return {{0, -d.ry * 0.5, d.H}, {0, 0, 1}, {1, 0, 0}};
        if (pt == "waist") return {{0, -d.ry * shellK(0), 0}, {0, -1, 0}, {0, 0, 1}};
    }
    // center
    if (mesh == "rod" || mesh == "box" || mesh == "sheet" || mesh == "band" || mesh == "cone" || mesh == "tube") return {{0, 0, L / 2}, {0, -1, 0}, {0, 0, 1}};
    if (mesh == "lathe") return {{0, 0, 0}, {0, 0, -1}, {1, 0, 0}};
    return {{0, 0, 0}, {0, -1, 0}, {0, 0, 1}};
}
// the pattern's places on a surface: (a, b) by the surface class
std::vector<std::pair<double, double>> patternAB(Surf c, const std::string& pat, int count, double at, std::uint32_t seed) {
    std::vector<std::pair<double, double>> out;
    count = std::max(1, count);
    Rng r(seed + 77);
    const double hb = at >= 0 ? at : 0.5;
    if (c == Surf::Face) {
        if (pat == "ring" || pat == "edge") {
            const double rr = pat == "edge" ? 0.9 : 0.72;
            for (int i = 0; i < count; ++i) {
                const double u = 2 * kPi * i / count;
                out.push_back({rr * std::sin(u), rr * std::cos(u)});
            }
        } else if (pat == "line") {
            for (int i = 0; i < count; ++i) out.push_back({0, count == 1 ? 0 : -0.8 + 1.6 * i / (count - 1)});
        } else if (pat == "grid") {
            const int nx = std::max(1, int(std::round(std::sqrt(double(count))))), ny = (count + nx - 1) / nx;
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx && int(out.size()) < count; ++i)
                    out.push_back({nx == 1 ? 0 : -0.7 + 1.4 * i / (nx - 1), ny == 1 ? 0 : 0.7 - 1.4 * j / (ny - 1)});
        } else if (pat == "scatter") {
            for (int i = 0; i < count; ++i) out.push_back({r.u(-0.8, 0.8), r.u(-0.8, 0.8)});
        } else
            for (int i = 0; i < count; ++i) out.push_back({0, 0});
    } else if (c == Surf::Round) {
        if (pat == "ring" || pat == "edge") {
            for (int i = 0; i < count; ++i) out.push_back({double(i) / count, pat == "edge" ? 0.97 : hb});
        } else if (pat == "line") {
            for (int i = 0; i < count; ++i) out.push_back({0, count == 1 ? hb : 0.12 + 0.76 * i / (count - 1)});
        } else if (pat == "grid") {
            const int rows = std::max(1, int(std::round(std::sqrt(count / 3.0)))), cols = (count + rows - 1) / rows;
            for (int j = 0; j < rows; ++j)
                for (int i = 0; i < cols && int(out.size()) < count; ++i)
                    out.push_back({(i + 0.5 * (j & 1)) / cols, rows == 1 ? hb : 0.15 + 0.7 * j / (rows - 1)});
        } else if (pat == "scatter") {
            for (int i = 0; i < count; ++i) out.push_back({r.u(-0.3, 0.3), r.u(0.1, 0.9)});
        } else
            for (int i = 0; i < count; ++i) out.push_back({0, hb});
    } else if (c == Surf::Edge) {
        for (int i = 0; i < count; ++i) out.push_back({double(i) / count, 1});
    } else
        for (int i = 0; i < count; ++i) out.push_back({0, 0});
    return out;
}

// ---- the builder ---------------------------------------------------------------------------------------
struct Builder {
    const Kit& kit;
    const Item& item;
    Built& out;
    int base;
    std::vector<pawn3d::Prim> prims;
    V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
    Builder(const Kit& k, const Item& i, Built& o, int b) : kit(k), item(i), out(o), base(b) {}

    std::vector<std::string> tagsOf(const std::vector<std::string>& own, const std::string& mat) const {
        if (!own.empty()) return own;
        const auto it = kit.matTags.find(mat);
        return it != kit.matTags.end() ? it->second : std::vector<std::string>{};
    }
    int slot(int part, const std::string& layer, const std::string& mat, const std::string& origin, const std::vector<std::string>& tags, double wear, const F& f,
             std::uint32_t seed) {
        Slot s;
        s.part = part, s.layer = layer;
        const LookDef& look = kit.lookOf(tagsOf(tags, mat));
        s.tones = kit.rampOf(look, origin);
        if (auto it = kit.matRamps.find(mat); it != kit.matRamps.end())
            if (auto r = kit.ramps.find(it->second); r != kit.ramps.end()) s.tones = r->second.tones;
        if (auto it = kit.patterns.find(look.pattern); it != kit.patterns.end()) s.pattern = &it->second;
        s.sheen = look.sheen;
        s.wear = std::clamp(wear, 0.0, 1.0);
        if (auto it = kit.aging.find(look.aging); it != kit.aging.end()) s.aged = it->second;
        s.f.o = arr(f.o), s.f.x = arr(f.x), s.f.y = arr(f.y), s.f.z = arr(f.z);
        s.seed = seed;
        out.slots.push_back(std::move(s));
        prims.emplace_back();
        prims.back().material = base + int(out.slots.size()) - 1;
        return int(out.slots.size()) - 1;
    }
    // put a mesh (in frame f) into a slot, smooth normals (flat for boxes)
    void put(int s, const Mesh& m, const F& f, bool flat, std::array<double, 6>* pb = nullptr) {
        pawn3d::Prim& pr = prims[std::size_t(s)];
        auto push = [](std::vector<float>& a, V3 p) { a.push_back(float(p.x)), a.push_back(float(p.z)), a.push_back(float(-p.y)); };   // z up -> glTF
        std::vector<V3> w(m.v.size());
        for (std::size_t i = 0; i < m.v.size(); ++i) {
            w[i] = f.at(m.v[i]);
            lo = {std::min(lo.x, w[i].x), std::min(lo.y, w[i].y), std::min(lo.z, w[i].z)};
            hi = {std::max(hi.x, w[i].x), std::max(hi.y, w[i].y), std::max(hi.z, w[i].z)};
            if (pb) {
                auto& b = *pb;
                b[0] = std::min(b[0], m.v[i].x), b[1] = std::min(b[1], m.v[i].y), b[2] = std::min(b[2], m.v[i].z);
                b[3] = std::max(b[3], m.v[i].x), b[4] = std::max(b[4], m.v[i].y), b[5] = std::max(b[5], m.v[i].z);
            }
        }
        if (flat) {
            for (const auto& tr : m.t) {
                const V3 n = cross(w[tr[1]] - w[tr[0]], w[tr[2]] - w[tr[0]]);
                if (len(n) < 1e-14) continue;
                const V3 nn = norm(n);
                const std::uint32_t b = std::uint32_t(pr.pos.size() / 3);
                for (int k = 0; k < 3; ++k) push(pr.pos, w[tr[std::size_t(k)]]), push(pr.nrm, nn);
                pr.idx.push_back(b), pr.idx.push_back(b + 1), pr.idx.push_back(b + 2);
            }
            return;
        }
        std::vector<V3> nn(w.size());
        for (const auto& tr : m.t) {
            const V3 n = cross(w[tr[1]] - w[tr[0]], w[tr[2]] - w[tr[0]]);
            for (int k = 0; k < 3; ++k) nn[tr[std::size_t(k)]] = nn[tr[std::size_t(k)]] + n;
        }
        const std::uint32_t b = std::uint32_t(pr.pos.size() / 3);
        for (std::size_t i = 0; i < w.size(); ++i) push(pr.pos, w[i]), push(pr.nrm, norm(nn[i]));
        for (const auto& tr : m.t) pr.idx.push_back(b + tr[0]), pr.idx.push_back(b + tr[1]), pr.idx.push_back(b + tr[2]);
    }
    static bool flatMesh(const std::string& mesh) { return mesh == "box" || mesh == "sheet" || mesh == "band" || mesh == "disc"; }
};

// the frame of a child on a spot of its parent (parent frame pf), by the placement and the kinds
F childFrame(const F& pf, const Spot& sp, const Part& c, const std::string& cmesh, const Sz& cs, const std::string& pmesh, bool atPoint) {
    std::string al = c.on.align;
    const bool lying = cmesh == "disc" || cmesh == "box" || cmesh == "sheet" || cmesh == "band" || cmesh == "torus";
    const bool holdRole = c.role == "strap" || c.role == "handle" || c.role == "grip";
    if (al.empty()) {
        if (atPoint && (c.on.point == "tip" || c.on.point == "butt")) {
            if (cmesh == "box" || cmesh == "disc" || cmesh == "torus") al = "across";
            else al = "normal";
        } else if (cmesh == "rod" && holdRole) al = "across_flat";
        else if (lying) al = holdRole ? "flat_across" : "flat";
        else al = "normal";
    }
    const V3 N = pf.dir(sp.n), T = pf.dir(sp.t), P = pf.at(sp.p);
    const V3 B = norm(cross(T, N), pf.x);
    F f;
    const double th = thickOf(cmesh, cs), L = lengthOf(cmesh, cs);
    if (al == "flat" || al == "flat_across") {
        const V3 z = al == "flat" ? T : B;
        f = frameZ(P, z, cross(-N, z));   // y = -N: the child's front faces outward... fixed below
        f.y = -N, f.x = norm(cross(f.y, f.z));
        f.o = P + N * (th / 2);
        if (cmesh == "box" || cmesh == "sheet" || cmesh == "band") f.o = f.o - f.z * (L / 2);
    } else if (al == "across" || al == "across_flat") {
        if (al == "across") {
            // a head across the shaft's tip: its length along the parent's x, its face to the parent's front
            f.z = pf.x, f.y = pf.y, f.x = norm(cross(f.y, f.z));
            f.o = P;
            if (cmesh == "box" && cs.v.count("height")) f.o = f.o - f.z * (L / 2) - pf.z * (cs("width", 0.08) * 0.35);   // a hammer: centred, the shaft through it
            else if (cmesh == "box") f.o = f.o - pf.z * (cs("width", 0.3) * 0.5) - f.z * (0.2 * L);   // a blade from the shaft out
            else if (cmesh == "disc" || cmesh == "torus") {
                f = frameZ(P, pf.z, pf.x), f.o = P + pf.z * (cs("radius", 0.05) * 0.8);
            }
        } else {   // a rod lying on the surface across: a handle
            f = frameZ(P, B, N);
            f.o = P + N * (th / 2 + 0.01) - B * (L / 2);
        }
    } else if (al == "axis") {
        f = frameZ(P, T, B);
    } else {   // normal: grows out of the surface; its width along the parent's length (a blade on a handle's tip)
        f = frameZ(P, N, T);
        if (cmesh == "sphere" || cmesh == "blob") f.o = P + N * (cs("radius", 0.01) * 0.7);
        else if (cmesh == "cone") f.o = P - N * (cs("base", 0.015) * 0.3);
        else if (cmesh == "rod") f.o = P - N * (0.05 * L);   // a shaft goes a little into its socket
    }
    (void)pmesh;
    f.o = f.o + pf.dir(of(c.on.offset));
    return turned(f, c.on.rot);
}

// a cord or band wound round a round part (a grip wrap, a lashing): a helix
Mesh helix(const std::string& pmesh, const Sz& ps, double from, double to, double r, double pitch) {
    std::vector<V3> pts;
    const double L = lengthOf(pmesh, ps);
    const double z0 = from * L, z1 = to * L;
    const int turns = std::max(1, int((z1 - z0) / std::max(0.002, pitch)));
    const int steps = turns * 12;
    for (int i = 0; i <= steps; ++i) {
        const double t = double(i) / steps, z = z0 + (z1 - z0) * t, a = 2 * kPi * turns * t;
        const Spot sp = spotOn(pmesh, ps, "side", a / (2 * kPi), z / std::max(1e-6, L));
        pts.push_back(sp.p + sp.n * r);
    }
    return tube(pts, r, 5);
}

// a layer on a surface of a part: geometry in the part's own axes
Mesh layerMesh(const Kit& kit, const Part& p, const KindDef& kd, const Sz& s, const Layer& L, std::uint32_t seed) {
    (void)p;
    const std::string& mesh = kd.mesh;
    const Surf c = surfClass(mesh, L.surface);
    const double th = std::max(0.0008, L.thick);
    Mesh m;
    if (L.kind == "fill") return m;   // inside: not seen
    if (L.kind == "plate" || L.kind == "inlay") {
        int n = L.count > 0 ? L.count : (L.kind == "plate" ? 12 : 5);
        n = std::clamp(n, 1, kit.maxPattern);
        const std::string pat = L.pattern.empty() ? (L.kind == "plate" ? "grid" : "ring") : L.pattern;
        const auto ab = patternAB(c == Surf::None ? Surf::Face : c, pat, n, -1, seed);
        // piece size: the surface's area share per piece
        double area = 0.05;
        if (c == Surf::Face) area = mesh == "disc" ? kPi * std::pow(s("radius", 0.3), 2) : lengthOf(mesh, s) * s("width", 0.3);
        else if (c == Surf::Round) {
            if (mesh == "shell") {
                const ShellDim d = shellDim(s);
                area = kPi * (d.rx + d.ry) * d.H;
            } else area = 2 * kPi * s("radius", 0.05) * lengthOf(mesh, s);
        }
        const double piece = std::sqrt(area * std::clamp(L.coverage, 0.05, 1.0) / n);
        for (std::size_t i = 0; i < ab.size(); ++i) {
            const Spot sp = spotOn(mesh, s, L.surface, ab[i].first, ab[i].second);
            F f;
            f.z = sp.t, f.y = -sp.n, f.x = norm(cross(f.y, f.z));
            f.o = sp.p + sp.n * (th / 2);
            Mesh q;
            if (L.kind == "plate") {
                q = box(piece * 0.9, th, -piece * 0.55, piece * 0.55);   // scales overlap a little down the part
            } else {
                Sz bs;
                bs.v = {{"radius", std::max(0.003, piece * 0.18)}, {"thick", th}};
                q = partMesh("disc", bs, 0, seed + std::uint32_t(i));
            }
            for (V3& v : q.v) v = f.at(v);
            m.add(q);
        }
        return m;
    }
    // cover / coat: the part's own shape grown by the layer, on that surface only
    if (c == Surf::Face && (mesh == "disc" || mesh == "box" || mesh == "sheet")) {
        const double side = (L.surface == "back" || L.surface == "bottom") ? 1.0 : -1.0;
        const double T = thickOf(mesh, s);
        if (mesh == "disc") {
            const double R = s("radius", 0.3) + th, depth = th + (L.kind == "cover" ? 0.35 * T : 0);   // a cover laps over the rim
            Mesh d = lathe({{R, 0}, {R, depth}}, 24, true, true);
            for (V3& v : d.v) {
                const double z = v.z;
                v.z = v.y, v.y = side * (T / 2 + th) - side * z;
            }
            if (side < 0)
                for (auto& tr : d.t) std::swap(tr[1], tr[2]);
            return d;
        }
        const double Lz = lengthOf(mesh, s), W = s("width", 0.3) + 2 * th;
        Mesh b = box(W, th + (L.kind == "cover" ? 0.35 * T : 0), -th, Lz + th);
        for (V3& v : b.v) v.y += side * (T / 2 + th / 2 - (L.kind == "cover" ? 0.175 * T : 0));
        return b;
    }
    if (c == Surf::Round || c == Surf::Face) {
        if (mesh == "rod" || mesh == "tube" || mesh == "cone") {
            const double from = std::clamp(L.from, 0.0, 1.0), to = std::clamp(std::max(L.to, from + 0.01), 0.0, 1.0);
            const double Lz = lengthOf(mesh, s), r = (mesh == "cone" ? s("base", 0.015) : s("radius", 0.015)) + th;
            return lathe({{r, from * Lz}, {r, to * Lz}}, 10, true, true);
        }
        Mesh g = partMesh(mesh, s, th, seed);
        if (mesh == "lathe" && (L.surface == "inner")) {   // a lining inside the vessel: a shrunk copy
            const double R = s("radius", 0.12), H = s("height", 0.2), t = s("thick", 0.008);
            auto in = vesselProfile(R, H, -t - th);
            for (auto& q : in) q.second = std::max(t + th, q.second);
            in.back().second = H * 0.98;
            std::reverse(in.begin(), in.end());   // top to bottom: the faces look in, to the axis
            return lathe(in, 20, false, true);
        }
        return g;
    }
    if (c == Surf::Edge) {
        if (mesh == "disc") {
            const double R = s("radius", 0.3) + th, T = thickOf(mesh, s) + 2 * th;
            Mesh d = lathe({{R, -T / 2}, {R, T / 2}}, 24, false, false);
            for (V3& v : d.v) std::swap(v.y, v.z), v.y = -v.y;
            return d;
        }
        if (mesh == "lathe") {
            const double R = s("radius", 0.12), H = s("height", 0.2);
            Sz ts;
            ts.v = {{"radius", vesselRadiusAt(R, H, 1.0) - s("thick", 0.008) / 2}, {"thick", std::max(th, s("thick", 0.008) * 0.6)}};
            Mesh t = partMesh("torus", ts, 0, seed);
            for (V3& v : t.v) std::swap(v.y, v.z), v.y = -v.y, v.z += H;
            return t;
        }
        return partMesh(mesh, s, th, seed);
    }
    return m;
}

} // namespace

// ---- the kit -------------------------------------------------------------------------------------------
const LookDef& Kit::lookOf(const std::vector<std::string>& tags) const {
    static const LookDef none{"default", "neutral", "smooth", "none", {}, 0.1};
    const LookDef* best = nullptr;
    int bestN = 0;
    std::size_t bestSize = 0;
    for (const LookDef& l : looks) {
        int n = 0;
        for (const auto& t : l.tags) n += std::find(tags.begin(), tags.end(), t) != tags.end() ? 1 : 0;
        // the most shared tags; a tie goes to the narrower look (bronze: alloy over metal)
        if (n > bestN || (n == bestN && n > 0 && best && l.tags.size() < bestSize)) best = &l, bestN = n, bestSize = l.tags.size();
    }
    if (best) return *best;
    for (const LookDef& l : looks)
        if (l.tags.empty()) return l;
    return none;
}

std::vector<Rgba> Kit::rampOf(const LookDef& look, const std::string& origin) const {
    if (look.ramp == "origin") {
        Rgba key = 0;
        if (auto it = origins.find(origin); it != origins.end()) key = it->second;
        else if (auto d = origins.find(look.id); d != origins.end()) key = d->second;   // the look's own default (hide, bone)
        else if (auto d2 = origins.find("default"); d2 != origins.end()) key = d2->second;
        else key = 0xff8a7560u;
        if (!origin.empty() && !origins.count(origin)) {   // an unknown creature: a steady shift of the default by its name
            const std::uint64_t h = fnv(origin);
            key = scaleC(key, 0.85 + 0.3 * double(h % 1000) / 1000.0, (double((h >> 10) % 100) / 100.0 - 0.5) * 2);
        }
        return {scaleC(key, 0.72, -0.6), scaleC(key, 0.86, -0.2), key, scaleC(key, 1.13, 0.6)};
    }
    if (auto it = ramps.find(look.ramp); it != ramps.end() && !it->second.tones.empty()) return it->second.tones;
    if (auto it = ramps.find("neutral"); it != ramps.end() && !it->second.tones.empty()) return it->second.tones;
    return {0xff5a5a5au, 0xff787878u, 0xff969696u, 0xffb0b0b0u};
}

Kit loadKit(const Json& c3, const Json& parts, const Json& materials) {
    Kit k;
    k.dataHash = fnv(c3.dump() + member(parts, "part_kinds", true).dump() + member(parts, "looks", true).dump());
    if (parts.is_object()) {
        const Json lim = parts.value("limits", Json::object());
        k.maxParts = int(num(lim, "max_parts", k.maxParts)), k.maxDepth = int(num(lim, "max_depth", k.maxDepth));
        k.maxLayers = int(num(lim, "max_layers_per_surface", k.maxLayers)), k.maxPattern = int(num(lim, "max_pattern_count", k.maxPattern));
        for (const auto& pk : member(parts, "part_kinds", true)) {
            KindDef d;
            d.id = str(pk, "id"), d.mesh = str(pk, "mesh", "none");
            if (pk.contains("size") && pk["size"].is_object())
                for (const auto& [name, r] : pk["size"].items())
                    if (r.is_array() && r.size() == 3) d.size[name] = {r[0].get<double>(), r[1].get<double>(), r[2].get<double>()};
            d.surfaces = strs(pk.value("surfaces", Json::array())), d.points = strs(pk.value("points", Json::array()));
            if (!d.id.empty()) k.kinds[d.id] = std::move(d);
        }
        for (const auto& l : member(parts, "looks", true)) {
            LookDef d;
            d.id = str(l, "id"), d.ramp = str(l, "ramp", "neutral"), d.pattern = str(l, "pattern", "smooth"), d.aging = str(l, "aging", "none");
            d.tags = strs(l.value("tags", Json::array())), d.sheen = num(l, "sheen", 0.1);
            k.looks.push_back(std::move(d));
        }
    }
    if (materials.is_object())
        for (const auto& m : member(materials, "materials", true))
            if (m.is_object() && m.contains("id")) k.matTags[str(m, "id")] = strs(m.value("tags", Json::array()));
    if (c3.is_object()) {
        k.iconPpm = std::clamp(num(c3, "icon_ppm", k.iconPpm), 8.0, 256.0);
        k.pitchDeg = num(c3, "pitch_deg", k.pitchDeg), k.iconTurn = num(c3, "icon_turn", k.iconTurn);
        k.style = pawn3d::loadStyle(c3.value("style", Json::object()));
        for (const auto& [id, v] : member(c3, "ramps", false).items())
            if (id[0] != '_') k.ramps[id].tones = hexes(v);
        for (const auto& [id, v] : member(c3, "origins", false).items())
            if (v.is_string() && id[0] != '_') k.origins[id] = hex(v.get<std::string>());
        for (const auto& [id, v] : member(c3, "aging", false).items())
            if (v.is_string() && id[0] != '_') k.aging[id] = hex(v.get<std::string>());
        for (const auto& [id, v] : member(c3, "material_ramps", false).items())
            if (v.is_string()) k.matRamps[id] = v.get<std::string>();
        for (const auto& [id, v] : member(c3, "patterns", false).items()) {
            if (!v.is_object()) continue;
            PatternDef p;
            p.type = str(v, "type", p.type), p.scale = num(v, "scale", p.scale), p.contrast = num(v, "contrast", p.contrast), p.dots = num(v, "dots", p.dots);
            p.stretch = tri(v.value("stretch", Json()), p.stretch);
            k.patterns[id] = p;
        }
        for (const auto& [id, v] : member(c3, "sockets", false).items())
            if (v.is_object()) k.sockets[id] = v;
    }
    return k;
}

// ---- items ---------------------------------------------------------------------------------------------
int Item::find(const std::string& id) const {
    for (std::size_t i = 0; i < parts.size(); ++i)
        if (parts[i].id == id) return int(i);
    return -1;
}

Item loadItem(const Json& j) {
    Item it;
    const Json ps = j.is_object() ? j.value("parts", Json::array()) : j;
    if (!ps.is_array()) return it;
    std::vector<std::string> parentIds;
    for (const auto& pj : ps) {
        if (!pj.is_object()) continue;
        Part p;
        p.id = str(pj, "id"), p.kind = str(pj, "kind"), p.role = str(pj, "role"), p.mat = str(pj, "mat"), p.origin = str(pj, "origin");
        p.tags = strs(pj.value("tags", Json::array()));
        p.wear = num(pj, "wear", 0), p.seed = std::uint32_t(num(pj, "seed", 0));
        if (pj.contains("size") && pj["size"].is_object())
            for (const auto& [k, v] : pj["size"].items())
                if (v.is_number()) p.size[k] = v.get<double>();
        const Json on = pj.value("on", Json::object());
        parentIds.push_back(str(on, "part"));
        p.on.point = str(on, "point"), p.on.surface = str(on, "surface"), p.on.pattern = str(on, "pattern"), p.on.align = str(on, "align");
        p.on.count = std::max(1, int(num(on, "count", 1)));
        p.on.rot = tri(on.value("rot", Json()), p.on.rot), p.on.offset = tri(on.value("offset", Json()), p.on.offset);
        p.on.at = num(on, "at", -1);
        for (const auto& lj : member(pj, "layers", true)) {
            Layer l;
            l.kind = str(lj, "kind"), l.surface = str(lj, "surface"), l.mat = str(lj, "mat"), l.origin = str(lj, "origin"), l.pattern = str(lj, "pattern");
            l.tags = strs(lj.value("tags", Json::array()));
            l.thick = num(lj, "thick", l.thick), l.coverage = num(lj, "coverage", l.coverage), l.from = num(lj, "from", 0), l.to = num(lj, "to", 1);
            l.count = int(num(lj, "count", 0)), l.wear = num(lj, "wear", 0);
            p.layers.push_back(std::move(l));
        }
        it.parts.push_back(std::move(p));
    }
    for (std::size_t i = 0; i < it.parts.size(); ++i) it.parts[i].on.parent = parentIds[i].empty() ? -1 : it.find(parentIds[i]);
    return it;
}

Item fromAssembly(const lr::sim::craft::Assembly& a) {
    Item it;
    std::map<int, int> index;   // part id -> index
    for (const auto& sp : a.parts) {
        index[sp.id] = int(it.parts.size());
        Part p;
        p.id = "p" + std::to_string(sp.id), p.kind = sp.kind, p.role = sp.role, p.mat = sp.material, p.origin = sp.origin;
        p.tags.assign(sp.tags.begin(), sp.tags.end());
        p.size = sp.size;
        p.seed = std::uint32_t(sp.id * 7919 + 13);
        p.on.point = sp.onPoint, p.on.surface = sp.onSurface, p.on.count = std::max(1, sp.count);
        p.on.pattern = sp.onPoint.empty() ? sp.pattern : "";
        // worn: flaws and the journal of use are F1b/F2; a flaw shows a little wear for now
        p.wear = sp.flaws.empty() ? 0.0 : std::min(0.5, 0.15 * double(sp.flaws.size()));
        for (const auto& sl : sp.layers) {
            Layer l;
            l.kind = sl.kind, l.surface = sl.surface, l.mat = sl.material, l.origin = sl.origin;
            l.thick = sl.thick > 0 ? sl.thick : l.thick;
            l.coverage = sl.coverage;
            if (l.kind == "coat") l.from = 0.08, l.to = std::min(1.0, 0.08 + std::max(0.05, sl.coverage));   // a wrap from the grip end
            l.wear = sl.flaws.empty() ? 0.0 : 0.2;
            p.layers.push_back(std::move(l));
        }
        it.parts.push_back(std::move(p));
    }
    for (std::size_t i = 0; i < a.parts.size(); ++i) {
        const auto& sp = a.parts[i];
        if (sp.parent >= 0)
            if (auto f = index.find(sp.parent); f != index.end()) it.parts[i].on.parent = f->second;
    }
    // a bound part's binder: a lashing round the parent's end where it sits
    const std::size_t n = it.parts.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& sp = a.parts[i];
        if (sp.binder.empty() || it.parts[i].on.parent < 0 || (sp.onPoint != "tip" && sp.onPoint != "butt")) continue;
        if (it.parts[std::size_t(it.parts[i].on.parent)].kind != "rod") continue;   // a lashing goes round a shaft
        Part lash;
        lash.id = "p" + std::to_string(sp.id) + "_bind", lash.kind = "cord", lash.role = "binder", lash.mat = sp.binder;
        lash.size = {{"length", 0.8}, {"radius", 0.0025}};
        lash.on.parent = it.parts[i].on.parent, lash.on.surface = "side", lash.on.at = sp.onPoint == "tip" ? 0.965 : 0.035;
        lash.seed = std::uint32_t(sp.id * 31 + 5);
        it.parts.push_back(std::move(lash));
    }
    return it;
}

std::uint64_t itemHash(const Item& it) {
    std::ostringstream o;
    auto q = [&](double v) { o << std::llround(v * 10000) << ','; };   // 0.1 mm
    for (const Part& p : it.parts) {
        o << p.id << '|' << p.kind << '|' << p.role << '|' << p.mat << '|' << p.origin << '|';
        for (const auto& t : p.tags) o << t << ';';
        for (const auto& [k, v] : p.size) o << k << '=', q(v);
        q(p.wear), o << p.seed << '|' << p.on.parent << '|' << p.on.point << '|' << p.on.surface << '|' << p.on.pattern << '|' << p.on.count << '|' << p.on.align << '|';
        for (double v : p.on.rot) q(v);
        for (double v : p.on.offset) q(v);
        q(p.on.at);
        for (const Layer& l : p.layers) {
            o << '[' << l.kind << '|' << l.surface << '|' << l.mat << '|' << l.origin << '|' << l.pattern << '|' << l.count << '|';
            for (const auto& t : l.tags) o << t << ';';
            q(l.thick), q(l.coverage), q(l.from), q(l.to), q(l.wear);
            o << ']';
        }
        o << '\n';
    }
    return fnv(o.str());
}

// ---- building ------------------------------------------------------------------------------------------
bool build(const Kit& kit, const Item& item, Built& out, int materialBase) {
    out = Built{};
    if (item.parts.empty()) return false;
    Builder B(kit, item, out, materialBase);
    const std::size_t n = std::min(item.parts.size(), std::size_t(std::max(1, kit.maxParts)));
    if (item.parts.size() > n) out.problems.push_back("too_many_parts");
    std::vector<F> frames(n);
    std::vector<bool> done(n, false);
    std::vector<Sz> sizes(n);
    out.partBounds.assign(n, {1e9, 1e9, 1e9, -1e9, -1e9, -1e9});
    std::vector<int> depth(n, 0);
    // parents before children (the data may list them in any order)
    for (int pass = 0; pass < int(n) + 1; ++pass) {
        bool any = false;
        for (std::size_t i = 0; i < n; ++i) {
            if (done[i]) continue;
            const Part& p = item.parts[i];
            const int par = p.on.parent;
            if (par >= int(n)) {
                done[i] = true, out.problems.push_back("bad_parent:" + p.id);
                continue;
            }
            if (par >= 0 && !done[std::size_t(par)]) continue;
            done[i] = true, any = true;
            const auto kit_it = kit.kinds.find(p.kind);
            if (kit_it == kit.kinds.end()) {
                out.problems.push_back("unknown_kind:" + p.kind);
                continue;
            }
            const KindDef& kd = kit_it->second;
            sizes[i] = sizesOf(&kd, p);
            const std::uint32_t seed = p.seed ? p.seed : std::uint32_t(fnv(p.id + p.kind));
            std::vector<F> inst;
            if (par < 0) inst.push_back(F{});
            else {
                depth[i] = depth[std::size_t(par)] + 1;
                const Part& pp = item.parts[std::size_t(par)];
                const auto pk = kit.kinds.find(pp.kind);
                if (pk == kit.kinds.end()) continue;
                const std::string& pmesh = pk->second.mesh;
                const F& pf = frames[std::size_t(par)];
                const bool wraps = (kd.mesh == "tube" || kd.mesh == "band") && (p.role == "binder" || p.role == "grip" || p.role == "fastener") &&
                                   (pmesh == "rod" || pmesh == "tube" || pmesh == "cone") && p.on.pattern.empty() && p.on.point.empty();
                if (wraps) {   // wound round the shaft: a helix over the stretch its own length covers
                    const double r = kd.mesh == "band" ? sizes[i]("thick", 0.003) : sizes[i]("radius", 0.002);
                    const double pr = pmesh == "cone" ? sizes[std::size_t(par)]("base", 0.015) : sizes[std::size_t(par)]("radius", 0.015);
                    const double Lp = lengthOf(pmesh, sizes[std::size_t(par)]);
                    const double turnsLen = sizes[i]("length", 0.5) / (2 * kPi * (pr + r));
                    const double pitch = kd.mesh == "band" ? sizes[i]("width", 0.02) * 0.95 : r * 2.2;
                    const double span = std::min(1.0, turnsLen * pitch / std::max(1e-6, Lp));
                    const double mid = p.on.at >= 0 ? p.on.at : (p.role == "grip" ? 0.3 : 0.9);
                    const double from = std::clamp(mid - span / 2, 0.0, 1.0 - span), to = from + span;
                    const int s = B.slot(int(i), "", p.mat, p.origin, p.tags, p.wear, pf, seed);
                    const Mesh h = helix(pmesh, sizes[std::size_t(par)], from, to, kd.mesh == "band" ? std::max(r, 0.0015) * 1.2 : r, pitch);
                    B.put(s, h, pf, false, &out.partBounds[i]);
                    frames[i] = pf;
                    ++out.instances;
                    continue;
                }
                if (depth[i] > kit.maxDepth + 4) {   // a runaway tree (the limit counts items in items; parts nest a little deeper)
                    out.problems.push_back("too_deep:" + p.id);
                    continue;
                }
                const bool atPoint = !p.on.point.empty();
                std::vector<Spot> spots;
                if (atPoint) spots.push_back(pointOf(pmesh, sizes[std::size_t(par)], p.on.point, p.on.at));
                else {
                    const std::string surf = p.on.surface.empty() ? "front" : p.on.surface;
                    const int cnt = std::clamp(p.on.count, 1, kit.maxPattern);
                    if (p.on.count > kit.maxPattern) out.problems.push_back("pattern_count:" + p.id);
                    const auto ab = patternAB(surfClass(pmesh, surf), p.on.pattern.empty() ? "center" : p.on.pattern, cnt, p.on.at, seed);
                    for (const auto& [a, b] : ab) spots.push_back(spotOn(pmesh, sizes[std::size_t(par)], surf, a, b));
                }
                for (const Spot& sp : spots) inst.push_back(childFrame(pf, sp, p, kd.mesh, sizes[i], pmesh, atPoint));
            }
            if (inst.empty()) continue;
            frames[i] = inst[0];
            const int s = B.slot(int(i), "", p.mat, p.origin, p.tags, p.wear, inst[0], seed);
            const Mesh m = partMesh(kd.mesh, sizes[i], 0, seed);
            for (const F& f : inst) {
                B.put(s, m, f, Builder::flatMesh(kd.mesh), &out.partBounds[i]);
                ++out.instances;
            }
            // layers on its surfaces
            std::map<std::string, int> perSurface;
            for (const Layer& L : p.layers) {
                if (++perSurface[L.surface] > kit.maxLayers) {
                    out.problems.push_back("too_many_layers:" + p.id);
                    continue;
                }
                const std::string mat = L.mat.empty() ? p.mat : L.mat;
                const int ls = B.slot(int(i), L.kind, mat, L.origin, L.tags, L.wear, inst[0], seed + 101 * std::uint32_t(perSurface.size()));
                const Mesh lm = layerMesh(kit, p, kd, sizes[i], L, seed + 7);
                for (const F& f : inst) B.put(ls, lm, f, L.kind == "plate" || Builder::flatMesh(kd.mesh) || kd.mesh == "disc");
            }
        }
        if (!any) break;
    }
    for (std::size_t i = 0; i < n; ++i)
        if (!done[i]) out.problems.push_back("cycle:" + item.parts[i].id);
    if (B.lo.x > B.hi.x) return false;
    out.lo = arr(B.lo), out.hi = arr(B.hi);
    // the grip: a part held (grip, handle, strap), else a shaft a third up, else the middle of the bottom
    V3 grip{(B.lo.x + B.hi.x) / 2, (B.lo.y + B.hi.y) / 2, B.lo.z};
    bool found = false;
    for (const char* role : {"grip", "handle", "strap"}) {
        for (std::size_t i = 0; i < n && !found; ++i) {
            if (item.parts[i].role != role || out.partBounds[i][0] > out.partBounds[i][3]) continue;
            const auto& b = out.partBounds[i];
            const F& f = frames[i];
            grip = f.at({(b[0] + b[3]) / 2, (b[1] + b[4]) / 2, (b[2] + b[5]) / 2});
            found = true;
        }
        if (found) break;
    }
    if (!found) {
        const auto rk = kit.kinds.find(item.parts[0].kind);
        if (rk != kit.kinds.end() && rk->second.mesh == "rod") grip = {0, 0, 0.3 * lengthOf("rod", sizes[0])}, found = true;
    }
    out.grip = arr(grip);
    // the model: one node, a primitive per slot; the grip at the origin
    pawn3d::Model& m = out.model;
    pawn3d::Node node;
    node.name = "item";
    node.local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    node.mesh = 0;
    m.nodes.push_back(node);
    m.roots = {0};
    m.meshes.emplace_back();
    float top = 0;
    const float gx = float(grip.x), gy = float(grip.z), gz = float(-grip.y);
    for (auto& pr : B.prims) {
        if (pr.idx.empty()) continue;
        for (std::size_t v = 0; v + 2 < pr.pos.size(); v += 3) pr.pos[v] -= gx, pr.pos[v + 1] -= gy, pr.pos[v + 2] -= gz, top = std::max(top, pr.pos[v + 1]);
        m.meshes[0].push_back(std::move(pr));
    }
    for (std::size_t i = 0; i < out.slots.size(); ++i) {
        // the slots' frames move with the grip shift too (the shader reads model points)
        out.slots[i].f.o = {out.slots[i].f.o[0] - grip.x, out.slots[i].f.o[1] - grip.y, out.slots[i].f.o[2] - grip.z};
        m.materials.push_back("craft" + std::to_string(i));
    }
    m.height = top;
    return !m.meshes[0].empty();
}

// ---- pixels --------------------------------------------------------------------------------------------
Rgba Shader::colour(int material, const float p[3], const float n[3]) const {
    const int i = material - base;
    if (!slots || i < 0 || i >= int(slots->size())) return 0xff808080u;
    const Slot& s = (*slots)[std::size_t(i)];
    if (s.tones.empty()) return 0xff808080u;
    const V3 q{p[0], -double(p[2]), p[1]};   // glTF -> z up
    const V3 d = q - of(s.f.o);
    const V3 l{dot(d, of(s.f.x)), dot(d, of(s.f.y)), dot(d, of(s.f.z))};   // the part's own axes: grain follows the part
    static const PatternDef plain;
    const PatternDef& P = s.pattern ? *s.pattern : plain;
    const std::uint32_t sd = s.seed * 2654435761u + 17u;
    const V3 sp{l.x * P.scale * P.stretch[0], l.y * P.scale * P.stretch[1], l.z * P.scale * P.stretch[2]};
    double v = 0.5;
    if (P.type == "cells" || P.type == "facets") {
        std::uint32_t cell = 0;
        const double f1 = voronoi(sp, sd, cell);
        const double cv = double(cell & 0xffff) / 65535.0;
        v = P.type == "facets" ? cv : 0.25 + 0.55 * cv - 0.35 * std::max(0.0, f1 - 0.55);
    } else if (P.type == "weave") {
        const int a = int(std::floor(sp.x)), b = int(std::floor(sp.z));
        const double fa = sp.x - a, fb = sp.z - b;
        const bool over = ((a + b) & 1) != 0;
        v = over ? 0.62 + 0.25 * std::sin(kPi * fb) : 0.38 + 0.25 * std::sin(kPi * fa);
        v += (fbm(sp * 0.25, sd) - 0.5) * 0.3;
    } else if (P.type == "stripes") {
        const double ang = std::atan2(l.x, -l.y) / (2 * kPi);
        const double f = sp.z + ang * P.stretch[0];
        v = (f - std::floor(f)) < 0.55 ? 0.7 : 0.3;
    } else
        v = fbm(sp, sd);
    double t = std::clamp((v - 0.5) * P.contrast + 0.5, 0.0, 0.9999);
    if (P.dots > 0 && value(sp * 2.7, sd + 5) > 1 - P.dots) t = 0;   // pores, specks: the darkest tone
    const std::size_t nt = s.tones.size();
    // wear: patches of the aged colour, more where the part sticks out
    if (s.wear > 0 && s.aged) {
        const double w = fbm(q * 9.0, sd + 41);
        if (w < s.wear * 0.75) return w < s.wear * 0.35 ? scaleC(s.aged, 0.82) : s.aged;
    }
    // sheen: the light's reflection on a polished face (metal, gems, wet clay) takes one step past the lightest tone
    if (s.sheen > 0.3) {
        const double nl = std::sqrt(double(n[0]) * n[0] + double(n[1]) * n[1] + double(n[2]) * n[2]);
        if (nl > 1e-9) {
            const V3 L = norm(of(light)), V{0, 0.6, 0.8};
            const V3 H = norm(L + V);
            const double sp2 = (n[0] * H.x + n[1] * H.y + n[2] * H.z) / nl;
            if (sp2 > 1.0 - 0.12 * s.sheen) return scaleC(s.tones.back(), 1.18, 0.4);
        }
    }
    return s.tones[std::min(nt - 1, std::size_t(t * double(nt)))];
}

std::uint64_t viewKey(const Kit& kit, const Item& item, const View& v) {
    std::uint64_t h = itemHash(item) ^ (kit.dataHash * 0x9E3779B97F4A7C15ull);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.3f|%.4f|%.2f|%d|%.1f", v.ppm > 0 ? v.ppm : kit.iconPpm, v.turn >= 0 ? v.turn : kit.iconTurn, v.pitchDeg >= 0 ? v.pitchDeg : kit.pitchDeg,
                  v.fitPx, v.maxPpm);
    return fnv(buf, h);
}

Picture bake(const Kit& kit, const Item& item, const View& v) {
    const auto t0 = std::chrono::steady_clock::now();
    Picture pic;
    Built b;
    if (!build(kit, item, b)) return pic;
    double ppm = v.ppm > 0 ? v.ppm : kit.iconPpm;
    if (v.fitPx > 0) {   // the scale that fits: by the item's longest side first, then by the picture it made
        const double ext = std::max({b.hi[0] - b.lo[0], b.hi[1] - b.lo[1], b.hi[2] - b.lo[2], 0.01});
        ppm = std::clamp(double(v.fitPx - 2 * kit.style.pad - 2) / ext, 4.0, v.maxPpm);
    }
    Shader sh;
    sh.slots = &b.slots;
    sh.light = kit.style.light;
    pawn3d::Image im;
    for (int tries = 0; tries < 3; ++tries) {
        const pawn3d::Camera cam = pawn3d::Camera::pitch(v.pitchDeg >= 0 ? v.pitchDeg : kit.pitchDeg, ppm, v.turn >= 0 ? v.turn : kit.iconTurn);
        im = pawn3d::pixelize(pawn3d::rasterise(b.model, pawn3d::Pose{}, cam, kit.style, &sh), kit.style);
        if (v.fitPx <= 0 || std::max(im.w, im.h) <= v.fitPx) break;
        ppm *= 0.97 * double(v.fitPx) / double(std::max(im.w, im.h));
    }
    pic.w = im.w, pic.h = im.h, pic.px = im.px, pic.footX = im.footX, pic.footY = im.footY;
    pic.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return pic;
}

// ---- on a pawn -----------------------------------------------------------------------------------------
namespace {
using M4 = std::array<double, 16>;   // column-major
M4 mul(const M4& a, const M4& b) {
    M4 r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[std::size_t(k * 4 + rr)] * b[std::size_t(c * 4 + k)];
            r[std::size_t(c * 4 + rr)] = s;
        }
    return r;
}
M4 worldOf(const pawn3d::Model& m, int i) {
    M4 w{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    while (i >= 0) {
        M4 l;
        for (int k = 0; k < 16; ++k) l[std::size_t(k)] = m.nodes[std::size_t(i)].local[std::size_t(k)];
        w = mul(l, w);
        i = m.nodes[std::size_t(i)].parent;
    }
    return w;
}
// the inverse of an affine matrix
M4 inverse(const M4& m) {
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], k = m[10];
    const double A = e * k - f * h, B = -(d * k - f * g), C = d * h - e * g;
    double det = a * A + b * B + c * C;
    if (std::abs(det) < 1e-12) det = 1e-12;
    const double inv[9] = {A / det, -(b * k - c * h) / det, (b * f - c * e) / det, B / det, (a * k - c * g) / det, -(a * f - c * d) / det,
                           C / det, -(a * h - b * g) / det, (a * e - b * d) / det};
    M4 r{inv[0], inv[3], inv[6], 0, inv[1], inv[4], inv[7], 0, inv[2], inv[5], inv[8], 0, 0, 0, 0, 1};
    const double tx = m[12], ty = m[13], tz = m[14];
    r[12] = -(r[0] * tx + r[4] * ty + r[8] * tz), r[13] = -(r[1] * tx + r[5] * ty + r[9] * tz), r[14] = -(r[2] * tx + r[6] * ty + r[10] * tz);
    return r;
}
M4 trs(double tx, double ty, double tz, const std::array<double, 3>& deg) {
    // glTF axes; rotations x then y then z (degrees)
    const double rx = deg[0] * kPi / 180, ry = deg[1] * kPi / 180, rz = deg[2] * kPi / 180;
    const M4 X{1, 0, 0, 0, 0, std::cos(rx), std::sin(rx), 0, 0, -std::sin(rx), std::cos(rx), 0, 0, 0, 0, 1};
    const M4 Y{std::cos(ry), 0, -std::sin(ry), 0, 0, 1, 0, 0, std::sin(ry), 0, std::cos(ry), 0, 0, 0, 0, 1};
    const M4 Z{std::cos(rz), std::sin(rz), 0, 0, -std::sin(rz), std::cos(rz), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    M4 r = mul(Z, mul(Y, X));
    r[12] = tx, r[13] = ty, r[14] = tz;
    return r;
}
void apply(const M4& m, const float p[3], double o[3]) {
    for (int r = 0; r < 3; ++r) o[r] = m[std::size_t(r)] * p[0] + m[std::size_t(4 + r)] * p[1] + m[std::size_t(8 + r)] * p[2] + m[std::size_t(12 + r)];
}
} // namespace

bool hang(const Kit& kit, const pawn3d::Model& pawn, const Item& item0, const std::string& socket, pawn3d::Model& out, Built& b) {
    const auto sit = kit.sockets.find(socket);
    if (sit == kit.sockets.end()) return false;
    const Json& sj = sit->second;
    const int node = pawn.find(str(sj, "node", socket));
    if (node < 0) return false;
    Item item = item0;
    const M4 W = worldOf(pawn, node);
    double at[3] = {W[12], W[13], W[14]};
    if (str(sj, "fit") == "torso" && !item.parts.empty()) {
        // owner.measure: the shell's girth and height from the body mesh between two heights (shares of its top)
        // the outermost of the measured nodes (the body, the clothes on it): the shell goes over all of them
        std::vector<std::string> names = sj.contains("measure") && sj["measure"].is_array() ? strs(sj["measure"]) : std::vector<std::string>{str(sj, "measure", "body")};
        std::vector<std::array<double, 3>> pts;
        double top = -1e9, bot = 1e9;
        for (const auto& name : names) {
            const int nd = pawn.find(name);
            if (nd < 0 || pawn.nodes[std::size_t(nd)].mesh < 0) continue;
            const M4 BW = worldOf(pawn, nd);
            for (const auto& pr : pawn.meshes[std::size_t(pawn.nodes[std::size_t(nd)].mesh)])
                for (std::size_t v = 0; v + 2 < pr.pos.size(); v += 3) {
                    double w[3];
                    apply(BW, &pr.pos[v], w);
                    pts.push_back({w[0], w[1], w[2]});
                    top = std::max(top, w[1]), bot = std::min(bot, w[1]);
                }
        }
        if (!pts.empty()) {
            const double h0 = bot + (top - bot) * num(sj, "from", 0.45), h1 = bot + (top - bot) * num(sj, "to", 0.8);
            double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9;
            for (const auto& w : pts)
                if (w[1] >= h0 && w[1] <= h1) x0 = std::min(x0, w[0]), x1 = std::max(x1, w[0]), z0 = std::min(z0, w[2]), z1 = std::max(z1, w[2]);
            if (x0 < x1) {
                const double gap = num(sj, "gap", 0.012);
                const double rx = (x1 - x0) / 2 + gap, ry = (z1 - z0) / 2 + gap;
                Part& root = item.parts[0];
                root.size["rx"] = rx / 0.96, root.size["ry"] = ry / 0.96, root.size["height"] = h1 - h0;
                root.size["girth"] = kPi * (rx + ry);
                at[0] = (x0 + x1) / 2, at[1] = h0, at[2] = (z0 + z1) / 2;
            }
        }
    }
    out = pawn;
    const int base = int(pawn.materials.size());
    if (!build(kit, item, b, base)) return false;
    const std::array<double, 3> off = tri(sj.value("offset", Json()), {0, 0, 0});
    const std::array<double, 3> rot = tri(sj.value("rot", Json()), {0, 0, 0});
    // the item stands in the pawn's axes (not the hand's own turn), then hangs on the node to move with it
    const M4 placed = trs(at[0] + off[0], at[1] + off[1], at[2] + off[2], rot);
    const M4 local = mul(inverse(W), placed);
    pawn3d::Node n;
    n.name = "item_" + socket;
    for (int k = 0; k < 16; ++k) n.local[std::size_t(k)] = float(local[std::size_t(k)]);
    n.mesh = int(out.meshes.size());
    n.parent = node;
    out.meshes.push_back(b.model.meshes[0]);
    out.nodes.push_back(n);
    out.nodes[std::size_t(node)].kids.push_back(int(out.nodes.size()) - 1);
    for (const auto& s : b.model.materials) out.materials.push_back(s);
    // the slots' frames into the pawn's axes at rest (the shader reads world points)
    auto mv = [&](std::array<double, 3>& v, bool point) {
        const float g[3] = {float(v[0]), float(v[2]), float(-v[1])};   // z up -> glTF
        double w[3];
        if (point) apply(placed, g, w);
        else {
            M4 r = placed;
            r[12] = r[13] = r[14] = 0;
            apply(r, g, w);
        }
        v = {w[0], -w[2], w[1]};
    };
    for (Slot& s : b.slots) mv(s.f.o, true), mv(s.f.x, false), mv(s.f.y, false), mv(s.f.z, false);
    return true;
}

pawn3d::Image bakeOnPawn(const Kit& kit, const pawn3d::Model& pawn, const pawn3d::Pose& pose, const pawn3d::Camera& cam, const pawn3d::FaceKit* faces,
                         const Item& item, const std::string& socket) {
    pawn3d::Model m;
    Built b;
    if (!hang(kit, pawn, item, socket, m, b)) return pawn3d::bake(pawn, pose, cam, kit.style, faces);
    Shader sh;
    sh.slots = &b.slots, sh.base = int(pawn.materials.size()), sh.light = kit.style.light;
    return pawn3d::bake(m, pose, cam, kit.style, faces, &sh);
}

// ---- the cache and the thread --------------------------------------------------------------------------
std::shared_ptr<const Picture> Cache::get(std::uint64_t key) {
    std::lock_guard<std::mutex> l(mu_);
    const auto it = map_.find(key);
    if (it == map_.end()) {
        ++misses;
        return nullptr;
    }
    ++hits;
    order_.splice(order_.begin(), order_, it->second.second);
    return it->second.first;
}
void Cache::put(std::uint64_t key, std::shared_ptr<const Picture> pic) {
    std::lock_guard<std::mutex> l(mu_);
    if (auto it = map_.find(key); it != map_.end()) {
        it->second.first = std::move(pic);
        order_.splice(order_.begin(), order_, it->second.second);
        return;
    }
    order_.push_front(key);
    map_[key] = {std::move(pic), order_.begin()};
    while (map_.size() > cap_) {
        map_.erase(order_.back());
        order_.pop_back();
    }
}
std::size_t Cache::size() const {
    std::lock_guard<std::mutex> l(mu_);
    return map_.size();
}
void Cache::clear() {
    std::lock_guard<std::mutex> l(mu_);
    map_.clear(), order_.clear();
}

Baker::Baker(std::shared_ptr<const Kit> kit, std::size_t cap) : kit_(std::move(kit)), cache_(cap) { th_ = std::thread([this] { run(); }); }
Baker::~Baker() {
    {
        std::lock_guard<std::mutex> l(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (th_.joinable()) th_.join();
}
std::shared_ptr<const Picture> Baker::want(const Item& item, const View& v) {
    std::shared_ptr<const Kit> kit;
    {
        std::lock_guard<std::mutex> l(mu_);
        kit = kit_;
    }
    if (!kit) return nullptr;
    const std::uint64_t key = viewKey(*kit, item, v);
    if (auto p = cache_.get(key)) return p;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (pending_.count(key)) return nullptr;
        pending_[key] = true;
        q_.push_back({key, item, v});
    }
    cv_.notify_one();
    return nullptr;
}
void Baker::setKit(std::shared_ptr<const Kit> kit) {
    std::lock_guard<std::mutex> l(mu_);
    kit_ = std::move(kit);
}
bool Baker::idle() const {
    std::lock_guard<std::mutex> l(mu_);
    return q_.empty() && !busy_;
}
void Baker::run() {
    for (;;) {
        Job j;
        std::shared_ptr<const Kit> kit;
        {
            std::unique_lock<std::mutex> l(mu_);
            cv_.wait(l, [this] { return stop_ || !q_.empty(); });
            if (stop_) return;
            j = std::move(q_.front());
            q_.pop_front();
            busy_ = true;
            kit = kit_;
        }
        auto pic = std::make_shared<Picture>(kit ? bake(*kit, j.item, j.view) : Picture{});
        cache_.put(j.key, std::move(pic));
        {
            std::lock_guard<std::mutex> l(mu_);
            pending_.erase(j.key);
            busy_ = false;
        }
    }
}

} // namespace lr::craft3d
