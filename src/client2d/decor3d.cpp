// LR-265: procedural nature in the game (see decor3d.hpp). A port of tools/content_gen/proc3d/decor.py.
#include "client2d/decor3d.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace lr::decor3d {
namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- small maths (z up while building: x east, y north, z up) ------------------------------------
struct V3 {
    double x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) {
    const double l = len(a);
    return l > 1e-12 ? a * (1.0 / l) : V3{0, 0, 1};
}
V3 lerp(V3 a, V3 b, double t) { return a + (b - a) * t; }

// deterministic random numbers (splitmix64)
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
    int i(int a, int b) { return a + int(next() % std::uint64_t(std::max(1, b - a + 1))); }
    double gauss() {
        const double a = std::max(1e-12, u()), b = u();
        return std::sqrt(-2 * std::log(a)) * std::cos(2 * kPi * b);
    }
};

// ---- noise ---------------------------------------------------------------------------------------
std::uint32_t hash3(int x, int y, int z, std::uint32_t seed) {
    std::uint32_t h = seed ^ 0x27d4eb2du;
    h ^= std::uint32_t(x) * 0x8da6b343u, h = (h << 13) | (h >> 19);
    h ^= std::uint32_t(y) * 0xd8163841u, h = (h << 13) | (h >> 19);
    h ^= std::uint32_t(z) * 0xcb1ab31fu;
    h ^= h >> 16, h *= 0x7feb352du, h ^= h >> 15, h *= 0x846ca68bu, h ^= h >> 16;
    return h;
}
double rnd01(int x, int y, int z, std::uint32_t seed) { return double(hash3(x, y, z, seed) & 0xffffff) / double(0x1000000); }
double smooth(double t) { return t * t * (3 - 2 * t); }
double value(V3 p, std::uint32_t seed) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    const double fx = smooth(p.x - x), fy = smooth(p.y - y), fz = smooth(p.z - z);
    double c[2][2][2];
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b)
            for (int d = 0; d < 2; ++d) c[a][b][d] = rnd01(x + a, y + b, z + d, seed);
    auto l = [](double a, double b, double t) { return a + (b - a) * t; };
    return l(l(l(c[0][0][0], c[1][0][0], fx), l(c[0][1][0], c[1][1][0], fx), fy), l(l(c[0][0][1], c[1][0][1], fx), l(c[0][1][1], c[1][1][1], fx), fy), fz);
}
// two octaves, 0..1 around 0.5 (as Blender's noise with little detail)
double fbm(V3 p, std::uint32_t seed) { return 0.68 * value(p, seed) + 0.32 * value(p * 2.03 + V3{17.1, 3.7, 9.3}, seed + 1); }
// distance to the nearest feature point of a cell grid (voronoi F1), 0..~1
double voronoi(V3 p, std::uint32_t seed) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    double best = 9;
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
            for (int c = -1; c <= 1; ++c) {
                const int cx = x + a, cy = y + b, cz = z + c;
                const V3 f{cx + rnd01(cx, cy, cz, seed), cy + rnd01(cx, cy, cz, seed + 7), cz + rnd01(cx, cy, cz, seed + 13)};
                best = std::min(best, len(f - p));
            }
    return best;
}

// ---- mesh building -------------------------------------------------------------------------------
struct Mesh {
    std::vector<V3> v;
    std::vector<std::array<std::uint32_t, 3>> t;
};
Mesh icosphere(int sub) {
    Mesh m;
    const double g = (1 + std::sqrt(5.0)) / 2;
    m.v = {{-1, g, 0}, {1, g, 0}, {-1, -g, 0}, {1, -g, 0}, {0, -1, g}, {0, 1, g}, {0, -1, -g}, {0, 1, -g}, {g, 0, -1}, {g, 0, 1}, {-g, 0, -1}, {-g, 0, 1}};
    for (V3& p : m.v) p = norm(p);
    m.t = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
           {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (int s = 0; s < sub; ++s) {
        std::unordered_map<std::uint64_t, std::uint32_t> mid;
        auto midOf = [&](std::uint32_t a, std::uint32_t b) {
            const std::uint64_t k = a < b ? (std::uint64_t(a) << 32) | b : (std::uint64_t(b) << 32) | a;
            if (auto it = mid.find(k); it != mid.end()) return it->second;
            m.v.push_back(norm((m.v[a] + m.v[b]) * 0.5));
            return mid[k] = std::uint32_t(m.v.size() - 1);
        };
        std::vector<std::array<std::uint32_t, 3>> nt;
        nt.reserve(m.t.size() * 4);
        for (const auto& tr : m.t) {
            const std::uint32_t a = midOf(tr[0], tr[1]), b = midOf(tr[1], tr[2]), c = midOf(tr[2], tr[0]);
            nt.push_back({tr[0], a, c}), nt.push_back({tr[1], b, a}), nt.push_back({tr[2], c, b}), nt.push_back({a, b, c});
        }
        m.t = std::move(nt);
    }
    return m;
}

// the parts of one model by material, in z-up metres
struct Builder {
    std::vector<pawn3d::Prim> prims;   // one per material slot
    std::vector<const Material*> mats;
    std::map<std::string, int> slot;
    const Kit* kit = nullptr;
    int mat(const std::string& name) {
        if (auto it = slot.find(name); it != slot.end()) return it->second;
        const auto m = kit->materials.find(name);
        static const Material none{{0xff808080u}, {}, "", 4, 1.8, 0.55, 0, {1, 1, 1}, 0};
        mats.push_back(m != kit->materials.end() ? &m->second : &none);
        prims.emplace_back();
        prims.back().material = int(prims.size() - 1);
        return slot[name] = int(prims.size() - 1);
    }
    // z-up -> glTF (x, z, -y)
    static void put(std::vector<float>& a, V3 p) { a.push_back(float(p.x)), a.push_back(float(p.z)), a.push_back(float(-p.y)); }
    void flat(int s, const Mesh& m) {
        pawn3d::Prim& pr = prims[std::size_t(s)];
        for (const auto& tr : m.t) {
            const V3 a = m.v[tr[0]], b = m.v[tr[1]], c = m.v[tr[2]];
            const V3 n = cross(b - a, c - a);
            if (len(n) < 1e-10) continue;
            const V3 nn = norm(n);
            const std::uint32_t base = std::uint32_t(pr.pos.size() / 3);
            for (const V3& p : {a, b, c}) put(pr.pos, p), put(pr.nrm, nn);
            pr.idx.push_back(base), pr.idx.push_back(base + 1), pr.idx.push_back(base + 2);
        }
    }
    void smooth(int s, const Mesh& m) {
        pawn3d::Prim& pr = prims[std::size_t(s)];
        std::vector<V3> nn(m.v.size());
        for (const auto& tr : m.t) {
            const V3 n = cross(m.v[tr[1]] - m.v[tr[0]], m.v[tr[2]] - m.v[tr[0]]);
            for (int k = 0; k < 3; ++k) nn[tr[std::size_t(k)]] = nn[tr[std::size_t(k)]] + n;
        }
        const std::uint32_t base = std::uint32_t(pr.pos.size() / 3);
        for (std::size_t i = 0; i < m.v.size(); ++i) put(pr.pos, m.v[i]), put(pr.nrm, norm(nn[i]));
        for (const auto& tr : m.t) pr.idx.push_back(base + tr[0]), pr.idx.push_back(base + tr[1]), pr.idx.push_back(base + tr[2]);
    }
};

double num(const Json& j, const char* k, double d) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; }
// a number or a [lo, hi] range drawn from rng
double range(const Json& j, const char* k, double d, Rng& r) {
    if (!j.contains(k)) return d;
    const Json& v = j[k];
    if (v.is_number()) return v.get<double>();
    if (v.is_array() && v.size() == 2 && v[0].is_number() && v[1].is_number()) return r.u(v[0].get<double>(), v[1].get<double>());
    return d;
}
std::string str(const Json& j, const char* k, const std::string& d) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : d; }

