#include "sim/collapse.hpp"
#include "sim/under_works.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

#include "sim/data_fs.hpp"
#include "sim/under_nav.hpp"
#include "sim/underground_dig.hpp"
#include "sim/world.hpp"
#include "sim/world_fields.hpp"

namespace lr::sim {

namespace {

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

std::int64_t chunkKeyOf(VoxPos v) {
    return voxChunkKey(floorDiv(v.x, kVoxChunk), floorDiv(v.y, kVoxChunk), floorDiv(v.z, kVoxChunk));
}
void chunkOfKey(const Underground& u, std::int64_t key, int& cx, int& cy, int& cz) {
    auto it = u.chunks.find(key);
    if (it != u.chunks.end()) {
        cx = it->second.cx;
        cy = it->second.cy;
        cz = it->second.cz;
        return;
    }
    auto un = [](std::uint64_t p) { return static_cast<int>(p & 0x1FFFFFu) - (1 << 20); };
    auto k = static_cast<std::uint64_t>(key);
    cx = un(k);
    cy = un(k >> 21);
    cz = un(k >> 42);
}

// A box of voxels read once (materials), so a pass does not look each one up again.
struct VoxBox {
    VoxPos lo;
    int nx = 0, ny = 0, nz = 0;
    std::vector<std::uint8_t> mat;
    int at(int x, int y, int z) const { return mat[static_cast<std::size_t>((z * ny + y) * nx + x)]; }
};
VoxBox readBox(const World& w, VoxPos lo, int nx, int ny, int nz) {
    VoxBox b;
    b.lo = lo;
    b.nx = nx;
    b.ny = ny;
    b.nz = nz;
    b.mat.resize(static_cast<std::size_t>(nx * ny * nz));
    // a column's geology is read once, and only if some voxel of it is not stored
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            bool haveCol = false;
            UnderColumn col;
            for (int z = 0; z < nz; ++z) {
                VoxPos v{lo.x + x, lo.y + y, lo.z + z};
                int m = storedVoxel(w, v);
                if (m < 0) {
                    if (!haveCol) {
                        col = underColumn(w, voxelCentreXY(v));
                        haveCol = true;
                    }
                    m = baseVoxelIn(w, col, v);
                }
                b.mat[static_cast<std::size_t>((z * ny + y) * nx + x)] = static_cast<std::uint8_t>(m);
            }
        }
    return b;
}

} // namespace

UnderPhysics UnderPhysics::fromJson(const Json& j) {
    UnderPhysics p;
    if (!j.is_object()) return p;
    p.crackPerHour = j.value("crack_per_hour", p.crackPerHour);
    p.roofFullM = std::max(kVoxM, j.value("roof_full_m", p.roofFullM));
    p.thinRoofMin = std::clamp(j.value("thin_roof_min", p.thinRoofMin), 0.05, 1.0);
    p.wetWeakens = std::clamp(j.value("wet_weakens", p.wetWeakens), 0.0, 0.95);
    p.sinkWithinM = j.value("sink_within_m", p.sinkWithinM);
    p.rotPerDay = j.value("rot_per_day", p.rotPerDay);
    p.maxScanChunks = std::max(1, j.value("max_scan_chunks", p.maxScanChunks));
    return p;
}

const UnderPhysics& underPhysics(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<UnderPhysics>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/underground.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<UnderPhysics>(UnderPhysics::fromJson(j.value("physics", Json::object())));
    }
    return *slot;
}

