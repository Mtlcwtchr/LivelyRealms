// LR-363 (U1): the view protocol for the UE client (src/view): messages read back as written, a
// reader refuses broken bytes, chunks carry the relief's heights at every level, the entity stream
// sends a keyframe first and then only what changed, drops what went out of reach, starts over when
// a frame was lost, and stays within its time budget.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <string>

#include "client2d/grid2d.hpp"
#include "core/world/world_fields.hpp"
#include "framework.hpp"
#include "landscape/settings_json.hpp"
#include "sim/relief.hpp"
#include "sim/worldgen.hpp"
#include "view/view_proto.hpp"
#include "view/view_server.hpp"

using namespace lr::sim;
namespace v = lr::view;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const std::uint8_t* bytesOf(const std::string& s) { return reinterpret_cast<const std::uint8_t*>(s.data()); }

World& viewWorld() {
    static const Content content = Content::load(kRoot + "/content/ai");
    static World w = [] {
        Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
        cfg["village_plan"] = true;
        return makeTestWorld(content, cfg, 7);
    }();
    return w;
}

v::Frame decoded(const std::string& bytes) {
    v::Frame f;
    CHECK(v::decodeFrame(bytesOf(bytes), bytes.size(), f));
    return f;
}

} // namespace

TEST(lr_view_proto_roundtrip) {
    v::Hello h;
    h.worldSizeM = 12000, h.seed = 42, h.tick = 1234567, h.ticksPerDay = 144, h.minutesPerTick = 10, h.normalTicksPerSecond = 0.05f;
    h.setting = "dark", h.playerId = 3, h.me = 77, h.groundNames = {"grass", "road"};
    const std::string hb = v::encodeHello(h);
    v::Hello h2;
    CHECK(v::decodeHello(bytesOf(hb), hb.size(), h2));
    CHECK_EQ(h2.seed, h.seed);
    CHECK_EQ(h2.tick, h.tick);
    CHECK_EQ(h2.setting, h.setting);
    CHECK_EQ(h2.me, h.me);
    CHECK(std::fabs(h2.normalTicksPerSecond - 0.05f) < 1e-6f);
    CHECK_EQ(h2.groundNames.size(), std::size_t(2));

    v::Chunk c;
    c.level = 2, c.cx = -3, c.cy = 5;
    c.heights.resize(std::size_t(v::kChunkSamples) * v::kChunkSamples);
    for (std::size_t i = 0; i < c.heights.size(); ++i) c.heights[i] = 100.0f + float(i % 97) * 0.37f;
    c.ground.assign(std::size_t(v::kChunkCells) * v::kChunkCells, 3);
    c.natureArt = {"tree_a", "rock_b"};
    c.nature = {{0, 1.25f, 63.5f, 1.5f, 1}, {1, 32.0f, 0.0f, 0.75f, 2}};
    const std::string cb = v::encodeChunk(c);
    v::Chunk c2;
    CHECK(v::decodeChunk(bytesOf(cb), cb.size(), c2));
    CHECK_EQ(c2.level, c.level);
    CHECK_EQ(c2.cx, c.cx);
    CHECK_EQ(c2.cy, c.cy);
    CHECK_EQ(c2.heights.size(), c.heights.size());
    for (std::size_t i = 0; i < c.heights.size(); ++i) CHECK(std::fabs(c2.heights[i] - c.heights[i]) <= 0.006f);
    CHECK(c2.ground == c.ground);
    CHECK_EQ(c2.nature.size(), std::size_t(2));
    CHECK(std::fabs(c2.nature[0].y - 63.5f) < 0.011f);
    CHECK(std::fabs(c2.nature[1].scale - 0.75f) < 0.02f);
    CHECK_EQ(c2.natureArt[c2.nature[1].art], std::string("rock_b"));
    CHECK(c2.fields.empty() && c2.rivers.empty());

    // LR-364: the core's fields and rivers
    c.biomeNames = {"ocean", "lake", "meadow"};
    c.soilNames = {"rock", "loam"};
    c.fields.resize(std::size_t(v::kFieldSamples) * v::kFieldSamples);
    c.fields[0].water = 0.0f;
    c.fields[5].water = 312.4f;
    c.fields[6] = {v::kDry, 2, 1, 200, 31, -7, 1450};
    c.rivers = {{{{-3.0f, 10.0f, 4.5f, 0.8f, 140.3f}, {120.0f, 255.5f, 6.0f, 1.2f, 139.9f}}}};
    const std::string cfb = v::encodeChunk(c);
    v::Chunk c3;
    CHECK(v::decodeChunk(bytesOf(cfb), cfb.size(), c3));
    CHECK_EQ(c3.fields.size(), c.fields.size());
    CHECK_EQ(c3.biomeNames[2], std::string("meadow"));
    CHECK(std::fabs(c3.fields[0].water) < 0.06f);
    CHECK(std::fabs(c3.fields[5].water - 312.4f) < 0.06f);
    CHECK(c3.fields[1].water == v::kDry);
    CHECK_EQ(int(c3.fields[6].biome), 2);
    CHECK_EQ(int(c3.fields[6].tempC), -7);
    CHECK_EQ(c3.fields[6].rainMm, std::uint16_t(1450));
    CHECK_EQ(c3.rivers.size(), std::size_t(1));
    CHECK_EQ(c3.rivers[0].points.size(), std::size_t(2));
    CHECK(std::fabs(c3.rivers[0].points[0].x + 3.0f) < 0.05f);
    CHECK(std::fabs(c3.rivers[0].points[1].y - 255.5f) < 0.05f);
    CHECK(std::fabs(c3.rivers[0].points[1].width - 6.0f) < 0.06f);
    CHECK(std::fabs(c3.rivers[0].points[0].surface - 140.3f) < 0.06f);
    CHECK(c3.ecoNames.empty() && c3.eco.empty());

    // LR-381: the landscape's ecology fields, name-major, one byte a sample
    const std::size_t k = std::size_t(v::kFieldSamples) * v::kFieldSamples;
    c.ecoNames = {"riffle", "litter"};
    c.eco.assign(2 * k, 0);
    c.eco[3] = 200, c.eco[k + 7] = 255;
    const std::string ceb = v::encodeChunk(c);
    v::Chunk c4;
    CHECK(v::decodeChunk(bytesOf(ceb), ceb.size(), c4));
    CHECK_EQ(c4.ecoNames.size(), std::size_t(2));
    CHECK_EQ(c4.ecoNames[1], std::string("litter"));
    CHECK_EQ(c4.eco.size(), 2 * k);
    CHECK_EQ(int(c4.eco[3]), 200);
    CHECK_EQ(int(c4.eco[k + 7]), 255);
    CHECK_EQ(c4.fields.size(), c.fields.size());   // the sections before it still read
    for (std::size_t cut = 0; cut + 1 < ceb.size(); cut += 97) {
        v::Chunk bad;
        CHECK(!v::decodeChunk(bytesOf(ceb), cut, bad));
    }

    v::Frame f;
    f.seq = 9, f.keyframe = true, f.tick = 55, f.ticksPerSecond = 0.5f, f.me = 4, f.landEpoch = 2;
    f.stringsBase = 0, f.strings = {"", "human", "Walk"};
    v::EntityRecord e;
    e.id = 4, e.fields = v::fieldAll, e.species = 1, e.sex = 'f', e.age = 30, e.worn = {1, 2};
    e.x = 1000.5f, e.y = 2000.25f, e.z = 33.0f, e.yaw = 1.0f, e.state = 2, e.progress = 0.5f;
    e.flags = v::flagAlive | v::flagMe, e.health = 0.8f;
    v::EntityRecord gone;
    gone.id = 8, gone.removed = true;
    f.entities = {e, gone};
    const std::string fb = v::encodeFrame(f);
    const v::Frame f2 = decoded(fb);
    CHECK_EQ(f2.seq, f.seq);
    CHECK(f2.keyframe);
    CHECK_EQ(f2.strings.size(), std::size_t(3));
    CHECK_EQ(f2.entities.size(), std::size_t(2));
    CHECK_EQ(f2.entities[0].worn.size(), std::size_t(2));
    CHECK(std::fabs(f2.entities[0].yaw - 1.0f) < 0.001f);
    CHECK(std::fabs(f2.entities[0].health - 0.8f) < 0.01f);
    CHECK(f2.entities[1].removed);

    // broken bytes are refused, never read past the end
    for (std::size_t cut = 0; cut < fb.size(); cut += 3) {
        v::Frame bad;
        CHECK(!v::decodeFrame(bytesOf(fb), cut, bad));
    }
    std::string garbage = fb;
    garbage[0] = 'X';
    v::Frame bad;
    CHECK(!v::decodeFrame(bytesOf(garbage), garbage.size(), bad));
    std::string huge = fb.substr(0, 5) + std::string(1, char(0xFF)) + std::string(9, char(0xFF));
    CHECK(!v::decodeFrame(bytesOf(huge), huge.size(), bad));
}

