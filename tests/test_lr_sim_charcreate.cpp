// AL-136: the village's peoples come from its culture (cultures/*.json peoples,
// settle.json names the culture), one kind per household; the character's
// creation (content/ai/character_creation.json, sim/charcreate): points, the
// gift's price by the kind, the household takes the kind, the look saves, a
// kind the culture takes badly starts as a stranger.

#include <algorithm>
#include <cmath>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/charcreate.hpp"
#include "sim/species.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& real() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 7, const Json& extra = Json::object()) {
    static const Json base = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    Json cfg = base;
    for (auto it = extra.begin(); it != extra.end(); ++it) cfg[it.key()] = it.value();
    World w = makeTestWorld(real(), cfg, seed);
    installAi(w);
    return w;
}

Command create(Json args) {
    Command c;
    c.source = "player:1";
    c.type = "create_character";
    args["player"] = 1;
    c.args = args;
    return c;
}

const Settlement& mapVillage(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.full()) return s;
    return w.settlements().begin()->second;
}

} // namespace

