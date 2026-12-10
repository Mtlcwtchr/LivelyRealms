// LR-250: 3D pawns as pixel art (see pawn3d.hpp)
#include "client2d/pawn3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace lr::pawn3d {

namespace {

using Json = nlohmann::json;
using M4 = std::array<float, 16>;   // column-major: m[c * 4 + r]
constexpr double kPi = 3.14159265358979323846;

M4 ident() {
    M4 m{};
    m[0] = m[5] = m[10] = m[15] = 1;
    return m;
}
M4 mul(const M4& a, const M4& b) {
    M4 o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + r] * b[c * 4 + k];
            o[c * 4 + r] = s;
        }
    return o;
}
// R = Rz * Ry * Rx (Blender's XYZ Euler)
M4 euler(const float r[3]) {
    const float cx = std::cos(r[0]), sx = std::sin(r[0]), cy = std::cos(r[1]), sy = std::sin(r[1]), cz = std::cos(r[2]), sz = std::sin(r[2]);
    M4 m = ident();
    m[0] = cz * cy, m[1] = sz * cy, m[2] = -sy;
    m[4] = cz * sy * sx - sz * cx, m[5] = sz * sy * sx + cz * cx, m[6] = cy * sx;
    m[8] = cz * sy * cx + sz * sx, m[9] = sz * sy * cx - cz * sx, m[10] = cy * cx;
    return m;
}
void apply(const M4& m, const float* p, float* o) {
    for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
}
void applyDir(const M4& m, const float* p, float* o) {
    for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2];
}

// ---- glTF ------------------------------------------------------------------------------------
std::vector<std::uint8_t> base64(const std::string& s) {
    static int T[256];
    static bool init = false;
    if (!init) {
        std::fill(std::begin(T), std::end(T), -1);
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) T[std::uint8_t(a[i])] = i;
        init = true;
    }
    std::vector<std::uint8_t> out;
    int val = 0, bits = -8;
    for (unsigned char c : s) {
        if (T[c] < 0) continue;
        val = (val << 6) + T[c], bits += 6;
        if (bits >= 0) out.push_back(std::uint8_t((val >> bits) & 0xff)), bits -= 8;
    }
    return out;
}
bool readFile(const std::string& path, std::vector<std::uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
double toSrgb(double c) {
    c = std::clamp(c, 0.0, 1.0);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055;
}

struct Acc {
    const std::uint8_t* p = nullptr;
    std::size_t count = 0, stride = 0;
    int comp = 0, n = 0;   // componentType, components
    bool norm = false;
    double get(std::size_t i, int k) const {
        const std::uint8_t* q = p + i * stride;
        switch (comp) {
        case 5126: { float f; std::memcpy(&f, q + 4 * k, 4); return f; }
        case 5125: { std::uint32_t v; std::memcpy(&v, q + 4 * k, 4); return norm ? v / 4294967295.0 : v; }
        case 5123: { std::uint16_t v; std::memcpy(&v, q + 2 * k, 2); return norm ? v / 65535.0 : v; }
        case 5121: return norm ? q[k] / 255.0 : q[k];
        default: return 0;
        }
    }
};
int compCount(const std::string& t) {
    return t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : t == "MAT4" ? 16 : 0;
}
int compSize(int c) { return c == 5126 || c == 5125 ? 4 : c == 5123 || c == 5122 ? 2 : 1; }

} // namespace

int Model::find(const std::string& name) const {
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name) return int(i);
    return -1;
}
std::size_t Model::triangles() const {
    std::size_t n = 0;
    for (const auto& ms : meshes)
        for (const auto& p : ms) n += p.idx.size() / 3;
    return n;
}