TEST(lr_view_chunks_follow_the_relief) {
    World& w = viewWorld();
    v::ViewServer server;
    const c2::GroundRules ground = c2::GroundRules::defaults();
    v::LandRules rules;
    rules.ground = &ground;
    const Relief* rel = relief(w);
    const int mid = int(w.map().sizeM / 2 / v::kChunkCells);
    for (int level : {0, 3}) {
        const auto t0 = std::chrono::steady_clock::now();
        const std::string& bytes = server.chunk(w, rules, level, mid >> level, mid >> level);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  chunk level %d: %zu bytes, %.2f ms\n", level, bytes.size(), ms);
        v::Chunk c;
        CHECK(v::decodeChunk(bytesOf(bytes), bytes.size(), c));
        CHECK_EQ(c.heights.size(), std::size_t(v::kChunkSamples) * v::kChunkSamples);
        CHECK_EQ(c.ground.size(), std::size_t(v::kChunkCells) * v::kChunkCells);
        const int step = 1 << level;
        const double x0 = double(c.cx) * v::kChunkCells * step, y0 = double(c.cy) * v::kChunkCells * step;
        for (int i : {0, 17, 64}) {
            const double want = rel ? rel->heightAt({x0 + i * step, y0 + (64 - i) * step}) : 0.0;
            CHECK(std::fabs(c.heights[std::size_t((64 - i) * v::kChunkSamples + i)] - want) < 0.05);
        }
        for (auto g : c.ground) CHECK(g < c2::groundNames().size());
    }
    // asked again: the same bytes from the cache
    const std::string& again = server.chunk(w, rules, 3, mid >> 3, mid >> 3);
    CHECK(!again.empty());
    CHECK_EQ(server.cachedChunks(), std::size_t(2));
}

