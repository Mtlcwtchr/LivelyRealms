// LR-259: the world around as a root of talk (sim/ambient.hpp): the weather, the
// fields, the home, work, health and kin are noticed as observations; small talk
// brings them up when there is nothing better; the hearer agrees, answers with
// his own or takes it in as word of it; the player asks "how is life".

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/ambient.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/loc.hpp"
#include "sim/news.hpp"
#include "sim/rumors.hpp"
#include "sim/social_chain.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

const Loc& realLoc() {
    static const Loc l = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    return l;
}

World quietWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    return makeTestWorld(realContent(), cfg, seed);
}

// Adults of different households.
std::vector<Character*> strangers(World& w, size_t n) {
    std::vector<Character*> out;
    std::set<EntityId> fams;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult") continue;
        if (fams.count(c.status.family)) continue;
        bool kinOf = false;
        for (Character* o : out) kinOf = kinOf || o->status.spouse == c.id || c.status.spouse == o->id;
        if (kinOf) continue;
        fams.insert(c.status.family);
        out.push_back(&c);
        if (out.size() >= n) break;
    }
    return out;
}

bool clean(const std::string& s) {
    return !s.empty() && s.find('[') == std::string::npos && s.find('{') == std::string::npos;
}

struct Said {
    std::string act, rule, text;
    EntityId speaker = kNone;
};

std::vector<Said> linesOf(const World& w, const Character& c, const std::string& lang = "ru") {
    std::vector<Said> out;
    for (const auto& e : c.ai.trace)
        if (e.code == "say.line")
            out.push_back({e.params.value("act", std::string()), e.params.value("rule", std::string()),
                           lineText(realLoc(), lang, w, e.params), e.params.value("speaker", kNone)});
    return out;
}

void dump(const std::vector<Said>& v) {
    if (!std::getenv("LR_DUMP_AMBIENT")) return;
    for (const auto& s : v) std::printf("  [%s %s] %s\n", s.act.c_str(), s.rule.c_str(), s.text.c_str());
}

void clearObs(Character& c) {
    c.memory.erase(std::remove_if(c.memory.begin(), c.memory.end(), [](const MemoryEntry& m) { return m.type.rfind("obs.", 0) == 0; }),
                   c.memory.end());
}

// An observation as the daily pass writes it.
void observed(World& w, Character& c, const std::string& id, double salience = 0.5) {
    MemoryEntry m;
    m.tick = w.now();
    m.type = ambientMemType(id);
    m.who = {c.id};
    m.salience = salience;
    m.source = "seen";
    m.goods["day0"] = w.day();
    m.goods["last"] = w.day();
    m.goods["i"] = 1000;
    c.memory.push_back(m);
}

// Without the AI nobody eats: the quiet test village is kept fed and well.
void keepAlive(World& w) {
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal()) continue;
        for (auto& [k, v] : c.needs) v = std::max(v, 0.7);
        c.body.health = std::max(c.body.health, 0.9);
    }
}

bool hasObs(const Character& c, const std::string& id, const char* source = "seen") {
    return std::any_of(c.memory.begin(), c.memory.end(),
                       [&](const MemoryEntry& m) { return m.type == ambientMemType(id) && m.source == source; });
}

} // namespace

TEST(lr_ambient_rules_load) {
    const AmbientRules& R = ambientRules(realContent());
    CHECK(R.types.size() >= 40);
    for (const auto& e : R.errors) std::printf("  %s\n", e.c_str());
    CHECK(R.errors.empty());
    for (const char* id : {"rain_spell", "drought", "first_snow", "roof_damaged", "stores_low", "crop_poor", "tired", "newborn"})
        CHECK(R.of(id) != nullptr);
    for (const auto& t : R.types) {
        CHECK(!t.when.empty());
        CHECK(t.heat > 0.0 && t.heat <= 1.0);
        CHECK(t.scope == "self" || t.scope == "family" || t.scope == "settlement");
    }
    CHECK(R.talks.count("plain") == 1 && R.talks.count("chat") == 1);
    CHECK(R.talks.count("rude") == 0); // no small talk in a quarrel
}

