// LR-238 (E5): the world's back-story in C++ (src/sim/history) against the Python reference
// tools/history_proto/histgen.py: the same inputs (tests/data/history) and seed give the same
// digest of the snapshot and the chronicle; the checks pass; the game's data run too.
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/history/histgen.hpp"

using namespace lr::sim::history;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const HistInput& fixture() {
    static const HistInput in = loadHistInput(kRoot + "/tests/data/history");
    return in;
}

OJ readJson(const std::string& path) {
    std::ifstream f(path);
    return OJ::parse(f);
}

// the game's data: content/history, the traits and knowledge of content/ai, the cultures, faiths
// and values of the game (LR-245)
const HistInput& gameInput() {
    static const HistInput in = [] {
        HistInput i = loadHistInput(kRoot + "/content/history", kRoot + "/content/ai/traits.json",
                                    kRoot + "/content/ai/knowledge.json");
        loadGameCultures(i, kRoot + "/content");
        return i;
    }();
    return in;
}

// LR-287: the game's data with a start mode of orders (canonical | emergent)
const HistInput& gameInputMode(const std::string& mode) {
    static std::map<std::string, HistInput> cache;
    auto it = cache.find(mode);
    if (it != cache.end()) return it->second;
    HistInput i = gameInput();
    i.world["history"]["orders"] = mode;
    return cache.emplace(mode, std::move(i)).first->second;
}

// LR-302: the small game world (three villages) may die out on an unlucky seed; then the only
// error is V6 (no start left). Anything else is a real error. At most one such world in a test.
int g_diedOut = 0;
bool cleanOrDiedOut(const HistResult& r) {
    if (r.errors.empty()) return true;
    const bool died = r.errors.size() == 1 && r.errors[0].rfind("V6", 0) == 0;
    if (died) ++g_diedOut;
    return died && g_diedOut <= 3;
}

// The reference's digests (make_expected.py). `which`: the case indices to run.
void matchReference(std::initializer_list<int> which) {
    const OJ exp = readJson(kRoot + "/tests/data/history/expected.json");
    const OJ presets = readJson(kRoot + "/tests/data/history/presets.json");
    for (int i : which) {
        const OJ& c = exp.at("cases").at(std::size_t(i));
        HistInput in = fixture();
        if (c.at("preset").is_string()) CHECK(applyPreset(in, presets, c.at("preset").get<std::string>()));
        const HistResult r = generateHistory(in, c.at("seed").get<std::uint64_t>(), c.at("years").get<int>());
        CHECK_EQ(r.stats.back().at("pop").get<int>(), c.at("pop").get<int>());
        CHECK_EQ(int(r.events.size()), c.at("events").get<int>());
        CHECK_EQ(r.digest, c.at("digest").get<std::string>());
        CHECK_EQ(int(r.errors.size()), c.at("errors").get<int>());
    }
}

} // namespace

// the default world (seed 1234), a big one (seed 4) and a preset (hungry)
TEST(lr_hist_matches_python_reference) { matchReference({0, 4, 6}); }

// the rest of the reference cases: seeds 1, 2, 3, 5 and the presets border, peaceful
TEST(lr_hist_matches_python_reference_all) { matchReference({1, 2, 3, 5, 7, 8}); }

TEST(lr_hist_same_seed_same_world) {
    const HistResult a = generateHistory(fixture(), 77, 60);
    const HistResult b = generateHistory(fixture(), 77, 60);
    CHECK_EQ(a.digest, b.digest);
    const HistResult c = generateHistory(fixture(), 78, 60);
    CHECK(a.digest != c.digest);
}

// the game's own data: content/history with the traits and knowledge of content/ai
TEST(lr_hist_game_data_makes_a_fit_world) {
    const HistInput& in = gameInput();
    const HistResult r = generateHistory(in, 7);
    for (const auto& e : r.errors) std::printf("  E %s\n", e.c_str());
    CHECK(r.errors.empty());
    int alive = 0;
    for (const auto& [sid, s] : r.snapshot.at("settlements").items())
        if (s.at("status") == "alive") {
            ++alive;
            CHECK(s.at("population").get<int>() >= 4);   // no empty settlements
            CHECK(s.at("institution").at("holder").is_string());
        }
    CHECK(alive >= 1);
    CHECK(!r.snapshot.at("starts").empty());
    CHECK(r.events.size() > 200);   // two centuries leave a chronicle
    // the traits the pool never draws (undead, lich, gifted...) are not born into the history
    for (const auto& [pid, p] : r.snapshot.at("people").items())
        for (const auto& t : p.at("traits")) CHECK(t != "undead" && t != "lich" && t != "mindless");
}

