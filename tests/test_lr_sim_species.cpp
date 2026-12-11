// Peoples as data (AL-114): kinds over the one Character, their life in human years,
// half-bloods, trolls asleep as stone in the sun, kinds of the realm (a dragon's lair),
// monsters on the same ladder as the beasts.

#include <algorithm>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/loc.hpp"
#include "sim/realm.hpp"
#include "sim/species.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

const Json& worldCfg() {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    return cfg;
}

Character* anAdult(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") return &c;
    return nullptr;
}

} // namespace

TEST(lr_sim_species_loc_keys) {
    const Content& c = realContent();
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    for (const char* lang : {"ru", "en"}) {
        for (const auto& [id, r] : c.peoples.races) CHECK(loc.has(lang, "species." + id + ".name"));
        for (const auto& [id, cu] : c.peoples.cultures) CHECK(loc.has(lang, "culture." + id + ".name"));
        CHECK(loc.has(lang, "chronicle.species.petrified"));
        CHECK(loc.has(lang, "species.varg.name"));
        CHECK(loc.has(lang, "item.basilisk_eye.name"));
    }
}

// The human is the measure: the rules that count years read the same as before.
TEST(lr_sim_species_human_years_are_years) {
    Body b;
    for (int y : {0, 5, 14, 30, 60, 80}) {
        b.ageDays = y * kDaysPerYear + kDaysPerYear / 2;
        CHECK_EQ(b.lifeYears(), y);
    }
    const Content& c = realContent();
    Character h;
    CHECK_EQ(raceNeedMult(c, h, "hunger"), 1.0);
    CHECK_EQ(raceLearnMult(c, h, "smithing"), 1.0);
    CHECK_EQ(raceAgeDays(raceOf(c, h), 30.0), 30 * kDaysPerYear);
}

// Trolls regenerate (not when burned); a human does not.
TEST(lr_sim_species_troll_regenerates) {
    World w = makeTestWorld(realContent(), worldCfg(), 5);
    Character* t = anAdult(w);
    const EntityId tid = t->id;
    setRace(realContent(), *t, "troll");
    t->body.health = 0.5;
    w.run(1);
    CHECK(w.character(tid)->body.health > 0.5);
}

