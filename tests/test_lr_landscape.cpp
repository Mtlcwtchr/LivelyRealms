// LR-378: mechanics of the landscape generator (src/landscape) on its own fixture
// (tests/data/landscape/landscape_fixture.json), not on the game's content: the land is the same for
// the same seed, rivers run downhill in their channels, lakes sit in basins, nothing hangs in the
// air or stands in water it should not, a part scattered alone is that part of the whole, the
// plants follow the ground (bank trees by the water, stands in clumps), trails wade only shallows.

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>

#include "framework.hpp"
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
        if (l.settings.layers[o.layer].group == 0) {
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