bool loadGltf(const std::vector<std::uint8_t>& bytes, const std::string& baseDir, Model& out, std::string& err) {
    out = Model{};
    Json g;
    std::vector<std::vector<std::uint8_t>> bufs;
    std::vector<std::uint8_t> glbBin;
    try {
        if (bytes.size() >= 20 && std::memcmp(bytes.data(), "glTF", 4) == 0) {
            std::uint32_t jl = 0, total = 0;
            std::memcpy(&total, bytes.data() + 8, 4);
            std::memcpy(&jl, bytes.data() + 12, 4);
            if (total > bytes.size() || 20 + std::size_t(jl) > bytes.size()) return err = "glb: truncated", false;
            g = Json::parse(bytes.begin() + 20, bytes.begin() + 20 + jl);
            const std::size_t b = 20 + jl;
            if (b + 8 <= bytes.size()) {
                std::uint32_t bl = 0;
                std::memcpy(&bl, bytes.data() + b, 4);
                if (b + 8 + bl > bytes.size()) return err = "glb: bin chunk truncated", false;
                glbBin.assign(bytes.begin() + b + 8, bytes.begin() + b + 8 + bl);
            }
        } else g = Json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& e) {
        return err = std::string("gltf json: ") + e.what(), false;
    }
    for (const auto& b : g.value("buffers", Json::array())) {
        const std::string uri = b.value("uri", std::string());
        if (uri.empty()) bufs.push_back(glbBin);
        else if (uri.rfind("data:", 0) == 0) bufs.push_back(base64(uri.substr(uri.find(',') + 1)));
        else {
            std::vector<std::uint8_t> d;
            if (!readFile(baseDir + "/" + uri, d)) return err = "gltf: no buffer " + uri, false;
            bufs.push_back(std::move(d));
        }
        if (bufs.back().size() < b.value("byteLength", std::size_t(0))) return err = "gltf: short buffer", false;
    }
    const Json views = g.value("bufferViews", Json::array()), accs = g.value("accessors", Json::array());
    auto acc = [&](int i, Acc& a) -> bool {
        if (i < 0 || std::size_t(i) >= accs.size()) return false;
        const Json& A = accs[std::size_t(i)];
        const std::size_t vi = A.value("bufferView", std::size_t(-1));
        if (vi >= views.size()) return false;
        const Json& V = views[vi];
        const std::size_t bi = V.value("buffer", std::size_t(0));
        if (bi >= bufs.size()) return false;
        a.comp = A.value("componentType", 0), a.n = compCount(A.value("type", std::string()));
        a.count = A.value("count", std::size_t(0)), a.norm = A.value("normalized", false);
        a.stride = V.value("byteStride", std::size_t(0));
        if (!a.stride) a.stride = std::size_t(compSize(a.comp) * a.n);
        const std::size_t off = V.value("byteOffset", std::size_t(0)) + A.value("byteOffset", std::size_t(0));
        const std::size_t need = a.count ? off + (a.count - 1) * a.stride + std::size_t(compSize(a.comp) * a.n) : off;
        if (a.n == 0 || need > bufs[bi].size()) return false;
        a.p = bufs[bi].data() + off;
        return true;
    };
    const Json mats = g.value("materials", Json::array());
    for (const auto& m : mats) out.materials.push_back(m.value("name", std::string("material")));
    if (out.materials.empty()) out.materials.push_back("default");
    for (const auto& mj : g.value("meshes", Json::array())) {
        std::vector<Prim> ps;
        for (const auto& pj : mj.value("primitives", Json::array())) {
            if (pj.value("mode", 4) != 4) continue;
            const Json at = pj.value("attributes", Json::object());
            Acc P, N, C, I;
            if (!acc(at.value("POSITION", -1), P) || P.n != 3) return err = "gltf: a primitive without POSITION", false;
            Prim pr;
            pr.material = std::clamp(pj.value("material", 0), 0, int(out.materials.size()) - 1);
            pr.pos.resize(P.count * 3), pr.nrm.assign(P.count * 3, 0.f), pr.col.resize(P.count * 3);
            for (std::size_t i = 0; i < P.count; ++i)
                for (int k = 0; k < 3; ++k) pr.pos[i * 3 + k] = float(P.get(i, k));
            const bool hasN = acc(at.value("NORMAL", -1), N) && N.count == P.count && N.n == 3;
            if (hasN)
                for (std::size_t i = 0; i < P.count; ++i)
                    for (int k = 0; k < 3; ++k) pr.nrm[i * 3 + k] = float(N.get(i, k));
            double base[3] = {0.8, 0.8, 0.8};
            if (std::size_t(pr.material) < mats.size()) {
                const Json f = mats[std::size_t(pr.material)].value("pbrMetallicRoughness", Json::object()).value("baseColorFactor", Json::array());
                for (int k = 0; k < 3 && k < int(f.size()); ++k) base[k] = f[std::size_t(k)].get<double>();
            }
            const bool hasC = acc(at.value("COLOR_0", -1), C) && C.count == P.count && C.n >= 3;
            for (std::size_t i = 0; i < P.count; ++i)
                for (int k = 0; k < 3; ++k) pr.col[i * 3 + k] = std::uint8_t(std::lround(toSrgb((hasC ? C.get(i, k) : 1.0) * base[k]) * 255));
            if (acc(pj.value("indices", -1), I)) {
                pr.idx.resize(I.count);
                for (std::size_t i = 0; i < I.count; ++i) {
                    pr.idx[i] = std::uint32_t(I.get(i, 0));
                    if (pr.idx[i] >= P.count) return err = "gltf: index out of range", false;
                }
            } else
                for (std::uint32_t i = 0; i < P.count; ++i) pr.idx.push_back(i);
            pr.idx.resize(pr.idx.size() / 3 * 3);
            if (!hasN) {   // flat-ish normals from the faces
                for (std::size_t t = 0; t < pr.idx.size(); t += 3) {
                    const float* a = &pr.pos[pr.idx[t] * 3]; const float* b = &pr.pos[pr.idx[t + 1] * 3]; const float* c = &pr.pos[pr.idx[t + 2] * 3];
                    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                    const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                    for (int j = 0; j < 3; ++j)
                        for (int k = 0; k < 3; ++k) pr.nrm[pr.idx[t + j] * 3 + k] += n[k];
                }
            }
            ps.push_back(std::move(pr));
        }
        out.meshes.push_back(std::move(ps));
    }
    const Json nodes = g.value("nodes", Json::array());
    out.nodes.resize(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const Json& n = nodes[i];
        Node& o = out.nodes[i];
        o.name = n.value("name", std::string());
        o.mesh = n.value("mesh", -1);
        if (o.mesh >= int(out.meshes.size())) return err = "gltf: node with a bad mesh", false;
        if (n.contains("matrix") && n["matrix"].size() == 16)
            for (int k = 0; k < 16; ++k) o.local[std::size_t(k)] = n["matrix"][std::size_t(k)].get<float>();
        else {
            M4 t = ident(), r = ident(), s = ident();
            if (n.contains("translation"))
                for (int k = 0; k < 3; ++k) t[12 + k] = n["translation"][std::size_t(k)].get<float>();
            if (n.contains("rotation")) {
                const float x = n["rotation"][0].get<float>(), y = n["rotation"][1].get<float>(), z = n["rotation"][2].get<float>(), w = n["rotation"][3].get<float>();
                r[0] = 1 - 2 * (y * y + z * z), r[1] = 2 * (x * y + z * w), r[2] = 2 * (x * z - y * w);
                r[4] = 2 * (x * y - z * w), r[5] = 1 - 2 * (x * x + z * z), r[6] = 2 * (y * z + x * w);
                r[8] = 2 * (x * z + y * w), r[9] = 2 * (y * z - x * w), r[10] = 1 - 2 * (x * x + y * y);
            }
            if (n.contains("scale"))
                for (int k = 0; k < 3; ++k) s[std::size_t(k * 5)] = n["scale"][std::size_t(k)].get<float>();
            o.local = mul(t, mul(r, s));
        }
        for (const auto& k : n.value("children", Json::array())) {
            const int c = k.get<int>();
            if (c < 0 || std::size_t(c) >= nodes.size()) return err = "gltf: bad child", false;
            o.kids.push_back(c);
        }
    }
    for (std::size_t i = 0; i < out.nodes.size(); ++i)
        for (int c : out.nodes[i].kids) {
            if (out.nodes[std::size_t(c)].parent >= 0) return err = "gltf: a node with two parents", false;
            out.nodes[std::size_t(c)].parent = int(i);
        }
    for (std::size_t i = 0; i < out.nodes.size(); ++i)
        if (out.nodes[i].parent < 0) out.roots.push_back(int(i));
    // the rest height: the top vertex over the ground
    std::vector<M4> world(out.nodes.size(), ident());
    std::vector<int> stack(out.roots.rbegin(), out.roots.rend());
    std::vector<char> seen(out.nodes.size(), 0);
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        if (seen[std::size_t(i)]++) return err = "gltf: a cycle in the nodes", false;
        const Node& n = out.nodes[std::size_t(i)];
        world[std::size_t(i)] = n.parent >= 0 ? mul(world[std::size_t(n.parent)], n.local) : n.local;
        for (int c : n.kids) stack.push_back(c);
        if (n.mesh >= 0)
            for (const Prim& p : out.meshes[std::size_t(n.mesh)])
                for (std::size_t v = 0; v < p.pos.size(); v += 3) {
                    float w[3];
                    apply(world[std::size_t(i)], &p.pos[v], w);
                    out.height = std::max(out.height, w[1]);
                }
    }
    if (out.meshes.empty() || out.triangles() == 0) return err = "gltf: no triangles", false;
    return true;
}

