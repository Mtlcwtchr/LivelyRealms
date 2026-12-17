// LR-378: the landscape's relief, ecology fields and the queries on the finished land (ground with
// the channels cut in, water, fields). Hydrology, trails and the scatter live in their own files.

#include "landscape/landscape.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "landscape/internal.hpp"

namespace lr::landscape {
namespace {

using detail::smoothstep;

constexpr const char* kFieldNames[kFieldCount] = {
    "elevation_m", "slope_deg", "moisture", "hand_m", "soil", "sun", "forest", "edge",
    "shore", "channel", "riffle", "scree", "outcrop", "marsh", "trail", "water_depth", "temp_c",
    "dry_bed", "gully", "litter", "exposure", "light", "wood"};

constexpr float kPi = 3.14159265f;

std::size_t idx(int n, int i, int j) { return std::size_t(j) * std::size_t(n) + std::size_t(i); }

} // namespace

const char* fieldName(Field f) { return kFieldNames[int(f)]; }

bool fieldFromName(const std::string& name, Field& out) {
    for (int k = 0; k < kFieldCount; ++k)
        if (name == kFieldNames[k]) {
            out = Field(k);
            return true;
        }
    return false;
}

float Range::eval(float v) const {
    if (v >= lo && v <= hi) return 1.f;
    if (soft <= 0) return 0.f;
    const float d = v < lo ? lo - v : v - hi;
    return std::max(0.f, 1.f - d / soft);
}

float Niche::eval(const std::array<float, kFieldCount>& f) const {
    float s = 1.f;
    for (const auto& [field, range] : terms) {
        s *= range.eval(f[std::size_t(field)]);
        if (s <= 0) return 0.f;
    }
    return s;
}

void SegmentIndex::build(const std::vector<Segment>& segs, float cellM, float extentM) {
    segs_ = segs;
    cell_ = std::max(1.f, cellM);
    n_ = std::max(1, int(std::ceil(extentM / cell_)) + 1);
    buckets_.assign(std::size_t(n_) * std::size_t(n_), {});
    for (std::size_t k = 0; k < segs_.size(); ++k) {
        const Segment& s = segs_[k];
        const int i0 = std::max(0, int((std::min(s.a.x, s.b.x) - s.reach) / cell_));
        const int i1 = std::min(n_ - 1, int((std::max(s.a.x, s.b.x) + s.reach) / cell_));
        const int j0 = std::max(0, int((std::min(s.a.y, s.b.y) - s.reach) / cell_));
        const int j1 = std::min(n_ - 1, int((std::max(s.a.y, s.b.y) + s.reach) / cell_));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) buckets_[std::size_t(j) * std::size_t(n_) + std::size_t(i)].push_back(int(k));
    }
}

// ---------------------------------------------------------------------------
// relief