std::vector<RoofLoad> roofLoads(const World& w, int cx, int cy, int cz) {
    const UnderConfig& cfg = underConfig(w);
    const UnderPhysics& ph = underPhysics(w);
    const int full = static_cast<int>(std::ceil(ph.roofFullM / kVoxM));
    // the chunk and its ring in the plan; above it as much as a full roof needs
    VoxPos lo{(cx - 1) * kVoxChunk, (cy - 1) * kVoxChunk, cz * kVoxChunk};
    const int nx = 3 * kVoxChunk, ny = 3 * kVoxChunk, nz = kVoxChunk + full + 1;
    VoxBox box = readBox(w, lo, nx, ny, nz);
    auto solid = [&](int x, int y, int z) { return cfg.mat(box.at(x, y, z)).solid; };
    std::vector<RoofLoad> out;
    std::vector<double> dist(static_cast<std::size_t>(nx * ny));
    const double kInf = 1e9, d1 = 1.0, d2 = std::sqrt(2.0);
    for (int z = 0; z < kVoxChunk; ++z) {
        // is there a roof in this layer at all?
        bool any = false;
        for (int y = kVoxChunk; y < 2 * kVoxChunk && !any; ++y)
            for (int x = kVoxChunk; x < 2 * kVoxChunk && !any; ++x)
                any = !solid(x, y, z) && solid(x, y, z + 1);
        if (!any) continue;
        // distance (voxels) over the empty cells of the layer to what carries: a solid
        // voxel of the layer (wall, pillar, post); a support spreading (support_radius_m) starts below 0
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                double& d = dist[static_cast<std::size_t>(y * nx + x)];
                if (solid(x, y, z)) {
                    d = -cfg.mat(box.at(x, y, z)).supportRadiusM / kVoxM;
                } else {
                    d = (x == 0 || y == 0 || x == nx - 1 || y == ny - 1) ? 0.0 : kInf;   // the ring's edge carries
                }
            }
        auto relax = [&](int x, int y, int ox, int oy, double c) {
            int qx = x + ox, qy = y + oy;
            if (qx < 0 || qy < 0 || qx >= nx || qy >= ny) return;
            double& d = dist[static_cast<std::size_t>(y * nx + x)];
            d = std::min(d, dist[static_cast<std::size_t>(qy * nx + qx)] + c);
        };
        for (int pass = 0; pass < 2; ++pass) {   // two chamfer sweeps each way settle a plan this size
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    if (solid(x, y, z)) continue;
                    relax(x, y, -1, 0, d1);
                    relax(x, y, 0, -1, d1);
                    relax(x, y, -1, -1, d2);
                    relax(x, y, 1, -1, d2);
                }
            for (int y = ny - 1; y >= 0; --y)
                for (int x = nx - 1; x >= 0; --x) {
                    if (solid(x, y, z)) continue;
                    relax(x, y, 1, 0, d1);
                    relax(x, y, 0, 1, d1);
                    relax(x, y, 1, 1, d2);
                    relax(x, y, -1, 1, d2);
                }
        }
        for (int y = kVoxChunk; y < 2 * kVoxChunk; ++y)
            for (int x = kVoxChunk; x < 2 * kVoxChunk; ++x) {
                if (solid(x, y, z) || !solid(x, y, z + 1)) continue;
                VoxPos roof{lo.x + x, lo.y + y, lo.z + z + 1};
                const UnderMaterial& rm = cfg.mat(box.at(x, y, z + 1));
                int thick = 0;
                while (thick < full && z + 1 + thick < nz && solid(x, y, z + 1 + thick)) ++thick;
                double tf = ph.thinRoofMin + (1.0 - ph.thinRoofMin) * std::min(1.0, thick * kVoxM / ph.roofFullM);
                double wet = fieldAt(w, Field::moisture, voxelCentreXY(roof));
                double crack = 0.5 + 0.5 * voxelState(w, roof) / 255.0;
                RoofLoad l;
                l.roof = roof;
                double d = dist[static_cast<std::size_t>(y * nx + x)];
                l.distM = std::max(0.0, (d - 0.5) * kVoxM);
                l.spanM = rm.spanM * tf * (1.0 - ph.wetWeakens * wet) * crack;
                l.overload = l.spanM > 0.0 ? (2.0 * l.distM + kVoxM) / l.spanM : 99.0;
                out.push_back(l);
            }
    }
    return out;
}

void underTouched(World& w, VoxPos v) { w.underground().watch.insert(chunkKeyOf(v)); }

