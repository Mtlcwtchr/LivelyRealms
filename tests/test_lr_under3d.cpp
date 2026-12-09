// LR-311 (epic LR-305): the underground drawn (src/client2d/under3d), held by numbers: the faces between solid
// and empty, the cut along each column's own roof, daylight down a shaft fading round a corner, fire stopped by a
// wall, the box over the wire, the window's mesh and atlas, and the boxes the client asks for.
#include <cmath>
#include <string>

#include "framework.hpp"
#include "client2d/under3d.hpp"
#include "sim/underground.hpp"
#include "sim/worldgen.hpp"
#include "sim/world.hpp"

using namespace lr;
using namespace lr::under3d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Kit& kit() {
    static const Kit k = loadKit(sim::loadJsonFile(kRoot + "/content/sprites_2d/under3d.json"));
    return k;
}

// n^3 of limestone (id 1), air id 0; the surface far over it
VoxBox solidBox(int n, int surfZ = 1000) {
    VoxBox b;
    b.nx = b.ny = b.nz = n;
    b.names = {"air", "limestone", "water", "ladder"};
    b.solid = {0, 1, 0, 0};
    b.liquid = {0, 0, 1, 0};
    b.climb = {0, 0, 0, 1};
    b.mat.assign(std::size_t(n) * std::size_t(n) * std::size_t(n), 1);
    b.surf.assign(std::size_t(n) * std::size_t(n), surfZ);
    return b;
}
void dig(VoxBox& b, int x, int y, int z) { b.mat[b.index(x, y, z)] = 0; }

}   // namespace

TEST(lr_under3d_faces_between_solid_and_empty) {
    VoxBox b = solidBox(5);
    dig(b, 2, 2, 2);
    const Built m = meshOf(b, kit());
    // the hole's six walls, and the box's top cut (the rock goes on over it); its sides and bottom are not drawn
    CHECK_EQ(m.faces, std::size_t(6 + 25));
    CHECK_EQ(m.sectionFaces, std::size_t(25));
    // a margin is read, not drawn: the same hole in a box with a ring round it gives the same walls
    VoxBox r = solidBox(7);
    r.margin = 1;
    dig(r, 3, 3, 3);
    const Built mr = meshOf(r, kit());
    CHECK_EQ(mr.faces - mr.sectionFaces, std::size_t(6));
}

TEST(lr_under3d_cut_follows_each_roof) {
    VoxBox b = solidBox(12);
    for (int x = 3; x <= 6; ++x)
        for (int y = 3; y <= 6; ++y)
            for (int z = 2; z <= 4; ++z) dig(b, x, y, z);   // a chamber, its roof over z 4
    Cut c;
    c.on = true, c.maxZ = 8, c.restZ = 6, c.wallVox = 1;
    const std::vector<int> h = cutHeights(b, c);
    auto at = [&](int x, int y) { return h[std::size_t(y) * std::size_t(b.nx) + std::size_t(x)]; };
    CHECK_EQ(at(4, 4), 4);    // in the chamber: at its own roof
    CHECK_EQ(at(2, 4), 5);    // its wall: a voxel over the roof
    CHECK_EQ(at(10, 10), 6);  // far rock: the rest level
    // nothing over the cut is drawn: no face lies higher than the roof's top + 1 voxel
    const Built m = meshOf(b, kit(), c);
    double top = -1e9;
    for (const auto& p : m.model.meshes[0])
        for (std::size_t i = 1; i < p.pos.size(); i += 3) top = std::max(top, double(p.pos[i]));
    CHECK(top <= (6 + 1) * sim::kVoxM + 1e-6);
    // off: the whole box
    CHECK(cutHeights(b, Cut{})[0] == INT_MAX);
}

TEST(lr_under3d_daylight_down_a_shaft_and_round_a_corner) {
    VoxBox b = solidBox(12, 10);   // the surface at z 10: the box's top two layers are the sky's
    for (int z = 10; z < 12; ++z)
        for (int y = 0; y < 12; ++y)
            for (int x = 0; x < 12; ++x) dig(b, x, y, z);
    for (int z = 2; z < 10; ++z) dig(b, 5, 5, z);             // a shaft down to z 2
    for (int x = 6; x <= 10; ++x) dig(b, x, 5, 2);            // a tunnel east from its foot
    const Light l = lightOf(b, kit(), {});
    CHECK(l.sky[b.index(5, 5, 2)] > 0.99f);                     // straight under the sky
    const double d = kit().skyDecay;
    CHECK(std::abs(l.sky[b.index(6, 5, 2)] - float(d)) < 1e-5);   // a step round the corner
    CHECK(std::abs(l.sky[b.index(8, 5, 2)] - float(d * d * d)) < 1e-5);
    CHECK(l.sky[b.index(2, 2, 5)] == 0.f);                      // in the rock: none
    // a fire in the tunnel's end lights it, not the shaft past the reach, and not through the rock
    const Light f = lightOf(b, kit(), {{(10 + 0.5) * sim::kVoxM, (5 + 0.5) * sim::kVoxM, (2 + 0.5) * sim::kVoxM, 1.0}});
    CHECK(f.fire[b.index(10, 5, 2)] > 0.9f);
    CHECK(f.fire[b.index(9, 5, 2)] > f.fire[b.index(6, 5, 2)]);
    CHECK(f.fire[b.index(10, 6, 2)] == 0.f);   // rock
}

