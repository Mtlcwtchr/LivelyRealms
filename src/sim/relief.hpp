#pragma once
// LR-156: the lie of the land of a world - heights in metres over the whole map,
// made once at worldgen by the project's terrain generator (src/sim/
// terrain_gen: geology, droplets, talus) on a coarse grid, read back bilinear
// with a fine noise on top. Heights cut into levels of `level_m` metres give the
// 2D client its cliffs (src/client2d/grid2d) and the walk its climbs.
//
// The settings are content/world/relief.json; the ones a world was made with are
// copied into its map (MapGrid::relief, saved), and the heights are made again
// from them on load, so a save does not carry them and an old world keeps its land.

#include <cstdint>
#include <memory>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct MapGrid;
} // namespace lr::sim
namespace lr::core::world { struct Fields; }
namespace lr::sim {

// Level ground around a settlement: within `r` the height is `h`, back to the
// land over `fall` metres beyond it.
struct ReliefFlat {
    Vec2 c;
    double r = 0.0, fall = 0.0;
    double h = 0.0;
};

struct Relief {
    int n = 0;                     // coarse samples a side
    double spacing = 1.0;          // metres between them
    std::vector<float> heights;    // n*n metres, row 0 first (y)
    double levelM = 4.0;
    double detailM = 0.0, detailScaleM = 36.0;
    // LR-178: crags: sharp ridged knolls and ledges at the walking scale, stronger on high ground
    double cragM = 0.0, cragScaleM = 110.0, cragSharp = 2.0, cragFullAtM = 80.0;
    // LR-179: peaks: separate sharp mountains (cones with ridged flanks) one a cell of
    // peakScaleM with the chance peakDensity, up to peakM high; they rise only where the coarse
    // relief is above peakFromM (in full from peakFullAtM): the lowland stays open
    double peakM = 0.0, peakScaleM = 200.0, peakDensity = 0.6, peakFromM = 60.0, peakFullAtM = 120.0, peakRidge = 0.35;
    double climbM = 0.0;
    // LR-385: 0 = Catmull-Rom through the grid's points, 1 = a cubic B-spline (C2: no crease on a crest
    // one cell wide, the core's eroded ridges read round instead of faceted at its 16 m cells)
    double crestSmooth = 0.0;
    // LR-392 (owner: the rocks too smooth, licked): on the core's steep ground the beds' ledges and chips: the
    // height steps up in benches of ledgeStepM (a bench flatter, a riser steeper, its line wandering), with ridged
    // chips of chipM on the risers, from fromDeg of the core's own slope, in full at fullDeg (none on the gentle)
    double ledgeStepM = 0.0, ledgeChipM = 0.0, ledgeFromDeg = 22.0, ledgeFullDeg = 34.0;
    double ledgeShape = 0.5;   // how much of a full terrace (1 flat benches, 0 none)
    double ledgePatch = 0.1;   // the patches' threshold on a -1..1 noise: higher, fewer terraced slopes
    std::uint32_t seed = 1;
    std::vector<ReliefFlat> flats;

    double coarseAt(Vec2 p) const;   // cubic over the coarse grid (see crestSmooth)
    double heightAt(Vec2 p) const;   // + detail, flats
    int levelAt(Vec2 p) const;
};

// The relief the world's map carries (null: a flat world).
const Relief* relief(const World& w);
double reliefHeightAt(const World& w, Vec2 p);   // 0 on a flat world
int reliefLevelAt(const World& w, Vec2 p);       // 0 on a flat world

// Worldgen: the settings (content/world/relief.json, then cfg "relief" over it;
// cfg "relief": false leaves the world flat) and the settlements' flats into
// MapGrid::relief, then the heights.
void makeRelief(World& w, const Json& cfg);
// LR-364: the core's world for a map of sizeM from its settings (content/world/core_world.json with
// "seed"); null when they say "enabled": false.
std::shared_ptr<const lr::core::world::Fields> makeCoreWorld(const Json& spec, double sizeM);
// The heights from MapGrid::relief (on load); an empty spec clears them.
void buildRelief(MapGrid& m);

// Walking: the share of the plain pace kept over the way from -> to (a step of
// `step` metres at most) for the levels it climbs or goes down (1: no relief).
double reliefMoveFactor(const World& w, Vec2 from, Vec2 to, double step);

} // namespace lr::sim
