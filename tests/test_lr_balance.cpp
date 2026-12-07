// LR-237 / LR-218: the balance harness (sim/balance.hpp) and what it found: fields
// barely sown (tilling broken off by every thirst and lost), prayers ~8 a day each
// (the culture's goal weight added to a sated need).

#include <cstdio>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/balance.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& real() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

BalanceRun runOf(double food, double prayers) {
    BalanceRun r;
    r.metrics["food_days_min"] = food;
    r.metrics["prayers_per_capita_day"] = prayers;
    return r;
}

} // namespace

TEST(lr_balance_checks_median_and_worst) {
    const std::vector<BalanceRun> runs = {runOf(1.0, 0.5), runOf(5.0, 3.0), runOf(6.0, 1.0)};
    const Json targets = {{"targets",
                           {{"food_days_min", {{"min", 2.0}}},
                            {"prayers_per_capita_day", {{"max", 2.0}, {"agg", "worst"}}},
                            {"planted_share", {{"min", 0.5}}},
                            {"_doc", "skipped"}}}};
    const auto checks = checkBalance(runs, targets);
    CHECK_EQ(checks.size(), std::size_t(3));
    for (const auto& c : checks) {
        if (c.metric == "food_days_min") CHECK(c.ok && c.value == 5.0);        // the median of 1, 5, 6
        if (c.metric == "prayers_per_capita_day") CHECK(!c.ok && c.value == 3.0); // the worst is the highest
        if (c.metric == "planted_share") CHECK(c.missing && c.ok);
    }
    CHECK(!balanceJson(runs, checks).value("ok", true));
    CHECK(balanceMarkdown(runs, checks).find("**НЕТ**") != std::string::npos);
}

// Tilling broken off stays done on the field and is not lost.
TEST(lr_balance_broken_tilling_keeps_progress) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(real(), cfg, 7);
    installAi(w);
    const InteractionDef* till = real().interaction("till_field");
    CHECK(till && till->keepProgress);
    WorldObject* field = nullptr;
    for (auto& [id, o] : w.objects())
        if (o.type == "field") field = &o;
    Character* who = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) who = &c;
    CHECK(field && who);
    if (!field || !who || !till) return;
    who->ai.fsm = FsmState{till->fsm, till->id, field->id, field->pos, till->duration - 10, w.now()};
    abortAction(w, *who, "test");
    CHECK_EQ(field->stock["work:till_field"], 10);
}

// A village in its sowing window (start_day 5 of the data's year) sows its fields
// and does not pray all day long. Four days, the whole window.
TEST(lr_balance_village_sows_and_prays_sanely) {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    cfg["start_day"] = 5;
    World w = makeTestWorld(real(), cfg, 42);
    installAi(w);
    BalanceProbe probe;
    probe.begin(w);
    for (int d = 0; d < 4; ++d) {
        w.run(kTicksPerDay);
        probe.day(w, 0.0);
    }
    const BalanceRun r = probe.finish(w);
    std::printf("planted %.2f prayers %.2f lost %.2f\n", r.metrics.at("planted_share"),
                r.metrics.at("prayers_per_capita_day"), r.metrics.count("lost_work_share") ? r.metrics.at("lost_work_share") : 0.0);
    CHECK(r.metrics.at("planted_share") >= 0.75);
    CHECK(r.metrics.at("prayers_per_capita_day") <= 2.0);
}
