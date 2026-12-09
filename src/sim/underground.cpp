#include "sim/underground.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>

#include "sim/bestiary.hpp"
#include "sim/cave_gen.hpp"
#include "sim/data_fs.hpp"
#include "sim/relief.hpp"
#include "sim/world.hpp"

namespace lr::sim {

// --- coordinates -----------------------------------------------------------------------------

namespace {

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int idxIn(int lx, int ly, int lz) { return (lz * kVoxChunk + ly) * kVoxChunk + lx; }

// 3D value noise 0..1 from integer hashing (deterministic, no tables)
std::uint64_t mix(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= h >> 33;
    return h;
}
double lattice(std::uint64_t seed, int x, int y, int z) {
    std::uint64_t h = seed;
    h = mix(h ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) * 0x9E3779B97F4A7C15ULL));
    h = mix(h ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xC2B2AE3D27D4EB4FULL));
    h = mix(h ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(z)) * 0x165667B19E3779F9ULL));
    return static_cast<double>(h >> 11) / static_cast<double>(1ULL << 53);
}
double smooth(double t) { return t * t * (3.0 - 2.0 * t); }
double noise3(std::uint64_t seed, double x, double y, double z) {
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y)), iz = static_cast<int>(std::floor(z));
    double fx = smooth(x - ix), fy = smooth(y - iy), fz = smooth(z - iz);
    auto l = [&](int dx, int dy, int dz) { return lattice(seed, ix + dx, iy + dy, iz + dz); };
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    double x00 = lerp(l(0, 0, 0), l(1, 0, 0), fx), x10 = lerp(l(0, 1, 0), l(1, 1, 0), fx);
    double x01 = lerp(l(0, 0, 1), l(1, 0, 1), fx), x11 = lerp(l(0, 1, 1), l(1, 1, 1), fx);
    return lerp(lerp(x00, x10, fy), lerp(x01, x11, fy), fz);
}
std::uint64_t strSeed(const std::string& s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}

} // namespace

VoxPos voxelOf(Vec2 p, double z) {
    return {static_cast<int>(std::floor(p.x / kVoxM)), static_cast<int>(std::floor(p.y / kVoxM)),
            static_cast<int>(std::floor(z / kVoxM))};
}
Vec2 voxelCentreXY(VoxPos v) { return {(v.x + 0.5) * kVoxM, (v.y + 0.5) * kVoxM}; }
double voxelCentreZ(VoxPos v) { return (v.z + 0.5) * kVoxM; }

std::int64_t voxChunkKey(int cx, int cy, int cz) {
    auto p = [](int v) { return static_cast<std::uint64_t>(static_cast<std::uint32_t>(v + (1 << 20)) & 0x1FFFFFu); };
    return static_cast<std::int64_t>((p(cz) << 42) | (p(cy) << 21) | p(cx));
}

// --- the rules -------------------------------------------------------------------------------

