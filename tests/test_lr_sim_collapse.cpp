// LR-307 (epic LR-305): the vault physics of the underground (src/sim/collapse): a narrow
// tunnel stands for good, a wide hall cut without supports cracks and falls in on a set hour
// with rubble on its floor, timber posts keep the same hall standing, a shallow hall lets the
// surface sink, and the same digging falls the same way across a save.
#include <string>

#include "framework.hpp"
#include "sim/collapse.hpp"
#include "sim/underground.hpp"
#include "sim/world_fields.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& vaultContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World vaultWorld() {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    return makeTestWorld(vaultContent(), cfg, 11);
}

// a spot away from the village (its buildings stand on the flat)
Vec2 spot(const World& w) {
    Vec2 c = w.settlements().begin()->second.center;
    return {c.x + 40.0, c.y + 40.0};
}

// an empty box w x l voxels, h tall, its floor `depthM` under the surface
VoxPos hall(World& w, Vec2 at, int wx, int ly, int h, double depthM) {
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - depthM);
    digBox(w, lo, {lo.x + wx - 1, lo.y + ly - 1, lo.z + h - 1});
    return lo;
}

int passesUntilFall(World& w, int maxPasses, std::vector<Collapse>* got = nullptr) {
    for (int i = 1; i <= maxPasses; ++i) {
        std::vector<Collapse> c = underPhysicsPass(w);
        if (!c.empty()) {
            if (got) *got = c;
            return i;
        }
    }
    return -1;
}

} // namespace

TEST(lr_vault_narrow_tunnel_stands) {
    World w = vaultWorld();
    VoxPos lo = hall(w, spot(w), 2, 16, 4, 12.0);   // 1 m wide, 8 m long, 2 m tall
    for (const RoofLoad& l : roofLoads(w, lo.x / kVoxChunk, lo.y / kVoxChunk, lo.z / kVoxChunk))
        CHECK(l.overload <= 1.0);
    CHECK_EQ(passesUntilFall(w, 24 * 10), -1);
    CHECK(w.underground().watch.empty());   // nothing overloaded: the physics rests
}

TEST(lr_vault_wide_hall_falls_in_with_rubble) {
    World w = vaultWorld();
    const UnderConfig& cfg = underConfig(w);
    VoxPos lo = hall(w, spot(w), 20, 20, 4, 14.0);   // 10 x 10 m, 2 m tall
    std::vector<Collapse> fell;
    int hour = passesUntilFall(w, 96, &fell);
    CHECK(hour > 1);   // it cracks first: never at once
    CHECK(hour > 0);
    int rubble = 0;
    for (const Collapse& c : fell) rubble += c.rubble;
    CHECK(rubble > 0);
    // rubble lies on the floor near the middle
    bool onFloor = false;
    for (int x = lo.x + 6; x <= lo.x + 14 && !onFloor; ++x)
        for (int y = lo.y + 6; y <= lo.y + 14 && !onFloor; ++y)
            onFloor = voxelMat(w, {x, y, lo.z}) == cfg.idOf("rubble");
    CHECK(onFloor);
    bool told = false;
    for (const auto& e : w.chronicleLog()) told = told || e.type == "under_collapse";
    CHECK(told);
    // the same digging falls on the same hour
    World w2 = vaultWorld();
    hall(w2, spot(w2), 20, 20, 4, 14.0);
    CHECK_EQ(passesUntilFall(w2, 96), hour);
}

TEST(lr_vault_timber_posts_hold_the_hall) {
    World w = vaultWorld();
    const UnderConfig& cfg = underConfig(w);
    VoxPos lo = hall(w, spot(w), 20, 20, 4, 14.0);
    int timber = cfg.idOf("timber");
    CHECK(timber > 0);
    for (int y = lo.y + 3; y < lo.y + 20; y += 4)
        for (int x = lo.x + 3; x < lo.x + 20; x += 4) fillBox(w, {x, y, lo.z}, {x, y, lo.z + 3}, timber);
    int cx = lo.x / kVoxChunk, cy = lo.y / kVoxChunk, cz = lo.z / kVoxChunk;
    double worst = 0.0;
    for (const RoofLoad& l : roofLoads(w, cx, cy, cz)) worst = std::max(worst, l.overload);
    CHECK(worst <= 1.0);
    CHECK_EQ(passesUntilFall(w, 96), -1);
}

TEST(lr_vault_shallow_hall_sinks_the_surface) {
    World w = vaultWorld();
    Vec2 at = spot(w);
    hall(w, at, 12, 12, 3, 3.0);   // 6 x 6 m, floor 3 m down: a roof of soil
    std::vector<Collapse> fell;
    CHECK(passesUntilFall(w, 48, &fell) > 0);
    bool sank = false;
    for (const Collapse& c : fell) sank = sank || c.sank;
    CHECK(sank);
    CHECK(groundAt(w, {at.x + 3.0, at.y + 3.0}) < 0.0);
}

TEST(lr_vault_cracks_carry_over_a_save) {
    World a = vaultWorld();
    hall(a, spot(a), 20, 20, 4, 14.0);
    for (int i = 0; i < 2; ++i) CHECK(underPhysicsPass(a).empty());
    CHECK(!a.underground().watch.empty());
    World b = vaultWorld();
    b.loadJson(a.toJson());
    CHECK_EQ(b.stateHash(), a.stateHash());
    int ha = passesUntilFall(a, 96), hb = passesUntilFall(b, 96);
    CHECK(ha > 0);
    CHECK_EQ(ha, hb);
    CHECK_EQ(a.stateHash(), b.stateHash());
}
