// LR-238 (E5): the world's back-story in C++ (src/sim/history) against the Python reference
// tools/history_proto/histgen.py: the same inputs (tests/data/history) and seed give the same
// digest of the snapshot and the chronicle; the checks pass; the game's data run too.
#include <fstream>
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
    const HistInput in = loadHistInput(kRoot + "/content/history", kRoot + "/content/ai/traits.json",
                                       kRoot + "/content/ai/knowledge.json");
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
