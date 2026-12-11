// LR-168: things of the belts (sim/regional.hpp, content/ai/regional): a person of a belt
// starts in its clothes and knows its crafts, a centaur is not given trousers, a carried
// shield goes into the fight, belt-bound sources grow only where their belt lives, and the
// pack's things are whole (loc, gear, pictures, crafts that make them).

#include <algorithm>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/gear.hpp"
#include "sim/regional.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& regContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World regWorld() {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(regContent(), cfg, 7);
    installAi(w);
    return w;
}

Character fresh(World& w, const std::string& culture, char sex, const std::string& race = "") {
    Character* base = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") base = &c;
    Character c = *base;
    c.id = 0;
    c.worn.clear();
    c.inventory.clear();
    c.knowledge.clear();
    c.culture = culture;
    c.body.sex = sex;
    if (!race.empty()) c.race = race;
    return c;
}

} // namespace

TEST(lr_sim_regional_shield_goes_into_the_fight) {
    World w = regWorld();
    const CombatBridge* b = combatBridge(w.content());
    if (!b) return;
    Character c = fresh(w, "polis_hellene", 'm');
    c.inventory["dory"] = 1;
    c.inventory["hoplon"] = 1;
    const auto s = fighterOf(*b, c, "fighting");
    CHECK_EQ(s.shield, std::string("hoplon"));
    CHECK_EQ(s.weapon, std::string("spear"));
    c.inventory.erase("hoplon");
    CHECK(fighterOf(*b, c, "fighting").shield.empty());
}

TEST(lr_sim_regional_sources_grow_in_their_belt) {
    World w = regWorld();
    const std::string belt = regionalBelt(w.content(), w.content().peoples.mapCulture);
    CHECK(!belt.empty());
    int placed = 0;
    for (const auto& [id, o] : w.objects()) {
        const auto d = w.content().objects.find(o.type);
        if (d == w.content().objects.end() || d->second.belts.empty()) continue;
        ++placed;
        CHECK(std::find(d->second.belts.begin(), d->second.belts.end(), belt) != d->second.belts.end());
    }
    // a source of the map's own belt grows there (the test world's culture is of the Middle Sea now, LR-166)
    if (belt == "mediterranean") CHECK(placed > 0);
}

TEST(lr_sim_regional_things_are_whole) {
    const Content& c = regContent();
    const Json items = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/ai/regional/items.json");
    const GearRules* g = gearRules(c);
    CHECK(g != nullptr);
    std::set<std::string> made;
    for (const auto& [id, a] : c.interactions)
        for (const auto& e : a.eff)
            if (e.subject == "has" && e.op == '+' && !e.onTarget) made.insert(e.key);
    int n = 0;
    for (const auto& it : items["items"]) {
        const std::string id = it["id"].get<std::string>();
        ++n;
        CHECK(c.items.count(id) == 1);
        CHECK(g->items.count(id) == 1);
        if (!made.count(id)) {
            // only what a source in the world gives or a caravan brings is not made
            static const std::set<std::string> found = {"olives", "grapes", "figs", "dates", "natron", "wormwood", "silphium",
                                                        "frankincense", "myrrh", "amber", "sable_fur", "purple_dye", "papyrus",
                                                        "mandrake", "mistletoe", "henbane"};
            if (!found.count(id)) {
                std::printf("  not made: %s\n", id.c_str());
                CHECK(!"a thing of the pack nobody makes");
            }
        }
    }
    CHECK(n > 60);
    // offerings carry their kind
    CHECK(std::count(c.items.at("wine").tags.begin(), c.items.at("wine").tags.end(), "offering_libation") == 1);
}
