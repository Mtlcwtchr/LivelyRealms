// LR-309 (epic LR-305): people and things under the ground (src/sim/under_nav). A stepped
// trench leads down to a chamber in the rock: the way goes in by the steps and out again, a
// wall shuts it, a ladder shaft is a way too; a person sent for a thing in the chamber walks
// down to it and does the act there, and the save keeps who is under; a fall hits the person
// under it, the buried choke unless dug out.
#include <cstdio>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/collapse.hpp"
#include "sim/under_nav.hpp"
#include "sim/underground.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& navContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World navWorld(bool ai) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(navContent(), cfg, 11);
    if (ai) installAi(w);
    return w;
}

Command playerCmd(const std::string& type, Json args) {
    Command c;
    c.source = "player:1";
    c.type = type;
    c.args = std::move(args);
    c.args["player"] = 1;
    return c;
}

Vec2 spot(const World& w) {
    Vec2 c = w.settlements().begin()->second.center;
    return {c.x + 40.0, c.y + 40.0};
}

struct Mine {
    VoxPos top;        // the trench's first step
    VoxPos chamber;    // the chamber's floor voxel, its middle
    double floorZ = 0.0;
};

// a trench of `steps` voxels along +x, a voxel down each, 2 wide, open to the sky; at its
// end a 4 x 4 chamber 4 voxels tall in the rock
Mine digMine(World& w, Vec2 at, int steps) {
    Mine m;
    const VoxPos o = voxelOf(at, 0.0);
    const int fz0 = surfaceVoxZ(w, o.x, o.y) - 1;
    int fz = fz0;
    for (int i = 0; i < steps; ++i) {
        const int x = o.x + i;
        const int sz = std::max(surfaceVoxZ(w, x, o.y), surfaceVoxZ(w, x, o.y + 1));
        fz = fz0 - i;
        digBox(w, {x, o.y, fz}, {x, o.y + 1, std::max(sz, fz0 + 1) + 1});
        if (i == 0) m.top = {x, o.y, fz};
    }
    const int cx = o.x + steps;
    digBox(w, {cx, o.y - 1, fz}, {cx + 3, o.y + 2, fz + 3});
    m.chamber = {cx + 2, o.y + 1, fz};
    m.floorZ = fz * kVoxM;
    return m;
}

Character* anAdult(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.status.family != kNone) return &c;
    return nullptr;
}

} // namespace

TEST(lr_unav_way_down_the_steps_and_out) {
    World w = navWorld(false);
    const Vec2 at = spot(w);
    const Mine m = digMine(w, at, 18);
    const Place surface{{at.x - 3.0, at.y + 0.5}, false, 0.0};
    const Place down{voxelCentreXY(m.chamber), true, m.floorZ};
    std::printf("  chamber floor %.1f m under the surface\n", underSurfaceZ(w, down.xy) - m.floorZ);
    CHECK(underFloor(w, m.chamber));
    std::vector<WayPoint> way;
    CHECK(underWay(w, surface, down, way));
    CHECK(way.size() > 18);
    CHECK(!way.front().under);   // across the surface to the mouth first
    for (std::size_t i = 2; i < way.size(); ++i) {
        CHECK(way[i].under);
        CHECK(std::abs(way[i].z - way[i - 1].z) <= kVoxM + 1e-9);   // a step at a time
    }
    // walk it
    Character c;
    c.pos = surface.xy;
    int guard = 0;
    while (!walkWay(c, way, 0.7) && ++guard < 1000) {
    }
    CHECK(c.under);
    CHECK(std::abs(c.floorZ - m.floorZ) < 1e-6);
    CHECK(dist(c.pos, down.xy) < 1e-6);
    // and out again
    CHECK(underWay(w, placeOf(c), surface, way));
    CHECK(!way.back().under);
    guard = 0;
    while (!walkWay(c, way, 0.7) && ++guard < 1000) {
    }
    CHECK(!c.under);
    CHECK(dist(c.pos, surface.xy) < 1e-6);
    // the same level, and not
    CHECK(sameLevel(down, Place{down.xy, true, m.floorZ + 0.5}));
    CHECK(!sameLevel(down, surface));
}

TEST(lr_unav_a_wall_shuts_the_way) {
    World w = navWorld(false);
    const Vec2 at = spot(w);
    const Mine m = digMine(w, at, 18);
    // brick up the chamber's mouth
    const int x = m.chamber.x - 2;
    fillBox(w, {x, m.chamber.y - 2, m.chamber.z}, {x, m.chamber.y + 1, m.chamber.z + 4}, underConfig(w).idOf("masonry"));
    std::vector<WayPoint> way;
    CHECK(!underWay(w, {{at.x - 3.0, at.y}, false, 0.0}, {voxelCentreXY(m.chamber), true, m.floorZ}, way));
}

