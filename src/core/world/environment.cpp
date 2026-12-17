// LR-364: the world over its land - climate, water, biomes, soils - and the whole pipeline.
#include "core/world/world_fields.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <queue>

namespace lr::core::world {
namespace {

constexpr int kDi[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int kDj[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr double kSecPerYr = 3.15576e7;
constexpr float kDry = -1e9f;

double secondsSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void blur(std::vector<float>& v, int n, int passes) {
    std::vector<float> t(v.size());
    for (int p = 0; p < passes; ++p) {
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int a = std::max(0, i - 1), b = std::min(n - 1, i + 1);
                t[std::size_t(j) * n + i] = 0.25f * v[std::size_t(j) * n + a] + 0.5f * v[std::size_t(j) * n + i] +
                                            0.25f * v[std::size_t(j) * n + b];
            }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int a = std::max(0, j - 1), b = std::min(n - 1, j + 1);
                v[std::size_t(j) * n + i] = 0.25f * t[std::size_t(a) * n + i] + 0.5f * t[std::size_t(j) * n + i] +
                                            0.25f * t[std::size_t(b) * n + i];
            }
    }
}

// Rain carried by a wind blowing along (di, dj): the air takes up moisture over the sea and loses
// it slowly over land and fast where the land rises under it (the rain shadow behind a range).
std::vector<float> rainAlong(const Settings& s, const Fields& f, int di, int dj) {
    const int n = f.n;
    std::vector<float> rain(f.height.size(), 0.0f), q(f.height.size(), 0.0f);
    const double step = f.cellM * ((di != 0 && dj != 0) ? std::sqrt(2.0) : 1.0);
    const double eFold = 60000.0;   // metres of flat land that wring out ~63% of the air
    const double full = s.rainMmYr * eFold;
    const int i0 = di > 0 ? 0 : n - 1, iStep = di > 0 ? 1 : -1;
    const int j0 = dj > 0 ? 0 : n - 1, jStep = dj > 0 ? 1 : -1;
    for (int jj = 0, j = j0; jj < n; ++jj, j += jStep)
        for (int ii = 0, i = i0; ii < n; ++ii, i += iStep) {
            const std::size_t k = f.at(i, j);
            const int ui = i - di, uj = j - dj;
            const bool edge = ui < 0 || uj < 0 || ui >= n || uj >= n;
            double air = edge ? full * 0.8 : q[f.at(ui, uj)];
            const double h = std::max(0.0f, f.height[k]);
            if (f.height[k] < 0.0f) {   // over the sea the air fills up again
                air += (full - air) * std::min(1.0, step / 20000.0);
                rain[k] = float(air / eFold * 0.6);
                q[k] = float(air);
                continue;
            }
            const double hu = edge ? h : std::max(0.0f, f.height[f.at(ui, uj)]);
            const double rise = std::max(0.0, h - hu);
            // LR-390: the land gives back what it evaporates, so a lee is drier, not a desert
            if (s.rainRecycleM > 0.0) {
                const double back = s.recycleShare * full;
                if (air < back) air += (back - air) * std::min(1.0, step / s.rainRecycleM);
            }
            const double lose = std::min(0.6, step / eFold + s.orographic * rise / std::max(1.0, s.orographicScaleM));
            const double fall = air * lose;
            rain[k] = float(fall / step);
            q[k] = float(air - fall);
        }
    return rain;
}

} // namespace

const char* biomeName(Biome b) {
    static const char* names[] = {"ocean", "lake",    "marsh",  "meadow", "steppe", "forest", "conifer",
                                  "tundra", "alpine", "rock",   "snow",   "desert", "beach"};
    return std::size_t(b) < std::size(names) ? names[std::size_t(b)] : "meadow";
}

void climate(const Settings& s, Fields& f) {
    const int n = f.n;
    f.temperature.assign(f.height.size(), 0.0f);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = f.at(i, j);
            const double poleward = 1.0 - double(j) / double(n - 1);   // the north (y = 0) is colder
            f.temperature[k] = float(s.seaLevelTempC - s.polewardTempC * poleward -
                                     s.lapseCPerKm * std::max(0.0f, f.height[k]) / 1000.0);
        }
    // the prevailing wind: from the sea's side, between two of the eight directions
    const int side = int(s.seed % 4);
    const double base = (side == 0 ? 0.0 : side == 1 ? 90.0 : side == 2 ? 180.0 : 270.0) +
                        double(int((s.seed >> 12) % 61) - 30);
    const double oct = base / 45.0;
    const int d0 = int(std::floor(oct)) & 7, d1 = (d0 + 1) & 7;
    const float w1 = float(oct - std::floor(oct));
    const std::vector<float> r0 = rainAlong(s, f, kDi[d0], kDj[d0]);
    const std::vector<float> r1 = rainAlong(s, f, kDi[d1], kDj[d1]);
    f.rain.resize(f.height.size());
    for (std::size_t k = 0; k < f.rain.size(); ++k) f.rain[k] = r0[k] * (1 - w1) + r1[k] * w1;
    blur(f.rain, n, std::max(2, int(600.0 / f.cellM)));
}

