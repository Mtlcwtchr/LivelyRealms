// LR-311: a look at the underground as the game draws it (src/client2d/under3d), without the window. Digs a few
// places in a test world with the sim's own voxel tools - a mine (a stepped way down, a ladder shaft, a timbered
// gallery along an ore vein, torches), a natural cave (chambers on a winding passage, a hole in the roof the day
// comes through, a pool, stalagmites), a crypt (a stair, a masonry vault with niches, a torch) and a cellar - and
// writes each as a picture: from outside (the ground with its openings) and cut open at the roof.
//
//   lr_under_probe <out dir>     -> <scene>_<view>.ppm (the probe script turns them into PNG)
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

#include "client2d/under3d.hpp"
#include "sim/under_nav.hpp"
#include "sim/underground.hpp"
#include "sim/worldgen.hpp"
#include "sim/world.hpp"

using namespace lr;
using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

void writePpm(const std::string& path, const under3d::Picture& p, std::uint32_t bg) {
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << p.w << " " << p.h << "\n255\n";
    for (std::uint32_t c : p.px) {
        if (!(c >> 24)) c = bg;
        const char rgb[3] = {char((c >> 16) & 255), char((c >> 8) & 255), char(c & 255)};
        f.write(rgb, 3);
    }
}

int id(const World& w, const char* m) { return underConfig(w).idOf(m); }

void set(World& w, VoxPos v, int m) { setVoxel(w, v, m); }
void carveBall(World& w, double cx, double cy, double cz, double r, std::uint32_t seed) {
    const int R = int(std::ceil(r / kVoxM)) + 1;
    const VoxPos c = voxelOf({cx, cy}, cz);
    for (int dz = -R; dz <= R; ++dz)
        for (int dy = -R; dy <= R; ++dy)
            for (int dx = -R; dx <= R; ++dx) {
                const VoxPos v{c.x + dx, c.y + dy, c.z + dz};
                const double px = voxelCentreXY(v).x - cx, py = voxelCentreXY(v).y - cy, pz = voxelCentreZ(v) - cz;
                // a lumpy ball: the radius wobbles with the direction, floors flatter than roofs
                const double a = std::atan2(py, px), e = std::atan2(pz, std::hypot(px, py));
                const double wob = 1.0 + 0.18 * std::sin(a * 3 + seed) * std::cos(e * 2 + seed * 0.7) + 0.1 * std::sin(a * 7 + seed * 1.3);
                const double squash = pz < 0 ? 1.6 : 1.0;
                if (std::hypot(px, py, pz * squash) <= r * wob && voxelSolid(w, v)) set(w, v, 0);
            }
}

struct Scene {
    std::string name;
    VoxPos lo, hi;
    int cutZ = 0;
    std::vector<under3d::Fire> fires;   // world metres
};

// a mine: stepped way down, a gallery along x timbered every 2 m along a copper vein, a ladder shaft at its end
Scene mine(World& w, Vec2 at) {
    Scene s{"mine"};
    const VoxPos o = voxelOf(at, 0.0);
    const int fz0 = surfaceVoxZ(w, o.x, o.y) - 1;
    const int steps = 10;
    for (int i = 0; i < steps; ++i) digBox(w, {o.x + i, o.y, fz0 - i}, {o.x + i, o.y + 2, fz0 + 2});
    const int gz = fz0 - steps;   // the gallery's floor
    const int gx0 = o.x + steps, gx1 = o.x + steps + 23;
    digBox(w, {gx0, o.y, gz}, {gx1, o.y + 2, gz + 4});
    // the vein in its north wall
    for (int x = gx0 + 4; x <= gx1 - 2; ++x)
        for (int z = gz; z <= gz + 5; ++z)
            if ((x * 7 + z * 3) % 5 < 3) set(w, {x, o.y - 1, z}, id(w, "copper_ore"));
    // timber frames: posts at both walls, a cap over
    const int timber = id(w, "timber");
    for (int x = gx0 + 2; x <= gx1; x += 4) {
        fillBox(w, {x, o.y, gz}, {x, o.y, gz + 3}, timber);
        fillBox(w, {x, o.y + 2, gz}, {x, o.y + 2, gz + 3}, timber);
        fillBox(w, {x, o.y, gz + 4}, {x, o.y + 2, gz + 4}, timber);
    }
    // the shaft up at the end, with a ladder
    const int sx = gx1 - 1, sy = o.y + 1;
    const int ssz = surfaceVoxZ(w, sx, sy);
    digBox(w, {sx - 1, sy - 1, gz + 5}, {sx, sy, ssz + 1});
    fillBox(w, {sx, sy, gz}, {sx, sy, ssz - 1}, id(w, "ladder"));
    // the spoil heap by the mouth is the relief's business; torches along the gallery
    for (int x = gx0 + 4; x <= gx1 - 4; x += 8) s.fires.push_back({(x + 0.5) * kVoxM, (o.y + 0.6) * kVoxM, (gz + 3.5) * kVoxM, 1.0});
    s.lo = {o.x - 4, o.y - 6, gz - 1};
    s.hi = {gx1 + 4, o.y + 8, fz0 + 6};
    s.cutZ = gz + 3;   // under the frames' caps
    return s;
}

