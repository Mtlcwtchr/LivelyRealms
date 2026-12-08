#pragma once
// The world around as a root of talk (LR-259): weather, the season, the fields,
// the home and its stores, work, health, kin and neighbours are noticed every
// day as observations, without anybody doing anything. An observation is a
// MemoryEntry ("obs.<id>", source "seen", salience = how hot it is), so it is
// the first link of the chain observation -> memory -> line -> reaction; told
// to somebody who did not see it, it becomes his "heard" memory of it.
//
// content/ai/ambient.json:
//   - sensors are fixed (the C++ below): weather.* (today, yesterday, the run of
//     wet / dry days, the week's warmth), season.*, field.* (the household's
//     fields), home.* (stores, wear, children, a newborn), self.* (fatigue,
//     health, hunger, work), rel.* (spouse, worst foe, best friend);
//   - observation types are data: the criteria over the sensors (the syntax of
//     the dialogue rules, "weather.wet_days>=3"), daily (fresh while it holds)
//     or reactive (once, and not again for once_days), who notices it (work,
//     traits, age), how hot a topic it is, how fast it cools, its mood, whether
//     it is the person's own, the household's or the whole settlement's, a
//     moodlet it leaves, whether it is told on (gossip).
//   - small talk: when a talk has nothing better (no deed, news or moment), the
//     teller brings up the hottest observation the hearer was not told yet; a
//     very hot one (a roof down, the first snow) goes before the news. The hearer
//     answers it: agrees when he saw it too, answers with his own of the same
//     topic, or takes it in as heard. Relation deltas by "after".
//   - the player asks "how is life" (ask_life) and gets the answerer's own.
//
// Lines are rules (content/ai/dialogue_rules/ambient.json) over the facts
// ambient.* this module registers, loc keys say.ambient.* and the observation's
// clause ambient.what.<id> ({obs}, {obs_up}), ambient.heard.<id> ({obs_heard},
// with {whose}). Deterministic: chance is a hash of the person, type and day.

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "sim/dialogue_rules.hpp"
#include "sim/dialogue_say.hpp"

namespace lr::sim {

class World;
class Loc;
struct Character;
struct Content;
struct MemoryEntry;

struct AmbientType {
    std::string id;
    std::string topic = "weather";   // weather | season | field | home | work | health | kin | village
    std::string mood = "neutral";    // glad | sad | alarm | grumble | eerie | neutral
    std::string scope = "self";      // self | family | settlement: who else saw it the same day
    std::vector<Criterion> when;     // over the sensor facts
    bool reactive = false;           // once when it starts (then not for onceDays)
    int onceDays = 7;
    double heat = 0.3;               // how much worth bringing up, 0..1
    double halfLifeDays = 2.0;       // how fast it cools once it stops holding
    // intensity 0.5..1 by a sensor between from and to (a third day of rain is less than a sixth)
    std::string scaleKey;
    double scaleFrom = 0.0, scaleTo = 1.0;
    // who notices: chance = base x by work / traits / stage (1 when absent)
    double notice = 1.0;
    std::map<std::string, double> noticeWork, noticeTraits, noticeStage;
    // how much the person cares to talk of it (x weight)
    std::map<std::string, double> careWork, careTraits;
    std::string fact;                // LR-262: a pred: the event is written to World::facts (one per place and day), so it goes round as a rumour
    bool gossip = false;             // heard, it is told on ("у Мирона, говорят, амбар пуст")
    std::string moodlet;             // left on the one who notices (id, value, days)
    double moodletValue = 0.0, moodletDays = 1.0;
};

struct AmbientTalk {
    bool on = true;
    double hotFirst = 2.0;           // an observation at least this weight goes before news and moments
};

struct AmbientRules {
    int maxAgeDays = 6;              // an observation that stopped holding is forgotten after this
    size_t maxPerPerson = 12;
    double minWeight = 0.04;
    double sharedMult = 1.25;        // both saw it: easy to talk of
    double heardMult = 0.6;          // only heard of it
    double ownMult = 1.15;           // the teller's own or household's trouble
    double workMinSkill = 0.35;      // the work one is known for: occupation, else a skill above this
    double radiusM = 400.0;          // the settlement's people, those within this of its centre
    std::map<std::string, double> afterTold, afterShared, afterSympathy;
    std::map<std::string, AmbientTalk> talks;
    std::vector<AmbientType> types;
    std::vector<std::string> errors; // criteria that did not parse (the tests and validate read them)
    const AmbientType* of(const std::string& id) const;
    static AmbientRules fromJson(const Json& j);
};

// content/ai/ambient.json (cached per content dir; without it nobody notices anything).
const AmbientRules& ambientRules(const Content& c);

// The sensor facts of `c` today (weather.*, season.*, field.*, home.*, self.*, rel.*).
ContextFacts ambientSensors(const World& w, const Character& c);

// Once a day: everybody on the map notices what holds around him.
void ambientDaily(World& w);
// One person's noticing (the daily pass calls it; tests too). Returns the types noticed.
std::vector<std::string> noticeAmbient(World& w, Character& c);

struct Observation {
    const MemoryEntry* memory = nullptr;
    const AmbientType* type = nullptr;
    double weight = 0.0;   // heat x intensity x freshness x care (x shared / heard / own)
    bool shared = false;   // the hearer saw it too
    bool heard = false;    // the teller only heard of it
    std::string topic;     // said-memory topic: obs:<id>:<day>
};

std::string ambientMemType(const std::string& id); // "obs.<id>"
// What `c` could bring up with `other` (kNone: anybody), hottest first; ones told
// `other` already left out.
std::vector<Observation> observationsToTell(const World& w, const Character& c, const Character* other);
// A beat of small talk: the teller brings up an observation, the hearer answers.
// `hotOnly`: only one at least the talk's hot_first weight. False: nothing to say.
bool smallTalk(World& w, Character& teller, Character& hearer, const std::string& talk, int turn, bool hotOnly = false);
// `answerer` answers the player's ask_life (how are things). Returns the lines said.
int answerLife(World& w, Character& answerer, Character& asker);

// --- small talk with the player (the talk window) ---
// An NPC opens a talk he began with the player's person on the world around: only his line;
// the player answers from the topics below. False: nothing to bring up.
bool openSmallTalk(World& w, Character& npc, Character& player, const std::string& talk = "chat");
// What `me` (the player's person) can say on the world around to `them`: the answers to the
// small talk they just brought up (agree, feel for them, be glad, ask more, answer with his own,
// shrug it off), then his own observations to tell (act small_talk, args.ambient).
std::vector<MenuTopic> ambientTopics(const World& w, const Character& me, const Character& them, size_t maxTell = 3);
bool isAmbientTopic(const std::string& act);
// Says such a topic and lets `them` answer it. Returns the lines said.
int sayAmbientTopic(World& w, Character& me, Character& them, const MenuTopic& t);

// utteranceArgs(): {obs}, {obs_up}, {obs_heard}, {whose}, {days}.
void addAmbientArgs(const Loc& loc, const std::string& lang, const World& w, const Utterance& u, Json& args);
void installAmbientFacts();

// --- the dialogue corpus and line tests ---
bool ambientFactKey(const std::string& key);
void sampleAmbientFacts(const std::string& act, const DialogueRuleDef* target, ContextFacts& f);
void sampleAmbientArgs(const Loc& loc, const std::string& lang, Json& args);

} // namespace lr::sim
