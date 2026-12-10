// LR-310 (U5 of epic LR-305): the natural caves (src/sim/cave_gen, content/world/caves.json):
// the rules hang together, caves come from the seed and the rock and are the same every time,
// a karst belt has many more of them than the steppe, they lie under the loose ground and stand
// by their rock's span, one walks into an adit from the surface, the geology reads them as air
// without saving anything, and a creature with a den settles in a hall by itself.
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/cave_gen.hpp"
#include "sim/collapse.hpp"
#include "sim/under_nav.hpp"
#include "sim/underground.hpp"
#include "sim/world.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

#define CHECK_NEAR(a, b, eps) CHECK(std::abs((a) - (b)) <= (eps))

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& caveContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World caveWorld(std::uint64_t seed = 11) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    return makeTestWorld(caveContent(), cfg, seed);
}

// the belt as if the map lay in it (its bedrock follows), the cave cache made anew
void asBelt(World& w, const std::string& belt) {
    w.underground().beltKnown = true;
    w.underground().belt = belt;
    w.underground().caves.reset();
}

std::vector<const CaveSite*> allCaves(const World& w) {
    return cavesNear(w, w.settlements().begin()->second.center, 1200.0);
}

const CaveSite* caveWith(const World& w, const std::string& mouth) {
    for (const CaveSite* c : allCaves(w))
        if (c->mouth == mouth) return c;
    return nullptr;
}

} // namespace

TEST(lr_caves_rules_hang_together) {
    World w = caveWorld();
    const UnderConfig& cfg = underConfig(w);
    const Json j = loadJsonFile(kRoot + "/content/world/caves.json");
    CHECK(j.value("cell_m", 0.0) >= 16.0);
    CHECK(!j["kinds"].empty());
    for (const auto& k : j["kinds"]) {
        CHECK(!k["host"].empty());
        for (const auto& h : k["host"]) CHECK(cfg.idOf(h.get<std::string>()) > 0);
        CHECK(k["radius_m"][0].get<double>() <= k["radius_m"][1].get<double>());
        CHECK(k["chance"].get<double>() > 0.0 && k["chance"].get<double>() <= 1.0);
    }
    for (const auto& [b, v] : j["belts"].items()) CHECK(cfg.belts.count(b) == 1);
}

TEST(lr_caves_come_from_the_seed_and_the_rock) {
    World a = caveWorld(), b = caveWorld();
    asBelt(a, "mediterranean");
    asBelt(b, "mediterranean");
    const std::vector<const CaveSite*> ca = allCaves(a), cb = allCaves(b);
    CHECK(!ca.empty());
    CHECK_EQ(ca.size(), cb.size());
    for (std::size_t i = 0; i < ca.size() && i < cb.size(); ++i) {
        CHECK_EQ(ca[i]->parts.size(), cb[i]->parts.size());
        CHECK_EQ(ca[i]->mouth, cb[i]->mouth);
        CHECK_NEAR(ca[i]->parts.front().ax, cb[i]->parts.front().ax, 1e-9);
    }
    // limestone of the Middle Sea is karst; the steppe's sandstone has few hollows
    World s = caveWorld();
    asBelt(s, "steppe");
    const std::size_t steppe = allCaves(s).size();
    std::printf("  caves: mediterranean %zu, steppe %zu\n", ca.size(), steppe);
    CHECK(ca.size() >= 4 * std::max<std::size_t>(1, steppe));
    for (const CaveSite* c : ca) CHECK(c->kind == "karst" || c->kind == "fissure");
}

TEST(lr_caves_lie_in_the_rock_and_read_as_air) {
    World w = caveWorld();
    asBelt(w, "mediterranean");
    const UnderConfig& cfg = underConfig(w);
    int halls = 0;
    for (const CaveSite* c : allCaves(w))
        for (const CaveHall& h : c->halls) {
            ++halls;
            const UnderColumn col = underColumn(w, h.at);
            CHECK(h.z < col.looseEndZ);   // under the loose ground
            const VoxPos in = voxelOf(h.at, h.floorZ + 0.25);
            CHECK_EQ(baseVoxel(w, in), 0);
            CHECK(cfg.mat(baseVoxel(w, {in.x, in.y, in.z - 1})).solid);   // a floor to stand on
        }
    CHECK(halls > 0);
    CHECK(w.underground().chunks.empty());   // reading saves nothing
    CHECK(w.underground().toJson()["chunks"].empty());
}

