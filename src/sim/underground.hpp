#pragma once
// LR-306 (epic LR-305, design LR-304 "caves, mines and dungeons"): the world under the
// heightmap. The surface stays the relief (sim/relief: Relief::heightAt); under it lies
// rock that is never stored: the material at any depth is read from the column's
// geology (content/world/underground.json: soil, then the loose layer of the biome,
// then the bedrock of the biome or the belt, with veins and lenses from a 3D noise of
// the world's seed). What is stored is the voxels of the chunks where something differs
// from that - dug out, fallen in, walled up: voxels of kVoxM metres in chunks of
// kVoxChunk a side, made on the first write from the geology and saved whole (run-length,
// a chunk is mostly one rock). A cave, a mine, a cellar and a crypt are all the same
// voxels; who made them and what stands in them is up to the other systems (digging U2,
// the vault's physics U3, generation U5, the mesh U6).
//
// The surface the layer cuts under is the relief alone: the ground field's edits (magic,
// pits: world_fields groundAdd) are a skin on top and do not move the rock.
//
// Coordinates: x east, y as the map's (metres, Vec2), z up (metres, the relief's heights).

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/under_works.hpp"

namespace lr::sim {

class World;
struct CaveCache;   // sim/cave_gen

constexpr double kVoxM = 0.5;          // the voxel's edge, metres
constexpr int kVoxChunk = 16;          // voxels a chunk side (8 m)
constexpr int kVoxPerChunk = kVoxChunk * kVoxChunk * kVoxChunk;
constexpr std::uint8_t kVoxWhole = 255; // the state of rock nothing has weakened

struct VoxPos {
    int x = 0, y = 0, z = 0;
    bool operator==(const VoxPos& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator<(const VoxPos& o) const {
        if (z != o.z) return z < o.z;
        if (y != o.y) return y < o.y;
        return x < o.x;
    }
};
// The voxel holding a point (map metres, height metres) and the centre of a voxel.
VoxPos voxelOf(Vec2 p, double z);
Vec2 voxelCentreXY(VoxPos v);
double voxelCentreZ(VoxPos v);

// --- the rules (content/world/underground.json) -------------------------------------------
struct UnderMaterial {
    std::string id;
    bool solid = true;
    bool liquid = false;
    bool loose = false;      // pours without timbering
    int hard = 1;            // 1 loose .. 10
    double spanM = 1.0;      // what a roof of it spans unsupported (U3)
    double weight = 2.0;     // tonnes a cubic metre (U3)
    std::string yields;      // the thing a dug cubic metre gives (U2)
    double perM3 = 0.0;
    // LR-307: a support's reach - a post or a beam carries the roof this far round it as a
    // wall would (0: only where it stands); timber rots with the ground's moisture
    double supportRadiusM = 0.0;
    bool rots = false;
    bool climb = false;      // LR-309: a ladder: one goes up and down it (sim/under_nav)
};
struct UnderStrata {
    double soilM = 1.2, looseM = 4.0;
    std::string loose = "clay", bedrock = "limestone";
};
struct UnderBelt {
    std::string bedrock;
    bool mountainToo = false;
};
struct UnderVein {
    std::string material;
    std::vector<std::string> host;
    double scaleM = 8.0, threshold = 0.9, depthFrom = 0.0, depthTo = 100.0;
};
struct UnderConfig {
    std::vector<UnderMaterial> materials;   // index = the voxel's byte; 0 is air
    std::map<std::string, int> index;
    std::map<std::string, UnderStrata> strata;   // by biome; "_default"
    double noiseM = 0.8, noiseScaleM = 40.0;
    std::map<std::string, UnderBelt> belts;
    std::vector<UnderVein> veins;
    double voxelM = kVoxM;
    int chunk = kVoxChunk;

