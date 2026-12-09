// LR-204: talk that does not stand still and amends that work - an apology
// weighed by the one wronged, the loss made good with coin or goods; the deed
// stops being thrown in the doer's face once it is settled.

#include <cstdio>
#include <cstdlib>
#include <string>

#include "client2d/talk2d.hpp"
#include "sim/amends.hpp"
#include "sim/consequences.hpp"
#include "sim/justice.hpp"
#include "sim/loc_gen.hpp"
#include "sim/social_chain.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/dialogue_corpus.hpp"
#include "sim/dialogue_memory.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/trade.hpp"
#include "sim/player_asks.hpp"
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

template <class F>
void runUntil(World& w, Tick n, F done) {
    for (Tick i = 0; i < n && !done(); ++i) w.step();
}

void calm(Character& c) {
    c.ai.fsm = FsmState{};
    c.ai.goal = GoalInstance{};
    c.ai.plan = Plan{};
    c.ai.queue.clear();
    for (auto& [k, v] : c.needs) v = 0.9;
}

struct Pair {
    Character* me = nullptr;
    Character* them = nullptr;
    WorldObject* store = nullptr; // their household's
};

Pair pairWithStore(World& w) {
    Pair p;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult") continue;
        if (!p.me) { p.me = &c; continue; }
        if (c.status.family == p.me->status.family || c.status.family == kNone) continue;
        auto f = w.families().find(c.status.family);
        if (f == w.families().end() || !w.object(f->second.storage)) continue;
        p.them = &c;
        p.store = w.object(f->second.storage);
        break;
    }
    return p;
}

std::vector<std::string> linesOf(World& w, EntityId me, EntityId them) {
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    c2::ActCatalog acts = c2::ActCatalog::make(w, fx().wheel);
    c2::TalkCatalog cat = c2::TalkCatalog::make(fx().wheel);
    const Json j = c2::talkJson(w, t, acts, cat, me, them, "");
    std::vector<std::string> out;
    for (const auto& l : j["lines"]) out.push_back((l["who"].get<EntityId>() == me ? "  me: " : "  np: ") + l["text"].get<std::string>());
    for (const auto& tp : j["topics"]) out.push_back("  [topic] " + tp["act"].get<std::string>() + " " + tp["label"].get<std::string>());
    return out;
}

void dump(const char* what, const std::vector<std::string>& v) {
    if (!std::getenv("LR_DUMP_TALK")) return;
    std::printf("--- %s\n", what);
    for (const auto& s : v) std::printf("%s\n", s.c_str());
}

void dumpRel(World& w, EntityId me, EntityId them) {
    if (!std::getenv("LR_DUMP_TALK")) return;
    const Relation& r = w.character(them)->relations[me];
    std::printf("rel: aff %.2f trust %.2f enmity %.2f  wariness %.2f\n", r.affinity, r.trust, r.enmity,
                deedWariness(w, *w.character(them), me));
}

// the player's person does `act` to `them` and the talk runs out
void perform(World& w, EntityId me, EntityId them, const std::string& act) {
    calm(*w.character(me));
    calm(*w.character(them));
    w.character(them)->pos = {w.character(me)->pos.x + 1.5, w.character(me)->pos.y};
    const Command c = w.applyNow(cmdOf("perform", {{"id", me}, {"interaction", act}, {"target", them}}));
    if (std::getenv("LR_DUMP_TALK")) std::printf("perform %s: %s\n", act.c_str(), c.result.c_str());
    runUntil(w, 3, [&] { return w.character(me)->ai.social.active(); });
    runUntil(w, 40, [&] { return !w.character(me)->ai.social.active() && !w.character(me)->ai.goal.valid(); });
    w.run(6);
}

} // namespace

