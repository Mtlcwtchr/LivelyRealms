// LR-308 (epic LR-305): digging the underground (src/sim/underground_dig). A dig is marked by
// the command under_dig; the act dig_out takes it layer by layer as far as the tool in hand
// reaches (hands and a spade for loose ground, a hammer for rock), the dug ground goes to the
// digger's hands, shore_up stands a timber post the vault physics reads, the plan is saved,
// and a household goes on with its own dig by itself.
#include <cstdio>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/underground.hpp"
#include "sim/underground_dig.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& digContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World digWorld() {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(digContent(), cfg, 11);
    installAi(w);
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

Character* anAdult(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.status.family != kNone) return &c;
    return nullptr;
}

Vec2 nearVillage(const World& w) {
    Vec2 c = w.settlements().begin()->second.center;
    return {c.x + 30.0, c.y + 30.0};
}

int emptyIn(const World& w, const DigPlan& d) {
    int n = 0;
    for (long long i = 0; i < d.total(); ++i)
        if (!voxelSolid(w, d.at(i))) ++n;
    return n;
}

// the depth under the surface where loose ground ends and rock begins
double rockDepth(const World& w, Vec2 p) {
    const UnderColumn col = underColumn(w, p);
    return col.surfaceZ - col.looseEndZ;
}

} // namespace

TEST(lr_dig_cellar_by_hand) {
    World w = digWorld();
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    CHECK_EQ(w.applyNow(playerCmd("take_control", {{"id", me->id}})).result, std::string("ok"));
    me->inventory.clear();
    const Vec2 at = nearVillage(w);
    // a shallow cellar 1 x 1 m, 1 m tall from 1 m down: soil and loose ground only
    const Command r = w.applyNow(playerCmd(
        "under_dig", {{"x", at.x}, {"y", at.y}, {"depth_m", 1.0}, {"w_m", 1.0}, {"l_m", 1.0}, {"h_m", 1.0}, {"kind", "cellar"}}));
    CHECK_EQ(r.result, std::string("ok"));
    const EntityId site = r.args.value("object", kNone);
    CHECK(w.object(site) && w.object(site)->type == "dig_site");
    CHECK(w.object(site)->ownerFamily == me->status.family);
    CHECK(me->knownObjects.count(site) == 1);
    const DigPlan d = w.underground().digs.at(site);
    CHECK_EQ(d.total(), 8LL);
    // the act through the AI: perform
    CHECK_EQ(w.applyNow(playerCmd("perform", {{"id", me->id}, {"interaction", "dig_out"}, {"target", site}})).result,
             std::string("ok"));
    for (int i = 0; i < 40 && w.underground().digs.count(site) && w.underground().digs.at(site).done == 0; ++i) w.step();
    CHECK(!w.underground().digs.count(site) || w.underground().digs.at(site).done > 0);
    // by hand to the end
    for (int i = 0; i < 20 && w.underground().digs.count(site) && w.underground().digs.at(site).done < 8; ++i)
        digWork(w, *me, *w.object(site));
    CHECK_EQ(emptyIn(w, d), 8);
    std::printf("  dug by hand, in hand:");
    for (const auto& [k, v] : me->inventory) std::printf(" %s=%d", k.c_str(), v);
    std::printf("\n");
    // a finished dig's site goes
    digTick(w);
    CHECK(!w.underground().digs.count(site));
    CHECK(w.object(site) == nullptr);
}

TEST(lr_dig_rock_needs_a_tool) {
    World w = digWorld();
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    me->inventory.clear();
    const Vec2 at = nearVillage(w);
    const double rock = rockDepth(w, at);
    std::printf("  rock from %.1f m down\n", rock);
    // a box wholly in rock, a metre under where it begins
    const UnderColumn col = underColumn(w, at);
    VoxPos lo = voxelOf(at, col.looseEndZ - 2.0);
    const EntityId site = planDig(w, me->status.family, lo, {lo.x + 1, lo.y + 1, lo.z + 1}, "mine", at);
    CHECK(site != kNone);
    if (site == kNone) return;
    const int m = voxelMat(w, lo);
    CHECK(underConfig(w).mat(m).hard > 2);
    CHECK_EQ(digPower(w, *me, m), 0.0);
    CHECK_EQ(digValue(w, *me, "work"), 0.0);   // no one goes for it bare-handed
    CHECK_EQ(digValue(w, *me, "sites"), 1.0);
    bool blocked = false;
    CHECK_EQ(digWork(w, *me, *w.object(site), &blocked), 0);
    CHECK(blocked);
    me->inventory["hammer"] = 1;
    const double byHammer = digPower(w, *me, m);
    CHECK(byHammer > 0.0);
    CHECK_EQ(digValue(w, *me, "work"), 1.0);
    // the pickaxe is the tool for rock: it does more than the hammer
    me->inventory["pickaxe"] = 1;
    CHECK(digPower(w, *me, m) > byHammer);
    me->inventory.erase("pickaxe");
    int dug = 0;
    for (int i = 0; i < 40 && w.underground().digs.at(site).done < 8; ++i) dug += digWork(w, *me, *w.object(site), &blocked);
    CHECK_EQ(dug, 8);
    // 8 voxels = 1 m3: the rock's yield comes out whole
    const std::string& y = underConfig(w).mat(m).yields;
    if (!y.empty() && underConfig(w).mat(m).perM3 >= 1.0) CHECK(me->has(y) >= 1);
}

