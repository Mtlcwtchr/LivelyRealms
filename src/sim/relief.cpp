#include "sim/relief.hpp"

#include <algorithm>
#include <cmath>

#include "sim/data_fs.hpp"
#include "sim/world.hpp"
#include "sim/terrain_gen.hpp"
#include "core/world/world_fields.hpp"

namespace lr::sim {

namespace gen = terrain_gen;

namespace {

double smoothstep01(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

double num(const Json& j, const char* k, double d) {
    return j.is_object() && j.contains(k) && j[k].is_number() ? j[k].get<double>() : d;
}

} // namespace

double Relief::coarseAt(Vec2 p) const {
    if (n <= 1 || heights.empty()) return 0.0;
    const double fi = std::clamp(p.x / spacing, 0.0, double(n - 1)), fj = std::clamp(p.y / spacing, 0.0, double(n - 1));
    const int i = std::min(int(fi), n - 2), j = std::min(int(fj), n - 2);
    const double tx = fi - i, ty = fj - j;
    auto h = [&](int a, int b) {
        a = std::clamp(a, 0, n - 1), b = std::clamp(b, 0, n - 1);
        return double(heights[std::size_t(b) * std::size_t(n) + std::size_t(a)]);
    };
    // Catmull-Rom (through the grid's points, smooth across them): bilinear drew the grid's cells as facets,
    // a crease along every line of a 16 m grid on the land
    auto cr = [](double p0, double p1, double p2, double p3, double t) {
        return p1 + 0.5 * t * (p2 - p0 + t * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + t * (3.0 * (p1 - p2) + p3 - p0)));
    };
    // LR-385: the uniform cubic B-spline: it does not pass through the points but rounds a crest one cell
    // wide, which Catmull-Rom keeps as a facet's edge; crestSmooth blends the two
    auto bs = [](double p0, double p1, double p2, double p3, double t) {
        const double t2 = t * t, t3 = t2 * t;
        return ((1 - t) * (1 - t) * (1 - t) * p0 + (3 * t3 - 6 * t2 + 4) * p1 + (-3 * t3 + 3 * t2 + 3 * t + 1) * p2 + t3 * p3) / 6.0;
    };
    const double w = std::clamp(crestSmooth, 0.0, 1.0);
    auto mix = [&](double p0, double p1, double p2, double p3, double t) {
        const double a = cr(p0, p1, p2, p3, t);
        return w > 0.0 ? a + w * (bs(p0, p1, p2, p3, t) - a) : a;
    };
    double row[4];
    for (int q = 0; q < 4; ++q)
        row[q] = mix(h(i - 1, j - 1 + q), h(i, j - 1 + q), h(i + 1, j - 1 + q), h(i + 2, j - 1 + q), tx);
    return mix(row[0], row[1], row[2], row[3], ty);
}

double Relief::heightAt(Vec2 p) const {
    double h = coarseAt(p);
    if (ledgeStepM > 0.0) {
        // the core's own slope here (a cell's span: the ledges follow the mountain, not their own steps)
        const double e = spacing;
        const double gx = (coarseAt({p.x + e, p.y}) - coarseAt({p.x - e, p.y})) / (2.0 * e);
        const double gy = (coarseAt({p.x, p.y + e}) - coarseAt({p.x, p.y - e})) / (2.0 * e);
        const double deg = std::atan(std::sqrt(gx * gx + gy * gy)) * 57.29577951308232;
        const double w = smoothstep01((deg - ledgeFromDeg) / std::max(1.0, ledgeFullDeg - ledgeFromDeg));
        if (w > 0.0) {
            // the beds' line wanders over ~5 steps along the slope (no contour lines drawn round the mountain)
            const double wob = double(gen::fbm(p.x / (ledgeStepM * 9.0), p.y / (ledgeStepM * 9.0), 3, false, seed ^ 0x1ed6u)) * 1.4;
            const double t = h / ledgeStepM + wob, fl = std::floor(t), fr = t - fl;
            // a bench over the band's first 60 %, the riser after it (continuous at the band's ends)
            const double rise = smoothstep01((fr - 0.6) / 0.4);
            const double bed = (rise - fr + 0.3) * ledgeStepM;   // about level on average
            // the riser's face chipped: ridged noise of a few metres, more on the steeper
            const double chip = ledgeChipM * double(gen::fbm(p.x / 7.0, p.y / 7.0, 3, true, seed ^ 0xc41bu)) * (0.4 + 0.6 * rise);
            // (owner: every rock terraced, voxel-like) the beds show in patches (~200 m), elsewhere the slope stays
            // whole with only its chips; and half a terrace at most: the bench tilts, the riser leans
            const double patch = smoothstep01((double(gen::fbm(p.x / 220.0, p.y / 220.0, 3, false, seed ^ 0x7a7cu)) - ledgePatch) / 0.35);
            h += w * (bed * ledgeShape * patch + chip);
        }
    }
    if (detailM > 0.0 && detailScaleM > 0.0) {
        // fine relief fades out on the low ground by the water (no steps along the banks)
        const double keep = std::clamp(h / (levelM * 2.0), 0.0, 1.0);
        h += detailM * keep * double(gen::fbm(p.x / detailScaleM, p.y / detailScaleM, 4, false, seed ^ 0x5eedu));
    }
    if (cragM > 0.0 && cragScaleM > 0.0) {
        const double keep = std::clamp(0.25 + 0.75 * h / std::max(1.0, cragFullAtM), 0.0, 1.0) * std::clamp(h / (levelM * 2.0), 0.0, 1.0);
        h += cragM * keep * std::pow(double(gen::fbm(p.x / cragScaleM, p.y / cragScaleM, 4, true, seed ^ 0xc7a6u)), cragSharp);
    }
    if (peakM > 0.0 && peakScaleM > 0.0) {
        const double gate = smoothstep01((coarseAt(p) - peakFromM) / std::max(1.0, peakFullAtM - peakFromM));
        if (gate > 0.0) {
            auto hs = [&](int x, int y, std::uint32_t k) {
                std::uint32_t v = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + (seed ^ k) * 2246822519u;
                v = (v ^ (v >> 13)) * 1274126177u;
                return double((v ^ (v >> 16)) & 0xffff) / 65535.0;
            };
            const int cx = int(std::floor(p.x / peakScaleM)), cy = int(std::floor(p.y / peakScaleM));
            // the flanks' ridges: the cone's radius wobbles with the direction
            const double wob = 1.0 + peakRidge * (double(gen::fbm(p.x / (peakScaleM * 0.22), p.y / (peakScaleM * 0.22), 3, true, seed ^ 0x9eacu)) - 0.5) * 2.0;
            double best = 0.0;
            for (int j = cy - 1; j <= cy + 1; ++j)
                for (int i = cx - 1; i <= cx + 1; ++i) {
                    if (hs(i, j, 0x11u) > peakDensity) continue;
                    const double px = (i + 0.2 + 0.6 * hs(i, j, 0x22u)) * peakScaleM, py = (j + 0.2 + 0.6 * hs(i, j, 0x33u)) * peakScaleM;
                    const double top = peakM * (0.45 + 0.55 * hs(i, j, 0x44u)), rad = peakScaleM * (0.42 + 0.2 * hs(i, j, 0x55u)) * wob;
                    const double d = std::hypot(p.x - px, p.y - py);
                    if (d < rad) best = std::max(best, top * std::pow(1.0 - d / rad, 1.15));
                }
            h += gate * best;
        }
    }
    for (const auto& f : flats) {
        const double d = dist(p, f.c);
        if (d >= f.r + f.fall) continue;
        const double t = f.fall > 0.0 ? smoothstep01((d - f.r) / f.fall) : (d <= f.r ? 0.0 : 1.0);
        h = f.h + (h - f.h) * t;
    }
    return std::max(0.0, h);
}

int Relief::levelAt(Vec2 p) const {
    return levelM > 0.0 ? int(std::floor(heightAt(p) / levelM)) : 0;
}

const Relief* relief(const World& w) { return w.map().reliefData.get(); }

double reliefHeightAt(const World& w, Vec2 p) {
    const Relief* r = relief(w);
    return r ? r->heightAt(p) : 0.0;
}

int reliefLevelAt(const World& w, Vec2 p) {
    const Relief* r = relief(w);
    return r ? r->levelAt(p) : 0;
}

std::shared_ptr<const lr::core::world::Fields> makeCoreWorld(const Json& spec, double sizeM) {
    if (!spec.is_object() || !spec.value("enabled", true)) return nullptr;
    lr::core::world::Settings c;
    c.seed = spec.value("seed", std::uint64_t{1});
    c.sizeM = sizeM;
    c.samples = std::clamp(int(num(spec, "samples", 1024)), 64, 2048);
    c.island = spec.value("island", c.island);
    c.seaShare = num(spec, "sea_share", c.seaShare);
    c.beltShare = num(spec, "belt_share", c.beltShare);
    c.upliftMmYr = num(spec, "uplift_mm_yr", c.upliftMmYr);
    c.lowlandUplift = num(spec, "lowland_uplift", c.lowlandUplift);
    c.foothills = num(spec, "foothills", c.foothills);
    c.k = num(spec, "k", c.k);
    c.m = num(spec, "m", c.m);
    c.kd = num(spec, "kd", c.kd);
    c.kdFine = num(spec, "kd_fine", c.kdFine);
    c.years = num(spec, "years", c.years);
    c.talusSoft = num(spec, "talus_soft", c.talusSoft);
    c.talusHard = num(spec, "talus_hard", c.talusHard);
    c.seaLevelTempC = num(spec, "sea_level_temp_c", c.seaLevelTempC);
    c.polewardTempC = num(spec, "poleward_temp_c", c.polewardTempC);
    c.lapseCPerKm = num(spec, "lapse_c_per_km", c.lapseCPerKm);
    c.rainMmYr = num(spec, "rain_mm_yr", c.rainMmYr);
    c.orographic = num(spec, "orographic", c.orographic);
    c.orographicScaleM = num(spec, "orographic_scale_m", c.orographicScaleM);   // LR-390
    c.rainRecycleM = num(spec, "rain_recycle_m", c.rainRecycleM);
    c.recycleShare = num(spec, "recycle_share", c.recycleShare);
    c.steppeRainMm = num(spec, "steppe_rain_mm", c.steppeRainMm);
    c.meadowRainMm = num(spec, "meadow_rain_mm", c.meadowRainMm);
    c.forestRainMm = num(spec, "forest_rain_mm", c.forestRainMm);
    c.marshTwi = num(spec, "marsh_twi", c.marshTwi);
    c.marshSlope = num(spec, "marsh_slope", c.marshSlope);
    c.floodplainSediment = num(spec, "floodplain_sediment_m", c.floodplainSediment);
    c.floodplainSlope = num(spec, "floodplain_slope", c.floodplainSlope);
    c.subalpineMeadowC = num(spec, "subalpine_meadow_c", c.subalpineMeadowC);
    c.riverQ = num(spec, "river_q", c.riverQ);
    c.evaporationMmYr = num(spec, "evaporation_mm_yr", c.evaporationMmYr);
    return std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(c));
}

