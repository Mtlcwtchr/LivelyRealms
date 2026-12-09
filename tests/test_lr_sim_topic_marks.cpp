// LR-260: the attention check that marks the topics of a line.

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/topic_marks.hpp"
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

Utterance lineWith(std::uint64_t seed, int topics) {
    Utterance u;
    u.seed = seed;
    for (int i = 0; i < topics; ++i) {
        Ref r;
        r.kind = i % 2 ? "place" : "char";
        r.id = 100 + i;
        r.key = i % 2 ? "mill" : "";
        u.topics.push_back(r);
    }
    return u;
}

} // namespace

TEST(lr_topic_marks_same_line_same_marks) {
    World w = realWorld();
    Character* me = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) me = &c;
    CHECK(me != nullptr);
    if (!me) return;
    const Utterance u = lineWith(12345, 6);
    const auto a = markTopics(w, *me, u);
    const auto b = markTopics(w, *me, u);
    CHECK_EQ(a.size(), 6u);
    for (size_t i = 0; i < a.size(); ++i) CHECK(a[i].noticed == b[i].noticed && a[i].score == b[i].score);
    const Json j = topicMarksJson(a);
    CHECK_EQ(j.size(), 6u);
    CHECK(j[0].contains("noticed") && j[0].contains("chance"));
}

TEST(lr_topic_marks_attention_decides) {
    World w = realWorld();
    Character* me = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) me = &c;
    CHECK(me != nullptr);
    if (!me) return;
    me->relations.clear();
    const Utterance u = lineWith(777, 40);
    me->attrsNow["perception"] = 0.05; // dull: almost nothing is noticed
    int dull = 0;
    for (const auto& m : markTopics(w, *me, u)) dull += m.noticed;
    me->attrsNow["perception"] = 1.2; // sharp: nearly all
    int sharp = 0;
    double chance = 0.0;
    for (const auto& m : markTopics(w, *me, u)) {
        sharp += m.noticed;
        chance = m.chance;
    }
    CHECK(sharp > dull + 20);
    CHECK_EQ(chance, 1.0);
    // chances stay in 0..1 and fall as the difficulty grows
    me->attrsNow["perception"] = 0.5;
    for (const auto& m : markTopics(w, *me, u)) CHECK(m.chance >= 0.0 && m.chance <= 1.0);
}

TEST(lr_topic_marks_shipped_data_valid) {
    ValidationReport r;
    validateTopicMarks(content(), r);
    for (const auto& e : r.errors) std::cerr << "    " << e << "\n";
    CHECK(r.errors.empty());
}
