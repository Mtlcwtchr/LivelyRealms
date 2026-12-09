// LR-293: the village's past in talk (sim/lore.hpp): the back-story's legends are picked a few of
// every kind (not raids alone), the people of the history come spelled out, the villagers tell
// them in talk and to the player who asks about the old days; every line reads clean.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/loc.hpp"
#include "sim/lore.hpp"
#include "sim/news.hpp"
#include "sim/rumors.hpp"
#include "sim/ways.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

const Loc& realLoc() {
    static const Loc l = Loc::load(kRoot + "/content/loc");
    return l;
}

World started(bool historic, std::uint64_t seed) {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    cfg["historic_orders"] = historic;
    cfg["history_years"] = 150;
    World w = makeTestWorld(content(), cfg, seed);
    const HistoryStart hs = applyHistoryStart(w, cfg);
    if (!hs.error.empty()) std::printf("  history: %s\n", hs.error.c_str());
    CHECK(hs.ran);
    installAi(w);
    return w;
}

const Json* legends(const World& w) {
    const Json* s = w.moduleState("ways");
    if (!s || !s->contains("settlements")) return nullptr;
    for (auto it = (*s)["settlements"].begin(); it != (*s)["settlements"].end(); ++it)
        if (it->contains("legends")) return &(*it)["legends"];
    return nullptr;
}

std::vector<Character*> adults(World& w, size_t n) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() == "child") continue;
        out.push_back(&c);
        if (out.size() >= n) break;
    }
    return out;
}

bool clean(const std::string& s) {
    return !s.empty() && s.find('[') == std::string::npos && s.find('{') == std::string::npos &&
           s.find(" ?") == std::string::npos;
}

struct Said {
    std::string act, rule, text;
};

std::vector<Said> linesOf(const World& w, const Character& c, const std::string& lang = "ru") {
    std::vector<Said> out;
    for (const auto& e : c.ai.trace)
        if (e.code == "say.line")
            out.push_back({e.params.value("act", std::string()), e.params.value("rule", std::string()),
                           lineText(realLoc(), lang, w, e.params)});
    return out;
}

void dump(const std::vector<Said>& v) {
    if (!std::getenv("LR_DUMP_LORE")) return;
    for (const auto& s : v) std::printf("  [%s %s] %s\n", s.act.c_str(), s.rule.c_str(), s.text.c_str());
}

Json ev(const std::string& type, double sig, const char* place = "s1") {
    return Json{{"type", type}, {"key", "hist.ev." + type}, {"sig", sig}, {"place", place}, {"args", Json::object()}};
}

} // namespace

TEST(lr_lore_rules_load) {
    const LoreRules& R = loreRules(content());
    CHECK(R.maxLegends >= 6);
    CHECK(R.of("founding") != nullptr);
    CHECK(R.of("raid") != nullptr);
    CHECK(R.of("fate_threat_slain") != nullptr);
    for (const char* t : {"polity_founded", "polity_conquered", "polity_revolt", "war_declared", "peace_made", "faith_reformed", "vice_condemned"})
        CHECK(R.of(t) != nullptr);   // LR-302: the states and the faiths of the back-story are legends too
    CHECK(R.of("birth") == nullptr);   // a birth is no legend
    CHECK(R.talks.count("story") == 1);
}

// a village that lived through twenty raids still remembers its founding, its murder, its hero
TEST(lr_lore_pick_is_not_raids_alone) {
    const LoreRules& R = loreRules(content());
    Json evs = Json::array();
    for (int i = 0; i < 20; ++i) evs.push_back(ev("raid", 0.85));
    evs.push_back(ev("founding", 0.9));
    evs.push_back(ev("murder", 0.9));
    evs.push_back(ev("fate_threat_slain", 0.95));
    evs.push_back(ev("famine", 0.8));
    evs.push_back(ev("raid", 0.99, "s2"));   // another village's
    Json comet = ev("fate_comet", 0.7);
    comet["place"] = nullptr;                 // the whole world's
    evs.push_back(comet);
    const auto picked = pickLegends(R, evs, "s1");
    std::map<std::string, int> n;
    for (size_t i : picked) ++n[evs[i]["type"].get<std::string>()];
    CHECK(picked.size() <= R.maxLegends);
    CHECK_EQ(n["founding"], 1);
    CHECK_EQ(n["murder"], 1);
    CHECK_EQ(n["fate_threat_slain"], 1);
    CHECK_EQ(n["famine"], 1);
    CHECK_EQ(n["fate_comet"], 1);
    CHECK(n["raid"] >= 1 && n["raid"] <= static_cast<int>(R.perKindMax));
    for (size_t i : picked) CHECK(evs[i]["place"].is_null() || evs[i]["place"] == "s1");
    CHECK(std::is_sorted(picked.begin(), picked.end()));
}