TEST(lr_ambient_every_type_has_text) {
    const AmbientRules& R = ambientRules(realContent());
    for (const auto& t : R.types)
        for (const char* lang : {"ru", "en"}) {
            CHECK(realLoc().has(lang, "ambient.what." + t.id));
            if (t.gossip) CHECK(realLoc().has(lang, "ambient.heard." + t.id));
            if (!t.moodlet.empty()) CHECK(realLoc().has(lang, "moodlet." + t.moodlet + ".name"));
        }
}

TEST(lr_ambient_sensors) {
    World w = quietWorld();
    auto p = strangers(w, 1);
    CHECK(!p.empty());
    if (p.empty()) return;
    const ContextFacts f = ambientSensors(w, *p[0]);
    for (const char* k : {"weather.temp", "weather.wet", "weather.wet_days", "weather.dry_days", "season.day", "self.fatigue",
                          "home.members", "rel.foe"})
        CHECK(f.has(k));
    CHECK(f.str.count("season") == 1);
    // the same sky over the whole village
    auto q = strangers(w, 2);
    if (q.size() >= 2) {
        const ContextFacts g = ambientSensors(w, *q[1]);
        CHECK(f.num.at("weather.temp") == g.num.at("weather.temp"));
    }
}

TEST(lr_ambient_notices_own_state) {
    World w = quietWorld();
    auto p = strangers(w, 1);
    CHECK(!p.empty());
    if (p.empty()) return;
    Character& a = *p[0];
    clearObs(a);
    a.body.fatigue = 0.95;
    a.needs["hunger"] = 0.1;
    const auto got = noticeAmbient(w, a);
    CHECK(std::find(got.begin(), got.end(), "tired") != got.end());
    CHECK(std::find(got.begin(), got.end(), "hungry") != got.end());
    CHECK(hasObs(a, "tired"));
    // the next day it still holds: refreshed, not written twice
    noticeAmbient(w, a);
    CHECK_EQ(std::count_if(a.memory.begin(), a.memory.end(), [](const MemoryEntry& m) { return m.type == "obs.tired"; }), 1L);
    CHECK(a.memory.size() <= 300);
}

TEST(lr_ambient_daily_over_a_year) {
    World w = quietWorld(11);
    std::map<std::string, int> seen;
    size_t worst = 0;
    for (int d = 0; d < kDaysPerYear; ++d) {
        w.run(kTicksPerDay);
        keepAlive(w);
        cropsDaily(w);
        ambientDaily(w);
        for (const auto& [id, c] : w.characters()) {
            size_t n = 0;
            for (const auto& m : c.memory)
                if (m.type.rfind("obs.", 0) == 0) {
                    ++n;
                    if (m.source == "seen" && m.goods.count("day0") && m.goods.at("day0") == w.day()) ++seen[m.type.substr(4)];
                }
            worst = std::max(worst, n);
        }
    }
    if (std::getenv("LR_DUMP_AMBIENT"))
        for (const auto& [k, n] : seen) std::printf("  %-20s %d\n", k.c_str(), n);
    CHECK(seen.size() >= 8);                      // a year brings many kinds of things to notice
    CHECK(seen.count("spring_came") + seen.count("summer_came") + seen.count("autumn_came") + seen.count("winter_came") >= 3);
    CHECK(worst <= ambientRules(realContent()).maxPerPerson);
}

TEST(lr_ambient_small_talk_and_reply) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    clearObs(a);
    clearObs(b);
    observed(w, a, "roof_damaged", 0.6);
    const double fam0 = b.relations[a.id].familiarity;
    const double trust0 = a.relations[b.id].trust;
    CHECK(smallTalk(w, a, b, "chat", 0));
    const auto said = linesOf(w, b);
    dump(said);
    CHECK(said.size() >= 2);
    if (said.size() < 2) return;
    CHECK_EQ(said[0].act, std::string("small_talk"));
    CHECK(said[0].rule.find("ambient.talk") == 0);
    CHECK_EQ(said[1].act, std::string("small_talk_reply"));
    CHECK_EQ(said[1].rule, std::string("ambient.reply.sympathy")); // his own trouble: the other feels for him
    for (const auto& s : said) CHECK(clean(s.text));
    for (const auto& s : linesOf(w, b, "en")) CHECK(clean(s.text));
    CHECK(b.relations[a.id].familiarity > fam0);
    CHECK(a.relations[b.id].trust > trust0); // told of a trouble and heard out
    CHECK(hasObs(b, "roof_damaged", "heard")); // word of it
    // not again with the same one, and not in a quarrel
    CHECK(!smallTalk(w, a, b, "chat", 0));
    CHECK(!smallTalk(w, a, b, "rude", 0));
}

