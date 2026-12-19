// LR-364: the land's form - tectonics, routing, fluvial erosion (world_fields.hpp).
#include "core/world/world_fields.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

#include "sim/terrain_gen.hpp"

namespace lr::core::world {
namespace {
// LR-396 (owner's spec 4.2: the mountains in repeated sharp shields): thermal slumping that keeps the mass. Every
// land cell gives half of its greatest excess over the talus (its rock's) to its lower neighbours in proportion to
// their excess, read from the heights and written to a buffer (no dependence on the order); the distances are the
// grid's (sides and diagonals). It replaces a cap along the flow alone, which cut every slope to one plane and threw
// the rock away.
void slump(Fields& f, const Settings& s, std::vector<float>& buf) {
    const int n = f.n;
    const int di[8] = {1, 1, 0, -1, -1, -1, 0, 1}, dj[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    const float side = float(f.cellM), diag = float(std::sqrt(2.0) * f.cellM);
    buf = f.height;
    for (int j = 1; j < n - 1; ++j)
        for (int i = 1; i < n - 1; ++i) {
            const std::size_t k = f.at(i, j);
            const float h = f.height[k];
            if (h <= 0.f) continue;   // the sea floor keeps its own
            const float talus = float(s.talusSoft + (s.talusHard - s.talusSoft) * double(f.hardness[k]));
            float ex[8], sum = 0.f, most = 0.f;
            for (int d = 0; d < 8; ++d) {
                const float e = h - f.height[f.at(i + di[d], j + dj[d])] - talus * ((d & 1) ? diag : side);
                ex[d] = e > 0.f ? e : 0.f;
                sum += ex[d], most = std::max(most, ex[d]);
            }
            if (most <= 0.f) continue;
            const float move = 0.5f * most;
            buf[k] -= move;
            for (int d = 0; d < 8; ++d)
                if (ex[d] > 0.f) buf[f.at(i + di[d], j + dj[d])] += move * ex[d] / sum;
        }
    f.height.swap(buf);
}


constexpr int kDi[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int kDj[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr double kSecPerYr = 3.15576e7;

double noise(double x, double y, double scale, int oct, bool ridged, std::uint64_t seed, std::uint32_t salt) {
    return sim::terrain_gen::fbm(x / scale, y / scale, oct, ridged, std::uint32_t(seed * 0x9E3779B1u) ^ salt);
}
double smooth01(double e0, double e1, double x) {
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// The routing of one pass: cells from the outlets up (each after its receiver), each one's steepest
// receiver on the epsilon-filled surface (Barnes 2014: every cell drains, hollows included).
struct Routing {
    std::vector<std::uint32_t> order;
    std::vector<std::int32_t> rec;   // -1: an outlet
    std::vector<float> dist;         // to the receiver
    std::vector<float> filled;
};

// the sea is the base level; with no sea, the map's edge. A land edge beside a sea is no outlet: the
// land drains to its sea (water leaving by a land edge would keep every river a brook)
// The sea: cells below 0 joined to the map's edge through cells below 0. A hollow inland below 0 (a
// river's bed cut down to the base level) is no sea: water passes through it, never vanishes there.
std::vector<std::uint8_t> seaMask(const Fields& f) {
    const int n = f.n;
    std::vector<std::uint8_t> sea(f.height.size(), 0);
    std::vector<std::uint32_t> stack;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            if ((i == 0 || j == 0 || i == n - 1 || j == n - 1) && f.height[f.at(i, j)] < 0.0f) {
                sea[f.at(i, j)] = 1;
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
            if (!sea[q] && f.height[q] < 0.0f) {
                sea[q] = 1;
                stack.push_back(std::uint32_t(q));
            }
        }
    }
    return sea;
}
bool outlet(const Fields& f, const std::vector<std::uint8_t>& seaCells, bool sea, int i, int j, std::size_t k) {
    return seaCells[k] != 0 || (!sea && (i == 0 || j == 0 || i == f.n - 1 || j == f.n - 1));
}

// salt 0: each cell's steepest receiver. Otherwise one of its downhill neighbours by chance, weighted by
// the slope (a stochastic D8, as in Cordonnier et al.): over the passes of the erosion the channels
// stop running along the grid's 8 directions and wander as valleys do
Routing routeCells(const Fields& f, std::uint64_t salt = 0) {
    const int n = f.n;
    const std::size_t nn = std::size_t(n) * std::size_t(n);
    Routing r;
    r.order.reserve(nn);
    r.rec.assign(nn, -1);
    r.dist.assign(nn, 1.0f);
    r.filled = f.height;
    std::vector<std::uint8_t> seen(nn, 0);
    using Item = std::pair<float, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    const std::vector<std::uint8_t> seaCells = seaMask(f);
    const bool sea = std::find(seaCells.begin(), seaCells.end(), std::uint8_t(1)) != seaCells.end();
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = f.at(i, j);
            if (outlet(f, seaCells, sea, i, j, k)) {
                seen[k] = 1;
                open.emplace(r.filled[k], std::uint32_t(k));
            }
        }
    while (!open.empty()) {
        const auto [z, k] = open.top();
        open.pop();
        r.order.push_back(k);
        const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
        for (int d = 0; d < 8; ++d) {
            const int a = i + kDi[d], b = j + kDj[d];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const std::size_t q = f.at(a, b);
            if (seen[q]) continue;
            seen[q] = 1;
            r.filled[q] = std::max(r.filled[q], std::nextafter(z, 1e30f) + 1e-4f);
            open.emplace(r.filled[q], std::uint32_t(q));
        }
    }
    const float diag = float(std::sqrt(2.0) * f.cellM), side = float(f.cellM);
    for (const std::uint32_t k : r.order) {
        const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
        if (outlet(f, seaCells, sea, i, j, k)) continue;
        float best = 0, sum = 0;
        float slopes[8] = {};
        for (int d = 0; d < 8; ++d) {
            const int a = i + kDi[d], b = j + kDj[d];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const std::size_t q = f.at(a, b);
            const float l = (d & 1) ? diag : side;
            const float s = (r.filled[k] - r.filled[q]) / l;
            if (s > 0) slopes[d] = s, sum += s;
            if (s > best) {
                best = s;
                r.rec[k] = std::int32_t(q);
                r.dist[k] = l;
            }
        }
        if (salt != 0 && sum > 0) {
            std::uint64_t h = (std::uint64_t(k) + 1) * 0x9E3779B97F4A7C15ull ^ salt * 0xC2B2AE3D27D4EB4Full;
            h ^= h >> 31, h *= 0xBF58476D1CE4E5B9ull, h ^= h >> 29;
            float pick = float(double(h >> 11) * (1.0 / 9007199254740992.0)) * sum;
            for (int d = 0; d < 8; ++d) {
                if (slopes[d] <= 0) continue;
                pick -= slopes[d];
                if (pick <= 0) {
                    r.rec[k] = std::int32_t(f.at(i + kDi[d], j + kDj[d]));
                    r.dist[k] = (d & 1) ? diag : side;
                    break;
                }
            }
        }
    }
    return r;
}

// Drainage area by multiple flow directions (Quinn 1991: slope x contour length), from the top
// down; `rain` (mm/yr) turns it into discharge.
void accumulate(Fields& f, const Routing& r, const std::vector<float>* rain) {
    const int n = f.n;
    const std::size_t nn = std::size_t(n) * std::size_t(n);
    const double cellA = f.cellM * f.cellM;
    f.area.assign(nn, 0.0f);
    f.discharge.assign(nn, 0.0f);
    std::vector<double> a(nn, 0.0), q(nn, 0.0);
    const std::size_t inflow = f.inflowArea > 0 && f.inflowX >= 0
        ? f.at(std::clamp(int(f.inflowX / f.cellM + 0.5), 0, n - 1), std::clamp(int(f.inflowY / f.cellM + 0.5), 0, n - 1))
        : nn;
    const float diag = float(std::sqrt(2.0) * f.cellM), side = float(f.cellM);
    for (auto it = r.order.rbegin(); it != r.order.rend(); ++it) {
        const std::uint32_t k = *it;
        a[k] += cellA;
        q[k] += cellA * (rain ? double((*rain)[k]) : 800.0) * 1e-3 / kSecPerYr;
        if (k == inflow) a[k] += f.inflowArea, q[k] += f.inflowQ;
        f.area[k] = float(a[k]);
        f.discharge[k] = float(q[k]);
        if (r.rec[k] < 0) continue;
        if (a[k] > 2.0e5) {   // a channel: the water keeps to its bed (MFD only spreads it on the slopes)
            a[std::size_t(r.rec[k])] += a[k];
            q[std::size_t(r.rec[k])] += q[k];
            continue;
        }
        const int i = int(k % std::uint32_t(n)), j = int(k / std::uint32_t(n));
        double w[8] = {}, sum = 0;
        for (int d = 0; d < 8; ++d) {
            const int ii = i + kDi[d], jj = j + kDj[d];
            if (ii < 0 || jj < 0 || ii >= n || jj >= n) continue;
            const std::size_t nb = f.at(ii, jj);
            const double drop = double(r.filled[k]) - double(r.filled[nb]);
            if (drop <= 0) continue;
            w[d] = drop / ((d & 1) ? diag : side) * ((d & 1) ? 0.354 : 0.5);
            sum += w[d];
        }
        for (int d = 0; d < 8; ++d)
            if (w[d] > 0) {
                const std::size_t nb = f.at(i + kDi[d], j + kDj[d]);
                a[nb] += a[k] * w[d] / sum;
                q[nb] += q[k] * w[d] / sum;
            }
    }
}

} // namespace

float Fields::sample(const std::vector<float>& v, double x, double y) const {
    const double fx = std::clamp(x / cellM, 0.0, double(n - 1)), fy = std::clamp(y / cellM, 0.0, double(n - 1));
    const int i = std::min(int(fx), n - 2), j = std::min(int(fy), n - 2);
    const double tx = fx - i, ty = fy - j;
    const double a = v[at(i, j)] * (1 - tx) + v[at(i + 1, j)] * tx;
    const double b = v[at(i, j + 1)] * (1 - tx) + v[at(i + 1, j + 1)] * tx;
    return float(a * (1 - ty) + b * ty);
}

void tectonics(const Settings& s, Fields& f, std::vector<float>& uplift) {
    const int n = f.n;
    const std::size_t nn = std::size_t(n) * std::size_t(n);
    uplift.assign(nn, 0.0f);
    f.hardness.assign(nn, 0.5f);
    const bool keepHeight = f.height.size() == nn;
    if (!keepHeight) f.height.assign(nn, 0.0f);
    // the sea along one side, or two meeting at a corner
    const int side = int(s.seed % 4);
    const bool two = ((s.seed >> 2) & 1) != 0;
    const double reach = two ? 1.0 - std::sqrt(std::max(0.0, 1.0 - s.seaShare)) : s.seaShare;
    // strata: hard and soft beds along a dipping plane, for ledges and mesas
    const double dipA = double((s.seed >> 8) % 360) * 3.14159265358979 / 180.0;
    // the shapes grow with the world, slower than it (a bigger world has more ranges, not just wider ones)
    const double grow = std::sqrt(std::max(1.0, s.sizeM / 12000.0));
    // an island: its outline from a warped ellipse, its far side to the map's edge kept as sea
    const double islandA = double((s.seed >> 20) % 360) * 3.14159265358979 / 180.0;
    // a river from beyond the map enters on the side across from the sea, somewhere along its middle
    if (s.inflowKm2 > 0 && !s.island) {
        const double along = s.sizeM * (0.3 + 0.4 * double((s.seed >> 12) % 1000) / 999.0);
        const double edge = s.sizeM - f.cellM * 0.5;
        const int far = (side + 2) % 4;   // fromSide: 0 x=0, 1 y=0, 2 x=max, 3 y=max
        f.inflowX = far == 0 ? 0.0 : far == 2 ? edge : along;
        f.inflowY = far == 1 ? 0.0 : far == 3 ? edge : along;
        f.inflowArea = s.inflowKm2 * 1e6;
        f.inflowQ = f.inflowArea * s.rainMmYr * 1e-3 / kSecPerYr;   // as the rain on the map runs off (accumulate)
    }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = f.at(i, j);
            const double x = i * f.cellM, y = j * f.cellM;
            const double u = x / s.sizeM, v = y / s.sizeM;
            const double fromSide[4] = {u, v, 1 - u, 1 - v};
            double t = fromSide[side];
            if (two) t = std::min(t, fromSide[(side + 1) % 4]);
            double coast = t - reach + 0.07 * noise(x, y, 2600, 4, false, s.seed, 11);
            if (s.island) {
                // an ellipse 1.45:1 turned by the seed, warped twice: capes, bays, a ragged shore; ~seaShare
                // of the map's area left to the sea (the corners and a margin all round)
                const double cu = u - 0.5 + 0.13 * noise(x, y, 11000 * grow, 3, false, s.seed, 13),
                             cv = v - 0.5 + 0.13 * noise(x, y, 11000 * grow, 3, false, s.seed, 14);
                const double ra = cu * std::cos(islandA) + cv * std::sin(islandA), rb = -cu * std::sin(islandA) + cv * std::cos(islandA);
                const double r = std::sqrt(ra * ra / (1.2 * 1.2) + rb * rb / (0.83 * 0.83));
                const double edgeR = std::sqrt((1.0 - s.seaShare) / 3.14159265358979);
                coast = (edgeR - r) * 0.9 + 0.09 * noise(x, y, 4200 * grow, 4, false, s.seed, 11) +
                        0.02 * noise(x, y, 700, 3, false, s.seed, 12);
            }
            const double wx = x + 1100 * grow * noise(x, y, 3800 * grow, 3, false, s.seed, 21);
            const double wy = y + 1100 * grow * noise(x, y, 3800 * grow, 3, false, s.seed, 22);
            const double ridge = noise(wx, wy, 5200 * grow, 4, true, s.seed, 31);   // 0..1, high along lines
            const double belt = smooth01(1.0 - s.beltShare, 1.0 - s.beltShare * 0.35, ridge) *
                                (0.55 + 0.45 * noise(x, y, 7000 * grow, 2, false, s.seed, 41)) * smooth01(0.0, 0.12, coast);
            // basins (broad lowlands that barely rise: plains and floodplains) and uplands between them
            const double basin = smooth01(-0.15, 0.25, noise(x, y, 4200 * grow, 3, false, s.seed, 91));
            const double plains = s.lowlandUplift * (0.35 + 0.65 * basin) *
                                  (0.5 + 1.0 * (0.5 + 0.5 * noise(x, y, 1700, 3, false, s.seed, 81)));
            // the coastal plain rises gently from the shore; ranges stand back from it
            // LR-392: the skirts: a band nearly twice the core's width round the same ridge lines, rising gently into it
            const double skirt = s.foothills * smooth01(1.0 - s.beltShare * 1.8, 1.0 - s.beltShare * 0.6, ridge) *
                                 (0.6 + 0.4 * noise(x, y, 3000 * grow, 2, false, s.seed, 42)) * smooth01(0.0, 0.15, coast);
            const double up = coast < 0 ? 0.0 : (plains * smooth01(0.0, 0.18, coast) + (1.0 - s.lowlandUplift) * std::max({0.0, belt, skirt}));
            uplift[k] = float(up);
            const double beds = std::sin((x * std::cos(dipA) + y * std::sin(dipA)) / 140.0 +
                                         2.5 * noise(x, y, 1500, 2, false, s.seed, 51));
            const double hard = 0.45 + 0.25 * noise(x, y, 2200, 3, false, s.seed, 61) + 0.22 * smooth01(0.2, 0.7, beds) +
                                0.2 * belt +
                                // LR-396 (spec 4.1: geological regions): ~8 km provinces of old worn rock (soft: the
                                // talus and the streams round it) and of young hard massifs (steep, rocky)
                                0.3 * (smooth01(-0.25, 0.25, noise(x, y, 8000 * grow, 2, false, s.seed, 71)) - 0.5);
            f.hardness[k] = float(std::clamp(hard, 0.0, 1.0));
            if (!keepHeight)
                f.height[k] = coast < 0 ? float(-20.0 + 300.0 * coast)
                                        : float(3.0 + 30.0 * up + 4.0 * noise(x, y, 700, 3, false, s.seed, 71));
        }
}

void route(Fields& f, const std::vector<float>* rain) {
    const Routing r = routeCells(f);
    accumulate(f, r, rain);
    f.flowDir.assign(f.height.size(), 255);
    for (const std::uint32_t k : r.order)
        if (r.rec[k] >= 0) {
            const int di = int(std::uint32_t(r.rec[k]) % std::uint32_t(f.n)) - int(k % std::uint32_t(f.n));
            const int dj = int(std::uint32_t(r.rec[k]) / std::uint32_t(f.n)) - int(k / std::uint32_t(f.n));
            for (std::uint8_t d = 0; d < 8; ++d)
                if (kDi[d] == di && kDj[d] == dj) f.flowDir[k] = d;
        }
}

void erode(const Settings& s, Fields& f, const std::vector<float>& uplift, double years, const std::vector<float>* rain) {
    const int n = f.n;
    const double dt = 5.0e4;
    const int steps = std::max(1, int(std::lround(years / dt)));
    double meanRain = 800.0;
    if (rain && !rain->empty()) {
        double sum = 0;
        for (const float r : *rain) sum += r;
        meanRain = std::max(50.0, sum / double(rain->size()));
    }
    const double dx2 = f.cellM * f.cellM;
    const int diffSub = std::clamp(int(std::ceil(dt * s.kd / dx2 / 0.2)), 1, 64);
    const double diffRate = std::min(0.2, dt * s.kd / dx2 / diffSub);
    std::vector<float> next;
    for (int step = 0; step < steps; ++step) {
        const Routing r = routeCells(f, s.seed * 1315423911ull + std::uint64_t(f.n) * 7919ull + std::uint64_t(step) + 1);
        accumulate(f, r, rain);
        // stream power, implicit along each cell's receiver (Braun & Willett 2013), outlets fixed
        for (const std::uint32_t k : r.order) {
            if (r.rec[k] < 0) continue;
            const float hr = f.height[std::size_t(r.rec[k])];
            const double rise = dt * s.upliftMmYr * 1e-3 * uplift[k];
            const double h0 = double(f.height[k]) + rise;
            if (hr >= h0) {   // a hollow: it only rises (the lake that fills it is the hydrology's)
                f.height[k] = float(h0);
                continue;
            }
            const double wetter = rain ? std::sqrt(double((*rain)[k]) / meanRain) : 1.0;
            const double kEff = s.k * (1.6 - 1.2 * double(f.hardness[k])) * wetter;
            const double F = kEff * std::pow(double(f.area[k]), s.m) * dt / double(r.dist[k]);
            f.height[k] = float((h0 + F * hr) / (1.0 + F));
            // (LR-396: no cap along the flow; the slopes slump by slump() below, the rock kept)
        }
        // the map's edge goes on like the land inside it (water leaves there, but no wall rises)
        for (int e = 0; e < n; ++e) {
            const std::size_t edges[4][2] = {{f.at(e, 0), f.at(std::clamp(e, 1, n - 2), 1)},
                                             {f.at(e, n - 1), f.at(std::clamp(e, 1, n - 2), n - 2)},
                                             {f.at(0, e), f.at(1, std::clamp(e, 1, n - 2))},
                                             {f.at(n - 1, e), f.at(n - 2, std::clamp(e, 1, n - 2))}};
            for (const auto& [out, in] : edges)
                if (f.height[out] >= 0.0f && f.height[in] >= 0.0f) f.height[out] = f.height[in];
        }
        // the slopes over their rock's talus slump, the rock kept (LR-396)
        for (int t = 0; t < 3; ++t) slump(f, s, next);
        // hillslopes creep (linear diffusion), land only
        for (int sub = 0; sub < diffSub; ++sub) {
            next = f.height;
            for (int j = 1; j < n - 1; ++j)
                for (int i = 1; i < n - 1; ++i) {
                    const std::size_t k = f.at(i, j);
                    if (f.height[k] < 0.0f) continue;
                    const double lap = double(f.height[k - 1]) + f.height[k + 1] + f.height[k - std::size_t(n)] +
                                       f.height[k + std::size_t(n)] - 4.0 * f.height[k];
                    next[k] = float(f.height[k] + diffRate * lap);
                }
            f.height.swap(next);
        }
    }
}

std::uint64_t fingerprint(const Fields& f) {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, std::size_t bytes) {
        const auto* c = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < bytes; ++i) h = (h ^ c[i]) * 1099511628211ull;
    };
    for (const auto* v : {&f.height, &f.hardness, &f.area, &f.temperature, &f.rain, &f.soilDepth, &f.water})
        if (!v->empty()) mix(v->data(), v->size() * sizeof(float));
    if (!f.biome.empty()) mix(f.biome.data(), f.biome.size());
    if (!f.soil.empty()) mix(f.soil.data(), f.soil.size());
    for (const River& r : f.rivers)
        if (!r.points.empty()) mix(r.points.data(), r.points.size() * sizeof(RiverPoint));
    return h;
}

} // namespace lr::core::world
