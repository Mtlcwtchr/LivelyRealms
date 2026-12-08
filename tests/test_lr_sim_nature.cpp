// LR-200: living nature: what the 2D client draws (trees, stones, shrubs, the
// thick grass) becomes a sim object when one turns to it (nature_claim), the
// acts of its type work on it, spent it leaves the world for good (a stump
// stays), and the grid tells the client what to drop and what to draw.

#include <cmath>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "framework.hpp"
#include "client2d/grid2d.hpp"
#include "client2d/nature_src.hpp"
#include "sim/act_info.hpp"
#include "sim/ai.hpp"
#include "sim/nature.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const Content& real() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World natureWorld() {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(real(), cfg, 7);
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

// A free spot well away from the village and its things.
Vec2 openGround(const World& w) {
    Vec2 c{};
    for (const auto& [id, s] : w.settlements())
        if (s.full()) c = s.center;
    return {c.x + 300.0, c.y + 300.0};
}

const Json* thingIn(const Json& grid, EntityId id) {
    for (const auto& t : grid["things"])
        if (t[0].get<EntityId>() == id) return &t;
    return nullptr;
}

} // namespace

// Every rule of content/world/nature.json names an object of the content with acts on it.
TEST(lr_sim_nature_rules_have_objects_and_acts) {
    World w = natureWorld();
    const NatureConfig& cfg = natureConfig(w);
    CHECK(cfg.rules.size() > 10);
    CHECK(cfg.warnings.empty());
    int objects = 0;
    for (const auto& r : cfg.rules) {
        if (r.none) continue;
        ++objects;
        CHECK(w.content().objects.count(r.object) == 1);
        CHECK(!actsOnObject(w.content(), r.object).empty());
    }
    CHECK(objects > 10);
    CHECK(!actsOnObject(w.content(), cfg.grassObject).empty());
    // the pictures of the land map as they should
    CHECK(cfg.ruleOf("kit:oak") && cfg.ruleOf("kit:oak")->object == "oak_tree");
    CHECK(cfg.ruleOf("kit:spruce") && cfg.ruleOf("kit:spruce")->object == "pine_tree");
    CHECK(cfg.ruleOf("na_forest_boulder") && cfg.ruleOf("na_forest_boulder")->object == "boulder");
    CHECK(cfg.ruleOf("rk_foot_3") && cfg.ruleOf("rk_foot_3")->object == "boulder");
    CHECK(cfg.ruleOf("up_pebbles1") && cfg.ruleOf("up_pebbles1")->object == "loose_stones");
    CHECK(cfg.ruleOf("up_tuft2") && cfg.ruleOf("up_tuft2")->object == "grass_patch");
    CHECK(cfg.ruleOf("na_forest_stump") && cfg.ruleOf("na_forest_stump")->object == "tree_stump");
    CHECK(cfg.ruleOf("na_steppe_stone_baba") == nullptr);   // an idol is not quarried
    CHECK(cfg.ruleOf("rk_cliff_3_emb0") == nullptr);        // nor the cliff itself
}