// LR-245: the drift names only customs and values the game has
TEST(lr_hist_drift_names_known_customs_and_values) {
    const HistInput& in = gameInput();
    const OJ& dr = in.rules.at("drift");
    std::set<std::string> vals;
    for (const auto& v : in.game.at("values")) vals.insert(v.get<std::string>());
    auto check = [&](const OJ& eff, const std::string& where) {
        if (eff.contains("values"))
            for (const auto& [v, d] : eff.at("values").items())
                if (!vals.count(v)) {
                    std::printf("  unknown value %s in %s\n", v.c_str(), where.c_str());
                    CHECK(false);
                }
        if (eff.contains("traditions"))
            for (const auto& [t, d] : eff.at("traditions").items())
                if (!in.game.at("traditions").contains(t)) {
                    std::printf("  unknown custom %s in %s\n", t.c_str(), where.c_str());
                    CHECK(false);
                }
    };
    for (const auto& [ev, e] : dr.at("events").items()) {
        if (ev[0] == '_') continue;
        CHECK(in.rules.at("events").contains(ev));
        if (e.contains("at")) check(e.at("at"), ev);
        if (e.contains("args"))
            for (const auto& [slot, eff] : e.at("args").items()) check(eff, ev + "." + slot);
    }
    for (const auto& c : dr.at("faith").at("crisis")) CHECK(in.rules.at("events").contains(c.get<std::string>()));
    // every culture the history starts with is a game culture with a faith the game has
    for (const auto& c : in.world.at("history").at("cultures")) {
        const std::string id = c.get<std::string>();
        CHECK(in.game.at("cultures").contains(id));
        if (in.game.at("cultures").contains(id))
            CHECK(in.game.at("religions").contains(in.game.at("cultures").at(id).value("faith", std::string())));
    }
}

// LR-245: two centuries change the cultures and faiths, within sane bounds, the same every run
// (LR-287: with the orders left to the history - the canon keeps them)
TEST(lr_hist_drift_changes_cultures_and_faiths) {
    const HistInput& in = gameInputMode("emergent");
    const int maxCustoms = in.rules.at("drift").at("tradition").value("max_customs", 99);
    std::map<std::string, int> total;
    for (int seed = 1; seed <= 6; ++seed) {
        const HistResult r = generateHistory(in, std::uint64_t(seed));
        CHECK(cleanOrDiedOut(r));
        std::map<std::string, int> n;
        for (const auto& e : r.events) n[e.at("type").get<std::string>()]++;
        for (const auto& [k, v] : n) total[k] += v;
        CHECK(n["culture_born"] <= 5);   // a handful of new cultures, not one per village and year
        const OJ& snap = r.snapshot;
        const OJ& faiths = snap.at("faiths");
        const OJ& derived = snap.at("derived_cultures");
        int protos = 0;
        for (const auto& [id, c] : derived.items()) {
            CHECK(in.game.at("cultures").contains(c.at("root").get<std::string>()));
            if (c.at("proto").get<bool>()) ++protos;
            else CHECK(!c.at("traditions").empty());
        }
        CHECK(int(derived.size()) == n["culture_born"] + protos);
        for (const auto& [sid, s] : snap.at("settlements").items()) {
            if (s.at("status") != "alive") continue;
            const OJ& cs = s.at("culture_state");
            CHECK(int(cs.at("customs").size()) <= maxCustoms);
            CHECK(cs.at("piety").get<double>() >= 0.0 && cs.at("piety").get<double>() <= 1.0);
            CHECK(cs.at("faith").is_null() || faiths.contains(cs.at("faith").get<std::string>()));
            const std::string cul = s.at("culture").get<std::string>();
            CHECK(in.game.at("cultures").contains(cul) || derived.contains(cul));
        }
        for (const auto& [pid, p] : snap.at("people").items()) {
            const OJ& s = snap.at("settlements").at(p.at("settlement").get<std::string>());
            CHECK(p.at("faith") == s.at("culture_state").at("faith"));
        }
        for (const auto& [id, f] : faiths.items())
            if (f.at("kind") == "sect") CHECK(!f.at("changes").empty());
        if (seed == 1) CHECK(generateHistory(in, 1u).digest == r.digest);
    }
    std::printf("  drift over 6 seeds: born %d assimilated %d adopted %d formed %d lost %d heresy %d preached %d converted %d syncretism %d\n",
                total["culture_born"], total["culture_assimilated"], total["tradition_adopted"], total["tradition_formed"],
                total["tradition_lost"], total["heresy"], total["heresy_preached"], total["faith_converted"], total["syncretism"]);
    CHECK(total["tradition_adopted"] > 0 && total["tradition_formed"] > 0);
    CHECK(total["culture_born"] > 0);
    CHECK(total["heresy"] > 0);
}