TEST(lr_ambient_gossip_goes_on_and_not_back) {
    World w = quietWorld();
    auto p = strangers(w, 3);
    CHECK(p.size() >= 3);
    if (p.size() < 3) return;
    Character& a = *p[0];
    Character& b = *p[1];
    Character& c = *p[2];
    for (Character* x : {&a, &b, &c}) clearObs(*x);
    observed(w, a, "stores_low", 0.6);
    CHECK(smallTalk(w, a, b, "chat", 0));
    CHECK(hasObs(b, "stores_low", "heard"));
    // b does not tell a of a's own stores
    CHECK(observationsToTell(w, b, &a).empty());
    // b tells c: "у Мирона в закромах шаром покати"
    CHECK(smallTalk(w, b, c, "gossip", 0));
    const auto said = linesOf(w, c);
    dump(said);
    CHECK(said.size() >= 2);
    if (said.size() < 2) return;
    CHECK(said[0].rule.find("ambient.talk.heard") == 0);
    CHECK_EQ(said[1].rule, std::string("ambient.reply.heard"));
    for (const auto& s : said) CHECK(clean(s.text));
    CHECK(hasObs(c, "stores_low", "rumor"));
    // a personal one (tired) heard is not told on
    observed(w, a, "tired", 0.6);
    CHECK(smallTalk(w, a, c, "chat", 0));
    CHECK(!hasObs(c, "tired", "heard"));
}

TEST(lr_ambient_agree_and_echo) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    clearObs(a);
    clearObs(b);
    // both saw the rain: the other agrees
    observed(w, a, "rain_spell", 0.5);
    observed(w, b, "rain_spell", 0.5);
    const auto obs = observationsToTell(w, a, &b);
    CHECK(!obs.empty() && obs.front().shared);
    const double aff0 = b.relations[a.id].affinity;
    CHECK(smallTalk(w, a, b, "plain", 0));
    auto said = linesOf(w, b);
    dump(said);
    CHECK(said.size() >= 2 && said[1].act == "small_talk_agree");
    CHECK(b.relations[a.id].affinity > aff0);
    CHECK(observationsToTell(w, b, &a).empty()); // talked over now, both ways
    // one tells of his work, the other answers with his own work
    clearObs(a);
    clearObs(b);
    a.ai.trace.clear();
    b.ai.trace.clear();
    observed(w, a, "tired", 0.5);
    observed(w, b, "work_going_badly", 0.4);
    CHECK(smallTalk(w, a, b, "chat", 0));
    said = linesOf(w, b);
    dump(said);
    CHECK(said.size() >= 2 && said[1].act == "small_talk_echo");
    for (const auto& s : said) CHECK(clean(s.text));
}

TEST(lr_ambient_ask_life) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& asker = *p[0];
    Character& b = *p[1];
    clearObs(b);
    const auto topics = askTopics(w, asker, b);
    auto it = std::find_if(topics.begin(), topics.end(), [](const MenuTopic& t) { return t.act == "ask_life"; });
    CHECK(it != topics.end());
    if (it == topics.end()) return;
    CHECK(askAndAnswer(w, asker, b, *it) >= 1);
    auto said = linesOf(w, asker);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.act == "life_fine"; }));
    // with something on his mind he tells it, his own life before the weather
    observed(w, b, "fine_day", 0.3);
    observed(w, b, "newborn", 0.6);
    asker.ai.trace.clear();
    CHECK(askAndAnswer(w, asker, b, *it) >= 1);
    said = linesOf(w, asker);
    dump(said);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.act == "small_talk" && s.rule.find("ambient.") == 0; }));
    for (const auto& s : said) CHECK(clean(s.text));
}