// LR-381: with the landscape on, a far chunk (level 1) carries only the far groups' objects (the trees),
// flagged far; a near chunk carries every group
TEST(lr_view_far_chunks_carry_the_trees) {
    World& w = viewWorld();
    // the test world has no core world of its own: lend it one for this test
    const auto keepCore = w.map().coreFields;
    if (!keepCore) {
        lr::core::world::Settings cs;
        cs.seed = 5;
        cs.sizeM = w.map().sizeM;
        cs.samples = 128;
        w.map().coreFields = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    }
    struct Restore {
        World& w;
        std::shared_ptr<const lr::core::world::Fields> core;
        ~Restore() { w.map().coreFields = core; }
    } restore{w, keepCore};
    std::ifstream in(kRoot + "/tests/data/landscape/landscape_fixture.json");
    lr::landscape::Settings land = lr::landscape::settingsFromJson(nlohmann::json::parse(in));
    for (auto& L : land.layers) L.art = L.id, L.artHeightM = L.heightMax;   // every layer drawn
    std::set<std::string> canopy;
    for (const auto& L : land.layers)
        if (land.groups[std::size_t(L.group)].id == "canopy") canopy.insert(L.art);
    v::ViewServer server;
    const c2::GroundRules ground = c2::GroundRules::defaults();
    v::LandRules rules;
    rules.ground = &ground;
    rules.landscape = &land;
    rules.landscapeOptions.farNatureMaxLevel = 2;   // off by default since LR-384
    const int mid = int(w.map().sizeM / 2 / v::kChunkCells);
    std::size_t farTrees = 0, nearOther = 0;
    for (int dx = -2; dx <= 2 && farTrees == 0; ++dx) {
        v::Chunk c;
        const std::string& b = server.chunk(w, rules, 1, (mid >> 1) + dx, mid >> 1);
        CHECK(v::decodeChunk(bytesOf(b), b.size(), c));
        for (const auto& t : c.nature) {
            CHECK(canopy.count(c.natureArt[t.art]) == 1);
            CHECK((t.flags & 8) != 0);
            ++farTrees;
        }
    }
    for (int dx = -4; dx <= 4 && nearOther == 0; ++dx) {
        v::Chunk c;
        const std::string& b = server.chunk(w, rules, 0, mid + dx, mid);
        CHECK(v::decodeChunk(bytesOf(b), b.size(), c));
        for (const auto& t : c.nature) {
            CHECK((t.flags & 8) == 0);
            nearOther += canopy.count(c.natureArt[t.art]) == 0;
        }
    }
    std::printf("  far trees %zu, near non-trees %zu\n", farTrees, nearOther);
    CHECK(farTrees > 0);
    CHECK(nearOther > 0);
}