// A tree claimed is one thing at its place, the same on a second claim; felled to the last log
// it goes, a stump is left that can be dug out; the tree cannot be had there again.
TEST(lr_sim_nature_tree_felled_leaves_a_stump) {
    World w = natureWorld();
    const Vec2 p = openGround(w);
    const Command r = w.applyNow(playerCmd("nature_claim", {{"x", p.x + 0.123}, {"y", p.y}, {"art", "kit:oak"}}));
    CHECK_EQ(r.result, std::string("ok"));
    const EntityId tree = r.args.value("object", kNone);
    CHECK(tree != kNone);
    const WorldObject* o = w.object(tree);
    CHECK(o && o->type == "oak_tree");
    if (!o) return;
    CHECK(std::abs(o->pos.x - (p.x + 0.12)) < 0.006);
    CHECK_EQ(o->stock.at("log"), 2);   // LR-221: as much as one felling takes
    CHECK_EQ(natureClaim(w, p.x + 0.123, p.y, "kit:oak"), tree);   // the same tree
    CHECK(natureClaimedIds(w).count(tree) == 1);
    // the grid: the thing is marked claimed (the client draws it as its picture)
    const c2::GroundRules rules = c2::GroundRules::defaults();
    const int gx = int(std::floor(p.x)) - 8, gy = int(std::floor(p.y)) - 8;
    Json g = c2::toJson(c2::buildGrid(w, rules, gx, gy, 16, 16));
    const Json* th = thingIn(g, tree);
    CHECK(th && th->size() >= 8 && (*th)[7].get<int>() == 1);
    // the bark stripped does not take it out; the last log does
    w.object(tree)->stock["oak_bark"] = 0;
    for (int i = 0; i < 12; ++i) w.step();
    CHECK(w.object(tree) != nullptr);
    w.object(tree)->stock["log"] = 0;
    for (int i = 0; i < 12; ++i) w.step();
    CHECK(w.object(tree) == nullptr);
    CHECK(natureClaimedIds(w).count(tree) == 0);
    const auto gone = natureGoneIn(w, p.x - 1, p.y - 1, p.x + 1, p.y + 1);
    CHECK_EQ(gone.size(), std::size_t(1));
    if (gone.empty()) return;
    CHECK_EQ(gone[0].left, std::string("stump"));
    g = c2::toJson(c2::buildGrid(w, rules, gx, gy, 16, 16));
    CHECK(g.contains("nature_gone") && g["nature_gone"].size() == 1);
    CHECK(thingIn(g, tree) == nullptr);
    // the tree is gone for good; its stump is there to be had
    std::string why;
    CHECK_EQ(natureClaim(w, p.x + 0.123, p.y, "kit:oak", &why), kNone);
    CHECK_EQ(why, std::string("gone"));
    const EntityId stump = natureClaim(w, p.x + 0.123, p.y, "na_forest_stump");
    CHECK(stump != kNone && w.object(stump)->type == "tree_stump");
    w.object(stump)->stock["firewood"] = 0;
    for (int i = 0; i < 12; ++i) w.step();
    CHECK(w.object(stump) == nullptr);
    const auto after = natureGoneIn(w, p.x - 1, p.y - 1, p.x + 1, p.y + 1);
    CHECK(after.size() == 1 && after[0].left.empty());   // dug out: nothing left there
    CHECK_EQ(natureClaim(w, p.x + 0.123, p.y, "na_forest_stump", &why), kNone);
    // the state goes through a save
    World back = natureWorld();
    back.loadJson(w.toJson());
    CHECK_EQ(natureGoneIn(back, p.x - 1, p.y - 1, p.x + 1, p.y + 1).size(), std::size_t(1));
}

// The player's person pulls grass by hand from a cell of the thick grass and gets the fibre
// (rope) and hay; the cell shows how much is left (the client thins its tufts) and grows back.
TEST(lr_sim_nature_grass_pulled_by_hand) {
    World w = natureWorld();
    w.run(8 * kTicksPerDay / 24);
    Character* me = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") {
            me = &c;
            break;
        }
    CHECK(me);
    if (!me) return;
    CHECK_EQ(w.applyNow(playerCmd("take_control", {{"id", me->id}})).result, std::string("ok"));
    const Vec2 at{me->pos.x + 3.3, me->pos.y + 0.4};
    const Command r = w.applyNow(playerCmd("nature_claim", {{"x", at.x}, {"y", at.y}, {"art", "grass"}}));
    CHECK_EQ(r.result, std::string("ok"));
    const EntityId patch = r.args.value("object", kNone);
    const WorldObject* o = w.object(patch);
    CHECK(o && o->type == "grass_patch");
    if (!o) return;
    const double cell = natureConfig(w).grassCellM;   // snapped to its cell's middle
    CHECK(std::abs(std::fmod(o->pos.x, cell) - cell / 2) < 0.01 || std::abs(std::fmod(o->pos.x, cell) + cell / 2) < 0.01);
    const int fibre0 = me->inventory.count("fiber_raw") ? me->inventory.at("fiber_raw") : 0;
    const int hay0 = me->inventory.count("hay") ? me->inventory.at("hay") : 0;
    const Command go = w.applyNow(playerCmd("perform", {{"id", me->id}, {"interaction", "pull_grass"}, {"target", patch}}));
    CHECK_EQ(go.result, std::string("ok"));
    for (int i = 0; i < 40 && w.object(patch)->stock.at("fiber_raw") == 2; ++i) w.step();
    CHECK(w.object(patch)->stock.at("fiber_raw") < 2);
    const int fibre = me->inventory.count("fiber_raw") ? me->inventory.at("fiber_raw") : 0;
    const int hay = me->inventory.count("hay") ? me->inventory.at("hay") : 0;
    std::printf("  pulled: fibre %d -> %d, hay %d -> %d\n", fibre0, fibre, hay0, hay);
    CHECK(fibre > fibre0);
    CHECK(hay > hay0);
    // the grid says how full the cell is
    const c2::GroundRules rules = c2::GroundRules::defaults();
    const Json g = c2::toJson(c2::buildGrid(w, rules, int(o->pos.x) - 4, int(o->pos.y) - 4, 8, 8));
    const Json* th = thingIn(g, patch);
    CHECK(th && th->size() >= 8 && (*th)[6].get<double>() < 1.0 && (*th)[7].get<int>() == 1);
    // grass is never spent for good: it grows back over the days
    const int left = w.object(patch)->stock.at("hay");
    w.run(2 * kTicksPerDay);
    CHECK(w.object(patch) != nullptr);
    CHECK(w.object(patch)->stock.at("hay") > left);
}

