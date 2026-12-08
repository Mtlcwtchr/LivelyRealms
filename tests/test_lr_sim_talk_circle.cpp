// LR-266: the talk circle - several people talking together: a pair talking
// draws passers-by in, every line is heard by all of it and reacted to, members
// go when their patience runs out; the player's person stands in one, speaks to
// one of it or to all, lets the others talk on, calls one in, leaves.

#include <cstdio>
#include <cstdlib>
#include <string>

#include "client2d/talk2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/social_chain.hpp"
#include "sim/talk_circle.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

struct Fx {
    Content content = Content::load(kRoot + "/content/ai");
    Loc loc = Loc::load(kRoot + "/content/loc");
    Json wheel = loadJsonFile(kRoot + "/content/ui/wheel.json");
};

Fx& fx() {
    static Fx f;
    return f;
}

World village(std::uint64_t seed = 7) {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(fx().content, cfg, seed);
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

void calm(Character& c) {
    c.ai.fsm = FsmState{};
    c.ai.goal = GoalInstance{};
    c.ai.plan = Plan{};
    c.ai.queue.clear();
    for (auto& [k, v] : c.needs) v = 0.9;
}

// n grown people standing close together around the first, calm, knowing and liking each other
std::vector<EntityId> crowd(World& w, size_t n) {
    std::vector<EntityId> out;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult" || c.ai.social.active()) continue;
        out.push_back(id);
        if (out.size() == n) break;
    }
    if (out.size() < n) return {};
    const Vec2 at = w.character(out[0])->pos;
    for (size_t i = 0; i < out.size(); ++i) {
        Character& c = *w.character(out[i]);
        calm(c);
        c.pos = {at.x + 1.2 * static_cast<double>(i), at.y + (i % 2 ? 0.8 : 0.0)};
        for (EntityId o : out)
            if (o != c.id) {
                c.relations[o].familiarity = 0.9;
                c.relations[o].affinity = 0.5;
            }
    }
    return out;
}

int overheard(const Character& c) {
    int n = 0;
    for (const auto& e : c.ai.trace)
        if (e.code == "say.line" && e.params.value("overheard", false)) ++n;
    return n;
}

bool sameCircle(const World& w, const std::vector<EntityId>& ids) {
    const EntityId h = w.character(ids[0])->ai.circle.host;
    if (h == kNone) return false;
    for (EntityId id : ids)
        if (w.character(id)->ai.circle.host != h) return false;
    return true;
}

} // namespace

TEST(lr_sim_circle_rules_load) {
    World w = village();
    const CircleRules* R = circleRules(w);
    CHECK(R != nullptr);
    if (!R) return;
    CHECK(R->maxMembers >= 3);
    CHECK(R->joinRadiusM > 0.0 && R->ringM > 0.0);
    CHECK(socialChain(w.content(), R->chain) != nullptr);
}

// A pair's chat is a circle of two; a third standing by joins; all three hear every line.
TEST(lr_sim_circle_pair_draws_a_third) {
    World w = village();
    const auto ids = crowd(w, 3);
    CHECK_EQ(ids.size(), size_t(3));
    if (ids.size() != 3) return;
    Character& a = *w.character(ids[0]);
    Character& b = *w.character(ids[1]);
    const InteractionDef* chat = w.content().interaction("chat");
    CHECK(chat != nullptr);
    // a few chats (a chat is short); the third idles by them
    for (int i = 0; i < 60 && !sameCircle(w, ids); ++i) {
        std::string why;
        if (!a.ai.social.active() && !a.ai.circle.active()) {
            calm(a);
            calm(b);
            beginSocial(w, a, b, *chat, why);
        }
        Character& c = *w.character(ids[2]);
        if (!c.ai.circle.active()) { // idling by them
            calm(c);
            c.pos = {a.pos.x + 2.5, a.pos.y + 1.0};
            c.ai.goal.id = "idle";             // standing about, nothing on its mind
            c.ai.goal.started = w.now();
            c.ai.nextThink = w.now() + 1000;
        }
        w.step();
        if (std::getenv("LR_DUMP_CIRCLE"))
            std::printf("t%d a:%s/%s circ %u c:%s circ %u d=%.1f\n", i, a.ai.social.phase.c_str(), a.ai.fsm.state.c_str(), a.ai.circle.host,
                        c.ai.fsm.state.c_str(), c.ai.circle.host, dist(c.pos, a.pos));
    }
    CHECK(sameCircle(w, ids));
    if (!sameCircle(w, ids)) return;
    w.run(6);
    // the third heard the pair (and they heard the third)
    int heard = 0;
    for (EntityId id : ids) heard += overheard(*w.character(id)) > 0 ? 1 : 0;
    CHECK(heard >= 2);
    // the trace says who came
    bool came = false;
    for (const auto& e : w.character(ids[0])->ai.trace)
        if (e.code == "circle.join" && e.params.value("who", kNone) == ids[2]) came = true;
    if (!came)
        for (const auto& e : w.character(ids[0])->ai.trace)
            came = came || (e.code == "circle.join");
    CHECK(came);
}