bool loadGltfFile(const std::string& path, Model& out, std::string& err) {
    std::vector<std::uint8_t> d;
    if (!readFile(path, d)) return err = "no file " + path, false;
    const auto slash = path.find_last_of("/\\");
    return loadGltf(d, slash == std::string::npos ? "." : path.substr(0, slash), out, err);
}

// ---- pose --------------------------------------------------------------------------------------
WalkCfg loadWalk(const Json& j) {
    WalkCfg w;
    if (!j.is_object()) return w;
    w.bob = j.value("bob", w.bob), w.swayDeg = j.value("sway_deg", w.swayDeg), w.yawDeg = j.value("yaw_deg", w.yawDeg);
    w.headTiltDeg = j.value("head_tilt_deg", w.headTiltDeg), w.headYawDeg = j.value("head_yaw_deg", w.headYawDeg);
    w.handSwing = j.value("hand_swing", w.handSwing), w.handLift = j.value("hand_lift", w.handLift);
    return w;
}

// scene6.walk in glTF axes: Blender's Y (back) is -Z here, its Z (up) is Y
Pose walkPose(const WalkCfg& c, double t, bool walking) {
    Pose p;
    const float rad = float(kPi / 180);
    const float w = walking ? float(t * 2 * kPi) : 0.f, sw = walking ? 1.f : 0.f;
    const float sway = c.swayDeg * rad * std::sin(w) * sw, lift2 = (1 - std::cos(2 * w)) / 2 * sw;
    Delta& body = p.d["body"];
    body.dloc[1] = c.bob * lift2;
    body.drot[2] = -sway, body.drot[1] = c.yawDeg * rad * std::sin(w) * sw;
    Delta& head = p.d["head"];
    head.drot[0] = -c.headTiltDeg * rad, head.drot[2] = sway, head.drot[1] = -c.headYawDeg * rad * std::sin(w) * sw;
    Delta& hl = p.d["hand_l"];
    hl.dloc[2] = c.handSwing * std::sin(w) * sw, hl.dloc[1] = c.handLift * 2 * lift2;
    Delta& hr = p.d["hand_r"];
    hr.dloc[2] = -c.handSwing * std::sin(w) * sw, hr.dloc[1] = c.handLift * 2 * lift2;
    return p;
}

Camera Camera::pitch(double deg, double ppm, double turn) {
    Camera c;
    const double p = deg * kPi / 180;
    c.pR = std::sin(p), c.pH = std::cos(p), c.dR = std::cos(p), c.dH = std::sin(p), c.ppm = ppm, c.turn = turn;
    return c;
}

// ---- look --------------------------------------------------------------------------------------
namespace {
template <std::size_t N>
void arr(const Json& j, const char* k, std::array<double, N>& a) {
    if (!j.contains(k) || !j[k].is_array() || j[k].size() != N) return;
    for (std::size_t i = 0; i < N; ++i) a[i] = j[k][i].get<double>();
}
Rgba hexRgba(const std::string& s) {
    if (s.size() != 7 || s[0] != '#') return 0xffff00ff;
    return 0xff000000u | std::uint32_t(std::stoul(s.substr(1), nullptr, 16));
}
} // namespace

Style loadStyle(const Json& j) {
    Style s;
    if (!j.is_object()) return s;
    arr(j, "light", s.light), arr(j, "rim", s.rim), arr(j, "cool", s.cool), arr(j, "warm", s.warm), arr(j, "cuts", s.cuts);
    s.rimCut = j.value("rim_cut", s.rimCut), s.rimMaxZ = j.value("rim_max_z", s.rimMaxZ), s.lineGapM = j.value("line_gap_m", s.lineGapM);
    s.aoRadiusM = j.value("ao_radius_m", s.aoRadiusM), s.aoGapM = j.value("ao_gap_m", s.aoGapM), s.aoK = j.value("ao_k", s.aoK);
    s.pad = std::clamp(j.value("pad", s.pad), 1, 8);
    s.smoothBands = j.value("smooth_bands", s.smoothBands);
    return s;
}

FaceKit loadFaces(const Json& j) {
    FaceKit f;
    if (!j.is_object()) return f;
    const Json stamps = j.value("stamps", Json::object()), pal = j.value("palette", Json::object());   // named: items() of a temporary dangles
    for (const auto& [k, v] : stamps.items()) f.stamps[k] = v.get<std::vector<std::string>>();
    for (const auto& [k, v] : pal.items())
        if (!k.empty()) f.palette[k[0]] = hexRgba(v.get<std::string>());
    f.skin = j.value("skin", f.skin), f.minPpm = j.value("min_ppm", f.minPpm);
    f.flatRx = j.value("flat_rx_m", f.flatRx), f.flatRy = j.value("flat_ry_m", f.flatRy), f.seenTolM = j.value("seen_tol_m", f.seenTolM);
    f.minFacing = j.value("min_facing", f.minFacing);
    return f;
}