// ---- shapes --------------------------------------------------------------------------------------
// a split stone: an ellipsoid whose points outside random planes are pressed onto them (flat faces)
Mesh rockMesh(V3 size, double sharp, int cuts, double sink, Rng& r) {
    Mesh m = icosphere(3);
    for (V3& p : m.v) p = {p.x * size.x, p.y * size.y, p.z * size.z};
    struct Plane { V3 n; double d; };
    std::vector<Plane> planes;
    for (int i = 0; i < cuts; ++i) {
        const V3 n = norm({r.gauss(), r.gauss(), r.gauss() * 0.8 + 0.25});
        const double ext = std::abs(n.x) * size.x + std::abs(n.y) * size.y + std::abs(n.z) * size.z;
        planes.push_back({n, ext * (1 - sharp * r.u(0.35, 1.0))});
    }
    for (int pass = 0; pass < 2; ++pass)
        for (V3& p : m.v)
            for (const Plane& pl : planes) {
                const double t = dot(p, pl.n);
                if (t > pl.d) p = p - pl.n * (t - pl.d);
            }
    const double s = std::max({size.x, size.y, size.z}), k = 0.035 * s;
    for (V3& p : m.v) p = p + V3{r.u(-k, k), r.u(-k, k), r.u(-k, k) * 0.5};
    double z0 = 1e9, z1 = -1e9;
    for (const V3& p : m.v) z0 = std::min(z0, p.z), z1 = std::max(z1, p.z);
    const double cut = z0 + (z1 - z0) * sink;
    for (V3& p : m.v) p.z = std::max(p.z, cut) - cut;
    return m;
}

// a leafy mass: lobes, tufts and leaf bumps pushed out along the normal
Mesh clumpMesh(V3 c, double rad, double squash, V3 stretch, double yaw, double lumps, int sub, std::uint32_t seed) {
    Mesh m = icosphere(sub);
    const double cy = std::cos(yaw), sy = std::sin(yaw);
    for (V3& p : m.v) {
        const V3 n = p;
        const V3 q = n * rad;
        double d = (fbm(q * (1.0 / (0.55 * rad)), seed) - 0.5) * 2 * lumps * rad * 2.0;
        d += (fbm(q * (1.0 / (0.2 * rad)), seed + 5) - 0.5) * 2 * 0.12 * rad;
        d += (0.5 - voronoi(q * (1.0 / (0.12 * rad)), seed + 9)) * 0.16 * rad;
        V3 v = n * (rad + d);
        v = {v.x * stretch.x, v.y * stretch.y, v.z * squash * stretch.z};
        p = c + V3{v.x * cy - v.y * sy, v.x * sy + v.y * cy, v.z};
    }
    return m;
}

