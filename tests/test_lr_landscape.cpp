// LR-378: mechanics of the landscape generator (src/landscape) on its own fixture
// (tests/data/landscape/landscape_fixture.json), not on the game's content: the land is the same for
// the same seed, rivers run downhill in their channels, lakes sit in basins, nothing hangs in the
// air or stands in water it should not, a part scattered alone is that part of the whole, the
// plants follow the ground (bank trees by the water, stands in clumps), trails wade only shallows.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>

#include "framework.hpp"
#include "core/world/world_fields.hpp"
#include "landscape/core_land.hpp"
#include "landscape/landscape.hpp"
#include "landscape/settings_json.hpp"

using namespace lr::landscape;

namespace {

Settings fixture() {
    std::ifstream in(std::string(LR_SIM_SOURCE_DIR) + "/tests/data/landscape/landscape_fixture.json");
    std::vector<std::string> errors;
    Settings s = settingsFromJson(nlohmann::json::parse(in), &errors);
    return s;
}

const Landscape& land() {
    static const std::unique_ptr<Landscape> l = std::make_unique<Landscape>(generate(fixture(), 7));
    return *l;
}

const std::vector<Object>& objects() {
    static const std::vector<Object> o = scatter(land(), wholeRegion(land()));
    return o;
}

int layerOf(const Landscape& l, const std::string& id) {
    for (std::size_t k = 0; k < l.settings.layers.size(); ++k)
        if (l.settings.layers[k].id == id) return int(k);
    return -1;
}

bool sameObjects(std::vector<Object> a, std::vector<Object> b) {
    auto key = [](const Object& o) { return std::make_tuple(o.p.y, o.p.x, o.layer); };
    std::sort(a.begin(), a.end(), [&](const Object& x, const Object& y) { return key(x) < key(y); });
    std::sort(b.begin(), b.end(), [&](const Object& x, const Object& y) { return key(x) < key(y); });
    if (a.size() != b.size()) return false;
    for (std::size_t k = 0; k < a.size(); ++k)
        if (a[k].layer != b[k].layer || a[k].p.x != b[k].p.x || a[k].p.y != b[k].p.y || a[k].z != b[k].z) return false;
    return true;
}

} // namespace

TEST(lr_landscape_same_seed_same_land) {
    const Landscape a = generate(fixture(), 7);
    const Landscape& b = land();
    CHECK(a.ground.heights == b.ground.heights);
    CHECK_EQ(a.rivers.size(), b.rivers.size());
    CHECK_EQ(a.lakes.size(), b.lakes.size());
    CHECK_EQ(a.trails.size(), b.trails.size());
    for (std::size_t r = 0; r < std::min(a.rivers.size(), b.rivers.size()); ++r) {
        CHECK_EQ(a.rivers[r].pts.size(), b.rivers[r].pts.size());
        if (!a.rivers[r].pts.empty() && a.rivers[r].pts.size() == b.rivers[r].pts.size())
            CHECK(a.rivers[r].pts.back().p.x == b.rivers[r].pts.back().p.x);
    }
    CHECK(sameObjects(scatter(a, wholeRegion(a)), objects()));
}

TEST(lr_landscape_other_seed_other_land) {
    const Landscape a = generate(fixture(), 8);
    CHECK(a.ground.heights != land().ground.heights);
}

TEST(lr_landscape_rivers_run_downhill_in_their_channels) {
    const Landscape& l = land();
    CHECK(!l.rivers.empty());
    float longest = 0;
    for (const River& r : l.rivers) {
        float len = 0;
        for (std::size_t k = 0; k < r.pts.size(); ++k) {
            const RiverPoint& p = r.pts[k];
            if (k > 0) {
                CHECK(p.surface <= r.pts[k - 1].surface + 1e-4f);   // never uphill
                len += std::hypot(p.p.x - r.pts[k - 1].p.x, p.p.y - r.pts[k - 1].p.y);
            }
            CHECK(p.width > 0 && p.depth > 0);
            if (k > 0 && k + 1 < r.pts.size()) CHECK(l.groundAt(p.p) <= p.surface + 1e-3f);   // the bed is cut
        }
        longest = std::max(longest, len);
        // a tributary meets its river at or above the river's water
        if (r.intoRiver >= 0) {
            const River& m = l.rivers[std::size_t(r.intoRiver)];
            float best = 1e9f, surf = 0;
            for (const RiverPoint& q : m.pts) {
                const float d = std::hypot(q.p.x - r.pts.back().p.x, q.p.y - r.pts.back().p.y);
                if (d < best) {
                    best = d;
                    surf = q.surface;
                }
            }
            CHECK(best < 2 * l.cellM() + m.pts.front().width);
            CHECK(r.pts[r.pts.size() - 2].surface + 1e-3f >= surf - 0.6f);
        }
    }
    // the river that comes in across the border crosses a good part of the region
    CHECK(longest > 0.4f * l.extentM());
}

TEST(lr_landscape_wider_rivers_carry_more_water) {
    const Landscape& l = land();
    for (const River& r : l.rivers)
        for (std::size_t k = 1; k < r.pts.size(); ++k)
            if (r.pts[k].discharge > r.pts[k - 1].discharge * 1.5f) CHECK(r.pts[k].width > r.pts[k - 1].width);
}

