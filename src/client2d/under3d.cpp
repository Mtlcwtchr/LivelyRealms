#include "client2d/under3d.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>

#include "sim/under_nav.hpp"
#include "sim/underground.hpp"
#include "sim/world.hpp"

namespace lr::under3d {

namespace {

constexpr double kVox = sim::kVoxM;

Rgba hex(const std::string& s) {
    if (s.size() != 7 || s[0] != '#') return 0xff808080u;
    return 0xff000000u | std::uint32_t(std::stoul(s.substr(1), nullptr, 16));
}
std::array<double, 3> rgb(const std::string& s) {
    const Rgba c = hex(s);
    return {((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0};
}

std::uint32_t hash3(int x, int y, int z, std::uint32_t seed) {
    std::uint32_t h = seed * 0x9E3779B1u ^ std::uint32_t(x) * 0x85EBCA77u ^ std::uint32_t(y) * 0xC2B2AE3Du ^ std::uint32_t(z) * 0x27D4EB2Fu;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    return h;
}
double rnd(int x, int y, int z, std::uint32_t s) { return double(hash3(x, y, z, s) & 0xffffff) / double(0x1000000); }
double smooth(double t) { return t * t * (3 - 2 * t); }
double value(double x, double y, double z, std::uint32_t s) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y)), iz = int(std::floor(z));
    const double fx = smooth(x - ix), fy = smooth(y - iy), fz = smooth(z - iz);
    auto l = [](double a, double b, double t) { return a + (b - a) * t; };
    const double a = l(rnd(ix, iy, iz, s), rnd(ix + 1, iy, iz, s), fx), b = l(rnd(ix, iy + 1, iz, s), rnd(ix + 1, iy + 1, iz, s), fx);
    const double c = l(rnd(ix, iy, iz + 1, s), rnd(ix + 1, iy, iz + 1, s), fx), d = l(rnd(ix, iy + 1, iz + 1, s), rnd(ix + 1, iy + 1, iz + 1, s), fx);
    return l(l(a, b, fy), l(c, d, fy), fz);
}
double fbm(double x, double y, double z, std::uint32_t s) {
    return 0.68 * value(x, y, z, s) + 0.32 * value(x * 2.03 + 17.1, y * 2.03 + 3.7, z * 2.03 + 9.3, s + 1);
}

Material loadMat(const Json& j) {
    Material m;
    for (const auto& t : j.value("tones", Json::array()))
        if (t.is_string()) m.tones.push_back(hex(t.get<std::string>()));
    m.scale = j.value("scale", m.scale);
    m.contrast = j.value("contrast", m.contrast);
    if (j.contains("stretch") && j["stretch"].is_array() && j["stretch"].size() == 3)
        for (int i = 0; i < 3; ++i) m.stretch[std::size_t(i)] = j["stretch"][std::size_t(i)].get<double>();
    m.seed = j.value("seed", m.seed);
    m.bricks = j.value("bricks", false);
    return m;
}

const Material& matOf(const Kit& k, const std::string& id) {
    static const Material grey{{0xff606060u, 0xff707070u, 0xff808080u}};
    const auto it = k.materials.find(id);
    return it != k.materials.end() && !it->second.tones.empty() ? it->second : grey;
}

}   // namespace

Kit loadKit(const Json& j) {
    Kit k;
    const Json mats = j.value("materials", Json::object());
    for (auto it = mats.begin(); it != mats.end(); ++it)
        if (it->is_object()) k.materials[it.key()] = loadMat(*it);
    for (const auto& t : j.value("turf_on", Json::array()))
        if (t.is_string()) k.turfOn.insert(t.get<std::string>());
    k.ppm = j.value("ppm", k.ppm);
    k.pitchDeg = j.value("pitch_deg", k.pitchDeg);
    const Json l = j.value("light", Json::object());
    k.ambient = l.value("ambient", k.ambient);
    k.skyDecay = std::clamp(l.value("sky_decay", k.skyDecay), 0.0, 0.99);
    k.skyMin = l.value("sky_min", k.skyMin);
    k.fireRadiusM = l.value("fire_radius_m", k.fireRadiusM);
    k.fireFlat = l.value("fire_flat", k.fireFlat);
    if (l.contains("sky")) k.sky = rgb(l["sky"].get<std::string>());
    if (l.contains("fire")) k.fire = rgb(l["fire"].get<std::string>());
    k.style = pawn3d::loadStyle(j.value("style", Json::object()));
    k.style.smoothBands = true;
    return k;
}

