// LR-287: the orders of a settlement out of components (content/culture/orders.json) and the
// start of a new game out of its back-story (sim/ways): the canon (historic orders) keeps the
// culture's own faith and orders; without it the history's faith, customs and orders become the
// village's, the government bends to them, and a save keeps them.
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/governance.hpp"
#include "sim/realm.hpp"
#include "sim/world_modules.hpp"
#include "sim/ways.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

const Settlement& home(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.full() && !s.families.empty()) return s;
    return w.settlements().begin()->second;
}

World started(bool historic, std::uint64_t seed, const std::string& belt = "") {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    cfg["historic_orders"] = historic;
    cfg["history_years"] = 120;
    if (!belt.empty()) cfg["belt"] = belt;
    World w = makeTestWorld(content(), cfg, seed);
    const HistoryStart hs = applyHistoryStart(w, cfg);
    if (!hs.error.empty()) std::printf("  history: %s\n", hs.error.c_str());
    CHECK(hs.ran);
    CHECK_EQ(hs.mode, std::string(historic ? "canonical" : "emergent"));
    installAi(w);
    return w;
}

std::vector<const Character*> villagers(const World& w) {
    std::vector<const Character*> out;
    const EntityId sid = home(w).id;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive) continue;
        const Family* f = w.familyOf(c);
        if ((f && f->settlement == sid) || c.status.settlement == sid) out.push_back(&c);
    }
    return out;
}

} // namespace

// every culture of the game has a full canon: an option for every slot of orders.json
TEST(lr_ways_every_culture_has_a_canon) {
    const OrdersDef& d = ordersDef(content());
    CHECK(d.loaded);
    CHECK(d.slots.size() >= 8);
    for (const auto& [id, cd] : content().peoples.cultures) {
        const auto o = canonOrders(content(), id);
        if (o.size() != d.slots.size()) std::printf("  %s: %d of %d slots\n", id.c_str(), int(o.size()), int(d.slots.size()));
        CHECK_EQ(o.size(), d.slots.size());
        for (const auto& [slot, opt] : o) CHECK(d.find(slot, opt) != nullptr);
    }
}

// the historic orders: the village keeps its culture's canon, faith and government
TEST(lr_ways_historic_start_keeps_the_canon) {
    const World w = started(true, 21);
    const Settlement& s = home(w);
    CHECK(settlementOrders(w, s.id) == canonOrders(w.content(), s.culture));
    const std::string faith = cultureFaith(w.content(), s.culture);
    for (const Character* c : villagers(w)) CHECK_EQ(faithOf(w, *c), faith);
    CHECK(!settlementTraditions(w, s.id).empty());
    // the government is the culture's own, not bent
    const GovCulture& g = govCulture(w, s);
    const GovCulture& base = govCulture(w, s, g.id);
    CHECK(&g == &base);
}

// no historic orders: the back-story's faith, customs and orders are the village's; the
// government bends to the orders that differ from its canon; the same seed the same start
TEST(lr_ways_emergent_start_grows_its_own) {
    const World w = started(false, 21);
    const Settlement& s = home(w);
    const Json* st = static_cast<const World&>(w).moduleState("ways");
    CHECK(st && st->is_object());
    if (!st || !st->is_object()) return;
    CHECK_EQ((*st)["mode"].get<std::string>(), std::string("emergent"));
    const auto mine = settlementOrders(w, s.id), canon = canonOrders(w.content(), s.culture);
    CHECK(!mine.empty());
    CHECK(mine != canon);   // a proto people does not end where the canon starts
    const std::string faith = (*st)["settlements"][std::to_string(s.id)].value("faith", std::string());
    if (!faith.empty()) {
        CHECK(cultureRules(w.content()).faithDef(faith) != nullptr);
        for (const Character* c : villagers(w)) CHECK_EQ(faithOf(w, *c), faith);
    }
    // the government: every differing slot with a ruler / assembly change shows in it
    const GovCulture& g = govCulture(w, s);
    const GovCulture& base = govCulture(w, s, g.id);
    const OrdersDef& d = ordersDef(w.content());
    bool bent = false;
    for (const auto& [slot, o] : mine) {
        if (canon.count(slot) && canon.at(slot) == o) continue;
        const OrderOption* opt = d.find(slot, o);
        if (!opt) continue;
        if (opt->gov.contains("ruler")) {
            CHECK_EQ(g.ruler, opt->gov["ruler"].get<std::string>());
            bent = true;
        }
        if (opt->gov.contains("assembly")) {
            CHECK_EQ(g.assembly, opt->gov["assembly"].is_string() ? opt->gov["assembly"].get<std::string>() : std::string());
            bent = true;
        }
    }
    if (bent) CHECK(&g != &base);
    // the values the history left are the village's
    CHECK(!historyValues(w, s.id).empty());
    const World w2 = started(false, 21);
    CHECK((*static_cast<const World&>(w2).moduleState("ways"))["digest"] == (*st)["digest"]);
}