TEST(lr_landscape_lakes_sit_in_basins) {
    const Landscape& l = land();
    const int n = l.n();
    for (int j = 1; j < n - 1; ++j)
        for (int i = 1; i < n - 1; ++i) {
            const int id = l.lakeId[std::size_t(j * n + i)];
            if (id < 0) continue;
            const float level = l.lakes[std::size_t(id)].level;
            CHECK(l.ground.at(i, j) <= level + 1e-3f);
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const std::size_t nk = std::size_t((j + dj) * n + i + di);
                    if (l.lakeId[nk] < 0) CHECK(l.ground.heights[nk] >= level - 0.3f);   // the rim holds it
                }
        }
}

TEST(lr_landscape_nothing_floats_nothing_wades_it_should_not) {
    const Landscape& l = land();
    CHECK(objects().size() > 1000);
    int floating = 0, buried = 0, wet = 0, dry = 0;
    for (const Object& o : objects()) {
        const Layer& L = l.settings.layers[o.layer];
        float lowest = l.groundAt(o.p);
        for (int q = 0; q < 16; ++q) {
            const float a = float(q) * 0.3926991f;
            const P2 rim{o.p.x + std::cos(a) * o.radius, o.p.y + std::sin(a) * o.radius};
            const float g = l.groundAt(rim);
            lowest = std::min(lowest, g);
            if (g < o.z - 1e-3f) ++floating;   // a part of the foot over air
        }
        if (o.z < lowest - L.sink * o.height - 0.05f) ++buried;
        const bool inWater = l.waterAt(o.p);
        if (L.water == WaterMode::No && inWater) ++wet;
        if (L.water == WaterMode::Only && !inWater) ++dry;
    }
    CHECK_EQ(floating, 0);
    CHECK_EQ(buried, 0);
    CHECK_EQ(wet, 0);
    CHECK_EQ(dry, 0);
}

TEST(lr_landscape_objects_keep_apart_and_off_trails) {
    const Landscape& l = land();
    const auto& objs = objects();
    std::map<std::pair<int, int>, std::vector<const Object*>> grid;
    for (const Object& o : objs) grid[{int(o.p.x / 8), int(o.p.y / 8)}].push_back(&o);
    int overlaps = 0, onTrail = 0;
    for (const Object& o : objs) {
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                const auto it = grid.find({int(o.p.x / 8) + di, int(o.p.y / 8) + dj});
                if (it == grid.end()) continue;
                for (const Object* b : it->second)
                    if (b != &o && std::hypot(b->p.x - o.p.x, b->p.y - o.p.y) < b->radius + o.radius - 1e-3f) ++overlaps;
            }
        if (l.trailEdgeDistance(o.p) < o.radius) ++onTrail;
    }
    CHECK_EQ(overlaps, 0);
    CHECK_EQ(onTrail, 0);
}

TEST(lr_landscape_part_scattered_alone_is_that_part_of_the_whole) {
    const Landscape& l = land();
    const Rect r{300, 260, 460, 430};
    std::vector<Object> fromWhole;
    for (const Object& o : objects())
        if (r.contains(o.p)) fromWhole.push_back(o);
    CHECK(!fromWhole.empty());
    CHECK(sameObjects(scatter(l, r), fromWhole));
}

TEST(lr_landscape_plants_follow_the_ground) {
    const Landscape& l = land();
    const int bank = layerOf(l, "tree_bank"), dryTree = layerOf(l, "tree_dry"), scree = layerOf(l, "stone_scree");
    CHECK(bank >= 0 && dryTree >= 0 && scree >= 0);
    double bankShore = 0, dryShore = 0, screeField = 0;
    int nb = 0, nd = 0, ns = 0;
    std::map<std::pair<int, int>, int> quadrat;
    int trees = 0;
    for (const Object& o : objects()) {
        if (o.layer == bank) {
            bankShore += l.fieldAt(Field::Shore, o.p);
            ++nb;
        }
        if (o.layer == dryTree) {
            dryShore += l.fieldAt(Field::Shore, o.p);
            ++nd;
        }
        if (o.layer == scree) {
            screeField += l.fieldAt(Field::Scree, o.p);
            ++ns;
        }
        if (l.settings.groups[std::size_t(l.settings.layers[o.layer].group)].id == "canopy") {   // (LR-394: the cliffs go first)
            ++quadrat[{int(o.p.x / 48), int(o.p.y / 48)}];
            ++trees;
        }
    }
    CHECK(nb > 10 && nd > 10);
    CHECK(bankShore / std::max(1, nb) > 0.4);   // alders and willows by the water
    CHECK(dryShore / std::max(1, nd) < 0.2);    // pines on the dry ground away from it
    if (ns > 0) CHECK(screeField / ns > 0.25);  // stones where talus lies
    // stands and clearings, not an even salting: counts per quadrat vary far more than at random
    const int q = int(std::ceil(l.extentM() / 48));
    const double mean = double(trees) / double(q * q);
    double var = 0;
    for (int j = 0; j < q; ++j)
        for (int i = 0; i < q; ++i) {
            const auto it = quadrat.find({i, j});
            const double c = it == quadrat.end() ? 0 : it->second;
            var += (c - mean) * (c - mean);
        }
    var /= double(q * q);
    CHECK(mean > 1);
    CHECK(var / mean > 3);
}