void hydrology(const Settings& s, Fields& f) {
    const int n = f.n;
    const std::size_t nn = f.height.size();
    f.water.assign(nn, kDry);
    f.lakeOf.assign(nn, -1);
    f.lakes.clear();
    f.rivers.clear();
    // the sea: below sea level and joined to it from the map's edge
    std::vector<std::uint32_t> stack;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            if ((i == 0 || j == 0 || i == n - 1 || j == n - 1) && f.height[f.at(i, j)] < 0.0f) {
                f.water[f.at(i, j)] = 0.0f;
                stack.push_back(std::uint32_t(f.at(i, j)));
            }
    while (!stack.empty()) {
        const std::uint32_t k = stack.back();
        stack.pop_back();
        const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
        for (int d = 0; d < 8; d += 2) {
            const int a = i + kDi[d], b = j + kDj[d];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const std::size_t q = f.at(a, b);
            if (f.height[q] < 0.0f && !f.wet(q)) {
                f.water[q] = 0.0f;
                stack.push_back(std::uint32_t(q));
            }
        }
    }
    // hollows: the level each would fill to (priority-flood from the sea and the edge)
    std::vector<float> level = f.height;
    {
        std::vector<std::uint8_t> seen(nn, 0);
        using Item = std::pair<float, std::uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        bool sea = false;
        for (std::size_t k = 0; k < nn && !sea; ++k) sea = f.wet(k);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const std::size_t k = f.at(i, j);
                // the lakes spill to the sea (a land edge only where there is none), as the rivers run
                if (sea ? f.wet(k) : (i == 0 || j == 0 || i == n - 1 || j == n - 1)) {
                    seen[k] = 1;
                    open.emplace(level[k], std::uint32_t(k));
                }
            }
        while (!open.empty()) {
            const auto [z, k] = open.top();
            open.pop();
            const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
            for (int d = 0; d < 8; ++d) {
                const int a = i + kDi[d], b = j + kDj[d];
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                const std::size_t q = f.at(a, b);
                if (seen[q]) continue;
                seen[q] = 1;
                level[q] = std::max(level[q], z);
                open.emplace(level[q], std::uint32_t(q));
            }
        }
    }
    // each hollow holds the lake its water balance allows: full to the brim when the inflow beats
    // the evaporation off the full lake, else lower, never spilling (endorheic)
    const double evap = s.evaporationMmYr * 1e-3;   // m / yr
    const double cellA = f.cellM * f.cellM;
    std::vector<std::int32_t> comp(nn, -1);
    std::vector<std::uint32_t> cells;
    for (std::size_t k0 = 0; k0 < nn; ++k0) {
        if (comp[k0] >= 0 || f.wet(k0) || level[k0] - f.height[k0] < 0.3f) continue;
        cells.clear();
        stack.assign(1, std::uint32_t(k0));
        comp[k0] = std::int32_t(f.lakes.size());
        double inflow = 0;
        float maxDepth = 0;
        while (!stack.empty()) {
            const std::uint32_t k = stack.back();
            stack.pop_back();
            cells.push_back(k);
            inflow = std::max(inflow, double(f.discharge.empty() ? 0.0f : f.discharge[k]));
            maxDepth = std::max(maxDepth, level[k] - f.height[k]);
            const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
            for (int d = 0; d < 8; ++d) {
                const int a = i + kDi[d], b = j + kDj[d];
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                const std::size_t q = f.at(a, b);
                if (comp[q] < 0 && !f.wet(q) && level[q] - f.height[q] >= 0.3f && level[q] == level[k0]) {
                    comp[q] = comp[k0];
                    stack.push_back(std::uint32_t(q));
                }
            }
        }
        if (double(cells.size()) * cellA < 20000.0 || maxDepth < 1.5f) continue;   // a pond: the soil's wetness shows it
        std::sort(cells.begin(), cells.end(), [&](std::uint32_t a, std::uint32_t b) {
            return f.height[a] != f.height[b] ? f.height[a] < f.height[b] : a < b;
        });
        const double inYr = inflow * kSecPerYr;
        Lake lake;
        lake.level = level[k0];
        std::size_t wetCells = cells.size();
        if (inYr < evap * cellA * double(cells.size())) {
            lake.endorheic = true;
            wetCells = std::clamp<std::size_t>(std::size_t(inYr / (evap * cellA)), 1, cells.size());
            lake.level = f.height[cells[wetCells - 1]] + 0.2f;
        }
        lake.area = float(double(wetCells) * cellA);
        const std::int32_t id = std::int32_t(f.lakes.size());
        for (std::size_t c = 0; c < wetCells; ++c) {
            f.water[cells[c]] = lake.level;
            f.lakeOf[cells[c]] = id;
        }
        f.lakes.push_back(lake);
    }
    // rivers: the cells that carry more than riverQ, traced from their heads down the steepest way
    std::vector<std::uint8_t> isRiver(nn, 0), hasUp(nn, 0);
    for (std::size_t k = 0; k < nn; ++k)
        if (!f.wet(k) && f.discharge[k] >= s.riverQ && f.flowDir[k] != 255) isRiver[k] = 1;
    auto down = [&](std::size_t k) -> std::int64_t {
        const std::uint8_t d = f.flowDir[k];
        if (d == 255) return -1;
        const int i = int(k % std::size_t(n)) + kDi[d], j = int(k / std::size_t(n)) + kDj[d];
        return (i < 0 || j < 0 || i >= n || j >= n) ? -1 : std::int64_t(f.at(i, j));
    };
    for (std::size_t k = 0; k < nn; ++k)
        if (isRiver[k])
            if (const std::int64_t d = down(k); d >= 0) hasUp[std::size_t(d)] = 1;
    std::vector<std::int32_t> riverOf(nn, -1);
    for (std::size_t head = 0; head < nn; ++head) {
        if (!isRiver[head] || hasUp[head]) continue;
        River r;
        const std::int32_t id = std::int32_t(f.rivers.size());
        float surface = 1e30f;
        std::int64_t k = std::int64_t(head);
        while (k >= 0) {
            const std::size_t c = std::size_t(k);
            if (riverOf[c] >= 0) {   // joins a river already traced: ends on its bed
                r.into = riverOf[c];
                RiverPoint p;
                p.x = float(double(c % std::size_t(n)) * f.cellM);
                p.y = float(double(c / std::size_t(n)) * f.cellM);
                p.q = f.discharge[c];
                p.width = r.points.empty() ? 1.5f : r.points.back().width;
                p.depth = r.points.empty() ? 0.3f : r.points.back().depth;
                p.surface = std::min(surface, f.height[c]);
                r.points.push_back(p);
                break;
            }
            const float q = f.discharge[c];
            surface = std::min(surface, f.height[c]);
            RiverPoint p;
            p.x = float(double(c % std::size_t(n)) * f.cellM);
            p.y = float(double(c / std::size_t(n)) * f.cellM);
            p.q = q;
            p.width = float(std::clamp(2.6 * std::sqrt(double(q)), 1.5, 250.0));
            p.depth = float(std::clamp(0.35 * std::pow(double(q), 0.4), 0.3, 12.0));
            p.surface = surface;
            r.points.push_back(p);
            if (f.wet(c) || !isRiver[c]) break;   // into the sea or a lake
            riverOf[c] = id;
            k = down(c);
        }
        if (r.points.size() >= 2) f.rivers.push_back(std::move(r));
    }
    // the traced lines follow 8 directions: smooth them (Chaikin, twice) and let them wander a little
    // (meanders a few widths across, a dozen widths long), quiet at both ends so they still meet
    for (std::size_t id = 0; id < f.rivers.size(); ++id) {
        std::vector<RiverPoint>& pts = f.rivers[id].points;
        for (int pass = 0; pass < 2 && pts.size() >= 3; ++pass) {
            std::vector<RiverPoint> out;
            out.reserve(pts.size() * 2);
            out.push_back(pts.front());
            for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                auto mix = [](const RiverPoint& a, const RiverPoint& b, float t) {
                    RiverPoint m;
                    m.x = a.x + (b.x - a.x) * t, m.y = a.y + (b.y - a.y) * t;
                    m.width = a.width + (b.width - a.width) * t, m.depth = a.depth + (b.depth - a.depth) * t;
                    m.surface = a.surface + (b.surface - a.surface) * t, m.q = a.q + (b.q - a.q) * t;
                    return m;
                };
                if (i > 0) out.push_back(mix(pts[i], pts[i + 1], 0.25f));
                if (i + 2 < pts.size()) out.push_back(mix(pts[i], pts[i + 1], 0.75f));
            }
            out.push_back(pts.back());
            pts.swap(out);
        }
        if (pts.size() < 3) continue;
        const double phase = double((s.seed * 2654435761ull + id * 40503ull) % 6283) / 1000.0;
        std::vector<double> along(pts.size(), 0.0);
        for (std::size_t i = 1; i < pts.size(); ++i)
            along[i] = along[i - 1] + std::hypot(double(pts[i].x - pts[i - 1].x), double(pts[i].y - pts[i - 1].y));
        const double total = along.back();
        std::vector<RiverPoint> moved = pts;
        for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
            const double w = pts[i].width;
            const double amp = std::clamp(2.0 * w, 3.0, 28.0), wave = std::clamp(14.0 * w, 60.0, 420.0);
            const double ends = std::min(1.0, std::min(along[i], total - along[i]) / (3.0 * f.cellM + wave * 0.25));
            const double t = along[i] / wave * 6.28318530718 + phase;
            const double off = amp * ends * (0.7 * std::sin(t) + 0.3 * std::sin(2.3 * t + 1.7 * phase));
            const double dx = pts[i + 1].x - pts[i - 1].x, dy = pts[i + 1].y - pts[i - 1].y, l = std::max(1e-6, std::hypot(dx, dy));
            moved[i].x = float(pts[i].x - dy / l * off);
            moved[i].y = float(pts[i].y + dx / l * off);
        }
        pts.swap(moved);
    }
}

