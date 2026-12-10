// LR-338: ambitions grow out of the character and the work (sim/ambitions.hpp). A smith with
// the traits for it comes in time to want to be good, then the best at smithing; the
// undemanding never want anything; the player's person forms them too but gets no pushed
// goals; being outdone hurts and makes a rival; a dropped craft lets the ambition fade.
#include <algorithm>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/ambitions.hpp"
#include "sim/content.hpp"
#include "sim/factors.hpp"
#include "sim/loc.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    installAi(w);
    return w;
}

// Two adults of one settlement; nobody else smiths; the first a smith who practised today.
std::pair<Character*, Character*> smithAndOther(World& w) {
    Character* a = nullptr;
    Character* b = nullptr;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive) continue;
        c.skills.erase("smithing");
        c.deal = Json::object();
        if (c.body.stage() != "adult") continue;
        if (!a) a = &c;
        else if (!b && c.status.settlement == a->status.settlement) b = &c;
    }
    if (!a || !b) return {nullptr, nullptr};
    a->skills["smithing"] = 0.6;
    a->skillDay["smithing"] = a->body.ageDays;
    b->skills["smithing"] = 0.35;
    b->skillDay["smithing"] = b->body.ageDays;
    for (Character* c : {a, b}) c->traits.clear();
    return {a, b};
}

void days(World& w, Character& smith, int n) {
    for (int i = 0; i < n; ++i) {
        ++smith.body.ageDays;
        smith.skillDay["smithing"] = smith.body.ageDays; // works every day
        ambitionsDaily(w);
    }
}

bool hasMemory(const Character& c, const std::string& type) {
    return std::any_of(c.memory.begin(), c.memory.end(), [&](const MemoryEntry& m) { return m.type == type; });
}

int ambitionMods(const Character& c) {
    return static_cast<int>(std::count_if(c.ai.mods.begin(), c.ai.mods.end(), [](const WeightMod& m) { return m.source == "ambition"; }));
}

} // namespace

TEST(lr_sim_ambitions_drive_from_traits) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    const AmbitionRules& R = ambitionRules(realContent());
    CHECK(R.on);
    CHECK(ambitionDrive(realContent(), *a) < R.driveMin); // no traits: no drive
    a->traits = {"proud", "diligent"};
    CHECK(ambitionDrive(realContent(), *a) >= 0.45);
    a->traits = {"humble"};
    CHECK(ambitionDrive(realContent(), *a) < 0.0);
}

TEST(lr_sim_ambitions_proud_smith_wants_to_be_best) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    a->traits = {"proud", "diligent"};
    b->skills["smithing"] = 0.8; // somebody better: the smith is not the best yet
    const AmbitionKind* k = ambitionRules(realContent()).kind("mastery");
    CHECK(k != nullptr);
    CHECK_EQ(ambitionSources(w, *a, *k).size(), size_t(1));
    days(w, *a, 2);
    CHECK(ambitionsOf(*a).empty()); // it takes time
    days(w, *a, 12);
    auto am = ambitionsOf(*a);
    CHECK_EQ(am.size(), size_t(1));
    CHECK_EQ(am[0].id, std::string("mastery.smithing"));
    CHECK(hasMemory(*a, "ambition_formed"));
    CHECK(ambitionValue(*a, "any") > 0.0);
    CHECK(ambitionValue(*a, "mastery.smithing") > 0.0);
    CHECK_EQ(ambitionValue(*a, "wealth"), 0.0);
    // the factor registry reads it, and the NPC's work goal leans up
    EvalCtx x{w, *a, nullptr, nullptr};
    CHECK(factorValue(x, "ambition", "any") > 0.0);
    CHECK(ambitionMods(*a) >= 1);
    // with two smiths the first stage (no worse than half) is already held: he aims at the best
    CHECK_EQ(ambitionsOf(*a)[0].stage, std::string("best"));
    CHECK(!ambitionsOf(*a)[0].reached);
    // he gets better than the other: reached, pride; nothing left to push
    a->skills["smithing"] = 0.9;
    days(w, *a, 1);
    CHECK(ambitionsOf(*a)[0].reached);
    CHECK(hasMemory(*a, "ambition_reached"));
    CHECK(a->hasMoodlet("ambition_achieved", w.now()));
    CHECK_EQ(ambitionMods(*a), 0);
}

TEST(lr_sim_ambitions_undemanding_have_none) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    a->traits = {"humble", "diligent"};
    days(w, *a, 40);
    CHECK(ambitionsOf(*a).empty());
    CHECK(!a->deal.contains("ambition"));
    // no traits at all: no ambitions either
    a->traits.clear();
    days(w, *a, 40);
    CHECK(ambitionsOf(*a).empty());
}

TEST(lr_sim_ambitions_modest_drive_stops_at_good) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    a->traits = {"proud"}; // 0.35 + nothing from the craft: aims at "good", not at "best"
    a->skills["smithing"] = 0.3;
    b->skills["smithing"] = 0.8;
    days(w, *a, 30);
    auto am = ambitionsOf(*a);
    CHECK_EQ(am.size(), size_t(1));
    CHECK_EQ(am[0].stage, std::string("good"));
}

TEST(lr_sim_ambitions_player_gets_moods_not_goals) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    a->traits = {"proud", "diligent"};
    b->skills["smithing"] = 0.8;
    a->controller.kind = Controller::Kind::Player;
    a->controller.playerId = 1;
    days(w, *a, 30);
    CHECK_EQ(ambitionsOf(*a).size(), size_t(1));
    CHECK_EQ(ambitionMods(*a), 0);
}

TEST(lr_sim_ambitions_outdone_makes_rival_and_fades_when_dropped) {
    World w = realWorld();
    auto [a, b] = smithAndOther(w);
    CHECK(a && b);
    a->traits = {"proud", "diligent", "envious"};
    days(w, *a, 30);
    CHECK(!ambitionsOf(*a).empty());
    CHECK(ambitionsOf(*a)[0].reached);
    const double aff0 = a->relations[b->id].affinity;
    b->skills["smithing"] = 0.95;
    days(w, *a, 1);
    CHECK(!ambitionsOf(*a)[0].reached);
    CHECK(hasMemory(*a, "ambition_overtaken"));
    CHECK(a->hasMoodlet("ambition_overtaken", w.now()));
    CHECK(a->relations[b->id].enmity > 0.0);
    CHECK(a->relations[b->id].affinity < aff0); // envious
    // stops smithing: the ambition fades after lose_days
    const int lose = ambitionRules(realContent()).loseDays + ambitionRules(realContent()).kind("mastery")->practiceDays;
    for (int i = 0; i < lose + 2; ++i) {
        ++a->body.ageDays;
        ambitionsDaily(w);
    }
    CHECK(ambitionsOf(*a).empty());
    CHECK(hasMemory(*a, "ambition_dropped"));
}

TEST(lr_sim_ambitions_loc_and_validation) {
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    CHECK(!ambitionLocKeys(realContent()).empty());
    for (const auto& k : ambitionLocKeys(realContent())) {
        if (!loc.has("ru", k)) std::printf("missing ru %s\n", k.c_str());
        CHECK(loc.has("ru", k));
        CHECK(loc.has("en", k));
    }
    ValidationReport r;
    validateAmbitions(realContent(), r);
    for (const auto& e : r.errors) std::printf("%s\n", e.c_str());
    CHECK(r.errors.empty());
}
