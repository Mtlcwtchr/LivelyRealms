#pragma once
// LR-242: procedural 3D houses (the approved mock-up gdd/procedural_houses_3d, LR-235) as a pure function:
// a plan (walls as free segments, roof blocks, openings, the belt's style, a seed, the player's edits) ->
// triangles in the world with their own pixel-art texture atlas (32 px per metre, painted on the CPU).
// No SDL, no GPU: the 2D client projects the triangles with its camera and draws them through gpu2d.
//
// One generator for both sources of buildings (HOUSES3D_DESIGN.md, user 07.12):
//  - NPC houses: the sim's rooms, walls and roof cells -> planFromSim (cells -> roof blocks, edges -> walls);
//  - the player's free building (LR-243): walls drawn with the mouse are already free segments (Wall), the
//    roof over an arbitrary outline will come with a straight skeleton; manual edits are a list of
//    operations (Edit) over the generated house, addressed by a wall's stable key and (u, v) on it (pickWall).
//
// Data: content/sprites_2d/build3d.json (belts' styles, colours, sizes), hot reload by the client.
// World axes as everywhere in the client: x east, y south, z up, metres.

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::build3d {

struct Rgb {
    float r = 0, g = 0, b = 0;   // 0..255
};

// A belt's way of building (build3d.json "styles"): the mock-up's BELTS
struct Style {
    std::string id;
    std::string wall = "daub", roof = "tile";   // paint types (wall_paint / roof_paint)
    double pitch = 0.34;                        // rise per metre of run; 0 = flat roofs
    double eave = 0.4, gableOver = 0.3;         // overhang at the eaves, at the gable ends (m)
    double wallH = 2.7;                         // a storey's walls (m)
    Rgb trim{107, 74, 45}, door{91, 62, 36}, plinth{133, 130, 122}, interior{196, 182, 156};
    bool shutters = false;
    Rgb shut{63, 125, 150};
    std::vector<std::string> shapes{"gable"};   // roof shapes picked by the seed for the main block
    double moss = 0.25, chimney = 0.5, porch = 0.5;
    std::map<std::string, std::string> materials;   // the sim's wall material (log, plank, daub, stone, brick) -> paint type
};

struct Config {
    int ppm = 32;                  // texture pixels per metre
    double thick = 0.3;            // walls' thickness
    double plinthDown = 0.6;       // walls go this far under their base (a slope shows no gap)
    double plinthBand = 0.42;      // the stone band at a wall's foot
    double parapet = 0.38;         // flat roofs: the walls rise above the roof
    double openWallM = 0.7;        // an open house (roof taken off): its walls cut to this height
    double warp = 0.07, sag = 0.07, subdiv = 1.0;   // the soft geometry: vertex noise, ridge sag, triangle size
    double age = 0.35;             // dirt and wear on the walls
    double postW = 0.24, postSpacing = 2.5;          // posts under a roof with no wall
    double winSpacing = 2.2;       // auto windows: one per this many metres of an outer wall
    std::map<std::string, Rgb> wallCol, roofCol;
    std::map<std::string, Style> styles;
};
Config loadConfig(const nlohmann::json& j);
const Style& styleOf(const Config& c, const std::string& id);   // "default" or the first one if unknown

struct Opening {
    int kind = 1;          // 0 door, 1 window
    double u = 0, v = 0;   // the middle along the wall from its start, the sill above the base (m)
    double w = 0.7, h = 0.9;
    bool fromData = false; // placed by the sim / the player (not by the auto rules)
};

// A straight wall from a to b. outer: where the outside is, by the right-hand normal n = (-(by-ay), bx-ax)/len
// (for a wall running east n points south): +1 on n's side, -1 the other, 0 inside on both sides, 2 both
// outside (a free-standing wall).
struct Wall {
    double ax = 0, ay = 0, bx = 0, by = 0;
    int outer = 1;
    std::string material;  // the sim's material; empty = the style's own
    std::vector<Opening> openings;
    bool autoWindows = true;
};
std::uint64_t wallKey(const Wall& w);   // stable over regeneration: the ends rounded to 5 cm

// A rectangular block under one roof (blocks may touch and overlap: their roofs meet in valleys)
struct Block {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::string shape;     // gable | hip | flat; empty = by the style and the seed
    int ridge = 0;         // 0 along the longer side, 1 east-west, 2 north-south
    std::string cover;     // roof paint type; empty = the style's
};

struct Edit {
    enum class Op { AddOpening, RemoveOpening, WallMaterial, RoofMaterial, RoofShape };
    Op op = Op::AddOpening;
    std::uint64_t wall = 0;   // wallKey (openings, wall material)
    int block = -1;           // roof edits
    Opening opening;          // AddOpening; RemoveOpening matches the nearest within 0.3 m (u) and 0.3 m (v)
    std::string value;        // a paint type or a roof shape
};

struct Plan {
    std::string style;
    std::uint32_t seed = 1;
    double base = 0;       // the ground under the house
    int floors = 1;
    bool open = false;     // the roof off, the walls cut low (someone inside)
    std::vector<Wall> walls;
    std::vector<Block> blocks;
    std::vector<Edit> edits;
};

// --- the sim's data -> a plan --------------------------------------------------------------------------
struct EdgeIn {
    double x = 0, y = 0, len = 1;
    bool hz = true;        // runs east from (x, y); else south
    int kind = 0;          // 0 wall, 1 door, 2 window
    std::string material;
};
// cells: the 1 m cells inside the house's rooms (where the inside is; a porch is outside); edges: its walls. Collinear touching pieces of
// one material merge into one wall; a door / window sits at its piece's middle.
std::vector<Wall> wallsFromEdges(const std::vector<EdgeIn>& edges, const std::vector<std::pair<int, int>>& cells);
// the cells under the roof as few rectangles as it takes, the largest first
std::vector<Block> blocksFromCells(const std::vector<std::pair<int, int>>& cells);

// --- the result -------------------------------------------------------------------------------------------
struct Image {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;   // rows from the top
};
struct Vtx {
    float x, y, z;   // world
    float u, v;      // in the atlas, 0..1, v from the top
};
enum class Part { Wall, WallTop, Gable, Roof, Fascia, Chimney, Porch, Post };
struct Face {
    Part part = Part::Wall;
    int wall = -1, block = -1;
    float nx = 0, ny = 0, nz = 0;   // the outward normal (before the warp)
    std::vector<Vtx> tris;          // 3 per triangle
};
struct House {
    std::vector<Face> faces;
    Image atlas;
    bool smoke = false;
    double smokeX = 0, smokeY = 0, smokeZ = 0;   // a chimney's top
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0, zTop = 0;
    std::size_t triangles() const;
};
House generate(const Plan& plan, const Config& cfg);
// the plan with the auto openings placed and the edits applied: what generate builds
Plan resolve(const Plan& plan, const Config& cfg);

// LR-243: the wall under a world point (on or near its face), (u, v) on it
struct Pick {
    bool hit = false;
    int wall = -1;
    std::uint64_t key = 0;
    double u = 0, v = 0;
};
Pick pickWall(const Plan& plan, const Config& cfg, double x, double y, double z, double tol = 0.35);

// checks without pictures: everything finite and above the foundation, openings inside their walls,
// every footprint cell under a roof (a closed house), uv inside the atlas. Empty = fine.
std::vector<std::string> validate(const Plan& plan, const House& h, const Config& cfg);

// the noise of the mock-up (JS: hash2/vnoise/fbm, bit for bit)
double hash2(int x, int y, int s);
double vnoise(double x, double y, int s);
double fbm(double x, double y, int s);

}   // namespace lr::build3d
