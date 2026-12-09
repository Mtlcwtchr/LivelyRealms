// LR-289: fateful events of the world from parts (src/sim/fate.hpp): pressures grow from what
// happens and break out as phenomena; threats roam, strike, feed and fall; a cult's rites
// summon what it serves; an order hunts what is near; the same core runs the history (a step
// a year) and the realm of the game (a step a week); determinism and saves.
#include <fstream>
#include <map>
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/data_fs.hpp"
#include "sim/fate.hpp"
#include "sim/world_modules.hpp"
#include "sim/history/histgen.hpp"
#include "sim/realm.hpp"
#include "sim/world.hpp"
#include "sim/worldgen.hpp"

namespace fate = lr::sim::fate;
using lr::sim::history::HistInput;
using lr::sim::history::OJ;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

// LR-296: the fate's stories are world modules (content/modules/fate_*), layers over content/ai/fate.json:
// the content is read as the game reads it (the default setting and modules), then plain files again
struct LiveContent {
    LiveContent() {
        lr::sim::modules::configure(lr::sim::Json::object());
        lr::sim::data::mount(kRoot + "/content");
        lr::sim::data::setSetting("");
        lr::sim::data::reload();
    }
    ~LiveContent() {
        lr::sim::data::mount("");
        lr::sim::data::reload();
    }
};

fate::J readFate() {
    LiveContent live;
    return lr::sim::data::readJson(kRoot + "/content/ai/fate.json");
}
const fate::Rules& rules() {
    static const fate::Rules r = fate::parseRules(readFate());
    return r;
}

// A small region: `n` villages 2 km apart in a row, `pop` people each, every third pious,
// every fifth unscrupulous and proud (cult leaders), every seventh hardy (heroes).
fate::View region(int n, int pop, double now, double dt = 1.0) {
    fate::View v;
    v.seed = 42;
    v.now = now;
    v.dt = dt;
    for (int i = 0; i < n; ++i) {
        fate::Site s;
        s.id = "s" + std::to_string(i);
        s.x = 2.0 * i;
        s.y = 0.0;
        s.pop = pop;
        s.adults = pop * 2 / 3;
        s.piety = 0.5;
        for (int k = 0; k < pop; ++k) {
            fate::Person p;
            char b[16];
            std::snprintf(b, sizeof b, "p%d_%03d", i, k);
            p.id = b;
            p.adult = k % 3 != 2;
            if (k % 3 == 0) p.traits.push_back("pious");
            if (k % 5 == 0) p.traits = {"proud", "unscrupulous"};
            if (k % 7 == 0) p.traits = {"hardy", "honest"};
            s.people.push_back(p);
        }
        v.sites.push_back(s);
    }
    return v;
}

const HistInput& gameInput() {
    static const HistInput in = [] {
        LiveContent live;
        HistInput i = lr::sim::history::loadHistInput(kRoot + "/content/history", kRoot + "/content/ai/traits.json",
                                                      kRoot + "/content/ai/knowledge.json");
        lr::sim::history::loadGameCultures(i, kRoot + "/content");
        lr::sim::history::loadFate(i, kRoot + "/content");
        return i;
    }();
    return in;
}

} // namespace

TEST(lr_fate_rules_load_clean) {
    const fate::Rules& r = rules();
    CHECK(r.loaded);
    for (const auto& e : r.errors) std::printf("  %s\n", e.c_str());
    CHECK(r.errors.empty());
    CHECK(r.phenomena.size() >= 8);
    CHECK(r.threats.size() >= 4);
    CHECK(r.factions.count("cult") && r.factions.count("order"));
}

// a pressure over its threshold breaks out; the threat it raises strikes the nearest village,
// people die, the village is chronicled once as struck
TEST(lr_fate_breach_raises_a_host_that_strikes) {
    int breaches = 0, strikes = 0, deaths = 0, ends = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        fate::State s;
        s.inited = true;
        s.world["veil"] = 1.5;
        for (int y = 0; y < 30; ++y) {
            fate::View v = region(4, 40, y);
            v.seed = seed;
            fate::Out o = fate::step(rules(), s, v);
            for (const auto& c : o.chron) {
                breaches += c.type == "fate_breach";
                strikes += c.type == "fate_strike";
                ends += c.type.rfind("fate_threat_", 0) == 0;
            }
            for (const auto& e : o.eff) deaths += e.kind == "deaths" && e.v > 0;
        }
    }
    CHECK(breaches >= 6);
    CHECK(strikes >= 1);
    CHECK(deaths >= 1);
    CHECK(ends >= 3);   // hosts do not live for ever: defenders, orders, waning
}

// no pressure, no story: a quiet world stays quiet for a while
TEST(lr_fate_quiet_world_is_quiet) {
    fate::State s;
    int n = 0;
    for (int y = 0; y < 10; ++y) n += int(fate::step(rules(), s, region(3, 30, y)).chron.size());
    CHECK_EQ(n, 0);
}

// a cult forms where dread is, its rites raise the place's pressure until the summoning
TEST(lr_fate_cult_rites_lead_to_a_summoning) {
    fate::State s;
    s.inited = true;
    bool founded = false, summoned = false;
    for (int y = 0; y < 120 && !summoned; ++y) {
        fate::View v = region(3, 60, y);
        for (auto& st : v.sites) st.famine = 0.6, st.piety = 0.1;   // hunger and unbelief
        fate::Out o = fate::step(rules(), s, v);
        for (const auto& c : o.chron) {
            founded = founded || c.type == "fate_cult_founded";
            if (c.type == "fate_summoning") {
                summoned = true;
                CHECK(c.args.contains("threat"));
            }
        }
        // keep the cult unexposed for the test's sake
        for (auto& f : s.factions)
            if (f.kind == "cult") f.members = std::max(f.members, 8.0);
    }
    CHECK(founded);
    CHECK(summoned);
}