// LR-384: every far chunk (levels 1..6; 3..5 tried) carries the coarse cover worked out from the macro land: the
// fields named, in range, and the far land neither all bald nor all forest
TEST(lr_view_far_chunks_carry_the_cover) {
    World& w = viewWorld();
    const auto keepCore = w.map().coreFields;
    if (!keepCore) {
        lr::core::world::Settings cs;
        cs.seed = 5;
        cs.sizeM = w.map().sizeM;
        cs.samples = 128;
        w.map().coreFields = std::make_shared<const lr::core::world::Fields>(lr::core::world::generate(cs));
    }
    struct Restore {
        World& w;
        std::shared_ptr<const lr::core::world::Fields> core;
        ~Restore() { w.map().coreFields = core; }
    } restore{w, keepCore};
    std::ifstream in(kRoot + "/tests/data/landscape/landscape_fixture.json");
    lr::landscape::Settings land = lr::landscape::settingsFromJson(nlohmann::json::parse(in));
    v::ViewServer server;
    const c2::GroundRules ground = c2::GroundRules::defaults();
    v::LandRules rules;
    rules.ground = &ground;
    rules.landscape = &land;
    const lr::landscape::CoreLandOptions opt;
    const std::size_t k = std::size_t(v::kFieldSamples) * v::kFieldSamples;
    std::size_t wooded = 0, open = 0;
    for (int level = 3; level <= 5; ++level) {   // far enough to skip the tiles' cut heights: quick
        const int n = std::max(1, int(w.map().sizeM / float(v::kChunkCells << level)));
        for (int cy = 0; cy < n; ++cy)
            for (int cx = 0; cx < n; ++cx) {
                v::Chunk c;
                const std::string& b = server.chunk(w, rules, level, cx, cy);
                CHECK(v::decodeChunk(bytesOf(b), b.size(), c));
                CHECK(c.ecoNames == opt.farCoverFields);
                CHECK_EQ(c.eco.size(), c.ecoNames.size() * k);
                for (std::size_t s = 0; s < k && !c.eco.empty(); ++s) {
                    wooded += c.eco[s] > 160;   // forest is the first field
                    open += c.eco[s] < 60;
                }
            }
    }
    std::printf("  far cover: wooded samples %zu, open %zu\n", wooded, open);
    CHECK(wooded > 0);
    CHECK(open > 0);
}