namespace {
std::array<double, 3> rgbOf(Rgba c) { return {double((c >> 16) & 255), double((c >> 8) & 255), double(c & 255)}; }
Rgba pack(const std::array<double, 3>& c) {
    auto b = [](double v) { return std::uint32_t(std::clamp(std::lround(v), 0L, 255L)); };
    return 0xff000000u | (b(c[0]) << 16) | (b(c[1]) << 8) | b(c[2]);
}
std::array<double, 3> mix(const std::array<double, 3>& a, const std::array<double, 3>& b, double t) {
    return {a[0] * (1 - t) + b[0] * t, a[1] * (1 - t) + b[1] * t, a[2] * (1 - t) + b[2] * t};
}
std::array<double, 3> scale(const std::array<double, 3>& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
std::array<double, 3> unit(std::array<double, 3> v) {
    const double n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return n > 1e-9 ? std::array<double, 3>{v[0] / n, v[1] / n, v[2] / n} : v;
}

// the posed nodes: world matrices and what is hidden
struct Posed {
    std::vector<M4> world;
    std::vector<char> hidden;
};
Posed pose(const Model& m, const Pose& p) {
    Posed o;
    o.world.assign(m.nodes.size(), ident());
    o.hidden.assign(m.nodes.size(), 0);
    std::vector<int> stack(m.roots.rbegin(), m.roots.rend());
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        const Node& n = m.nodes[std::size_t(i)];
        M4 local = n.local;
        if (auto it = p.d.find(n.name); it != p.d.end()) {
            local = mul(local, euler(it->second.drot));
            for (int k = 0; k < 3; ++k) local[std::size_t(12 + k)] += it->second.dloc[k];
        }
        o.world[std::size_t(i)] = n.parent >= 0 ? mul(o.world[std::size_t(n.parent)], local) : local;
        o.hidden[std::size_t(i)] = char((n.parent >= 0 && o.hidden[std::size_t(n.parent)]) || p.hide.count(n.name.substr(0, n.name.find('.'))) || p.hide.count(n.name));
        for (int c : n.kids) stack.push_back(c);
    }
    return o;
}

// the camera's mapping of a model point
struct Proj {
    double c, s, pR, pH, dR, dH, ppm, sp, cp;
    explicit Proj(const Camera& k) : c(std::cos(k.turn)), s(std::sin(k.turn)), pR(k.pR), pH(k.pH), dR(k.dR), dH(k.dH), ppm(k.ppm) {
        const double a = std::atan2(k.pR, k.pH);
        sp = std::sin(a), cp = std::cos(a);
    }
    // -> screen x, y (pixels from the foot), depth (metres, nearer larger)
    void point(const float* p, double& x, double& y, double& d) const {
        const double rx = p[0] * c + p[2] * s, ry = -p[0] * s + p[2] * c, h = p[1];
        x = rx * ppm, y = (ry * pR - h * pH) * ppm, d = ry * dR + h * dH;
    }
    // a model direction -> view axes (right, up, to the viewer)
    std::array<double, 3> dir(const float* n) const {
        const double rx = n[0] * c + n[2] * s, ry = -n[0] * s + n[2] * c, h = n[1];
        return {rx, -sp * ry + cp * h, cp * ry + sp * h};
    }
};
} // namespace

std::array<Rgba, 5> rampOf(Rgba key, const Style& st) {
    const auto c = rgbOf(key);
    return {pack(mix(scale(c, 0.55), st.cool, 0.28)), pack(mix(scale(c, 0.78), st.cool, 0.12)), pack(c),
            pack(mix(scale(c, 1.08), st.warm, 0.22)), pack(mix(scale(c, 0.32), scale(st.cool, 0.5), 0.3))};
}