void makeRelief(World& w, const Json& cfg) {
    MapGrid& m = w.map();
    m.relief = Json::object();
    m.reliefData.reset();
    if (cfg.contains("relief") && cfg["relief"].is_boolean() && !cfg["relief"].get<bool>()) return;
    Json spec = Json::object();
    if (!w.content().dir.empty()) spec = data::readJsonOr(w.content().dir + "/../world/relief.json", Json::object());
    if (!spec.is_object()) spec = Json::object();
    if (cfg.contains("relief") && cfg["relief"].is_object()) data::mergeJson(spec, cfg["relief"]);
    if (spec.empty() || !spec.value("enabled", true)) return;
    spec.erase("_doc");
    spec["seed"] = std::uint32_t(hashCombine(w.seed(), hashStr("relief")) & 0xffffffffu);
    // the settlements' level ground: their roads, zones and houses, padded
    const double pad = num(spec, "flat_pad_m", 40.0), fall = num(spec, "flat_fall_m", 90.0),
                 maxR = num(spec, "flat_max_r_m", 450.0);
    Json flats = Json::array();
    for (const auto& [sid, s] : w.settlements()) {
        double r = std::max(s.squareR, 30.0);
        for (const auto& line : s.roads)
            for (const Vec2& p : line)
                if (dist(p, s.center) <= maxR) r = std::max(r, dist(p, s.center));
        for (const auto& z : s.zones)
            if (dist(z.c, s.center) <= maxR) r = std::max(r, dist(z.c, s.center) + std::max(z.hw, z.hd));
        for (const auto& [oid, o] : w.objects())
            if (o.ownerFamily != kNone && dist(o.pos, s.center) <= maxR) r = std::max(r, dist(o.pos, s.center));
        flats.push_back({s.center.x, s.center.y, std::min(r, maxR) + pad, fall});
    }
    spec["flats"] = flats;
    if (m.coreFields && m.coreSpec.is_object()) spec["core"] = m.coreSpec;   // LR-364
    m.relief = spec;
    buildRelief(m);
}

