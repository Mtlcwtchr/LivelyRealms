#include "sim/cave_gen.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

#include "sim/bestiary.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

struct CaveKind {
    std::string id;
    std::vector<std::string> host;
    double chance = 0.0;
    int segLo = 3, segHi = 6;
    double segMLo = 6.0, segMHi = 12.0;
    double rLo = 1.0, rHi = 1.5, tall = 1.0, slope = 0.2;
    int hallsLo = 0, hallsHi = 1;
    double hallLo = 2.0, hallHi = 3.0, hallTall = 0.7;
    double depthLo = 2.0, depthHi = 12.0;
    double mouthChance = 0.5;
};
struct CaveRules {
    double cellM = 64.0, marginM = 6.0, roofMinM = 3.0, spanShare = 0.4, hallSpanShare = 0.8;
    double aditMaxCoverM = 2.0, aditSlope = 0.8, sinkholeShare = 0.5, sinkholeR = 1.0;
    std::vector<CaveKind> kinds;
    std::map<std::string, double> belts, biomes;
};

void pair(const Json& j, const char* key, double& lo, double& hi) {
    if (j.contains(key) && j[key].is_array() && j[key].size() == 2) {
        lo = j[key][0].get<double>();
        hi = j[key][1].get<double>();
    }
}
void ipair(const Json& j, const char* key, int& lo, int& hi) {
    if (j.contains(key) && j[key].is_array() && j[key].size() == 2) {
        lo = j[key][0].get<int>();
        hi = j[key][1].get<int>();
    }
}

CaveRules rulesFromJson(const Json& j) {
    CaveRules r;
    r.cellM = std::max(16.0, j.value("cell_m", r.cellM));
    r.marginM = j.value("margin_m", r.marginM);
    r.roofMinM = j.value("roof_min_m", r.roofMinM);
    r.spanShare = j.value("span_share", r.spanShare);
    r.hallSpanShare = j.value("hall_span_share", r.hallSpanShare);
    const Json m = j.value("mouth", Json::object());
    r.aditMaxCoverM = m.value("adit_max_cover_m", r.aditMaxCoverM);
    r.aditSlope = m.value("adit_slope", r.aditSlope);
    r.sinkholeShare = m.value("sinkhole_share", r.sinkholeShare);
    r.sinkholeR = m.value("sinkhole_r_m", r.sinkholeR);
    const Json kinds = j.value("kinds", Json::array());
    for (const auto& kj : kinds) {
        CaveKind k;
        k.id = kj.value("id", std::string());
        k.host = kj.value("host", std::vector<std::string>{});
        k.chance = kj.value("chance", 0.0);
        ipair(kj, "segments", k.segLo, k.segHi);
        pair(kj, "segment_m", k.segMLo, k.segMHi);
        pair(kj, "radius_m", k.rLo, k.rHi);
        k.tall = kj.value("tall", 1.0);
        k.slope = kj.value("slope", k.slope);
        ipair(kj, "halls", k.hallsLo, k.hallsHi);
        pair(kj, "hall_m", k.hallLo, k.hallHi);
        k.hallTall = kj.value("hall_tall", k.hallTall);
        pair(kj, "depth_m", k.depthLo, k.depthHi);
        k.mouthChance = kj.value("mouth_chance", k.mouthChance);
        if (!k.id.empty()) r.kinds.push_back(std::move(k));
    }
    const Json belts = j.value("belts", Json::object()), biomes = j.value("biomes", Json::object());
    for (const auto& [b, v] : belts.items())
        if (v.is_number()) r.belts[b] = v.get<double>();
    for (const auto& [b, v] : biomes.items())
        if (v.is_number()) r.biomes[b] = v.get<double>();
    return r;
}

const CaveRules& caveRules(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<CaveRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/caves.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<CaveRules>(rulesFromJson(j));
    }
    return *slot;
}

