// LR-269 stage 3: the fourth layer as behaviour trees from data - the built-in trees
// keep the old order (walk, act, effects), guards skip steps, influences reach their
// kind's handler at the end of the act, broken trees are caught by the validator.

#include <filesystem>
#include <fstream>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/bt.hpp"
#include "sim/influences.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

std::string writeTmp(const std::string& sub, const std::string& name, const std::string& text) {
    const auto dir = std::filesystem::temp_directory_path() / ("lr269_bt_" + sub);
    std::filesystem::create_directories(dir);
    std::ofstream(dir / name) << text;
    return dir.string();
}

std::vector<std::string> leaves(const BtTree* t) {
    std::vector<std::string> out;
    if (t)
        for (const auto& s : t->seq) out.push_back(s.leaf);
    return out;
}

} // namespace

TEST(lr_sim_bt_content_trees_keep_the_old_order) {
    const BtBook& b = btBook(content());
    CHECK((leaves(b.treeFor(nullptr, true)) == std::vector<std::string>{"move"}));
    const InteractionDef* eat = content().interaction("eat_meal");
    CHECK(eat != nullptr);
    CHECK((leaves(b.treeFor(eat, false)) == std::vector<std::string>{"perform", "effects", "influences"}));
    ValidationReport r;
    validateBt(content(), r);
    for (const auto& e : r.errors) std::cerr << "    " << e << "\n";
    CHECK(r.ok());
}

TEST(lr_sim_bt_act_runs_through_its_tree_and_fires_influences) {
    // an act with an influence node of a kind with a handler: the handler runs once,
    // after the act's effects, and the act is done in its usual time
    Content ct = content();
    const std::string dir = writeTmp("fire", "reactions.json", R"({"reactions": [
        {"id": "r_test_seen", "kind": "test_seen"}]})");
    ct.influences = std::make_shared<const InfluenceGraph>(loadInfluences(dir, {}));
    InteractionDef* eat = nullptr;
    for (auto& [id, d] : ct.interactions)
        if (id == "eat_meal") eat = &d;
    CHECK(eat != nullptr);
    eat->influences = {"r_test_seen"};
    int fired = 0;
    double hungerAtFire = -1.0;
    onInfluence("test_seen", [&](World&, Character& a, const InteractionDef& d, WorldObject*, Character*,
                                 const InfluenceNode& n) {
        if (d.id == "eat_meal" && n.id == "r_test_seen") {
            ++fired;
            hungerAtFire = a.need("hunger");
        }
    });
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(ct, cfg, 7);
    installAi(w);
    Character* me = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") {
            me = &c;
            break;
        }
    CHECK(me != nullptr);
    me->inventory["meal"] = 1;
    me->needs["hunger"] = 0.2;
    me->ai.fsm = FsmState{eat->fsm, "eat_meal", kNone, me->pos, eat->duration, w.now()};
    me->ai.plan.actions = {PlanAction{"eat_meal", kNone, "", 0.0}};
    me->ai.plan.actionIndex = 0;
    for (int i = 0; i < eat->duration + 2 && me->ai.fsm.state != "Idle"; ++i) executePlan(w, *me);
    CHECK_EQ(fired, 1);
    CHECK(hungerAtFire > 0.2); // the effects (eating) came before the influences
    CHECK(me->ai.fsm.state == "Idle");
}

TEST(lr_sim_bt_guard_skips_a_step) {
    const std::string dir = writeTmp("guard", "bt.json", R"({"trees": {
        "goto": {"seq": ["move"]},
        "act": {"seq": [{"leaf": "anim:bow", "if": ["age:elder"]}, "perform", "effects", "influences"]}}})");
    const BtBook b = loadBt(dir);
    const BtTree* t = b.treeFor(nullptr, false);
    CHECK(t != nullptr);
    CHECK_EQ(t->seq.size(), size_t(4));
    CHECK_EQ(t->seq[0].when.size(), size_t(1));
}

TEST(lr_sim_bt_validator_catches_broken_trees) {
    const std::string dir = writeTmp("bad", "bt.json", R"({"trees": {
        "goto": {"seq": ["move", "perform"]},
        "act": {"seq": ["effects", "perform", "fly"]},
        "skip": {"seq": [{"leaf": "perform", "if": ["no_factor:x"]}]}},
        "by_fsm": {"NoSuchState": "act", "Eat": "no_tree"}})");
    Content ct = content();
    ct.bt = std::make_shared<const BtBook>(loadBt(dir));
    ValidationReport r;
    validateBt(ct, r);
    auto has = [&](const std::string& s) {
        for (const auto& e : r.errors)
            if (e.find(s) != std::string::npos) return true;
        std::cerr << "    expected: " << s << "\n";
        return false;
    };
    CHECK(has("bt goto: the goto tree walks"));
    CHECK(has("bt act: unknown leaf 'fly'"));
    CHECK(has("bt act: 'effects' before perform"));
    CHECK(has("bt skip: perform cannot be skipped"));
    CHECK(has("if on unknown factor 'no_factor'"));
    CHECK(has("unknown fsm state 'NoSuchState'"));
    CHECK(has("unknown tree 'no_tree'"));
}
