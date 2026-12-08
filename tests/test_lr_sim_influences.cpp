// LR-269 stage 2: influence nodes - one id space over modifiers, reactions and the
// template catalog; modifier nodes bend Utility (goal_mult), HTN (method_bias) and the
// act's effects (need_gain); links are walked without looping.

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/influences.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World village(std::uint64_t seed = 7) {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(content(), cfg, seed);
    installAi(w);
    return w;
}

Character& anAdult(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.home != kNone) return c;
    return w.characters().begin()->second;
}

std::string writeTmp(const std::string& name, const std::string& text) {
    const auto dir = std::filesystem::temp_directory_path() / "lr269_influences";
    std::filesystem::create_directories(dir / "catalog");
    std::ofstream(dir / name) << text;
    return dir.string();
}

} // namespace

TEST(lr_sim_influences_content_loads_and_validates) {
    const InfluenceGraph* g = content().influences.get();
    CHECK(g != nullptr);
    const InfluenceNode* h = g->node("mod_role_hunter");
    CHECK(h != nullptr);
    CHECK(h->kind == "modifier");
    CHECK(h->needGain.count("fun") == 1);
    // the template catalog (LR-270) is in the same id space
    bool catalog = false;
    for (const auto& [id, n] : g->nodes)
        if (n.file.rfind("catalog/", 0) == 0) catalog = true;
    CHECK(catalog);
    const ValidationReport r = validate(content());
    for (const auto& e : r.errors)
        if (e.find("influence") != std::string::npos) std::cerr << "    " << e << "\n";
    CHECK(r.ok());
}

TEST(lr_sim_influences_reach_is_cycle_safe_and_links_traits) {
    const std::string dir = writeTmp("modifiers.json", R"({"modifiers": [
        {"id": "a", "kind": "modifier", "goal_mult": {"eat": 2.0}, "influences": ["b"]},
        {"id": "b", "kind": "modifier", "goal_mult": {"eat": 1.5}, "influences": ["a", "c"]},
        {"id": "c", "kind": "reaction", "influences": ["missing"]}]})");
    const InfluenceGraph g = loadInfluences(dir, {{"brave", {"a"}}});
    const auto r = g.reach({"a"});
    CHECK_EQ(r.size(), size_t(3)); // a, b, c once each; the dangling id is skipped
    CHECK(g.byTrait.count("brave") == 1);
    CHECK_EQ(g.byTrait.at("brave").size(), size_t(2)); // the modifiers reached: a and b, not the reaction
    CHECK(std::abs(modGoalMult(g.byTrait.at("brave"), "eat") - 3.0) < 1e-9);
}

TEST(lr_sim_influences_hunter_role_from_skill) {
    World w = village();
    Character& c = anAdult(w);
    c.skills["hunting"] = 0.1;
    bool active = false;
    for (const InfluenceNode* n : activeModifiers(w, c)) active = active || n->id == "mod_role_hunter";
    CHECK(!active); // not a hunter yet
    CHECK(std::abs(modMethodBias(w, c, "hunt_and_eat")) < 1e-12);
    c.skills["hunting"] = 0.6;
    for (const InfluenceNode* n : activeModifiers(w, c)) active = active || n->id == "mod_role_hunter";
    CHECK(active);
    CHECK(modMethodBias(w, c, "hunt_and_eat") < 0.0); // hunting is the way he likes to get food
    // a hunt is leisure to him: the act gains a fun effect it does not have for others
    const InteractionDef* hunt = w.content().interaction("hunt_game");
    CHECK(hunt != nullptr);
    std::vector<Effect> out;
    CHECK(scaleNeedGains(w, c, *hunt, hunt->eff, out));
    bool fun = false;
    for (const auto& e : out) fun = fun || (e.subject == "need" && e.key == "fun" && e.value > 0.0);
    CHECK(fun);
    c.skills["hunting"] = 0.1;
    std::vector<Effect> none;
    CHECK(!scaleNeedGains(w, c, *hunt, hunt->eff, none));
}

TEST(lr_sim_influences_validator_catches_dangling_ids) {
    const std::string dir = writeTmp("modifiers.json", R"({"modifiers": [
        {"id": "m", "kind": "modifier", "applies": ["no_factor:x"], "goal_mult": {"no_goal": 2.0},
         "method_bias": {"no_method": 1.0}, "need_gain": {"no_need": {"acts": ["no_act"], "add": 0.1}},
         "influences": ["nowhere"]},
        {"id": "k", "kind": "weird"}]})");
    Content c = content();
    c.influences = std::make_shared<const InfluenceGraph>(loadInfluences(dir, {}));
    ValidationReport r;
    validateInfluences(c, r);
    auto has = [&](const std::string& s) {
        for (const auto& e : r.errors)
            if (e.find(s) != std::string::npos) return true;
        std::cerr << "    expected: " << s << "\n";
        return false;
    };
    CHECK(has("unknown node 'nowhere'"));
    CHECK(has("unknown factor 'no_factor'"));
    CHECK(has("unknown goal 'no_goal'"));
    CHECK(has("unknown method 'no_method'"));
    CHECK(has("unknown need 'no_need'"));
    CHECK(has("unknown act 'no_act'"));
    CHECK(has("unknown kind 'weird'"));
}
