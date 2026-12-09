#pragma once
// LR-307 (epic LR-305, design LR-304): the simplified physics of the underground (sim/
// underground). Not a physics engine: a vault holds while every cell of its roof is near
// enough to something that carries it - a wall of the cavity, a pillar of rock left
// standing, a timber post, masonry - for the span its rock holds (underground.json
// materials[].span_m). Past that it is overloaded: the roof voxel loses integrity hour by
// hour, in proportion to the overload (dust, cracks: what people see), and at zero the dome
// over the overloaded stretch falls as rubble onto the floor; a thin roof lets the surface
// sink (world_fields groundAdd). Nothing is random: the same digging falls the same way at
// the same hour. Timber rots with the ground's moisture and stops carrying when it is gone.
// The only outside push is a quake of the fate module, which shakes the integrity down.
//
// Work is done only where something changed (a dug, filled, rotted, collapsed chunk) and
// in the chunks still overloaded, once a game hour; a quiet underground costs nothing.

#include <cstdint>
#include <set>
#include <vector>

#include "sim/core.hpp"
#include "sim/underground.hpp"

namespace lr::sim {

class World;

// The physics' numbers (content/world/underground.json "physics").
struct UnderPhysics {
    double crackPerHour = 24.0;     // integrity lost an hour at overload 2 (twice the span)
    double roofFullM = 2.0;         // a roof this thick (rock up to the surface or a void) holds in full
    double thinRoofMin = 0.4;       // ... a roof of one voxel holds this share
    double wetWeakens = 0.3;        // share of strength lost by fully wet rock (moisture field)
    double sinkWithinM = 1.5;       // a dome reaching this near the surface lets the ground sink
    double rotPerDay = 2.0;         // integrity a rotting support loses a day at full moisture
    int maxScanChunks = 27;         // a pass looks at most this many chunks round a change
    static UnderPhysics fromJson(const Json& j);
};
const UnderPhysics& underPhysics(const World& w);

// One roof voxel's reading: how far it lies from what carries it, what its rock spans, the
// overload (1 = at the limit; <= 1 holds).
struct RoofLoad {
    VoxPos roof;           // the solid voxel over an empty one
    double distM = 0.0;    // to the nearest carrying thing, along the empty layer under it
    double spanM = 0.0;    // what its rock spans here (thickness, wetness, cracks counted)
    double overload = 0.0;
};
// The roofs of the cavities in chunk (cx, cy, cz) and the chunks round it, read now.
std::vector<RoofLoad> roofLoads(const World& w, int cx, int cy, int cz);

// What fell in one pass (for the chronicle, the client's dust, the damage of U4).
struct Collapse {
    VoxPos at;             // the roof voxel that gave way
    int fell = 0;          // voxels that came down
    int rubble = 0;        // voxels of rubble laid on the floor
    bool sank = false;     // the surface sank over it
    double radiusM = 0.0;  // LR-309: how far round `at` the dome came down
};

// Marks a chunk as changed (digging, filling, a support set or gone): it is read next pass.
void underTouched(World& w, VoxPos v);
// The hourly pass: reads the touched and the overloaded chunks, cracks the overloaded roofs,
// brings down those at zero; daily, rots timber. Returns what fell this call.
std::vector<Collapse> undergroundTick(World& w);
// One pass now, whatever the hour (tests, the quake).
std::vector<Collapse> underPhysicsPass(World& w);
// A quake (fate_quakes) or a blow: integrity off every solid voxel over empty within r.
void underShake(World& w, Vec2 at, double radiusM, int integrity);

} // namespace lr::sim