UnderConfig UnderConfig::fromJson(const Json& j) {
    UnderConfig c;
    c.voxelM = j.value("voxel_m", kVoxM);
    c.chunk = j.value("chunk", kVoxChunk);
    UnderMaterial air;
    air.id = "air";
    air.solid = false;
    air.hard = 0;
    air.spanM = 0.0;
    air.weight = 0.0;
    c.materials.push_back(air);
    if (j.contains("materials") && j["materials"].is_array()) {
        for (const auto& m : j["materials"]) {
            std::string id = m.value("id", "");
            if (id.empty() || id == "air") continue;
            if (c.materials.size() >= 255) break;
            UnderMaterial u;
            u.id = id;
            u.solid = m.value("solid", true);
            u.liquid = m.value("liquid", false);
            u.loose = m.value("loose", false);
            u.hard = m.value("hard", 1);
            u.spanM = m.value("span_m", 1.0);
            u.weight = m.value("weight", 2.0);
            u.yields = m.value("yields", "");
            u.perM3 = m.value("per_m3", 0.0);
            u.supportRadiusM = m.value("support_radius_m", 0.0);
            u.rots = m.value("rots", false);
            u.climb = m.value("climb", false);
            c.materials.push_back(u);
        }
    }
    for (std::size_t i = 0; i < c.materials.size(); ++i) c.index[c.materials[i].id] = static_cast<int>(i);
    if (j.contains("strata") && j["strata"].is_object()) {
        const Json& s = j["strata"];
        c.noiseM = s.value("noise_m", c.noiseM);
        c.noiseScaleM = std::max(1.0, s.value("noise_scale_m", c.noiseScaleM));
        for (auto it = s.begin(); it != s.end(); ++it) {
            if (!it->is_object()) continue;
            UnderStrata st;
            st.soilM = it->value("soil_m", st.soilM);
            st.looseM = it->value("loose_m", st.looseM);
            st.loose = it->value("loose", st.loose);
            st.bedrock = it->value("bedrock", st.bedrock);
            c.strata[it.key()] = st;
        }
    }
    if (j.contains("belts") && j["belts"].is_object()) {
        for (auto it = j["belts"].begin(); it != j["belts"].end(); ++it) {
            if (!it->is_object()) continue;
            c.belts[it.key()] = {it->value("bedrock", ""), it->value("mountain_too", false)};
        }
    }
    if (j.contains("veins") && j["veins"].is_array()) {
        for (const auto& v : j["veins"]) {
            UnderVein u;
            u.material = v.value("material", "");
            if (v.contains("host") && v["host"].is_array())
                for (const auto& h : v["host"]) u.host.push_back(h.get<std::string>());
            u.scaleM = std::max(0.5, v.value("scale_m", u.scaleM));
            u.threshold = v.value("threshold", u.threshold);
            if (v.contains("depth_m") && v["depth_m"].is_array() && v["depth_m"].size() == 2) {
                u.depthFrom = v["depth_m"][0].get<double>();
                u.depthTo = v["depth_m"][1].get<double>();
            }
            c.veins.push_back(u);
        }
    }
    return c;
}

int UnderConfig::idOf(const std::string& id) const {
    auto it = index.find(id);
    return it == index.end() ? -1 : it->second;
}
const UnderMaterial& UnderConfig::mat(int id) const {
    if (id < 0 || id >= static_cast<int>(materials.size())) return materials.front();
    return materials[static_cast<std::size_t>(id)];
}
const UnderStrata& UnderConfig::strataOf(const std::string& biome) const {
    static const UnderStrata fallback;
    auto it = strata.find(biome);
    if (it != strata.end()) return it->second;
    it = strata.find("_default");
    return it != strata.end() ? it->second : fallback;
}

const UnderConfig& underConfig(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<UnderConfig>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/underground.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<UnderConfig>(UnderConfig::fromJson(j));
    }
    return *slot;
}

// --- the geology -----------------------------------------------------------------------------

double underSurfaceZ(const World& w, Vec2 p) { return reliefHeightAt(w, p); }

UnderColumn underColumn(const World& w, Vec2 p) {
    const UnderConfig& cfg = underConfig(w);
    const Underground& u = w.underground();
    if (!u.beltKnown) {
        u.belt = localBelt(w);
        u.beltKnown = true;
    }
    const std::string& biome = w.map().biomeAt(p);
    const UnderStrata& st = cfg.strataOf(biome);
    UnderColumn c;
    c.surfaceZ = underSurfaceZ(w, p);
    // the layers' thickness wanders a little, the same at every depth of a column
    double n = noise3(w.seed() ^ 0x5157A7AULL, p.x / cfg.noiseScaleM, p.y / cfg.noiseScaleM, 0.5) * 2.0 - 1.0;
    double soil = std::max(0.0, st.soilM + n * cfg.noiseM * 0.5);
    double loose = std::max(soil, st.looseM + n * cfg.noiseM);
    c.soilEndZ = c.surfaceZ - soil;
    c.looseEndZ = c.surfaceZ - loose;
    c.soil = std::max(0, cfg.idOf("soil"));
    c.loose = std::max(0, cfg.idOf(st.loose));
    std::string bed = st.bedrock;
    auto bt = cfg.belts.find(u.belt);
    if (bt != cfg.belts.end() && !bt->second.bedrock.empty() && (biome != "mountain" || bt->second.mountainToo))
        bed = bt->second.bedrock;
    c.bedrock = std::max(0, cfg.idOf(bed));
    return c;
}