TEST(lr_landscape_trails_join_sites_and_wade_only_shallows) {
    const Landscape& l = land();
    CHECK(l.sites.size() >= 2);
    CHECK(!l.trails.empty());
    for (const Trail& t : l.trails) {
        CHECK(std::hypot(t.pts.front().x - l.sites[std::size_t(t.from)].p.x, t.pts.front().y - l.sites[std::size_t(t.from)].p.y) <
              2 * l.cellM());
        CHECK(std::hypot(t.pts.back().x - l.sites[std::size_t(t.to)].p.x, t.pts.back().y - l.sites[std::size_t(t.to)].p.y) <
              2 * l.cellM());
        for (const P2& p : t.pts) {
            float surf = 0;
            if (!l.waterAt(p, &surf)) continue;
            const int n = l.n();
            const int i = std::clamp(int(std::lround(p.x / l.cellM())), 0, n - 1);
            const int j = std::clamp(int(std::lround(p.y / l.cellM())), 0, n - 1);
            CHECK(l.lakeId[std::size_t(j * n + i)] < 0);
            CHECK(surf - l.groundAt(p) <= l.settings.trails.fordMaxDepthM + 0.3f);
        }
    }
}

TEST(lr_landscape_settings_report_unknown_fields) {
    std::vector<std::string> errors;
    const auto j = nlohmann::json::parse(R"({"groups": [{"id": "g", "spacing_m": 2}],
        "layers": [{"id": "a", "group": "g", "niche": {"wetness": {"min": 1}}},
                   {"id": "b", "group": "nope"}]})");
    const Settings s = settingsFromJson(j, &errors);
    CHECK_EQ(errors.size(), std::size_t(2));
    CHECK_EQ(s.layers.size(), std::size_t(1));
}

// --- tiles over a larger world (core_land.hpp) ---------------------------------------------------

namespace {
// a long ridge running east-west across many tiles, 400 m over a valley floor, with a spur
float ridge(double x, double y) {
    const double crest = 900.0 + 120.0 * std::sin(x / 1500.0);
    return float(20.0 + 400.0 * std::exp(-(y - crest) * (y - crest) / (2.0 * 260.0 * 260.0)) + 0.002 * x);
}
}

TEST(lr_landscape_tile_keeps_the_macro_ridges) {
    // a tile takes the macro world's land as it is: no geology, basins or fill of its own; with no
    // water course in it, every sample is the macro's height, so a continent's ridge stays whole
    Macro m;
    m.height = ridge;
    const Landscape t = generateTile(fixture(), 7, m, {3000, 400}, 704);
    const float c = t.cellM();
    float worst = 0;
    for (int j = 0; j < t.n(); ++j)
        for (int i = 0; i < t.n(); ++i) {
            const P2 p{float(i) * c, float(j) * c};
            worst = std::max(worst, std::fabs(t.groundAt(p) - ridge(3000.0 + p.x, 400.0 + p.y)));
        }
    CHECK(worst < 0.01f);
    // the crest line: highest sample of every column within a cell of the macro's crest
    for (int i = 0; i < t.n(); i += 8) {
        int best = 0;
        for (int j = 1; j < t.n(); ++j)
            if (t.groundAt({float(i) * c, float(j) * c}) > t.groundAt({float(i) * c, float(best) * c})) best = j;
        const double x = 3000.0 + i * c, crest = 900.0 + 120.0 * std::sin(x / 1500.0);
        CHECK(std::fabs(400.0 + best * c - crest) <= c);
    }
}

TEST(lr_landscape_neighbour_tiles_agree) {
    // two overlapping tiles scatter the same objects over the part both cover (world-hashed)
    Macro m;
    m.height = ridge;
    const Settings s = fixture();
    const Landscape a = generateTile(s, 7, m, {0, 0}, 704), b = generateTile(s, 7, m, {256, 128}, 704);
    auto inWorld = [](const Landscape& l, float x0, float y0, float x1, float y1) {
        std::vector<Object> out = scatter(l, Rect{x0 - l.origin.x, y0 - l.origin.y, x1 - l.origin.x, y1 - l.origin.y});
        for (Object& o : out) o.p = {o.p.x + l.origin.x, o.p.y + l.origin.y};
        return out;
    };
    const auto oa = inWorld(a, 360, 230, 600, 600), ob = inWorld(b, 360, 230, 600, 600);
    CHECK(oa.size() > 50);
    CHECK_EQ(oa.size(), ob.size());
    std::size_t same = 0;
    for (const Object& x : oa)
        for (const Object& y : ob)
            if (x.layer == y.layer && std::fabs(x.p.x - y.p.x) < 1e-3f && std::fabs(x.p.y - y.p.y) < 1e-3f &&
                std::fabs(x.z - y.z) < 1e-3f)
                ++same;
    CHECK_EQ(same, oa.size());
}

TEST(lr_landscape_core_land_keeps_the_continent_and_runs_creeks_downhill) {
    lr::core::world::Settings cs;
    cs.seed = 5;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    auto core = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    CoreLandOptions o;
    o.creekQ = 0.002f;
    CoreLand land(fixture(), 5, core, nullptr, {}, o);
    // creeks: more water courses than the core's rivers, every surface falling to the mouth
    CHECK(land.network().size() > core->rivers.size());
    for (const River& r : land.network())
        for (std::size_t k = 1; k < r.pts.size(); ++k) CHECK(r.pts[k].surface <= r.pts[k - 1].surface + 1e-4f);
    // away from the water courses the land is the core's own (its ridges and valleys kept), across tiles
    const double step = 24.0, near = 80.0, bin = 40.0;   // on the tiles' 4 m samples
    std::set<std::pair<int, int>> wet;   // 40 m bins within `near` of a water course
    for (const River& r : land.network())
        for (const RiverPoint& p : r.pts)
            for (int dj = -3; dj <= 3; ++dj)
                for (int di = -3; di <= 3; ++di) wet.insert({int(std::floor(p.p.x / bin)) + di, int(std::floor(p.p.y / bin)) + dj});
    std::size_t checked = 0, off = 0;
    float worst = 0;
    for (double y = 3072; y < 4096; y += step)
        for (double x = 3072; x < 4096; x += step) {
            if (wet.count({int(std::floor(x / bin)), int(std::floor(y / bin))}) || core->sample(core->height, x, y) < 0.f) continue;
            ++checked;
            const float d = std::fabs(land.groundAt(x, y) - core->sample(core->height, x, y));
            worst = std::max(worst, d);
            if (d > 0.05f) ++off;
        }
    std::printf("    core land: %zu places checked, %zu off, worst %.3f m, %zu water courses (core rivers %zu)\n", checked, off,
                double(worst), land.network().size(), core->rivers.size());
    (void)near;
    CHECK(checked > 150);
    CHECK_EQ(off, std::size_t(0));
    // objects stand inside their tile's square and on the ground the tile cut
    std::vector<Object> objs;
    land.objectsIn(3100, 3100, 3500, 3500, objs);
    for (const Object& ob : objs) CHECK(ob.z <= land.groundAt(ob.p.x, ob.p.y) + 1e-3f);
}