GBuffer rasterise(const Model& m, const Pose& p, const Camera& cam, const Style& st, const Shader* shader) {
    const Posed P = pose(m, p);
    const Proj pr(cam);
    // every drawn primitive's vertices on the screen (pixels from the foot), depth, view normal, colour
    struct V { float x, y, d, n[3]; Rgba col; float w[3], wn[3]; };
    struct Part { const Prim* pm; std::size_t first; };
    std::vector<V> vs;
    std::vector<Part> parts;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (std::size_t i = 0; i < m.nodes.size(); ++i) {
        const Node& n = m.nodes[i];
        if (n.mesh < 0 || P.hidden[i]) continue;
        const M4& W = P.world[i];
        for (const Prim& pm : m.meshes[std::size_t(n.mesh)]) {
            parts.push_back({&pm, vs.size()});
            for (std::size_t v = 0; v * 3 < pm.pos.size(); ++v) {
                float w[3], nn[3];
                apply(W, &pm.pos[v * 3], w);
                applyDir(W, &pm.nrm[v * 3], nn);
                double x, y, d;
                pr.point(w, x, y, d);
                const auto u = unit(pr.dir(nn));
                const Rgba col = pm.col.size() >= v * 3 + 3
                                     ? 0xff000000u | (std::uint32_t(pm.col[v * 3]) << 16) | (std::uint32_t(pm.col[v * 3 + 1]) << 8) | pm.col[v * 3 + 2]
                                     : 0xff808080u;
                vs.push_back({float(x), float(y), float(d), {float(u[0]), float(u[1]), float(u[2])}, col, {w[0], w[1], w[2]}, {nn[0], nn[1], nn[2]}});
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
        }
    }
    GBuffer g;
    const int pad = st.pad;
    const int ix0 = int(std::floor(x0)), iy0 = int(std::floor(y0));
    g.w = int(std::ceil(x1)) - ix0 + 2 * pad, g.h = int(std::ceil(y1)) - iy0 + 2 * pad;
    g.footX = pad - ix0, g.footY = pad - iy0;
    const std::size_t N = std::size_t(g.w) * std::size_t(g.h);
    g.albedo.assign(N, 0), g.nx.assign(N, 0), g.ny.assign(N, 0), g.nz.assign(N, 1), g.depth.assign(N, -1e9f), g.ao.assign(N, 1), g.mat.assign(N, -1);
    const float ox = float(g.footX), oy = float(g.footY);
    for (V& v : vs) v.x += ox, v.y += oy;
    for (const Part& part : parts) {
        const Prim& pm = *part.pm;
        for (std::size_t t = 0; t + 2 < pm.idx.size(); t += 3) {
            const V& A = vs[part.first + pm.idx[t]];
            const V& B = vs[part.first + pm.idx[t + 1]];
            const V& C = vs[part.first + pm.idx[t + 2]];
            // the pixel centres the triangle may hold; most of a fine mesh covers none
            const int px0 = std::max(0, int(std::ceil(std::min({A.x, B.x, C.x}) - 0.5f))), px1 = std::min(g.w - 1, int(std::floor(std::max({A.x, B.x, C.x}) - 0.5f)));
            if (px0 > px1) continue;
            const int py0 = std::max(0, int(std::ceil(std::min({A.y, B.y, C.y}) - 0.5f))), py1 = std::min(g.h - 1, int(std::floor(std::max({A.y, B.y, C.y}) - 0.5f)));
            if (py0 > py1) continue;
            const float area = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
            if (std::abs(area) < 1e-12f) continue;
            const float inv = 1.f / area;
            for (int y = py0; y <= py1; ++y)
                for (int x = px0; x <= px1; ++x) {
                    const float qx = float(x) + 0.5f, qy = float(y) + 0.5f;
                    const float w0 = ((B.x - qx) * (C.y - qy) - (B.y - qy) * (C.x - qx)) * inv;
                    const float w1 = ((C.x - qx) * (A.y - qy) - (C.y - qy) * (A.x - qx)) * inv;
                    const float w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    const float d = w0 * A.d + w1 * B.d + w2 * C.d;
                    const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
                    if (d <= g.depth[i]) continue;
                    g.depth[i] = d;
                    if (shader && shader->owns(pm.material)) {   // LR-265: the material's own colour at this point of the model
                        const float wp[3] = {w0 * A.w[0] + w1 * B.w[0] + w2 * C.w[0], w0 * A.w[1] + w1 * B.w[1] + w2 * C.w[1], w0 * A.w[2] + w1 * B.w[2] + w2 * C.w[2]};
                        const float wn[3] = {w0 * A.wn[0] + w1 * B.wn[0] + w2 * C.wn[0], w0 * A.wn[1] + w1 * B.wn[1] + w2 * C.wn[1],
                                             w0 * A.wn[2] + w1 * B.wn[2] + w2 * C.wn[2]};
                        g.albedo[i] = shader->colour(pm.material, wp, wn) | 0xff000000u;
                    } else g.albedo[i] = w0 >= w1 && w0 >= w2 ? A.col : w1 >= w2 ? B.col : C.col;   // the nearest corner's colour: no blends
                    g.mat[i] = std::int16_t(pm.material);
                    const auto n = unit({double(w0 * A.n[0] + w1 * B.n[0] + w2 * C.n[0]), double(w0 * A.n[1] + w1 * B.n[1] + w2 * C.n[1]),
                                         double(w0 * A.n[2] + w1 * B.n[2] + w2 * C.n[2])});
                    g.nx[i] = float(n[0]), g.ny[i] = float(n[1]), g.nz[i] = float(n[2]);
                }
        }
    }
    // AO from the depth: the share of nearby samples standing nearer than this pixel (creases, under hair, folds)
    const int r = std::max(1, int(std::lround(st.aoRadiusM * cam.ppm)));
    static const int dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}};
    std::vector<float> ao(N, 1.f);
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
            if (!g.albedo[i]) continue;
            int occ = 0, all = 0;
            for (const auto& dd : dirs)
                for (int s = 1; s <= 2; ++s) {
                    const int xx = x + dd[0] * r * s, yy = y + dd[1] * r * s;
                    if (xx < 0 || yy < 0 || xx >= g.w || yy >= g.h) continue;
                    const std::size_t j = std::size_t(yy) * std::size_t(g.w) + std::size_t(xx);
                    ++all;
                    if (g.albedo[j] && g.depth[j] > g.depth[i] + st.aoGapM * s) ++occ;
                }
            ao[i] = all ? float(1.0 - double(occ) / all) : 1.f;
        }
    g.ao = std::move(ao);
    return g;
}

Image pixelize(const GBuffer& g, const Style& st) {
    Image out;
    out.w = g.w, out.h = g.h, out.footX = g.footX, out.footY = g.footY;
    const std::size_t N = std::size_t(g.w) * std::size_t(g.h);
    out.px.assign(N, 0);
    std::map<Rgba, std::array<Rgba, 5>> ramps;
    for (std::size_t i = 0; i < N; ++i)
        if (g.albedo[i] && !ramps.count(g.albedo[i])) ramps[g.albedo[i]] = rampOf(g.albedo[i], st);
    const auto L = unit(st.light), R = unit(st.rim);
    std::vector<std::int8_t> bands(N, -1);
    for (std::size_t i = 0; i < N; ++i) {
        if (!g.albedo[i]) continue;
        const double lam = std::clamp(g.nx[i] * L[0] + g.ny[i] * L[1] + g.nz[i] * L[2], 0.0, 1.0);
        const double light = (0.12 + 0.88 * lam) * ((1 - st.aoK) + st.aoK * g.ao[i]);
        int band = 0;
        for (double c : st.cuts) band += light >= c ? 1 : 0;
        const bool rim = std::clamp(g.nx[i] * R[0] + g.ny[i] * R[1] + g.nz[i] * R[2], 0.0, 1.0) > st.rimCut && g.nz[i] < st.rimMaxZ;
        if (rim && band < 3) ++band;
        bands[i] = std::int8_t(band);
    }
    if (st.smoothBands) {   // LR-265: a lone band pixel takes the band most of its 3x3 neighbours share
        std::vector<std::int8_t> sm = bands;
        for (int y = 0; y < g.h; ++y)
            for (int x = 0; x < g.w; ++x) {
                const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
                if (bands[i] < 0) continue;
                int cnt[4] = {0, 0, 0, 0}, all = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= g.w || yy >= g.h) continue;
                        const std::int8_t b = bands[std::size_t(yy) * std::size_t(g.w) + std::size_t(xx)];
                        if (b >= 0) ++cnt[b], ++all;
                    }
                int acc = 0;
                for (int b = 0; b < 4; ++b)
                    if ((acc += cnt[b]) * 2 > all) {
                        sm[i] = std::int8_t(b);   // the median band
                        break;
                    }
            }
        bands = std::move(sm);
    }
    for (std::size_t i = 0; i < N; ++i)
        if (bands[i] >= 0) out.px[i] = ramps[g.albedo[i]][std::size_t(bands[i])];
    // inner lines at depth gaps: on the farther pixel next to a nearer one
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
            if (!g.albedo[i]) continue;
            static const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (const auto& d : d4) {
                const int xx = x + d[0], yy = y + d[1];
                if (xx < 0 || yy < 0 || xx >= g.w || yy >= g.h) continue;
                const std::size_t j = std::size_t(yy) * std::size_t(g.w) + std::size_t(xx);
                if (g.albedo[j] && g.depth[j] > g.depth[i] + st.lineGapM) {
                    out.px[i] = ramps[g.albedo[i]][4];
                    break;
                }
            }
        }
    // the outer outline: the line colour of the body pixel next to it
    std::vector<Rgba> ring(N, 0);
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
            if (g.albedo[i]) continue;
            static const int d4[4][2] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
            for (const auto& d : d4) {
                const int xx = x + d[0], yy = y + d[1];
                if (xx < 0 || yy < 0 || xx >= g.w || yy >= g.h) continue;
                const std::size_t j = std::size_t(yy) * std::size_t(g.w) + std::size_t(xx);
                if (g.albedo[j]) {
                    ring[i] = ramps[g.albedo[j]][4];
                    break;
                }
            }
        }
    for (std::size_t i = 0; i < N; ++i)
        if (ring[i]) out.px[i] = ring[i];
    return out;
}