void buildRelief(Landscape& l) {
    const ReliefSettings& r = l.settings.relief;
    const int n = std::max(17, int(std::lround(r.sizeM / std::max(0.5f, r.cellM))) + 1);
    const int mn = std::max(9, int(std::lround(r.sizeM / std::max(1.f, r.macroCellM))) + 1);
    const std::uint32_t seed = l.seed;

    // Macro: tectonic uplift against stream-power erosion. Ranges where a low-frequency mask is
    // high, hills in a finer pattern: geology cuts every one of them its own branching valleys, and
    // leaves no hollow without a way out.
    terrain_gen::Grid macro = terrain_gen::Grid::make(mn, mn, r.sizeM / float(mn - 1), 0);
    std::vector<float> uplift(macro.heights.size());
    for (int j = 0; j < mn; ++j)
        for (int i = 0; i < mn; ++i) {
            const P2 p{float(i) * macro.spacing, float(j) * macro.spacing};
            const float mask = detail::fbm01(p, r.rangesScaleM, 4, seed ^ 0x1001u);
            const float hills = detail::fbm01(p, r.hillsScaleM, 3, seed ^ 0x2002u);
            uplift[idx(mn, i, j)] = r.upliftBase +
                                    r.rangesUplift * smoothstep(1 - r.rangesCover - 0.08f, 1 - r.rangesCover + 0.08f, mask) +
                                    r.hillsUplift * hills;
        }
    terrain_gen::GeologySettings geo = r.geology;
    geo.maxHeight = r.maxHeightM;
    terrain_gen::geology(macro, uplift, geo, 0.f);

    terrain_gen::Grid g = macro.resampled(n, n);
    g.spacing = r.sizeM / float(n - 1);
    // The region leans one way (from the seed): the water leaves by one side, not by all four.
    const float ang = detail::unit(detail::hash(seed, 7, 11)) * 2 * kPi;
    const float tx = std::cos(ang), ty = std::sin(ang);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const P2 p{float(i) * g.spacing, float(j) * g.spacing};
            const float lean = ((p.x / r.sizeM - 0.5f) * tx + (p.y / r.sizeM - 0.5f) * ty + 0.71f) * r.tiltM;
            const float fine = terrain_gen::fbm(p.x / r.detailScaleM, p.y / r.detailScaleM, 3, false, seed ^ 0x3003u);
            g.at(i, j) += lean + fine * r.detailM;
        }
    // The blown-up macro relief and the fine noise leave pits no water carved: fill them, so the
    // hollows that hold water later are the ones made for it.
    terrain_gen::fillDepressions(g.heights, n, n, 1e-3f);
    terrain_gen::water(g, r.water, seed ^ 0x4004u, {});
    terrain_gen::thermal(g, r.thermalDeg, r.thermalIterations);

    // Basins: a few hollows scooped where a valley floor runs flat and gathers water, so lakes lie
    // on the rivers' courses with an outflow on their low rim.
    if (r.basins > 0) {
        const std::vector<float> area = terrain_gen::catchment(g, -1e9f);   // in cells
        const float cellArea = g.spacing * g.spacing;
        std::vector<std::pair<float, int>> cand;
        const float maxTan = std::tan(r.basinMaxSlopeDeg * kPi / 180);
        const int border = int(std::ceil(r.basinRadiusMaxM * 1.6f / g.spacing)) + 2;
        for (int j = border; j < n - border; ++j)
            for (int i = border; i < n - border; ++i) {
                const std::size_t k = idx(n, i, j);
                if (area[k] * cellArea < r.basinMinCatchmentKm2 * 1e6f) continue;
                const float gx = (g.at(i + 1, j) - g.at(i - 1, j)) / (2 * g.spacing);
                const float gy = (g.at(i, j + 1) - g.at(i, j - 1)) / (2 * g.spacing);
                const float t = std::hypot(gx, gy);
                if (t > maxTan) continue;
                cand.push_back({(1 - t / maxTan) * detail::unit(detail::hash(seed, i, j, 0xBA51u)), int(k)});
            }
        std::stable_sort(cand.begin(), cand.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<P2> placed;
        for (const auto& [score, k] : cand) {
            if (int(placed.size()) >= r.basins) break;
            const P2 c{float(k % n) * g.spacing, float(k / n) * g.spacing};
            bool apart = true;
            for (const P2& o : placed)
                if (detail::dist(o, c) < r.basinRadiusMaxM * 3) apart = false;
            if (!apart) continue;
            placed.push_back(c);
            const std::uint32_t bs = detail::hash(seed, k, 0xB0B0u);
            const float radius = detail::lerp(r.basinRadiusMinM, r.basinRadiusMaxM, detail::unit(bs));
            const float depth = detail::lerp(r.basinDepthMinM, r.basinDepthMaxM, detail::unit(detail::mix32(bs)));
            const float stretch = 1.0f + 0.8f * detail::unit(detail::mix32(bs ^ 0x77u));
            const float rot = detail::unit(detail::mix32(bs ^ 0x99u)) * kPi;
            const int reach = int(std::ceil(radius * stretch * 1.5f / g.spacing)) + 1;
            const int ci = k % n, cj = k / n;
            for (int j = std::max(0, cj - reach); j <= std::min(n - 1, cj + reach); ++j)
                for (int i = std::max(0, ci - reach); i <= std::min(n - 1, ci + reach); ++i) {
                    const float dx = float(i - ci) * g.spacing, dy = float(j - cj) * g.spacing;
                    const float ax = (dx * std::cos(rot) + dy * std::sin(rot)) / stretch;
                    const float ay = -dx * std::sin(rot) + dy * std::cos(rot);
                    const float th = std::atan2(ay, ax);
                    // a shore that wanders: the radius varies around the bowl
                    const float wob = 0.75f + 0.5f * terrain_gen::valueNoise(std::cos(th) * 1.7 + 3.1, std::sin(th) * 1.7, bs);
                    const float d = std::hypot(ax, ay) / (radius * wob);
                    if (d >= 1.3f) continue;
                    const float bowl = d < 1 ? 1 - d * d : 0.f;
                    const float lip = smoothstep(1.3f, 1.f, d) * 0.15f;
                    g.at(i, j) -= depth * std::max(bowl, lip * (1 - bowl));
                }
        }
    }
    l.ground = std::move(g);
}