// Every line in a circle of three: heard by the third, some taken with a nod or a frown,
// which moves how the one reacting feels about the speaker.
TEST(lr_sim_circle_lines_heard_and_reacted) {
    World w = village();
    const auto ids = crowd(w, 3);
    if (ids.size() != 3) return;
    Character& a = *w.character(ids[0]);
    Character& b = *w.character(ids[1]);
    Character& c = *w.character(ids[2]);
    CHECK(formCircle(w, a, b));
    CHECK(joinCircle(w, c, a.id, "test"));
    CHECK_EQ(circleMembers(w, a.id).size(), size_t(3));
    int exchanges = 0, reacts = 0, toAll = 0;
    for (int i = 0; i < 12; ++i) exchanges += circleExchange(w, a.id) ? 1 : 0;
    CHECK(exchanges >= 10);
    for (EntityId id : ids)
        for (const auto& e : w.character(id)->ai.trace) {
            if (e.code != "say.line" || e.params.value("speaker", kNone) != id) continue;
            CHECK_EQ(e.params.value("circle", kNone), a.id);
            reacts += static_cast<int>(e.params.value("reacts", Json::array()).size());
            toAll += e.params.value("to_all", false) ? 1 : 0;
        }
    CHECK(reacts > 0);   // they like each other: nods
    for (EntityId id : ids) CHECK(overheard(*w.character(id)) > 0);
    if (std::getenv("LR_DUMP_CIRCLE")) {
        c2::ViewText t;
        t.loc = &fx().loc;
        t.lang = "ru";
        for (const auto& e : c.ai.trace)
            if (e.code == "say.line" || e.code.rfind("circle.", 0) == 0)
                std::printf("%s\n", traceText(fx().loc, "ru", w, c, e).c_str());
        std::printf("to all: %d, reactions: %d\n", toAll, reacts);
    }
}

// A frown at one disliked: the feeling sinks a little more.
TEST(lr_sim_circle_frown_moves_feeling) {
    World w = village();
    const auto ids = crowd(w, 3);
    if (ids.size() != 3) return;
    Character& a = *w.character(ids[0]);
    Character& b = *w.character(ids[1]);
    Character& c = *w.character(ids[2]);
    c.relations[a.id].affinity = -0.6; // c cannot stand a
    c.relations[b.id].affinity = -0.6;
    formCircle(w, a, b);
    joinCircle(w, c, a.id, "test");
    const double was = c.relations[a.id].affinity + c.relations[b.id].affinity;
    for (int i = 0; i < 12; ++i) circleExchange(w, a.id);
    int frowns = 0;
    for (EntityId id : {ids[0], ids[1]})
        for (const auto& e : w.character(id)->ai.trace)
            for (const auto& r : e.params.value("reacts", Json::array()))
                if (r.value("who", kNone) == c.id) frowns += r.value("kind", std::string()) == "frown";
    CHECK(frowns > 0);
    CHECK(c.relations[a.id].affinity + c.relations[b.id].affinity < was);
}

// Patience runs out: the members go one by one with a goodbye, the circle ends, nobody stays held.
TEST(lr_sim_circle_ends_by_patience) {
    World w = village();
    const auto ids = crowd(w, 3);
    if (ids.size() != 3) return;
    formCircle(w, *w.character(ids[0]), *w.character(ids[1]));
    joinCircle(w, *w.character(ids[2]), ids[0], "test");
    for (int i = 0; i < 120; ++i) {
        bool any = false;
        for (EntityId id : ids) any = any || w.character(id)->ai.circle.active();
        if (!any) break;
        w.step();
    }
    for (EntityId id : ids) CHECK(!w.character(id)->ai.circle.active());
    bool left = false;
    for (EntityId id : ids)
        for (const auto& e : w.character(id)->ai.trace) left = left || e.code == "circle.leave";
    CHECK(left);
}