namespace {
// a stamp lands only on the body (not on the outline: the silhouette stays closed)
void stamp(Image& im, const GBuffer& g, const std::vector<std::string>& rows, const FaceKit& f, double cx, double cy, bool flip) {
    if (rows.empty()) return;
    const int h = int(rows.size()), w = int(rows[0].size());
    const int x0 = int(std::lround(cx - w / 2.0)), y0 = int(std::lround(cy - h / 2.0));
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w && i < int(rows[std::size_t(j)].size()); ++i) {
            const char ch = rows[std::size_t(j)][std::size_t(flip ? w - 1 - i : i)];
            const int x = x0 + i, y = y0 + j;
            if (ch == '.' || x < 0 || y < 0 || x >= im.w || y >= im.h) continue;
            const std::size_t at = std::size_t(y) * std::size_t(im.w) + std::size_t(x);
            if (!g.albedo[at]) continue;
            Rgba& p = im.px[at];
            if (auto it = f.palette.find(ch); it != f.palette.end()) p = it->second;
        }
}
} // namespace

Image bake(const Model& m, const Pose& p, const Camera& cam, const Style& st, const FaceKit* faces, const Shader* shader) {
    const GBuffer g = rasterise(m, p, cam, st, shader);
    Image im = pixelize(g, st);
    if (!faces || cam.ppm < faces->minPpm) return im;
    const int head = m.find("head");
    if (head < 0) return im;
    const Posed P = pose(m, p);
    if (P.hidden[std::size_t(head)]) return im;
    const Proj pr(cam);
    struct A { double x = 0, y = 0, d = 0, facing = 0; bool seen = false, ok = false; };
    auto anchor = [&](const std::string& k) {
        A a;
        const int i = m.find("face_" + k);
        if (i < 0) return a;
        const float o[3] = {0, 0, 0};
        float w[3], hc[3] = {0, 0, 0};
        apply(P.world[std::size_t(i)], o, w);
        if (const int hi = m.find("face_head"); hi >= 0) apply(P.world[std::size_t(hi)], o, hc);
        pr.point(w, a.x, a.y, a.d);
        a.x += g.footX, a.y += g.footY;
        // facing: the feature's way out of the head, level (the head's own up taken away: a mouth below the
        // centre still faces forward), against the viewer
        float rel[3] = {w[0] - hc[0], w[1] - hc[1], w[2] - hc[2]};
        const float up[3] = {0, 1, 0};
        float hu[3];
        applyDir(P.world[std::size_t(head)], up, hu);
        const float hn = std::sqrt(hu[0] * hu[0] + hu[1] * hu[1] + hu[2] * hu[2]), kk = (rel[0] * hu[0] + rel[1] * hu[1] + rel[2] * hu[2]) / std::max(1e-6f, hn * hn);
        for (int q = 0; q < 3; ++q) rel[q] -= kk * hu[q];
        a.facing = unit(pr.dir(rel))[2];
        // seen: nothing (hair, a hand, the nose from above) in front of it, on its pixel or one next to it
        const int px = int(std::floor(a.x)), py = int(std::floor(a.y));
        for (int dy = -1; dy <= 1 && !a.seen; ++dy)
            for (int dx = -1; dx <= 1 && !a.seen; ++dx) {
                const int xx = px + dx, yy = py + dy;
                if (xx < 0 || yy < 0 || xx >= g.w || yy >= g.h) continue;
                const std::size_t j = std::size_t(yy) * std::size_t(g.w) + std::size_t(xx);
                a.seen = g.albedo[j] && g.depth[j] <= a.d + faces->seenTolM;
            }
        a.ok = true;
        return a;
    };
    const float front[3] = {0, 0, 1};
    float hf[3];
    applyDir(P.world[std::size_t(head)], front, hf);
    const auto hv = unit(pr.dir(hf));
    const double turnS = hv[0], toward = hv[2];
    if (toward < -0.2) return im;   // the back of the head
    const bool side = std::abs(turnS) > 0.6;
    const A el = anchor("eye_l"), er = anchor("eye_r"), mo = anchor("mouth");
    // the face lit flat (one mid tone) round the features: bands across a small face swallow them
    double sx = 0, sy = 0;
    int n = 0;
    for (const A* a : {&el, &er, &mo})
        if (a->ok && a->seen) sx += a->x, sy += a->y, ++n;
    if (n) {
        sx /= n, sy /= n;
        const double rx = faces->flatRx * cam.ppm, ry = faces->flatRy * cam.ppm;
        int skin = -1;
        for (std::size_t i = 0; i < m.materials.size(); ++i)
            if (m.materials[i] == faces->skin) skin = int(i);
        for (int y = std::max(0, int(sy - ry)); y <= std::min(g.h - 1, int(sy + ry)); ++y)
            for (int x = std::max(0, int(sx - rx)); x <= std::min(g.w - 1, int(sx + rx)); ++x) {
                const double u = (x + 0.5 - sx) / rx, v = (y + 0.5 - sy) / ry;
                const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
                if (u * u + v * v > 1 || g.mat[i] != skin || !g.albedo[i]) continue;
                const Rgba mid = rampOf(g.albedo[i], st)[2];
                const auto a = rgbOf(im.px[i]), b = rgbOf(mid);
                if (a[0] + a[1] + a[2] < b[0] + b[1] + b[2]) im.px[i] = mid;
            }
    }
    for (const char* k : {"brow_l", "brow_r", "eye_l", "eye_r", "mouth"}) {
        const A a = anchor(k);
        if (!a.ok || !a.seen || a.facing < faces->minFacing) continue;
        const std::string key(k);
        const std::string kind = key.substr(0, key.find('_'));
        const auto st2 = faces->stamps.find(kind + (side ? "_side" : ""));
        if (st2 == faces->stamps.end()) continue;
        const bool flip = side ? turnS < 0 : key.size() > 2 && key.compare(key.size() - 2, 2, "_r") == 0;
        stamp(im, g, st2->second, *faces, a.x, a.y, flip);
        ++im.faces;
    }
    return im;
}

