// LR-261: reactions of a listener to a line - nodes of content/ai/reactions.json.

#include <algorithm>
#include <filesystem>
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

// LR-269 stage 5: what happened (a chronicle entry) is a world event - one death, and those related
// to the dead react by their relation (a friend grieves, an enemy feels relief, a stranger nothing);
// "death of a chief" is no node: the template plus the relations make it.
TEST(lr_reactions_a_death_moves_those_related_by_their_relation) {
    World w = realWorld();
    auto ps = adults(w);
    CHECK(ps.size() >= 4);
    if (ps.size() < 4) return;
    Character& dead = *ps[0];
    Character& friendOf = *ps[1];
    Character& enemy = *ps[2];
    Character& stranger = *ps[3];
    for (Character* c : {&friendOf, &enemy, &stranger}) {
        c->moodlets.clear();
        c->traits.erase(std::remove(c->traits.begin(), c->traits.end(), std::string("generous")), c->traits.end());
    }
    friendOf.relations[dead.id].affinity = 0.85;
    friendOf.relations[dead.id].enmity = 0.0;
    enemy.relations[dead.id].affinity = -0.3;
    enemy.relations[dead.id].enmity = 0.8;
    stranger.relations.erase(dead.id);
    dead.body.alive = false;
    w.chronicle("death", {dead.id}, "chronicle.death", {{"who", dead.id}, {"cause", "illness"}});
    CHECK(friendOf.hasMoodlet("grieving", w.now()));
    CHECK(enemy.hasMoodlet("grim_relief", w.now()));
    CHECK(!enemy.hasMoodlet("grieving", w.now()));
    CHECK(!stranger.hasMoodlet("grieving", w.now()) && !stranger.hasMoodlet("grim_relief", w.now()));
}

// An event node lists the chronicle types it stands for (on_chronicle); the people it touched keep
// its memory (the built-in handler of world_events.cpp).
TEST(lr_reactions_event_node_on_chronicle_is_remembered) {
    Content ct = content();
    const std::string dir = (std::filesystem::temp_directory_path() / "lr269_evt").string();
    std::filesystem::create_directories(dir);
    std::ofstream(dir + "/reactions.json")
        << R"({"events": [{"id": "evt_test_omen", "kind": "event", "on_chronicle": ["test_omen"],
              "memory": {"type": "saw_omen", "valence": -0.2, "salience": 0.5}}]})";
    ct.influences = std::make_shared<const InfluenceGraph>(loadInfluences(dir, {}));
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(ct, cfg, 7);
    installAi(w);
    auto ps = adults(w);
    CHECK(!ps.empty());
    if (ps.empty()) return;
    w.chronicle("test_omen", {ps[0]->id}, "chronicle.test", {});
    bool kept = false;
    for (const auto& m : ps[0]->memory) kept |= m.type == "saw_omen";
    CHECK(kept);
}

// LR-294: what a pair or the parents keep of a wedding or a birth is the event node's roles
// (content/ai/catalog/evt_life.json), not the daily pass's code: the memory is about the other one
// (or the child), the mood comes with it.
TEST(lr_reactions_life_events_give_roles_their_memory_and_mood) {
    World w = realWorld();
    auto ps = adults(w);
    CHECK(ps.size() >= 3);
    if (ps.size() < 3) return;
    Character& a = *ps[0];
    Character& b = *ps[1];
    Character& kid = *ps[2];
    auto aboutWhom = [](const Character& c, const std::string& type) {
        for (auto it = c.memory.rbegin(); it != c.memory.rend(); ++it)
            if (it->type == type) return it->who.empty() ? kNone : it->who.front();
        return EntityId(kNone);
    };
    w.chronicle("wedding", {a.id, b.id}, "chronicle.village.wedding", {});
    CHECK(aboutWhom(a, "married_to") == b.id);
    CHECK(aboutWhom(b, "married_to") == a.id);
    CHECK(a.hasMoodlet("in_love", w.now()) && b.hasMoodlet("in_love", w.now()));
    w.chronicle("birth", {kid.id, a.id, b.id}, "chronicle.village.birth", {});
    CHECK(aboutWhom(a, "child_born") == kid.id && aboutWhom(b, "child_born") == kid.id);
    CHECK(aboutWhom(kid, "child_born") == kNone);
    CHECK(a.hasMoodlet("new_parent", w.now()) && !kid.hasMoodlet("new_parent", w.now()));
}