TEST(lr_unav_ladder_shaft) {
    World w = navWorld(false);
    const Vec2 at = spot(w);
    const VoxPos o = voxelOf(at, 0.0);
    const int sz = surfaceVoxZ(w, o.x, o.y);
    const int bottom = sz - 20;
    // a shaft a voxel square with a ladder, a chamber at its foot
    digBox(w, {o.x, o.y, bottom}, {o.x, o.y, sz + 1});
    fillBox(w, {o.x, o.y, bottom}, {o.x, o.y, sz - 1}, underConfig(w).idOf("ladder"));
    digBox(w, {o.x + 1, o.y - 1, bottom}, {o.x + 4, o.y + 2, bottom + 3});
    const Place down{voxelCentreXY({o.x + 3, o.y, bottom}), true, bottom * kVoxM};
    std::vector<WayPoint> way;
    CHECK(underWay(w, {{at.x - 2.0, at.y}, false, 0.0}, down, way));
    int climbs = 0;
    for (std::size_t i = 1; i < way.size(); ++i)
        if (way[i].under && way[i - 1].under && dist(way[i].xy, way[i - 1].xy) < 1e-9) ++climbs;
    std::printf("  shaft: %zu points, %d rungs\n", way.size(), climbs);
    CHECK(climbs >= 18);
}

// A person sent for stones in the chamber walks down and picks them up there.
TEST(lr_unav_person_fetches_from_the_chamber) {
    World w = navWorld(true);
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    CHECK_EQ(w.applyNow(playerCmd("take_control", {{"id", me->id}})).result, std::string("ok"));
    const Vec2 at{me->pos.x + 6.0, me->pos.y};
    const Mine m = digMine(w, at, 18);
    WorldObject o;
    o.type = "loose_stones";
    o.pos = voxelCentreXY(m.chamber);
    o.stock["stone"] = 3;
    o.under = true;
    o.floorZ = m.floorZ;
    const EntityId stones = w.addObject(o).id;
    me->knownObjects.insert(stones);
    const int had = me->has("stone");
    CHECK_EQ(w.applyNow(playerCmd("perform", {{"id", me->id}, {"interaction", "pick_up_stone"}, {"target", stones}})).result,
             std::string("ok"));
    bool wentDown = false;
    for (int i = 0; i < 120 && me->has("stone") == had; ++i) {
        w.step();
        wentDown = wentDown || me->under;
    }
    std::printf("  stones %d -> %d, under %d at %.1f m\n", had, me->has("stone"), me->under ? 1 : 0, me->floorZ);
    CHECK(wentDown);
    CHECK(me->has("stone") > had);
    CHECK(me->under);
    CHECK(std::abs(me->floorZ - m.floorZ) < 0.6);
    // the save keeps who is under and what lies there
    Json cj = *me;
    Character back = cj.get<Character>();
    CHECK(back.under);
    CHECK(std::abs(back.floorZ - me->floorZ) < 1e-9);
    Json oj = *w.object(stones);
    WorldObject ob = oj.get<WorldObject>();
    CHECK(ob.under);
    CHECK(std::abs(ob.floorZ - m.floorZ) < 1e-9);
    // a person on the surface is not under, and saves no height
    Character plain;
    Json pj = plain;
    CHECK(!pj.contains("under_z"));
}

// A fall hits the one under it; buried, one chokes unless dug out.
TEST(lr_unav_cave_in_hits_and_buries) {
    World w = navWorld(false);
    const Vec2 at = spot(w);
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - 14.0);
    digBox(w, lo, {lo.x + 19, lo.y + 19, lo.z + 3});   // 10 x 10 m: it falls
    // people across the hall's middle
    std::vector<EntityId> under;
    for (int i = 0; i < 6; ++i) {
        Character* c = nullptr;
        int k = 0;
        for (auto& [id, ch] : w.characters())
            if (!ch.isAnimal() && ch.body.alive && k++ == i) c = &ch;
        if (!c) break;
        c->pos = voxelCentreXY({lo.x + 7 + i, lo.y + 10, lo.z});
        c->under = true;
        c->floorZ = lo.z * kVoxM;
        c->body.health = 1.0;
        under.push_back(c->id);
    }
    std::vector<Collapse> fell;
    for (int h = 0; h < 96 && fell.empty(); ++h) fell = underPhysicsPass(w);
    CHECK(!fell.empty());
    underPeople(w, fell);
    int hurt = 0, buried = 0;
    for (EntityId id : under) {
        if (w.character(id)->body.health < 1.0) ++hurt;
        if (underBuried(w, id)) ++buried;
    }
    std::printf("  of %zu under the hall: %d hurt, %d buried\n", under.size(), hurt, buried);
    CHECK(hurt > 0);
    CHECK(buried > 0);
    // dig one out: free; leave another: chokes
    EntityId dug = kNone, left = kNone;
    for (EntityId id : under)
        if (underBuried(w, id) && w.character(id)->body.alive) (dug == kNone ? dug : left) = id;
    if (dug != kNone) {
        const VoxPos v = standVoxel(placeOf(*w.character(dug)));
        digBox(w, {v.x, v.y, v.z}, {v.x, v.y, v.z + 3});
    }
    if (left != kNone) w.underground().buried[left] = w.now() - 7 * (kTicksPerDay / 24);
    underPeople(w, {});
    if (dug != kNone) CHECK(!underBuried(w, dug));
    if (left != kNone) {
        CHECK(!w.character(left)->body.alive);
        CHECK_EQ(w.character(left)->body.causeOfDeath, std::string("buried"));
    }
    // the buried are saved
    Underground u;
    u.fromJson(w.underground().toJson());
    CHECK_EQ(u.buried.size(), w.underground().buried.size());
}
