// LR-269: the one factor registry of the AI pipeline - Utility inputs and conditions
// read the same subjects through factors.hpp, and the validator knows exactly those.

#include <cmath>
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/factors.hpp"
#include "sim/need_tiers.hpp"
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

const Character& anAdult(const World& w) {
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.home != kNone) return c;
    return w.characters().begin()->second;
}

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

} // namespace

TEST(lr_sim_factors_registry_is_unique_and_documented) {
    std::set<std::string> ids;
    for (const FactorDef& d : factorDefs()) {
        CHECK(ids.insert(d.id).second); // one definition per subject
        CHECK(!d.doc.empty());
    }
    // the subjects every layer relies on are there
    for (const char* s : {"need", "has", "home", "at", "known", "rel", "trait", "skill", "body", "time", "farm", "herd"})
        CHECK(ids.count(s) == 1);
    // crop object types resolve to the farm entry
    CHECK(factorDef(content(), "field") == factorDef(content(), "farm"));
    CHECK(factorDef(content(), "no_such_subject") == nullptr);
}

TEST(lr_sim_factors_conditions_and_inputs_read_the_same) {
    World w = village();
    const Character& c = anAdult(w);
    const EvalCtx x{w, c, nullptr, nullptr};
    // a condition reads the registry
    for (const char* t : {"need:hunger", "has:meal", "home:meal", "body:health", "time:night", "known:storage"}) {
        const Condition k = parseCondition(t);
        CHECK(near(evalSubject(x, k), factorValue(x, k.subject, k.key)));
    }
    // an input: needs by their pull, counts scaled by norm, 0..1 factors as they are
    CHECK(near(factorInput(w, c, "need:hunger", 10.0), needPull(content(), c, "hunger")));
    CHECK(near(factorInput(w, c, "has:meal", 4.0), clamp01(c.has("meal") / 4.0)));
    CHECK(near(factorInput(w, c, "body:health", 10.0), c.body.health));
    CHECK(near(factorInput(w, c, "const", 10.0), 1.0));
    CHECK(near(factorInput(w, c, "mood", 10.0), (c.mood(w.now()) + 1.0) * 0.5));
    const double cover = factorInput(w, c, "home_food_cover", 30.0);
    CHECK(cover >= 0.0 && cover <= factorInput(w, c, "home_food_days", 30.0) + 1e-12); // lean days only add to norm
}

TEST(lr_sim_factors_once_utility_only_are_conditions_now) {
    World w = village();
    const Character& c = anAdult(w);
    const EvalCtx x{w, c, nullptr, nullptr};
    CHECK(evalCondition(x, parseCondition("season:" + w.season())));
    CHECK(evalCondition(x, parseCondition("mood:now>=0")));
    CHECK(!evalCondition(x, parseCondition("mood:now>1")));
}

TEST(lr_sim_factors_validator_uses_the_registry) {
    const Json items = Json::parse(R"({"items": [{"id": "meal"}]})");
    const Json objects = Json::parse(R"({"objects": [{"id": "storage"}]})");
    const Json needs = Json::parse(R"({"needs": [{"id": "hunger"}]})");
    const Json goals = Json::parse(R"({"goals": [{"id": "eat", "task": "obtain_food",
        "considerations": [{"input": "need:hunger", "curve": {"type": "linear"}},
                           {"input": "bogus_input:x", "curve": {"type": "linear"}},
                           {"input": "season:spring", "curve": {"type": "linear"}}]}]})");
    const Json htn = Json::parse(R"({"tasks": [{"id": "obtain_food", "methods": [{"id": "m",
        "pre": ["bogus_cond:x", "t.home:meal>=1", "mood:now>=0.2"], "steps": [{"do": "eat_meal"}]}]}]})");
    const Json inter = Json::parse(R"({"interactions": [{"id": "eat_meal", "category": "household",
        "pre": ["has:meal>=1"], "duration": 1}]})");
    const Content c = Content::fromJson(items, objects, needs, Json::object(), goals, htn, inter, Json::object(),
                                        Json::object());
    const ValidationReport r = validate(c);
    auto mentions = [&](const std::string& s) {
        for (const auto& e : r.errors)
            if (e.find(s) != std::string::npos) return true;
        return false;
    };
    CHECK(mentions("unknown input 'bogus_input:x'"));
    CHECK(mentions("unknown condition subject 'bogus_cond'"));
    CHECK(mentions("t.home is not a target condition"));
    CHECK(!mentions("season:spring"));
    CHECK(!mentions("mood"));
}