TEST(lr_sim_amends_dump) {
    if (!std::getenv("LR_DUMP_TALK")) return;
    World w = village();
    Pair p = pairWithStore(w);
    CHECK(p.me && p.them && p.store);
    if (!p.me || !p.them || !p.store) return;
    const EntityId me = p.me->id, them = p.them->id;
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me}})).result, std::string("ok"));
    for (int i = 0; i < 4; ++i) perform(w, me, them, "chat");
    dump("chats before", linesOf(w, me, them));
    dumpRel(w, me, them);
    // the theft, seen by the owner
    p.store->stock["ale"] = 3;
    w.character(them)->pos = p.store->pos;
    w.character(me)->pos = p.store->pos;
    InteractionDef take = *w.content().interaction("take_ale@foreign");
    take.visibility = "public";
    applyEffects(w, *w.character(me), take, p.store, nullptr);
    w.run(4);
    dumpRel(w, me, them);
    perform(w, me, them, "apologize");
    dump("apology", linesOf(w, me, them));
    dumpRel(w, me, them);
    w.character(me)->inventory["coin"] = 30;
    Offer o;
    o.mode = "gift";
    o.give["coin"] = 6;
    makeOffer(w, *w.character(me), *w.character(them), o);
    w.run(4);
    dump("gift", linesOf(w, me, them));
    dumpRel(w, me, them);
    for (int i = 0; i < 4; ++i) perform(w, me, them, "chat");
    dump("chats after", linesOf(w, me, them));
}

namespace {

// The player's person `me` took ale from `them`'s household before their eyes.
struct Theft {
    World w = village();
    EntityId me = kNone, them = kNone;
    WorldObject* store = nullptr;
    bool ok = false;
    Theft() {
        Pair p = pairWithStore(w);
        if (!p.me || !p.them || !p.store) return;
        me = p.me->id;
        them = p.them->id;
        store = p.store;
        store->stock["ale"] = 3;
        w.character(them)->pos = store->pos;
        w.character(me)->pos = store->pos;
        InteractionDef take = *w.content().interaction("take_ale@foreign");
        take.visibility = "public";
        applyEffects(w, *w.character(me), take, store, nullptr);
        ok = store->stock["ale"] == 2;
    }
    Character& M() { return *w.character(me); }
    Character& T() { return *w.character(them); }
};

int countMem(const Character& c, const std::string& type, EntityId who) {
    int n = 0;
    for (const auto& m : c.memory) n += m.type == type && !m.who.empty() && m.who[0] == who;
    return n;
}

// the keys of the lines `who` said to `to` since tick `from`
std::vector<std::string> keysSaid(const Character& who, EntityId to, Tick from) {
    std::vector<std::string> out;
    for (const auto& e : who.ai.trace)
        if (e.code == "say.line" && e.tick >= from && e.params.value("speaker", kNone) == who.id &&
            e.params.value("listener", kNone) == to)
            out.push_back(e.params.value("key", std::string()));
    return out;
}

bool anyStarts(const std::vector<std::string>& v, const std::string& p) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& s) { return s.rfind(p, 0) == 0; });
}

} // namespace

TEST(lr_sim_amends_grievance_of_a_theft) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    const Grievance g = grievanceOf(t.w, t.T(), t.me);
    CHECK(g.any());
    CHECK(g.debt >= 1);   // a jug of ale is worth something
    CHECK(g.weight > 0.3);
    CHECK(!g.wrongs.empty() && g.wrongs.front().mine && g.wrongs.front().item == "ale");
    // nothing held against a stranger, nor against oneself
    CHECK(!grievanceOf(t.w, t.M(), t.them).any());
    CHECK(!grievanceOf(t.w, t.T(), t.them).any());
    // the apology's chance: warmer feelings help, enmity and repeated sorries hurt
    Relation& r = t.T().relations[t.me];
    r.affinity = 0.8, r.trust = 0.5, r.enmity = 0.0;
    const double warm = apologyChance(t.w, t.T(), t.M(), g);
    r.affinity = -0.5, r.trust = -0.5, r.enmity = 0.8;
    const double cold = apologyChance(t.w, t.T(), t.M(), g);
    CHECK(warm > cold + 0.3);
    r.affinity = 0.8, r.trust = 0.5, r.enmity = 0.0;
    MemoryEntry asked;
    asked.type = "amends_asked";
    asked.who = {t.me};
    t.w.remember(t.T(), asked);
    t.w.remember(t.T(), asked);
    CHECK(apologyChance(t.w, t.T(), t.M(), g) < warm - 0.2);
}