// the start from the back-story leaves legends of several kinds, their people spelled out
TEST(lr_lore_start_leaves_varied_legends) {
    for (bool historic : {true, false}) {
        const World w = started(historic, 11);
        const Json* ls = legends(w);
        CHECK(ls != nullptr);
        if (!ls) continue;
        CHECK(ls->size() >= 4);
        std::set<std::string> kinds;
        int raids = 0;
        for (const auto& l : *ls) {
            const LoreKind* k = loreRules(content()).of(l["type"].get<std::string>());
            CHECK(k != nullptr);
            if (k) kinds.insert(k->kind);
            raids += l["type"] == "raid";
            for (auto it = l["args"].begin(); it != l["args"].end(); ++it)
                if (it->is_object() && (it->contains("p") || it->contains("d") || it->contains("s"))) {
                    CHECK(it->contains("ru"));
                    CHECK(it->contains("en"));
                }
            CHECK(l["y"].get<int>() <= 0);
        }
        if (std::getenv("LR_DUMP_LORE"))
            for (const auto& l : *ls) std::printf("  %s %s\n", l["type"].get<std::string>().c_str(), l["args"].dump().c_str());
        CHECK(kinds.size() >= 3);
        CHECK(raids <= static_cast<int>(loreRules(content()).perKindMax));
    }
}

// a villager tells the old days, the other answers; the same legend is not told him twice
TEST(lr_lore_told_in_talk) {
    World w = started(false, 11);
    auto p = adults(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& a = *p[0];
    Character& b = *p[1];
    const auto before = legendsToTell(w, a, &b);
    CHECK(!before.empty());
    CHECK(talkOverLore(w, a, b, "story", 0));
    const auto said = linesOf(w, a);
    dump(said);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.act == "tell_legend"; }));
    for (const auto& s : said) CHECK(clean(s.text));
    for (const auto& s : linesOf(w, a, "en")) CHECK(clean(s.text));
    const auto heard = linesOf(w, b);
    CHECK(std::any_of(heard.begin(), heard.end(), [](const Said& s) { return s.act == "react_legend"; }));
    const auto after = legendsToTell(w, a, &b);
    CHECK_EQ(after.size() + 1, before.size());
    // a talk group with no old days in it (gossip) does not bring them up
    CHECK(!talkOverLore(w, a, b, "gossip", 0));
}

// every legend of a village reads clean in both languages
TEST(lr_lore_every_legend_reads) {
    for (std::uint64_t seed : {3u, 11u}) {
        World w = started(seed == 3, seed);
        auto p = adults(w, 2);
        if (p.size() < 2) continue;
        Character& a = *p[0];
        Character& b = *p[1];
        int n = 0;
        while (talkOverLore(w, a, b, "story", 0) && n < 20) ++n;
        CHECK(n >= 4);
        const auto said = linesOf(w, a);
        dump(said);
        for (const auto& s : said) {
            if (!clean(s.text)) std::printf("  unclean: %s\n", s.text.c_str());
            CHECK(clean(s.text));
        }
        for (const auto& s : linesOf(w, a, "en")) CHECK(clean(s.text));
    }
}

// the player asks about the old days
TEST(lr_lore_player_asks) {
    World w = started(true, 11);
    auto p = adults(w, 2);
    CHECK(p.size() >= 2);
    if (p.size() < 2) return;
    Character& me = *p[0];
    Character& a = *p[1];
    const auto asks = askTopics(w, me, a);
    const auto it = std::find_if(asks.begin(), asks.end(), [](const MenuTopic& t) { return t.act == "ask_lore"; });
    CHECK(it != asks.end());
    if (it == asks.end()) return;
    CHECK(clean(menuLabel(realLoc(), "ru", w, me, a, *it)));
    CHECK(clean(menuLabel(realLoc(), "en", w, me, a, *it)));
    CHECK(askAndAnswer(w, me, a, *it) >= 1);
    const auto said = linesOf(w, a);
    dump(said);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.act == "tell_legend"; }));
    for (const auto& s : said) CHECK(clean(s.text));
}

