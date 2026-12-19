// LR-378: the landscape over the core's continent (core_land.hpp).
#include "landscape/core_land.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>

#include "core/world/world_fields.hpp"
#include "landscape/internal.hpp"

namespace lr::landscape {
namespace cw = lr::core::world;

namespace {
// the core's flow directions (world_fields.hpp: 0..7)
constexpr int kDi[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int kDj[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr float kPi = 3.14159265f;
} // namespace

CoreLand::CoreLand(const Settings& s, std::uint32_t seed, std::shared_ptr<const cw::Fields> core,
                   std::function<float(double, double)> height, std::vector<KeepOut> keepOut, CoreLandOptions o)
    : settings_(s), seed_(seed), core_(std::move(core)), height_(std::move(height)), keepOut_(std::move(keepOut)), opt_(o) {
    buildRiverFloor();
    buildNetwork();
    buildBiomeCover();
}

// LR-395: from every river cell (the core's flow over river_q) outwards, breadth first over the core's grid: the
// nearest river's water and the distance to it, out to river_reach_m
void CoreLand::buildRiverFloor() {
    riverFloor_.clear(), riverDist_.clear();
    const auto& t = settings_.relief.terraces;
    if (!core_ || core_->n < 2 || t.riverQ <= 0) return;
    const cw::Fields& f = *core_;
    const int n = f.n;
    riverFloor_.assign(std::size_t(n) * n, 0.f);
    riverDist_.assign(std::size_t(n) * n, 1e9f);
    std::vector<int> q;
    for (int k = 0; k < n * n; ++k)
        if (f.discharge[k] >= t.riverQ && f.height[k] > 0) riverDist_[k] = 0, riverFloor_[k] = f.water[k] > -1e8f ? f.water[k] : f.height[k], q.push_back(k);
    const float cm = float(f.cellM), reach = t.riverReachM;
    for (std::size_t head = 0; head < q.size(); ++head) {
        const int k = q[head], i = k % n, j = k / n;
        for (int d = 0; d < 8; ++d) {
            const int a = i + kDi[d], b = j + kDj[d];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const int m = b * n + a;
            const float nd = riverDist_[k] + cm * ((d & 1) ? 1.414f : 1.f);
            if (nd < riverDist_[m] && nd <= reach) riverDist_[m] = nd, riverFloor_[m] = riverFloor_[k], q.push_back(m);
        }
    }
}

// LR-395: river terraces: within reach of a river the valley's sides in low steps over its water (the old floors
// it cut through), broad benches, fading with the distance
float CoreLand::riverTerrace(double x, double y, float h) const {
    const auto& t = settings_.relief.terraces;
    if (riverDist_.empty()) return h;
    const float dist = core_->sample(riverDist_, x, y);
    if (dist >= t.riverReachM) return h;
    const float floor0 = core_->sample(riverFloor_, x, y), over = h - floor0;
    if (over <= 1.5f) return h;
    const P2 p{float(x), float(y)};
    const float step = t.riverStepMin + (t.riverStepMax - t.riverStepMin) * detail::fbm01(p, 700.f, 2, seed_ ^ 0x21FE7u);
    const float u = over / step, k = std::floor(u), fr = u - k;
    const float r = std::clamp((fr - 0.72f) / 0.28f, 0.f, 1.f), s = r * r * r * (r * (r * 6.f - 15.f) + 10.f);
    // (LR-395, owner: not everything in levels: only some reaches of a river have terraces)
    const float w = detail::smoothstep(0.5f, 0.6f, detail::fbm01(p, 2500.f, 2, seed_ ^ 0x21FE8u))
                    * (1.f - detail::smoothstep(0.5f * t.riverReachM, t.riverReachM, dist)) * detail::smoothstep(1.5f, 4.f, over)
                    * (1.f - detail::smoothstep(6.f * step, 9.f * step, over));
    return h + w * ((k + 0.1f * fr + 0.9f * s) * step - over);
}

void CoreLand::buildBiomeCover() {
    wood_.reset();
    marsh_.reset();
    const auto& table = settings_.ecology.biomes;
    if (!core_ || core_->n < 2 || core_->biome.size() != core_->height.size() || table.empty()) return;
    const cw::Fields& f = *core_;
    std::vector<float> wood(f.biome.size(), 1.f), marsh(f.biome.size(), 0.f);
    for (std::size_t k = 0; k < f.biome.size(); ++k)
        if (const auto it = table.find(cw::biomeName(f.biome[k])); it != table.end()) {
            wood[k] = it->second.wood;
            marsh[k] = it->second.marsh;
        }
    // a box blur of about biomeSmoothM (three passes: near a gaussian), so a border is a broad ecotone
    const int r = std::max(1, int(settings_.ecology.biomeSmoothM / f.cellM / 2.0 + 0.5));
    for (int pass = 0; pass < 3; ++pass) {
        detail::boxBlur(wood, f.n, r);
        detail::boxBlur(marsh, f.n, r);
    }
    wood_ = std::make_shared<const std::vector<float>>(std::move(wood));
    marsh_ = std::make_shared<const std::vector<float>>(std::move(marsh));
}

float CoreLand::height(double x, double y) const {
    const float coreH = core_ ? core_->sample(core_->height, x, y) : 0.f;
    if (!height_) return coreH >= 0 ? terrace(x, y, coreH) : coreH;   // (LR-395: the steps on the core's land too)
    // the sea floor: the sim's relief holds the land at 0 there
    float h = height_(x, y);
    if (coreH >= 0) h = terrace(x, y, h);
    return coreH < 0 ? std::min(h, coreH) : h;
}

// LR-395: the land in steps over min_m: a bench (near flat, a little of the slope kept) then a riser; the step's
// height, its riser and the phase wander by smooth fields, so the levels differ from hill to hill and the
// risers are where the cliffs stand (steep); the strength field leaves some hills smooth
float CoreLand::terrace(double x, double y, float h) const {
    const auto& t = settings_.relief.terraces;
    const P2 p{float(x), float(y)};
    // LR-395: sea cliffs: where a field says hard rock meets the sea, the land climbs from ~0.3 m to cliff_m over its
    // first two metres (a wall over the water, not a beach), the lift fading inland
    if (t.seaCliffM > 0 && h > 0.f) {
        const float m = detail::smoothstep(0.56f, 0.66f, detail::fbm01(p, 1500.f, 2, seed_ ^ 0x5EAC1u));   // (a quarter of the coast or so)
        const float top = t.seaCliffM * (0.5f + detail::fbm01(p, 300.f, 2, seed_ ^ 0x5EAC2u));
        h += m * top * detail::smoothstep(0.3f, 2.5f, h) * (1.f - detail::smoothstep(top * 2.f, top * 5.f, h));
    }
    // LR-395: faults: a segment per ~3 km cell (some cells none), one side raised by its throw over a narrow scarp,
    // the throw tapering to nothing at the ends (a fault dies out along its length)
    if (t.faultThrowM > 0 && h > t.minM) {
        const double cell = 3000.0;
        const int cx = int(std::floor(x / cell)), cy = int(std::floor(y / cell));
        float lift = 0.f;
        for (int j = cy - 1; j <= cy + 1; ++j)
            for (int i = cx - 1; i <= cx + 1; ++i) {
                const std::uint32_t hs = detail::hash(seed_ ^ 0xFA017u, i, j);
                if (detail::unit(hs) > t.faultShare) continue;
                const double ox = (i + 0.25 + 0.5 * detail::unit(hs * 7u + 1u)) * cell, oy = (j + 0.25 + 0.5 * detail::unit(hs * 13u + 3u)) * cell;
                const double ang = detail::unit(hs * 31u + 5u) * 3.14159265, dx = std::cos(ang), dy = std::sin(ang);
                const double along = (x - ox) * dx + (y - oy) * dy, half = 900.0 + 1200.0 * detail::unit(hs * 17u + 9u);
                double across = -(x - ox) * dy + (y - oy) * dx;
                across += 60.0 * (detail::fbm01(p, 400.f, 2, hs) - 0.5);   // the trace wanders
                const float taper = 1.f - detail::smoothstep(0.6f, 1.f, float(std::abs(along) / half));
                if (taper <= 0.f) continue;
                const float thr = t.faultThrowM * (0.3f + 0.7f * detail::unit(hs * 23u + 7u));
                lift += thr * taper * detail::smoothstep(-12.f, 12.f, float(across));
            }
        h += lift * detail::smoothstep(t.minM, t.minM + 20.f, h);
    }
    h = riverTerrace(x, y, h);
    if (t.stepMax <= 0 || h <= t.minM) return h;
    const float a = detail::fbm01(p, t.fieldM, 2, seed_ ^ 0x7E44Au), b = detail::fbm01(p, t.fieldM * 0.7f, 2, seed_ ^ 0x7E44Bu);
    const float w = t.strength * detail::smoothstep(1.f - t.cover - 0.07f, 1.f - t.cover + 0.07f, detail::fbm01(p, t.regionM, 3, seed_ ^ 0x7E44Cu))
                    * detail::smoothstep(t.minM, t.minM + 25.f, h);
    if (w <= 0.f) return h;
    const float step = t.stepMin + (t.stepMax - t.stepMin) * a * a;
    const float riser = t.riserMin + (t.riserMax - t.riserMin) * b;
    const float u = h / step + 3.f * detail::fbm01(p, t.fieldM * 0.5f, 2, seed_ ^ 0x7E44Du);
    const float k = std::floor(u), f = u - k;
    // flat until the riser, then up in a smooth S (no crease at either edge)
    const float r = std::clamp((f - (1.f - riser)) / riser, 0.f, 1.f);
    const float s = r * r * r * (r * (r * 6.f - 15.f) + 10.f);
    const float stepped = (k + 0.12f * f + 0.88f * s) * step;   // the bench keeps 12 % of its fall
    return h + w * (stepped - u * step);
}

void CoreLand::buildNetwork() {
    network_.clear();
    riversByTile_.clear();
    if (!core_ || core_->n < 2) return;
    const cw::Fields& f = *core_;
    const HydrologySettings& hs = settings_.hydrology;
    const int n = f.n;
    const std::size_t nn = std::size_t(n) * std::size_t(n);
    const float cm = float(f.cellM);
    const GroundFn ground = [this](float x, float y) { return height(x, y); };   // LR-382: the water cuts into this land

    // the core's rivers as they are (smoothed and swinging already): only their reaches and riffles
    std::vector<std::uint8_t> river(nn, 0);
    for (std::size_t r = 0; r < f.rivers.size(); ++r) {
        River rv;
        for (const cw::RiverPoint& p : f.rivers[r].points) {
            RiverPoint q;
            q.p = {p.x, p.y};
            q.surface = p.surface;
            q.width = p.width;
            q.depth = p.depth;
            q.discharge = p.q;
            rv.pts.push_back(q);
            const int i = std::clamp(int(std::lround(p.x / cm)), 0, n - 1), j = std::clamp(int(std::lround(p.y / cm)), 0, n - 1);
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const int a = i + di, b = j + dj;
                    if (a >= 0 && b >= 0 && a < n && b < n) river[f.at(a, b)] = 1;
                }
        }
        rv.intoRiver = f.rivers[r].into;
        shapeRiver(rv, hs, cm, detail::hash(seed_, int(r), 0xC0E1u), false, ground, settings_.relief.cellM);
        network_.push_back(std::move(rv));
    }

    // creeks: the cells under the river size that still gather a stream, from their heads down the
    // core's flow directions to the water they join (a river, a lake, the sea, a creek traced before)
    std::vector<std::uint8_t> creek(nn, 0), hasUp(nn, 0);
    for (std::size_t k = 0; k < nn; ++k)
        creek[k] = !f.wet(k) && !river[k] && f.flowDir[k] != 255 && f.discharge[k] >= opt_.creekQ;
    auto down = [&](std::size_t k) -> std::int64_t {
        const std::uint8_t d = f.flowDir[k];
        if (d > 7) return -1;
        const int i = int(k % std::size_t(n)) + kDi[d], j = int(k / std::size_t(n)) + kDj[d];
        return (i < 0 || j < 0 || i >= n || j >= n) ? -1 : std::int64_t(f.at(i, j));
    };
    for (std::size_t k = 0; k < nn; ++k)
        if (creek[k])
            if (const std::int64_t d = down(k); d >= 0) hasUp[std::size_t(d)] = 1;
    std::vector<std::size_t> heads;
    for (std::size_t k = 0; k < nn; ++k)
        if (creek[k] && !hasUp[k]) heads.push_back(k);
    // the highest heads first: their lines are the main stems the lower ones join
    std::stable_sort(heads.begin(), heads.end(), [&](std::size_t a, std::size_t b) { return f.height[a] > f.height[b]; });
    std::vector<std::int32_t> creekOf(nn, -1);
    std::vector<float> creekSurface(nn, std::numeric_limits<float>::quiet_NaN());
    auto pointAt = [&](std::size_t c) {
        RiverPoint p;
        p.p = {float(double(c % std::size_t(n)) * f.cellM), float(double(c / std::size_t(n)) * f.cellM)};
        const float q = std::max(f.discharge[c], 1e-4f);
        p.discharge = q;
        p.width = std::max(hs.minWidthM, hs.widthCoef * std::pow(q, hs.widthExp));
        p.depth = std::max(hs.minDepthM, hs.depthCoef * std::pow(q, hs.depthExp));
        return p;
    };
    for (const std::size_t head : heads) {
        River rv;
        std::vector<std::size_t> cells;
        float surface = std::numeric_limits<float>::infinity();
        std::int64_t k = std::int64_t(head);
        int into = -1;
        while (k >= 0) {
            const std::size_t c = std::size_t(k);
            RiverPoint p = pointAt(c);
            const float ground = height(p.p.x, p.p.y);
            if (creekOf[c] >= 0) {   // joins a creek traced before: ends on its water
                into = creekOf[c];
                p.width = rv.pts.empty() ? p.width : rv.pts.back().width;
                p.depth = rv.pts.empty() ? p.depth : rv.pts.back().depth;
                p.surface = std::min(surface, creekSurface[c]);
                rv.pts.push_back(p);
                break;
            }
            if (!creek[c]) {         // the water it runs into (a river, a lake, the sea)
                const float level = f.wet(c) ? f.water[c] : ground - hs.freeboardM;
                p.width = rv.pts.empty() ? p.width : rv.pts.back().width;
                p.depth = rv.pts.empty() ? p.depth : rv.pts.back().depth;
                p.surface = std::min(surface, std::max(level, ground - hs.freeboardM - p.depth));
                rv.pts.push_back(p);
                break;
            }
            surface = std::min(surface, ground - hs.freeboardM - 0.3f * p.depth);
            p.surface = surface;
            rv.pts.push_back(p);
            cells.push_back(c);
            k = down(c);
        }
        if (rv.pts.size() < 4) continue;   // a gully, not a creek
        const int id = int(network_.size());
        for (std::size_t q = 0; q < cells.size(); ++q) {
            creekOf[cells[q]] = id;
            creekSurface[cells[q]] = rv.pts[q].surface;
        }
        rv.intoRiver = into;
        shapeRiver(rv, hs, cm, detail::hash(seed_, id, 0xC5EEu), true, ground, settings_.relief.cellM);
        network_.push_back(std::move(rv));
    }

    // which tiles each line passes (with the margin and the banks' reach)
    const double reach = opt_.marginM + 64.0;
    for (std::size_t r = 0; r < network_.size(); ++r) {
        std::set<std::pair<int, int>> seen;
        for (const RiverPoint& p : network_[r].pts) {
            const auto [a0, b0] = tileOf(p.p.x - reach, p.p.y - reach);
            const auto [a1, b1] = tileOf(p.p.x + reach, p.p.y + reach);
            for (int b = b0; b <= b1; ++b)
                for (int a = a0; a <= a1; ++a)
                    if (seen.insert({a, b}).second) riversByTile_[{a, b}].push_back(int(r));
        }
    }
}

std::pair<int, int> CoreLand::tileOf(double x, double y) const {
    return {int(std::floor(x / opt_.tileM)), int(std::floor(y / opt_.tileM))};
}

Macro CoreLand::macroFor(int tx, int ty) const {
    Macro m;
    m.height = [this](double x, double y) { return height(x, y); };
    if (core_) {
        const cw::Fields* f = core_.get();
        m.stillWater = [f](double x, double y) {
            // the still water (the sea, a lake) of the core's cells about the place: its surface where
            // that stands over the ground (so a shore follows the land's contour, not the core's cells)
            const double fx = x / f->cellM, fy = y / f->cellM;
            const int i0 = int(std::floor(fx)), j0 = int(std::floor(fy));
            float best = std::numeric_limits<float>::quiet_NaN();
            for (int j = j0; j <= j0 + 1; ++j)
                for (int i = i0; i <= i0 + 1; ++i) {
                    if (i < 0 || j < 0 || i >= f->n || j >= f->n) continue;
                    const std::size_t k = f->at(i, j);
                    if (!f->wet(k) || !(f->lakeOf[k] >= 0 || f->water[k] <= 0.01f)) continue;
                    if (!(best >= f->water[k])) best = f->water[k];
                }
            return best;
        };
        m.catchmentM2 = [f](double x, double y) { return f->sample(f->area, x, y); };
        m.tempC = [f](double x, double y) { return f->sample(f->temperature, x, y); };
        if (wood_) m.wood = [f, w = wood_](double x, double y) { return f->sample(*w, x, y); };
        if (marsh_) m.marsh = [f, w = marsh_](double x, double y) { return f->sample(*w, x, y); };
    }
    const double ox = double(tx) * opt_.tileM - opt_.marginM, oy = double(ty) * opt_.tileM - opt_.marginM;
    const double side = opt_.tileM + 2.0 * opt_.marginM, pad = 64.0;
    auto inside = [&](const RiverPoint& p) {
        return p.p.x >= ox - pad && p.p.y >= oy - pad && p.p.x <= ox + side + pad && p.p.y <= oy + side + pad;
    };
    if (const auto it = riversByTile_.find({tx, ty}); it != riversByTile_.end())
        for (const int r : it->second) {
            const std::vector<RiverPoint>& pts = network_[std::size_t(r)].pts;
            River run;
            for (std::size_t q = 0; q < pts.size(); ++q) {
                const bool in = inside(pts[q]) || (q + 1 < pts.size() && inside(pts[q + 1])) || (q > 0 && inside(pts[q - 1]));
                if (in) run.pts.push_back(pts[q]);
                else if (!run.pts.empty()) {
                    if (run.pts.size() >= 2) m.rivers.push_back(std::move(run));
                    run = River{};
                }
            }
            if (run.pts.size() >= 2) m.rivers.push_back(std::move(run));
        }
    for (const KeepOut& k : keepOut_)
        if (k.c.x + k.r >= ox && k.c.y + k.r >= oy && k.c.x - k.r <= ox + side && k.c.y - k.r <= oy + side) m.keepOut.push_back(k);
    return m;
}

const CoreLand::Tile& CoreLand::tile(int tx, int ty, bool full) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    auto it = tiles_.find({tx, ty});
    if (it == tiles_.end()) {
        while (tiles_.size() >= std::max<std::size_t>(1, opt_.maxTiles)) {
            auto oldest = tiles_.begin();
            for (auto q = tiles_.begin(); q != tiles_.end(); ++q)
                if (q->second.first < oldest->second.first) oldest = q;
            tiles_.erase(oldest);
        }
        // the land first (heights, water): what a far chunk needs
        auto t = std::make_unique<Tile>();
        t->tx = tx, t->ty = ty;
        const P2 origin{float(double(tx) * opt_.tileM - opt_.marginM), float(double(ty) * opt_.tileM - opt_.marginM)};
        t->land = generateTile(settings_, seed_, macroFor(tx, ty), origin, opt_.tileM + 2 * opt_.marginM, false);
        it = tiles_.emplace(std::make_pair(tx, ty), std::make_pair(std::uint64_t(0), std::move(t))).first;
    }
    it->second.first = ++use_;
    Tile& t = *it->second.second;
    if (full && !t.full) {
        // the ecology and every object: only where someone comes near
        buildEcology(t.land);
        const float m = opt_.marginM;
        for (Object o : scatter(t.land, Rect{m, m, m + opt_.tileM, m + opt_.tileM})) {
            o.p = {o.p.x + t.land.origin.x, o.p.y + t.land.origin.y};
            t.objects.push_back(o);
        }
        t.full = true;
    }
    return t;
}

const std::vector<CoreLand::WaterSeg>& CoreLand::waterSegsOf(int tx, int ty) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const auto key = std::make_pair(tx, ty);
    if (const auto it = waterSegs_.find(key); it != waterSegs_.end()) return it->second;
    std::vector<WaterSeg>& out = waterSegs_[key];
    const double x0 = double(tx) * opt_.tileM, y0 = double(ty) * opt_.tileM, pad = 32.0;
    auto in = [&](const RiverPoint& p) {
        return p.p.x >= x0 - pad - p.width && p.p.y >= y0 - pad - p.width && p.p.x <= x0 + opt_.tileM + pad + p.width &&
               p.p.y <= y0 + opt_.tileM + pad + p.width;
    };
    if (const auto it = riversByTile_.find(key); it != riversByTile_.end())
        for (const int r : it->second) {
            const auto& pts = network_[std::size_t(r)].pts;
            for (std::size_t q = 0; q + 1 < pts.size(); ++q)
                if (in(pts[q]) || in(pts[q + 1])) out.push_back({pts[q].p, pts[q + 1].p, 0.5f * std::max(pts[q].width, pts[q + 1].width)});
        }
    return out;
}

