// LR-200: living nature: what the 2D client draws (trees, stones, shrubs, the
// thick grass) becomes a sim object when one turns to it (nature_claim), the
// acts of its type work on it, spent it leaves the world for good (a stump
// stays), and the grid tells the client what to drop and what to draw.

#include <cstdio>
#include <string>

#include "framework.hpp"
#include "client2d/grid2d.hpp"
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
    CHECK_EQ(o->stock.at("log"), 5);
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