// LR-295: Russian names of the realm's places decline by the grammar's place_rules
TEST(lr_lore_place_names_decline) {
    const Loc& L = realLoc();
    auto f = [&](const char* nm, const char* cs) { return L.placeNoun("ru", nm).value(cs, std::string()); };
    CHECK_EQ(f("Эшфорд", "gen"), std::string("Эшфорда"));
    CHECK_EQ(f("Эшфорд", "acc"), std::string("Эшфорд")); // a place is not alive
    CHECK_EQ(f("Эшфорд", "pre"), std::string("Эшфорде"));
    CHECK_EQ(f("Ак-Орда", "gen"), std::string("Ак-Орды"));
    CHECK_EQ(f("Ак-Орда", "acc"), std::string("Ак-Орду"));
    CHECK_EQ(f("Аркадия", "pre"), std::string("Аркадии"));
    CHECK_EQ(f("Микены", "gen"), std::string("Микен"));
    CHECK_EQ(L.placeNoun("ru", "Микены").value("g", std::string()), std::string("pl"));
    CHECK_EQ(f("Берестье", "ins"), std::string("Берестьем"));
    CHECK_EQ(f("Белоозеро", "pre"), std::string("Белоозере"));
    CHECK_EQ(f("Ликей", "gen"), std::string("Ликея"));
    CHECK_EQ(f("Бру-на-Бойне", "gen"), std::string("Бру-на-Бойне")); // foreign, does not decline
    CHECK_EQ(f("Курган Синдри", "gen"), std::string("Курган Синдри")); // with a space: forms in data
    CHECK_EQ(L.placeNoun("en", "Ashford").value("gen", std::string()), std::string("Ashford"));
    CHECK_EQ(formatLoc("люди {p:gen}", Json{{"p", L.placeNoun("ru", "Эмберпик")}}, "ru"), std::string("люди Эмберпика"));
}

// LR-295: a told legend is a rumour (LR-262); one of another village who heard it tells it on
// at home as hearsay, naming the village
TEST(lr_lore_legend_goes_round) {
    World w = started(true, 11);
    auto p = adults(w, 3);
    CHECK(p.size() >= 3);
    if (p.size() < 3) return;
    Character& a = *p[0];
    Character& b = *p[1];
    Character& c = *p[2];
    const EntityId home = a.status.settlement;
    EntityId other = kNone;
    const Json* ws = static_cast<const World&>(w).moduleState("ways");
    for (const auto& [id, s] : w.settlements())
        if (id != home && !(ws && ws->contains("settlements") && (*ws)["settlements"].contains(std::to_string(id)))) {
            other = id;
            break;
        }
    if (other == kNone) other = home + 100000; // a village off the test map: no legends of its own
    b.status.settlement = other; // a guest of another village
    c.status.settlement = other;
    const auto ls = legendsToTell(w, a, &b);
    CHECK(!ls.empty());
    if (ls.empty()) return;
    CHECK(talkOverLore(w, a, b, "story", 0));
    const EntityId fact = legendFact(w, ls.front().settlement, ls.front().index);
    CHECK(fact != kNone);
    EntityId sid = kNone;
    size_t idx = 99;
    CHECK(legendOfFact(w, fact, sid, idx));
    CHECK_EQ(sid, ls.front().settlement);
    CHECK_EQ(idx, ls.front().index);
    const RumorBook book = loadRumors(w);
    const Rumor* r = book.byFact(fact);
    CHECK(r != nullptr);
    if (r) CHECK_EQ(r->pred, std::string("legend"));
    // b keeps it, and tells c of his own village as heard elsewhere
    const auto heard = legendsToTell(w, b, &c);
    CHECK(std::any_of(heard.begin(), heard.end(), [](const Legend& g) { return g.heard; }));
    CHECK(talkOverLore(w, b, c, "story", 0));
    const auto said = linesOf(w, b);
    dump(said);
    CHECK(std::any_of(said.begin(), said.end(), [](const Said& s) { return s.rule == "lore.tell.heard"; }));
    for (const auto& s : said) CHECK(clean(s.text));
    for (const auto& s : linesOf(w, b, "en")) CHECK(clean(s.text));
    // the retelling went into the rumour's chronicle, one hop more
    const RumorBook book2 = loadRumors(w);
    const Rumor* r2 = book2.byFact(fact);
    CHECK(r2 && r2->retellings >= 2);
    // nobody tells a village its own legend as hearsay
    const auto toHome = legendsToTell(w, b, &a);
    CHECK(std::none_of(toHome.begin(), toHome.end(), [](const Legend& g) { return g.heard; }));
}