// A chat with nothing else to tell turns to the world around (social_chain talkBeat).
TEST(lr_ambient_chat_brings_it_up) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, 7);
    installAi(w);
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    const EntityId A = a.id, B = b.id;
    for (Character* c : {&a, &b}) {
        c->ai.fsm = FsmState{};
        c->ai.goal = GoalInstance{};
        c->ai.plan = Plan{};
        for (auto& [k, v] : c->needs) v = 0.9;
        c->memory.clear();
    }
    a.relations[b.id].familiarity = b.relations[a.id].familiarity = 1.0;
    a.relations[b.id].affinity = b.relations[a.id].affinity = 0.8;
    observed(w, a, "crop_good", 0.4);
    observed(w, b, "kin_sick", 0.5);
    b.pos = {a.pos.x + 2.0, a.pos.y};
    std::string why;
    CHECK(beginSocial(w, a, b, *w.content().interaction("chat"), why));
    for (int i = 0; i < 400 && w.character(A)->ai.social.active(); ++i) w.step();
    const auto said = linesOf(w, *w.character(B));
    dump(said);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.act == "small_talk"; }));
    for (const auto& s : said) CHECK(clean(s.text));
}

// A very hot observation (the roof is coming down) goes before the news.
TEST(lr_ambient_hot_goes_first) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    clearObs(a);
    observed(w, a, "fine_day", 0.14);
    CHECK(!smallTalk(w, a, b, "chat", 0, true)); // a fine day is not hot
    observed(w, a, "stores_low", 0.6);
    CHECK(smallTalk(w, a, b, "chat", 0, true));
}

// LR_DUMP_AMBIENT_SKY=1: the sensors of one person day by day over a year.
TEST(lr_ambient_sky_dump) {
    if (!std::getenv("LR_DUMP_AMBIENT_SKY")) return;
    World w = quietWorld(11);
    auto p = strangers(w, 1);
    if (p.empty()) return;
    const EntityId A = p[0]->id;
    for (int d = 0; d < kDaysPerYear; ++d) {
        w.run(kTicksPerDay);
        keepAlive(w);
        const ContextFacts f = ambientSensors(w, *w.character(A));
        const auto got = noticeAmbient(w, *w.character(A));
        std::string gs;
        for (const auto& g : got) gs += g + " ";
        std::printf("  noticed: %s\n", gs.c_str());
        std::printf("day %2d %-6s sd=%g t=%5.1f ty=%5.1f wet=%g wd=%g dd=%g db=%g wind=%4.1f warmer=%5.1f food=%g wear=%g out=%g\n", w.day(),
                    f.str.at("season").c_str(), f.num.at("season.day"), f.num.at("weather.temp"), f.num.at("weather.temp_y"),
                    f.num.at("weather.wet"), f.num.at("weather.wet_days"), f.num.at("weather.dry_days"), f.num.at("weather.dry_before"),
                    f.num.at("weather.wind"), f.num.at("weather.warmer"), f.num.count("home.food_days") ? f.num.at("home.food_days") : -1.0,
                    f.num.count("home.wear") ? f.num.at("home.wear") : -1.0, f.num.count("field.outlook") ? f.num.at("field.outlook") : -1.0);
    }
}

// What one notices is what one mutters about (barks, presentation only).
TEST(lr_ambient_barks) {
    World w = quietWorld();
    auto p = strangers(w, 1);
    CHECK(!p.empty());
    if (p.empty()) return;
    Character& a = *p[0];
    clearObs(a);
    for (auto& [k, v] : a.needs) v = 0.9;
    observed(w, a, "roof_damaged", 0.6);
    int amb = 0;
    for (int i = 0; i < 40; ++i) {
        w.step();
        const SaidLine b = chooseBark(w, *w.character(a.id));
        if (b.rule == "bark.amb.roof_damaged") {
            ++amb;
            CHECK(clean(realLoc().text("ru", b.key)));
        }
    }
    CHECK(amb > 0);
}