std::array<float, kFieldCount> CoreLand::coverAt(double x, double y, float spacingM) {
    // the same terms buildEcology uses, on the macro land at the far chunk's spacing: the stands and
    // their clearings come from the same patch noise, so the near forest grows where the far one stood
    const EcologySettings& e = settings_.ecology;
    std::array<float, kFieldCount> at{};
    const float c = std::max(8.f, spacingM);
    const float h = height(x, y);
    const float gx = (height(x + c, y) - height(x - c, y)) / (2 * c), gy = (height(x, y + c) - height(x, y - c)) / (2 * c);
    const float t = std::hypot(gx, gy);
    const float lap = (height(x + c, y) + height(x - c, y) + height(x, y + c) + height(x, y - c) - 4 * h) / (c * c);
    const float az = e.sunAzimuthDeg * kPi / 180, alt = e.sunAltitudeDeg * kPi / 180;
    const float sx = std::cos(alt) * std::sin(az), sy = -std::cos(alt) * std::cos(az), sz = std::sin(alt);
    float twi = 6, tempC = e.tempC, wood = 1, biomeMarsh = 0;
    bool water = false;
    if (core_ && core_->n >= 2) {
        const cw::Fields& f = *core_;
        twi = f.sample(f.wetness, x, y);
        tempC = f.sample(f.temperature, x, y);
        if (wood_) wood = f.sample(*wood_, x, y);
        if (marsh_) biomeMarsh = f.sample(*marsh_, x, y);
        const int i = std::clamp(int(x / f.cellM + 0.5), 0, f.n - 1), j = std::clamp(int(y / f.cellM + 0.5), 0, f.n - 1);
        const std::size_t k = f.at(i, j);
        water = f.wet(k) && (f.lakeOf[k] >= 0 || f.water[k] <= 0.01f);
    }
    // the rivers and creeks (with a margin for their banks): no stand grows in the water
    if (!water) {
        const auto [tx, ty] = tileOf(x, y);
        const P2 p{float(x), float(y)};
        for (const WaterSeg& s : waterSegsOf(tx, ty)) {
            float t = 0;
            if (detail::segmentDistance(p, s.a, s.b, t) < s.half + 6.f) {
                water = true;
                break;
            }
        }
    }
    at[int(Field::Elevation)] = h;
    at[int(Field::Slope)] = std::atan(t) * 180 / kPi;
    at[int(Field::Sun)] = std::clamp((-gx * sx - gy * sy + sz) / std::sqrt(gx * gx + gy * gy + 1), 0.f, 1.f);
    at[int(Field::TempC)] = tempC;
    // no streams at this scale: the wetness index stands in for the height above them
    const float wetTwi = detail::smoothstep(e.twiLo, e.twiHi, twi);
    at[int(Field::Moisture)] = std::clamp((e.moistureTwi + 0.5f * e.moistureHand) * wetTwi + 0.1f, 0.f, 1.f);
    at[int(Field::Soil)] = std::clamp(e.soilBase - e.soilSlope * t + e.soilConcave * lap * c, 0.f, 1.f);
    const float flat = 1 - detail::smoothstep(e.marshSlopeDeg * 0.5f, e.marshSlopeDeg * 1.5f, at[int(Field::Slope)]);
    const float patchM = detail::fbm01({float(x), float(y)}, e.marshPatchScaleM, 3, seed_ ^ e.salt ^ 0x55u);
    at[int(Field::Marsh)] = water ? 0.f : std::max(detail::smoothstep(0.75f, 0.95f, wetTwi) * flat * detail::smoothstep(0.45f, 0.6f, patchM),
                                                   biomeMarsh * (1 - detail::smoothstep(e.marshSlopeDeg, e.marshSlopeDeg * 2.5f, at[int(Field::Slope)])) *
                                                       detail::smoothstep(0.35f, 0.55f, detail::fbm01({float(x), float(y)}, e.marshPatchScaleM, 3, seed_ ^ e.salt ^ 0x56u)));
    at[int(Field::Wood)] = wood;
    at[int(Field::Outcrop)] = detail::smoothstep(e.outcropDeg - 4, e.outcropDeg + 6, at[int(Field::Slope)]);
    if (water) {
        at[int(Field::Forest)] = 0;
        return at;
    }
    const float potential = e.forest.eval(at);
    const float patch = detail::fbm01({float(x), float(y)}, e.forestPatchScaleM, 4, seed_ ^ e.salt ^ 0xF0F0u);
    const float open = detail::woodFactor(e.groveScaleM, e.groveLo, e.groveHi, wood, {float(x), float(y)}, seed_ ^ e.salt);
    const float v = potential * open * detail::lerp(1.f, std::clamp(patch * 2 - 0.5f, 0.f, 1.f), e.forestPatchWeight);
    at[int(Field::Forest)] = detail::smoothstep(e.forestCover - e.forestSoft, e.forestCover + e.forestSoft, v);
    return at;
}