TEST(lr_view_stream_sends_changes_only) {
    World& w = viewWorld();
    v::ViewServer server;
    CHECK(!w.characters().empty());
    if (w.characters().empty()) return;
    // look at the first person: they and their neighbours are in reach
    const Vec2 focus = w.characters().begin()->second.pos;

    auto t0 = std::chrono::steady_clock::now();
    v::Frame k = decoded(v::encodeFrame(server.frame(w, 1, 0, focus.x, focus.y, 1.0f)));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  keyframe: %zu entities, %zu strings, %.2f ms\n", k.entities.size(), k.strings.size(), ms);
    CHECK(k.keyframe);
    CHECK(!k.entities.empty());
    CHECK_EQ(k.stringsBase, 0u);
    for (const auto& e : k.entities) {
        CHECK(!e.removed);
        CHECK_EQ(e.fields, std::uint32_t(v::fieldAll));
        CHECK(e.species < k.strings.size());
    }

    // nothing happened: the next frame says nothing
    v::Frame quiet = decoded(v::encodeFrame(server.frame(w, 1, k.seq, focus.x, focus.y, 1.0f)));
    CHECK(!quiet.keyframe);
    CHECK_EQ(quiet.entities.size(), std::size_t(0));
    CHECK_EQ(quiet.strings.size(), std::size_t(0));

    // someone near walks a few metres and turns: only their place and facing go out
    Character& walker = w.characters().begin()->second;
    walker.pos.x += 3.0;
    walker.facing = {-walker.facing.y, walker.facing.x};
    v::Frame moved = decoded(v::encodeFrame(server.frame(w, 1, quiet.seq, focus.x, focus.y, 1.0f)));
    CHECK(!moved.keyframe);
    std::size_t partial = 0;
    for (const auto& e : moved.entities)
        if (!e.removed && e.fields != v::fieldAll) ++partial;
    CHECK_EQ(moved.entities.size(), std::size_t(1));
    CHECK_EQ(partial, std::size_t(1));
    if (!moved.entities.empty()) {
        CHECK(moved.entities[0].fields & v::fieldPos);
        CHECK(!(moved.entities[0].fields & v::fieldLook));
    }

    // the focus goes far away: everything sent is removed
    v::Frame away = decoded(v::encodeFrame(server.frame(w, 1, moved.seq, focus.x + 5000, focus.y + 5000, 1.0f)));
    std::size_t removed = 0;
    for (const auto& e : away.entities) removed += e.removed ? 1 : 0;
    CHECK(removed > 0);

    // the person the player leads comes in the frame however far the focus is
    {
        const EntityId led = walker.id;
        Command take;
        take.source = "player:5";
        take.type = "take_control";
        take.args = {{"id", led}, {"player", 5}};
        w.applyNow(take);
        v::Frame far = decoded(v::encodeFrame(server.frame(w, 5, 0, focus.x + 5000, focus.y + 5000, 1.0f)));
        CHECK_EQ(far.me, led);
        bool found = false;
        for (const auto& e : far.entities) found = found || (e.id == led && !e.removed && (e.flags & v::flagMe));
        CHECK(found);
        Command release;
        release.source = "player:5";
        release.type = "release_control";
        release.args = {{"player", 5}};
        w.applyNow(release);
    }

    // a lost frame (the client acks an old one): a keyframe again, strings from the start
    v::Frame lost = decoded(v::encodeFrame(server.frame(w, 1, moved.seq, focus.x, focus.y, 1.0f)));
    CHECK(lost.keyframe);
    CHECK_EQ(lost.stringsBase, 0u);

    // another player has a session of their own
    v::Frame other = decoded(v::encodeFrame(server.frame(w, 2, 0, focus.x, focus.y, 1.0f)));
    CHECK(other.keyframe);

    // budget: the frame asked 10 times a second (a delta) well under a millisecond; a keyframe
    // (a client joins or lost a frame) a few
    std::uint64_t seq = server.frame(w, 3, 0, focus.x, focus.y, 1.0f).seq;
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) seq = server.frame(w, 3, seq, focus.x, focus.y, 1.0f).seq;
    const double delta = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50.0;
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) server.frame(w, 4, 0, focus.x, focus.y, 1.0f);
    const double key = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10.0;
    std::printf("  frame build: delta %.3f ms, keyframe %.3f ms (%zu people, %zu things in the world)\n", delta, key,
                w.characters().size(), w.objects().size());
    CHECK(delta < 5.0);
    CHECK(key < 30.0);
}