Image bakeFit(const Model& m, const Pose& pose, Camera cam, const Style& st, const FaceKit* faces, int maxSize, double& usedPpm) {
    Image im;
    for (int tries = 0; tries < 8; ++tries) {
        im = bake(m, pose, cam, st, faces);
        usedPpm = cam.ppm;
        if (std::max(im.w, im.h) <= maxSize) return im;
        cam.ppm = std::max(2.0, cam.ppm * 0.8);
    }
    return Image{};
}

// ---- LR-320: procedural animations ---------------------------------------------------------------
namespace {
float num(const Json& a, std::size_t i, float dflt) {
    return a.is_array() && a.size() > i && a[i].is_number() ? a[i].get<float>() : dflt;
}
// {"node": {"loc": [x, y, z], "rot": [deg x, y, z]}} -> deltas (rot in radians)
void deltas(const Json& j, std::map<std::string, Delta>& out) {
    if (!j.is_object()) return;
    const float rad = float(kPi / 180);
    for (const auto& [node, v] : j.items()) {
        if (!v.is_object()) continue;
        Delta& d = out[node];
        const Json loc = v.value("loc", Json::array()), rot = v.value("rot", Json::array());
        for (std::size_t k = 0; k < 3; ++k) d.dloc[k] = num(loc, k, 0.f), d.drot[k] = num(rot, k, 0.f) * rad;
    }
}
// `word` (one or more words of the id) whole in a snake_case id: eat in grill_and_eat_fish, not in treat; sit not in
// visit; bow not in bowl
bool hasWord(const std::string& id, const std::string& word) {
    if (word.empty()) return false;
    for (std::size_t at = id.find(word); at != std::string::npos; at = id.find(word, at + 1)) {
        const std::size_t end = at + word.size();
        if ((at == 0 || id[at - 1] == '_') && (end == id.size() || id[end] == '_')) return true;
    }
    return false;
}
std::vector<std::pair<std::string, std::string>> rules(const Json& j) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!j.is_array()) return out;
    for (const auto& r : j)
        if (r.is_array() && r.size() >= 2 && r[0].is_string() && r[1].is_string()) out.emplace_back(r[0].get<std::string>(), r[1].get<std::string>());
    return out;
}
} // namespace

const Anim* AnimSet::find(const std::string& id) const {
    const auto it = anims.find(id);
    return it == anims.end() ? nullptr : &it->second;
}
std::string AnimSet::actAnim(const std::string& act, const std::string& fallback) const {
    if (!act.empty())
        for (const auto& [part, anim] : acts)
            if (hasWord(act, part) && anims.count(anim)) return anim;
    return fallback;
}
std::string AnimSet::stateAnim(const std::string& state, const std::string& fallback) const {
    const auto it = states.find(state);
    return it != states.end() && anims.count(it->second) ? it->second : fallback;
}
std::string AnimSet::heldProp(const std::string& item) const {
    if (!item.empty())
        for (const auto& [part, prop] : held)
            if (hasWord(item, part) && props.count(prop)) return prop;
    return "";
}

AnimSet loadAnims(const Json& j) {
    AnimSet s;
    if (!j.is_object()) return s;
    const Json jA = j.value("anims", Json::object());
    for (const auto& [id, a] : jA.items()) {
        if (!a.is_object()) continue;
        Anim an;
        an.ms = std::max(50.0, a.value("ms", an.ms));
        an.frames = std::clamp(a.value("frames", an.frames), 1, 64);
        an.loop = a.value("loop", an.loop);
        an.prop = a.value("prop", std::string());
        deltas(a.value("hold", Json::object()), an.hold);
        for (const auto& k : a.value("keys", Json::array())) {
            if (!k.is_object()) continue;
            AnimKey key;
            key.t = std::clamp(k.value("t", 0.f), 0.f, 1.f);
            deltas(k.value("pose", Json::object()), key.d);
            an.keys.push_back(std::move(key));
        }
        std::stable_sort(an.keys.begin(), an.keys.end(), [](const AnimKey& x, const AnimKey& y) { return x.t < y.t; });
        s.anims[id] = std::move(an);
    }
    s.acts = rules(j.value("acts", Json::array()));
    s.held = rules(j.value("held_props", Json::array()));
    const Json jS = j.value("states", Json::object());
    for (const auto& [st, an] : jS.items())
        if (an.is_string()) s.states[st] = an.get<std::string>();
    const Json jP = j.value("props", Json::object());
    for (const auto& [id, p] : jP.items()) {
        if (!p.is_object()) continue;
        Prop pr;
        pr.hand = p.value("hand", pr.hand);
        for (const auto& b : p.value("boxes", Json::array())) {
            if (!b.is_object()) continue;
            PropBox x;
            const Json sz = b.value("size", Json::array()), at = b.value("at", Json::array()), rot = b.value("rot", Json::array());
            for (std::size_t k = 0; k < 3; ++k)
                x.size[k] = std::max(0.002f, num(sz, k, x.size[k])), x.at[k] = num(at, k, 0.f), x.rot[k] = num(rot, k, 0.f);
            x.col = hexRgba(b.value("col", std::string("#808080")));
            pr.boxes.push_back(x);
        }
        s.props[id] = std::move(pr);
    }
    return s;
}