// LR-287: the components of orders are known: every option the canon, the proto kits and the
// events name is in content/culture/orders.json, every value it leans on is a value of the game
TEST(lr_hist_orders_data_is_known) {
    const HistInput& in = gameInput();
    CHECK(in.game.contains("orders"));
    if (!in.game.contains("orders")) return;
    std::set<std::string> vals, opts, slots;
    for (const auto& v : in.game.at("values")) vals.insert(v.get<std::string>());
    for (const auto& sl : in.game.at("orders").at("slots")) {
        slots.insert(sl.at("id").get<std::string>());
        for (const auto& o : sl.at("options")) {
            opts.insert(sl.at("id").get<std::string>() + "." + o.at("id").get<std::string>());
            const OJ ov = o.value("values", OJ::object());   // a temporary's items() would dangle
            for (const auto& [v, k] : ov.items()) {
                if (!vals.count(v)) std::printf("  unknown value %s in orders\n", v.c_str());
                CHECK(vals.count(v));
            }
        }
    }
    auto checkSet = [&](const OJ& o, const std::string& where) {
        for (const auto& [slot, v] : o.items()) {
            const bool ok = opts.count(slot + "." + v.get<std::string>()) > 0;
            if (!ok) std::printf("  unknown order %s.%s in %s\n", slot.c_str(), v.get<std::string>().c_str(), where.c_str());
            CHECK(ok);
        }
    };
    for (const auto& [id, g] : in.game.at("governments").items()) {
        CHECK(g.contains("orders"));
        if (g.contains("orders")) {
            checkSet(g.at("orders"), "government " + id);
            CHECK(g.at("orders").size() == slots.size());   // the canon names every slot
        }
    }
    for (const auto& [id, c] : in.game.at("cultures").items())
        if (c.contains("orders")) checkSet(c.at("orders"), "culture " + id);
    for (const auto& [belt, kit] : in.cultures.at("kits").items()) {
        CHECK(kit.contains("proto"));
        if (kit.contains("proto")) checkSet(kit.at("proto").value("orders", OJ::object()), "proto " + belt);
    }
    const OJ& dr = in.rules.at("drift");
    auto pushes = [&](const OJ& eff, const std::string& where) {
        const OJ eo = eff.value("orders", OJ::object());
        for (const auto& [o, d] : eo.items()) {
            if (!opts.count(o)) std::printf("  unknown order %s in %s\n", o.c_str(), where.c_str());
            CHECK(opts.count(o));
        }
    };
    for (const auto& [ev, e] : dr.at("events").items()) {
        if (ev[0] == '_') continue;
        if (e.contains("at")) pushes(e.at("at"), ev);
        if (e.contains("args"))
            for (const auto& [slot, eff] : e.at("args").items()) pushes(eff, ev + "." + slot);
    }
    const OJ pop = dr.at("orders").value("pop", OJ::object());
    for (const auto& [o, fp] : pop.items()) CHECK(opts.count(o));
    for (const char* pool : {"kinds", "rites", "sins"})
        for (const auto& [id, m] : dr.at("genesis").at(pool).items())
            for (const auto& [v, k] : m.items()) CHECK(vals.count(v));
}