void biomesAndSoils(const Settings& s, Fields& f) {
    const int n = f.n;
    const std::size_t nn = f.height.size();
    f.biome.assign(nn, Biome::meadow);
    f.soil.assign(nn, Soil::loam);
    f.soilDepth.assign(nn, 0.0f);
    f.sediment.assign(nn, 0.0f);
    f.wetness.assign(nn, 0.0f);
    // the coast: land within a few cells of the sea
    std::vector<std::uint8_t> nearSea(nn, 0);
    const int reach = std::max(1, int(30.0 / f.cellM + 0.5));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            if (f.wet(f.at(i, j)) && f.lakeOf[f.at(i, j)] < 0)
                for (int b = std::max(0, j - reach); b <= std::min(n - 1, j + reach); ++b)
                    for (int a = std::max(0, i - reach); a <= std::min(n - 1, i + reach); ++a) nearSea[f.at(a, b)] = 1;
    const double talusSoft = s.talusSoft;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = f.at(i, j);
            const int a0 = std::max(0, i - 1), a1 = std::min(n - 1, i + 1), b0 = std::max(0, j - 1), b1 = std::min(n - 1, j + 1);
            const double gx = (f.height[f.at(a1, j)] - f.height[f.at(a0, j)]) / ((a1 - a0) * f.cellM);
            const double gy = (f.height[f.at(i, b1)] - f.height[f.at(i, b0)]) / ((b1 - b0) * f.cellM);
            const double slope = std::sqrt(gx * gx + gy * gy);
            const double lap = (f.height[f.at(a0, j)] + f.height[f.at(a1, j)] + f.height[f.at(i, b0)] + f.height[f.at(i, b1)] -
                                4.0 * f.height[k]) / (f.cellM * f.cellM);
            const double specific = double(f.area[k]) / f.cellM;
            const double twi = std::clamp(std::log(std::max(1.0, specific) / std::max(0.001, slope)), 0.0, 20.0);
            f.wetness[k] = float(twi);
            const double T = f.temperature[k], P = f.rain[k];
            // loose deposit: where water gathers and the ground flattens (fans, floodplains)
            const double gathered = std::clamp(std::log10(std::max(1.0, double(f.area[k]))) - 4.5, 0.0, 3.0);
            const double flat = 1.0 - std::clamp(slope / 0.08, 0.0, 1.0);
            f.sediment[k] = float(gathered * flat * (lap > 0 ? 1.0 : 0.5));
            // the soil: thick on gentle concave ground, thin on steep convex ground
            const double depth = std::max(0.0, 1.4 * (1.0 - std::clamp(slope / 0.9, 0.0, 1.0)) *
                                                   (1.0 + std::clamp(lap * 400.0, -0.6, 0.6)) * (1.2 - 0.6 * f.hardness[k])) +
                                 f.sediment[k];
            f.soilDepth[k] = float(depth);
            Biome b;
            Soil so = Soil::loam;
            if (f.wet(k)) {
                b = f.lakeOf[k] >= 0 ? Biome::lake : Biome::ocean;
                so = Soil::sand;
            } else if (nearSea[k] && f.height[k] < 3.0f && slope < 0.15) {
                b = Biome::beach;
                so = Soil::sand;
            } else if (T < -2.5) {   // the lasting snow (a year's mean under ~-3, the Alps' snow line): it clings up to ~50 degrees, walls stay bare
                b = slope > 1.2 ? Biome::rock : Biome::snow;
                so = Soil::rock;
            } else if (slope > std::max(talusSoft * 0.85,
                                        // LR-392: bare rock from ~42 degrees by the tree line and on hard beds; below, in
                                        // the warm, the woods and turf hold on soft rock up to ~52 (the mountainsides
                                        // green, their tops and walls rock: not whole ranges of bare stone)
                                        1.34 - 0.4 * std::clamp((4.0 - T) / 6.0, 0.0, 1.0) - 0.3 * (f.hardness[k] - 0.5))) {
                b = Biome::rock;
                so = Soil::rock;
            } else if (twi > s.marshTwi && slope < s.marshSlope && T > -1.0 && P > 600.0) {
                b = Biome::marsh;
                so = Soil::peat;
            } else if (T < -0.5) {   // above the tree line
                b = slope > 0.3 ? Biome::alpine : Biome::tundra;
            } else if (P < s.steppeRainMm) {
                b = T > 14.0 ? Biome::desert : Biome::steppe;
            } else if (P < s.meadowRainMm) {
                b = T > 12.0 ? Biome::steppe : Biome::meadow;   // a dry north is grassland, not a steppe
            } else if (T < -0.5 + s.subalpineMeadowC && slope < 0.6) {
                b = Biome::meadow;   // LR-390: mountain meadows just under the tree line (the pastures over the woods)
            } else if (s.floodplainSediment > 0.0 && f.sediment[k] > s.floodplainSediment && slope < s.floodplainSlope) {
                b = Biome::meadow;   // LR-390: a floodplain: flooded each spring, its woods give way to wet meadows
            } else if (T < 6.0) {   // the mountain and northern forest belt: spruce, fir, pine
                b = Biome::conifer;
            } else {
                // a warm, drier south is open land with groves (a Mediterranean meadow, the tint says how dry),
                // not a steppe; the wetter and cooler, the more of it is forest
                b = P > s.forestRainMm + 25.0 * std::max(0.0, double(T) - 10.0) ? Biome::forest : Biome::meadow;
            }
            if (so == Soil::loam) {
                if (depth < 0.15) so = Soil::rock;
                else if (depth < 0.45) so = Soil::stony;
                else if (f.sediment[k] > 0.8) so = Soil::alluvium;
            }
            f.biome[k] = b;
            f.soil[k] = so;
        }
}