// LR-382: the water cuts into the land it runs over, never rides a bank raised for it, even where that
// land (the game's: the sim's relief) is not the core's the courses were traced on; steep reaches fall
// in steps (pools and falls)
TEST(lr_landscape_rivers_cut_in_and_fall_in_steps) {
    lr::core::world::Settings cs;
    cs.seed = 5;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    auto core = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    CoreLandOptions o;
    o.creekQ = 0.002f;
    // a land of its own: the core's, rippled by a few metres (as the sim's relief differs from it)
    auto land0 = [core](double x, double y) {
        return float(core->sample(core->height, x, y) + 3.0 * std::sin(x / 37.0) * std::cos(y / 41.0));
    };
    const Settings s = fixture();
    CoreLand land(s, 5, core, land0, {}, o);
    const HydrologySettings& hs = s.hydrology;
    std::size_t samples = 0, over = 0, falls = 0;
    float worst = -1e9f;
    for (const River& r : land.network())
        for (std::size_t k = 1; k < r.pts.size(); ++k) {
            const RiverPoint& a = r.pts[k - 1];
            const RiverPoint& b = r.pts[k];
            CHECK(b.surface <= a.surface + 1e-4f);
            if (a.surface - b.surface >= 0.9f * hs.fallStepM) ++falls;
            const int steps = std::max(1, int(std::hypot(b.p.x - a.p.x, b.p.y - a.p.y) / 2.f));
            for (int q = 0; q < steps; ++q) {
                const float t = (float(q) + 0.5f) / float(steps);
                const float x = a.p.x + (b.p.x - a.p.x) * t, y = a.p.y + (b.p.y - a.p.y) * t;
                const float above = a.surface + (b.surface - a.surface) * t - land.height(x, y);
                worst = std::max(worst, above);
                ++samples;
                if (above > 0.f) ++over;
            }
        }
    // the banks: on the tiles' 4 m samples near the water, the ground only ever lies lower than the land
    std::size_t banks = 0, raised = 0;
    for (const River& r : land.network())
        for (const RiverPoint& p : r.pts) {
            if (p.p.x < 3072 || p.p.y < 3072 || p.p.x > 4096 || p.p.y > 4096) continue;
            for (int dj = -3; dj <= 3; ++dj)
                for (int di = -3; di <= 3; ++di) {
                    const double x = std::round(p.p.x / 4.0) * 4.0 + di * 4.0, y = std::round(p.p.y / 4.0) * 4.0 + dj * 4.0;
                    ++banks;
                    if (land.groundAt(x, y) > land.height(x, y) + 0.01f) ++raised;
                }
        }
    std::printf("    rivers cut in: %zu samples, %zu over the land (worst %.2f m), %zu falls; %zu bank samples, %zu raised\n", samples,
                over, double(worst), falls, banks, raised);
    CHECK(samples > 1000);
    CHECK_EQ(over, std::size_t(0));
    CHECK(falls > 0);
    CHECK(banks > 500);
    CHECK_EQ(raised, std::size_t(0));
}

// ---------------------------------------------------------------------------
// LR-381: the relief remembers water and wind; plants read the light their neighbours leave and
// gather by the neighbours they belong with; kinds form clustered stands.

TEST(lr_landscape_memory_fields_follow_water_and_relief) {
    const Landscape& l = land();
    const auto& F = l.fields;
    int beds = 0;
    for (std::size_t k = 0; k < l.ground.heights.size(); ++k) {
        for (const Field f : {Field::DryBed, Field::Gully, Field::Litter, Field::Exposure, Field::Light}) {
            CHECK(F[int(f)][k] >= 0.f && F[int(f)][k] <= 1.f);
        }
        const bool wet = l.lakeId[k] >= 0 || F[int(Field::Channel)][k] > 0.5f;
        if (wet) CHECK(F[int(Field::DryBed)][k] == 0.f);
        if (F[int(Field::DryBed)][k] > 0.5f) {
            ++beds;
            // a dry bed drains more than the threshold catchment (seasonal water gathers there)
            CHECK(l.catchmentM2[k] * 1e-6f >= l.settings.ecology.dryBedMinKm2 * 0.99f);
        }
        // light never exceeds the sun on that ground
        CHECK(F[int(Field::Light)][k] <= F[int(Field::Sun)][k] + 1e-6f);
    }
    CHECK(beds > 0);
}