// a tube through points with a radius per point (trunks, limbs, twigs)
Mesh tubeMesh(const std::vector<V3>& pts, double rad, const std::vector<double>& taper, int seg = 8) {
    Mesh m;
    const std::size_t n = pts.size();
    if (n < 2) return m;
    V3 up{0, 0, 1};
    for (std::size_t i = 0; i < n; ++i) {
        const V3 d = norm(i + 1 < n ? pts[i + 1] - pts[i] : pts[i] - pts[i - 1]);
        V3 a = cross(d, std::abs(d.z) > 0.9 ? V3{1, 0, 0} : up);
        a = norm(a);
        const V3 b = norm(cross(d, a));
        const double r = rad * (i < taper.size() ? taper[i] : 1.0);
        for (int k = 0; k < seg; ++k) {
            const double t = 2 * kPi * k / seg;
            m.v.push_back(pts[i] + (a * std::cos(t) + b * std::sin(t)) * r);
        }
    }
    for (std::size_t i = 0; i + 1 < n; ++i)
        for (int k = 0; k < seg; ++k) {
            const std::uint32_t a = std::uint32_t(i * seg + k), b = std::uint32_t(i * seg + (k + 1) % seg);
            const std::uint32_t c = a + std::uint32_t(seg), d = b + std::uint32_t(seg);
            m.t.push_back({a, b, d}), m.t.push_back({a, d, c});
        }
    // close the top end (a cut branch's end shows)
    const std::uint32_t top = std::uint32_t(m.v.size());
    m.v.push_back(pts.back());
    for (int k = 0; k < seg; ++k) m.t.push_back({std::uint32_t((n - 1) * seg + k), std::uint32_t((n - 1) * seg + (k + 1) % seg), top});
    return m;
}

void crown(Builder& B, int s, V3 c, double R, Rng& r, int n, double sq0, double sq1, double sz0, double sz1, V3 spread, bool fringe, std::uint32_t seed) {
    for (int k = 0; k < n; ++k) {
        V3 u{r.u(-1, 1), r.u(-1, 1), r.u(-0.6, 1)};
        if (len(u) > 1) u = norm(u);
        const V3 off{u.x * spread.x * R, u.y * spread.y * R, u.z * spread.z * R};
        const double rr = R * r.u(sz0, sz1) * (1.15 - 0.3 * len(u));
        B.smooth(s, clumpMesh(c + off, rr, r.u(sq0, sq1), {r.u(0.85, 1.25), r.u(0.85, 1.2), 1}, r.u(0, 2 * kPi), r.u(0.12, 0.2), 2, seed + std::uint32_t(k) * 31));
    }
    if (fringe)
        for (int k = 0; k < std::max(2, n / 2); ++k) {
            const double a = r.u(0, 2 * kPi);
            const V3 p = c + V3{std::cos(a) * R * 0.85, std::sin(a) * R * 0.8, -R * r.u(0.2, 0.45)};
            B.smooth(s, clumpMesh(p, R * r.u(0.18, 0.3), r.u(0.6, 0.9), {1, 1, 1}, a, 0.2, 2, seed + 900 + std::uint32_t(k)));
        }
}

// a crown as one mass: a core and round lobes spread evenly over the ellipsoid's shell (Fibonacci)
void shellCrown(Builder& B, int s, V3 c, V3 R, Rng& r, int n, double rr0, double rr1, double zcut, double lumps, double fill, double sq0, double sq1,
                std::uint32_t seed) {
    const double mr = std::min({R.x, R.y, R.z});
    Mesh core = icosphere(3);
    for (V3& p : core.v) {
        const double d = (fbm(p * 2.0, seed) - 0.5) * 0.12;
        p = c + V3{p.x * R.x * fill * (1 + d), p.y * R.y * fill * (1 + d), p.z * R.z * fill * (1 + d)};
    }
    B.smooth(s, core);
    const double ga = kPi * (3 - std::sqrt(5.0));
    for (int i = 0; i < n; ++i) {
        const double z = 1 - 2 * (i + 0.5) / n;
        if (z < zcut) continue;
        const double rad = std::sqrt(std::max(0.0, 1 - z * z)), th = ga * i + r.u(-0.15, 0.15);
        const V3 p{std::cos(th) * rad, std::sin(th) * rad, z};
        const V3 pos = c + V3{p.x * R.x, p.y * R.y, p.z * R.z} * r.u(0.8, 0.9);
        B.smooth(s, clumpMesh(pos, mr * r.u(rr0, rr1), r.u(sq0, sq1), {r.u(0.95, 1.12), r.u(0.95, 1.12), 1}, r.u(0, 2 * kPi), lumps, 2,
                              seed + 100 + std::uint32_t(i) * 7));
    }
}

std::vector<V3> trunkPath(V3 base, V3 top, double bx, double by) {
    std::vector<V3> pts;
    for (int k = 0; k < 6; ++k) {
        const double t = k / 5.0;
        pts.push_back(lerp(base, top, t) + V3{std::sin(t * 3.1) * bx, std::sin(t * 2.3) * by, 0});
    }
    return pts;
}

// ---- kinds ---------------------------------------------------------------------------------------
void buildRock(Builder& B, const Json& p, Rng& r) {
    const int s = B.mat(str(p, "material", "stone"));
    V3 size{1, 1, 1};
    if (p.contains("size") && p["size"].is_array() && p["size"].size() == 3) {
        double* d[3] = {&size.x, &size.y, &size.z};
        for (int k = 0; k < 3; ++k) {
            const Json& v = p["size"][std::size_t(k)];
            *d[k] = v.is_array() && v.size() == 2 ? r.u(v[0].get<double>(), v[1].get<double>()) : v.is_number() ? v.get<double>() : 1.0;
        }
    }
    const double sharp = range(p, "sharp", 0.3, r), sink = range(p, "sink", 0.2, r);
    const int cuts = int(std::lround(range(p, "cuts", 9, r)));
    B.flat(s, rockMesh(size, sharp, cuts, sink, r));
    const int extra = int(std::lround(range(p, "extra", 0, r)));   // small stones lying by it
    for (int i = 0; i < extra; ++i) {
        const double a = r.u(0, 2 * kPi), k = r.u(0.22, 0.36);
        Mesh e = rockMesh({size.x * k, size.y * k * 0.9, size.z * k * 0.75}, sharp, r.i(6, 9), 0.2, r);
        const V3 off{std::cos(a) * size.x * 0.95, std::sin(a) * size.y * 0.95, 0};
        for (V3& v : e.v) v = v + off;
        B.flat(s, e);
    }
}