// Pictures that are not things of the sim are refused, and a boulder broken leaves nothing.
TEST(lr_sim_nature_refusals_and_boulder) {
    World w = natureWorld();
    const Vec2 p = openGround(w);
    CHECK_EQ(w.applyNow(playerCmd("nature_claim", {{"x", p.x}, {"y", p.y}, {"art", "na_steppe_stone_baba"}})).result,
             std::string("rejected:not_natural"));
    CHECK_EQ(w.applyNow(playerCmd("nature_claim", {{"x", p.x}, {"y", p.y}, {"art", "no_such_picture"}})).result,
             std::string("rejected:not_natural"));
    const EntityId b = natureClaim(w, p.x + 5, p.y, "rk_foot_forest_2");
    CHECK(b != kNone && w.object(b)->type == "boulder");
    w.object(b)->stock["stone"] = 0;
    for (int i = 0; i < 12; ++i) w.step();
    CHECK(w.object(b) == nullptr);
    const auto gone = natureGoneIn(w, p.x + 4, p.y - 1, p.x + 6, p.y + 1);
    CHECK(gone.size() == 1 && gone[0].left.empty());
}

// LR-201: the window's placement run by the server on the world's own chunks: the trees,
// stones and grass round the village are there, the same on every call (one land for all).
TEST(lr_sim_nature_source_places_the_land) {
    World w = natureWorld();
    c2::NatureLandSource src(std::string(LR_SIM_SOURCE_DIR) + "/content/sprites_2d");
    CHECK(src.loaded());
    Vec2 c{};
    for (const auto& [id, s] : w.settlements())
        if (s.full()) c = s.center;
    const auto a = src.spots(w, c.x, c.y, 120);
    const auto b = src.spots(w, c.x, c.y, 120);
    CHECK_EQ(a.size(), b.size());
    std::map<std::string, int> types;
    const NatureConfig& cfg = natureConfig(w);
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK(a[i].x == b[i].x && a[i].y == b[i].y && a[i].art == b[i].art);
        CHECK(std::hypot(a[i].x - c.x, a[i].y - c.y) <= 120.0);
        const NatureRule* r = a[i].art == "grass" ? nullptr : cfg.ruleOf(a[i].art);
        ++types[a[i].art == "grass" ? cfg.grassObject : r ? r->object : "-"];
    }
    std::printf("  spots %zu:", a.size());
    for (const auto& [t, n] : types) std::printf(" %s %d", t.c_str(), n);
    std::printf("\n");
    CHECK(a.size() > 50);
    CHECK(types.size() >= 3);   // trees, stones or shrubs, grass
    // a chunk placed alone is the chunk placed within the circle (no state between calls)
    const int cx = int(c.x) / c2::NatureLandSource::kChunk, cy = int(c.y) / c2::NatureLandSource::kChunk;
    const auto d1 = src.chunkDecor(w, cx, cy), d2 = src.chunkDecor(w, cx, cy);
    CHECK_EQ(d1.size(), d2.size());
}

// LR-265, LR-268: the stones, scatters, bushes and trees built in code (decor3d.json, "p3:<kind>") are placed by the server too, and
// every one of them is a thing of the sim (a boulder, loose stones) when someone turns to it.
TEST(lr_sim_nature_source_places_code_built_stones) {
    World w = natureWorld();
    c2::NatureLandSource src(std::string(LR_SIM_SOURCE_DIR) + "/content/sprites_2d");
    Vec2 c{};
    for (const auto& [id, s] : w.settlements())
        if (s.full()) c = s.center;
    const NatureConfig& cfg = natureConfig(w);
    std::map<std::string, int> p3, objs;
    for (const auto& sp : src.spots(w, c.x, c.y, 250))
        if (sp.art.rfind("p3:", 0) == 0) {
            ++p3[sp.art];
            const NatureRule* r = cfg.ruleOf(sp.art);
            CHECK(r != nullptr);
            if (!r) continue;
            ++objs[r->object];
            if (sp.art.find("p3:boulder") == 0 || sp.art.find("p3:rock") == 0 || sp.art.find("p3:pebbles") == 0 || sp.art.find("p3:scree") == 0)
                CHECK(r->object == "boulder" || r->object == "loose_stones");
        }
    std::printf("  p3:");
    for (const auto& [a, n] : p3) std::printf(" %s %d", a.c_str(), n);
    std::printf("\n");
    CHECK(!p3.empty());
    // LR-268: the trees and bushes built in code are things of the sim too (an oak tree, a shrub...)
    std::printf("  as things:");
    for (const auto& [o, n] : objs) std::printf(" %s %d", o.c_str(), n);
    std::printf("\n");
    CHECK(objs.count("shrub") && (objs.count("oak_tree") || objs.count("pine_tree")));
}