// ---------------------------------------------------------------------------
// ecology

void buildMemory(Landscape& l);

void buildEcology(Landscape& l) {
    const EcologySettings& e = l.settings.ecology;
    const int n = l.n();
    const float c = l.cellM();
    const auto& h = l.ground.heights;
    auto& F = l.fields;
    auto H = [&](int i, int j) { return h[idx(n, std::clamp(i, 0, n - 1), std::clamp(j, 0, n - 1))]; };

    const float az = e.sunAzimuthDeg * kPi / 180, alt = e.sunAltitudeDeg * kPi / 180;
    const float sx = std::cos(alt) * std::sin(az), sy = -std::cos(alt) * std::cos(az), sz = std::sin(alt);
    std::vector<float> tanSlope(h.size());
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            const float gx = (H(i + 1, j) - H(i - 1, j)) / (2 * c), gy = (H(i, j + 1) - H(i, j - 1)) / (2 * c);
            const float t = std::hypot(gx, gy);
            tanSlope[k] = t;
            F[int(Field::Elevation)][k] = h[k];
            F[int(Field::Slope)][k] = std::atan(t) * 180 / kPi;
            const float norm = std::sqrt(gx * gx + gy * gy + 1);
            F[int(Field::Sun)][k] = std::clamp((-gx * sx - gy * sy + sz) / norm, 0.f, 1.f);
            // topographic wetness: much water from above, little slope to shed it
            const float a = l.catchmentM2[k] / c;
            const float twi = std::log(std::max(1.f, a) / std::max(0.002f, t));
            const float hand = F[int(Field::Hand)][k];
            const float wet = e.moistureTwi * smoothstep(e.twiLo, e.twiHi, twi) +
                              e.moistureHand * std::exp(-hand / std::max(0.1f, e.handScaleM)) +
                              e.moistureShore * F[int(Field::Shore)][k];
            F[int(Field::Moisture)][k] = std::clamp(wet, 0.f, 1.f);
            const float lap = (H(i + 1, j) + H(i - 1, j) + H(i, j + 1) + H(i, j - 1) - 4 * h[k]) / (c * c);
            const float soil = e.soilBase - e.soilSlope * t + e.soilConcave * lap * c +
                               e.soilAlluvium * std::exp(-hand / 3.f);
            F[int(Field::Soil)][k] = std::clamp(soil, 0.f, 1.f);
        }

    // Scree: talus lies at the foot of a cliff, below it and within its reach.
    const float cliffTan = std::tan(e.cliffDeg * kPi / 180);
    const int rad = std::max(1, int(std::lround(e.screeRadiusM / c)));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            float scree = 0;
            if (tanSlope[k] < cliffTan)
                for (int dj = -rad; dj <= rad; ++dj)
                    for (int di = -rad; di <= rad; ++di) {
                        const int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= n || b >= n) continue;
                        const std::size_t kk = idx(n, a, b);
                        if (tanSlope[kk] < cliffTan || h[kk] <= h[k] + c * 0.5f) continue;
                        const float d = std::hypot(float(di), float(dj)) / float(rad);
                        if (d <= 1) scree = std::max(scree, 1 - d);
                    }
            F[int(Field::Scree)][k] = scree;
            const float slope = F[int(Field::Slope)][k];
            const float crest = std::clamp(-(H(i + 1, j) + H(i - 1, j) + H(i, j + 1) + H(i, j - 1) - 4 * h[k]) / c, 0.f, 1.f);
            F[int(Field::Outcrop)][k] = std::max(smoothstep(e.outcropDeg - 4, e.outcropDeg + 6, slope),
                                                 crest * (1 - F[int(Field::Soil)][k]));
        }

    // Marsh: filled hollows (hydrology) and flat ground just over the stream, in patches.
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            const P2 p{float(i) * c, float(j) * c};
            const float low = 1 - smoothstep(e.marshHandM * 0.5f, e.marshHandM * 1.5f, F[int(Field::Hand)][k]);
            const float flat = 1 - smoothstep(e.marshSlopeDeg * 0.5f, e.marshSlopeDeg * 1.5f, F[int(Field::Slope)][k]);
            const float patch = smoothstep(0.45f, 0.6f, detail::fbm01({p.x + l.origin.x, p.y + l.origin.y}, e.marshPatchScaleM, 3, l.seed ^ e.salt ^ 0x55u));
            const float dry = l.lakeId[k] >= 0 || F[int(Field::Channel)][k] > 0.5f ? 0.f : 1.f;
            F[int(Field::Marsh)][k] = dry * std::max(F[int(Field::Marsh)][k], low * flat * patch);
        }

    // Forest: where stands can grow, broken by clearings and old fires (a low-frequency patch field),
    // then softened so the stands have margins rather than walls.
    auto& forest = F[int(Field::Forest)];
    std::array<float, kFieldCount> at{};
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            for (int f = 0; f < kFieldCount; ++f) at[std::size_t(f)] = F[f][k];
            const P2 p{float(i) * c, float(j) * c};
            const float potential = e.forest.eval(at);
            const float patch = detail::fbm01({p.x + l.origin.x, p.y + l.origin.y}, e.forestPatchScaleM, 4, l.seed ^ e.salt ^ 0xF0F0u);
            const P2 w{p.x + l.origin.x, p.y + l.origin.y};
            const float open = detail::woodFactor(e.groveScaleM, e.groveLo, e.groveHi, F[int(Field::Wood)][k], w, l.seed ^ e.salt);
            const float v = potential * open * detail::lerp(1.f, std::clamp(patch * 2 - 0.5f, 0.f, 1.f), e.forestPatchWeight);
            const bool wet = l.lakeId[k] >= 0 || F[int(Field::Channel)][k] > 0.5f;
            forest[k] = wet ? 0.f : smoothstep(e.forestCover - e.forestSoft, e.forestCover + e.forestSoft, v);
        }
    detail::blur(forest, n, e.forestBlur);
    for (std::size_t k = 0; k < forest.size(); ++k) F[int(Field::Edge)][k] = std::clamp(4 * forest[k] * (1 - forest[k]), 0.f, 1.f);
    buildMemory(l);
}