void buildScatter(Builder& B, const Json& p, Rng& r) {
    const int s = B.mat(str(p, "material", "stone"));
    const int n = int(std::lround(range(p, "count", 10, r)));
    const double R = num(p, "radius", 0.5), sharp = num(p, "sharp", 0.3);
    double lo = 0.05, hi = 0.13;
    if (p.contains("piece") && p["piece"].is_array() && p["piece"].size() == 2) lo = p["piece"][0].get<double>(), hi = p["piece"][1].get<double>();
    for (int i = 0; i < n; ++i) {
        const double sz = r.u(lo, hi), a = r.u(0, 2 * kPi), d = std::pow(r.u(), 0.8) * R;
        Mesh e = rockMesh({sz * r.u(1.0, 1.5), sz, sz * r.u(0.6, 0.9)}, sharp, r.i(6, 9), 0.25, r);
        const double yaw = r.u(0, 2 * kPi), c = std::cos(yaw), sn = std::sin(yaw);
        const V3 off{std::cos(a) * d, std::sin(a) * d * 0.8, 0};
        for (V3& v : e.v) v = V3{v.x * c - v.y * sn, v.x * sn + v.y * c, v.z} + off;
        B.flat(s, e);
    }
}

void buildBush(Builder& B, const Json& p, Rng& r, std::uint32_t seed) {
    const double size = range(p, "size", 1.0, r);
    const int bark = B.mat(str(p, "bark", "bark")), leaf = B.mat(str(p, "material", "leaf"));
    for (int i = 0; i < 3; ++i) {
        const double a = r.u(0, 2 * kPi);
        B.smooth(bark, tubeMesh({{0, 0, 0}, {std::cos(a) * 0.15 * size, std::sin(a) * 0.15 * size, 0.35 * size}}, 0.025 * size, {1, 0.5}, 6));
    }
    crown(B, leaf, {0, 0, 0.38 * size}, 0.5 * size, r, int(std::lround(range(p, "lobes", 8, r))), 0.6, 0.95, 0.32, 0.6, {0.8, 0.75, 0.45}, true, seed);
    if (p.contains("berries")) {
        const int berry = B.mat(str(p, "berry", "berry"));
        const int nb = int(std::lround(range(p, "berries", 18, r)));
        for (int i = 0; i < nb; ++i) {
            const double a = r.u(0, 2 * kPi), u = r.u(0.2, 1.0);
            const V3 c{std::cos(a) * 0.45 * u * size, (std::sin(a) * 0.4 * u - 0.05) * size, (0.25 + 0.45 * std::sqrt(std::max(0.0, 1 - u * u)) + 0.05) * size};
            Mesh b = icosphere(1);
            for (V3& v : b.v) v = c + v * (0.03 * size);
            B.smooth(berry, b);
        }
    }
}