// LR-287: the historic orders: every culture, faith and order stays the canon through the history
TEST(lr_hist_canonical_orders_stay) {
    const HistInput& in = gameInputMode("canonical");
    for (int seed = 1; seed <= 3; ++seed) {
        const HistResult r = generateHistory(in, std::uint64_t(seed));
        CHECK(r.errors.empty());
        std::map<std::string, int> n;
        for (const auto& e : r.events) n[e.at("type").get<std::string>()]++;
        for (const char* t : {"culture_born", "heresy", "faith_born", "order_changed", "syncretism", "faith_converted"}) CHECK_EQ(n[t], 0);
        const OJ& snap = r.snapshot;
        CHECK(snap.at("derived_cultures").empty());
        for (const auto& [sid, s] : snap.at("settlements").items()) {
            if (s.at("status") != "alive") continue;
            const std::string cul = s.at("culture").get<std::string>();
            const OJ& cs = s.at("culture_state");
            CHECK(in.game.at("cultures").contains(cul));
            CHECK(cs.at("faith") == in.game.at("cultures").at(cul).at("faith"));
            CHECK(cs.at("orders").size() >= 8);   // every slot from the canon
        }
    }
}

// LR-287: no historic orders: the peoples start with a proto kit, and the history gives them
// faiths of their own, institutions and new cultures; the same seed the same world
TEST(lr_hist_emergent_orders_grow) {
    const HistInput& in = gameInputMode("emergent");
    std::map<std::string, int> total;
    int bornFaiths = 0;
    for (int seed = 1; seed <= 6; ++seed) {
        const HistResult r = generateHistory(in, std::uint64_t(seed));
        CHECK(cleanOrDiedOut(r));
        for (const auto& e : r.events) total[e.at("type").get<std::string>()]++;
        const OJ& snap = r.snapshot;
        int protos = 0;
        for (const auto& [id, c] : snap.at("derived_cultures").items())
            if (c.at("proto").get<bool>()) {
                ++protos;
                CHECK(c.contains("name"));
            }
        CHECK(protos >= 1);
        for (const auto& [id, f] : snap.at("faiths").items()) {
            if (f.at("kind") != "born") continue;
            ++bornFaiths;
            CHECK(f.contains("name"));
            CHECK(f.contains("worship"));
            CHECK(!f.at("rites").empty());
            CHECK(!f.at("sins").empty());
            CHECK(f.at("power").is_string());
            CHECK(f.at("zeal").get<double>() >= 0.0 && f.at("zeal").get<double>() <= 1.0);
        }
        if (seed == 2) CHECK(generateHistory(in, 2u).digest == r.digest);
    }
    std::printf("  emergent over 6 seeds: faiths born %d (in snapshots %d) orders changed %d cultures born %d heresy %d\n",
                total["faith_born"], bornFaiths, total["order_changed"], total["culture_born"], total["heresy"]);
    CHECK(total["faith_born"] >= 6);
    CHECK(total["order_changed"] >= 6);
    CHECK(total["culture_born"] > 0);
}

// LR-297: whole faiths and the ways of traits. Every faith of the history keeps a doctrine of
// every slot of content/culture/doctrines.json and says what it thinks of traits; settlements
// and new cultures carry their views; in emergent worlds faiths reform and the zealous cast out
// the vices they abhor; canonical worlds keep their canon (no reform).
TEST(lr_hist_doctrines_make_whole_faiths) {
    const OJ doc = readJson(kRoot + "/content/culture/doctrines.json");
    std::set<std::string> slots;
    for (const auto& s : doc.at("slots")) slots.insert(s.at("id").get<std::string>());
    CHECK(slots.size() >= 8);
    std::map<std::string, int> total;
    int faiths = 0, sectDoc = 0;
    for (int seed = 1; seed <= 6; ++seed) {
        const HistResult r = generateHistory(gameInputMode("emergent"), std::uint64_t(seed));
        CHECK(cleanOrDiedOut(r));
        for (const auto& e : r.events) total[e.at("type").get<std::string>()]++;
        const OJ& snap = r.snapshot;
        for (const auto& [id, f] : snap.at("faiths").items()) {
            ++faiths;
            CHECK(f.contains("doctrines"));
            if (!f.contains("doctrines")) continue;
            for (const auto& s : slots) CHECK(f.at("doctrines").contains(s));
            CHECK(f.contains("trait_views") && !f.at("trait_views").empty());
            for (const auto& ch : f.at("changes"))
                if (ch.at("kind") == "doctrine") ++sectDoc;
        }
        for (const auto& [id, c] : snap.at("derived_cultures").items()) CHECK(c.contains("trait_views"));
        for (const auto& [sid, s] : snap.at("settlements").items())
            if (s.at("status") == "alive") CHECK(s.at("culture_state").contains("trait_views"));
    }
    std::printf("  doctrines over 6 emergent seeds: faiths %d, sect doctrine changes %d, reformed %d, vices condemned %d\n", faiths,
                sectDoc, total["faith_reformed"], total["vice_condemned"]);
    CHECK(total["faith_reformed"] >= 1);
    CHECK(total["vice_condemned"] >= 1);
    std::map<std::string, int> canon;
    for (int seed = 1; seed <= 3; ++seed)
        for (const auto& e : generateHistory(gameInputMode("canonical"), std::uint64_t(seed)).events) canon[e.at("type").get<std::string>()]++;
    CHECK(canon["faith_reformed"] == 0);
}

