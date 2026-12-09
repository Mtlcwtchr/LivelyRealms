#pragma once
// LR-309 (epic LR-305, design LR-304): people and things under the ground. The sim stays flat
// on the surface (Vec2 and the relief's height); a character or an object that is under the
// ground carries `under` and the height of the floor it stands on. A walk that starts or ends
// under the ground goes by the voxels (sim/underground): a floor is an empty voxel over a solid
// one with clear_m of room over it, a step is step_m, a ladder voxel (climb) goes up and down;
// the way out is a mouth, a floor voxel at most a step under the relief. Walks wholly on the
// surface are untouched. People under a fall are hit by the rubble on them and, buried, choke in
// air_hours unless dug out.

#include <vector>

#include "sim/character.hpp"
#include "sim/underground.hpp"

namespace lr::sim {

class World;
struct WorldObject;
struct Collapse;

struct UnderNav {
    double clearM = 1.5, stepM = 0.5, climbMult = 2.0;
    int maxNodes = 30000;
    double caveInPerM = 0.3, caveInMax = 0.8, airHours = 6.0;
    static UnderNav fromJson(const Json& nav, const Json& people);
};
const UnderNav& underNav(const World& w);

// Where someone or something is: on the surface at xy, or under it on the floor at z.
struct Place {
    Vec2 xy;
    bool under = false;
    double z = 0.0;
};
Place placeOf(const Character& c);
Place placeOf(const WorldObject& o);
// The same spot to work at: both on the surface, or both under within a metre up or down.
bool sameLevel(const Place& a, const Place& b);

// The lowest voxel of a column that the geology leaves as air (the surface's).
int surfaceVoxZ(const World& w, int x, int y);
// A place to stand under the ground (see the header).
bool underFloor(const World& w, VoxPos v);
// The voxel one stands in at a place (floor z -> its voxel).
VoxPos standVoxel(const Place& p);

// The way from one place to another when either is under the ground, next point first;
// false: no way (walled in, too far for max_nodes).
bool underWay(const World& w, const Place& from, const Place& to, std::vector<WayPoint>& out);
// Walks `step` metres along the way (taking points off its front); true when it is done.
bool walkWay(Character& c, std::vector<WayPoint>& way, double step);

// The hourly pass over people under the ground: a fall's rubble hurts those it lands on,
// the buried choke, the freed are let go, one standing nowhere (moved by other means) is put
// back on the surface.
void underPeople(World& w, const std::vector<Collapse>& fell);
bool underBuried(const World& w, EntityId who);

} // namespace lr::sim