TEST(lr_caves_stand_by_their_rock) {
    World w = caveWorld();
    asBelt(w, "mediterranean");
    int watched = 0;
    for (const CaveSite* c : allCaves(w)) {
        if (watched > 6) break;
        for (const CaveHall& h : c->halls) {
            const VoxPos v = voxelOf(h.at, h.floorZ + 0.25);
            for (const RoofLoad& l : roofLoads(w, v.x / kVoxChunk, v.y / kVoxChunk, v.z / kVoxChunk))
                if (l.roof.z * kVoxM < underColumn(w, h.at).looseEndZ - 1.0) CHECK(l.overload <= 1.0);
            ++watched;
        }
    }
    CHECK(watched > 0);
}

TEST(lr_caves_walk_in_by_the_adit) {
    World w = caveWorld();
    asBelt(w, "mediterranean");
    const CaveSite* c = caveWith(w, "adit");
    CHECK(c != nullptr);
    if (!c) return;
    const CaveHall& h = c->halls.front();
    std::vector<WayPoint> way;
    const Place out{c->mouthAt, false, 0.0}, in{h.at, true, h.floorZ};
    CHECK(underWay(w, out, in, way));
    CHECK(!way.empty());
    std::vector<WayPoint> back;
    CHECK(underWay(w, in, out, back));
}

TEST(lr_caves_a_creature_settles_in_a_hall) {
    World w = caveWorld();
    asBelt(w, "mediterranean");
    const SpeciesDef* sp = w.content().speciesOf("cave_spider");
    CHECK(sp != nullptr);
    if (!sp) return;
    CHECK(!sp->den.in.empty());
    const CaveSite* c = caveWith(w, "adit");
    CHECK(c != nullptr);
    if (!c) return;
    const CaveHall& h = c->halls.front();
    auto spawn = [&](Vec2 at) {
        Character a;
        a.species = "cave_spider";
        a.group = 2;
        a.den = at;
        a.pos = at;
        a.needs["hunger"] = 0.9;
        return w.addCharacter(std::move(a)).id;
    };
    const EntityId one = spawn({h.at.x + 30.0, h.at.y});
    animalsDaily(w);
    Character* s = w.character(one);
    CHECK(s->denUnder);
    bool aHall = false;   // the den is an open hall it may take
    for (const DenPlace& d : densNear(w, s->den, 1.0))
        aHall = aHall || (d.open && std::abs(d.floorZ - s->denZ) < 1e-9 && dist(d.mouthAt, s->denMouth) < 1e-9);
    CHECK(aHall);
    // under the ground only at home in its hall; out on the surface otherwise
    AnimalTick tick;
    int under = 0;
    for (int i = 0; i < 300; ++i) {
        if (i % 3 == 2) w.step();   // LR-335: new ticks (the wander roll is per tick: one tick alone is a coin toss on the id)
        animalThink(w, *s, tick);
        if (s->under) {
            ++under;
            CHECK(dist(s->pos, s->den) < 0.01);
            CHECK_NEAR(s->floorZ, s->denZ, 1e-9);
        }
    }
    std::printf("  spider under the ground %d of 300 ticks\n", under);
    CHECK(under > 0);
    // the den round trips a save
    const Json j = *s;
    Character back = j.get<Character>();
    CHECK(back.denUnder);
    CHECK_NEAR(back.denMouth.x, s->denMouth.x, 1e-9);
    CHECK_NEAR(back.denZ, s->denZ, 1e-9);
    // another group of another kind does not take the same hall
    const EntityId two = spawn({h.at.x - 30.0, h.at.y});
    w.character(two)->species = "basilisk";
    animalsDaily(w);
    const Character* t = w.character(two);
    CHECK(!t->denUnder || dist(t->den, w.character(one)->den) > 1.0);
}