// distance² from a point to a segment, in the part's stretched space (z / tall)
double partD2(const CavePart& p, double x, double y, double z) {
    const double az = p.az / p.tall, bz = p.bz / p.tall, pz = z / p.tall;
    const double vx = p.bx - p.ax, vy = p.by - p.ay, vz = bz - az;
    const double wx = x - p.ax, wy = y - p.ay, wz = pz - az;
    const double vv = vx * vx + vy * vy + vz * vz;
    double t = vv > 1e-12 ? (wx * vx + wy * vy + wz * vz) / vv : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const double dx = wx - vx * t, dy = wy - vy * t, dz = wz - vz * t;
    return dx * dx + dy * dy + dz * dz;
}

struct Node {
    double x, y, z;
};

std::unique_ptr<CaveSite> makeCave(const World& w, int gx, int gy) {
    const CaveRules& R = caveRules(w);
    if (R.kinds.empty()) return nullptr;
    const UnderConfig& cfg = underConfig(w);
    Rng rng(hashCombine(hashCombine(w.seed() ^ 0xCA7E5ULL, static_cast<std::uint64_t>(gx)), static_cast<std::uint64_t>(gy)));
    const double ox = gx * R.cellM, oy = gy * R.cellM;
    const double lo = R.marginM, hi = R.cellM - R.marginM;
    if (hi - lo < 8.0) return nullptr;
    const double sizeM = w.map().sizeM;
    Vec2 p0{ox + rng.range(lo + 4.0, hi - 4.0), oy + rng.range(lo + 4.0, hi - 4.0)};
    if (sizeM > 0.0 && (p0.x < 0.0 || p0.y < 0.0 || p0.x > sizeM || p0.y > sizeM)) return nullptr;
    const UnderColumn c0 = underColumn(w, p0);
    const std::string& host = cfg.mat(c0.bedrock).id;
    const CaveKind* kind = nullptr;
    for (const CaveKind& k : R.kinds)
        if (std::find(k.host.begin(), k.host.end(), host) != k.host.end()) {
            kind = &k;
            break;
        }
    if (!kind) return nullptr;
    double chance = kind->chance;
    if (auto it = R.belts.find(w.underground().belt); it != R.belts.end()) chance *= it->second;
    if (auto it = R.biomes.find(w.map().biomeAt(p0)); it != R.biomes.end()) chance *= it->second;
    if (!rng.chance(chance)) return nullptr;

    const double span = cfg.mat(c0.bedrock).spanM;
    const double rHi = std::min(kind->rHi, span * R.spanShare);
    const double rLo = std::min(kind->rLo, rHi);
    if (rHi < 0.75) return nullptr;   // the rock holds no passage one could walk
    auto ceilingAt = [&](double x, double y) { return underColumn(w, {x, y}).looseEndZ - R.roofMinM; };

    auto site = std::make_unique<CaveSite>();
    site->kind = kind->id;
    site->gx = gx;
    site->gy = gy;
    // the walk
    const double r0 = rng.range(rLo, rHi);
    std::vector<Node> nodes;
    std::vector<double> radii;
    nodes.push_back({p0.x, p0.y, ceilingAt(p0.x, p0.y) - r0 * kind->tall - rng.range(kind->depthLo, kind->depthHi)});
    double heading = rng.range(0.0, kTwoPi);
    const int segs = rng.irange(kind->segLo, kind->segHi);
    for (int i = 0; i < segs; ++i) {
        const double len = rng.range(kind->segMLo, kind->segMHi);
        heading += rng.range(-0.8, 0.8);
        const Node a = nodes.back();
        double x = a.x + std::cos(heading) * len, y = a.y + std::sin(heading) * len;
        if (x < ox + lo || x > ox + hi || y < oy + lo || y > oy + hi) {
            heading += kTwoPi * 0.5 + rng.range(-0.6, 0.6);   // the cell's edge turns it back
            x = std::clamp(x, ox + lo, ox + hi);
            y = std::clamp(y, oy + lo, oy + hi);
        }
        const double r = rng.range(rLo, rHi);
        double z = a.z + len * rng.range(-kind->slope, kind->slope);
        z = std::min(z, ceilingAt(x, y) - r * kind->tall);
        nodes.push_back({x, y, z});
        radii.push_back(r);
        site->parts.push_back({a.x, a.y, a.z, x, y, z, r, kind->tall});
    }
    // halls on its nodes: flattened domes with their floor at the passage's floor
    const int halls = rng.irange(kind->hallsLo, kind->hallsHi);
    const double hallMax = span * R.hallSpanShare;
    for (int h = 0; h < halls && !nodes.empty(); ++h) {
        const std::size_t i = static_cast<std::size_t>(rng.irange(0, static_cast<int>(nodes.size()) - 1));
        const Node& n = nodes[i];
        const double r = radii.empty() ? r0 : radii[std::min(i, radii.size() - 1)];
        const double floor = n.z - r * kind->tall;
        double R2 = std::min(rng.range(kind->hallLo, kind->hallHi), hallMax);
        R2 = std::min(R2, (ceilingAt(n.x, n.y) - floor) / (2.0 * kind->hallTall));
        if (R2 < r) continue;
        const double cz = floor + R2 * kind->hallTall;
        site->parts.push_back({n.x, n.y, cz, n.x, n.y, cz, R2, kind->hallTall});
        site->halls.push_back({{n.x, n.y}, cz, R2, 0.0});
    }
    if (site->halls.empty()) {   // the widest spot of the passage is its hall
        const Node& n = nodes.front();
        site->halls.push_back({{n.x, n.y}, n.z, r0 * kind->tall, 0.0});
    }
    // the mouth
    if (rng.chance(kind->mouthChance)) {
        const Node& n = nodes.front();
        const UnderColumn cn = underColumn(w, {n.x, n.y});
        const double cover = cn.surfaceZ - cn.looseEndZ;
        const bool sink = rng.chance(R.sinkholeShare);
        if (!sink && cover <= R.aditMaxCoverM) {
            // a sloping adit out, away from the first passage; the cell's edge turns it
            double hd = nodes.size() > 1 ? std::atan2(n.y - nodes[1].y, n.x - nodes[1].x) : rng.range(0.0, kTwoPi);
            Node a = n;
            std::vector<CavePart> adit;
            const double r = std::max(1.0, rLo);
            bool out = false;
            for (int step = 0; step < 40 && !out; ++step) {
                const double len = 2.0;
                Node b{};
                bool inside = false;
                for (int turn = 0; turn < 4 && !inside; ++turn) {
                    b = {a.x + std::cos(hd) * len, a.y + std::sin(hd) * len, a.z + len * R.aditSlope};
                    inside = b.x >= ox + lo && b.x <= ox + hi && b.y >= oy + lo && b.y <= oy + hi;
                    if (!inside) hd += kTwoPi * 0.25;
                }
                if (!inside) break;
                adit.push_back({a.x, a.y, a.z, b.x, b.y, b.z, r, 1.0});
                a = b;
                out = b.z - r > underColumn(w, {b.x, b.y}).surfaceZ;
            }
            if (out) {
                site->parts.insert(site->parts.end(), adit.begin(), adit.end());
                site->mouth = "adit";
                site->mouthAt = {a.x, a.y};
            }
        } else if (sink) {
            // a sinkhole: straight down from the surface into the first hall (no way in, light in)
            const CaveHall& h = site->halls.front();
            const double top = underColumn(w, h.at).surfaceZ + 1.0;
            site->parts.push_back({h.at.x, h.at.y, h.z, h.at.x, h.at.y, top, R.sinkholeR, 1.0});
            site->mouth = "sinkhole";
            site->mouthAt = h.at;
        }
    }
    // bounds
    site->lox = site->loy = site->loz = 1e18;
    site->hix = site->hiy = site->hiz = -1e18;
    for (const CavePart& p : site->parts) {
        const double rz = p.r * p.tall;
        site->lox = std::min({site->lox, p.ax - p.r, p.bx - p.r});
        site->loy = std::min({site->loy, p.ay - p.r, p.by - p.r});
        site->loz = std::min({site->loz, p.az - rz, p.bz - rz});
        site->hix = std::max({site->hix, p.ax + p.r, p.bx + p.r});
        site->hiy = std::max({site->hiy, p.ay + p.r, p.by + p.r});
        site->hiz = std::max({site->hiz, p.az + rz, p.bz + rz});
    }
    // where one stands in each hall: the lowest empty voxel under its centre
    for (CaveHall& h : site->halls) {
        VoxPos v = voxelOf(h.at, h.z);
        while (v.z > -100000 && site->air(voxelCentreXY(v).x, voxelCentreXY(v).y, voxelCentreZ({v.x, v.y, v.z - 1}))) --v.z;
        h.floorZ = v.z * kVoxM;
    }
    return site;
}

} // namespace

