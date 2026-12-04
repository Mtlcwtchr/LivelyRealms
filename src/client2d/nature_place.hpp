#pragma once
// LR-201: where the land's nature stands (the woods by density maps, the scatter rules
// of each ground, the clusters of rocks): one placement for the window that draws it
// and for the sim whose people fell, break and gather it (sim/nature.hpp). Moved out
// of the window (window2d.cpp scatterChunk) unchanged; the window keeps only the thick
// grass's tufts and the drawing. Everything is a pure function of the world's point and
// of what the place knows of the land (NatureLand), so the same tree stands at the same
// centimetre for every client and for the sim.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::client2d {

using sim::Json;

// One picture of the land placed: the foot, its name (a sprite, kit:<tree>), how drawn.
struct NatureDecor {
    float x = 0, y = 0;
    const std::string* art = nullptr;
    bool shadow = false, snow = false, flip = false;
    float scale = 1.0f;
};
// A wood's animal's home (drawn by the window only).
struct NatureCritter {
    float hx = 0, hy = 0, range = 6;
    const std::string* kind = nullptr;
    std::uint32_t seed = 0;
};

// What the placement asks of the land round the chunk.
struct NatureLand {
    virtual ~NatureLand() = default;
    virtual double height(double x, double y) const = 0;   // the ground's height (metres), bilinear over the corners
    virtual bool snowy(double x, double y) const = 0;      // the painted land is snow there
    virtual double corner(int x, int y) const { return height(x, y); }   // the height at a corner of the metre grid
};

// One chunk to place on: its cells' grounds ('a' + index into names), crops ('.' none),
// the painted land of each cell (0 own, 1 rock, 2 snow, 3 bare earth; null: none known),
// which grounds are painted at all (paintOfGround[g] >= 0), the belt's set and the cells
// kept clear (walls, rooms, things; 1 clear, 2 taken by the placement as it goes).
struct NatureChunk {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    const std::string* ground = nullptr;
    const std::string* crop = nullptr;
    const std::vector<std::string>* names = nullptr;
    const std::vector<std::uint8_t>* pcells = nullptr;
    const std::vector<int>* paintOfGround = nullptr;
    const std::string* set = nullptr;
    bool heights = false;   // the land has heights here (slopes count)
    std::vector<std::uint8_t>* busy = nullptr;
};

struct NaturePlacer {
    struct ScatterRule {
        std::vector<std::string> pick;
        std::map<std::string, std::vector<std::string>> pickBy;
        double n = 0, clump = 0, slopeMin = -1, slopeMax = 1e9;
        bool shadow = false;
        double clearBelow = 0, space = 0, edge = 0;
    };
    struct ClusterRule {
        std::vector<std::string> grounds;
        int where = 0;
        bool faceSouth = false;
        double every = 20, chance = 0.5, radius = 4;
        int cmin = 3, cmax = 6;
        std::vector<std::string> core, rim;
        std::map<std::string, std::pair<std::vector<std::string>, std::vector<std::string>>> sets;
        bool shadow = false;
        std::uint32_t seed = 0;
    };
    struct ForestCfg {
        bool on = false;
        double step = 5.5, jitter = 0.85, groveM = 28, noiseM = 38, clearLo = 0.34, clearHi = 0.46, slopeMax = 0.35, edgeM = 2.2;
        double sizeLo = 0.62, sizeHi = 1.12, lead = 0.7, second = 0.2;
        std::map<std::string, double> grounds;
        std::vector<double> bands;
        double shrubStep = 1.9, shrubBase = 0.08, shrubEdge = 0.75, shrubNear = 1.4;
        struct Kinds { std::vector<std::string> band[4], shrubs; };
        std::map<std::string, Kinds> sets;
        double crStep = 18, crChance = 0.4, crMinDen = 0.3, crRange = 7, crSpeed = 0.9, crCycle = 16;
        std::map<std::string, std::vector<std::string>> crSets;
    };
    std::map<std::string, std::vector<ScatterRule>> scatterRules;   // by ground name (and rock, snow, dirt)
    std::vector<ClusterRule> clusterRules;
    ForestCfg forest;
    std::uint32_t seed = 1;
    double clumpM = 22, clearM = 2;
    // the snow's height band (terrain_paint.json snow): the woods thin out toward it
    double snowFrom = 1e9, snowProm = 0, snowPromR = 64;

    // nature2d.json (the scatter by ground), nature_art.json (its scatter_ground, forests, clusters)
    // when `art`; `has` says which pictures exist (the rest are left out), terrain_paint.json for the snow.
    void load(const Json& nature2d, const Json& natureArt, bool art, const std::function<bool(const std::string&)>& has,
              const Json& terrainPaint);
    bool empty() const { return scatterRules.empty(); }
    // The pictures and the animals of one chunk, in the window's order (woods, scatter, clusters).
    void place(const NatureChunk& c, const NatureLand& land, std::vector<NatureDecor>& decor,
               std::vector<NatureCritter>* critters) const;

    static std::uint32_t hash2(int x, int y, std::uint32_t seed);
    static double noise2(double x, double y, std::uint32_t seed);   // 0..1, smooth

private:
    void placeForest(const NatureChunk& c, const NatureLand& land, std::vector<NatureDecor>& decor,
                     std::vector<NatureCritter>* critters) const;
};

} // namespace lr::client2d
