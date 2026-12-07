// LR-242: procedural 3D houses (src/client2d/build3d): the mock-up's generator ported to C++. Checked by
// numbers, no pictures: the shape closes (every footprint cell under a roof), openings stay inside their
// walls, nothing hangs under the foundation, the atlas holds every face, the result is the same for the
// same seed, the edits (LR-243's API) change what they name.
#include <chrono>
#include <cmath>
#include <fstream>
#include <set>
#include <string>

#include "client2d/build3d.hpp"
#include "framework.hpp"

namespace b3 = lr::build3d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const b3::Config& cfg() {
    static const b3::Config c = [] {
        std::ifstream f(kRoot + "/content/sprites_2d/build3d.json");
        return b3::loadConfig(nlohmann::json::parse(f));
    }();
    return c;
}

// a rectangle of cells x0..x1-1, y0..y1-1
std::vector<std::pair<int, int>> rectCells(int x0, int y0, int x1, int y1) {
    std::vector<std::pair<int, int>> c;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) c.push_back({x, y});
    return c;
}
// the outline of the cells as 1 m edges (the sim's walls), a door at (doorX, y1) on the south side
std::vector<b3::EdgeIn> outline(const std::vector<std::pair<int, int>>& cells, int doorX, int doorY) {
    const std::set<std::pair<int, int>> in(cells.begin(), cells.end());
    std::vector<b3::EdgeIn> e;
    for (const auto& [x, y] : cells) {
        if (!in.count({x, y - 1})) e.push_back({double(x), double(y), 1, true, 0, "log"});
        if (!in.count({x, y + 1})) e.push_back({double(x), double(y + 1), 1, true, (x == doorX && y + 1 == doorY) ? 1 : 0, "log"});
        if (!in.count({x - 1, y})) e.push_back({double(x), double(y), 1, false, 0, "log"});
        if (!in.count({x + 1, y})) e.push_back({double(x + 1), double(y), 1, false, 0, "log"});
    }
    return e;
}
b3::Plan planOf(const std::vector<std::pair<int, int>>& cells, int doorX, int doorY, const std::string& style, std::uint32_t seed) {
    b3::Plan p;
    p.style = style, p.seed = seed, p.base = 2.0;
    p.walls = b3::wallsFromEdges(outline(cells, doorX, doorY), cells);
    p.blocks = b3::blocksFromCells(cells);
    return p;
}
std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += x + "; ";
    return s;
}

}   // namespace

TEST(lr_build3d_noise_matches_the_mockup) {
    // the prototype's JS (node): hash2(1,2,3), hash2(-7,99,123456), vnoise(3.3,-1.7,42)
    CHECK(std::abs(b3::hash2(1, 2, 3) - 0.293124758871) < 1e-9);
    CHECK(std::abs(b3::hash2(-7, 99, 123456) - 0.960621560458) < 1e-9);
    CHECK(std::abs(b3::vnoise(3.3, -1.7, 42) - 0.484818081177) < 1e-9);
}

TEST(lr_build3d_styles_cover_every_belt) {
    // every build set of the 2D client (build_mats.json sets) has its way of building
    std::ifstream f(kRoot + "/content/sprites_2d/build_mats.json");
    const auto bm = nlohmann::json::parse(f);
    for (const auto& [set, v] : bm["sets"].items()) CHECK(cfg().styles.count(set) == 1);
    CHECK(cfg().styles.count("default") == 1);
    for (const auto& [id, s] : cfg().styles) {
        CHECK(cfg().wallCol.count(s.wall) == 1);
        CHECK(cfg().roofCol.count(s.roof) == 1);
        for (const auto& [m, paint] : s.materials) CHECK(cfg().wallCol.count(paint) == 1);
    }
}

TEST(lr_build3d_cells_become_few_rectangles) {
    // an L: 8x5 and a 3x3 wing south of it
    auto cells = rectCells(0, 0, 8, 5);
    for (const auto& c : rectCells(5, 5, 8, 8)) cells.push_back(c);
    const auto blocks = b3::blocksFromCells(cells);
    CHECK_EQ(blocks.size(), std::size_t(2));
    double area = 0;
    for (const auto& b : blocks) area += (b.x1 - b.x0) * (b.y1 - b.y0);
    CHECK(std::abs(area - double(cells.size())) < 1e-9);
    CHECK(std::abs((blocks[0].x1 - blocks[0].x0) * (blocks[0].y1 - blocks[0].y0) - 40) < 1e-9);   // the largest first
}