TEST(lr_landscape_neighbours_draw_and_crowns_shade) {
    Settings s = fixture();
    const int parent = [&] {
        for (std::size_t k = 0; k < s.layers.size(); ++k)
            if (s.layers[k].id == "snag") return int(k);
        return -1;
    }();
    CHECK(parent >= 0);
    int child = -1;
    for (std::size_t k = 0; k < s.layers.size(); ++k)
        if (s.layers[k].id == "log") child = int(k);
    CHECK(child >= 0);
    // mean distance from each log to the nearest snag, without and with the affinity
    auto meanGap = [&](float gain) {
        Settings t = s;
        t.layers[std::size_t(child)].near = {{parent, 10.f, gain}};
        const Landscape l = generate(t, 7);
        const auto objs = scatter(l, wholeRegion(l));
        std::vector<P2> parents;
        for (const Object& o : objs)
            if (o.layer == parent) parents.push_back(o.p);
        double sum = 0;
        int n = 0;
        for (const Object& o : objs) {
            if (o.layer != child) continue;
            float best = 1e9f;
            for (const P2& p : parents) best = std::min(best, std::hypot(p.x - o.p.x, p.y - o.p.y));
            sum += best;
            ++n;
        }
        return n ? sum / n : 1e9;
    };
    CHECK(meanGap(20.f) < meanGap(0.f) * 0.8);

    // a shade plant (light at most 0.15) grows only under crowns that shade
    Settings t = s;
    for (Layer& L : t.layers)
        if (L.group == 0) L.shade = 0.9f;
    Field light;
    CHECK(fieldFromName("light", light));
    for (Layer& L : t.layers)
        if (L.id == "herb_shade") L.niche.terms = {{light, Range{-1e30f, 0.15f, 0.f}}};
    const Landscape l = generate(t, 7);
    const auto objs = scatter(l, wholeRegion(l));
    int herb = -1;
    for (std::size_t k = 0; k < t.layers.size(); ++k)
        if (t.layers[k].id == "herb_shade") herb = int(k);
    // on ground the sun lights (sun > 0.25) light <= 0.15 needs crowns that take over 40% of it
    int under = 0, total = 0;
    for (const Object& o : objs) {
        if (o.layer != herb || l.fieldAt(Field::Sun, o.p) <= 0.25f) continue;
        ++total;
        for (const Object& c : objs)
            if (t.layers[c.layer].group == 0 && std::hypot(c.p.x - o.p.x, c.p.y - o.p.y) < c.draw) {
                ++under;
                break;
            }
    }
    CHECK(total > 0);
    CHECK(under == total);
}

TEST(lr_landscape_cluster_process_gathers_a_kind) {
    // Ripley's K at 6 m (neighbours of the same kind within r against what an even spread of the same
    // count would give): a strong Thomas cluster gathers a kind into stands, so K rises
    Settings s = fixture();
    int k = -1;
    for (std::size_t q = 0; q < s.layers.size(); ++q)
        if (s.layers[q].id == "herb_open") k = int(q);
    CHECK(k >= 0);
    auto ripley = [&](bool clustered) {
        Settings t = s;
        Layer& L = t.layers[std::size_t(k)];
        L.clump = 0;
        if (clustered) {
            L.clusterParentM = 20;
            L.clusterSigmaM = 4;
            L.clusterParentP = 0.5f;
            L.cluster = 0.95f;
        }
        const Landscape l = generate(t, 7);
        const auto objs = scatter(l, wholeRegion(l));
        std::vector<P2> pts;
        for (const Object& o : objs)
            if (o.layer == k) pts.push_back(o.p);
        if (pts.size() < 20) return 0.0;
        const float r = 6;
        double pairs = 0;
        for (std::size_t a = 0; a < pts.size(); ++a)
            for (std::size_t b = 0; b < pts.size(); ++b)
                if (a != b && std::hypot(pts[a].x - pts[b].x, pts[a].y - pts[b].y) < r) pairs += 1;
        const double area = double(l.extentM()) * double(l.extentM());
        const double expect = double(pts.size()) * 3.14159265 * r * r / area;
        return pairs / double(pts.size()) / expect;
    };
    const double kc = ripley(true), kf = ripley(false);
    std::printf("  ripley K(6 m): clustered %.2f free %.2f\n", kc, kf);
    CHECK(kc > kf * 1.3);
}