TEST(lr_sim_amends_apology_then_payment) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    const Grievance g0 = grievanceOf(t.w, t.T(), t.me);
    const double w0 = deedWariness(t.w, t.T(), t.me);
    CHECK(w0 > 0.3);
    // an apology: taken or not, it is answered aloud with the debt, never a bare "ладно, забыли"
    bool taken = false;
    for (int i = 0; i < 12 && !taken; ++i) {
        Relation& r = t.T().relations[t.me];
        r.affinity = 0.9, r.trust = 0.6, r.enmity = 0.0;
        t.T().memory.erase(std::remove_if(t.T().memory.begin(), t.T().memory.end(),
                                          [](const MemoryEntry& m) { return m.type == "amends_asked"; }),
                           t.T().memory.end());
        const Tick at = t.w.now();
        amendsAfterAct(t.w, t.M(), *t.w.content().interaction("apologize"), &t.T(), true);
        const auto said = keysSaid(t.T(), t.me, at);
        CHECK(anyStarts(said, "say.amends.apology_"));
        taken = anyStarts(said, "say.amends.apology_taken");
        if (!taken) t.w.step();
    }
    CHECK(taken);
    if (!taken) return;
    const Grievance g1 = grievanceOf(t.w, t.T(), t.me);
    if (g0.debt > amendsRules(t.w.content()).smallDebt) {
        // a loss of some worth: forgiven in part, the debt stays, the deed weighs less
        CHECK(g1.any());
        CHECK_EQ(g1.debt, g0.debt);
        CHECK(g1.weight < g0.weight);
    } else {
        CHECK(!g1.any()); // a trifle: let go
    }
    // the loss made good by a gift of coin: settled, let go, the grudge eased
    t.M().inventory["coin"] = 40;
    const double enmity0 = t.T().relations[t.me].enmity;
    Offer o;
    o.mode = "gift";
    o.give["coin"] = std::max(1, g0.debt);
    const Tick at = t.w.now();
    makeOffer(t.w, t.M(), t.T(), o);
    if (g1.any()) CHECK(anyStarts(keysSaid(t.T(), t.me, at), "say.amends.paid_full"));
    CHECK(!grievanceOf(t.w, t.T(), t.me).any());
    CHECK(deedWariness(t.w, t.T(), t.me) < 0.05);
    CHECK(t.T().relations[t.me].enmity <= enmity0);
    // the deed is no longer thrown in the doer's face
    for (const auto& tp : dialogueTopics(t.w, t.T(), t.M())) CHECK(tp.act != "accuse");
}

TEST(lr_sim_amends_part_payment_and_household) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    // a bigger loss: the whole household holds it; part of it paid to another member
    for (auto& m : t.T().memory)
        if (isDeedMemory(m.type) && !m.who.empty() && m.who[0] == t.me) m.goods["ale"] = 6;
    const Grievance g0 = grievanceOf(t.w, t.T(), t.me);
    CHECK(g0.debt >= 4);
    const Tick at = t.w.now();
    amendsAfterGift(t.w, t.M(), t.T(), 1);
    CHECK(anyStarts(keysSaid(t.T(), t.me, at), "say.amends.paid_part"));
    CHECK_EQ(grievanceOf(t.w, t.T(), t.me).debt, g0.debt - 1);
    amendsAfterGift(t.w, t.M(), t.T(), g0.debt); // more than enough
    CHECK(!grievanceOf(t.w, t.T(), t.me).any());
    // a gift to one who holds nothing changes nothing and says nothing of debts
    const Tick at2 = t.w.now();
    amendsAfterGift(t.w, t.T(), t.M(), 5);
    CHECK(!anyStarts(keysSaid(t.M(), t.them, at2), "say.amends."));
}