// LR-381: what the relief remembers of water and wind. Dry beds run where a catchment is too small
// for a river but water still gathers in wet seasons; gullies are concave runs down a slope; litter
// piles up in hollows, in dry beds and in the lee of the prevailing wind, from the trees above;
// crests and windward faces are swept bare. Light is the sun through the canopy's gaps.
void buildMemory(Landscape& l) {
    const EcologySettings& e = l.settings.ecology;
    const HydrologySettings& hy = l.settings.hydrology;
    const int n = l.n();
    const float c = l.cellM();
    const auto& h = l.ground.heights;
    auto& F = l.fields;
    for (int f = int(Field::DryBed); f <= int(Field::Light); ++f) F[std::size_t(f)].assign(h.size(), 0.f);
    auto H = [&](int i, int j) { return h[idx(n, std::clamp(i, 0, n - 1), std::clamp(j, 0, n - 1))]; };
    const float wa = e.windAzimuthDeg * kPi / 180;
    // the wind blows FROM the azimuth: its travel is the opposite way (x east, y south)
    const float wx = -std::sin(wa), wy = std::cos(wa);
    const float lo = std::log(std::max(1e-4f, e.dryBedMinKm2)), hi = std::log(std::max(e.dryBedMinKm2 * 1.5f, hy.channelMinKm2));
    std::vector<float> concave(h.size());
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            // curvature over two cells: valleys a few metres wide, not single-cell noise
            const float lap = (H(i + 2, j) + H(i - 2, j) + H(i, j + 2) + H(i, j - 2) - 4 * h[k]) / (4 * c * c);
            concave[k] = std::clamp(lap * c * 6, -1.f, 1.f);
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = idx(n, i, j);
            const bool wet = l.lakeId[k] >= 0 || F[int(Field::Channel)][k] > 0.5f;
            const float cav = std::max(0.f, concave[k]), vex = std::max(0.f, -concave[k]);
            const float km2 = (l.catchmentM2.empty() ? 0.f : l.catchmentM2[k]) * 1e-6f;
            const float bed = wet ? 0.f : smoothstep(lo, hi, std::log(std::max(1e-6f, km2))) * smoothstep(0.02f, 0.2f, cav + 0.1f);
            F[int(Field::DryBed)][k] = bed;
            const float slope = F[int(Field::Slope)][k];
            F[int(Field::Gully)][k] = wet ? 0.f : smoothstep(0.05f, 0.4f, cav) * smoothstep(e.gullyMinDeg * 0.6f, e.gullyMinDeg * 1.5f, slope) *
                                                 smoothstep(lo - 1.5f, lo, std::log(std::max(1e-6f, km2)));
            const float gx = (H(i + 1, j) - H(i - 1, j)) / (2 * c), gy = (H(i, j + 1) - H(i, j - 1)) / (2 * c);
            const float t = std::hypot(gx, gy);
            // ground rising along the wind's travel faces it (windward); falling, it is in the lee
            const float face = t > 1e-4f ? (gx * wx + gy * wy) / t : 0.f;
            const float steep = smoothstep(8.f, 30.f, slope);
            const float windward = std::max(0.f, face) * steep, lee = std::max(0.f, -face) * steep;
            F[int(Field::Exposure)][k] = wet ? 0.f : std::clamp(0.6f * smoothstep(0.05f, 0.5f, vex) + 0.5f * windward, 0.f, 1.f);
            const float trees = F[int(Field::Forest)][k] + 0.5f * F[int(Field::Edge)][k];
            F[int(Field::Litter)][k] = wet ? 0.f : std::clamp((0.5f * smoothstep(0.02f, 0.4f, cav) + 0.35f * lee + 0.5f * bed) *
                                                                 (0.3f + 0.7f * std::min(1.f, trees)), 0.f, 1.f);
            F[int(Field::Light)][k] = F[int(Field::Sun)][k] * (1 - e.canopyShade * F[int(Field::Forest)][k]);
        }
    detail::blur(F[int(Field::Gully)], n, 1);
    detail::blur(F[int(Field::Litter)], n, 1);
}