TEST(lr_dig_refuses_bad_plans) {
    World w = digWorld();
    const Vec2 at = nearVillage(w);
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - 30.0);
    std::string why;
    CHECK_EQ(planDig(w, kNone, lo, {lo.x + 40, lo.y + 40, lo.z + 40}, "mine", at, &why), kNone);
    CHECK_EQ(why, std::string("too_big"));
    // the air above the ground has nothing to dig
    VoxPos air = voxelOf(at, underSurfaceZ(w, at) + 5.0);
    CHECK_EQ(planDig(w, kNone, air, {air.x + 1, air.y + 1, air.z + 1}, "pit", at, &why), kNone);
    CHECK_EQ(why, std::string("nothing_to_dig"));
}

TEST(lr_dig_shore_up_stands_a_post) {
    World w = digWorld();
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    me->inventory.clear();
    const Vec2 at = nearVillage(w);
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - 3.0);
    // one column 4 voxels (2 m) tall, roof left above
    const EntityId site = planDig(w, me->status.family, lo, {lo.x, lo.y, lo.z + 3}, "tunnel", at);
    CHECK(site != kNone);
    if (site == kNone) return;
    me->inventory["hammer"] = 1;
    for (int i = 0; i < 20 && w.underground().digs.at(site).done < 4; ++i) digWork(w, *me, *w.object(site));
    CHECK(!voxelSolid(w, lo));
    CHECK(!shoreUp(w, *me, *w.object(site)));   // no logs
    me->inventory["log"] = 3;
    CHECK(shoreUp(w, *me, *w.object(site)));
    const int timber = underConfig(w).idOf("timber");
    for (int z = 0; z < 4; ++z) CHECK_EQ(voxelMat(w, {lo.x, lo.y, lo.z + z}), timber);
    CHECK_EQ(me->has("log"), 1);   // 2 m: two logs
}

TEST(lr_dig_plan_survives_a_save) {
    World w = digWorld();
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    me->inventory.clear();
    const Vec2 at = nearVillage(w);
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - 2.0);
    const EntityId site = planDig(w, me->status.family, lo, {lo.x + 3, lo.y + 3, lo.z + 3}, "cellar", at);
    CHECK(site != kNone);
    if (site == kNone) return;
    digWork(w, *me, *w.object(site));
    const DigPlan a = w.underground().digs.at(site);
    Underground u;
    u.fromJson(w.underground().toJson());
    CHECK(u.digs.count(site) == 1);
    const DigPlan& b = u.digs.at(site);
    CHECK_EQ(b.done, a.done);
    CHECK_EQ(b.kind, a.kind);
    CHECK_EQ(b.family, a.family);
    CHECK(b.lo.x == a.lo.x && b.lo.y == a.lo.y && b.lo.z == a.lo.z);
    CHECK(b.hi.x == a.hi.x && b.hi.y == a.hi.y && b.hi.z == a.hi.z);
    CHECK_EQ(b.carry.size(), a.carry.size());
}

// A household with a dig of its own goes on with it by itself (the goal dig).
TEST(lr_dig_household_works_its_dig) {
    World w = digWorld();
    Character* me = anAdult(w);
    CHECK(me);
    if (!me) return;
    const Vec2 at{me->pos.x + 4.0, me->pos.y + 4.0};
    VoxPos lo = voxelOf(at, underSurfaceZ(w, at) - 1.5);
    const EntityId site = planDig(w, me->status.family, lo, {lo.x + 3, lo.y + 3, lo.z + 2}, "cellar", at);
    CHECK(site != kNone);
    if (site == kNone) return;
    w.run(2 * kTicksPerDay);
    const long long done = w.underground().digs.count(site) ? w.underground().digs.at(site).done : 48;
    std::printf("  household dug %lld of 48 in two days\n", done);
    CHECK(done > 0);
}