// a natural cave: a winding passage from a slope, chambers, a hole in the roof, a pool, stalagmites
Scene cave(World& w, Vec2 at) {
    Scene s{"cave"};
    const double top = underSurfaceZ(w, at);
    double x = at.x, y = at.y, z = top - 1.0;
    double dir = 0.3;
    std::uint32_t seed = 7;
    // the passage: 30 m winding east and down
    for (int i = 0; i < 60; ++i) {
        const double r = 1.1 + 0.4 * std::sin(i * 0.37);
        carveBall(w, x, y, z, r, seed + std::uint32_t(i));
        dir += 0.25 * std::sin(i * 0.61);
        x += 0.5 * std::cos(dir), y += 0.5 * std::sin(dir);
        z -= i < 20 ? 0.25 : 0.04;
    }
    const double hx = x, hy = y, hz = z;
    // the great chamber at the end and a side one
    carveBall(w, hx + 2.5, hy, hz + 0.5, 4.0, 3);
    carveBall(w, hx - 2.0, hy + 4.5, hz, 2.6, 5);
    // a hole in the great chamber's roof up to the sky
    const double holeTop = underSurfaceZ(w, {hx + 3.0, hy - 0.5});
    for (double zz = hz + 3.0; zz <= holeTop + 0.5; zz += 0.4) carveBall(w, hx + 3.0, hy - 0.5, zz, 0.8, 11);
    // the pool: the chamber's lowest floor under water
    const VoxPos c = voxelOf({hx + 2.5, hy}, hz + 0.5);
    int floorZ = c.z;
    while (!voxelSolid(w, {c.x, c.y, floorZ - 1})) --floorZ;
    for (int dy = -6; dy <= 6; ++dy)
        for (int dx = -6; dx <= 6; ++dx)
            for (int zz = floorZ; zz <= floorZ; ++zz) {
                const VoxPos v{c.x + dx, c.y + dy, zz};
                if (!voxelSolid(w, v) && voxelSolid(w, {v.x, v.y, v.z - 1}) && std::hypot(dx, dy) < 5) set(w, v, id(w, "water"));
            }
    // stalagmites where the floor is dry
    const int lime = id(w, "limestone");
    for (int k = 0; k < 9; ++k) {
        const VoxPos p{c.x - 7 + k * 2, c.y + 5 - (k % 3) * 4, floorZ + 1};
        VoxPos f = p;
        while (f.z > floorZ - 6 && !voxelSolid(w, {f.x, f.y, f.z - 1})) --f.z;
        if (voxelSolid(w, f) || voxelMat(w, f) == id(w, "water")) continue;
        const int h = 1 + k % 3;
        for (int i = 0; i < h; ++i) set(w, {f.x, f.y, f.z + i}, lime);
    }
    s.fires.push_back({hx - 2.0, hy + 4.5, hz, 0.9});   // someone's fire in the side chamber
    const VoxPos a = voxelOf(at, top);
    s.lo = {std::min(a.x, c.x - 14) - 2, std::min(a.y, c.y - 14) - 2, floorZ - 1};
    s.hi = {std::max(a.x, c.x + 14) + 2, std::max(a.y, c.y + 14) + 2, voxelOf(at, top).z + 3};
    s.cutZ = floorZ + 5;
    return s;
}

