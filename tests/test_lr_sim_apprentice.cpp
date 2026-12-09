// LR-319: apprentices and taking into the family (sim/apprentice.hpp): a master teaches a
// knowledge the pupil lacks (the toolmaking a poor man had no way to learn, LR-317) and
// the skill toward their own; practice goes faster near a teacher; the player's person
// asks to learn and takes pupils by the shown chance, an NPC youth asks the player; an
// orphan goes to kin or the shelter, a ward is adopted into the player's dynasty.
#include <algorithm>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/apprentice.hpp"
#include "sim/loc.hpp"
#include "sim/player_asks.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    installAi(w);
    return w;
}

Command cmdOf(const std::string& type, Json args, int player = 1) {
    Command c;
    c.source = "player:" + std::to_string(player);
    c.type = type;
    c.args = std::move(args);
    c.args["player"] = player;
    return c;
}

// Two adults of different households, made a master of toolmaking and a pupil who lacks it.
std::pair<Character*, Character*> masterAndPupil(World& w) {
    Character* m = nullptr;
    Character* p = nullptr;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult") continue;
        if (!m) m = &c;
        else if (c.status.family != m->status.family && c.status.dynasty != m->status.dynasty) {
            p = &c;
            break;
        }
    }
    if (!m || !p) return {nullptr, nullptr};
    for (Character* c : {m, p}) {
        c->ai.queue.clear();
        c->ai.goal = GoalInstance{};
        c->ai.plan = Plan{};
        c->ai.fsm = FsmState{};
        c->relations.clear();
        c->deal = Json::object();
        c->pos = {200.0, 200.0};
    }
    p->pos = {205.0, 200.0};
    m->knowledge.insert({"knapping", "fiber_working", "toolmaking"});
    m->skills["toolmaking"] = 0.7;
    p->knowledge.erase("toolmaking");
    p->skills.erase("toolmaking");
    p->knowledge.insert({"knapping", "fiber_working"});
    // nothing else for the master to teach: only toolmaking counts in the test
    for (auto& [k, v] : m->skills)
        if (k != "toolmaking") v = std::min(v, 0.1);
    return {m, p};
}

} // namespace

TEST(lr_sim_apprentice_master_teaches_lacking_knowledge) {
    World w = realWorld();
    auto [m, p] = masterAndPupil(w);
    CHECK(m && p);
    const auto what = teachable(w, *m, *p);
    CHECK(!what.empty());
    CHECK_EQ(what.front(), std::string("toolmaking"));
    CHECK(startApprenticeship(w, *m, *p));
    CHECK_EQ(masterOf(w, p->id), m->id);
    CHECK(p->status.hasPair(m->id, "master_apprentice"));
    CHECK(!startApprenticeship(w, *m, *p)); // one master at a time
    // learn_ticks of lessons together: the knowledge, then the skill grows toward the master's
    const Tick need = realContent().knowledge.at("toolmaking").learnTicks;
    const ApprenticeRules& r = apprenticeRules(realContent());
    for (Tick t = 0; t <= need + 4 * r.lessonEvery; ++t) {
        p->pos = {205.0, 200.0};
        m->pos = {200.0, 200.0};
        w.step();
    }
    CHECK(p->knowledge.count("toolmaking") == 1);
    CHECK(p->skills["toolmaking"] >= r.startSkill);
}

TEST(lr_sim_apprentice_no_lessons_apart_and_practice_mult) {
    World w = realWorld();
    auto [m, p] = masterAndPupil(w);
    CHECK(startApprenticeship(w, *m, *p));
    const ApprenticeRules& r = apprenticeRules(realContent());
    p->knowledge.insert("toolmaking");
    p->skills["toolmaking"] = 0.2;
    CHECK(teacherPracticeMult(w, *p, "toolmaking") == r.practiceMult);
    p->pos = {200.0 + r.rangeM * 3.0, 200.0};
    CHECK(teacherPracticeMult(w, *p, "toolmaking") == 1.0);
    // apart: no lesson
    for (int i = 0; i < 3; ++i) {
        p->pos = {200.0 + r.rangeM * 3.0, 200.0};
        apprenticeTick(w);
    }
    CHECK(std::abs(p->skills["toolmaking"] - 0.2) < 1e-9);
}

TEST(lr_sim_apprentice_graduates_and_ends) {
    World w = realWorld();
    auto [m, p] = masterAndPupil(w);
    CHECK(startApprenticeship(w, *m, *p));
    p->knowledge.insert("toolmaking");
    p->skills["toolmaking"] = 0.69; // past graduate_share of the master's
    w.run(apprenticeRules(realContent()).lessonEvery + 1);
    CHECK_EQ(masterOf(w, p->id), kNone);
    CHECK(!p->status.hasPair(m->id, "master_apprentice"));
}