VoxBox snapshot(const sim::World& w, const sim::VoxPos& lo, const sim::VoxPos& hi, int margin) {
    VoxBox b;
    margin = std::max(0, margin);
    b.margin = margin;
    b.x0 = std::min(lo.x, hi.x) - margin, b.y0 = std::min(lo.y, hi.y) - margin, b.z0 = std::min(lo.z, hi.z) - margin;
    b.nx = std::abs(hi.x - lo.x) + 1 + 2 * margin, b.ny = std::abs(hi.y - lo.y) + 1 + 2 * margin,
    b.nz = std::abs(hi.z - lo.z) + 1 + 2 * margin;
    const sim::UnderConfig& cfg = sim::underConfig(w);
    for (std::size_t i = 0; i < cfg.materials.size(); ++i) {
        const sim::UnderMaterial& m = cfg.materials[i];
        b.names.push_back(m.id);
        b.solid.push_back(m.solid ? 1 : 0);
        b.liquid.push_back(m.liquid ? 1 : 0);
        b.climb.push_back(m.climb ? 1 : 0);
    }
    b.mat.assign(std::size_t(b.nx) * std::size_t(b.ny) * std::size_t(b.nz), 0);
    b.surf.assign(std::size_t(b.nx) * std::size_t(b.ny), 0);
    for (int y = b.y0; y < b.y0 + b.ny; ++y)
        for (int x = b.x0; x < b.x0 + b.nx; ++x) {
            const sim::UnderColumn col = sim::underColumn(w, sim::voxelCentreXY({x, y, 0}));
            b.surf[std::size_t(y - b.y0) * std::size_t(b.nx) + std::size_t(x - b.x0)] = sim::surfaceVoxZ(w, x, y);
            for (int z = b.z0; z < b.z0 + b.nz; ++z) {
                const sim::VoxPos v{x, y, z};
                int m = sim::storedVoxel(w, v);
                if (m < 0) m = sim::baseVoxelIn(w, col, v);
                b.mat[b.index(x, y, z)] = std::uint8_t(std::clamp(m, 0, 255));
            }
        }
    return b;
}

Json toJson(const VoxBox& b) {
    Json runs = Json::array();
    for (std::size_t i = 0; i < b.mat.size();) {
        std::size_t n = 1;
        while (i + n < b.mat.size() && b.mat[i + n] == b.mat[i] && n < 65535) ++n;
        runs.push_back(int(b.mat[i]));
        runs.push_back(int(n));
        i += n;
    }
    return Json{{"at", {b.x0, b.y0, b.z0}}, {"size", {b.nx, b.ny, b.nz}}, {"margin", b.margin}, {"names", b.names}, {"solid", b.solid},
                {"liquid", b.liquid}, {"climb", b.climb}, {"surf", b.surf}, {"mat", runs}};
}

bool fromJson(const Json& j, VoxBox& b) {
    if (!j.is_object() || !j.contains("at") || !j.contains("size") || !j.contains("mat")) return false;
    b = VoxBox{};
    b.x0 = j["at"][0], b.y0 = j["at"][1], b.z0 = j["at"][2];
    b.nx = j["size"][0], b.ny = j["size"][1], b.nz = j["size"][2];
    if (b.nx <= 0 || b.ny <= 0 || b.nz <= 0 || b.nx > 1024 || b.ny > 1024 || b.nz > 1024) return false;
    b.margin = std::max(0, j.value("margin", 0));
    b.names = j.value("names", std::vector<std::string>{});
    b.solid = j.value("solid", std::vector<char>{});
    b.liquid = j.value("liquid", std::vector<char>{});
    b.climb = j.value("climb", std::vector<char>{});
    b.surf = j.value("surf", std::vector<int>{});
    if (b.surf.size() != std::size_t(b.nx) * std::size_t(b.ny)) return false;
    const std::size_t total = std::size_t(b.nx) * std::size_t(b.ny) * std::size_t(b.nz);
    b.mat.reserve(total);
    const Json& r = j["mat"];
    for (std::size_t i = 0; i + 1 < r.size(); i += 2) {
        const int m = r[i].get<int>(), n = r[i + 1].get<int>();
        if (n <= 0 || b.mat.size() + std::size_t(n) > total) return false;
        b.mat.insert(b.mat.end(), std::size_t(n), std::uint8_t(std::clamp(m, 0, 255)));
    }
    return b.mat.size() == total;
}