TEST(lr_build3d_edges_merge_into_walls_with_the_outside_known) {
    const auto cells = rectCells(0, 0, 6, 4);
    const auto walls = b3::wallsFromEdges(outline(cells, 2, 4), cells);
    CHECK_EQ(walls.size(), std::size_t(4));
    int doors = 0;
    for (const auto& w : walls) {
        const double L = std::hypot(w.bx - w.ax, w.by - w.ay);
        // the right-hand normal points out of the house on its outer side
        const double nx = -(w.by - w.ay) / L, ny = (w.bx - w.ax) / L;
        const double mx = (w.ax + w.bx) / 2 + nx * w.outer * 0.5, my = (w.ay + w.by) / 2 + ny * w.outer * 0.5;
        CHECK(w.outer == 1 || w.outer == -1);
        CHECK(!(mx > 0 && mx < 6 && my > 0 && my < 4));   // that point is outside
        for (const auto& o : w.openings)
            if (o.kind == 0) {
                ++doors;
                CHECK(std::abs(w.ay - 4) < 1e-9);
                CHECK(std::abs(w.ax + o.u - 2.5) < 1e-9);   // the door piece's middle
            }
    }
    CHECK_EQ(doors, 1);
}

TEST(lr_build3d_every_belt_builds_a_closed_house) {
    for (const auto& [id, st] : cfg().styles)
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            const auto cells = rectCells(10, 20, 17, 25);
            const b3::Plan p = planOf(cells, 12, 25, id, seed);
            const auto t0 = std::chrono::steady_clock::now();
            const b3::House h = b3::generate(p, cfg());
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            const auto bad = b3::validate(p, h, cfg());
            if (!bad.empty()) ::testing::fail(__FILE__, __LINE__, id + ": " + joined(bad));
            CHECK(h.triangles() > 20 && h.triangles() < 20000);
            CHECK(h.atlas.w <= 4096 && h.atlas.h <= 4096);
            CHECK(ms < 2000.0);
            // the house stands where its plan is (with the eaves' overhang)
            CHECK(h.x0 > 10 - 2.0 && h.x1 < 17 + 2.0 && h.y0 > 20 - 2.0 && h.y1 < 25 + 2.0);
            CHECK(h.zTop > p.base + st.wallH);
        }
}

TEST(lr_build3d_an_L_house_closes_its_valley) {
    auto cells = rectCells(0, 0, 8, 5);
    for (const auto& c : rectCells(5, 5, 8, 9)) cells.push_back(c);
    for (const char* st : {"hellenic", "forest", "nilotic"}) {
        const b3::Plan p = planOf(cells, 6, 9, st, 7);
        const b3::House h = b3::generate(p, cfg());
        const auto bad = b3::validate(p, h, cfg());
        if (!bad.empty()) ::testing::fail(__FILE__, __LINE__, std::string(st) + ": " + joined(bad));
        // the wing's end against the main block runs into its roof: no gable there (y = 5)
        for (const auto& f : h.faces)
            if (f.part == b3::Part::Gable && f.block == 1)
                for (const auto& v : f.tris) CHECK(v.y > 6.0);
    }
}

TEST(lr_build3d_the_same_seed_gives_the_same_house) {
    const auto cells = rectCells(0, 0, 7, 5);
    const b3::Plan p = planOf(cells, 3, 5, "hellenic", 42);
    const b3::House a = b3::generate(p, cfg()), b = b3::generate(p, cfg());
    CHECK(a.atlas.rgba == b.atlas.rgba);
    CHECK_EQ(a.triangles(), b.triangles());
    const b3::House c = b3::generate(planOf(cells, 3, 5, "hellenic", 43), cfg());
    CHECK(a.atlas.rgba != c.atlas.rgba);
}

TEST(lr_build3d_an_open_house_has_low_walls_and_no_roof) {
    const auto cells = rectCells(0, 0, 6, 5);
    b3::Plan p = planOf(cells, 2, 5, "norse", 3);
    p.open = true;
    const b3::House h = b3::generate(p, cfg());
    CHECK(b3::validate(p, h, cfg()).empty());
    for (const auto& f : h.faces) {
        CHECK(f.part != b3::Part::Roof && f.part != b3::Part::Gable && f.part != b3::Part::Chimney);
        for (const auto& v : f.tris) CHECK(v.z <= p.base + cfg().openWallM + 0.01);
    }
    CHECK(!h.smoke);
}

TEST(lr_build3d_auto_windows_stay_on_their_walls) {
    for (int w = 3; w <= 14; ++w) {
        const auto cells = rectCells(0, 0, w, 4);
        const b3::Plan p = b3::resolve(planOf(cells, w / 2, 4, "hellenic", std::uint32_t(w)), cfg());
        int windows = 0;
        for (const auto& wall : p.walls) {
            const double L = std::hypot(wall.bx - wall.ax, wall.by - wall.ay);
            for (const auto& o : wall.openings) {
                CHECK(o.u - o.w / 2 >= -1e-9 && o.u + o.w / 2 <= L + 1e-9);
                windows += o.kind == 1;
                for (const auto& q : wall.openings)   // no two openings overlap
                    if (&q != &o && std::abs(q.v - o.v) < 0.5) CHECK(std::abs(q.u - o.u) >= (o.w + q.w) / 2 - 1e-9);
            }
        }
        if (w >= 6) CHECK(windows >= 2);
    }
}

