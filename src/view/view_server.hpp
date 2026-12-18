#pragma once
// LR-363 (U1): the server side of the view protocol (src/view/view_proto.hpp) - the world as a
// client is told it: the hello, chunks of the land, and the entity stream as deltas with a LOD by
// distance from the client's focus. It only reads the world (under the caller's world lock); a
// client changes the world by commands, as every client does.
//
// Budgets (doc/design/VIEW_PROTOCOL.md): a frame <= 1 ms to build for 2000 people, a level 0
// chunk <= 15 ms (cached; built again only when the land changed), a far chunk <= 2 ms.
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "client2d/grid2d.hpp"
#include "client2d/nature_place.hpp"
#include "sim/core.hpp"
#include "view/view_proto.hpp"

namespace lr::client2d {
class NatureLandSource;
struct CropRules;
struct ReliefRules;
}

namespace lr::sim {
class World;
}

#include "landscape/core_land.hpp"


namespace lr::view {

// How far the stream reaches from the focus and how often (frames are asked ~10 a second).
struct StreamLod {
    double nearM = 60.0;     // every frame
    double midM = 250.0;     // every `midEvery` frames
    int midEvery = 5;
    double dropM = 270.0;    // farther than this an entity sent is removed (hysteresis over midM)
    double objectsM = 120.0; // things (WorldObject) only this near
};

// What the land of a chunk is made of: the client's rules the server already keeps.
struct LandRules {
    const client2d::GroundRules* ground = nullptr;
    const client2d::CropRules* crops = nullptr;
    const client2d::ReliefRules* relief = nullptr;
    client2d::NatureLandSource* nature = nullptr;   // null: chunks without nature
    // LR-378: the living landscape over the core's world (content/world/landscape.json with
    // "view": {"enabled": true}): its creeks, channels and every plant and stone where the ground
    // would have them, in place of the sim's nature decor. Null: as before.
    const landscape::Settings* landscape = nullptr;
    landscape::CoreLandOptions landscapeOptions;
};

class ViewServer {
public:
    ViewServer();
    ~ViewServer();

    StreamLod lod;

    Hello hello(const sim::World& w, int playerId, float normalTicksPerSecond) const;
    // A chunk's bytes (cached). Level 0 has heights, ground, nature; higher levels heights and ground.
    const std::string& chunk(const sim::World& w, const LandRules& rules, int level, int cx, int cy);
    // One frame for a player whose client applied frame `ack` and looks at (fx, fy).
    Frame frame(const sim::World& w, int playerId, std::uint64_t ack, double fx, double fy, float ticksPerSecond);

    // The land changed (a build, a tree felled): level 0 chunks are made again and clients told.
    void landChanged() { ++landEpoch_; }
    std::uint32_t landEpoch() const { return landEpoch_; }
    std::size_t cachedChunks() const { return chunks_.size(); }

private:
    struct Sent {   // what the client was last told of one entity
        float x = 0, y = 0, z = 0, yaw = 0, progress = 0, health = 0;
        std::uint32_t state = 0, act = 0;
        std::uint8_t flags = 0;
        std::uint64_t look = 0;   // a hash of the look's fields
    };
    struct Session {
        std::uint64_t seq = 0;
        std::uint32_t stringsSent = 0;
        std::unordered_map<std::uint32_t, Sent> sent;
        std::vector<sim::EntityId> objectsNear;   // things near the focus, picked again as it moves
        double objectsAtX = -1e9, objectsAtY = -1e9;
    };
    struct CachedChunk {
        std::string bytes;
        std::uint32_t epoch = 0;
        std::uint64_t used = 0;
    };

    std::uint32_t intern(const std::string& s);
    Chunk buildChunk(const sim::World& w, const LandRules& rules, int level, int cx, int cy);
    landscape::CoreLand* land(const sim::World& w, const LandRules& rules);
    // LR-393: the sim's decor of a level-0 chunk, worked out once (~0.3 s a chunk): the near chunk and the far ones
    // over a settlement share it; compute false: only what is there already (null if not)
    const std::vector<client2d::NatureDecor>* decorOf(const sim::World& w, const LandRules& rules, int a, int b, bool compute);
    std::unordered_map<std::int64_t, std::vector<client2d::NatureDecor>> decorMemo_;
    std::uint32_t decorEpoch_ = 0;   // the land's epoch it was worked out in (a new one: worked out again)

    std::vector<std::string> strings_;   // [0] = ""
    std::unordered_map<std::string, std::uint32_t> stringIds_;
    std::map<int, Session> sessions_;
    std::map<std::uint64_t, CachedChunk> chunks_;
    std::uint64_t chunkUse_ = 0;
    std::uint32_t landEpoch_ = 1;
    const sim::World* world_ = nullptr;   // a new world drops the caches
    std::unique_ptr<landscape::CoreLand> land_;   // LR-378, made for world_ on the first chunk
    bool landTried_ = false;
};

} // namespace lr::view