// a threat near makes an order; the order hunts it
TEST(lr_fate_order_hunts_a_threat) {
    fate::State s;
    s.inited = true;
    fate::Threat t;
    t.id = "t1";
    t.kind = "demon_host";
    t.s = 9.0;
    t.x = 1.0;
    s.threats.push_back(t);
    bool order = false, ended = false;
    for (int y = 0; y < 40 && !ended; ++y) {
        fate::Out o = fate::step(rules(), s, region(3, 60, y));
        for (const auto& c : o.chron) {
            order = order || c.type == "fate_order_founded";
            ended = ended || c.type.rfind("fate_threat_", 0) == 0;
        }
    }
    CHECK(order);
    CHECK(ended);
}

// a plague goes from village to village
TEST(lr_fate_plague_spreads) {
    fate::State s;
    s.inited = true;
    fate::Threat t;
    t.id = "t1";
    t.kind = "plague";
    t.at["s1"] = 1.0;
    s.threats.push_back(t);
    std::set<std::string> reached = {"s1"};
    for (int k = 0; k < 16; ++k) {
        fate::Out o = fate::step(rules(), s, region(4, 50, k * 0.25, 0.25));
        for (const auto& c : o.chron)
            if (c.type == "fate_spread") reached.insert(c.site);
    }
    CHECK(reached.size() >= 2);
}

// a lean year after a long winter; the lair blights the land near it
TEST(lr_fate_harvest_modifiers) {
    fate::State s;
    s.mods.push_back({"*", 0.5, 3.0});
    CHECK(std::fabs(fate::harvestMult(rules(), s, "s0", 0, 0, 1.0) - 0.5) < 1e-9);
    CHECK(std::fabs(fate::harvestMult(rules(), s, "s0", 0, 0, 3.5) - 1.0) < 1e-9);
    fate::Threat t;
    t.id = "t1";
    t.kind = "ancient_evil";
    t.s = 10;
    s.threats.push_back(t);
    CHECK(fate::harvestMult(rules(), s, "s0", 1, 0, 5.0) < 1.0);
    CHECK(std::fabs(fate::harvestMult(rules(), s, "s0", 40, 0, 5.0) - 1.0) < 1e-9);
}

// the same seed, the same fate; the state survives a save
TEST(lr_fate_deterministic_and_saved) {
    fate::State a, b;
    a.inited = b.inited = true;
    a.world["veil"] = b.world["veil"] = 1.2;
    a.world["earth"] = b.world["earth"] = 1.2;
    std::string la, lb;
    for (int y = 0; y < 40; ++y) {
        for (const auto& c : fate::step(rules(), a, region(4, 40, y)).chron) la += c.type + c.site + ";";
        b = fate::fromJson(fate::J::parse(fate::toJson(b).dump()));
        for (const auto& c : fate::step(rules(), b, region(4, 40, y)).chron) lb += c.type + c.site + ";";
    }
    CHECK(!la.empty());
    CHECK_EQ(la, lb);
    CHECK_EQ(fate::toJson(a).dump(), fate::toJson(b).dump());
}

// the history with the game's data: two centuries bring fateful events into the chronicle,
// their memories and legends; without fate.json (the reference world) nothing changes
TEST(lr_hist_fate_in_the_chronicle) {
    int fateful = 0, kinds = 0;
    std::set<std::string> seen;
    for (std::uint64_t seed : {1, 2, 3, 4}) {
        const auto r = lr::sim::history::generateHistory(gameInput(), seed, 200);
        CHECK(r.errors.empty());
        CHECK(r.snapshot.contains("fate"));
        for (const auto& e : r.events) {
            const std::string t = e.at("type").get<std::string>();
            if (t.rfind("fate_", 0) != 0) continue;
            ++fateful;
            seen.insert(t);
        }
    }
    kinds = int(seen.size());
    std::printf("  fateful events in 4x200 years: %d, kinds %d\n", fateful, kinds);
    CHECK(fateful >= 4);
    CHECK(kinds >= 4);
}

// the realm of the game: the same core a week at a time; a thin veil breaks into a host that
// the chronicle of the region tells of (news for the NPCs), and the state is saved with the world
TEST(lr_sim_fate_in_the_realm) {
    using namespace lr::sim;
    LiveContent live;
    static const Content content = Content::load(kRoot + "/content/ai");
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(content, cfg, 11);
    installRealm(w);
    bool seeded = false;
    int fateful = 0;
    for (int d = 0; d < 6 * kDaysPerYear; ++d) {
        for (auto& [id, c] : w.characters())
            if (!c.isAnimal() && c.body.alive) c.needs["hunger"] = 1.0, c.needs["thirst"] = 1.0;
        w.run(kTicksPerDay);
        realmDaily(w);
        if (!seeded && w.moduleState("fate").is_object()) {
            w.moduleState("fate")["world"]["veil"] = 1.5;   // the veil is thin: what follows is the sim's
            seeded = true;
        }
    }
    for (const auto& e : w.chronicleLog())
        if (e.code.rfind("chronicle.realm.fate_", 0) == 0) ++fateful;
    std::printf("  realm 6y: %d fateful chronicle lines\n", fateful);
    CHECK(seeded);
    CHECK(fateful >= 2);
}