void buildTree(Builder& B, const Json& p, Rng& r, std::uint32_t seed) {
    const std::string form = str(p, "form", "oak");
    const double k = range(p, "size", 1.0, r);   // the tree's own size
    const int bark = B.mat(str(p, "bark", "bark")), leaf = B.mat(str(p, "material", "leaf"));
    auto sc = [&](V3 v) { return v * k; };
    if (form == "cypress") {
        B.smooth(bark, tubeMesh({{0, 0, 0}, sc({0, 0, 1.0})}, 0.14 * k, {1.2, 1}));
        const double zs[6][2] = {{1.4, 0.55}, {2.3, 0.62}, {3.2, 0.58}, {4.1, 0.48}, {4.9, 0.34}, {5.6, 0.2}};
        for (int i = 0; i < 6; ++i)
            shellCrown(B, leaf, sc({0, 0, zs[i][0]}), sc({zs[i][1], zs[i][1] * 0.92, 0.62}), r, 18, 0.42, 0.6, -0.6, 0.07, 0.85, 1.0, 1.25, seed + std::uint32_t(i) * 1000);
        return;
    }
    if (form == "spruce") {
        B.smooth(bark, tubeMesh({{0, 0, 0}, sc({0, 0, 5.8})}, 0.18 * k, {1, 0.2}));
        for (int i = 0; i < 6; ++i) {
            const double t = i / 5.0, z = 1.2 + t * 4.0, rr = 1.6 * std::pow(1 - t, 0.95) + 0.25;
            const int n = std::max(5, int(14 * (1 - t)) + 5);
            for (int j = 0; j < n; ++j) {
                const double a = j * 2 * kPi / n + i * 0.5;
                B.smooth(leaf, clumpMesh(sc({std::cos(a) * rr * 0.8, std::sin(a) * rr * 0.8, z - 0.15 * rr}), 0.42 * (0.6 + 0.6 * (1 - t)) * k, 0.7, {1.25, 1, 1}, a, 0.07, 2,
                                         seed + std::uint32_t(i * 50 + j)));
            }
            Mesh cone = tubeMesh({sc({0, 0, z - 0.3 * rr}), sc({0, 0, z + 0.9})}, rr * 0.85 * k, {1, 0.12}, 14);
            B.smooth(leaf, cone);
        }
        return;
    }
    if (form == "pine") {   // the stone pine: a tall bent bare trunk and a flat umbrella
        const auto pts = trunkPath({0, 0, 0}, sc({0.6, 0.2, 4.4}), 0.35 * k, 0.15 * k);
        B.smooth(bark, tubeMesh(pts, 0.24 * k, {1.2, 1, 0.9, 0.8, 0.7, 0.6}));
        const V3 top = pts.back();
        for (int j = 0; j < 4; ++j) {
            const double a = j * kPi / 2 + 0.5;
            B.smooth(bark, tubeMesh({top + sc({0, 0, -0.4}), top + sc({std::cos(a) * 1.3, std::sin(a) * 1.1, 0.35})}, 0.09 * k, {1, 0.5}));
        }
        shellCrown(B, leaf, top + sc({0, 0, 0.75}), sc({2.4, 2.1, 0.75}), r, 46, 0.55, 0.8, -0.35, 0.07, 0.85, 0.75, 0.95, seed);
        return;
    }
    if (form == "olive") {   // a gnarled short trunk parting into leaders under two or three silver clouds
        const auto pts = trunkPath({0, 0, 0}, sc({0.15, 0, 1.1}), 0.25 * k, 0.18 * k);
        B.smooth(bark, tubeMesh(pts, 0.3 * k, {1.4, 1.1, 1, 0.95, 0.9, 0.85}));
        const V3 top = pts.back();
        const int nm = r.i(2, 3);
        static const double M[3][6] = {{-0.9, 0.1, 2.5, 1.25, 1.1, 0.8}, {0.9, 0.2, 2.8, 1.3, 1.15, 0.85}, {0.0, 0.5, 3.3, 1.1, 1.0, 0.7}};
        for (int j = 0; j < nm; ++j) {
            const V3 cp = sc({M[j][0] + r.u(-0.2, 0.2), M[j][1] + r.u(-0.2, 0.2), M[j][2] + r.u(-0.2, 0.2)});
            B.smooth(bark, tubeMesh({top, lerp(top, cp, 0.5) + sc({0, 0, 0.2}), cp - sc({0, 0, 0.4})}, 0.14 * k, {1, 0.8, 0.5}));
            shellCrown(B, leaf, cp, sc({M[j][3], M[j][4], M[j][5]}), r, 20, 0.38, 0.75, -0.5, 0.07, 0.8, 0.75, 0.9, seed + std::uint32_t(j) * 777);
        }
        return;
    }
    // oak (and any broadleaf): a straight trunk, root flare, limbs into one big rounded crown
    const auto pts = trunkPath({0, 0, 0}, sc({0.1, 0.05, 2.6}), 0.1 * k, 0.06 * k);
    B.smooth(bark, tubeMesh(pts, 0.3 * k, {1.35, 1.05, 1, 0.95, 0.9, 0.85}));
    for (int i = 0; i < 4; ++i) {
        const double a = i * kPi / 2 + 0.4;
        B.smooth(bark, tubeMesh({sc({std::cos(a) * 0.12, std::sin(a) * 0.12, 0.4}), sc({std::cos(a) * 0.45, std::sin(a) * 0.45, 0.0})}, 0.14 * k, {1, 0.4}));
    }
    const V3 top = pts.back();
    for (int j = 0; j < 4; ++j) {
        const double a = j * kPi / 2 + 0.3;
        B.smooth(bark, tubeMesh({top - sc({0, 0, 0.5}), top + sc({std::cos(a) * 1.0, std::sin(a) * 0.9, 0.9})}, 0.13 * k, {1, 0.5}));
    }
    const double cw = range(p, "crown", 1.0, r);   // a wider or narrower crown
    shellCrown(B, leaf, top + sc({0, 0, 1.55}), sc({2.0 * cw, 1.85 * cw, 1.65}), r, 42, 0.5, 0.72, -0.55, 0.07, 0.76, 0.8, 1.0, seed);
}

// ---- the materials per pixel ---------------------------------------------------------------------
// ---- LR-335: vessels (raft, boat, ship) -------------------------------------------------------------
// a box from its centre, half sizes and a yaw about z
Mesh boxMesh(V3 c, V3 h, double yaw = 0) {
    Mesh m;
    const double cy = std::cos(yaw), sy = std::sin(yaw);
    for (int i = 0; i < 8; ++i) {
        const V3 q{(i & 1 ? 1 : -1) * h.x, (i & 2 ? 1 : -1) * h.y, (i & 4 ? 1 : -1) * h.z};
        m.v.push_back(c + V3{q.x * cy - q.y * sy, q.x * sy + q.y * cy, q.z});
    }
    m.t = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4}, {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
    return m;
}

// a hull along x: sections across it (a round-bottomed U), the sheer rising to the ends; `inner` the inside
// (the planking seen over the gunwale). Length L, beam B, depth D, sheer S (how far the ends rise).
void hullMesh(double L, double Bm, double D, double S, double fill, Mesh& outer, Mesh& inner) {
    const int nx = 18, nk = 9;
    auto sec = [&](int i, int k, bool in) {
        const double t = double(i) / nx, u = double(k) / (nk - 1);   // u: 0 one gunwale .. 1 the other
        const double xs = (t - 0.5) * L;
        const double w = 0.5 * Bm * std::pow(std::max(0.0, std::sin(kPi * t)), fill) * (in ? 0.88 : 1.0);
        const double ang = kPi * u;                                      // 0..pi round the bottom
        const double top = D + S * std::pow(2 * std::abs(t - 0.5), 2.2);
        const double bottom = in ? D * 0.18 : 0.0;
        const double y = -std::cos(ang) * w;
        const double z = top - (top - bottom) * std::pow(std::sin(ang), 0.7) * std::min(1.0, 0.25 + 4 * w / std::max(1e-6, Bm));
        return V3{xs, y, z};
    };
    for (Mesh* m : {&outer, &inner}) {
        const bool in = m == &inner;
        for (int i = 0; i <= nx; ++i)
            for (int k = 0; k < nk; ++k) m->v.push_back(sec(i, k, in));
        for (int i = 0; i < nx; ++i)
            for (int k = 0; k + 1 < nk; ++k) {
                const std::uint32_t a = std::uint32_t(i * nk + k), b = a + 1, c = a + nk, d = c + 1;
                if (in) m->t.push_back({a, d, b}), m->t.push_back({a, c, d});
                else m->t.push_back({a, b, d}), m->t.push_back({a, d, c});
            }
    }
}