namespace {
// Catmull-Rom resample of the heights to a finer grid over the same world.
std::vector<float> upsample(const Fields& f, int n2, double cell2) {
    std::vector<float> out(std::size_t(n2) * std::size_t(n2));
    auto at = [&](int i, int j) {
        i = std::clamp(i, 0, f.n - 1);
        j = std::clamp(j, 0, f.n - 1);
        return double(f.height[f.at(i, j)]);
    };
    auto cr = [](double p0, double p1, double p2, double p3, double t) {
        return p1 + 0.5 * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
    };
    for (int j = 0; j < n2; ++j)
        for (int i = 0; i < n2; ++i) {
            const double fx = i * cell2 / f.cellM, fy = j * cell2 / f.cellM;
            const int x = std::min(int(fx), f.n - 2), y = std::min(int(fy), f.n - 2);
            const double tx = fx - x, ty = fy - y;
            double row[4];
            for (int r = 0; r < 4; ++r)
                row[r] = cr(at(x - 1, y - 1 + r), at(x, y - 1 + r), at(x + 1, y - 1 + r), at(x + 2, y - 1 + r), tx);
            out[std::size_t(j) * std::size_t(n2) + std::size_t(i)] = float(cr(row[0], row[1], row[2], row[3], ty));
        }
    return out;
}
std::vector<float> upsampleField(const Fields& f, const std::vector<float>& v, int n2, double cell2) {
    std::vector<float> out(std::size_t(n2) * std::size_t(n2));
    for (int j = 0; j < n2; ++j)
        for (int i = 0; i < n2; ++i) out[std::size_t(j) * std::size_t(n2) + std::size_t(i)] = f.sample(v, i * cell2, j * cell2);
    return out;
}
} // namespace