// --- the hollows people cut (sim/under_works) ----------------------------------------------

namespace {

EntityId village(const World& w) { return w.settlements().begin()->first; }

const UnderWork* cryptOf(const World& w, EntityId sid) {
    for (const UnderWork* x : underWorksOf(w, sid))
        if (x->kind == "crypt" && !x->past) return x;
    return nullptr;
}

} // namespace

TEST(lr_works_crypts_by_the_ways_stand_and_take_the_dead) {
    for (const char* form : {"hypogeum", "barrow", "kurgan"}) {
        World w = caveWorld();
        const EntityId sid = village(w);
        CHECK(underCutCrypt(w, sid, form));
        const UnderWork* c = cryptOf(w, sid);
        CHECK(c != nullptr);
        if (!c) continue;
        CHECK(!c->slots.empty());
        std::printf("  %s: floor %.1f m under the surface, %zu places, mouth %.0f m off\n", form,
                    underSurfaceZ(w, c->at) - c->floorZ, c->slots.size(), dist(c->at, c->mouthAt));
        // one walks down the dromos into it and back
        std::vector<WayPoint> way;
        CHECK(underWay(w, {c->mouthAt, false, 0.0}, {c->at, true, c->floorZ}, way));
        // it stands
        for (int i = 0; i < 48; ++i) CHECK(underPhysicsPass(w).empty());
        // the settlement's graves go into it, one a place, then onto the surface
        Character by;
        by.status.settlement = sid;
        const std::size_t n = c->slots.size();
        for (std::size_t i = 0; i < n; ++i) {
            WorldObject g;
            g.type = "grave";
            CHECK(placeInWork(w, by, g));
            CHECK(g.under);
            CHECK(dist(g.pos, c->at) < 4.0);
        }
        WorldObject g;
        g.type = "grave";
        CHECK(!placeInWork(w, by, g));
        WorldObject other;
        other.type = "hearth";
        CHECK(!placeInWork(w, by, other));
    }
}

TEST(lr_works_traces_of_the_past_and_a_crypt_for_its_dead) {
    World w = caveWorld();
    w.moduleState("ways")["years"] = 300;
    underWorksDaily(w);
    const std::size_t first = w.underground().works.size();
    int past = 0, mines = 0;
    for (const UnderWork& x : w.underground().works) {
        past += x.past ? 1 : 0;
        mines += x.kind == "mine" ? 1 : 0;
        CHECK(dist(x.mouthAt, x.at) < 80.0);
    }
    std::printf("  works %zu: of the past %d, mines %d\n", first, past, mines);
    CHECK(past > 0);
    underWorksDaily(w);   // once
    CHECK_EQ(w.underground().works.size(), first);
    // they come back from the save
    Underground u;
    u.fromJson(w.underground().toJson());
    CHECK_EQ(u.works.size(), first);
    CHECK_EQ(u.worked.size(), w.underground().worked.size());
    // a young world has no past to find
    World y = caveWorld();
    underWorksDaily(y);
    for (const UnderWork& x : y.underground().works) CHECK(!x.past);
}

TEST(lr_works_the_dead_kind_lies_in_a_crypt) {
    World w = caveWorld();
    const EntityId sid = village(w);
    CHECK(underCutCrypt(w, sid, "hypogeum"));
    const UnderWork* c = cryptOf(w, sid);
    if (!c) return;
    Character a;
    a.species = "mummy";
    a.group = 1;
    a.den = {c->at.x + 50.0, c->at.y};
    a.pos = a.den;
    const EntityId id = w.addCharacter(std::move(a)).id;
    animalsDaily(w);
    const Character* m = w.character(id);
    CHECK(m->denUnder);
    CHECK(dist(m->den, c->at) < 1.0);
}