// LR-381: a layer's species reads its indicator values into the niche: a shade plant gets a low light
// range, a damp one a wet moisture range; the layer's own terms win, an indifferent value ("x" = null),
// a skipped group and a value over skip_above add none; an unknown species is reported. Also through a
// species_file next to the settings.
TEST(lr_landscape_species_indicator_values_make_the_niche) {
    const auto j = nlohmann::json::parse(R"({
        "groups": [{"id": "top", "spacing_m": 4}, {"id": "low", "spacing_m": 1}],
        "eiv_map": {"L": {"field": "light", "anchors": [[1, 0.0], [9, 0.8]], "half": 1, "soft": 1,
                          "skip_groups": ["top"]},
                    "F": {"field": "moisture", "anchors": [[1, 0.0], [12, 1.0]], "half": 1, "soft": 1,
                          "skip_above": 9.5}},
        "species": {"shade": {"eiv": {"L": 2, "F": 7}}, "sun": {"eiv": {"L": 8, "F": null}},
                    "aquatic": {"eiv": {"L": 7, "F": 11}}},
        "layers": [{"id": "s", "group": "low", "species": "shade"},
                   {"id": "o", "group": "low", "species": "shade", "niche": {"moisture": {"min": 0.9}}},
                   {"id": "t", "group": "top", "species": "sun"},
                   {"id": "u", "group": "low", "species": "sun"},
                   {"id": "w", "group": "low", "species": "aquatic"},
                   {"id": "x", "group": "low", "species": "nope"}]})");
    std::vector<std::string> errors;
    const Settings s = settingsFromJson(j, &errors);
    CHECK_EQ(errors.size(), std::size_t(1));   // the unknown species
    auto layer = [&](const char* id) -> const Layer& {
        return *std::find_if(s.layers.begin(), s.layers.end(), [&](const Layer& L) { return L.id == id; });
    };
    auto term = [](const Layer& L, Field f) -> const Range* {
        for (const auto& t : L.niche.terms)
            if (t.first == f) return &t.second;
        return nullptr;
    };
    std::array<float, kFieldCount> at{};
    auto fit = [&](const Layer& L, float light, float moisture) {
        at[std::size_t(Field::Light)] = light;
        at[std::size_t(Field::Moisture)] = moisture;
        return L.niche.eval(at);
    };
    // the shade plant: in the dark and damp, not in full light nor dry
    CHECK(fit(layer("s"), 0.1f, 0.55f) > 0.9f);
    CHECK(fit(layer("s"), 0.7f, 0.55f) < 0.05f);
    CHECK(fit(layer("s"), 0.1f, 0.05f) < 0.05f);
    // its own moisture term wins over the scale's
    CHECK(term(layer("o"), Field::Moisture) && term(layer("o"), Field::Moisture)->lo == 0.9f);
    CHECK_EQ(layer("o").niche.terms.size(), std::size_t(2));
    // a canopy tree doesn't read L (skip_groups); an indifferent F adds nothing
    CHECK(layer("t").niche.terms.empty());
    CHECK(term(layer("u"), Field::Light) != nullptr && term(layer("u"), Field::Moisture) == nullptr);
    // the light-lover: no upper bound at the top of the scale
    CHECK(fit(layer("u"), 0.8f, 0.f) > 0.9f && fit(layer("u"), 0.2f, 0.f) < 0.05f);
    // F 11 is over skip_above: the water plant's place is its own water terms
    CHECK(term(layer("w"), Field::Moisture) == nullptr);

    // the same through a species_file beside the settings
    const std::string dir = "lr_landscape_species_test";
    std::filesystem::create_directories(dir);
    nlohmann::json withFile = j;
    withFile["species_file"] = "sp.json";
    withFile["species"] = nlohmann::json::object({{"sun", {{"eiv", {{"L", 8}}}}}});   // inline wins
    nlohmann::json file = {{"species", {{"shade", j["species"]["shade"]}, {"sun", {{"eiv", {{"L", 1}}}}}}}};
    std::ofstream(dir + "/land.json") << withFile.dump();
    std::ofstream(dir + "/sp.json") << file.dump();
    std::vector<std::string> e2;
    const auto read = readSettingsJson(dir + "/land.json", &e2);
    CHECK(e2.empty());
    CHECK(read["species"].contains("shade"));
    CHECK_EQ(read["species"]["sun"]["eiv"]["L"].get<int>(), 8);
}

// LR-384: the far cover grows no forest in a river or creek (the client stood far stands on the water)
TEST(lr_landscape_far_cover_keeps_the_water_bare) {
    lr::core::world::Settings cs;
    cs.seed = 5;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    auto core = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    CoreLand land(fixture(), 5, core, nullptr, {});
    std::size_t tried = 0, wooded = 0;
    for (const River& r : land.network())
        for (std::size_t k = 0; k < r.pts.size(); k += 7, ++tried)
            wooded += land.coverAt(r.pts[k].p.x, r.pts[k].p.y, 64.f)[std::size_t(Field::Forest)] > 0.f;
    std::printf("  river points tried %zu, wooded %zu\n", tried, wooded);
    CHECK(tried > 0);
    CHECK_EQ(wooded, std::size_t(0));
}

// LR-385: the ground between the tile's points is cubic: no facet's edge along the 4 m grid (the
// shading showed it as angular ridges)
TEST(lr_landscape_ground_has_no_facets) {
    const Landscape& L = land();
    const float c = L.cellM();
    float worst = 0;
    int lines = 0;
    for (int k = 20; k < 60; ++k) {
        const float x = float(k) * c, y = 37.3f * c;
        if (L.waterAt({x, y})) continue;
        bool nearRiver = false;
        for (float d = -12; d <= 12; d += 4) nearRiver |= L.waterAt({x + d, y});
        if (nearRiver) continue;   // the channels are cut in their own shape
        const float e = 0.05f;
        const float left = (L.groundAt({x, y}) - L.groundAt({x - e, y})) / e;
        const float right = (L.groundAt({x + e, y}) - L.groundAt({x, y})) / e;
        worst = std::max(worst, std::abs(right - left));
        ++lines;
    }
    CHECK(lines > 10);
    CHECK(worst < 0.05f);
}

