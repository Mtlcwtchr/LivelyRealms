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
    cw::Timings t;
    const cw::Fields f = cw::generate(s, &t);
    std::printf("core world 1024: total %.2f s (tectonics %.2f, erosion %.2f, climate %.2f, hydrology %.2f, biomes %.2f), "
                "%zu rivers, %zu lakes\n",
                t.total, t.tectonics, t.erosion, t.climate, t.hydrology, t.biomes, f.rivers.size(), f.lakes.size());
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
    CHECK(f.n == 1024);
    CHECK(t.total < 12.0);
}