// LR-297: what the ways honour, the people become. A faith that honours cruelty (pain_purifies,
// glory_of_war) raises more cruel and sadistic children than one of mercy and non-violence.
TEST(lr_hist_honoured_traits_spread) {
    auto share = [&](const char* cruelty, const char* violence) {
        HistInput in = gameInputMode("canonical");
        for (auto& [id, f] : in.game.at("religions").items()) {
            f["doctrines"]["cruelty"] = cruelty;
            f["doctrines"]["violence"] = violence;
        }
        int n = 0, bad = 0;
        for (int seed = 1; seed <= 4; ++seed) {
            const HistResult r = generateHistory(in, std::uint64_t(seed));
            for (const auto& [pid, p] : r.snapshot.at("people").items()) {
                ++n;
                for (const auto& t : p.at("traits"))
                    if (t == "sadistic" || t == "cruel") {
                        ++bad;
                        break;
                    }
            }
        }
        return n ? double(bad) / n : 0.0;
    };
    const double cruel = share("pain_purifies", "glory_of_war"), kind = share("mercy", "pacifism");
    std::printf("  cruel or sadistic: under pain_purifies %.3f, under mercy %.3f\n", cruel, kind);
    CHECK(cruel > kind * 1.5);
}

// LR-299: a big world (preset realms) grows states: kin join, the weak are conquered, states
// war over borders, revolt and split. Each settlement is in at most one state, and the snapshot
// agrees with itself. A world that does not ask for states has none.
TEST(lr_hist_realms_grow_states) {
    const OJ presets = readJson(kRoot + "/content/history/presets.json");
    std::map<std::string, int> total;
    int live = 0, big = 0;
    for (int seed : {2, 4}) {
        HistInput in = gameInputMode("emergent");
        CHECK(applyPreset(in, presets, "realms"));
        const HistResult r = generateHistory(in, std::uint64_t(seed));
        CHECK(r.errors.empty());
        for (const auto& e : r.events) total[e.at("type").get<std::string>()]++;
        const OJ& snap = r.snapshot;
        CHECK(snap.contains("polities"));
        if (!snap.contains("polities")) continue;
        std::map<std::string, std::string> owner;
        for (const auto& [pid, p] : snap.at("polities").items()) {
            if (!p.at("ended").is_null()) continue;
            ++live;
            big = std::max(big, int(p.at("members").size()));
            CHECK(p.at("members").size() >= 2);
            CHECK_EQ(p.at("members").at(0).get<std::string>(), p.at("capital").get<std::string>());
            for (const auto& m : p.at("members")) {
                const std::string sid = m.get<std::string>();
                CHECK(!owner.count(sid));
                owner[sid] = pid;
                CHECK_EQ(snap.at("settlements").at(sid).at("polity").get<std::string>(), pid);
            }
        }
        for (const auto& [sid, s] : snap.at("settlements").items())
            if (s.at("status") == "alive" && !s.at("polity").is_null()) CHECK(owner.count(sid));
        CHECK(r.stats.back().at("pop").get<int>() > 150);
    }
    std::printf("  realms over 2 seeds: live states %d (largest %d), founded %d, joined %d, conquered %d, wars %d, revolts %d\n", live, big,
                total["polity_founded"], total["polity_joined"], total["polity_conquered"], total["war_declared"], total["polity_revolt"]);
    CHECK(live >= 3);
    CHECK(big >= 4);
    CHECK(total["polity_joined"] >= 1 && total["polity_conquered"] >= 1 && total["war_declared"] >= 1 && total["peace_made"] >= 1);
    CHECK(!generateHistory(gameInputMode("emergent"), 1).snapshot.contains("polities"));
}