bool CaveSite::air(double x, double y, double z) const {
    if (x < lox || x > hix || y < loy || y > hiy || z < loz || z > hiz) return false;
    for (const CavePart& p : parts)
        if (partD2(p, x, y, z) <= p.r * p.r) return true;
    return false;
}

struct CaveCache {
    std::mutex mu;
    std::map<std::pair<int, int>, std::unique_ptr<CaveSite>> cells;
};
std::shared_ptr<CaveCache> makeCaveCache() { return std::make_shared<CaveCache>(); }

double caveCellM(const World& w) { return caveRules(w).cellM; }

const CaveSite* caveOfCell(const World& w, int gx, int gy) {
    static std::mutex make;
    std::shared_ptr<CaveCache> cache;
    {
        std::lock_guard<std::mutex> lock(make);
        const Underground& u = w.underground();
        if (!u.caves) u.caves = makeCaveCache();
        cache = u.caves;
    }
    {
        std::lock_guard<std::mutex> lock(cache->mu);
        auto it = cache->cells.find({gx, gy});
        if (it != cache->cells.end()) return it->second.get();
    }
    // made outside the lock (it reads the relief and the geology's columns); the first one stays
    std::unique_ptr<CaveSite> site = makeCave(w, gx, gy);
    std::lock_guard<std::mutex> lock(cache->mu);
    auto [it, fresh] = cache->cells.emplace(std::make_pair(gx, gy), std::move(site));
    (void)fresh;
    return it->second.get();
}