void CoreLand::farTreesIn(double x0, double y0, double x1, double y1, float keep, std::vector<FarObject>& out, int level) {
    // the cover and the niches on ~64 x 64 cells over the rect (8 m at the finest; farObjects): coverAt is costly
    const float cell = float(std::max(8.0, std::max(x1 - x0, y1 - y0) / 64.0));
    // the fields once for every group (they ask on the same grid nodes)
    const int nx = int(std::ceil((x1 - x0) / cell)) + 1, ny = int(std::ceil((y1 - y0) / cell)) + 1;
    std::vector<std::array<float, kFieldCount>> memo(std::size_t(nx) * std::size_t(ny));
    std::vector<char> have(memo.size(), 0);
    auto fields = [&](double x, double y) {
        const long i = std::lround((x - x0) / cell), j = std::lround((y - y0) / cell);
        if (i < 0 || j < 0 || i >= nx || j >= ny) return coverAt(x, y, cell);
        const std::size_t k = std::size_t(j) * std::size_t(nx) + std::size_t(i);
        if (!have[k]) memo[k] = coverAt(x, y, cell), have[k] = 1;
        return memo[k];
    };
    for (const std::string& g : opt_.farGroups)
        if (const auto m = opt_.farGroupMaxLevel.find(g); m == opt_.farGroupMaxLevel.end() || level <= m->second)
            farObjects(settings_, seed_, g, x0, y0, x1, y1, keep, cell, fields, out);
    // none on a settlement's ground (its own nature stands there)
    if (!keepOut_.empty())
        out.erase(std::remove_if(out.begin(), out.end(), [this](const FarObject& o) { return keptOut(o.x, o.y); }), out.end());
}