TEST(lr_sim_amends_closes_the_case) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    applyEffects(t.w, t.T(), *t.w.content().interaction("accuse_publicly"), nullptr, &t.M());
    const bool opened = countMem(t.M(), "case_pending", t.them) == 1;
    amendsAfterGift(t.w, t.M(), t.T(), 50);
    CHECK(!grievanceOf(t.w, t.T(), t.me).any());
    if (opened) {
        CHECK_EQ(countMem(t.M(), "case_pending", t.them), 0);
        CHECK_EQ(countMem(t.M(), "case_closed", t.them), 1);
    }
    for (const auto& q : t.T().ai.queue) CHECK(!(q.task == "accuse_publicly" && q.target == t.me));
}

TEST(lr_sim_amends_nothing_to_forgive) {
    World w = village();
    Pair p = pairWithStore(w);
    CHECK(p.me && p.them);
    if (!p.me || !p.them) return;
    const Tick at = w.now();
    amendsAfterAct(w, *p.me, *w.content().interaction("apologize"), p.them, true);
    CHECK(anyStarts(keysSaid(*p.them, p.me->id, at), "say.amends.apology_nothing"));
}

TEST(lr_sim_amends_victim_speaks_of_self_and_no_stray_words) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    const auto rc = recall(t.w, t.T(), t.me);
    CHECK(!rc.empty());
    if (rc.empty()) return;
    const std::string name = t.T().name.substr(0, t.T().name.find(' '));
    for (std::uint64_t seed = 1; seed < 40; ++seed) {
        Utterance u;
        u.speaker = t.them;
        u.listener = t.me;
        u.act = "accuse";
        u.content = rc.front().prop;
        u.epi = rc.front().epi;
        u.seed = seed;
        const std::string s = utteranceText(fx().loc, "ru", t.w, u, "say.accuse.seen");
        CHECK(s.find(name) == std::string::npos);      // not "у Ментора", but "у меня"
        CHECK(s.find("что-то") == std::string::npos);  // no {place} of the line in the deed
    }
}

TEST(lr_sim_talk_lines_go_round) {
    // the same key twice in a pair's hearing: never the same variant running
    World w = village();
    Pair p = pairWithStore(w);
    CHECK(p.me && p.them);
    if (!p.me || !p.them) return;
    const std::string key = "say.talk.talk_bye";
    const Json* pool = fx().loc.find("ru", key);
    CHECK(pool && pool->is_array() && pool->size() >= 4);
    if (!pool || !pool->is_array()) return;
    std::vector<size_t> seen;
    for (int i = 0; i < 8; ++i) {
        Character& a = i % 2 ? *p.them : *p.me;
        Character& b = i % 2 ? *p.me : *p.them;
        const SaidLine l = say(w, a, b, "farewell", std::nullopt, Epistemic{}, "", "talk_bye");
        CHECK(l.ok());
        if (!l.ok()) return;
        if (l.key != key) continue; // a relation-flavoured rule may win; the plain pool is under test
        seen.push_back(lineVariantHash(l.utterance.seed, key) % pool->size());
        w.step();
    }
    for (size_t i = 1; i < seen.size(); ++i) CHECK(seen[i] != seen[i - 1]);
}

TEST(lr_sim_talk_reply_to_an_accusation) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    CHECK_EQ(t.w.applyNow(cmdOf("take_control", {{"id", t.me}})).result, std::string("ok"));
    // the wronged one brings it up in a chat; the player's person answers to it
    const Tick at = t.w.now();
    for (int i = 0; i < 3; ++i) {
        calm(t.M());
        calm(t.T());
        t.T().pos = {t.M().pos.x + 1.5, t.M().pos.y};
        std::string why;
        if (!beginSocial(t.w, t.T(), t.M(), *t.w.content().interaction("chat"), why)) break;
        runUntil(t.w, 30, [&] { return !t.T().ai.social.active(); });
        t.w.run(kTicksPerDay / 8); // not straight away again
    }
    const auto mine = keysSaid(t.M(), t.them, at);
    const auto theirs = keysSaid(t.T(), t.me, at);
    if (anyStarts(theirs, "say.accuse")) CHECK(anyStarts(mine, "say.talk.talk_reply_accused"));
    CHECK(std::none_of(mine.begin(), mine.end(), [](const std::string& k) { return k == "dialogue.inform.neutral_3"; }));
}