void buildVessel(Builder& B, const Json& p, Rng& r) {
    const std::string form = str(p, "form", "boat");
    const double k = range(p, "size", 1.0, r);
    const int wood = B.mat(str(p, "material", "hull_wood")), dark = B.mat(str(p, "trim", "hull_dark"));
    if (form == "raft") {
        // logs side by side, two cross logs and lashings over them
        const int n = int(std::lround(range(p, "logs", 6, r)));
        const double L = range(p, "length", 3.2, r) * k, rad = 0.13 * k;
        const int bark = B.mat(str(p, "bark", "bark"));
        for (int i = 0; i < n; ++i) {
            const double y = (i - (n - 1) / 2.0) * rad * 2.02, l = L * r.u(0.9, 1.05), dx = r.u(-0.08, 0.08) * k;
            B.smooth(bark, tubeMesh({{-l / 2 + dx, y, rad}, {l / 2 + dx, y, rad}}, rad, {1, r.u(0.85, 1.0)}, 8));
        }
        const double half = n * rad;
        for (double x : {-0.3 * L, 0.3 * L}) {
            B.smooth(wood, tubeMesh({{x, -half - 0.05, 2.6 * rad}, {x, half + 0.05, 2.6 * rad}}, rad * 0.55, {1, 1}, 6));
            for (int i = 0; i < n; i += 2)
                B.flat(dark, boxMesh({x, (i - (n - 1) / 2.0) * rad * 2.02, 2.3 * rad}, {0.04 * k, 0.05 * k, rad * 0.9}));
        }
        if (num(p, "pole", 1) > 0)   // a pole lying across
            B.smooth(wood, tubeMesh({{-0.45 * L, -half * 0.4, 3.4 * rad}, {0.5 * L, half * 0.6, 3.3 * rad}}, 0.025 * k, {1, 1}, 5));
        return;
    }
    const bool ship = form == "ship";
    const double L = range(p, "length", ship ? 12.0 : 4.2, r) * k, Bm = range(p, "beam", ship ? 3.0 : 1.2, r) * k;
    const double D = range(p, "depth", ship ? 1.5 : 0.5, r) * k, S = range(p, "sheer", ship ? 1.2 : 0.3, r) * k;
    Mesh outer, inner;
    hullMesh(L, Bm, D, S, num(p, "fill", ship ? 0.45 : 0.55), outer, inner);
    B.smooth(wood, outer);
    B.smooth(dark, inner);
    // the gunwale's rail
    std::vector<V3> railL, railR;
    for (int i = 1; i < 18; ++i) {
        const double t = i / 18.0, w = 0.5 * Bm * std::pow(std::sin(kPi * t), num(p, "fill", ship ? 0.45 : 0.55));
        const double z = D + S * std::pow(2 * std::abs(t - 0.5), 2.2);
        railL.push_back({(t - 0.5) * L, w, z}), railR.push_back({(t - 0.5) * L, -w, z});
    }
    B.smooth(dark, tubeMesh(railL, 0.035 * k * (ship ? 2 : 1), {}, 5));
    B.smooth(dark, tubeMesh(railR, 0.035 * k * (ship ? 2 : 1), {}, 5));
    if (!ship) {
        for (double x : {-0.15 * L, 0.18 * L})   // thwarts
            B.flat(wood, boxMesh({x, 0, D * 0.75}, {0.1 * k, 0.5 * Bm * 0.85, 0.025 * k}));
        for (int s : {-1, 1})                     // the oars shipped along the sides
            B.smooth(dark, tubeMesh({{-0.4 * L, s * 0.32 * Bm, D * 0.95}, {0.35 * L, s * 0.36 * Bm, D * 0.98}}, 0.025 * k, {1, 1}, 5));
        return;
    }
    // a ship: a deck, a stem post curling up, a mast with a yard and a square sail, oars along her side
    B.flat(wood, boxMesh({0, 0, D * 0.85}, {0.38 * L, 0.5 * Bm * 0.82, 0.04 * k}));
    std::vector<V3> stem;
    for (int i = 0; i <= 8; ++i) {
        const double a = i / 8.0 * kPi * 0.9;
        stem.push_back({0.5 * L + 0.35 * k * std::sin(a), 0, D + S + 0.6 * k * (1 - std::cos(a))});
    }
    B.smooth(dark, tubeMesh(stem, 0.09 * k, {}, 6));
    const double mastH = range(p, "mast", 7.0, r) * k;
    B.smooth(dark, tubeMesh({{0.05 * L, 0, D * 0.8}, {0.05 * L, 0, D + mastH}}, 0.1 * k, {1, 0.7}, 8));
    const double yard = 0.45 * Bm + 1.6 * k, sailTop = D + mastH * 0.92, sailLow = D + mastH * 0.3;
    B.smooth(dark, tubeMesh({{0.05 * L + 0.15 * k, -yard, sailTop}, {0.05 * L + 0.15 * k, yard, sailTop}}, 0.06 * k, {}, 6));
    Mesh sail;
    const int sw = 8, sh = 6;
    for (int j = 0; j <= sh; ++j)
        for (int i = 0; i <= sw; ++i) {
            const double u = double(i) / sw, v = double(j) / sh;
            const double belly = 0.6 * k * std::sin(kPi * u) * std::sin(kPi * (0.15 + 0.85 * v));
            sail.v.push_back({0.05 * L + 0.2 * k + belly, -yard + 2 * yard * u, sailTop - (sailTop - sailLow) * v});
        }
    for (int j = 0; j < sh; ++j)
        for (int i = 0; i < sw; ++i) {
            const std::uint32_t a = std::uint32_t(j * (sw + 1) + i), b = a + 1, c = a + std::uint32_t(sw + 1), d = c + 1;
            sail.t.push_back({a, c, d}), sail.t.push_back({a, d, b});
            sail.t.push_back({a, d, c}), sail.t.push_back({a, b, d});   // both faces show
        }
    B.smooth(B.mat(str(p, "sail", "sail")), sail);
    const int oars = int(std::lround(range(p, "oars", 6, r)));
    for (int s : {-1, 1})
        for (int i = 0; i < oars; ++i) {
            const double x = (-0.3 + 0.6 * i / std::max(1, oars - 1)) * L;
            const double w = 0.5 * Bm * std::pow(std::sin(kPi * (x / L + 0.5)), 0.45);
            B.smooth(dark, tubeMesh({{x, s * (w - 0.1 * k), D + 0.05 * k}, {x - 0.4 * k, s * (w + 1.9 * k), 0.05 * k}}, 0.035 * k, {1, 1}, 4));
        }
    // round shields along the rail
    const int sm = B.mat(str(p, "shield", "shield"));
    for (int s : {-1, 1})
        for (int i = 0; i < oars; ++i) {
            const double x = (-0.27 + 0.6 * i / std::max(1, oars - 1)) * L;
            const double w = 0.5 * Bm * std::pow(std::sin(kPi * (x / L + 0.5)), 0.45);
            Mesh d = icosphere(1);
            for (V3& v : d.v) v = V3{x, s * (w + 0.04 * k), D + 0.12 * k} + V3{v.x * 0.32 * k, v.y * 0.05 * k, v.z * 0.32 * k};
            B.smooth(sm, d);
        }
}