Light lightOf(const VoxBox& b, const Kit& k, const std::vector<Fire>& fires) {
    Light L;
    const std::size_t N = b.mat.size();
    L.sky.assign(N, 0.f), L.fire.assign(N, 0.f);
    auto open = [&](int x, int y, int z) { return b.inside(x, y, z) && !b.isSolid(x, y, z); };
    // the sky: every empty voxel with nothing solid over it up to the open air
    std::deque<std::array<int, 3>> q;
    for (int y = b.y0; y < b.y0 + b.ny; ++y)
        for (int x = b.x0; x < b.x0 + b.nx; ++x) {
            bool clear = b.z0 + b.nz - 1 >= b.surfAt(x, y);   // the box reaches the air over this column
            for (int z = b.z0 + b.nz - 1; z >= b.z0 && clear; --z) {
                if (b.isSolid(x, y, z)) break;
                L.sky[b.index(x, y, z)] = 1.f;
                q.push_back({x, y, z});
                ++L.openToSky;
            }
        }
    static const int d6[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    while (!q.empty()) {
        const auto v = q.front();
        q.pop_front();
        const float s = L.sky[b.index(v[0], v[1], v[2])] * float(k.skyDecay);
        if (s < k.skyMin) continue;
        for (const auto& d : d6) {
            const int x = v[0] + d[0], y = v[1] + d[1], z = v[2] + d[2];
            if (!open(x, y, z)) continue;
            float& t = L.sky[b.index(x, y, z)];
            if (t >= s) continue;
            t = s;
            q.push_back({x, y, z});
        }
    }
    // fire: the way round walls, falling off to nothing at fire_radius_m
    const int reach = std::max(1, int(std::lround(k.fireRadiusM / kVox)));
    for (const Fire& f : fires) {
        const int fx = int(std::floor(f.x / kVox)), fy = int(std::floor(f.y / kVox)), fz = int(std::floor(f.z / kVox));
        if (!open(fx, fy, fz)) continue;
        std::vector<int> dist(N, -1);
        std::deque<std::array<int, 3>> fq{{fx, fy, fz}};
        dist[b.index(fx, fy, fz)] = 0;
        while (!fq.empty()) {
            const auto v = fq.front();
            fq.pop_front();
            const int dv = dist[b.index(v[0], v[1], v[2])];
            const float lit = float(f.strength * std::max(0.0, 1.0 - double(dv) / reach));
            float& here = L.fire[b.index(v[0], v[1], v[2])];
            here = std::min(1.5f, here + lit);
            if (dv >= reach) continue;
            for (const auto& d : d6) {
                const int x = v[0] + d[0], y = v[1] + d[1], z = v[2] + d[2];
                if (!open(x, y, z) || dist[b.index(x, y, z)] >= 0) continue;
                dist[b.index(x, y, z)] = dv + 1;
                fq.push_back({x, y, z});
            }
        }
    }
    return L;
}

namespace {

struct Mesher {
    const VoxBox& b;
    const Kit& k;
    std::vector<int> cut;   // per column
    Built out;
    int cutAt(int x, int y) const { return cut[std::size_t(y - b.y0) * std::size_t(b.nx) + std::size_t(x - b.x0)]; }
    std::map<std::string, int> prim;

    pawn3d::Prim& primOf(const std::string& m) {
        auto it = prim.find(m);
        if (it == prim.end()) {
            it = prim.emplace(m, int(out.mats.size())).first;
            out.mats.push_back(m);
            out.model.meshes[0].push_back({});
            out.model.meshes[0].back().material = it->second;
        }
        return out.model.meshes[0][std::size_t(it->second)];
    }
    // a quad on the side d (0..5: +x -x +y -y +z -z) of voxel (x, y, z), model axes X=x, Y=z, Z=y
    void face(const std::string& m, double x, double y, double z, double sx, double sy, double sz, int d) {
        pawn3d::Prim& p = primOf(m);
        // the box x..x+sx, y..y+sy, z..z+sz in world metres; the side's four corners
        const double X0 = x, X1 = x + sx, Y0 = y, Y1 = y + sy, Z0 = z, Z1 = z + sz;
        std::array<std::array<double, 3>, 4> c;   // world x, y, z
        std::array<double, 3> n{};
        switch (d) {
            case 0: c = {{{X1, Y0, Z0}, {X1, Y1, Z0}, {X1, Y1, Z1}, {X1, Y0, Z1}}}; n = {1, 0, 0}; break;
            case 1: c = {{{X0, Y0, Z0}, {X0, Y0, Z1}, {X0, Y1, Z1}, {X0, Y1, Z0}}}; n = {-1, 0, 0}; break;
            case 2: c = {{{X0, Y1, Z0}, {X0, Y1, Z1}, {X1, Y1, Z1}, {X1, Y1, Z0}}}; n = {0, 1, 0}; break;
            case 3: c = {{{X0, Y0, Z0}, {X1, Y0, Z0}, {X1, Y0, Z1}, {X0, Y0, Z1}}}; n = {0, -1, 0}; break;
            case 4: c = {{{X0, Y0, Z1}, {X1, Y0, Z1}, {X1, Y1, Z1}, {X0, Y1, Z1}}}; n = {0, 0, 1}; break;
            default: c = {{{X0, Y0, Z0}, {X0, Y1, Z0}, {X1, Y1, Z0}, {X1, Y0, Z0}}}; n = {0, 0, -1}; break;
        }
        const std::uint32_t base = std::uint32_t(p.pos.size() / 3);
        for (const auto& q : c) {
            p.pos.push_back(float(q[0])), p.pos.push_back(float(q[2])), p.pos.push_back(float(q[1]));
            p.nrm.push_back(float(n[0])), p.nrm.push_back(float(n[2])), p.nrm.push_back(float(n[1]));
        }
        for (std::uint32_t t : {0u, 1u, 2u, 0u, 2u, 3u}) p.idx.push_back(base + t);
        ++out.faces;
        if (keep) recs.push_back({prim[m], c, n});
    }
    struct Rec {
        int mat;
        std::array<std::array<double, 3>, 4> c;   // world metres from the box's corner
        std::array<double, 3> n;
    };
    bool keep = false;
    std::vector<Rec> recs;

    void run() {
        out.model.nodes.push_back({});
        out.model.nodes[0].name = "under";
        out.model.nodes[0].mesh = 0;
        out.model.nodes[0].local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        out.model.roots = {0};
        out.model.meshes.push_back({});
        static const int d6[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (int y = b.y0 + b.margin; y < b.y0 + b.ny - b.margin; ++y)
            for (int x = b.x0 + b.margin; x < b.x0 + b.nx - b.margin; ++x) {
                const int top = std::min(cutAt(x, y), b.z0 + b.nz - 1 - b.margin);
                for (int z = b.z0 + b.margin; z <= top; ++z) {
                    const int m = b.at(x, y, z);
                    const std::string& name = std::size_t(m) < b.names.size() ? b.names[std::size_t(m)] : std::string();
                    const double wx = (x - b.x0) * kVox, wy = (y - b.y0) * kVox, wz = (z - b.z0) * kVox;
                    const bool liquid = std::size_t(m) < b.liquid.size() && b.liquid[std::size_t(m)];
                    const bool climb = std::size_t(m) < b.climb.size() && b.climb[std::size_t(m)];
                    if (liquid) {   // only its face to the air
                        if (z + 1 <= top && !b.isSolid(x, y, z + 1) && b.at(x, y, z + 1) >= 0 &&
                            !b.liquid[std::size_t(b.at(x, y, z + 1))])
                            face(name, wx, wy, wz, kVox, kVox, kVox * 0.85, 4);
                        continue;
                    }
                    if (climb) {   // a ladder: two rails on the west and east sides, rungs between
                        const double t = 0.06;
                        for (double rx : {0.04, kVox - 0.04 - t})
                            for (int d = 0; d < 6; ++d) face(name, wx + rx, wy + kVox * 0.45, wz, t, t, kVox, d);
                        for (double rz : {0.1, 0.35})
                            for (int d = 0; d < 6; ++d) face(name, wx + 0.04, wy + kVox * 0.45, wz + rz, kVox - 0.08, t, 0.04, d);
                        continue;
                    }
                    if (!b.isSolid(x, y, z)) continue;
                    const bool surfaceVox = z == b.surfAt(x, y) - 1;
                    for (int d = 0; d < 6; ++d) {
                        const int ax = x + d6[d][0], ay = y + d6[d][1], az = z + d6[d][2];
                        const bool in = b.inside(ax, ay, az);
                        if (!in && d != 4) continue;   // the box's sides and bottom: the rock goes on
                        std::string fm = name;
                        if (in && az <= cutAt(ax, ay)) {
                            if (b.isSolid(ax, ay, az)) continue;
                        } else {
                            // past the box or over the cut: open air over the ground is the ground, the rest a section
                            const bool air = d == 4 && z >= b.surfAt(x, y) - 1;
                            if (!air) {
                                fm = "section";
                                ++out.sectionFaces;
                            }
                        }
                        if (fm != "section" && d == 4 && surfaceVox && k.turfOn.count(name)) fm = "turf";
                        face(fm, wx, wy, wz, kVox, kVox, kVox, d);
                    }
                }
            }
    }
};

// a point's colour: the material's tone there, lit by the light of the empty voxel the face looks into.
// (wx, wy, wz) metres from the box's corner, (nx, ny, nz) the face's normal, world axes
Rgba texel(const Kit& kk, const VoxBox& bb, const Light& ll, const std::string& id, double wx, double wy, double wz, double nx, double ny,
           double nz, double daylight) {
    const Kit* k = &kk;
    const VoxBox* b = &bb;
    const Light* l = &ll;
    {
        const Material& m = matOf(*k, id);
        const std::uint32_t sd = std::uint32_t(m.seed * 1000.0) + 11u;
        double v = fbm(wx * m.stretch[0] * m.scale, wy * m.stretch[1] * m.scale, wz * m.stretch[2] * m.scale, sd);
        double t = std::clamp((v - 0.5) * m.contrast + 0.5, 0.0, 0.9999);
        Rgba base;
        if (m.bricks && m.tones.size() >= 2) {
            // courses 0.25 m, stones 0.5 m, every other course shifted; joints the last tone
            const double u = std::abs(nx) > 0.5 ? wy : wx, w = std::abs(nz) > 0.5 ? wy : wz;
            const int row = int(std::floor(w / 0.25));
            const double fu = u / 0.5 + (row & 1) * 0.5, fw = w / 0.25;
            const bool joint = (fu - std::floor(fu)) < 0.08 || (fw - std::floor(fw)) < 0.12;
            base = joint ? m.tones.back() : m.tones[std::size_t(t * double(m.tones.size() - 1))];
        } else {
            base = m.tones[std::size_t(t * double(m.tones.size()))];
        }
        if (id == "section") return base;
        const double daylightK = daylight;
        // the light of the empty voxel this face looks into
        const int vx = b->x0 + int(std::floor((wx + nx * 0.25) / kVox)), vy = b->y0 + int(std::floor((wy + ny * 0.25) / kVox)),
                  vz = b->z0 + int(std::floor((wz + nz * 0.25) / kVox));
        double sky = 0, fire = 0;
        if (b->inside(vx, vy, vz)) {
            sky = l->sky[b->index(vx, vy, vz)] * daylightK;
            fire = l->fire[b->index(vx, vy, vz)];
        } else if (nz > 0.5) {
            sky = daylightK;   // the open ground
        }
        std::array<double, 3> lit;
        for (int c = 0; c < 3; ++c)
            lit[std::size_t(c)] = std::min(1.25, k->ambient + sky * k->sky[std::size_t(c)] + fire * k->fire[std::size_t(c)]);
        const double r = ((base >> 16) & 255) * lit[0], g = ((base >> 8) & 255) * lit[1], bl = (base & 255) * lit[2];
        auto c8 = [](double x) { return std::uint32_t(std::clamp(x, 0.0, 255.0)); };
        return 0xff000000u | (c8(r) << 16) | (c8(g) << 8) | c8(bl);
    }
}

struct LitShader : pawn3d::Shader {
    const Kit* k = nullptr;
    const VoxBox* b = nullptr;
    const Light* l = nullptr;
    const std::vector<std::string>* mats = nullptr;
    double daylight = 1;
    Rgba colour(int material, const float p[3], const float n[3]) const override {
        const std::string& id = (*mats)[std::size_t(std::clamp(material, 0, int(mats->size()) - 1))];
        // model -> world metres from the box corner: x = X, y = Z, z = Y
        return texel(*k, *b, *l, id, p[0], p[2], p[1], n[0], n[2], n[1], daylight);
    }
};

}   // namespace

std::vector<int> cutHeights(const VoxBox& b, const Cut& c) {
    const std::size_t cols = std::size_t(b.nx) * std::size_t(b.ny);
    std::vector<int> h(cols, INT_MAX);
    if (!c.on) return h;
    std::vector<int> own(cols, INT_MIN);
    for (int y = b.y0; y < b.y0 + b.ny; ++y)
        for (int x = b.x0; x < b.x0 + b.nx; ++x) {
            const int top = std::min({c.maxZ, b.surfAt(x, y) - 1, b.z0 + b.nz - 1});
            for (int z = top; z >= b.z0; --z)
                if (!b.isSolid(x, y, z)) {
                    own[std::size_t(y - b.y0) * std::size_t(b.nx) + std::size_t(x - b.x0)] = z;
                    break;
                }
        }
    for (int y = b.y0; y < b.y0 + b.ny; ++y)
        for (int x = b.x0; x < b.x0 + b.nx; ++x) {
            const std::size_t i = std::size_t(y - b.y0) * std::size_t(b.nx) + std::size_t(x - b.x0);
            if (own[i] != INT_MIN) {
                h[i] = own[i];
                continue;
            }
            int best = INT_MIN;
            for (int dy = -c.wallVox; dy <= c.wallVox; ++dy)
                for (int dx = -c.wallVox; dx <= c.wallVox; ++dx) {
                    const int ax = x + dx, ay = y + dy;
                    if (ax < b.x0 || ay < b.y0 || ax >= b.x0 + b.nx || ay >= b.y0 + b.ny) continue;
                    best = std::max(best, own[std::size_t(ay - b.y0) * std::size_t(b.nx) + std::size_t(ax - b.x0)]);
                }
            h[i] = best != INT_MIN ? best + 1 : c.restZ;
        }
    return h;
}

Built meshOf(const VoxBox& b, const Kit& k, const Cut& cut) {
    Mesher m{b, k, cutHeights(b, cut), {}, {}};
    m.run();
    return std::move(m.out);
}

Picture render(const VoxBox& b, const Kit& k, const Light& l, const Cut& cut, double daylight) {
    const auto t0 = std::chrono::steady_clock::now();
    Picture pic;
    const Built built = meshOf(b, k, cut);
    pic.faces = built.faces;
    if (built.faces == 0) return pic;
    LitShader sh;
    sh.k = &k, sh.b = &b, sh.l = &l, sh.mats = &built.mats, sh.daylight = daylight;
    const pawn3d::Camera cam = pawn3d::Camera::pitch(k.pitchDeg, k.ppm);
    const pawn3d::GBuffer g = pawn3d::rasterise(built.model, pawn3d::Pose{}, cam, k.style, &sh);
    const pawn3d::Image im = pawn3d::pixelize(g, k.style);
    pic.w = im.w, pic.h = im.h, pic.px = im.px;
    pic.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return pic;
}

build3d::House houseOf(const VoxBox& b, const Kit& k, const Light& l, const Cut& cut, double daylight, std::size_t maxFaces,
                       std::size_t* dropped) {
    build3d::House h;
    Mesher m{b, k, cutHeights(b, cut), {}, {}};
    m.keep = true;
    m.run();
    const int tile = std::max(2, int(std::lround(kVox * k.ppm)));
    const std::size_t n = std::min(m.recs.size(), maxFaces);
    if (dropped) *dropped = m.recs.size() - n;
    if (n == 0) return h;
    const int perRow = std::max(1, 2048 / tile);
    const int rows = int((n + std::size_t(perRow) - 1) / std::size_t(perRow));
    h.atlas.w = std::min<int>(int(n), perRow) * tile;
    h.atlas.h = rows * tile;
    h.atlas.rgba.assign(std::size_t(h.atlas.w) * std::size_t(h.atlas.h) * 4, 0);
    const double bx = b.x0 * kVox, by = b.y0 * kVox, bz = b.z0 * kVox;
    h.x0 = h.y0 = 1e30, h.x1 = h.y1 = -1e30, h.zTop = -1e30;
    h.faces.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Mesher::Rec& r = m.recs[i];
        const std::string& id = m.out.mats[std::size_t(r.mat)];
        const int tx = int(i % std::size_t(perRow)) * tile, ty = int(i / std::size_t(perRow)) * tile;
        // the tile: (u, v) over the quad c0 -> c1 (u) and c0 -> c3 (v)
        for (int py = 0; py < tile; ++py)
            for (int px = 0; px < tile; ++px) {
                const double u = (px + 0.5) / tile, v = (py + 0.5) / tile;
                double p[3];
                for (int a = 0; a < 3; ++a)
                    p[a] = r.c[0][std::size_t(a)] + (r.c[1][std::size_t(a)] - r.c[0][std::size_t(a)]) * u +
                           (r.c[3][std::size_t(a)] - r.c[0][std::size_t(a)]) * v;
                const Rgba c = texel(k, b, l, id, p[0], p[1], p[2], r.n[0], r.n[1], r.n[2], daylight);
                const std::size_t o = (std::size_t(ty + py) * std::size_t(h.atlas.w) + std::size_t(tx + px)) * 4;
                h.atlas.rgba[o] = std::uint8_t((c >> 16) & 255), h.atlas.rgba[o + 1] = std::uint8_t((c >> 8) & 255);
                h.atlas.rgba[o + 2] = std::uint8_t(c & 255), h.atlas.rgba[o + 3] = 255;
            }
        build3d::Face f;
        f.nx = float(r.n[0]), f.ny = float(r.n[1]), f.nz = float(r.n[2]);
        const float u0 = float(tx) / float(h.atlas.w), u1 = float(tx + tile) / float(h.atlas.w);
        const float v0 = float(ty) / float(h.atlas.h), v1 = float(ty + tile) / float(h.atlas.h);
        const std::array<std::array<float, 2>, 4> uv{{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
        for (int t : {0, 1, 2, 0, 2, 3}) {
            const auto& q = r.c[std::size_t(t)];
            build3d::Vtx vt{float(bx + q[0]), float(by + q[1]), float(bz + q[2]), uv[std::size_t(t)][0], uv[std::size_t(t)][1]};
            f.tris.push_back(vt);
            h.x0 = std::min(h.x0, double(vt.x)), h.x1 = std::max(h.x1, double(vt.x));
            h.y0 = std::min(h.y0, double(vt.y)), h.y1 = std::max(h.y1, double(vt.y));
            h.zTop = std::max(h.zTop, double(vt.z));
        }
        h.faces.push_back(std::move(f));
    }
    return h;
}

Json underJson(const sim::World& w, double x0, double y0, double x1, double y1) {
    const sim::Underground& u = w.underground();
    Json out = {{"v", u.version}, {"boxes", Json::array()}};
    if (u.chunks.empty()) return out;
    const int c = sim::kVoxChunk;
    const double cm = c * kVox;
    const int cx0 = int(std::floor(x0 / cm)), cx1 = int(std::floor((x1 - 1e-9) / cm));
    const int cy0 = int(std::floor(y0 / cm)), cy1 = int(std::floor((y1 - 1e-9) / cm));
    std::map<std::pair<int, int>, std::pair<int, int>> cols;   // (cx, cy) -> z chunks lo..hi
    for (const auto& [key, ch] : u.chunks) {
        if (ch.cx < cx0 || ch.cx > cx1 || ch.cy < cy0 || ch.cy > cy1) continue;
        auto it = cols.find({ch.cx, ch.cy});
        if (it == cols.end()) cols[{ch.cx, ch.cy}] = {ch.cz, ch.cz};
        else it->second.first = std::min(it->second.first, ch.cz), it->second.second = std::max(it->second.second, ch.cz);
    }
    if (cols.size() > 64) return out;   // a view this wide is the world map's, not the underground's
    for (const auto& [xy, zz] : cols) {
        const sim::VoxPos lo{xy.first * c, xy.second * c, zz.first * c};
        const sim::VoxPos hi{lo.x + c - 1, lo.y + c - 1, zz.second * c + c - 1};
        out["boxes"].push_back(toJson(snapshot(w, lo, hi, 1)));
    }
    return out;
}

}   // namespace lr::under3d