TEST(lr_sim_amends_corpus_dump) {
    if (!std::getenv("LR_DUMP_CORPUS")) return;
    for (const char* lang : {"ru", "en"}) {
        CorpusOptions o;
        o.count = std::getenv("LR_CORPUS_N") ? std::atoi(std::getenv("LR_CORPUS_N")) : 600;
        o.seed = 1;
        o.lang = lang;
        const auto lines = generateDialogueCorpus(fx().content, fx().loc, o);
        const CorpusReport r = checkDialogueCorpus(lines, fx().content, fx().loc, lang, o.run);
        std::printf("%s fired %d / %d\n", lang, r.rulesFired, r.rulesTotal);
        for (const auto& i : r.issues)
            if (i.severity == "error") std::printf("  ERR #%d %s\n", i.line, i.message.c_str());
        int n = 0;
        for (const auto& id : r.rulesNever) if (n++ < 400) std::printf("  never %s\n", id.c_str());
        for (const auto& id : r.rulesShadowed) std::printf("  shadow %s\n", id.c_str());
    }
}

// LR-274: an apology to the player's person is answered by the player, not rolled
// by the person's own mind; a yes forgives as an NPC forgives.
TEST(lr_sim_amends_apology_to_player_waits_for_answer) {
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    CHECK_EQ(t.w.applyNow(cmdOf("take_control", {{"id", t.them}})).result, std::string("ok"));
    const Grievance g0 = grievanceOf(t.w, t.T(), t.me);
    CHECK(g0.any());
    const Tick at = t.w.now();
    amendsAfterAct(t.w, t.M(), *t.w.content().interaction("apologize"), &t.T(), true);
    CHECK(!anyStarts(keysSaid(t.T(), t.me, at), "say.amends.apology_"));   // no answer of its own
    const Json* a = pendingAsk(t.w, t.T(), t.me);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK_EQ(a->value("kind", std::string()), std::string("apology"));
    CHECK_EQ(t.w.applyNow(cmdOf("answer_ask", {{"id", t.them}, {"accept", true}, {"from", t.me}})).result, std::string("ok"));
    CHECK(anyStarts(keysSaid(t.T(), t.me, at), "say.amends.apology_taken"));
    CHECK(pendingAsk(t.w, t.T(), t.me) == nullptr);
    CHECK(grievanceOf(t.w, t.T(), t.me).weight < g0.weight || !grievanceOf(t.w, t.T(), t.me).any());
}

TEST(lr_sim_amends_conscience_goes_to_apologize) {
    // LR-263: only the doer who knows his wrong, toward the one who holds it against him
    Theft t;
    CHECK(t.ok);
    if (!t.ok) return;
    const double p = conscienceChance(t.w, t.M(), t.T());
    CHECK(p > 0.0);
    CHECK_EQ(conscienceChance(t.w, t.T(), t.M()), 0.0);  // the victim has nothing to mend
    CHECK_EQ(conscienceChance(t.w, t.M(), t.M()), 0.0);
    // an honest doer goes sooner than an unscrupulous one
    t.M().traits = {"unscrupulous"};
    const double low = conscienceChance(t.w, t.M(), t.T());
    t.M().traits = {"honest"};
    const double high = conscienceChance(t.w, t.M(), t.T());
    CHECK(high > low);
    // the pass queues an apology to the one wronged, once, and traces why
    for (int day = 0; day < 40 && t.M().ai.queue.empty(); ++day) {
        amendsDaily(t.w);
    }
    bool queued = false;
    for (const auto& q : t.M().ai.queue) queued = queued || (q.task == "apologize" && q.target == t.them && q.source == "conscience");
    CHECK(queued);
}