void buildRelief(MapGrid& m) {
    m.reliefData.reset();
    const Json& s = m.relief;
    if (!s.is_object() || s.empty() || m.sizeM <= 0.0) return;
    auto r = std::make_shared<Relief>();
    r->n = std::clamp(int(num(s, "samples", 256)), 16, 1024);
    r->spacing = m.sizeM / double(r->n - 1);
    r->levelM = std::max(0.5, num(s, "level_m", 4.0));
    r->detailM = num(s, "detail_m", 1.6);
    r->detailScaleM = num(s, "detail_scale_m", 36.0);
    r->climbM = num(s, "climb_m", 6.0);
    if (const Json cj = s.value("crags", Json::object()); cj.is_object()) {
        r->cragM = num(cj, "height_m", 0.0);
        r->cragScaleM = num(cj, "scale_m", 110.0);
        r->cragSharp = num(cj, "sharp", 2.0);
        r->cragFullAtM = num(cj, "full_at_m", 80.0);
    }
    if (const Json pj = s.value("peaks", Json::object()); pj.is_object()) {
        r->peakM = num(pj, "height_m", 0.0);
        r->peakScaleM = num(pj, "scale_m", 200.0);
        r->peakDensity = num(pj, "density", 0.6);
        r->peakFromM = num(pj, "from_m", 60.0);
        r->peakFullAtM = num(pj, "full_at_m", 120.0);
        r->peakRidge = num(pj, "ridge", 0.35);
    }
    r->seed = s.value("seed", std::uint32_t{1});
    auto addFlats = [&] {
        for (const auto& f : s.value("flats", Json::array()))
            if (f.is_array() && f.size() >= 4) {
                ReliefFlat fl;
                fl.c = {f[0].get<double>(), f[1].get<double>()};
                fl.r = f[2].get<double>();
                fl.fall = f[3].get<double>();
                fl.h = r->coarseAt(fl.c);
                // a flat sits on a level's middle, not on its edge
                fl.h = (std::floor(fl.h / r->levelM) + 0.5) * r->levelM;
                r->flats.push_back(fl);
            }
    };
    // LR-364: a world of the core: its heights are the relief (eroded already: no noise ranges,
    // crags or peaks over them, which would break the drainage), the sea floor held at the shore
    if (const Json core = s.value("core", Json::object()); core.is_object() && !core.empty()) {
        if (!m.coreFields) m.coreFields = makeCoreWorld(core, m.sizeM);
        m.coreSpec = core;
        if (m.coreFields) {
            const lr::core::world::Fields& f = *m.coreFields;
            r->n = f.n;
            r->spacing = f.cellM;
            r->cragM = r->peakM = 0.0;
            r->crestSmooth = num(s, "core_crest_smooth", 1.0);
            if (const Json lj = s.value("core_ledges", Json::object()); lj.is_object()) {
                r->ledgeStepM = num(lj, "step_m", 0.0);
                r->ledgeChipM = num(lj, "chip_m", 0.0);
                r->ledgeFromDeg = num(lj, "from_deg", 22.0);
                r->ledgeFullDeg = num(lj, "full_deg", 34.0);
                r->ledgeShape = num(lj, "shape", 0.5);
                r->ledgePatch = num(lj, "patch", 0.1);
            }
            r->detailM = std::min(r->detailM, 0.6);
            r->heights.resize(f.height.size());
            for (std::size_t k = 0; k < f.height.size(); ++k) r->heights[k] = std::max(0.0f, f.height[k]);
            addFlats();
            m.reliefData = std::move(r);
            return;
        }
    }
    const int n = r->n;
    const std::size_t nn = std::size_t(n) * std::size_t(n);

    // uplift by the coarse map's biome, softened, with a noise over it; water is base level
    const Json up = s.value("uplift", Json::object());
    const double upDefault = num(up, "_default", 0.35);
    std::vector<double> biomeUp(m.biomeNames.size(), upDefault);
    for (std::size_t b = 0; b < m.biomeNames.size(); ++b) biomeUp[b] = num(up, m.biomeNames[b].c_str(), upDefault);
    std::vector<float> uplift(nn, float(upDefault));
    std::vector<std::uint8_t> wet(nn, 0);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const Vec2 p{i * r->spacing, j * r->spacing};
            const int c = m.cellIndex(p);
            const std::size_t k = std::size_t(j) * std::size_t(n) + std::size_t(i);
            if (c >= 0 && !m.biome.empty() && m.biome[std::size_t(c)] < biomeUp.size()) uplift[k] = float(biomeUp[m.biome[std::size_t(c)]]);
            if (m.waterAt(p)) wet[k] = 1;
        }
    for (int pass = 0; pass < int(num(s, "blur_cells", 6)); ++pass) {
        std::vector<float> next = uplift;
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                float sum = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) sum += uplift[std::size_t(j + dj) * std::size_t(n) + std::size_t(i + di)];
                next[std::size_t(j) * std::size_t(n) + std::size_t(i)] = sum / 9.0f;
            }
        uplift.swap(next);
    }
    const double noiseShare = num(s, "uplift_noise", 0.45);
    const double featureM = 1800.0;   // the noise's hills and saddles, about this wide
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = std::size_t(j) * std::size_t(n) + std::size_t(i);
            const double nz = 0.5 + 0.5 * gen::fbm(i * r->spacing / featureM, j * r->spacing / featureM, 4, false, r->seed);
            uplift[k] = wet[k] ? 0.0f : float(std::max(0.0, uplift[k] * ((1.0 - noiseShare) + noiseShare * 2.0 * nz)));
        }

    gen::Grid g = gen::Grid::make(n, n, float(r->spacing), 0.0f);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = g.index(i, j);
            g.heights[k] = wet[k] ? 0.0f : 0.5f + 4.0f * uplift[k];
        }
    const double maxH = num(s, "max_height_m", 90.0);
    const Json geoJ = s.value("geology", Json::object());
    gen::GeologySettings geo;
    geo.iterations = int(num(geoJ, "iterations", 30));
    geo.diffusion = float(num(geoJ, "diffusion", 0.12));
    geo.maxHeight = float(maxH);
    gen::geology(g, uplift, geo, 0.0f);
    gen::smooth(g, 1);
    // the border is base level to the geology: take the heights from just inside instead of a wall
    {
        const int band = 3;
        std::vector<float> h = g.heights;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int ci = std::clamp(i, band, n - 1 - band), cj = std::clamp(j, band, n - 1 - band);
                if (ci != i || cj != j) h[g.index(i, j)] = g.at(ci, cj);
            }
        g.heights.swap(h);
    }
    // LR-178: mountain ranges and hills over the geology (before the drops and the screes shape
    // them): ridged noise where a low mask says "ranges", stronger in a ring round the
    // settlements (they sit in the valleys between), and rolling hills everywhere on land
    if (const Json rg = s.value("ranges", Json::object()); rg.is_object() && num(rg, "height_m", 0) > 0) {
        const double hM = num(rg, "height_m", 0), scale = std::max(50.0, num(rg, "scale_m", 2400)), maskScale = std::max(100.0, num(rg, "mask_scale_m", 5000));
        const double cover = std::clamp(num(rg, "cover", 0.35), 0.0, 1.0), sharp = std::max(0.2, num(rg, "sharp", 1.5));
        const Json near = rg.value("near_settlements", Json::object());
        const double nFrom = num(near, "from_m", 0), nTo = num(near, "to_m", 0), nBoost = num(near, "boost", 0);
        std::vector<Vec2> centres;
        for (const auto& f : s.value("flats", Json::array()))
            if (f.is_array() && f.size() >= 2) centres.push_back({f[0].get<double>(), f[1].get<double>()});
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const std::size_t k = g.index(i, j);
                if (wet[k]) continue;
                const double x = i * r->spacing, y = j * r->spacing;
                double mask = 0.5 + 0.5 * gen::fbm(x / maskScale, y / maskScale, 3, false, r->seed ^ 0x7a11u);
                if (nBoost > 0 && nTo > nFrom)
                    for (const Vec2& c : centres) {
                        const double d = std::hypot(x - c.x, y - c.y);
                        if (d > nFrom && d < nTo) mask += nBoost * std::sin(3.14159265358979 * (d - nFrom) / (nTo - nFrom));
                    }
                const double m = smoothstep01((mask - (1.0 - cover)) / 0.18);
                if (m <= 0) continue;
                const double ridge = std::pow(double(gen::fbm(x / scale, y / scale, 5, true, r->seed ^ 0x3d6eu)), sharp);
                g.heights[k] += float(hM * m * ridge);
            }
    }
    if (const Json hl = s.value("hills", Json::object()); hl.is_object() && num(hl, "height_m", 0) > 0) {
        const double hM = num(hl, "height_m", 0), scale = std::max(20.0, num(hl, "scale_m", 300));
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const std::size_t k = g.index(i, j);
                if (wet[k]) continue;
                const double nz = 0.5 + 0.5 * gen::fbm(i * r->spacing / scale, j * r->spacing / scale, 3, false, r->seed ^ 0x4111u);
                g.heights[k] += float(hM * nz);
            }
    }
    const Json waterJ = s.value("water", Json::object());
    gen::WaterSettings ws;
    ws.drops = float(num(waterJ, "drops", 0.6));
    if (ws.drops > 0) gen::water(g, ws, r->seed ^ 0xd209u, {});
    if (const double deg = num(s, "thermal_deg", 34.0); deg > 0) gen::thermal(g, float(deg), 6);
    // the water stays the low ground, the land stays within the asked height
    float top = 0.0f;
    for (std::size_t k = 0; k < nn; ++k) top = std::max(top, g.heights[k]);
    const float scale = top > float(maxH) && top > 0 ? float(maxH) / top : 1.0f;
    for (std::size_t k = 0; k < nn; ++k) g.heights[k] = wet[k] ? 0.0f : std::max(0.0f, g.heights[k] * scale);
    r->heights = std::move(g.heights);
    addFlats();
    m.reliefData = std::move(r);
}

double reliefMoveFactor(const World& w, Vec2 from, Vec2 to, double step) {
    const Relief* r = relief(w);
    if (!r || r->climbM <= 0.0) return 1.0;
    const double d = std::min(step, dist(from, to));
    if (d < 1e-9) return 1.0;
    const double t = d / dist(from, to);
    const Vec2 end{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
    const int levels = std::abs(r->levelAt(end) - r->levelAt(from));
    return levels == 0 ? 1.0 : d / (d + r->climbM * levels);
}

} // namespace lr::sim
