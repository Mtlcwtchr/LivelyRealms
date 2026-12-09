// LR-306 (epic LR-305): the world under the heightmap (src/sim/underground): the rules of
// content/world/underground.json hang together, the geology of a column lies in its layers
// and is the same for the same seed, digging empties voxels and says what came out, an
// untouched world saves nothing new, a dug one comes back whole from its save.
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/underground.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& underContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World underWorld(std::uint64_t seed = 11) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    return makeTestWorld(underContent(), cfg, seed);
}

Vec2 home(const World& w) { return w.settlements().begin()->second.center; }

} // namespace

TEST(lr_under_rules_hang_together) {
    World w = underWorld();
    const UnderConfig& c = underConfig(w);
    CHECK(c.materials.size() > 10);
    CHECK_EQ(c.idOf("air"), 0);
    CHECK(c.idOf("soil") > 0);
    CHECK(c.voxelM == kVoxM);
    CHECK_EQ(c.chunk, kVoxChunk);
    for (const auto& [biome, st] : c.strata) {
        CHECK(c.idOf(st.loose) > 0);
        CHECK(c.idOf(st.bedrock) > 0);
    }
    for (const auto& [belt, b] : c.belts) CHECK(c.idOf(b.bedrock) > 0);
    for (const UnderVein& v : c.veins) {
        CHECK(c.idOf(v.material) > 0);
        for (const std::string& h : v.host) CHECK(c.idOf(h) > 0);
        CHECK(v.depthFrom < v.depthTo);
    }
    for (const UnderMaterial& m : c.materials)
        if (m.solid) CHECK(m.spanM > 0.0 && m.hard >= 1);
}

TEST(lr_under_column_lies_in_layers) {
    World w = underWorld();
    const UnderConfig& c = underConfig(w);
    Vec2 p = home(w);
    UnderColumn col = underColumn(w, p);
    CHECK(col.surfaceZ >= col.soilEndZ && col.soilEndZ >= col.looseEndZ);
    VoxPos sky = voxelOf(p, col.surfaceZ + 1.0);
    CHECK_EQ(baseVoxel(w, sky), 0);
    if (col.surfaceZ - col.soilEndZ > kVoxM) CHECK_EQ(baseVoxel(w, voxelOf(p, col.surfaceZ - 0.3)), col.soil);
    // deep down: the bedrock or a vein hosted by it
    int deep = baseVoxel(w, voxelOf(p, col.looseEndZ - 40.0));
    CHECK(deep > 0);
    CHECK(c.mat(deep).solid);
    // the same seed, the same rock
    World w2 = underWorld();
    for (int dx = -20; dx <= 20; dx += 5)
        for (int dz = 1; dz <= 60; dz += 7) {
            VoxPos v = voxelOf({p.x + dx, p.y - dx}, col.surfaceZ - dz);
            CHECK_EQ(baseVoxel(w, v), baseVoxel(w2, v));
        }
}

TEST(lr_under_veins_show_in_the_rock) {
    World w = underWorld();
    const UnderConfig& c = underConfig(w);
    Vec2 p = home(w);
    std::set<int> seen;
    for (int ix = 0; ix < 48; ++ix)
        for (int iy = 0; iy < 48; ++iy) {
            Vec2 q{p.x + ix * 1.5, p.y + iy * 1.5};
            UnderColumn col = underColumn(w, q);
            for (double d = 8.0; d <= 40.0; d += 4.0) seen.insert(baseVoxel(w, voxelOf(q, col.surfaceZ - d)));
        }
    int bedrock = underColumn(w, p).bedrock;
    bool vein = false;
    for (int m : seen)
        if (m != bedrock && m != 0 && c.mat(m).solid) vein = true;
    CHECK(vein);
}

TEST(lr_under_untouched_world_saves_nothing) {
    World w = underWorld();
    CHECK(w.underground().empty());
    Json j = w.toJson();
    CHECK(!j.contains("underground"));
    // reading does not make chunks
    (void)voxelMat(w, voxelOf(home(w), -10.0));
    CHECK(w.underground().empty());
}

TEST(lr_under_dig_yields_and_comes_back_from_the_save) {
    World w = underWorld();
    const UnderConfig& c = underConfig(w);
    Vec2 p = home(w);
    double top = underSurfaceZ(w, p);
    VoxPos lo = voxelOf(p, top - 10.0);
    VoxPos hi{lo.x + 3, lo.y + 3, lo.z + 3};
    std::map<int, int> base;
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) ++base[baseVoxel(w, {x, y, z})];
    std::uint64_t v0 = w.underground().version;
    std::map<int, int> dug = digBox(w, lo, hi);
    CHECK(w.underground().version > v0);
    CHECK(dug == base);
    int total = 0;
    for (const auto& [m, n] : dug) total += n;
    CHECK_EQ(total, 64);
    CHECK_EQ(voxelMat(w, lo), 0);
    CHECK(!voxelSolid(w, hi));
    VoxPos beside{hi.x + 1, hi.y, hi.z};
    CHECK_EQ(voxelMat(w, beside), baseVoxel(w, beside));
    // 64 voxels = 8 m3 of rock: some stone at least
    std::map<std::string, int> got = underYields(w, dug);
    CHECK(!got.empty());
    // wall a voxel back up
    CHECK_EQ(fillBox(w, lo, lo, c.idOf("masonry")), 1);
    CHECK_EQ(voxelMat(w, lo), c.idOf("masonry"));

    Json j = w.toJson();
    CHECK(j.contains("underground"));
    World back = underWorld();
    back.loadJson(j);
    CHECK_EQ(back.underground().chunks.size(), w.underground().chunks.size());
    CHECK_EQ(voxelMat(back, lo), c.idOf("masonry"));
    CHECK_EQ(voxelMat(back, hi), 0);
    CHECK_EQ(voxelMat(back, beside), voxelMat(w, beside));
    CHECK_EQ(back.stateHash(), w.stateHash());
}

TEST(lr_under_chunks_cross_negative_coordinates) {
    World w = underWorld();
    VoxPos a{-1, -1, -1}, b{0, 0, 0}, c{-17, 15, -33};
    setVoxel(w, a, 0);
    setVoxel(w, c, 0);
    CHECK_EQ(voxelMat(w, a), 0);
    CHECK_EQ(voxelMat(w, c), 0);
    CHECK_EQ(voxelMat(w, b), baseVoxel(w, b));
    CHECK(voxChunkKey(-1, -1, -1) != voxChunkKey(0, 0, 0));
    CHECK_EQ(w.underground().chunks.size(), 2u);
}