namespace {

int geologyAt(const World& w, const UnderConfig& cfg, const UnderColumn& col, VoxPos v) {
    double z = voxelCentreZ(v);
    if (z >= col.surfaceZ) return 0;
    if (caveAir(w, v)) return 0;   // LR-310: a natural cave runs here
    if (z >= col.soilEndZ) return col.soil;
    if (z >= col.looseEndZ) return col.loose;
    double depth = col.surfaceZ - z;
    const std::string& host = cfg.mat(col.bedrock).id;
    Vec2 c = voxelCentreXY(v);
    for (const UnderVein& vein : cfg.veins) {
        if (depth < vein.depthFrom || depth > vein.depthTo) continue;
        if (!vein.host.empty() && std::find(vein.host.begin(), vein.host.end(), host) == vein.host.end()) continue;
        int id = cfg.idOf(vein.material);
        if (id <= 0) continue;
        double n = noise3(w.seed() ^ strSeed(vein.material), c.x / vein.scaleM, c.y / vein.scaleM, z / vein.scaleM);
        if (n > vein.threshold) return id;
    }
    return col.bedrock;
}

VoxChunk& chunkFor(World& w, int cx, int cy, int cz) {
    Underground& u = w.underground();
    std::int64_t key = voxChunkKey(cx, cy, cz);
    auto it = u.chunks.find(key);
    if (it != u.chunks.end()) return it->second;
    VoxChunk ch;
    ch.cx = cx;
    ch.cy = cy;
    ch.cz = cz;
    const UnderConfig& cfg = underConfig(w);
    for (int ly = 0; ly < kVoxChunk; ++ly)
        for (int lx = 0; lx < kVoxChunk; ++lx) {
            VoxPos col{cx * kVoxChunk + lx, cy * kVoxChunk + ly, 0};
            UnderColumn c = underColumn(w, voxelCentreXY(col));
            for (int lz = 0; lz < kVoxChunk; ++lz) {
                VoxPos v{col.x, col.y, cz * kVoxChunk + lz};
                ch.mat[static_cast<std::size_t>(idxIn(lx, ly, lz))] = static_cast<std::uint8_t>(geologyAt(w, cfg, c, v));
            }
        }
    ch.state.fill(kVoxWhole);
    return u.chunks.emplace(key, ch).first->second;
}

const VoxChunk* chunkAt(const World& w, VoxPos v, int& idx) {
    int cx = floorDiv(v.x, kVoxChunk), cy = floorDiv(v.y, kVoxChunk), cz = floorDiv(v.z, kVoxChunk);
    auto it = w.underground().chunks.find(voxChunkKey(cx, cy, cz));
    if (it == w.underground().chunks.end()) return nullptr;
    idx = idxIn(v.x - cx * kVoxChunk, v.y - cy * kVoxChunk, v.z - cz * kVoxChunk);
    return &it->second;
}

void touched(Underground& u, int cx, int cy, int cz) {
    ++u.version;
    u.chunkVersion[voxChunkKey(cx, cy, cz)] = u.version;
    // LR-307: the vault physics reads this chunk and its stored neighbours next pass
    u.watch.insert(voxChunkKey(cx, cy, cz));
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            if (!ox && !oy) continue;
            std::int64_t k = voxChunkKey(cx + ox, cy + oy, cz);
            if (u.chunks.count(k)) u.watch.insert(k);
        }
}

} // namespace

