#pragma once
// LR-311 (epic LR-305, design LR-304): the underground drawn. A box of the sim's voxels (sim/underground: cellars,
// mines, caves, crypts) becomes a mesh of the faces between solid and empty voxels, coloured per pixel by the
// voxel's material (tones over a noise, like decor3d; masonry in courses), lit by daylight that comes in through
// what is open to the sky (a mouth, a shaft, a hole in the roof) and fades with every step and turn, and by fire
// (torches, hearths), then baked to pixel art through the LR-250 rasteriser (pawn3d::rasterise + pixelize), the
// same projection as the relief and the houses. Inside, everything over the space's roof is cut away (Cut):
// the cut rock is drawn as a dark section, the way LR-303 takes a house's roof off.
//
// No SDL and no window here: the client bakes on a thread; the tests and the probe hold it by numbers
// (tests/test_lr_under3d.cpp, tools/under_probe). Data: content/sprites_2d/under3d.json (hot reload).

#include <array>
#include <climits>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "client2d/build3d.hpp"
#include "client2d/pawn3d.hpp"

namespace lr::sim {
class World;
struct VoxPos;
}

namespace lr::under3d {

using Rgba = pawn3d::Rgba;
using Json = nlohmann::json;

struct Material {
    std::vector<Rgba> tones;          // dark .. light
    double scale = 3, contrast = 1.8;
    std::array<double, 3> stretch{1, 1, 1};   // the noise along x, y, z (layered rock: z)
    double seed = 0;
    bool bricks = false;              // masonry: courses of stones, the last tone the joints
};

struct Kit {
    std::map<std::string, Material> materials;   // by the voxel material's id; + turf, section
    std::set<std::string> turfOn;                // ground that grows grass where it meets the sky
    double ppm = 32, pitchDeg = 38;
    double ambient = 0.1, skyDecay = 0.8, skyMin = 0.02, fireRadiusM = 6, fireFlat = 0.25;
    std::array<double, 3> sky{1, 1, 1}, fire{1, 0.7, 0.35};
    pawn3d::Style style;
};
Kit loadKit(const Json& j);

// A box of voxels as the sim has them: material ids, and per id what it is.
struct VoxBox {
    int x0 = 0, y0 = 0, z0 = 0, nx = 0, ny = 0, nz = 0;
    int margin = 0;                       // a ring read for the faces and the light, not drawn (a neighbour box draws it)
    std::vector<std::uint8_t> mat;        // x fastest, then y, then z
    std::vector<std::string> names;       // id -> material id
    std::vector<char> solid, liquid, climb;   // per id
    std::vector<int> surf;                // per column: the lowest voxel the geology leaves as air (the surface's)
    bool inside(int x, int y, int z) const {
        return x >= x0 && y >= y0 && z >= z0 && x < x0 + nx && y < y0 + ny && z < z0 + nz;
    }
    std::size_t index(int x, int y, int z) const {
        return (std::size_t(z - z0) * std::size_t(ny) + std::size_t(y - y0)) * std::size_t(nx) + std::size_t(x - x0);
    }
    int at(int x, int y, int z) const { return inside(x, y, z) ? mat[index(x, y, z)] : -1; }
    bool isSolid(int x, int y, int z) const {
        const int m = at(x, y, z);
        return m >= 0 && std::size_t(m) < solid.size() && solid[std::size_t(m)];
    }
    int surfAt(int x, int y) const { return surf[std::size_t(y - y0) * std::size_t(nx) + std::size_t(x - x0)]; }
    bool core(int x, int y, int z) const {
        return x >= x0 + margin && y >= y0 + margin && z >= z0 + margin && x < x0 + nx - margin && y < y0 + ny - margin &&
               z < z0 + nz - margin;
    }
};
// the box lo..hi (voxels, inclusive) of a world, with `margin` voxels round it read but not drawn
VoxBox snapshot(const sim::World& w, const sim::VoxPos& lo, const sim::VoxPos& hi, int margin = 0);
// what the client asks for (/api/under): a box per 8 m column of the ground with dug or changed voxels under
// [x0, x1) x [y0, y1) metres, a voxel of margin round each; "v" the underground's version (changes when anything does)
Json underJson(const sim::World& w, double x0, double y0, double x1, double y1);
// over the wire (the client's API): materials run-length coded
Json toJson(const VoxBox& b);
bool fromJson(const Json& j, VoxBox& b);

// light per voxel of the box, 0..1: daylight (before the hour's daylight scales it) and fire
struct Fire {
    double x = 0, y = 0, z = 0;   // world metres (z: the flame's height)
    double strength = 1;
};
struct Light {
    std::vector<float> sky, fire;
    std::size_t openToSky = 0;    // voxels the sky reaches directly
};
Light lightOf(const VoxBox& b, const Kit& k, const std::vector<Fire>& fires);

// The cut, seen inside: every column is cut at the top of its own empty space (the cave's roof comes off along its
// own shape, as the design's ceilZ per cell), up to `maxZ` (the level one stands at and a little over); a column
// with no empty space is cut at the height of its neighbours' cut within `wallVox` (the walls round the space), else
// at `restZ`. Off: nothing is cut (from outside).
struct Cut {
    bool on = false;
    int maxZ = INT_MAX, restZ = INT_MAX, wallVox = 2;
};
// The cut height per column of the box (x fastest); INT_MAX where nothing is cut.
std::vector<int> cutHeights(const VoxBox& b, const Cut& c);

// The mesh: glTF axes (X east, Y up, Z south = towards the viewer), metres from the box's corner; a primitive per
// material. Voxels over the cut are not drawn (the cut faces are `section`); the box's own sides and bottom are not
// drawn (the rock goes on), its top is.
struct Built {
    pawn3d::Model model;
    std::vector<std::string> mats;   // the primitive's material -> its id in the kit
    std::size_t faces = 0, sectionFaces = 0;
};
Built meshOf(const VoxBox& b, const Kit& k, const Cut& cut = {});

struct Picture {
    int w = 0, h = 0;
    std::vector<Rgba> px;
    std::size_t faces = 0;
    double ms = 0;
};
// the whole way: mesh, light per pixel, rasterise, pixelize. daylight 0..1: the hour and the weather outside.
Picture render(const VoxBox& b, const Kit& k, const Light& l, const Cut& cut = {}, double daylight = 1.0);

// For the window: the same faces as a build3d::House (triangles in world metres, x east, y south, z up, and an atlas
// of 32 px/m tiles, a tile a face, the material's tones and the light baked in), drawn the way the 3D houses are.
// A face past maxFaces is left out (`dropped`).
build3d::House houseOf(const VoxBox& b, const Kit& k, const Light& l, const Cut& cut = {}, double daylight = 1.0,
                       std::size_t maxFaces = 16384, std::size_t* dropped = nullptr);

}   // namespace lr::under3d