bool CoreLand::keptOut(double x, double y) const {
    for (const KeepOut& k : keepOut_)
        if (std::hypot(x - k.c.x, y - k.c.y) < k.r) return true;
    return false;
}

float CoreLand::groundAt(double x, double y) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const auto [tx, ty] = tileOf(x, y);
    const Tile& t = tile(tx, ty);
    return t.land.groundAt({float(x - t.land.origin.x), float(y - t.land.origin.y)});
}

float CoreLand::fieldAt(Field f, double x, double y) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const auto [tx, ty] = tileOf(x, y);
    const Tile& t = tile(tx, ty, true);
    return t.land.fieldAt(f, {float(x - t.land.origin.x), float(y - t.land.origin.y)});
}

int CoreLand::groundLayerAt(double x, double y) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const auto [tx, ty] = tileOf(x, y);
    const Tile& t = tile(tx, ty, true);
    const std::vector<float> w = groundWeights(t.land, {float(x - t.land.origin.x), float(y - t.land.origin.y)});
    if (w.empty()) return -1;
    return int(std::max_element(w.begin(), w.end()) - w.begin());
}

void CoreLand::objectsIn(double x0, double y0, double x1, double y1, std::vector<Object>& out) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const auto [a0, b0] = tileOf(x0, y0);
    const auto [a1, b1] = tileOf(x1 - 1e-3, y1 - 1e-3);
    for (int b = b0; b <= b1; ++b)
        for (int a = a0; a <= a1; ++a)
            for (const Object& o : tile(a, b, true).objects)
                if (o.p.x >= x0 && o.p.y >= y0 && o.p.x < x1 && o.p.y < y1) out.push_back(o);
}

} // namespace lr::landscape