struct MatShader : pawn3d::Shader {
    const std::vector<const Material*>* mats = nullptr;
    V3 off;   // the instance's own shift of the patterns
    const Kit* snowKit = nullptr;   // set: the snowy picture
    Rgba colour(int material, const float p[3], const float n[3]) const override {
        const Material& m = *(*mats)[std::size_t(std::clamp(material, 0, int(mats->size()) - 1))];
        if (m.tones.empty()) return 0xff808080u;
        const V3 q = V3{p[0], -double(p[2]), p[1]} + off;   // glTF -> z up
        const double nl = std::sqrt(double(n[0]) * n[0] + double(n[1]) * n[1] + double(n[2]) * n[2]);
        const double nz = nl > 1e-9 ? n[1] / nl : 1.0;
        const std::uint32_t sd = std::uint32_t(m.seed * 1000.0) + 11u;
        const V3 sp{q.x * m.stretch[0] * m.scale, q.y * m.stretch[1] * m.scale, q.z * m.stretch[2] * m.scale};
        double v = fbm(sp, sd);
        if (m.cells > 0) v = v * 0.4 + (1 - 1.25 * voronoi(q * m.cells, sd + 3)) * 0.62;
        const double t = std::clamp((v - 0.5) * m.contrast + 0.5, 0.0, 0.9999);
        if (snowKit && !snowKit->snow.empty()) {
            const double n3 = fbm(q * 5.0, sd + 57);
            if (nz + (n3 - 0.5) * 0.9 > snowKit->snowThr) {
                const double u = (nz - snowKit->snowThr) / std::max(0.05, 1.0 - snowKit->snowThr) + (n3 - 0.5) * 0.4;
                return snowKit->snow[std::size_t(std::clamp(u, 0.0, 0.9999) * double(snowKit->snow.size()))];
            }
        }
        if (m.altKind == "up" && !m.alt.empty()) {
            const double n2 = fbm(q * (m.scale * 1.3), sd + 31);
            if (nz + (n2 - 0.5) * 1.2 > m.thr) return m.alt[std::size_t(t * double(m.alt.size()))];
        }
        return m.tones[std::size_t(t * double(m.tones.size()))];
    }
};

Rgba hex(const std::string& s) {
    std::string h = s;
    if (!h.empty() && h[0] == '#') h = h.substr(1);
    if (h.size() != 6) return 0xff808080u;
    return 0xff000000u | std::uint32_t(std::stoul(h, nullptr, 16));
}
std::vector<Rgba> hexes(const Json& j) {
    std::vector<Rgba> out;
    if (j.is_array())
        for (const auto& v : j)
            if (v.is_string()) out.push_back(hex(v.get<std::string>()));
    return out;
}

} // namespace

Kit loadKit(const Json& j) {
    Kit k;
    if (!j.is_object()) return k;
    k.ppm = std::clamp(num(j, "ppm", k.ppm), 8.0, 128.0);
    k.pitchDeg = num(j, "pitch_deg", k.pitchDeg);
    k.variants = std::clamp(int(num(j, "variants", k.variants)), 1, 1024);
    k.impostorGrid = std::clamp(int(num(j, "impostor_grid", k.impostorGrid)), 1, 64);   // LR-359
    k.impostorMax = std::clamp(int(num(j, "impostor_max", k.impostorMax)), 64, 100000);
    k.style = pawn3d::loadStyle(j.value("style", Json::object()));
    const Json snow = j.value("snow", Json::object());
    k.snow = hexes(snow.value("tones", Json::array()));
    k.snowThr = num(snow, "thr", k.snowThr);
    const Json mats = j.value("materials", Json::object()), kinds = j.value("kinds", Json::object());   // locals: items() of a temporary dangles
    for (const auto& [name, m] : mats.items()) {
        if (!m.is_object()) continue;
        Material x;
        x.tones = hexes(m.value("tones", Json::array()));
        x.alt = hexes(m.value("alt_tones", Json::array()));
        x.altKind = str(m, "alt", "");
        x.scale = num(m, "scale", x.scale), x.contrast = num(m, "contrast", x.contrast), x.thr = num(m, "thr", x.thr);
        x.cells = num(m, "cells", x.cells), x.seed = num(m, "seed", x.seed);
        if (m.contains("stretch") && m["stretch"].is_array() && m["stretch"].size() == 3)
            for (int i = 0; i < 3; ++i) x.stretch[std::size_t(i)] = m["stretch"][std::size_t(i)].get<double>();
        if (!x.tones.empty()) k.materials[name] = std::move(x);
    }
    for (const auto& [name, v] : kinds.items()) {
        if (!v.is_object()) continue;
        Kind kd;
        kd.type = str(v, "type", "");
        kd.p = v;
        kd.variants = std::clamp(int(num(v, "variants", 0)), 0, 1024);
        if (kd.type == "rock" || kd.type == "scatter" || kd.type == "bush" || kd.type == "tree" || kd.type == "vessel")
            k.kinds[name] = std::move(kd);
    }
    return k;
}