// ---------------------------------------------------------------------------
// queries

float Landscape::groundAt(P2 p) const {
    float z = detail::sampleFieldCubic(ground.heights, n(), cellM(), p);
    const HydrologySettings& hs = settings.hydrology;
    float carve = std::numeric_limits<float>::infinity();
    riverIndex.near(p, [&](const Segment& s) {
        float t = 0;
        const float d = detail::segmentDistance(p, s.a, s.b, t);
        if (d > s.reach) return;
        const RiverPoint& a = rivers[std::size_t(s.owner)].pts[std::size_t(s.index)];
        const RiverPoint& b = rivers[std::size_t(s.owner)].pts[std::size_t(s.index + 1)];
        const float surf = detail::lerp(a.surface, b.surface, t), depth = detail::lerp(a.depth, b.depth, t);
        const float half = 0.5f * detail::lerp(a.width, b.width, t);
        const float cz = d < half ? surf - depth + depth * (d / half) * (d / half) : surf + (d - half) * hs.bankSlope;
        carve = std::min(carve, cz);
    });
    // LR-382: the water only cuts: no bank is ever raised for it (its surface lies under the land)
    return std::min(z, carve);
}

bool Landscape::waterAt(P2 p, float* surface) const {
    if (!inside(p)) return false;
    const int nn = n();
    const float gx = p.x / cellM(), gy = p.y / cellM();
    const int i = std::min(int(gx), nn - 2), j = std::min(int(gy), nn - 2);
    float lake = -std::numeric_limits<float>::infinity();
    for (int dj = 0; dj <= 1; ++dj)
        for (int di = 0; di <= 1; ++di) {
            const int id = lakeId[idx(nn, i + di, j + dj)];
            if (id >= 0) lake = std::max(lake, lakes[std::size_t(id)].level);
        }
    float best = std::numeric_limits<float>::infinity(), surf = 0;
    riverIndex.near(p, [&](const Segment& s) {
        float t = 0;
        const float d = detail::segmentDistance(p, s.a, s.b, t);
        const RiverPoint& a = rivers[std::size_t(s.owner)].pts[std::size_t(s.index)];
        const RiverPoint& b = rivers[std::size_t(s.owner)].pts[std::size_t(s.index + 1)];
        const float half = 0.5f * detail::lerp(a.width, b.width, t);
        if (d < half && d - half < best) {
            best = d - half;
            surf = detail::lerp(a.surface, b.surface, t);
        }
    });
    const bool river = best < 0;
    const float g = (river || lake > -1e30f) ? groundAt(p) : 0.f;
    if (lake > -1e30f && g < lake) {
        if (surface) *surface = river ? std::max(lake, surf) : lake;
        return true;
    }
    if (river && g < surf) {
        if (surface) *surface = surf;
        return true;
    }
    return false;
}

float Landscape::fieldAt(Field f, P2 p) const { return detail::sampleField(fields[int(f)], n(), cellM(), p); }

std::array<float, kFieldCount> Landscape::fieldsAt(P2 p) const {
    std::array<float, kFieldCount> out{};
    for (int f = 0; f < kFieldCount; ++f) out[std::size_t(f)] = fieldAt(Field(f), p);
    return out;
}