// LR-262: an event with a pred (empty stores) is a fact of the registry; telling it is a
// retelling of its rumour, and the hearer's word of it keeps the fact.
TEST(lr_ambient_event_is_a_rumour) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    clearObs(a);
    clearObs(b);
    const Family* fam = w.familyOf(a);
    CHECK(fam && fam->storage != kNone);
    if (!fam || fam->storage == kNone) return;
    w.object(fam->storage)->stock.clear();
    const auto got = noticeAmbient(w, a);
    CHECK(std::find(got.begin(), got.end(), "stores_low") != got.end());
    EntityId fact = kNone;
    for (const auto& m : a.memory)
        if (m.type == "obs.stores_low") fact = m.fact;
    CHECK(fact != kNone);
    if (fact == kNone) return;
    const size_t nFacts = w.facts().size();
    noticeAmbient(w, a); // still holds: no second fact
    CHECK_EQ(w.facts().size(), nFacts);
    CHECK(smallTalk(w, a, b, "chat", 0));
    const RumorBook book = loadRumors(w);
    const Rumor* r = book.byFact(fact);
    CHECK(r != nullptr);
    bool heardKeepsFact = false;
    for (const auto& m : b.memory)
        if (m.type == "obs.stores_low" && m.source == "heard") heardKeepsFact = m.fact == fact;
    CHECK(heardKeepsFact);
}

// The player's person in small talk: an NPC brings something up and waits; the player answers
// from the topics (agree, feel for them, ask more, answer with his own, shrug), and tells his own.
TEST(lr_ambient_with_the_player) {
    World w = quietWorld();
    auto p = strangers(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& me = *p[0];
    Character& npc = *p[1];
    me.controller.kind = Controller::Kind::Player;
    clearObs(me);
    clearObs(npc);
    observed(w, npc, "stores_low", 0.6);
    observed(w, me, "full_house", 0.3); // home, as their stores: he can answer with it
    observed(w, me, "rain_spell", 0.4);
    CHECK(openSmallTalk(w, npc, me));
    auto said = linesOf(w, me);
    CHECK_EQ(said.size(), size_t(1)); // only his line: the player answers himself
    auto topics = ambientTopics(w, me, npc);
    auto has = [&](const char* act) {
        return std::find_if(topics.begin(), topics.end(), [&](const MenuTopic& t) { return t.act == act; }) != topics.end();
    };
    CHECK(has("amb_sympathy"));
    CHECK(has("amb_ask_more"));
    CHECK(has("amb_echo"));
    CHECK(has("amb_shrug"));
    CHECK(has("small_talk"));      // his own to tell
    CHECK(!has("amb_agree"));      // he did not see their stores
    CHECK(!has("amb_glad"));
    for (const auto& t : topics) {
        const std::string label = menuLabel(realLoc(), "ru", w, me, npc, t);
        CHECK(clean(label));
        CHECK(clean(menuLabel(realLoc(), "en", w, me, npc, t)));
        if (std::getenv("LR_DUMP_AMBIENT")) std::printf("  topic %s: %s\n", t.act.c_str(), label.c_str());
    }
    // ask more: they tell more; then the answers are gone (answered)
    auto ask = std::find_if(topics.begin(), topics.end(), [](const MenuTopic& t) { return t.act == "amb_ask_more"; });
    if (ask == topics.end()) return;
    const MenuTopic askMore = *ask;
    CHECK(sayAmbientTopic(w, me, npc, askMore) >= 2);
    said = linesOf(w, me);
    dump(said);
    CHECK(said.back().act == "small_talk_more");
    for (const auto& s : said) CHECK(clean(s.text));
    topics = ambientTopics(w, me, npc);
    CHECK(has("amb_sympathy")); // small_talk_more is still theirs to answer
    auto sym = std::find_if(topics.begin(), topics.end(), [](const MenuTopic& t) { return t.act == "amb_sympathy"; });
    const double trust0 = npc.relations[me.id].trust;
    CHECK(sayAmbientTopic(w, me, npc, *sym) >= 2);
    CHECK(npc.relations[me.id].trust > trust0);
    topics = ambientTopics(w, me, npc);
    CHECK(!has("amb_sympathy")); // answered
    // the player tells his own: they answer it themselves
    auto tell = std::find_if(topics.begin(), topics.end(), [](const MenuTopic& t) { return t.act == "small_talk"; });
    CHECK(tell != topics.end());
    if (tell == topics.end()) return;
    const size_t n0 = linesOf(w, me).size();
    CHECK(sayAmbientTopic(w, me, npc, *tell) >= 2);
    said = linesOf(w, me);
    dump(said);
    CHECK(said.size() >= n0 + 2);
    CHECK(said.back().speaker == npc.id);
}