bool build(const Kit& kit, const std::string& kind, std::uint32_t seed, Built& out) {
    const auto it = kit.kinds.find(kind);
    if (it == kit.kinds.end()) return false;
    Rng r(seed);
    Builder B;
    B.kit = &kit;
    const Kind& k = it->second;
    if (k.type == "rock") buildRock(B, k.p, r);
    else if (k.type == "scatter") buildScatter(B, k.p, r);
    else if (k.type == "bush") buildBush(B, k.p, r, seed);
    else if (k.type == "vessel") buildVessel(B, k.p, r);   // LR-335
    else buildTree(B, k.p, r, seed);
    out = Built{};
    out.turn = num(k.p, "turn", 1.0) > 0 ? r.u(0, 2 * kPi) : 0.0;
    pawn3d::Model& m = out.model;
    pawn3d::Node node;
    node.name = kind;
    node.local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    node.mesh = 0;
    m.nodes.push_back(node);
    m.roots = {0};
    m.meshes.emplace_back();
    float top = 0;
    for (std::size_t i = 0; i < B.prims.size(); ++i) {
        if (B.prims[i].idx.empty()) continue;
        for (std::size_t v = 1; v < B.prims[i].pos.size(); v += 3) top = std::max(top, B.prims[i].pos[v]);
        m.meshes[0].push_back(std::move(B.prims[i]));
        m.materials.push_back(std::to_string(i));
    }
    m.height = top;
    out.mats = B.mats;
    return !m.meshes[0].empty();
}

bool sways(const Kit& kit, const std::string& kind) {
    const auto it = kit.kinds.find(kind);
    return it != kit.kinds.end() && (it->second.type == "bush" || it->second.type == "tree");
}

Picture bake(const Kit& kit, const std::string& kind, std::uint32_t seed, pawn3d::Camera cam, bool snow) {
    const auto t0 = std::chrono::steady_clock::now();
    Picture pic;
    Built b;
    if (!build(kit, kind, seed, b)) return pic;
    cam.ppm = kit.ppm, cam.turn += b.turn;   // LR-359: the camera's own turn (an impostor frame) on top of the thing's
    MatShader sh;
    sh.mats = &b.mats;
    if (snow) sh.snowKit = &kit;
    Rng r(seed ^ 0xabcdefull);
    sh.off = {r.u(0, 50), r.u(0, 50), r.u(0, 50)};
    const pawn3d::GBuffer g = pawn3d::rasterise(b.model, pawn3d::Pose{}, cam, kit.style, &sh);
    const pawn3d::Image im = pawn3d::pixelize(g, kit.style);
    // the foot: the lowest drawn row (the model's front on the ground), the column of the model's origin
    int bottom = -1;
    for (int y = im.h - 1; y >= 0 && bottom < 0; --y)
        for (int x = 0; x < im.w; ++x)
            if (im.px[std::size_t(y) * std::size_t(im.w) + std::size_t(x)] >> 24) {
                bottom = y;
                break;
            }
    if (bottom < 0) return pic;
    const int half = std::max(im.footX, im.w - im.footX);
    const int S = std::max(2 * half, bottom + 1);
    pic.size = S;
    pic.px.assign(std::size_t(S) * std::size_t(S), 0);
    const int ox = S / 2 - im.footX, oy = S - 1 - bottom;
    for (int y = 0; y <= bottom; ++y)
        for (int x = 0; x < im.w; ++x) {
            const int X = x + ox, Y = y + oy;
            if (X < 0 || Y < 0 || X >= S || Y >= S) continue;
            pic.px[std::size_t(Y) * std::size_t(S) + std::size_t(X)] = im.px[std::size_t(y) * std::size_t(im.w) + std::size_t(x)];
        }
    pic.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return pic;
}

std::uint32_t variantSeed(const std::string& kind, int variant) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : kind) h = (h ^ c) * 16777619u;
    return hash3(variant, 7, 11, h);
}

std::string variantName(const std::string& base, double x, double y, int variants) {
    const std::uint32_t h = hash3(int(std::lround(x * 100)), int(std::lround(y * 100)), 3, 0x5eedu);
    return base + "#" + std::to_string(int(h % std::uint32_t(std::max(1, variants))));
}

bool parseName(const std::string& name, std::string& kind, int& variant) {
    if (name.rfind("p3:", 0) != 0) return false;
    const auto hash = name.find('#');
    kind = name.substr(3, hash == std::string::npos ? std::string::npos : hash - 3);
    variant = 0;
    if (hash != std::string::npos) {
        try {
            variant = std::stoi(name.substr(hash + 1));
        } catch (...) {
            variant = 0;
        }
    }
    return !kind.empty();
}

} // namespace lr::decor3d
