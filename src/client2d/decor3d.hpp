#pragma once
// LR-265 (epic E12 LR-255): the land's nature built procedurally in the game. Every stone, scatter of
// pebbles, bush and tree is generated from its own seed (the place it stands on) as a small 3D model and
// baked to pixel art through the LR-250 rasteriser (pawn3d::rasterise + pixelize), so no two are alike and no
// picture is drawn by hand or by a generative model. The look follows the approved reference
// tools/content_gen/proc3d/decor.py (LR-256):
//   rock     an ellipsoid cut by random planes (flat split faces), a few lumps, the bottom cut flat;
//   scatter  a handful of small rocks in a disc;
//   bush     leaf lobes of different sizes round a centre over a few twigs;
//   tree     a trunk and limbs as tubes and a crown of round leaf lobes spread over its shell (oak, olive,
//            cypress, stone pine, spruce).
// Colours are materials evaluated per pixel (pawn3d::Shader): constant steps over a noise in model space,
// moss/light on faces turned up, leaf cells (voronoi). All numbers are data: content/sprites_2d/decor3d.json.
//
// No SDL here: the client bakes on a thread and keeps the pictures in an atlas; the tests check by numbers
// (tests/test_lr_decor3d.cpp).

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "client2d/pawn3d.hpp"

namespace lr::decor3d {

using Rgba = pawn3d::Rgba;
using Json = nlohmann::json;

struct Material {
    std::vector<Rgba> tones;        // main steps over the noise (dark .. light)
    std::vector<Rgba> alt;          // steps where `altKind` holds (moss on top, lit leaves)
    std::string altKind;            // "" | "up"
    double scale = 4;               // noise cells per metre
    double contrast = 1.8;          // how far the noise spreads over the tones
    double thr = 0.55;              // "up": normal z (+ noise) above this takes the alt tones
    double cells = 0;               // > 0: leaf cells per metre (voronoi) mixed into the noise
    std::array<double, 3> stretch{1, 1, 1};   // noise stretched along x, y, z (bark grain: z)
    double seed = 0;
};

struct Kind {
    std::string type;               // rock | scatter | bush | tree
    Json p;                         // its numbers (see decor3d.json)
    int variants = 0;               // > 0: its own count of pictures (big trees fewer: the atlas)
};

struct Kit {
    std::map<std::string, Material> materials;
    std::map<std::string, Kind> kinds;
    pawn3d::Style style;
    double ppm = 32;                // pixels per metre of the pictures (the art's scale)
    double pitchDeg = 38;           // the camera when the client has no 3D view of its own
    int variants = 32;              // pictures per kind (a place picks one by its hash)
    int impostorGrid = 16;          // LR-359: the free camera's frames, n x n over the hemisphere (impostor2d)
    int impostorMax = 3000;         // LR-359: baked frames kept before the cache starts again
    std::vector<Rgba> snow;         // the snowy pictures: these tones lie where the surface faces up (+ noise)
    double snowThr = 0.3;
    bool has(const std::string& kind) const { return kinds.count(kind) != 0; }
    int variantsOf(const std::string& kind) const {
        const auto it = kinds.find(kind);
        return it != kinds.end() && it->second.variants > 0 ? it->second.variants : variants;
    }
};
Kit loadKit(const Json& j);

// The model of one kind for one seed: glTF axes (X right, Y up, Z to the viewer at turn 0), metres; one node,
// a primitive per material (Prim::material indexes `mats`).
struct Built {
    pawn3d::Model model;
    std::vector<const Material*> mats;
    double turn = 0;                // its own turn against the camera (radians), from the seed
    std::size_t triangles() const { return model.triangles(); }
};
bool build(const Kit& kit, const std::string& kind, std::uint32_t seed, Built& out);

// A square picture, the foot (the model's front-most ground point) in the middle of the bottom row.
struct Picture {
    int size = 0;
    std::vector<Rgba> px;
    double ms = 0;
};
// build + rasterise with the materials + pixelize; cam.ppm and cam.turn are set from the kit and the seed
Picture bake(const Kit& kit, const std::string& kind, std::uint32_t seed, pawn3d::Camera cam, bool snow = false);
// the kinds that sway in the wind (bushes and trees; not stones)
bool sways(const Kit& kit, const std::string& kind);

// "p3:<kind>" placed at (x, y) -> "p3:<kind>#<variant>"; and back. A name without '#' is variant 0.
std::string variantName(const std::string& base, double x, double y, int variants);
bool parseName(const std::string& name, std::string& kind, int& variant);
std::uint32_t variantSeed(const std::string& kind, int variant);

} // namespace lr::decor3d
