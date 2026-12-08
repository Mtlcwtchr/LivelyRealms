// LR-201: see nature_src.hpp.
#include "client2d/nature_src.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "sim/magic_society.hpp"
#include "sim/relief.hpp"
#include "sim/world.hpp"

namespace lr::client2d {

namespace {

Json readJson(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return Json::object();
    std::stringstream ss;
    ss << in.rdbuf();
    Json j = Json::parse(ss.str(), nullptr, false);
    return j.is_discarded() ? Json::object() : j;
}

long long chunkKey(int cx, int cy) { return (long long)cx * 65536 + cy; }

const char* kFiles[] = {"nature2d.json", "nature_art.json", "terrain_paint.json", "build_mats.json", "map2d.json",
                        "crops2d.json",  "cliffs2d.json",   "sprites.json",       "craft2d.json",    "transport2d.json",
                        "decor3d.json"};

} // namespace

NatureLandSource::NatureLandSource(std::string spritesDir) : dir_(std::move(spritesDir)) { reloadIfChanged(); }

void NatureLandSource::reloadIfChanged() {
    bool changed = stamps_.empty();
    for (const char* f : kFiles) {
        std::error_code ec;
        const auto t = std::filesystem::last_write_time(std::filesystem::path(dir_) / f, ec);
        const auto stamp = ec ? std::filesystem::file_time_type{} : t;
        if (stamps_[f] != stamp) stamps_[f] = stamp, changed = true;
    }
    if (!changed) return;
    const std::filesystem::path d(dir_);
    const Json nature = readJson(d / "nature2d.json"), nart = readJson(d / "nature_art.json"), paint = readJson(d / "terrain_paint.json");
    // the pictures there are (as the window's hasSprite: tree kits, the art atlas, the pixel sprites)
    std::set<std::string> have;
    for (const char* f : {"sprites.json", "craft2d.json", "crops2d.json", "transport2d.json"}) {
        const Json sp = readJson(d / f).value("sprites", Json::object());   // a local: items() of a temporary dangles
        for (const auto& [k, v] : sp.items()) have.insert(k);
    }
    const Json artSprites = nart.value("sprites", Json::object());
    for (const auto& [k, v] : artSprites.items())
        if (v.is_object()) have.insert(k);
    std::error_code ec;
    const bool art = !artSprites.empty() && std::filesystem::exists(d / "nature_art.png", ec);
    if (art && nart.contains("kits") && nart["kits"].is_object())
        for (const auto& [k, v] : nart["kits"].items()) have.insert("kit:" + k);
    // LR-265: the land's things built in code (decor3d.json kinds, "p3:<kind>"; the window draws a variant a place)
    const Json d3 = readJson(d / "decor3d.json").value("kinds", Json::object());
    for (const auto& [k, v] : d3.items())
        if (v.is_object()) have.insert("p3:" + k);
    placer_ = NaturePlacer{};
    placer_.load(nature, nart, art, [&](const std::string& n) { return have.count(n) != 0; }, paint);
    // the grids as the server cuts them
    const Json map2d = readJson(d / "map2d.json");
    ground_ = map2d.contains("ground") ? GroundRules::fromJson(map2d.value("ground", Json::object())) : GroundRules::defaults();
    const Json crops = readJson(d / "crops2d.json");
    crops_ = crops.contains("plots") ? CropRules::fromJson(crops.value("plots", Json::object())) : CropRules{};
    const Json cliffs = readJson(d / "cliffs2d.json");
    relief_ = cliffs.contains("rules") ? ReliefRules::fromJson(cliffs.value("rules", Json::object())) : ReliefRules{};
    styleSets_.clear();
    const Json styleSets = readJson(d / "build_mats.json").value("style_sets", Json::object());
    for (const auto& [st, v] : styleSets.items())
        if (v.is_string()) styleSets_[st] = v.get<std::string>();
    // the paint
    paintOn_ = paint.value("enabled", false);
    ppm_ = std::clamp(paint.value("px_per_m", 8), 2, 16);
    warp_ = std::clamp(paint.value("warp_m", 0.8), 0.0, 0.95);
    mats_.clear();
    const Json mats = paint.value("materials", Json::object());
    for (const auto& [name, m] : mats.items())
        if (m.is_object()) mats_.insert(name);
    matOfGround_.clear();
    const Json gm = paint.value("ground", Json::object());
    for (const auto& n : groundNames()) {
        const std::string m = gm.contains(n) && gm[n].is_string() ? gm[n].get<std::string>() : std::string();
        matOfGround_.push_back(mats_.count(m) ? m : std::string());
    }
    if (mats_.empty()) paintOn_ = false;
    const Json r = paint.value("rock", Json::object()), sn = paint.value("snow", Json::object());
    rockSlope_ = r.value("slope", 0.5), rockNoise_ = r.value("noise", 0.3), rockNoiseM_ = std::max(0.5, r.value("noise_m", 7.0));
    earthBelow_ = r.value("earth_below_m", -1e9);
    snowFrom_ = sn.value("from_m", 1e9), snowNoise_ = sn.value("noise_m", 0.0), snowNoiseScale_ = std::max(1.0, sn.value("noise_scale_m", 26.0));
    snowSteep_ = sn.value("steep_max", 1e9);
    snowProm_ = sn.value("prominence_m", 0.0), snowPromR_ = std::clamp(sn.value("prominence_r_m", 64.0), 8.0, 128.0), snowAlways_ = sn.value("always_from_m", 1e9);
    // the thick grass's grounds
    grassGrounds_.clear(), grassSets_.clear();
    const Json g = nart.value("grass", Json::object());
    bool grassSpr = false;
    for (const auto& n : g.value("sprites", Json::array()))
        if (n.is_string() && artSprites.contains(n.get<std::string>())) grassSpr = true;
    auto lands = [](const Json& m, std::set<std::string>& out) {
        if (!m.is_object()) return;
        for (const auto& [name, e] : m.items())
            if (e.value("k", 1.0) > 0 && !e.value("colours", Json::array()).empty()) out.insert(name);
    };
    if (art && grassSpr && g.value("per_m2", 0.0) > 0) {
        lands(g.value("grounds", Json::object()), grassGrounds_);
        if (g.contains("sets") && g["sets"].is_object())
            for (const auto& [set, m] : g["sets"].items()) lands(m, grassSets_[set]);
        if (grassGrounds_.empty()) grassSets_.clear();
    }
}

const NatureLandSource::Cached& NatureLandSource::grid(Call& call, int cx, int cy) {
    auto& c = call.grids[chunkKey(cx, cy)];
    if (c.built) return c;
    c.built = true;
    const sim::World& w = *call.w;
    c.g = buildGrid(w, ground_, cx * kChunk, cy * kChunk, kChunk, kChunk);
    paintCrops(w, crops_, c.g);
    Heights& hc = const_cast<Heights&>(heights(call, cx, cy));
    if (hc.reliefDone && hc.w == c.g.w && hc.h == c.g.h) {   // the relief's rock and snow kept: laid again where the ground is still its
        for (const auto& [i, gnd] : hc.over)
            if (i < c.g.ground.size() &&
                std::find(relief_.steepOver.begin(), relief_.steepOver.end(), Ground(c.g.ground[i])) != relief_.steepOver.end())
                c.g.ground[i] = gnd;
        c.hm = hc.v;
    } else {
        const std::vector<std::uint8_t> before = c.g.ground;
        paintRelief(w, relief_, c.g);
        hc.over.clear();
        for (std::size_t i = 0; i < before.size() && i < c.g.ground.size(); ++i)
            if (before[i] != c.g.ground[i]) hc.over.push_back({std::uint32_t(i), c.g.ground[i]});
        hc.reliefDone = true;
        if (!c.g.height.empty() && c.g.height.size() == std::size_t(c.g.w + 1) * std::size_t(c.g.h + 1)) {
            c.hm.resize(c.g.height.size());
            for (std::size_t i = 0; i < c.hm.size(); ++i) c.hm[i] = float(std::lround(c.g.height[i] * 10.0f)) / 10.0f;
        }
    }
    c.ground.assign(c.g.ground.size(), 'a');
    for (std::size_t i = 0; i < c.g.ground.size(); ++i) c.ground[i] = char('a' + c.g.ground[i]);
    if (!c.g.crop.empty()) {
        c.crop.assign(c.g.crop.size(), '.');
        for (std::size_t i = 0; i < c.g.crop.size(); ++i)
            if (c.g.crop[i] > 0 && c.g.crop[i] <= 79) c.crop[i] = char('0' + c.g.crop[i] - 1);
    }
    return c;
}

// The corner heights of a chunk, kept between calls (the relief barely changes: kept a week of
// the game; a new world or a load starts afresh). Only the relief is made for a chunk not placed.
const NatureLandSource::Heights& NatureLandSource::heights(Call& call, int cx, int cy) {
    const sim::World& w = *call.w;
    if (hmWorld_ != &w || w.day() < hmDay_ || w.day() - hmDay_ >= 7) hms_.clear(), hmWorld_ = &w, hmDay_ = w.day();
    if (const auto it = hms_.find(chunkKey(cx, cy)); it != hms_.end()) return it->second;
    const int size = int(w.map().sizeM);
    Heights& out = hms_[chunkKey(cx, cy)];
    out.x0 = std::clamp(cx * kChunk, 0, size), out.y0 = std::clamp(cy * kChunk, 0, size);
    out.w = std::max(0, std::min(size, cx * kChunk + kChunk) - out.x0), out.h = std::max(0, std::min(size, cy * kChunk + kChunk) - out.y0);
    const sim::Relief* rel = sim::relief(w);   // as paintRelief makes Grid2d::height
    if (!rel || out.w <= 0 || out.h <= 0) return out;
    out.v.resize(std::size_t(out.w + 1) * std::size_t(out.h + 1));
    for (int y = 0; y <= out.h; ++y)
        for (int x = 0; x <= out.w; ++x)
            out.v[std::size_t(y) * std::size_t(out.w + 1) + std::size_t(x)] =
                float(std::lround(float(rel->heightAt({double(out.x0 + x), double(out.y0 + y)})) * 10.0f)) / 10.0f;
    return out;
}

double NatureLandSource::corner(Call& call, int gx, int gy) {
    const int size = int(call.w->map().sizeM);   // off the map: its edge's
    gx = std::clamp(gx, 0, size), gy = std::clamp(gy, 0, size);
    const int cx = int(std::floor(double(gx) / kChunk)), cy = int(std::floor(double(gy) / kChunk));
    const Heights& c = heights(call, cx, cy);
    if (c.v.empty()) return 0.0;
    const int x = std::clamp(gx - c.x0, 0, c.w), y = std::clamp(gy - c.y0, 0, c.h);
    return c.v[std::size_t(y) * std::size_t(c.w + 1) + std::size_t(x)];
}

double NatureLandSource::height(Call& call, double wx, double wy) {   // the window's groundH
    const double size = call.w->map().sizeM;
    wx = std::clamp(wx, 0.0, size - 1e-6), wy = std::clamp(wy, 0.0, size - 1e-6);
    const int cx = int(std::floor(wx / kChunk)), cy = int(std::floor(wy / kChunk));
    const Heights& c = heights(call, cx, cy);
    if (c.v.empty() || c.w <= 0 || c.h <= 0) return 0.0;
    const double fx = std::clamp(wx - c.x0, 0.0, double(c.w) - 1e-6), fy = std::clamp(wy - c.y0, 0.0, double(c.h) - 1e-6);
    const int x = int(fx), y = int(fy);
    const double tx = fx - x, ty = fy - y;
    auto at = [&](int a, int b) { return double(c.v[std::size_t(b) * std::size_t(c.w + 1) + std::size_t(a)]); };
    const double a = at(x, y) + (at(x + 1, y) - at(x, y)) * tx, b = at(x, y + 1) + (at(x + 1, y + 1) - at(x, y + 1)) * tx;
    return a + (b - a) * ty;
}

// The painted land of each cell (0 own, 1 rock, 2 snow, 3 bare earth) as the window's painter
// gives it at the cell's centre pixel (window2d.cpp paintTerrainJob); empty: not painted.
const std::vector<std::uint8_t>& NatureLandSource::paintCells(Call& call, int cx, int cy) {
    grid(call, cx, cy);
    Cached& c = call.grids[chunkKey(cx, cy)];
    if (!c.painted) c.pc = paintCellsNow(call, cx, cy), c.painted = true;
    return c.pc;
}

std::vector<std::uint8_t> NatureLandSource::paintCellsNow(Call& call, int cx, int cy) {
    const Cached& own = grid(call, cx, cy);
    const int w = own.g.w, h = own.g.h, x0 = own.g.x0, y0 = own.g.y0;
    if (!paintOn_ || own.hm.empty() || w <= 0 || h <= 0) return {};
    const int P = ppm_;
    auto matOf = [&](int gi) -> const std::string* {
        static const std::string none;
        return gi >= 0 && gi < int(matOfGround_.size()) ? &matOfGround_[std::size_t(gi)] : &none;
    };
    // the ground's material at a world cell (the neighbours' too)
    auto matAt = [&](int gx, int gy) -> const std::string& {
        const int ncx = int(std::floor(double(gx) / kChunk)), ncy = int(std::floor(double(gy) / kChunk));
        const Cached& c = grid(call, ncx, ncy);
        const int lx = gx - c.g.x0, ly = gy - c.g.y0;
        if (lx < 0 || ly < 0 || lx >= c.g.w || ly >= c.g.h) {   // off the map: the own chunk's nearest
            const int ox = std::clamp(gx - x0, 0, w - 1), oy = std::clamp(gy - y0, 0, h - 1);
            return *matOf(own.ground[std::size_t(oy * w + ox)] - 97);
        }
        return *matOf(c.ground[std::size_t(ly * c.g.w + lx)] - 97);
    };
    // corners with a ring of 2, clamped there (the window's cor)
    auto C = [&](int ax, int ay) { return corner(call, x0 + std::clamp(ax, -2, w + 2), y0 + std::clamp(ay, -2, h + 2)); };
    auto slopeM = [&](int x, int y) {
        double sum = 0;
        for (int d = 1; d <= 2; ++d) {
            const double gx2 = (C(x + d, y) - C(x - d, y)) / (2.0 * d), gy2 = (C(x, y + d) - C(x, y - d)) / (2.0 * d);
            sum += std::sqrt(gx2 * gx2 + gy2 * gy2);
        }
        return float(sum / 2);
    };
    auto slopeAt = [&](double lx, double ly) {
        lx = std::clamp(lx, 0.0, double(w) - 1e-6), ly = std::clamp(ly, 0.0, double(h) - 1e-6);
        const int ix = int(lx), iy = int(ly);
        const double tx = lx - ix, ty = ly - iy;
        auto S = [&](int a, int b2) { return double(slopeM(a, b2)); };
        return (S(ix, iy) * (1 - tx) + S(ix + 1, iy) * tx) * (1 - ty) + (S(ix, iy + 1) * (1 - tx) + S(ix + 1, iy + 1) * tx) * ty;
    };
    auto crw = [](double t, double* wgt) {
        const double t2 = t * t, t3 = t2 * t;
        wgt[0] = -0.5 * t3 + t2 - 0.5 * t, wgt[1] = 1.5 * t3 - 2.5 * t2 + 1, wgt[2] = -1.5 * t3 + 2 * t2 + 0.5 * t, wgt[3] = 0.5 * t3 - 0.5 * t2;
    };
    auto smoothH = [&](double u, double v) {   // Catmull-Rom over the corners (local metres)
        const double fu = std::floor(u), fv = std::floor(v);
        double wx[4], wy[4];
        crw(u - fu, wx), crw(v - fv, wy);
        double sum = 0;
        for (int b = 0; b < 4; ++b) {
            double row = 0;
            for (int a = 0; a < 4; ++a) row += wx[a] * double(float(C(int(fu) - 1 + a, int(fv) - 1 + b)));
            sum += wy[b] * row;
        }
        return double(float(sum));
    };
    auto fbm = [](double x, double y, std::uint32_t seed) {
        return (NaturePlacer::noise2(x, y, seed) * 2 + NaturePlacer::noise2(x * 2.3 + 11.7, y * 2.3 - 4.1, seed + 1u)) / 3;
    };
    // the lowest ground within the snow's radius on a coarse grid (every 8 m)
    const int LS = 8, LW = w / LS + 2, LH = h / LS + 2;
    std::vector<float> low;
    const bool snowMat = mats_.count("snow") != 0, rockMat = mats_.count("rock") != 0, earthMat = mats_.count("earth") != 0;
    if (snowMat && snowProm_ > 0) {
        const int R = int(std::ceil(snowPromR_ / LS)), BW = LW + 2 * R, BH = LH + 2 * R;
        auto ownCorner = [&](int gx, int gy) {   // the window's cornerH: own, a known neighbour, else own clamped
            return corner(call, gx, gy);
        };
        std::vector<float> blk(std::size_t(BW) * std::size_t(BH));
        for (int by = 0; by < BH; ++by)
            for (int bx = 0; bx < BW; ++bx) {
                float m = 1e9f;
                for (int sy = 0; sy < 2; ++sy)
                    for (int sx = 0; sx < 2; ++sx) m = std::min(m, float(ownCorner(x0 + (bx - R) * LS + sx * 4, y0 + (by - R) * LS + sy * 4)));
                blk[std::size_t(by) * BW + bx] = m;
            }
        low.resize(std::size_t(LW) * std::size_t(LH));
        for (int ly2 = 0; ly2 < LH; ++ly2)
            for (int lx2 = 0; lx2 < LW; ++lx2) {
                float m = 1e9f;
                for (int dy = -R; dy <= R; ++dy)
                    for (int dx = -R; dx <= R; ++dx)
                        if (dx * dx + dy * dy <= R * R) m = std::min(m, blk[std::size_t(ly2 + R + dy) * BW + (lx2 + R + dx)]);
                low[std::size_t(ly2) * LW + lx2] = m;
            }
    }
    std::vector<std::uint8_t> out(std::size_t(w) * std::size_t(h), 0);
    const double step = 1.0 / P;
    for (int cyl = 0; cyl < h; ++cyl)
        for (int cxl = 0; cxl < w; ++cxl) {
            const std::string& ownMat = *matOf(own.ground[std::size_t(cyl * w + cxl)] - 97);
            if (ownMat.empty()) continue;   // a road, a floor, a field, water: its tile, not the paint
            const int px = cxl * P + P / 2, py = cyl * P + P / 2;
            const double lu = (px + 0.5) * step, lv = (py + 0.5) * step;
            const double wx = x0 + lu, wy = y0 + lv;
            const double hh = smoothH(lu, lv);
            const double slopeW = slopeAt(lu, lv);
            const std::string* mat = &ownMat;
            if (warp_ > 0) {
                const double ox = (NaturePlacer::noise2(wx / 2.3, wy / 2.3, 91u) - 0.5) * 2 * warp_, oy = (NaturePlacer::noise2(wx / 2.3 + 40, wy / 2.3 - 17, 92u) - 0.5) * 2 * warp_;
                const int qx = std::clamp(int(std::floor(wx + ox)) - x0, -1, w), qy = std::clamp(int(std::floor(wy + oy)) - y0, -1, h);
                if (const std::string& m2 = matAt(x0 + qx, y0 + qy); !m2.empty()) mat = &m2;
            }
            static const std::string rock = "rock", snow = "snow", earth = "earth";
            const double rn = fbm(wx / rockNoiseM_, wy / rockNoiseM_, 71u) - 0.5;
            if (rockMat) {
                const double over = slopeW - rockSlope_ * (1.0 + 2.0 * rockNoise_ * rn);
                if (over > 0) mat = earthMat && hh < earthBelow_ ? &earth : &rock;
            }
            if (snowMat) {
                const double sj = (fbm(wx / snowNoiseScale_, wy / snowNoiseScale_, 73u) - 0.5) * 2 * snowNoise_;
                double sn = hh + sj - snowFrom_;
                if (!low.empty() && hh + sj < snowAlways_) {
                    const double fx = lu / LS, fy = lv / LS;
                    const int ix = int(fx), iy = int(fy);
                    const double tx = fx - ix, ty = fy - iy;
                    auto Lw = [&](int a, int b) { return double(low[std::size_t(b) * LW + a]); };
                    const double lo = (Lw(ix, iy) * (1 - tx) + Lw(ix + 1, iy) * tx) * (1 - ty) + (Lw(ix, iy + 1) * (1 - tx) + Lw(ix + 1, iy + 1) * tx) * ty;
                    sn = std::min(sn, hh + sj * 0.5 - lo - snowProm_);
                }
                if (sn > 0 && slopeW * (1.0 + rn) <= snowSteep_) mat = &snow;
                else if (sn > 0 && rockMat && *mat != rock) mat = &rock;
            }
            out[std::size_t(cyl * w + cxl)] = *mat == snow ? 2 : *mat == rock ? 1 : (*mat == earth && *mat != ownMat) ? 3 : 0;
        }
    return out;
}

// The belt's set of a chunk: the nearest settlement's culture's build style (the window's setAt over /api/static).
std::string NatureLandSource::chunkSet(Call& call, int cx, int cy) {
    const Cached& c = grid(call, cx, cy);
    const sim::World& wd = *call.w;
    double bd = 1e30;
    const double mx = c.g.x0 + c.g.w / 2.0, my = c.g.y0 + c.g.h / 2.0;
    EntityId best = sim::kNone;
    for (const auto& [id, s] : wd.settlements()) {
        const double d = (s.center.x - mx) * (s.center.x - mx) + (s.center.y - my) * (s.center.y - my);
        if (d < bd) bd = d, best = id;
    }
    if (best == sim::kNone) return {};
    const std::string cult = sim::settlementCulture(wd, best);
    const auto cd = wd.content().peoples.cultures.find(cult);
    auto it = styleSets_.find(cd == wd.content().peoples.cultures.end() ? std::string() : cd->second.buildStyle);
    if (it == styleSets_.end()) it = styleSets_.find("default");
    return it == styleSets_.end() ? std::string() : it->second;
}

void NatureLandSource::placeChunk(Call& call, int cx, int cy, std::vector<NatureDecor>& out, std::vector<std::uint8_t>* busyOut) {
    const Cached& c = grid(call, cx, cy);
    const int w = c.g.w, h = c.g.h, x0 = c.g.x0, y0 = c.g.y0;
    if (w <= 0 || h <= 0) return;
    const double clear = placer_.clearM;
    std::vector<std::uint8_t> busy(std::size_t(w * h), 0);
    auto mark = [&](double ax, double ay, double bx, double by) {
        for (int y = std::max(0, int(std::floor(ay - clear)) - y0); y <= std::min(h - 1, int(std::floor(by + clear)) - y0); ++y)
            for (int x = std::max(0, int(std::floor(ax - clear)) - x0); x <= std::min(w - 1, int(std::floor(bx + clear)) - x0); ++x) busy[std::size_t(y * w + x)] = 1;
    };
    for (int dy = -1; dy <= 1; ++dy)   // the neighbours' walls reach over the border too
        for (int dx = -1; dx <= 1; ++dx) {
            if (cx + dx < 0 || cy + dy < 0) continue;
            const Cached& o = grid(call, cx + dx, cy + dy);
            if (o.g.w <= 0) continue;
            for (const auto& e : o.g.edges) {
                const bool hz = e.axis == 'h';
                mark(e.x, e.y, e.x + (hz ? e.len : 0), e.y + (hz ? 0 : e.len));
            }
            for (const auto& r : o.g.rooms) mark(r.x0, r.y0, r.x1, r.y1);
            for (const auto& th : o.g.things) {
                if (th.nature) continue;
                const double tx = std::round(th.x * 100) / 100, ty = std::round(th.y * 100) / 100;
                mark(tx + clear - 0.6, ty + clear - 0.6, tx - clear + 0.6, ty - clear + 0.6);
            }
        }
    const std::vector<std::uint8_t>& pc = paintCells(call, cx, cy);
    struct Land final : NatureLand {
        NatureLandSource* src = nullptr;
        Call* call = nullptr;
        const std::vector<std::uint8_t>* pcells = nullptr;
        int x0 = 0, y0 = 0, w = 0, h = 0;
        double height(double x, double y) const override { return src->height(*call, x, y); }
        bool snowy(double x, double y) const override {   // the window's snowyAt: the painted cells of the chunk there
            const int gx = int(std::floor(x)), gy = int(std::floor(y));
            if (gx >= x0 && gy >= y0 && gx < x0 + w && gy < y0 + h) return pcells && !pcells->empty() && (*pcells)[std::size_t((gy - y0) * w + gx - x0)] == 2;
            return false;   // a neighbour's paint: not known here (the window may know it; at the border only)
        }
        double corner(int x, int y) const override { return src->corner(*call, x, y); }
    } land;
    land.src = this, land.call = &call, land.pcells = &pc, land.x0 = x0, land.y0 = y0, land.w = w, land.h = h;
    const std::string set = chunkSet(call, cx, cy);
    static const std::string noCrop;
    std::vector<std::string> names = groundNames();
    NatureChunk nc;
    nc.x0 = x0, nc.y0 = y0, nc.w = w, nc.h = h;
    nc.ground = &c.ground, nc.crop = c.crop.empty() ? &noCrop : &c.crop, nc.names = &names;
    nc.pcells = pc.size() == std::size_t(w * h) ? &pc : nullptr;
    std::vector<int> pog;
    for (const auto& m : matOfGround_) pog.push_back(m.empty() ? -1 : 0);
    nc.paintOfGround = &pog;
    nc.set = &set;
    nc.heights = !c.hm.empty();
    nc.busy = &busy;
    placer_.place(nc, land, out, nullptr);
    if (busyOut) *busyOut = std::move(busy);
}

std::vector<NatureDecor> NatureLandSource::chunkDecor(const sim::World& w, int cx, int cy) {
    reloadIfChanged();
    Call call;
    call.w = &w;
    std::vector<NatureDecor> out;
    placeChunk(call, cx, cy, out);
    return out;
}

std::vector<sim::NatureSpot> NatureLandSource::spots(const sim::World& w, double x, double y, double r) {
    reloadIfChanged();
    std::vector<sim::NatureSpot> out;
    if (!loaded() && grassGrounds_.empty()) return out;
    Call call;
    call.w = &w;
    const double size = w.map().sizeM;
    const int cx0 = std::max(0, int(std::floor((x - r) / kChunk))), cx1 = int(std::floor(std::min(size - 1e-6, x + r) / kChunk));
    const int cy0 = std::max(0, int(std::floor((y - r) / kChunk))), cy1 = int(std::floor(std::min(size - 1e-6, y + r) / kChunk));
    std::vector<sim::NatureGone> gone = sim::natureGoneIn(w, x - r - 1, y - r - 1, x + r + 1, y + r + 1);
    std::set<std::string> goneKeys;
    for (const auto& g : gone) goneKeys.insert(sim::natureKey(g.x, g.y));
    const double gc = sim::natureConfig(w).grassCellM;
    for (int cy = cy0; cy <= cy1; ++cy)
        for (int cx = cx0; cx <= cx1; ++cx) {
            std::vector<NatureDecor> decor;
            std::vector<std::uint8_t> busy;
            placeChunk(call, cx, cy, decor, &busy);
            for (const auto& d : decor) {
                if (!d.art || std::hypot(d.x - x, d.y - y) > r) continue;
                if (goneKeys.count(sim::natureKey(d.x, d.y))) continue;
                out.push_back({d.x, d.y, *d.art});
            }
            if (grassGrounds_.empty()) continue;
            // the thick grass: one spot a grass cell whose centre's metre cell grows it (no rooms, plots, paint)
            const Cached& c = grid(call, cx, cy);
            const std::vector<std::uint8_t>& pc = paintCells(call, cx, cy);
            const std::string set = chunkSet(call, cx, cy);
            const auto gs = grassSets_.find(set);
            for (int gy = int(std::floor(c.g.y0 / gc)); (gy + 0.5) * gc < c.g.y0 + c.g.h; ++gy)
                for (int gx = int(std::floor(c.g.x0 / gc)); (gx + 0.5) * gc < c.g.x0 + c.g.w; ++gx) {
                    const double px = (gx + 0.5) * gc, py = (gy + 0.5) * gc;
                    if (px < c.g.x0 || py < c.g.y0 || std::hypot(px - x, py - y) > r) continue;
                    const int lx = int(std::floor(px)) - c.g.x0, ly = int(std::floor(py)) - c.g.y0;
                    const std::size_t i = std::size_t(ly * c.g.w + lx);
                    if (!c.crop.empty() && c.crop[i] != '.') continue;
                    if (!pc.empty() && pc[i]) continue;
                    if (busy.size() > i && busy[i] == 1) continue;   // walls, rooms, things
                    const int g = c.ground[i] - 97;
                    if (g < 0 || g >= int(groundNames().size())) continue;
                    const std::string& gn = groundNames()[std::size_t(g)];
                    if (!grassGrounds_.count(gn) && (gs == grassSets_.end() || !gs->second.count(gn))) continue;
                    out.push_back({px, py, "grass"});
                }
        }
    return out;
}

sim::NatureSource makeNatureSource(const std::string& spritesDir) {
    struct Shared {
        std::mutex mu;
        NatureLandSource src;
        explicit Shared(const std::string& d) : src(d) {}
    };
    auto sh = std::make_shared<Shared>(spritesDir);
    return [sh](const sim::World& w, double x, double y, double r) {
        std::lock_guard<std::mutex> lock(sh->mu);
        return sh->src.spots(w, x, y, r);
    };
}

} // namespace lr::client2d