TEST(lr_sim_apprentice_player_asks_and_takes) {
    World w = realWorld();
    auto [m, p] = masterAndPupil(w);
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", p->id}})).result, std::string("ok"));
    m->relations[p->id].affinity = 1.0;
    m->relations[p->id].respect = 1.0;
    m->relations[p->id].familiarity = 1.0;
    m->relations[p->id].trust = 1.0;
    const Command q = w.applyNow(cmdOf("apprentice_quote", {{"id", p->id}, {"other", m->id}, {"as", "pupil"}}));
    CHECK(q.result.rfind("ok:0.9", 0) == 0);
    // the talk window offers it, with the chance
    const Json offers = bondOffers(w, *p, *m);
    CHECK(std::any_of(offers.begin(), offers.end(), [](const Json& o) { return o.value("cmd", "") == "apprentice_ask"; }));
    // one roll a day per pair: the same answer again today, maybe another tomorrow
    Command a = w.applyNow(cmdOf("apprentice_ask", {{"id", p->id}, {"master", m->id}}));
    if (a.result == "refused")
        CHECK_EQ(w.applyNow(cmdOf("apprentice_ask", {{"id", p->id}, {"master", m->id}})).result, std::string("refused"));
    for (int day = 0; day < 6 && a.result != "ok"; ++day) {
        w.run(kTicksPerDay);
        a = w.applyNow(cmdOf("apprentice_ask", {{"id", p->id}, {"master", m->id}}));
    }
    CHECK_EQ(a.result, std::string("ok"));
    CHECK_EQ(masterOf(w, p->id), m->id);
    // either side ends it
    CHECK_EQ(w.applyNow(cmdOf("apprentice_end", {{"id", p->id}, {"other", m->id}})).result, std::string("ok"));
    CHECK_EQ(masterOf(w, p->id), kNone);
    // nothing to teach: no chance at all
    p->knowledge.insert("toolmaking");
    p->skills["toolmaking"] = 0.9;
    CHECK_EQ(w.applyNow(cmdOf("apprentice_ask", {{"id", p->id}, {"master", m->id}})).result, std::string("rejected:cannot"));
}

TEST(lr_sim_apprentice_npc_asks_player_master) {
    World w = realWorld();
    auto [m, p] = masterAndPupil(w);
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", m->id}})).result, std::string("ok"));
    postAsk(w, *m, *p, "apprentice", Json::object());
    const Json* ask = pendingAsk(w, *m, p->id);
    CHECK(ask != nullptr);
    const Command ans = w.applyNow(cmdOf("answer_ask", {{"id", m->id}, {"accept", true}, {"from", p->id}}));
    CHECK(ans.result.rfind("rejected", 0) != 0);
    CHECK_EQ(masterOf(w, p->id), m->id);
    // the pupil works for the master's household
    CHECK_EQ(p->deal["apprentice"].value("family", kNone), m->status.family);
}

TEST(lr_sim_apprentice_orphan_sheltered_and_adopted_into_dynasty) {
    World w = realWorld();
    // a child: its household's adults die
    Character* child = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.lifeYears() < 10 && c.body.lifeYears() >= 3 && c.status.family != kNone) {
            child = &c;
            break;
        }
    if (!child) { // the test world may start with no children: make one of an adult
        for (auto& [id, c] : w.characters())
            if (!c.isAnimal() && c.body.alive && c.status.family != kNone && c.body.stage() == "adult") {
                child = &c;
                break;
            }
        CHECK(child != nullptr);
        child->body.ageDays = 6 * kDaysPerYear;
    }
    const EntityId was = child->status.family;
    const EntityId bornDynasty = child->status.dynasty;
    for (EntityId m : w.families().at(was).members)
        if (Character* o = w.character(m); o && o->id != child->id && o->body.lifeYears() >= 14) o->body.alive = false;
    CHECK(isOrphan(w, *child));
    // a shrine kept by another household makes it the shelter
    EntityId keeperFam = kNone;
    for (const auto& [fid, f] : w.families())
        if (fid != was && f.dynasty != bornDynasty && f.settlement == child->status.settlement && !f.members.empty()) {
            keeperFam = fid;
            break;
        }
    CHECK(keeperFam != kNone);
    WorldObject shrine;
    shrine.type = "shrine";
    shrine.pos = child->pos;
    shrine.ownerFamily = keeperFam;
    w.addObject(shrine);
    apprenticeDaily(w);
    CHECK(child->status.family != was);
    CHECK(child->status.role == "ward" || child->status.role == "kin");
    // the player's person takes the child into the house: the dynasty takes it in
    Character* me = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.status.family != child->status.family &&
            c.status.family != was) {
            me = &c;
            break;
        }
    CHECK(me != nullptr);
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me->id}})).result, std::string("ok"));
    for (EntityId k : w.families().at(child->status.family).members)
        if (Character* kc = w.character(k)) kc->relations[me->id].trust = 1.0, kc->relations[me->id].affinity = 1.0;
    const Command q = w.applyNow(cmdOf("adopt_quote", {{"id", me->id}, {"who", child->id}}));
    CHECK(q.result.rfind("ok:0.", 0) == 0 || q.result == "ok:1.00");
    Command a;
    for (int day = 0; day < 10; ++day) {   // one roll a day: ask again the next day
        a = w.applyNow(cmdOf("adopt", {{"id", me->id}, {"who", child->id}}));
        if (a.result == "ok") break;
        w.run(kTicksPerDay);
        if (!child->body.alive) break;
    }
    CHECK_EQ(a.result, std::string("ok"));
    CHECK_EQ(child->status.family, me->status.family);
    CHECK_EQ(child->status.dynasty, me->status.dynasty);
    CHECK(std::find(me->status.children.begin(), me->status.children.end(), child->id) != me->status.children.end());
    // a child with a family is not given away
    Character* other = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.lifeYears() < 14 && c.status.family != me->status.family && !isWard(c) &&
            !isOrphan(w, c))
            other = &c;
    if (other) CHECK(adoptChance(w, *me, *other) == 0.0);
}

TEST(lr_sim_apprentice_loc_keys) {
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    CHECK(!apprenticeLocKeys(realContent()).empty());
    for (const auto& k : apprenticeLocKeys(realContent())) {
        if (!loc.has("ru", k)) std::printf("missing ru %s\n", k.c_str());
        CHECK(loc.has("ru", k));
        CHECK(loc.has("en", k));
    }
    CHECK(checkApprentice(realContent()).empty());
}