int animFrame(const Anim& a, double u) {
    if (a.loop) u -= std::floor(u);
    else u = std::clamp(u, 0.0, 1.0);
    return std::min(a.frames - 1, int(u * a.frames));
}

Pose animPose(const Anim& a, double u) {
    Pose p;
    if (a.loop) u -= std::floor(u);
    else u = std::clamp(u, 0.0, 1.0);
    for (const auto& [n, d] : a.hold) p.d[n] = d;
    if (a.keys.empty()) return p;
    // the keys round u: the last at or before it and the next (the first again past the end of a loop)
    std::size_t i = 0;
    while (i + 1 < a.keys.size() && a.keys[i + 1].t <= u) ++i;
    const AnimKey* k0 = &a.keys[i];
    const AnimKey* k1 = nullptr;
    double span = 0, at = 0;
    if (u < a.keys.front().t) {   // before the first key: from the last (a loop) or the first held
        k1 = &a.keys.front();
        if (a.loop) k0 = &a.keys.back(), span = k1->t + 1 - k0->t, at = u + 1 - k0->t;
        else k0 = k1;
    } else if (i + 1 < a.keys.size()) {
        k1 = &a.keys[i + 1], span = k1->t - k0->t, at = u - k0->t;
    } else if (a.loop) {
        k1 = &a.keys.front(), span = k1->t + 1 - k0->t, at = u - k0->t;
    } else
        k1 = k0;
    const float w = span > 1e-6 ? float((1 - std::cos(std::clamp(at / span, 0.0, 1.0) * kPi)) / 2) : 0.f;
    std::set<std::string> names;
    for (const auto& [n, d] : k0->d) names.insert(n);
    for (const auto& [n, d] : k1->d) names.insert(n);
    for (const auto& n : names) {
        const auto f0 = k0->d.find(n), f1 = k1->d.find(n);
        const Delta z{};
        const Delta& a0 = f0 == k0->d.end() ? z : f0->second;
        const Delta& a1 = f1 == k1->d.end() ? z : f1->second;
        Delta& o = p.d[n];
        for (int k = 0; k < 3; ++k) {
            o.dloc[k] += a0.dloc[k] + (a1.dloc[k] - a0.dloc[k]) * w;
            o.drot[k] += a0.drot[k] + (a1.drot[k] - a0.drot[k]) * w;
        }
    }
    return p;
}

Model withProp(const Model& m, const Prop& pr) {
    const int hand = m.find(pr.hand);
    if (hand < 0 || pr.boxes.empty()) return m;
    Model o = m;
    int mat = -1;
    for (std::size_t i = 0; i < o.materials.size(); ++i)
        if (o.materials[i] == "prop") mat = int(i);
    if (mat < 0) mat = int(o.materials.size()), o.materials.push_back("prop");
    Prim pm;
    pm.material = mat;
    const float rad = float(kPi / 180);
    // a box: 6 faces of 4 corners each (flat normals), turned and moved in the hand's axes
    static const int F[6][4][3] = {{{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},   {{-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}},
                                   {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},   {{-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}},
                                   {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},   {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}}};
    static const float N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const PropBox& b : pr.boxes) {
        const float r[3] = {b.rot[0] * rad, b.rot[1] * rad, b.rot[2] * rad};
        M4 t = euler(r);
        for (int k = 0; k < 3; ++k) t[std::size_t(12 + k)] = b.at[k];
        for (int f = 0; f < 6; ++f) {
            const auto base = std::uint32_t(pm.pos.size() / 3);
            float n[3];
            applyDir(t, N[f], n);
            for (int c = 0; c < 4; ++c) {
                const float p[3] = {F[f][c][0] * b.size[0] / 2, F[f][c][1] * b.size[1] / 2, F[f][c][2] * b.size[2] / 2};
                float w[3];
                apply(t, p, w);
                for (int k = 0; k < 3; ++k) pm.pos.push_back(w[k]), pm.nrm.push_back(n[k]);
                pm.col.push_back(std::uint8_t(b.col >> 16)), pm.col.push_back(std::uint8_t(b.col >> 8)), pm.col.push_back(std::uint8_t(b.col));
            }
            for (std::uint32_t q : {0u, 1u, 2u, 0u, 2u, 3u}) pm.idx.push_back(base + q);
        }
    }
    Node nd;
    nd.name = "prop";
    nd.local = ident();
    nd.mesh = int(o.meshes.size());
    nd.parent = hand;
    o.meshes.push_back({std::move(pm)});
    o.nodes.push_back(nd);
    o.nodes[std::size_t(hand)].kids.push_back(int(o.nodes.size()) - 1);
    return o;
}

bool posedBounds(const Model& m, const Pose& p, const std::string& node, float lo[3], float hi[3]) {
    const Posed P = pose(m, p);
    const int want = node.empty() ? -1 : m.find(node);
    if (!node.empty() && want < 0) return false;
    bool any = false;
    for (int k = 0; k < 3; ++k) lo[k] = 1e9f, hi[k] = -1e9f;
    for (std::size_t i = 0; i < m.nodes.size(); ++i) {
        const Node& n = m.nodes[i];
        if (n.mesh < 0 || P.hidden[i]) continue;
        if (want >= 0) {   // the node or one under it
            int a = int(i);
            while (a >= 0 && a != want) a = m.nodes[std::size_t(a)].parent;
            if (a != want) continue;
        }
        for (const Prim& pm : m.meshes[std::size_t(n.mesh)])
            for (std::size_t v = 0; v + 2 < pm.pos.size(); v += 3) {
                float w[3];
                apply(P.world[i], &pm.pos[v], w);
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], w[k]), hi[k] = std::max(hi[k], w[k]);
                any = true;
            }
    }
    return any;
}

} // namespace lr::pawn3d
