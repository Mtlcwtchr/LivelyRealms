// LR-156: the terrain generator the sim makes its relief with (src/sim/terrain_gen):
// geology raises uplifted ground, droplets keep it finite.

#include "framework.hpp"

#include "sim/terrain_gen.hpp"

#include <cmath>

using namespace lr::sim;
namespace gen = lr::sim::terrain_gen;

TEST(sim_terrain_gen_geology_raises_uplifted_ground_and_drains_it) {
    gen::Grid g = gen::Grid::make(64, 64, 50.f, 10.f);
    std::vector<float> uplift(g.heights.size(), 0.f);
    for (int j = 16; j < 48; ++j)
        for (int i = 16; i < 48; ++i) uplift[g.index(i, j)] = 1.f;
    gen::GeologySettings s;
    s.iterations = 20;
    s.maxHeight = 800;
    gen::geology(g, uplift, s, 0.f);
    float top = 0;
    for (const float h : g.heights) top = std::max(top, h);
    CHECK(std::fabs(top - 800.f) < 1.f);
    CHECK(g.at(32, 32) > g.at(4, 4) + 200.f);
}

TEST(sim_terrain_gen_droplets_keep_the_ground_finite_and_cut_into_slopes) {
    gen::Grid g = gen::Grid::make(96, 96, 10.f);
    for (int j = 0; j < 96; ++j)
        for (int i = 0; i < 96; ++i) g.at(i, j) = float(i) * 5.f + std::sin(float(j) * 0.3f) * 3.f;
    const auto before = g.heights;
    gen::WaterSettings w;
    gen::water(g, w, 7, {});
    double changed = 0;
    bool finite = true;
    for (std::size_t k = 0; k < g.heights.size(); ++k) {
        finite = finite && std::isfinite(g.heights[k]);
        changed += std::fabs(g.heights[k] - before[k]);
    }
    CHECK(finite);
    CHECK(changed > 1.0);
}