bool caveAir(const World& w, VoxPos v) {
    const double cell = caveCellM(w);
    const Vec2 c = voxelCentreXY(v);
    const int gx = static_cast<int>(std::floor(c.x / cell)), gy = static_cast<int>(std::floor(c.y / cell));
    const CaveSite* s = caveOfCell(w, gx, gy);
    return s && s->air(c.x, c.y, voxelCentreZ(v));
}

std::vector<const CaveSite*> cavesNear(const World& w, Vec2 p, double r) {
    const double cell = caveCellM(w);
    std::vector<const CaveSite*> out;
    const int x0 = static_cast<int>(std::floor((p.x - r) / cell)), x1 = static_cast<int>(std::floor((p.x + r) / cell));
    const int y0 = static_cast<int>(std::floor((p.y - r) / cell)), y1 = static_cast<int>(std::floor((p.y + r) / cell));
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx) {
            const double cx = (gx + 0.5) * cell, cy = (gy + 0.5) * cell;
            if (dist(p, {cx, cy}) > r + cell * 0.71) continue;
            if (const CaveSite* s = caveOfCell(w, gx, gy)) out.push_back(s);
        }
    return out;
}

std::vector<DenPlace> densNear(const World& w, Vec2 p, double r) {
    std::vector<DenPlace> out;
    for (const CaveSite* s : cavesNear(w, p, r))
        for (const CaveHall& h : s->halls) {
            if (dist(p, h.at) > r) continue;
            DenPlace d;
            d.kind = "cave";
            d.at = h.at;
            d.floorZ = h.floorZ;
            d.r = h.r;
            d.open = s->mouth == "adit";
            d.mouthAt = s->mouthAt;
            out.push_back(d);
        }
    for (const UnderWork& x : w.underground().works) {   // the hollows people cut
        if (dist(p, x.at) > r) continue;
        DenPlace d;
        d.kind = x.kind;
        d.at = x.at;
        d.floorZ = x.floorZ;
        d.r = x.r;
        d.open = true;
        d.mouthAt = x.mouthAt;
        out.push_back(d);
    }
    return out;
}

} // namespace lr::sim