// a save keeps the back-story: a faith it made is known again after the load
TEST(lr_ways_save_keeps_the_back_story) {
    for (std::uint64_t seed : {22u}) {
        World w = started(false, seed);
        const Json saved = w.toJson();
        World back(content(), seed);
        installAi(back);
        back.loadJson(saved);
        installWays(back);
        const Settlement& s = home(back);
        CHECK(settlementOrders(back, s.id) == settlementOrders(w, home(w).id));
        const Json& st = *static_cast<const World&>(back).moduleState("ways");
        for (auto it = st["faiths"].begin(); it != st["faiths"].end(); ++it) {
            CHECK(cultureRules(back.content()).faithDef(it.key()) != nullptr);
            const auto* n = runtimeName("faith", it.key(), "ru");
            if (it.value().value("kind", std::string()) == "born") CHECK(n != nullptr && !n->empty());
        }
    }
}

// LR-288: a setting's layer gives the history its own cultures, governments and proto kits:
// the start out of the back-story works in the fantasy setting both ways
TEST(lr_ways_fantasy_setting_starts_from_its_back_story) {
    struct Unmount {
        ~Unmount() {
            data::mount("");
            data::reload();
        }
    } um;
    const std::string kContent = kRoot + "/content";
    data::mount(kContent);
    CHECK(data::setSetting("fantasy"));
    data::reload();
    const Content c = Content::load(kContent + "/ai");
    for (const auto& [id, cd] : c.peoples.cultures) CHECK_EQ(canonOrders(c, id).size(), ordersDef(c).slots.size());
    for (bool historic : {true, false}) {
        Json cfg = loadJsonFile(kContent + "/sim/test_world.json");
        cfg["historic_orders"] = historic;
        cfg["history_years"] = 100;
        World w = makeTestWorld(c, cfg, 31);
        const HistoryStart hs = applyHistoryStart(w, cfg);
        if (!hs.error.empty()) std::printf("  fantasy history: %s\n", hs.error.c_str());
        CHECK(hs.ran);
        const Settlement& s = home(w);
        if (historic) CHECK(settlementOrders(w, s.id) == canonOrders(c, s.culture));
        else CHECK(!settlementOrders(w, s.id).empty());
    }
}

// LR-302: with the world module "states" the back-story is a land of several peoples; its states
// become the realm's: the realm's villages take the back-story's names (spelled forms through
// runtimeName), the members of a state owe fealty to its capital
TEST(lr_ways_states_start_gives_the_realm_its_states) {
    struct Unmount {
        ~Unmount() {
            modules::configure(Json::object());
            data::mount("");
            data::reload();
        }
    } um;
    const std::string kContent = kRoot + "/content";
    data::mount(kContent);
    Json mcfg = Json::object();
    CHECK(modules::cliArg(mcfg, "--module", "states=on"));
    modules::configure(mcfg);
    data::reload();
    Json cfg = loadJsonFile(kContent + "/sim/test_world.json");
    cfg["historic_orders"] = false;
    World w = makeTestWorld(content(), cfg, 5);
    const HistoryStart hs = applyHistoryStart(w, cfg);
    if (!hs.error.empty()) std::printf("  states history: %s\n", hs.error.c_str());
    CHECK(hs.ran);
    const Json* ws = static_cast<const World&>(w).moduleState("ways");
    CHECK(ws && ws->contains("polities") && (*ws)["polities"].is_array() && !(*ws)["polities"].empty());
    CHECK(ws && ws->contains("places") && (*ws)["places"].size() >= 8);
    installRealm(w);
    for (int d = 0; d < 2; ++d) {
        w.run(kTicksPerDay);
        realmDaily(w);
    }
    int vassals = 0, named = 0;
    for (const auto& [id, s] : w.settlements()) {
        if (s.liege != kNone) ++vassals;
        if (runtimeName("place", s.name, "ru")) ++named;
    }
    std::printf("  states start: %d vassals, %d places named by the back-story\n", vassals, named);
    CHECK(vassals >= 2);
    CHECK(named >= 8);
}