TEST(lr_under3d_box_over_the_wire) {
    VoxBox b = solidBox(6);
    b.x0 = -40, b.y0 = 17, b.z0 = -30, b.margin = 1;
    dig(b, -38, 19, -27);
    b.mat[b.index(-37, 19, -27)] = 2;
    VoxBox c;
    CHECK(fromJson(toJson(b), c));
    CHECK(c.mat == b.mat);
    CHECK_EQ(c.x0, -40);
    CHECK_EQ(c.margin, 1);
    CHECK(c.names == b.names);
    Json bad = toJson(b);
    bad["mat"] = Json::array({1, 3});
    CHECK(!fromJson(bad, c));
}

TEST(lr_under3d_window_mesh_and_atlas) {
    VoxBox b = solidBox(6);
    b.x0 = 100, b.y0 = 200, b.z0 = 10;
    for (int z = 12; z <= 13; ++z) dig(b, 102, 202, z);
    const Light l = lightOf(b, kit(), {});
    Cut c;
    c.on = true, c.maxZ = 13, c.restZ = 13;
    const build3d::House h = houseOf(b, kit(), l, c);
    const Built m = meshOf(b, kit(), c);
    CHECK_EQ(h.faces.size(), m.faces);
    const int tile = int(std::lround(sim::kVoxM * kit().ppm));
    CHECK(std::size_t(h.atlas.w) * std::size_t(h.atlas.h) >= h.faces.size() * std::size_t(tile * tile));
    CHECK_EQ(h.atlas.rgba.size(), std::size_t(h.atlas.w) * std::size_t(h.atlas.h) * 4);
    bool inUv = true, inBox = true;
    for (const auto& f : h.faces) {
        CHECK_EQ(f.tris.size(), std::size_t(6));
        for (const auto& v : f.tris) {
            inUv = inUv && v.u >= 0 && v.u <= 1 && v.v >= 0 && v.v <= 1;
            inBox = inBox && v.x >= 100 * sim::kVoxM - 1e-4 && v.x <= 106 * sim::kVoxM + 1e-4 && v.y >= 200 * sim::kVoxM - 1e-4 &&
                    v.z >= 10 * sim::kVoxM - 1e-4;
        }
    }
    CHECK(inUv);
    CHECK(inBox);
    std::size_t dropped = 0;
    const build3d::House few = houseOf(b, kit(), l, c, 1.0, 3, &dropped);
    CHECK_EQ(few.faces.size(), std::size_t(3));
    CHECK_EQ(dropped, m.faces - 3);
}

TEST(lr_under3d_boxes_the_client_asks_for) {
    static const sim::Content content = sim::Content::load(kRoot + "/content/ai");
    sim::World w = sim::makeTestWorld(content, sim::loadJsonFile(kRoot + "/content/sim/test_world.json"), 11);
    const sim::Vec2 c = w.settlements().begin()->second.center;
    const sim::Vec2 at{c.x + 40, c.y + 40};
    CHECK(underJson(w, at.x - 10, at.y - 10, at.x + 10, at.y + 10)["boxes"].empty());   // nothing dug: nothing sent
    const sim::VoxPos lo = sim::voxelOf(at, sim::underSurfaceZ(w, at) - 4.0);
    sim::digBox(w, lo, {lo.x + 5, lo.y + 5, lo.z + 3});
    const Json j = underJson(w, at.x - 10, at.y - 10, at.x + 10, at.y + 10);
    CHECK(!j["boxes"].empty());
    CHECK_EQ(j["v"].get<std::uint64_t>(), w.underground().version);
    int open = 0;
    for (const auto& bj : j["boxes"]) {
        VoxBox b;
        CHECK(fromJson(bj, b));
        CHECK_EQ(b.margin, 1);
        for (int z = lo.z; z <= lo.z + 3; ++z)
            if (b.core(lo.x + 1, lo.y + 1, z) && !b.isSolid(lo.x + 1, lo.y + 1, z)) ++open;
    }
    CHECK_EQ(open, 4);   // the dug column, in the box that holds it
    // and drawn: a picture with something on it
    VoxBox b;
    CHECK(fromJson(j["boxes"][0], b));
    Cut cut;
    cut.on = true, cut.maxZ = lo.z + 3, cut.restZ = lo.z + 3;
    const Picture p = render(b, kit(), lightOf(b, kit(), {}), cut);
    CHECK(p.w > 0 && p.h > 0 && p.faces > 0);
}