// LR-390: a core biome of open land (a meadow) keeps groves only: the far cover and a tile's forest follow
// EcologySettings::biomes, the Wood field carries it
TEST(lr_landscape_open_biomes_keep_groves_only) {
    lr::core::world::Settings cs;
    cs.seed = 5;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    lr::core::world::Fields f = lr::core::world::generate(cs);
    for (auto& b : f.biome)
        if (b != lr::core::world::Biome::ocean && b != lr::core::world::Biome::lake) b = lr::core::world::Biome::meadow;
    auto core = std::make_shared<const lr::core::world::Fields>(std::move(f));
    Settings closed = fixture(), open = fixture();
    closed.ecology.biomes.clear();
    open.ecology.biomes["meadow"] = {0.1f, 0.f};
    CoreLand a(closed, 5, core, nullptr, {}), b(open, 5, core, nullptr, {});
    std::size_t land = 0, woodsA = 0, woodsB = 0;
    float woodMin = 1;
    for (double y = 100; y < cs.sizeM; y += 97)
        for (double x = 100; x < cs.sizeM; x += 97) {
            if (core->sample(core->height, x, y) <= 1.f) continue;
            ++land;
            const auto ca = a.coverAt(x, y, 32.f), cb = b.coverAt(x, y, 32.f);
            woodsA += ca[std::size_t(Field::Forest)] > 0.5f;
            woodsB += cb[std::size_t(Field::Forest)] > 0.5f;
            woodMin = std::min(woodMin, cb[std::size_t(Field::Wood)]);
        }
    std::printf("  land %zu, woods closed %zu, open %zu, least wood %.2f\n", land, woodsA, woodsB, woodMin);
    CHECK(land > 100);
    CHECK(woodsB * 3 < woodsA);   // open land: far fewer stands
    CHECK(woodsB > 0);            // but groves
    CHECK(woodMin < 0.15f);
    // a near tile agrees: its Wood field is the biome's, its forest thinner
    const auto& ta = a.tile(4, 4, true), &tb = b.tile(4, 4, true);
    double fa = 0, fb = 0;
    for (float v : ta.land.fields[int(Field::Forest)]) fa += v;
    for (float v : tb.land.fields[int(Field::Forest)]) fb += v;
    std::printf("  tile forest closed %.0f, open %.0f\n", fa, fb);
    CHECK(fb < fa * 0.6);
}

// LR-390: a tier needs its ground: with the canopy's group asking for soil, no tree stands where the soil is
// thinner (bare rock, a steep), while the cover still grows there
TEST(lr_landscape_tiers_need_their_ground) {
    lr::core::world::Settings cs;
    cs.seed = 5;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    auto core = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    Settings s = fixture();
    const float minSoil = 0.3f;
    int canopy = -1;
    for (std::size_t g = 0; g < s.groups.size(); ++g)
        if (s.groups[g].id == "canopy") {
            canopy = int(g);
            s.groups[g].niche.terms.push_back({Field::Soil, Range{minSoil, 1e30f, 0.f}});
        }
    CHECK(canopy >= 0);
    CoreLand land(s, 5, core, nullptr, {});
    std::size_t trees = 0, thin = 0;
    for (int t = 2; t <= 6; t += 2) {
        const auto& tile = land.tile(t, t, true);
        for (const Object& o : tile.objects) {
            if (s.layers[o.layer].group != canopy) continue;
            ++trees;
            const P2 local{o.p.x - tile.land.origin.x, o.p.y - tile.land.origin.y};
            thin += tile.land.fieldsAt(local)[std::size_t(Field::Soil)] < minSoil - 0.02f;
        }
    }
    std::printf("  trees %zu, on thin soil %zu\n", trees, thin);
    CHECK(trees > 0);
    CHECK_EQ(thin, std::size_t(0));
}

// LR-394 (owner: cliffs in walls along the beds, not salted over the steep): the check of a set of rocks on one
// land: each in its bed's band; cliffs in runs (few alone); a run along the contour (a neighbour across the slope,
// not up or down it)
struct BedCheck {
    std::size_t cliffs = 0, ledges = 0, offBed = 0, alone = 0, pairs = 0, downSlope = 0;
};
void checkBeds(const Landscape& l, const std::vector<const Object*>& rock, int cliff, P2 origin, BedCheck& c) {
    const Group& G = l.settings.groups[std::size_t(l.settings.layers[std::size_t(cliff)].group)];
    std::vector<const Object*> walls;
    for (const Object* o : rock) {
        const P2 lp{o->p.x - origin.x, o->p.y - origin.y};
        const Layer& L = l.settings.layers[o->layer];
        const float bed = strataAt(G, double(lp.x) + l.origin.x, double(lp.y) + l.origin.y, l.groundAt(lp), l.seed);
        if (bed < L.strata.lo - L.strata.soft - 1e-3f || bed > L.strata.hi + L.strata.soft + 1e-3f) ++c.offBed;
        if (int(o->layer) == cliff) walls.push_back(o), ++c.cliffs;
        else ++c.ledges;
    }
    const float sp = G.spacingM;
    for (const Object* o : walls) {
        const P2 lp{o->p.x - origin.x, o->p.y - origin.y};
        const float gx = l.groundAt({lp.x + 2, lp.y}) - l.groundAt({lp.x - 2, lp.y});
        const float gy = l.groundAt({lp.x, lp.y + 2}) - l.groundAt({lp.x, lp.y - 2});
        const float gn = std::max(1e-4f, std::hypot(gx, gy));
        bool any = false;
        for (const Object* q : walls) {
            if (q == o) continue;
            const float dx = q->p.x - o->p.x, dy = q->p.y - o->p.y, d = std::hypot(dx, dy);
            if (d > 2.2f * sp) continue;
            // the same bed only (on a cliff-face the next bed up may be a few metres off)
            const float zo = l.groundAt(lp), zq = l.groundAt({q->p.x - origin.x, q->p.y - origin.y});
            if (std::abs(zo - zq) > 0.5f * G.strata.intervalM) continue;
            any = true;
            ++c.pairs;
            if (std::abs(dx * gx + dy * gy) / (d * gn) > 0.8f) ++c.downSlope;   // straight up or down the slope
        }
        c.alone += !any;
    }
}

