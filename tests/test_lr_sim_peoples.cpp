// LR-166: regional peoples of the mythic world (gdd/setting/LIVELYREALMS_SETTING_v0.3_MYTHIC_WORLD_PROPOSAL.md
// §5, §8): peoples built on a base kind, kin, one-sex kinds, belts in worldgen and the realm,
// old saves moved to today's ids, adults-only intimacy in the cultures.

#include <algorithm>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/charcreate.hpp"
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

const Settlement& mapVillage(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.full()) return s;
    return w.settlements().begin()->second;
}

} // namespace

TEST(lr_sim_peoples_cultures_adults_only) {
    const Content& c = realContent();
    ValidationReport r;
    validateSpecies(c, r);
    for (const auto& e : r.errors) std::printf("  peoples error: %s\n", e.c_str());
    CHECK(r.ok());
    for (const auto& [id, cu] : c.peoples.cultures) {
        CHECK(cu.data.contains("intimacy"));
        CHECK(cu.data["intimacy"].value("adults_only", false));
        CHECK(cu.data["intimacy"].value("min_age_years", 0.0) >= 18.0);
    }
    // a culture that let children in is refused
    Json bad = Json{{"id", "bad"}, {"species", "human"}, {"intimacy", {{"adults_only", false}}}};
    const SpeciesCatalog s = parseSpecies({Json{{"id", "human"}, {"glyph", "h"}}}, {bad}, Json::object());
    Content tmp;
    tmp.peoples = s;
    ValidationReport r2;
    validateSpecies(tmp, r2);
    CHECK(!r2.ok());
}