// LR-201: each settlement claims the nearest places of each nature type once a day and its
// people know them (wherever they are); a second day adds nothing while they stand.
TEST(lr_sim_nature_settlements_claim_their_land) {
    World w = natureWorld();
    std::vector<NatureSpot> land;
    Vec2 c{};
    EntityId sid = kNone;
    for (const auto& [id, s] : w.settlements())
        if (s.full()) c = s.center, sid = id;
    for (int k = 0; k < 10; ++k) {   // a ring of oaks and boulders round the village, a grass cell
        land.push_back({c.x + 40 + k, c.y + 30.5, "kit:oak"});
        land.push_back({c.x - 50 - k, c.y - 20.25, "rk_foot_forest_2"});
    }
    land.push_back({c.x + 20.3, c.y + 20.3, "grass"});
    land.push_back({c.x + 500, c.y, "kit:oak"});   // too far
    setNatureSource([&](const World&, double, double, double) { return land; });
    const int made = natureClaimForSettlements(w);
    const NatureConfig& cfg = natureConfig(w);
    int oaks = 0, boulders = 0, grass = 0;
    for (const EntityId id : natureClaimedIds(w))
        if (const WorldObject* o = w.object(id)) {
            oaks += o->type == "oak_tree", boulders += o->type == "boulder", grass += o->type == cfg.grassObject;
            CHECK(dist(o->pos, c) < 100);
        }
    std::printf("  claimed %d: oaks %d, boulders %d, grass %d\n", made, oaks, boulders, grass);
    CHECK(oaks == cfg.npcPerType && boulders == cfg.npcPerType && grass == 1);
    // the nearest first
    for (const EntityId id : natureClaimedIds(w))
        if (const WorldObject* o = w.object(id); o && o->type == "oak_tree") CHECK(o->pos.x < c.x + 40 + cfg.npcPerType);
    // the settlement's people know them, even one far away now
    int knowing = 0, people = 0;
    for (auto& [id, ch] : w.characters())
        if (!ch.isAnimal() && ch.body.alive && ch.status.settlement == sid) {
            ++people;
            bool all = true;
            for (const EntityId t : natureClaimedIds(w)) all = all && ch.knownObjects.count(t);
            knowing += all;
        }
    CHECK(people > 0 && knowing == people);
    CHECK_EQ(natureClaimForSettlements(w), 0);
    // a tree felled: the next day another takes its place
    for (const EntityId id : natureClaimedIds(w))
        if (WorldObject* o = w.object(id); o && o->type == "oak_tree") {
            o->stock["log"] = 0;
            break;
        }
    for (int i = 0; i < 12; ++i) w.step();
    CHECK_EQ(natureClaimForSettlements(w), 1);
    setNatureSource({});
}

// LR-201: with the land's source the village's people go out to the trees and stones of the
// picture: within days some of what was claimed for them is worked (stock taken or gone).
TEST(lr_sim_nature_npcs_work_the_land) {
    World w = natureWorld();
    auto src = c2::makeNatureSource(std::string(LR_SIM_SOURCE_DIR) + "/content/sprites_2d");
    setNatureSource(src);
    {
        World probe = natureWorld();
        const auto t0 = std::chrono::steady_clock::now();
        const int n = natureClaimForSettlements(probe);
        const auto t1 = std::chrono::steady_clock::now();
        natureClaimForSettlements(probe);   // the next day's: the relief kept
        const auto ms = [](auto a, auto b) { return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
        std::printf("  a day's claim: %d things, %lld ms; the next %lld ms\n", n, ms(t0, t1), ms(t1, std::chrono::steady_clock::now()));
    }
    w.run(kTicksPerDay);   // the first noon's claim
    const std::set<EntityId> claimed = natureClaimedIds(w);
    std::map<EntityId, std::map<std::string, int>> stock0;
    for (const EntityId id : claimed)
        if (const WorldObject* o = w.object(id)) stock0[id] = o->stock;
    std::printf("  claimed for the settlements: %zu\n", claimed.size());
    CHECK(claimed.size() > 3);
    w.run(4 * kTicksPerDay);
    int worked = 0;
    for (const auto& [id, s0] : stock0) {
        const WorldObject* o = w.object(id);
        if (!o) {
            ++worked;
            continue;
        }
        for (const auto& [k, v] : s0)
            if (o->stock.count(k) && o->stock.at(k) < v) {
                ++worked;
                break;
            }
    }
    std::printf("  worked by the people: %d of %zu\n", worked, stock0.size());
    CHECK(worked > 0);
    setNatureSource({});
}