float Landscape::trailEdgeDistance(P2 p) const {
    float best = 1e9f;
    trailIndex.near(p, [&](const Segment& s) {
        float t = 0;
        const float d = detail::segmentDistance(p, s.a, s.b, t) - 0.5f * trails[std::size_t(s.owner)].width;
        best = std::min(best, d);
    });
    return best;
}

std::vector<float> groundWeights(const Landscape& l, P2 p) {
    const auto f = l.fieldsAt(p);
    std::vector<float> w(l.settings.ground.size(), 0.f);
    float sum = 0;
    for (std::size_t k = 0; k < w.size(); ++k) {
        w[k] = l.settings.ground[k].weight * l.settings.ground[k].niche.eval(f);
        sum += w[k];
    }
    if (sum <= 1e-6f) {
        if (!w.empty()) w[0] = 1;
        return w;
    }
    for (float& v : w) v /= sum;
    return w;
}

Rect wholeRegion(const Landscape& l) { return {0, 0, l.extentM() + 1e-3f, l.extentM() + 1e-3f}; }

Landscape generate(const Settings& s, std::uint32_t seed, const std::vector<P2>& pois) {
    Landscape l;
    l.seed = seed;
    l.settings = s;
    buildRelief(l);
    for (auto& f : l.fields) f.assign(l.ground.heights.size(), 0.f);
    l.fields[int(Field::TempC)].assign(l.ground.heights.size(), s.ecology.tempC);
    l.fields[int(Field::Wood)].assign(l.ground.heights.size(), 1.f);
    buildHydrology(l);
    buildEcology(l);
    buildTrails(l, pois);
    return l;
}

Landscape generateTile(const Settings& s, std::uint32_t seed, const Macro& m, P2 origin, float sizeM, bool ecology) {
    Landscape l;
    l.seed = seed;
    l.settings = s;
    l.origin = origin;
    const float c = std::max(0.5f, s.relief.cellM);
    const int n = std::max(17, int(std::lround(sizeM / c)) + 1);
    // the macro world's land as it is: no geology, basins or fill of its own (its ridges stay)
    l.ground = terrain_gen::Grid::make(n, n, c, 0);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            l.ground.at(i, j) = m.height ? m.height(double(origin.x) + i * c, double(origin.y) + j * c) : 0.f;
    for (auto& f : l.fields) f.assign(l.ground.heights.size(), 0.f);
    auto& temp = l.fields[int(Field::TempC)];
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            temp[idx(n, i, j)] = m.tempC ? m.tempC(double(origin.x) + i * c, double(origin.y) + j * c) : s.ecology.tempC;
    auto& wood = l.fields[int(Field::Wood)];
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            wood[idx(n, i, j)] = m.wood ? m.wood(double(origin.x) + i * c, double(origin.y) + j * c) : 1.f;
    for (const KeepOut& k : m.keepOut) l.keepOut.push_back({{k.c.x - origin.x, k.c.y - origin.y}, k.r});
    buildHydrologyTile(l, m);
    // LR-390: the biome's wet ground (the core's marsh) on the tile's flats, in patches; the hydrology's
    // filled hollows stay (buildEcology keeps the larger)
    if (m.marsh) {
        const EcologySettings& e = s.ecology;
        auto& marsh = l.fields[int(Field::Marsh)];
        for (int j = 1; j + 1 < n; ++j)
            for (int i = 1; i + 1 < n; ++i) {
                const double wx = double(origin.x) + i * c, wy = double(origin.y) + j * c;
                const float bm = m.marsh(wx, wy);
                if (bm <= 0.f) continue;
                const float gx = (l.ground.at(i + 1, j) - l.ground.at(i - 1, j)) / (2 * c);
                const float gy = (l.ground.at(i, j + 1) - l.ground.at(i, j - 1)) / (2 * c);
                const float slope = std::atan(std::hypot(gx, gy)) * 180 / kPi;
                const float flat = 1 - detail::smoothstep(e.marshSlopeDeg, e.marshSlopeDeg * 2.5f, slope);
                const float patch = detail::smoothstep(0.35f, 0.55f, detail::fbm01({float(wx), float(wy)}, e.marshPatchScaleM, 3, seed ^ e.salt ^ 0x56u));
                const std::size_t k = idx(n, i, j);
                marsh[k] = std::max(marsh[k], bm * flat * patch);
            }
    }
    if (ecology) buildEcology(l);
    return l;
}

} // namespace lr::landscape