namespace {

// The dome over a roof voxel that gave way comes down as rubble on the floor under it.
Collapse bringDown(World& w, const RoofLoad& l) {
    const UnderConfig& cfg = underConfig(w);
    const UnderPhysics& ph = underPhysics(w);
    Collapse c;
    c.at = l.roof;
    int rad = std::max(1, static_cast<int>(std::lround(l.distM / kVoxM)));
    c.radiusM = (rad + 0.5) * kVoxM;
    int rubbleId = std::max(0, cfg.idOf("rubble"));
    double highest = -1e9;
    for (int oy = -rad; oy <= rad; ++oy)
        for (int ox = -rad; ox <= rad; ++ox) {
            double r = std::hypot(ox, oy);
            if (r > rad + 0.01) continue;
            VoxPos under{l.roof.x + ox, l.roof.y + oy, l.roof.z - 1};
            if (cfg.mat(voxelMat(w, under)).solid) continue;   // a wall or pillar here: it stands
            int h = std::max(1, static_cast<int>(std::lround(rad - r)) + 1);
            int fell = 0;
            for (int k = 0; k < h; ++k) {
                VoxPos v{under.x, under.y, l.roof.z + k};
                int m = voxelMat(w, v);
                if (!cfg.mat(m).solid) break;
                setVoxel(w, v, 0, kVoxWhole);
                ++fell;
                highest = std::max(highest, voxelCentreZ(v));
            }
            if (fell == 0) continue;
            c.fell += fell;
            // rubble on the floor of this column, up to where the roof was
            VoxPos f = under;
            while (f.z > under.z - 64 && !cfg.mat(voxelMat(w, {f.x, f.y, f.z - 1})).solid) --f.z;
            for (int k = 0; k < fell && f.z + k < l.roof.z; ++k) {
                setVoxel(w, {f.x, f.y, f.z + k}, rubbleId, kVoxWhole);
                ++c.rubble;
            }
        }
    Vec2 xy = voxelCentreXY(l.roof);
    if (c.fell > 0 && highest > -1e8 && underSurfaceZ(w, xy) - highest <= ph.sinkWithinM) {
        double area = 3.141592653589793 * (rad * kVoxM + 0.5) * (rad * kVoxM + 0.5);
        double sinkM = std::min(3.0, (c.fell - c.rubble) * kVoxM * kVoxM * kVoxM / std::max(area, 0.5) + 0.25);
        groundAdd(w, xy, rad * kVoxM + 0.5, -sinkM, false);
        c.sank = true;
    }
    for (int oz = -1; oz <= 1; ++oz)
        for (int oy = -1; oy <= 1; ++oy)
            for (int ox = -1; ox <= 1; ++ox)
                underTouched(w, {l.roof.x + ox * kVoxChunk, l.roof.y + oy * kVoxChunk, l.roof.z + oz * kVoxChunk});
    w.chronicle("under_collapse", {}, "chronicle.under_collapse",
                {{"x", xy.x}, {"y", xy.y}, {"z", voxelCentreZ(l.roof)}, {"fell", c.fell}, {"sank", c.sank}});
    return c;
}

void rot(World& w) {
    const UnderConfig& cfg = underConfig(w);
    const UnderPhysics& ph = underPhysics(w);
    std::vector<std::pair<VoxPos, int>> edits;
    for (const auto& [key, ch] : w.underground().chunks)
        for (int i = 0; i < kVoxPerChunk; ++i) {
            const UnderMaterial& m = cfg.mat(ch.mat[static_cast<std::size_t>(i)]);
            if (!m.rots) continue;
            VoxPos v{ch.cx * kVoxChunk + i % kVoxChunk, ch.cy * kVoxChunk + (i / kVoxChunk) % kVoxChunk,
                     ch.cz * kVoxChunk + i / (kVoxChunk * kVoxChunk)};
            double wet = fieldAt(w, Field::moisture, voxelCentreXY(v));
            int loss = static_cast<int>(std::lround(ph.rotPerDay * (0.25 + wet)));
            if (loss <= 0) continue;
            edits.push_back({v, ch.state[static_cast<std::size_t>(i)] - loss});
        }
    for (const auto& [v, s] : edits) {
        if (s <= 0)
            setVoxel(w, v, 0, kVoxWhole);
        else
            setVoxel(w, v, voxelMat(w, v), s);
        underTouched(w, v);
    }
}

} // namespace

