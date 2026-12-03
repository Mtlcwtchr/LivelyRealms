// LR-188: the law of succession (sim/succession, content/culture/government "succession"):
// the heir the law names, daughters under a law of sons, minors and their regent, the kin
// council, the succession_take / succession_name commands.
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/captivity.hpp"
#include "sim/succession.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World village() {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World v = makeTestWorld(content(), cfg, 5);
    installAi(v);
    return v;
}

// a head with a wife, a grown daughter (eldest), a son of ten and a grown brother
struct House {
    EntityId head = kNone, wife = kNone, daughter = kNone, son = kNone, brother = kNone, grandma = kNone;
};

House makeHouse(World& w) {
    House h;
    std::vector<Character*> people;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) people.push_back(&c);
    CHECK(people.size() >= 6);
    Character& head = *people[0];
    const EntityId fam = head.status.family;
    auto set = [&](Character& c, char sex, int years) {
        c.body.sex = sex;
        c.body.ageDays = years * kDaysPerYear;
        c.status.family = fam;
        c.status.dynasty = head.status.dynasty;
        c.status.mother = c.status.father = c.status.spouse = kNone;
        c.status.children.clear();
        c.controller.kind = Controller::Kind::Ai;
        c.memory.clear();
    };
    set(head, 'm', 40);
    for (std::size_t i = 1; i < 6; ++i) set(*people[i], 'f', 30);
    Character& wife = *people[1];
    Character& daughter = *people[2];
    Character& son = *people[3];
    Character& brother = *people[4];
    Character& grandma = *people[5];
    set(wife, 'f', 36);
    set(daughter, 'f', 19);
    set(son, 'm', 10);
    set(brother, 'm', 33);
    set(grandma, 'f', 62);
    head.status.spouse = wife.id;
    wife.status.spouse = head.id;
    for (Character* k : {&daughter, &son}) {
        k->status.father = head.id;
        k->status.mother = wife.id;
        head.status.children.push_back(k->id);
    }
    head.status.mother = brother.status.mother = grandma.id;
    // everyone else in the world is of another house
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.id != head.id && c.id != wife.id && c.id != daughter.id && c.id != son.id && c.id != brother.id &&
            c.id != grandma.id && c.status.family == fam) {
            c.status.family = kNone;
            c.status.dynasty = kNone;
        }
    h.head = head.id, h.wife = wife.id, h.daughter = daughter.id, h.son = son.id, h.brother = brother.id, h.grandma = grandma.id;
    return h;
}

const HeirCandidate* find(const std::vector<HeirCandidate>& cs, EntityId id) {
    for (const auto& c : cs)
        if (c.id == id) return &c;
    return nullptr;
}

} // namespace

TEST(lr_sim_succession_law_by_culture) {
    World w = village();
    const House h = makeHouse(w);
    const Character& head = *w.character(h.head);
    // hellenic: sons, minors with a regent - the son of ten is the heir, his mother the regent
    {
        const auto cs = successionCandidates(w, head, "hellenic");
        CHECK(!cs.empty());
        CHECK(cs[0].id == h.son && cs[0].standing == "law");
        CHECK(cs[0].regent == h.wife);
        CHECK(cs[0].regentYears == 6);
        const HeirCandidate* d = find(cs, h.daughter);
        CHECK(d && d->standing == "custom" && d->why == "daughter");
        const HeirCandidate* b = find(cs, h.brother);
        CHECK(b && b->standing == "council");
        CHECK(!b->votes.empty());
    }
    // egyptian: daughters inherit alike - the grown daughter is the heir
    {
        const auto cs = successionCandidates(w, head, "egyptian");
        CHECK(cs[0].id == h.daughter && cs[0].standing == "law");
        CHECK(cs[0].regent == kNone);
    }
    // steppe: the brother before the children, no minors
    {
        const auto cs = successionCandidates(w, head, "steppe");
        CHECK(cs[0].id == h.brother && cs[0].standing == "law");
        const HeirCandidate* s = find(cs, h.son);
        CHECK(s && s->standing == "custom" && s->why == "minor");
    }
}

TEST(lr_sim_succession_commands) {
    World w = village();
    const House h = makeHouse(w);
    // the head names the brother: he is the law's heir now, whatever the culture
    Command n;
    n.type = "succession_name";
    n.args = {{"id", h.head}, {"heir", h.brother}};
    n = w.applyNow(n);
    CHECK(n.result.empty() || n.result == "ok");
    CHECK(successionCandidates(w, *w.character(h.head), "hellenic")[0].id == h.brother);
    CHECK(heirOf(w, *w.character(h.head)) == h.brother);
    // the head dies; the house goes on against the custom with the daughter: the kin take it ill
    Character& head = *w.character(h.head);
    head.body.alive = false;
    const double aff0 = w.character(h.grandma)->relations[h.daughter].affinity;
    Command t;
    t.type = "succession_take";
    t.source = "player:1";
    t.args = {{"id", h.daughter}, {"from", h.head}, {"gov", "hellenic"}};
    t = w.applyNow(t);
    CHECK(t.result.empty() || t.result == "ok");
    CHECK(w.character(h.daughter)->status.role == "head");
    CHECK(w.character(h.daughter)->controller.isPlayer());
    CHECK(w.character(h.grandma)->relations[h.daughter].affinity < aff0);
    // once chosen, it stays
    Command again = t;
    again.result.clear();
    again.args["id"] = h.brother;
    again = w.applyNow(again);
    CHECK(again.result == "rejected:already_chosen");
}