TEST(lr_landscape_cliffs_stand_in_beds_as_walls) {
    const Landscape& l = land();
    const int cliff = layerOf(l, "cliff"), ledge = layerOf(l, "ledge");
    CHECK(cliff >= 0);
    CHECK(ledge >= 0);
    std::vector<const Object*> rock;
    int offSteep = 0;
    for (const Object& o : objects()) {
        if (o.layer != cliff && o.layer != ledge) continue;
        rock.push_back(&o);
        if (o.layer == cliff && l.fieldsAt(o.p)[std::size_t(Field::Slope)] < 33.f) ++offSteep;
    }
    BedCheck c;
    checkBeds(l, rock, cliff, P2{0, 0}, c);
    int inRock = 0;
    for (const Object& o : objects()) {
        const int g = l.settings.layers[o.layer].group;
        if (l.settings.groups[std::size_t(g)].id != "canopy" && l.settings.groups[std::size_t(g)].id != "understory") continue;
        for (const Object* r : rock)
            if (std::hypot(r->p.x - o.p.x, r->p.y - o.p.y) < r->radius) { ++inRock; break; }
    }
    std::printf("  cliffs %zu, ledges %zu, off their bed %zu, alone %zu, neighbours %zu (down the slope %zu), plants in rock %d\n",
                c.cliffs, c.ledges, c.offBed, c.alone, c.pairs, c.downSlope, inRock);
    CHECK(c.cliffs > 10);
    CHECK(c.ledges > 0);
    CHECK_EQ(offSteep, 0);
    CHECK_EQ(c.offBed, std::size_t(0));
    CHECK(c.alone * 5 <= c.cliffs);          // four cliffs in five in a wall
    CHECK(c.downSlope * 5 <= c.pairs);       // a wall runs across the slope
    CHECK_EQ(inRock, 0);
}

// LR-394: the game's own landscape (content/world/landscape.json) on a core world: its cliffs on the steep only,
// the steep never bare, no plant in a rock, no rock's foot over air
TEST(lr_content_landscape_cliffs_stand_in_beds_as_walls) {
    std::vector<std::string> errors;
    const Settings s = settingsFromJson(readSettingsJson(std::string(LR_SIM_SOURCE_DIR) + "/content/world/landscape.json", &errors), &errors);
    for (const auto& e : errors) std::printf("  landscape.json: %s\n", e.c_str());
    CHECK(errors.empty());
    lr::core::world::Settings cs;
    cs.seed = 7;
    cs.sizeM = 8000.0;
    cs.samples = 256;
    auto core = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    CoreLand land(s, 7, core, nullptr, {});
    int cliff = -1, ledge = -1;
    for (std::size_t k = 0; k < s.layers.size(); ++k) {
        if (s.layers[k].id == "cliff") cliff = int(k);
        if (s.layers[k].id == "ledge") ledge = int(k);
    }
    CHECK(cliff >= 0 && ledge >= 0);
    std::size_t rocks = 0, inRock = 0, floating = 0, offSteep = 0;
    BedCheck beds;
    for (int t = 1; t <= 7; t += 2) {
        const auto& tile = land.tile(t, t, true);
        const Landscape& l = tile.land;
        auto local = [&](P2 p) { return P2{p.x - l.origin.x, p.y - l.origin.y}; };
        std::vector<const Object*> rock;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (const Object& o : tile.objects) {
            x0 = std::min(x0, o.p.x), y0 = std::min(y0, o.p.y), x1 = std::max(x1, o.p.x), y1 = std::max(y1, o.p.y);
            if (int(o.layer) != cliff && int(o.layer) != ledge) continue;
            rock.push_back(&o);
            const P2 lp = local(o.p);
            if (int(o.layer) == cliff && l.fieldsAt(lp)[std::size_t(Field::Slope)] < 33.f) ++offSteep;
            for (int q = 0; q < 16; ++q) {
                const float a = float(q) * 0.3926991f;
                if (l.groundAt({lp.x + std::cos(a) * o.radius, lp.y + std::sin(a) * o.radius}) < o.z - 1e-3f) { ++floating; break; }
            }
        }
        rocks += rock.size();
        for (const Object& o : tile.objects) {
            const int g = s.layers[o.layer].group;
            if (s.groups[std::size_t(g)].id != "canopy" && s.groups[std::size_t(g)].id != "understory") continue;
            for (const Object* c : rock)
                if (std::hypot(c->p.x - o.p.x, c->p.y - o.p.y) < c->radius) { ++inRock; break; }
        }
        checkBeds(l, rock, cliff, l.origin, beds);
    }
    std::printf("  rocks %zu, cliffs %zu, ledges %zu, off their bed %zu, alone %zu, neighbours %zu (down the slope %zu), plants in rock %zu, floating %zu, cliffs off the steep %zu\n",
                rocks, beds.cliffs, beds.ledges, beds.offBed, beds.alone, beds.pairs, beds.downSlope, inRock, floating, offSteep);
    CHECK(beds.cliffs > 100);
    CHECK_EQ(beds.offBed, std::size_t(0));
    CHECK(beds.alone * 5 <= beds.cliffs);
    CHECK(beds.downSlope * 5 <= beds.pairs);
    CHECK_EQ(inRock, std::size_t(0));
    CHECK_EQ(floating, std::size_t(0));
    CHECK_EQ(offSteep, std::size_t(0));
}