TEST(lr_build3d_edits_change_what_they_name) {
    const auto cells = rectCells(0, 0, 8, 5);
    b3::Plan p = planOf(cells, 3, 5, "hellenic", 9);
    const b3::Plan r = b3::resolve(p, cfg());
    // the north wall (y = 0): its first auto window off, a door on, the wall to stone, the roof to a hip
    std::size_t north = 0;
    for (std::size_t i = 0; i < r.walls.size(); ++i)
        if (std::abs(r.walls[i].ay) < 1e-9 && std::abs(r.walls[i].by) < 1e-9) north = i;
    const auto& nw = r.walls[north];
    CHECK(!nw.openings.empty());
    const std::uint64_t key = b3::wallKey(nw);
    b3::Edit del;
    del.op = b3::Edit::Op::RemoveOpening, del.wall = key, del.opening = nw.openings[0];
    b3::Edit add;
    add.op = b3::Edit::Op::AddOpening, add.wall = key, add.opening = {0, 6.5, 0, 0.95, 1.95, true};
    b3::Edit mat;
    mat.op = b3::Edit::Op::WallMaterial, mat.wall = key, mat.value = "stone";
    b3::Edit roof;
    roof.op = b3::Edit::Op::RoofShape, roof.block = 0, roof.value = "hip";
    p.edits = {del, add, mat, roof};
    const b3::Plan e = b3::resolve(p, cfg());
    const b3::Wall* ew = nullptr;
    for (const auto& w : e.walls)
        if (b3::wallKey(w) == key) ew = &w;
    CHECK(ew != nullptr);
    CHECK_EQ(ew->openings.size(), nw.openings.size());   // one off, one on
    bool door = false;
    for (const auto& o : ew->openings) door = door || (o.kind == 0 && std::abs(o.u - 6.5) < 1e-9);
    CHECK(door);
    CHECK(ew->material == "stone");
    CHECK(e.blocks[0].shape == "hip");
    const b3::House h = b3::generate(p, cfg());
    int roofFaces = 0;
    for (const auto& f : h.faces) roofFaces += f.part == b3::Part::Roof;
    CHECK_EQ(roofFaces, 4);   // a hip roof over one block
    CHECK(b3::validate(p, h, cfg()).empty());
}

TEST(lr_build3d_a_click_finds_the_wall_and_its_place) {
    const auto cells = rectCells(0, 0, 8, 5);
    const b3::Plan p = planOf(cells, 3, 5, "forest", 2);
    // on the south wall's outer face, 2.5 m from its west end, 1.2 m up
    const b3::Pick k = b3::pickWall(p, cfg(), 2.5, 5.0 + cfg().thick / 2, p.base + 1.2);
    CHECK(k.hit);
    const auto& w = p.walls[std::size_t(k.wall)];
    CHECK(std::abs(w.ay - 5) < 1e-9 && std::abs(w.by - 5) < 1e-9);
    CHECK(std::abs(w.ax + k.u - 2.5) < 1e-9);
    CHECK(std::abs(k.v - 1.2) < 1e-9);
    CHECK(!b3::pickWall(p, cfg(), 4, 2.5, p.base + 1).hit);   // the middle of the room is no wall
}

TEST(lr_build3d_a_porch_gets_posts) {
    // a 6x6 roof with walls round only its northern 6x4: the southern two rows are a porch
    const auto cells = rectCells(0, 0, 6, 6);
    const auto room = rectCells(0, 0, 6, 4);
    b3::Plan p;
    p.style = "hellenic", p.seed = 5;
    p.walls = b3::wallsFromEdges(outline(room, 2, 4), room);   // the outside known by the rooms
    p.blocks = b3::blocksFromCells(cells);
    const b3::House h = b3::generate(p, cfg());
    CHECK(b3::validate(p, h, cfg()).empty());
    std::set<std::pair<long, long>> posts;
    for (const auto& f : h.faces)
        if (f.part == b3::Part::Post) posts.insert({std::lround(f.tris[0].x), std::lround(f.tris[0].y)});
    CHECK(posts.size() >= 2);   // at least the porch's two outer corners
    for (const auto& f : h.faces)
        if (f.part == b3::Part::Post)
            for (const auto& v : f.tris) CHECK(v.y > 4.0);   // none under the walled room
}