int baseVoxelIn(const World& w, const UnderColumn& col, VoxPos v) { return geologyAt(w, underConfig(w), col, v); }
int storedVoxel(const World& w, VoxPos v) {
    int i = 0;
    if (const VoxChunk* ch = chunkAt(w, v, i)) return ch->mat[static_cast<std::size_t>(i)];
    return -1;
}
int baseVoxel(const World& w, VoxPos v) {
    return geologyAt(w, underConfig(w), underColumn(w, voxelCentreXY(v)), v);
}
int voxelMat(const World& w, VoxPos v) {
    int i = 0;
    if (const VoxChunk* ch = chunkAt(w, v, i)) return ch->mat[static_cast<std::size_t>(i)];
    return baseVoxel(w, v);
}
int voxelState(const World& w, VoxPos v) {
    int i = 0;
    if (const VoxChunk* ch = chunkAt(w, v, i)) return ch->state[static_cast<std::size_t>(i)];
    return kVoxWhole;
}
bool voxelSolid(const World& w, VoxPos v) { return underConfig(w).mat(voxelMat(w, v)).solid; }

// --- writing ---------------------------------------------------------------------------------

void setVoxel(World& w, VoxPos v, int mat, int state) {
    int cx = floorDiv(v.x, kVoxChunk), cy = floorDiv(v.y, kVoxChunk), cz = floorDiv(v.z, kVoxChunk);
    VoxChunk& ch = chunkFor(w, cx, cy, cz);
    auto i = static_cast<std::size_t>(idxIn(v.x - cx * kVoxChunk, v.y - cy * kVoxChunk, v.z - cz * kVoxChunk));
    ch.mat[i] = static_cast<std::uint8_t>(std::clamp(mat, 0, 255));
    ch.state[i] = static_cast<std::uint8_t>(std::clamp(state, 0, 255));
    touched(w.underground(), cx, cy, cz);
}

std::map<int, int> digBox(World& w, VoxPos lo, VoxPos hi) {
    std::map<int, int> out;
    const UnderConfig& cfg = underConfig(w);
    for (int z = std::min(lo.z, hi.z); z <= std::max(lo.z, hi.z); ++z)
        for (int y = std::min(lo.y, hi.y); y <= std::max(lo.y, hi.y); ++y)
            for (int x = std::min(lo.x, hi.x); x <= std::max(lo.x, hi.x); ++x) {
                VoxPos v{x, y, z};
                int m = voxelMat(w, v);
                if (m == 0) continue;
                if (cfg.mat(m).solid) ++out[m];
                setVoxel(w, v, 0, kVoxWhole);
            }
    return out;
}

int fillBox(World& w, VoxPos lo, VoxPos hi, int mat) {
    int n = 0;
    const UnderConfig& cfg = underConfig(w);
    for (int z = std::min(lo.z, hi.z); z <= std::max(lo.z, hi.z); ++z)
        for (int y = std::min(lo.y, hi.y); y <= std::max(lo.y, hi.y); ++y)
            for (int x = std::min(lo.x, hi.x); x <= std::max(lo.x, hi.x); ++x) {
                VoxPos v{x, y, z};
                if (cfg.mat(voxelMat(w, v)).solid) continue;
                setVoxel(w, v, mat, kVoxWhole);
                ++n;
            }
    return n;
}

std::map<std::string, int> underYields(const World& w, const std::map<int, int>& dug) {
    const UnderConfig& cfg = underConfig(w);
    std::map<std::string, double> acc;
    const double voxM3 = kVoxM * kVoxM * kVoxM;
    for (const auto& [id, n] : dug) {
        const UnderMaterial& m = cfg.mat(id);
        if (m.yields.empty() || m.perM3 <= 0.0) continue;
        acc[m.yields] += m.perM3 * voxM3 * n;
    }
    std::map<std::string, int> out;
    for (const auto& [k, v] : acc) {
        int n = static_cast<int>(std::floor(v + 1e-9));
        if (n > 0) out[k] = n;
    }
    return out;
}

// --- the save --------------------------------------------------------------------------------