Fields generate(const Settings& s, Timings* t) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    Timings tm;
    const int finest = std::clamp(s.samples, 64, 2048);
    std::vector<int> levels;
    for (int n = finest; n >= 64 && levels.size() < 3; n /= 2) levels.insert(levels.begin(), n);
    Fields f;
    std::vector<float> uplift;
    for (std::size_t li = 0; li < levels.size(); ++li) {
        const int n2 = levels[li];
        const double cell2 = s.sizeM / double(n2 - 1);
        auto ts = Clock::now();
        if (li == 0) {
            f.n = n2;
            f.cellM = cell2;
            tectonics(s, f, uplift);
        } else {
            std::vector<float> h = upsample(f, n2, cell2);
            std::vector<float> rain = upsampleField(f, f.rain, n2, cell2);
            std::vector<float> up = upsampleField(f, uplift, n2, cell2);
            std::vector<float> hard = upsampleField(f, f.hardness, n2, cell2);
            f.n = n2;
            f.cellM = cell2;
            f.height.swap(h);
            f.rain.swap(rain);
            uplift.swap(up);
            f.hardness.swap(hard);
        }
        tm.tectonics += std::chrono::duration<double>(Clock::now() - ts).count();
        ts = Clock::now();
        if (li == 0) {
            erode(s, f, uplift, s.years * 0.6, nullptr);
            tm.erosion += std::chrono::duration<double>(Clock::now() - ts).count();
            ts = Clock::now();
            climate(s, f);
            tm.climate += std::chrono::duration<double>(Clock::now() - ts).count();
            ts = Clock::now();
            erode(s, f, uplift, s.years * 0.4, &f.rain);
        } else {
            // the finer levels carve the gullies and screes into the valleys the coarse level laid out
            Settings fine = s;
            fine.kd = s.kdFine;
            erode(fine, f, uplift, s.years * (li == 1 ? 0.12 : 0.05), &f.rain);
        }
        tm.erosion += std::chrono::duration<double>(Clock::now() - ts).count();
    }
    auto ts = Clock::now();
    climate(s, f);
    tm.climate += std::chrono::duration<double>(Clock::now() - ts).count();
    ts = Clock::now();
    route(f, &f.rain);
    hydrology(s, f);
    tm.hydrology = std::chrono::duration<double>(Clock::now() - ts).count();
    ts = Clock::now();
    biomesAndSoils(s, f);
    tm.biomes = std::chrono::duration<double>(Clock::now() - ts).count();
    tm.total = secondsSince(t0);
    if (t) *t = tm;
    return f;
}

} // namespace lr::core::world
