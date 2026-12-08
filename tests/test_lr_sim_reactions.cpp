// LR-261: reactions of a listener to a line - nodes of content/ai/reactions.json.

#include <algorithm>
#include <fstream>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/influences.hpp"
#include "sim/reactions.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& content() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld() {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(content(), cfg, 7);
    installAi(w);
    return w;
}

std::vector<Character*> adults(World& w) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") out.push_back(&c);
    return out;
}

double aff(const Character& from, const Character& to) {
    auto it = from.relations.find(to.id);
    return it == from.relations.end() ? 0.0 : it->second.get("affinity");
}

int linesBy(const Character& c, EntityId speaker) {
    int n = 0;
    for (const auto& e : c.ai.trace)
        n += e.code == "say.line" && e.params.value("speaker", kNone) == speaker;
    return n;
}

} // namespace

TEST(lr_reactions_shipped_data_valid) {
    ValidationReport r;
    validateInfluences(content(), r);
    validateReactions(content(), r);
    for (const auto& e : r.errors) std::cerr << "    " << e << "\n";
    CHECK(r.errors.empty());
    int reactions = 0;
    for (const auto& [id, n] : content().influences->nodes) reactions += n.kind == "reaction";
    CHECK(reactions >= 5);
}

TEST(lr_reactions_insult_hurts_and_has_cooldown) {
    World w = realWorld();
    auto people = adults(w);
    CHECK(people.size() >= 2);
    if (people.size() < 2) return;
    Character& a = *people[0];
    Character& b = *people[1];
    Utterance u;
    u.speaker = a.id;
    u.listener = b.id;
    u.act = "insult";
    const double before = aff(b, a);
    const auto out = reactToLine(w, b, a, u);
    CHECK(out.has_value());
    if (!out) return;
    CHECK(out->id == "react_insulted_hurt");
    CHECK(aff(b, a) < before);
    // the same node is on cooldown for this pair
    const double mid = aff(b, a);
    const auto again = reactToLine(w, b, a, u);
    CHECK(!again.has_value() || again->id != "react_insulted_hurt");
    CHECK_EQ(aff(b, a), mid);
}

TEST(lr_reactions_accusation_is_answered_and_chain_is_capped) {
    World w = realWorld();
    auto people = adults(w);
    CHECK(people.size() >= 2);
    if (people.size() < 2) return;
    Character& a = *people[0];
    Character& b = *people[1];
    Utterance u;
    u.speaker = a.id;
    u.listener = b.id;
    u.act = "accuse";
    const auto out = reactToLine(w, b, a, u);
    CHECK(out.has_value());
    if (!out) return;
    CHECK(out->id == "react_accused_resents");
    CHECK(out->answer == "refuse");
    // the answer is a line b says (when a rule fits); the answer's own reaction is at most one deep
    CHECK(linesBy(a, b.id) <= 1);
}
