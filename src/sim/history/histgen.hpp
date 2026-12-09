#pragma once
// LR-238 (E5, LR-227): the world's back-story - N years of the L3 history before the
// start, ported from the reference gdd/history/proto/histgen.py (HISTORY_GEN_v0.1.md).
// map -> cultures and founding houses -> N years (one step a year) -> the "now" snapshot ->
// repairs -> checks. A pure function of (world, rules, cultures, traits, knowledge, seed):
// every chance is unit(seed, year, tags...) through shash (splitmix64 over the tags' text),
// every walk goes by sorted ids. The same seed gives the same digest as the Python
// reference (tests/data/history: the Python digests of several seeds).
// All numbers are data (content/history/*.json); the code only interprets them.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::sim::history {

using OJ = nlohmann::ordered_json;

// The inputs as the reference loads them: the world (with its "history" block), the
// rules (history_rules.json), the cultures, the traits and the knowledge.
struct HistInput {
    OJ world;
    OJ rules;
    OJ cultures;
    OJ traits;
    OJ knowledge;
    // LR-245: the game's cultures and faiths ({"cultures": {id: def}, "religions": {id: def},
    // "values": [ids]}); null for the reference world. A culture of the history without its own
    // entry in `cultures` is built from it (with the kit of its belt); the drift of cultures and
    // faiths runs when rules has a "drift" block and this is loaded.
    OJ game;
    // LR-289: the fateful events of the world (content/ai/fate.json, src/sim/fate.hpp); null =
    // none (the reference world). They run a step a year after the politics.
    OJ fate;
};

struct HistResult {
    std::uint64_t seed = 0;
    int years = 0;
    OJ snapshot;   // schema altera.hist.snapshot/1 (HISTORY_GEN §7)
    OJ events;     // the chronicle: every event of the history, in order
    OJ stats;      // a row a year: y, pop, settlements, dynasties_alive, feuds, counts by type
    std::vector<std::string> errors;     // the world is unfit (V1..V6)
    std::vector<std::string> warnings;   // fit, but poor or dull
    std::string digest;                  // shash of the canonical snapshot and chronicle, %016x
    OJ names;   // LR-293: every person/house/settlement spelled out {"p"|"d"|"s": {id: {en, ru[, sex]}}}; not in the digest
};

// Reads a dir in the reference layout: world.json (or test_world.json), the rules named
// by world.history.rules (default history_rules.json), cultures.json, traits.json and
// knowledge.json. traitsPath/knowledgePath override where the last two come from.
HistInput loadHistInput(const std::string& dir, const std::string& traitsPath = {},
                        const std::string& knowledgePath = {});

// LR-245: reads the game's cultures (content/species/cultures/*.json), faiths
// (content/culture/religions/*.json) and values (content/culture/values.json) into in.game.
void loadGameCultures(HistInput& in, const std::string& contentDir);

// LR-289: reads content/ai/fate.json into in.fate (left null when there is none).
void loadFate(HistInput& in, const std::string& contentDir);

// presets.json {"presets": {name: {"history.x" | "rules.a.b": value}}} laid over the input.
// Returns false when there is no such preset.
bool applyPreset(HistInput& in, const OJ& presets, const std::string& name);

// Runs the history. seed/years override world.seed / world.history.years.
HistResult generateHistory(const HistInput& in, std::optional<std::uint64_t> seed = {},
                           std::optional<int> years = {});

// The hashing of the reference (BLUEPRINTS §8): splitmix64 and shash over the parts' text.
std::uint64_t splitmix64(std::uint64_t x);

} // namespace lr::sim::history