namespace {

template <std::size_t N>
Json rleArr(const std::array<std::uint8_t, N>& v) {
    Json a = Json::array();
    for (std::size_t i = 0; i < N;) {
        std::size_t k = i;
        while (k < N && v[k] == v[i]) ++k;
        a.push_back(v[i]);
        a.push_back(k - i);
        i = k;
    }
    return a;
}
template <std::size_t N>
void unrleArr(const Json& a, std::array<std::uint8_t, N>& out, std::uint8_t fill) {
    out.fill(fill);
    std::size_t at = 0;
    for (std::size_t i = 0; i + 1 < a.size() && at < N; i += 2) {
        auto val = a[i].get<std::uint8_t>();
        std::size_t n = std::min(a[i + 1].get<std::size_t>(), N - at);
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(at), out.begin() + static_cast<std::ptrdiff_t>(at + n), val);
        at += n;
    }
}

} // namespace

Json Underground::toJson() const {
    Json cs = Json::array();
    for (const auto& [k, c] : chunks)
        cs.push_back({{"c", {c.cx, c.cy, c.cz}}, {"mat", rleArr(c.mat)}, {"state", rleArr(c.state)}});
    Json out = {{"chunks", std::move(cs)}};
    if (!watch.empty()) out["watch"] = watch;   // LR-307
    if (!buried.empty()) {   // LR-309
        Json b = Json::array();
        for (const auto& [id, t] : buried) b.push_back({id, t});
        out["buried"] = std::move(b);
    }
    if (!digs.empty()) {   // LR-308
        Json ds = Json::array();
        for (const auto& [id, d] : digs)
            ds.push_back({{"site", d.site}, {"family", d.family}, {"kind", d.kind},
                          {"lo", {d.lo.x, d.lo.y, d.lo.z}}, {"hi", {d.hi.x, d.hi.y, d.hi.z}},
                          {"done", d.done}, {"carry", d.carry}});
        out["digs"] = std::move(ds);
    }
    if (!works.empty()) {   // LR-310
        Json ws = Json::array();
        for (const UnderWork& x : works) ws.push_back(underWorkToJson(x));
        out["works"] = std::move(ws);
    }
    if (!worked.empty()) out["worked"] = worked;
    return out;
}

void Underground::fromJson(const Json& j) {
    chunks.clear();
    chunkVersion.clear();
    beltKnown = false;
    caves.reset();
    watch.clear();
    if (j.contains("watch")) watch = j["watch"].get<std::set<std::int64_t>>();
    buried.clear();
    for (const auto& b : j.value("buried", Json::array()))   // LR-309
        if (b.is_array() && b.size() == 2) buried[b[0].get<EntityId>()] = b[1].get<Tick>();
    works.clear();   // LR-310
    for (const auto& wj : j.value("works", Json::array())) works.push_back(underWorkFromJson(wj));
    worked.clear();
    if (j.contains("worked")) worked = j["worked"].get<std::set<EntityId>>();
    digs.clear();
    for (const auto& dj : j.value("digs", Json::array())) {   // LR-308
        DigPlan d;
        d.site = dj.value("site", kNone);
        d.family = dj.value("family", kNone);
        d.kind = dj.value("kind", std::string("pit"));
        d.lo = {dj["lo"][0].get<int>(), dj["lo"][1].get<int>(), dj["lo"][2].get<int>()};
        d.hi = {dj["hi"][0].get<int>(), dj["hi"][1].get<int>(), dj["hi"][2].get<int>()};
        d.done = dj.value("done", 0LL);
        d.carry = dj.value("carry", std::map<std::string, double>{});
        digs[d.site] = d;
    }
    if (!j.contains("chunks")) return;
    for (const auto& cj : j["chunks"]) {
        VoxChunk c;
        c.cx = cj["c"][0].get<int>();
        c.cy = cj["c"][1].get<int>();
        c.cz = cj["c"][2].get<int>();
        unrleArr(cj["mat"], c.mat, 0);
        unrleArr(cj["state"], c.state, kVoxWhole);
        std::int64_t key = voxChunkKey(c.cx, c.cy, c.cz);
        chunks.emplace(key, c);
        chunkVersion[key] = ++version;
    }
}

} // namespace lr::sim
