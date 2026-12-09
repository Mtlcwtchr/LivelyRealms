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