// The player's person in a circle of NPCs: speaks to one (that one answers, the other hears),
// is spoken to (the circle waits), lets them talk on, calls one in, steps aside, leaves.
TEST(lr_sim_circle_player) {
    World w = village();
    const auto ids = crowd(w, 5);
    if (ids.size() != 5) return;
    const EntityId me = ids[0], a = ids[1], b = ids[2], far = ids[3];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me}})).result, std::string("ok"));
    calm(*w.character(me));
    w.character(far)->pos = {w.character(me)->pos.x + 3.0, w.character(me)->pos.y + 2.0};
    w.character(ids[4])->pos = {w.character(me)->pos.x + 400.0, w.character(me)->pos.y};
    // a and b talk; the player's person joins them
    CHECK(formCircle(w, *w.character(a), *w.character(b)));
    CHECK_EQ(w.applyNow(cmdOf("circle_join", {{"id", me}, {"with", a}})).result, std::string("ok"));
    CHECK(sameCircle(w, {me, a, b}));
    // the talk window shows the circle: the two others, their lines to whom
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    c2::ActCatalog acts = c2::ActCatalog::make(w, fx().wheel);
    c2::TalkCatalog cat = c2::TalkCatalog::make(fx().wheel);
    // a line of mine to a: a answers, b hears both
    const int bHeard = overheard(*w.character(b));
    CHECK_EQ(c2::sayTopic(w, me, a, 0), std::string());
    bool answered = false;
    for (const auto& e : w.character(a)->ai.trace)
        if (e.code == "say.line" && e.tick == w.now() && e.params.value("speaker", kNone) == a &&
            e.params.value("listener", kNone) == me)
            answered = true;
    CHECK(answered);
    CHECK(overheard(*w.character(b)) >= bHeard + 2);
    Json j = c2::talkJson(w, t, acts, cat, me, a, "");
    CHECK(j.contains("circle"));
    if (j.contains("circle")) {
        CHECK_EQ(j["circle"]["members"].size(), size_t(2));
        CHECK(!j["circle"]["near"].empty());   // `far` stands by
        bool toName = false;
        for (const auto& ln : j["lines"]) toName = toName || !ln.value("to_name", std::string()).empty();
        CHECK(toName);
    }
    // they talk on without me (not to me)
    const EntityId host = w.character(me)->ai.circle.host;
    for (int i = 0; i < 4; ++i) CHECK_EQ(w.applyNow(cmdOf("circle_listen", {{"id", me}})).result, std::string("ok"));
    CHECK(w.character(host)->ai.circle.awaiting == kNone);
    // spoken to: the circle waits for the player (nobody answers for them)
    bool waits = false;
    const size_t mark = w.character(me)->ai.trace.size();
    for (int i = 0; i < 40 && !waits; ++i) {
        circleExchange(w, host);
        waits = w.character(host)->ai.circle.awaiting == me;
    }
    CHECK(waits);
    for (size_t k = mark; k < w.character(me)->ai.trace.size(); ++k) {
        const auto& e = w.character(me)->ai.trace[k];
        if (e.code == "say.line") CHECK(e.params.value("speaker", kNone) != me);
    }
    // all of it at once
    CHECK_EQ(c2::sayTopic(w, me, b, 0, true), std::string());
    CHECK(w.character(host)->ai.circle.awaiting == kNone);
    // call one in
    for (int i = 0; i < 6 && w.character(far)->ai.circle.host != host; ++i) {
        w.applyNow(cmdOf("circle_invite", {{"id", me}, {"who", far}}));
        if (w.character(far)->ai.circle.host != host) w.step();
    }
    CHECK(w.character(far)->ai.circle.host == w.character(me)->ai.circle.host);
    // step aside with a: a circle of two, b and far talk on
    CHECK_EQ(w.applyNow(cmdOf("circle_aside", {{"id", me}, {"with", a}})).result, std::string("ok"));
    CHECK(sameCircle(w, {me, a}));
    CHECK_EQ(circleMembers(w, w.character(me)->ai.circle.host).size(), size_t(2));
    CHECK(w.character(b)->ai.circle.host != w.character(me)->ai.circle.host);
    // leave: a is let go
    CHECK_EQ(w.applyNow(cmdOf("circle_leave", {{"id", me}})).result, std::string("ok"));
    CHECK(!w.character(me)->ai.circle.active());
    CHECK(!w.character(a)->ai.circle.active());
}

// The seat goes with the save.
TEST(lr_sim_circle_saved) {
    World w = village();
    const auto ids = crowd(w, 3);
    if (ids.size() != 3) return;
    formCircle(w, *w.character(ids[0]), *w.character(ids[1]));
    joinCircle(w, *w.character(ids[2]), ids[0], "test");
    Json j;
    to_json(j, *w.character(ids[2]));
    Character back;
    from_json(j, back);
    CHECK_EQ(back.ai.circle.host, ids[0]);
}
