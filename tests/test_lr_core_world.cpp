// LR-364: the core's world (src/core/world): the same seed gives the same world, water runs
// downhill to the sea or a lake, the land is shaped by its rain, and a world is made in seconds.

#include "framework.hpp"

#include "core/world/world_fields.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace cw = lr::core::world;

namespace {
cw::Settings small(std::uint64_t seed) {
    cw::Settings s;
    s.seed = seed;
    s.sizeM = 8000.0;
    s.samples = 256;
    return s;
}
}

TEST(core_world_is_the_same_for_the_same_seed) {
    const cw::Fields a = cw::generate(small(7)), b = cw::generate(small(7)), c = cw::generate(small(8));
    CHECK(cw::fingerprint(a) == cw::fingerprint(b));
    CHECK(cw::fingerprint(a) != cw::fingerprint(c));
}

TEST(core_world_has_sea_land_and_mountains_in_proportion) {
    const cw::Settings s = small(3);
    const cw::Fields f = cw::generate(s);
    std::size_t sea = 0;
    float top = 0;
    for (std::size_t k = 0; k < f.height.size(); ++k) {
        if (f.wet(k) && f.lakeOf[k] < 0) ++sea;
        top = std::max(top, f.height[k]);
    }
    const double seaShare = double(sea) / double(f.height.size());
    CHECK(seaShare > s.seaShare * 0.4 && seaShare < s.seaShare * 1.8);
    CHECK(top > 150.0f && top < 4000.0f);
}

TEST(core_world_water_runs_down_to_the_sea_or_a_lake) {
    const cw::Fields f = cw::generate(small(11));
    // a pit (no lower neighbour) outside the water is rare: the erosion drains the land
    std::size_t land = 0, pits = 0;
    for (int j = 1; j < f.n - 1; ++j)
        for (int i = 1; i < f.n - 1; ++i) {
            const std::size_t k = f.at(i, j);
            if (f.wet(k)) continue;
            ++land;
            bool lower = false;
            for (int b = -1; b <= 1 && !lower; ++b)
                for (int a = -1; a <= 1; ++a)
                    if ((a || b) && (f.height[f.at(i + a, j + b)] <= f.height[k] || f.wet(f.at(i + a, j + b)))) lower = true;
            if (!lower) ++pits;
        }
    CHECK(land > 0);
    CHECK(double(pits) / double(land) < 0.01);
    // rivers: their water never rises downstream, and they widen as they gather
    CHECK(!f.rivers.empty());
    for (const cw::River& r : f.rivers) {
        for (std::size_t p = 1; p < r.points.size(); ++p) CHECK(r.points[p].surface <= r.points[p - 1].surface);
        CHECK(r.points.back().q >= r.points.front().q * 0.5f);
    }
}

TEST(core_world_rain_falls_unevenly_and_biomes_follow_it) {
    const cw::Fields f = cw::generate(small(5));
    float lo = 1e9f, hi = 0;
    std::vector<int> count(std::size_t(cw::Biome::count), 0);
    for (std::size_t k = 0; k < f.height.size(); ++k) {
        if (f.wet(k)) continue;
        lo = std::min(lo, f.rain[k]);
        hi = std::max(hi, f.rain[k]);
        ++count[std::size_t(f.biome[k])];
    }
    CHECK(hi > lo * 1.8f);   // a rain shadow, wetter windward slopes
    int kinds = 0;
    for (const int c : count) kinds += c > 0;
    CHECK(kinds >= 4);
}