    static UnderConfig fromJson(const Json& j);
    int idOf(const std::string& id) const;   // -1: unknown
    const UnderMaterial& mat(int id) const;   // air for an id out of range
    const UnderStrata& strataOf(const std::string& biome) const;
};
// The rules of a world (read once per Content from <content>/../world/underground.json).
const UnderConfig& underConfig(const World& w);

// --- the state ------------------------------------------------------------------------------
struct VoxChunk {
    int cx = 0, cy = 0, cz = 0;
    std::array<std::uint8_t, kVoxPerChunk> mat{};     // UnderConfig::materials index
    std::array<std::uint8_t, kVoxPerChunk> state{};   // integrity 0..255 (kVoxWhole: untouched)
};

// LR-308: a planned dig (sim/underground_dig.hpp): the box lo..hi dug top layer first by the
// acts on its site object; `done` voxels of the box's order are behind; what the dug rock gives
// in part units waits in `carry` till it makes a whole thing.
struct DigPlan {
    EntityId site = kNone;
    EntityId family = kNone;
    std::string kind = "pit";   // pit | cellar | mine | crypt | shaft: what it is for (rooms, the AI)
    VoxPos lo, hi;
    long long done = 0;
    std::map<std::string, double> carry;
    long long total() const {
        return static_cast<long long>(hi.x - lo.x + 1) * (hi.y - lo.y + 1) * (hi.z - lo.z + 1);
    }
    // the voxel at a place of the order: from the top layer down, rows across
    VoxPos at(long long i) const {
        const long long nx = hi.x - lo.x + 1, ny = hi.y - lo.y + 1;
        const long long layer = i / (nx * ny), r = i % (nx * ny);
        return {lo.x + static_cast<int>(r % nx), lo.y + static_cast<int>(r / nx), hi.z - static_cast<int>(layer)};
    }
};

struct Underground {
    std::map<std::int64_t, VoxChunk> chunks;
    // bumped on every change (the client rebuilds a chunk's mesh when it moves; not saved)
    std::uint64_t version = 0;
    std::map<std::int64_t, std::uint64_t> chunkVersion;
    // LR-307: chunks the vault physics reads next pass (changed, or still overloaded); saved
    std::set<std::int64_t> watch;
    // LR-308: the dig plans by their site object; saved
    std::map<EntityId, DigPlan> digs;
    // LR-309: people buried by a fall, since when (they choke in nav "people".air_hours); saved
    std::map<EntityId, Tick> buried;
    // LR-310: the hollows people cut (crypts, the old mines and tombs of the past) and the
    // settlements whose past was laid out already (sim/under_works); saved
    std::vector<UnderWork> works;
    std::set<EntityId> worked;
    // derived, not saved: the belt of the local map (its bedrock), read once
    mutable bool beltKnown = false;
    mutable std::string belt;
    // derived, not saved: the natural caves met so far (LR-310, sim/cave_gen), made from the seed
    mutable std::shared_ptr<CaveCache> caves;

    bool empty() const { return chunks.empty() && watch.empty() && digs.empty() && buried.empty() && works.empty(); }
    Json toJson() const;
    void fromJson(const Json& j);
};

std::int64_t voxChunkKey(int cx, int cy, int cz);

// --- reading ------------------------------------------------------------------------------
// The geology alone (what lies here if nobody touched it): material id.
int baseVoxel(const World& w, VoxPos v);
// The voxel as it is: material id (0 = air) and its state.
int voxelMat(const World& w, VoxPos v);
int voxelState(const World& w, VoxPos v);
bool voxelSolid(const World& w, VoxPos v);
// The height of the surface the layer cuts under (the relief; 0 on a flat world).
double underSurfaceZ(const World& w, Vec2 p);
// The column's layers at a point: where the soil and the loose layer end (heights) and
// their materials - for the client's cut faces and the prospecting of U2.
struct UnderColumn {
    double surfaceZ = 0.0, soilEndZ = 0.0, looseEndZ = 0.0;
    int soil = 0, loose = 0, bedrock = 0;
};
UnderColumn underColumn(const World& w, Vec2 p);
// The geology of one voxel of a column read once (a box of many voxels reads each column once).
int baseVoxelIn(const World& w, const UnderColumn& col, VoxPos v);
// The stored voxel, or -1 when its chunk is not stored (the geology holds there).
int storedVoxel(const World& w, VoxPos v);

// --- writing ------------------------------------------------------------------------------
// Sets one voxel (the chunk is made from the geology on the first write).
void setVoxel(World& w, VoxPos v, int mat, int state = kVoxWhole);
// Empties the voxels of the box lo..hi (inclusive) and returns what came out:
// material id -> voxels (air and liquids are not counted).
std::map<int, int> digBox(World& w, VoxPos lo, VoxPos hi);
// Fills the empty voxels of the box with a material (walling up, backfill); returns how many.
int fillBox(World& w, VoxPos lo, VoxPos hi, int mat);
// The things a set of dug voxels gives (material yields x per_m3 x volume), whole units.
std::map<std::string, int> underYields(const World& w, const std::map<int, int>& dug);

} // namespace lr::sim