std::vector<Collapse> underPhysicsPass(World& w) {
    std::vector<Collapse> out;
    Underground& u = w.underground();
    if (u.watch.empty()) return out;
    const UnderPhysics& ph = underPhysics(w);
    std::vector<std::int64_t> keys(u.watch.begin(), u.watch.end());
    if (static_cast<int>(keys.size()) > ph.maxScanChunks) keys.resize(static_cast<std::size_t>(ph.maxScanChunks));
    for (std::int64_t key : keys) {
        u.watch.erase(key);
        int cx = 0, cy = 0, cz = 0;
        chunkOfKey(u, key, cx, cy, cz);
        bool stressed = false;
        std::vector<RoofLoad> fall;
        for (const RoofLoad& l : roofLoads(w, cx, cy, cz)) {
            if (l.overload <= 1.0) continue;
            stressed = true;
            int loss = std::max(1, static_cast<int>(std::lround(ph.crackPerHour * (l.overload - 1.0))));
            int left = voxelState(w, l.roof) - loss;
            if (left <= 0)
                fall.push_back(l);
            else
                setVoxel(w, l.roof, voxelMat(w, l.roof), left);
        }
        // the worst first: the dome over it takes its neighbours with it
        std::sort(fall.begin(), fall.end(), [](const RoofLoad& a, const RoofLoad& b) {
            if (a.overload != b.overload) return a.overload > b.overload;
            return a.roof < b.roof;
        });
        for (const RoofLoad& l : fall)
            if (underConfig(w).mat(voxelMat(w, l.roof)).solid) out.push_back(bringDown(w, l));
        if (stressed) u.watch.insert(key);
    }
    return out;
}

std::vector<Collapse> undergroundTick(World& w) {
    if (w.now() % kTicksPerDay == 1) underWorksDaily(w);   // LR-310: crypts by the ways, traces of the past
    if (w.underground().empty()) return {};
    if (!w.underground().digs.empty()) digTick(w);   // LR-308: done digs leave
    if (w.now() % kTicksPerDay == 0 && w.now() > 0) rot(w);
    if (w.now() % (kTicksPerDay / 24) != 0) return {};
    std::vector<Collapse> fell = underPhysicsPass(w);
    underPeople(w, fell);   // LR-309: who it fell on, who is buried
    return fell;
}

void underShake(World& w, Vec2 at, double radiusM, int integrity) {
    const UnderConfig& cfg = underConfig(w);
    std::vector<std::pair<VoxPos, int>> edits;
    for (const auto& [key, ch] : w.underground().chunks)
        for (int i = 0; i < kVoxPerChunk; ++i) {
            const UnderMaterial& m = cfg.mat(ch.mat[static_cast<std::size_t>(i)]);
            if (!m.solid) continue;
            VoxPos v{ch.cx * kVoxChunk + i % kVoxChunk, ch.cy * kVoxChunk + (i / kVoxChunk) % kVoxChunk,
                     ch.cz * kVoxChunk + i / (kVoxChunk * kVoxChunk)};
            if (dist(voxelCentreXY(v), at) > radiusM) continue;
            if (cfg.mat(voxelMat(w, {v.x, v.y, v.z - 1})).solid) continue;   // only what hangs over empty
            edits.push_back({v, ch.state[static_cast<std::size_t>(i)] - integrity});
        }
    for (const auto& [v, s] : edits) {
        setVoxel(w, v, voxelMat(w, v), std::max(1, s));
        underTouched(w, v);
    }
}

} // namespace lr::sim