// full layer: a 1024^2 world (12 km, ~12 m a cell) within the budget
TEST(core_world_full_size_is_made_in_seconds) {
    cw::Settings s;
    s.seed = 21;
    s.sizeM = 12000.0;
    s.samples = 1024;
    // LR_CORE_WORLD_SIZE=<m>,<samples>: measure another size (what a bigger world costs)
    if (const char* e = std::getenv("LR_CORE_WORLD_SIZE")) {
        double m = 0.0;
        int n = 0;
        if (std::sscanf(e, "%lf,%d", &m, &n) == 2 && m > 0.0 && n >= 64) s.sizeM = m, s.samples = n;
    }
    cw::Timings t;
    const cw::Fields f = cw::generate(s, &t);
    std::printf("core world %d: total %.2f s (tectonics %.2f, erosion %.2f, climate %.2f, hydrology %.2f, biomes %.2f), "
                "%zu rivers, %zu lakes\n",
                s.samples, t.total, t.tectonics, t.erosion, t.climate, t.hydrology, t.biomes, f.rivers.size(), f.lakes.size());
    // LR_CORE_WORLD_DUMP=<dir>: the fields for tools/core_world_map.py (heights, water, biomes, rivers)
    if (const char* dir = std::getenv("LR_CORE_WORLD_DUMP")) {
        const std::string base = std::string(dir) + "/core_world_";
        if (FILE* o = std::fopen((base + "height.f32").c_str(), "wb")) {
            std::fwrite(f.height.data(), sizeof(float), f.height.size(), o);
            std::fclose(o);
        }
        if (FILE* o = std::fopen((base + "water.f32").c_str(), "wb")) {
            std::fwrite(f.water.data(), sizeof(float), f.water.size(), o);
            std::fclose(o);
        }
        if (FILE* o = std::fopen((base + "biome.u8").c_str(), "wb")) {
            std::fwrite(f.biome.data(), 1, f.biome.size(), o);
            std::fclose(o);
        }
        if (FILE* o = std::fopen((base + "rivers.txt").c_str(), "w")) {
            for (const cw::River& r : f.rivers) {
                for (const cw::RiverPoint& p : r.points) std::fprintf(o, "%.1f %.1f %.2f ", p.x, p.y, p.width);
                std::fprintf(o, "\n");
            }
            std::fclose(o);
        }
    }
    if (!std::getenv("LR_CORE_WORLD_SIZE")) {   // a measured size of one's own is not this budget's
        CHECK(f.n == 1024);
        CHECK(t.total < 12.0);
    }
}

// LR-364: a game world made from the core's: its map, relief and village come from the fields, and
// the village never stands in a lake's bowl (its flat would lie under the water)
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/relief.hpp"
#include "sim/world.hpp"
#include "sim/worldgen.hpp"

TEST(core_world_game_world_and_a_dry_village) {
    using namespace lr::sim;
    const std::string root = LR_SIM_SOURCE_DIR;
    static const Content content = Content::load(root + "/content/ai");
    Json cfg = loadJsonFile(root + "/content/sim/test_world.json");
    cfg["core_world"] = true;
    for (const std::uint64_t seed : {7ull, 11ull}) {
        World w = makeTestWorld(content, cfg, seed);
        const MapGrid& m = w.map();
        CHECK(m.coreFields != nullptr);
        if (!m.coreFields) continue;
        const cw::Fields& f = *m.coreFields;
        CHECK(m.relief.contains("core"));
        int water = 0;
        for (auto v : m.water) water += v;
        CHECK(water > 0 && water < int(m.water.size()) * 3 / 5);   // an island: about half of it the sea
        const Vec2 c = w.settlements().begin()->second.center;
        const double ground = relief(w) ? relief(w)->heightAt(c) : 0.0;
        for (double oy = -250; oy <= 250; oy += 25)
            for (double ox = -250; ox <= 250; ox += 25) {
                const int fi = std::clamp(int((c.x + ox) / f.cellM + 0.5), 0, f.n - 1);
                const int fj = std::clamp(int((c.y + oy) / f.cellM + 0.5), 0, f.n - 1);
                const std::size_t k = f.at(fi, fj);
                if (f.wet(k) && (f.lakeOf[k] >= 0 || f.water[k] <= 0.01f)) CHECK(f.water[k] < ground);
            }
    }
}

// LR-390: the land gives its evaporation back to the air (a lee is drier, not a desert), and meadows grow
// where they do in nature: on floodplains and just under the tree line, not only where the rain is short
TEST(core_world_lee_keeps_rain_and_meadows_grow_on_floodplains) {
    cw::Settings base = small(5);
    base.polewardTempC = 12.0;   // a north cold enough for a tree line on the hills
    cw::Settings recycled = base, meadows = base;
    recycled.rainRecycleM = 8000.0;
    recycled.recycleShare = 0.8;
    meadows.floodplainSediment = 0.3;
    meadows.subalpineMeadowC = 2.0;
    const cw::Fields a = cw::generate(base), b = cw::generate(recycled), c = cw::generate(meadows);
    auto low = [](const cw::Fields& f) {
        std::vector<float> r;
        for (std::size_t k = 0; k < f.height.size(); ++k)
            if (!f.wet(k)) r.push_back(f.rain[k]);
        std::sort(r.begin(), r.end());
        return r.empty() ? 0.f : r[r.size() / 20];
    };
    auto count = [](const cw::Fields& f) {
        std::size_t n = 0;
        for (const cw::Biome x : f.biome) n += x == cw::Biome::meadow;
        return n;
    };
    std::printf("  driest 5%% rain %.0f -> %.0f mm, meadow cells %zu -> %zu\n", low(a), low(b), count(a), count(c));
    CHECK(low(b) > low(a));
    CHECK(count(c) > count(a));
}