// a crypt: a straight stair down, a masonry vault with niches either side, a torch at its end
Scene crypt(World& w, Vec2 at) {
    Scene s{"crypt"};
    const VoxPos o = voxelOf(at, 0.0);
    const int fz0 = surfaceVoxZ(w, o.x, o.y) - 1;
    const int steps = 8, masonry = id(w, "masonry");
    for (int i = 0; i < steps; ++i) digBox(w, {o.x, o.y + i, fz0 - i}, {o.x + 2, o.y + i, fz0 + 2});
    const int gz = fz0 - steps;
    const int y0 = o.y + steps, y1 = o.y + steps + 19;
    // the vault: dig wide, then lay the walls and the vault in stone
    digBox(w, {o.x - 3, y0, gz - 1}, {o.x + 5, y1 + 1, gz + 6});
    fillBox(w, {o.x - 3, y0, gz - 1}, {o.x + 5, y1 + 1, gz - 1}, masonry);    // the floor
    fillBox(w, {o.x - 3, y0, gz}, {o.x - 1, y1 + 1, gz + 5}, masonry);        // the west wall
    fillBox(w, {o.x + 3, y0, gz}, {o.x + 5, y1 + 1, gz + 5}, masonry);        // the east wall
    fillBox(w, {o.x - 3, y1 + 1, gz}, {o.x + 5, y1 + 1, gz + 5}, masonry);    // the end wall
    fillBox(w, {o.x - 3, y0, gz + 5}, {o.x + 5, y1 + 1, gz + 6}, masonry);    // the vault
    fillBox(w, {o.x - 1, y0, gz + 4}, {o.x - 1, y1, gz + 4}, masonry);        // the springing
    fillBox(w, {o.x + 3, y0, gz + 4}, {o.x + 3, y1, gz + 4}, masonry);
    // niches in the walls for the dead, every 2 m
    for (int y = y0 + 2; y <= y1 - 1; y += 4) {
        digBox(w, {o.x - 2, y, gz + 1}, {o.x - 1, y + 1, gz + 2});
        digBox(w, {o.x + 3, y, gz + 1}, {o.x + 4, y + 1, gz + 2});
    }
    s.fires.push_back({(o.x + 1.5) * kVoxM, (y1 - 0.5) * kVoxM, (gz + 3.5) * kVoxM, 1.0});
    s.lo = {o.x - 8, o.y - 4, gz - 2};
    s.hi = {o.x + 10, y1 + 5, fz0 + 6};
    s.cutZ = gz + 3;
    return s;
}

// a cellar: a ladder hatch down to a room 3 x 4 m, timber posts
Scene cellar(World& w, Vec2 at) {
    Scene s{"cellar"};
    const VoxPos o = voxelOf(at, 0.0);
    const int sz = surfaceVoxZ(w, o.x, o.y);
    const int fz = sz - 6;
    digBox(w, {o.x, o.y, fz}, {o.x + 5, o.y + 7, fz + 3});
    digBox(w, {o.x + 1, o.y, fz + 4}, {o.x + 1, o.y, sz + 1});
    fillBox(w, {o.x + 1, o.y, fz}, {o.x + 1, o.y, sz - 1}, id(w, "ladder"));
    fillBox(w, {o.x + 3, o.y + 4, fz}, {o.x + 3, o.y + 4, fz + 3}, id(w, "timber"));
    s.fires.push_back({(o.x + 4.5) * kVoxM, (o.y + 1.5) * kVoxM, (fz + 2.5) * kVoxM, 0.8});   // a lamp
    s.lo = {o.x - 5, o.y - 5, fz - 1};
    s.hi = {o.x + 10, o.y + 12, sz + 4};
    s.cutZ = fz + 3;
    return s;
}

}   // namespace

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const Content content = Content::load(kRoot + "/content/ai");
    const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(content, cfg, 11);
    const under3d::Kit kit = under3d::loadKit(loadJsonFile(kRoot + "/content/sprites_2d/under3d.json"));
    const Vec2 c = w.settlements().begin()->second.center;
    std::vector<Scene> scenes = {mine(w, {c.x + 60, c.y + 60}), cave(w, {c.x - 80, c.y + 70}), crypt(w, {c.x + 70, c.y - 80}),
                                 cellar(w, {c.x - 70, c.y - 70})};
    for (const Scene& s : scenes) {
        const under3d::VoxBox b = under3d::snapshot(w, s.lo, s.hi);
        const under3d::Light l = under3d::lightOf(b, kit, s.fires);
        for (int view = 0; view < 2; ++view) {
            under3d::Cut cut;
            cut.on = view == 1, cut.restZ = s.cutZ;
            const under3d::Picture p = under3d::render(b, kit, l, cut, 1.0);
            const std::string file = out + "/" + s.name + (view == 0 ? "_outside" : "_inside") + ".ppm";
            writePpm(file, p, 0xff101014u);
            std::printf("%s: %dx%d px, %zu faces, %.0f ms, %zu voxels open to the sky\n", file.c_str(), p.w, p.h, p.faces, p.ms,
                        l.openToSky);
        }
    }
    return 0;
}
