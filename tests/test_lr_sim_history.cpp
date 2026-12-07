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
TEST(lr_hist_drift_changes_cultures_and_faiths) {
    const HistInput& in = gameInput();
    const int maxCustoms = in.rules.at("drift").at("tradition").value("max_customs", 99);
    std::map<std::string, int> total;
    for (int seed = 1; seed <= 6; ++seed) {
        const HistResult r = generateHistory(in, std::uint64_t(seed));
        CHECK(r.errors.empty());
        std::map<std::string, int> n;
        for (const auto& e : r.events) n[e.at("type").get<std::string>()]++;
        for (const auto& [k, v] : n) total[k] += v;
        CHECK(n["culture_born"] <= 4);   // a handful of new cultures, not one per village and year
        const OJ& snap = r.snapshot;
        const OJ& faiths = snap.at("faiths");
        const OJ& derived = snap.at("derived_cultures");
        CHECK(int(derived.size()) == n["culture_born"]);
        for (const auto& [id, c] : derived.items()) {
            CHECK(in.game.at("cultures").contains(c.at("root").get<std::string>()));
            CHECK(!c.at("traditions").empty());
        }
        for (const auto& [sid, s] : snap.at("settlements").items()) {
            if (s.at("status") != "alive") continue;
            const OJ& cs = s.at("culture_state");
            CHECK(int(cs.at("customs").size()) <= maxCustoms);
            CHECK(cs.at("piety").get<double>() >= 0.0 && cs.at("piety").get<double>() <= 1.0);
            CHECK(faiths.contains(cs.at("faith").get<std::string>()));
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
