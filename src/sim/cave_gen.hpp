#pragma once
// LR-310 (U5 of epic LR-305, design LR-304): the natural caves. A cave is part of the geology,
// as the veins are: the world's seed and the rock decide where it runs, it is read from the
// rules at any voxel and never saved (only what people change in it is, as with any chunk).
// The map is cut in cells of cell_m; a cell holds at most one cave, whose kind is the first of
// content/world/caves.json "kinds" that its bedrock hosts, with a chance by the belt and the
// biome. A cave is a walk of round passages (capsules; `tall` stretches them up for the
// fissures of granite) with halls on it, kept under the loose ground with roof_min_m of rock
// over it and no wider than its rock spans (sim/collapse leaves it standing); it may open to
// the surface by a sloping adit where the cover is thin or by a sinkhole (light falls in).
// Lairs: a creature with a "den" (content/creatures, species.json) settles in the nearest
// such hollow of its liking (sim/animals) - nothing is spawned there.

#include <memory>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/underground.hpp"

namespace lr::sim {

class World;

struct CavePart {
    double ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;   // the axis, metres (x, y map; z height)
    double r = 1.0;
    double tall = 1.0;   // the radius up and down is r * tall
};
struct CaveHall {
    Vec2 at;
    double z = 0.0;      // the centre's height
    double r = 0.0;
    double floorZ = 0.0; // where one stands in it (the voxel floor under the centre)
};
struct CaveSite {
    std::string kind;
    int gx = 0, gy = 0;                 // the cell
    std::vector<CavePart> parts;
    std::vector<CaveHall> halls;
    double lox = 0, loy = 0, loz = 0, hix = 0, hiy = 0, hiz = 0;   // bounds of the parts
    std::string mouth;                  // "" (closed) | adit | sinkhole
    Vec2 mouthAt;                       // where it opens on the surface
    bool air(double x, double y, double z) const;
};

// The cave of a cell, made from the rules on first asking (cached per world); null: none.
const CaveSite* caveOfCell(const World& w, int gx, int gy);
// Whether the geology leaves this voxel empty for a cave (underground.cpp asks it).
bool caveAir(const World& w, VoxPos v);
// The caves whose cell lies within r of p.
std::vector<const CaveSite*> cavesNear(const World& w, Vec2 p, double r);
double caveCellM(const World& w);

// A hollow a creature may make its den: a cave's hall (and, later, an old mine or a crypt).
struct DenPlace {
    std::string kind;   // cave | mine | crypt
    Vec2 at;
    double floorZ = 0.0;
    double r = 0.0;
    bool open = false;  // reachable from the surface
    Vec2 mouthAt;       // where one goes in (open only)
};
std::vector<DenPlace> densNear(const World& w, Vec2 p, double r);

struct CaveCache;   // cave_gen.cpp
std::shared_ptr<CaveCache> makeCaveCache();

} // namespace lr::sim
