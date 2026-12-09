#pragma once
// LR-293: the village's past in talk. The back-story (src/sim/history, laid on the start by
// sim/ways) leaves the village its legends: the weightiest events of its own history - who
// founded it, the raids it lived through, the murders, the feuds, the plague, the demons that
// came out of the torn veil and who slew them. Nobody narrates them: the people of the village
// know them and bring them up in talk as they bring up their own moments (memory_talk) and the
// news, and the player may ask about the old days.
//
// Everything is data, content/ai/lore.json:
//   - pick: how the back-story's events become legends (max, per_kind_first, per_kind_max):
//     a legend of every kind first, then the weightiest, so a village is not remembered for
//     its raids alone;
//   - types: event type -> kind, mood, interest (0 or absent = not a legend); any_place = an
//     event of the whole world (a comet) is remembered without a place;
//   - talks: in which talk groups the old days come up (first_every: before the news on turn
//     n-1 of n; after: when there is nothing better; min_age: only the grown tell them);
//   - when: years ago -> bucket (lore.when.<bucket>).
// A legend is told a listener once while SaidMemory keeps it (topic "lore:<settlement>:<i>").
// Lines: content/ai/dialogue_rules/lore.json (acts tell_legend -> react_legend, ask_lore ->
// no_lore) over the facts lore.*; texts content/loc/<lang>/lore.json: lore.legend.<key>
// (the event's loc key without "hist.ev.", else its type), the persons, places and houses of
// the history spelled out by the back-story (ways state), the village itself lore.here.

#include <map>
#include <string>
#include <vector>

#include "sim/dialogue_rules.hpp"
#include "sim/dialogue_say.hpp"

namespace lr::sim {

class World;
class Loc;
struct Character;
struct Content;

struct LoreKind {
    std::string kind = "none";
    std::string mood = "neutral";
    double interest = 0.0;
    bool anyPlace = false;
};

struct LoreTalk {
    int firstEvery = 0;   // before the news on turns turn % n == n - 1 (0: never before)
    bool after = true;    // when there is nothing better
    int minAge = 0;       // the teller's age in years
};

struct LoreRules {
    size_t maxLegends = 12;
    size_t perKindFirst = 1;
    size_t perKindMax = 3;
    int minAge = 12;
    std::vector<std::pair<double, std::string>> when;   // up to years -> bucket
    std::string whenBeyond = "ancient";
    std::map<std::string, double> afterTold;
    std::map<std::string, LoreTalk> talks;
    std::map<std::string, LoreKind> types;
    std::map<std::string, std::string> terms;   // history term type -> loc key pattern with {id}
    // LR-295: a told legend is word of a fact (pred) of the registry of truth, a rumour (LR-262):
    // it goes round, crosses to other settlements; who heard one of another village keeps a
    // memory (type) and may tell it on, as heard (weight x heardMult, certainty x decay per hop).
    std::string rumorPred = "legend", heardMemory = "heard_legend";
    double heardMult = 0.6;
    const LoreKind* of(const std::string& type) const;
    static LoreRules fromJson(const Json& j);
};

const LoreRules& loreRules(const Content& c);

// The back-story's events of one settlement (`place`) -> the indices of those that become its
// legends, in the order of the events. `events` as history::HistResult::events.
std::vector<size_t> pickLegends(const LoreRules& r, const Json& events, const std::string& place);

struct Legend {
    EntityId settlement = kNone;
    size_t index = 0;
    const Json* data = nullptr;   // {y, type, key, args, sig}
    LoreKind kind;
    double weight = 0.0;
    std::string topic;            // lore:<settlement>:<index>
    bool heard = false;           // LR-295: of another village, heard (from a heard_legend memory)
    double conf = 1.0;            // how sure the teller is of it
    int hops = 0;                 // retellings it took to reach the teller
};

// LR-295: the fact of the registry of truth one legend is (made on first telling, kept in the
// ways state), and back: which legend a fact is. kNone / false when none.
EntityId legendFact(World& w, EntityId settlement, size_t index);
bool legendOfFact(const World& w, EntityId fact, EntityId& settlement, size_t& index);

// The legends of `c`'s village and the ones `c` heard of other villages (LR-295) that `c`
// could tell `other` (kNone: anybody), strongest first; ones already told `other` left out.
std::vector<Legend> legendsToTell(const World& w, const Character& c, const Character* other);
// Years since the legend's event (the back-story's years before the start + the game's years).
double legendYears(const World& w, const Json& legend);

// A beat of a talk: `teller` tells a legend, the hearer answers. False: none for this talk.
bool talkOverLore(World& w, Character& teller, Character& hearer, const std::string& talk, int turn);
bool loreFirst(const World& w, const std::string& talk, int turn);
// `answerer` answers the player's ask_lore. Returns the lines said.
int answerLore(World& w, Character& answerer, Character& asker);

// utteranceArgs(): {legend}, {legend_up}, {ago}, {ago_up}, {hero}.
void addLoreArgs(const Loc& loc, const std::string& lang, const World& w, const Utterance& u, Json& args);
void installLoreFacts();

bool loreFactKey(const std::string& key);
void sampleLoreFacts(const std::string& act, const DialogueRuleDef* target, ContextFacts& f);
void sampleLoreArgs(const Loc& loc, const std::string& lang, Json& args);

} // namespace lr::sim
