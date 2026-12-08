#pragma once
// Rumours as objects of the world (LR-262, design "Диалоги и реакции как часть ИИ сима", stage 4).
//
// A rumour is word of one fact of the registry of truth (World::facts) going
// round: any fact, a misdeed or an event/observation (a flood, a first snow, a
// fallen roof), never a line of text. It has a route (who carried it, the short
// chronicle of retellings), a heat (how much people want to talk of it: it cools
// by days, a retelling warms it) and a reach per settlement. The truth stays in
// the fact; every version people hold keeps the fact id, so any rumour can be
// shown false, and a refuted one dies out.
//
// One rule, two executors (sim-unified-lod):
//  - on the map ("full" settlements) people pass it in real talk
//    (consequences.cpp passRumor); each retelling is logged here by short id,
//    with the meaning the listener got (a Prop or null = as told), no text;
//  - beyond the player's focus ("stat" settlements) it is counted: the share of a
//    settlement that has heard it grows logistically by heat, it crosses to other
//    settlements by distance, its certainty falls by hops. Nothing is written per
//    person until a person of such a settlement comes onto the map: then he gets
//    the memory, distorted by the same rumour noise (rumor_noise.hpp) for the hops
//    it took. A full settlement's reach is measured from its people's memories, and
//    word from stat neighbours reaches one of its people the same way.
// Text is born only when somebody says it aloud (the dialogue renders the
// memory's Prop); rumorVoiced() marks that retelling as voiced.
//
// Deterministic (World::rng by id and salt); state in World::moduleState("rumors")
// (saved, hashed). Parameters: content/ai/rumors.json (hot reload).

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/dialogue_gen.hpp"

namespace lr::sim {

class World;
struct Content;
struct Fact;

struct RumorRules {
    // heat at birth by the fact's pred ("" = default), and its half-life in days
    std::map<std::string, double> heat = {{"", 0.5}};
    std::map<std::string, double> halfLifeDays = {{"", 6.0}};
    double retellHeat = 0.15;     // a retelling adds this x (1 - heat)
    double heatMin = 0.05;        // below this, and quiet for quietDays, the rumour fades
    int quietDays = 14;
    double decay = 0.7;           // certainty kept per hop (as consequences.json rumor.decay)
    double confFloor = 0.25;      // nobody takes on word weaker than this
    // the counted spread
    double spreadDaily = 0.6;     // logistic growth of a settlement's share x heat
    double seedReach = 0.05;      // a settlement's first share when word comes in
    double crossDaily = 0.25;     // share passed to another settlement a day x sender's share x heat
    double crossKm = 15.0;        // ...halved every this many km
    double crossMinReach = 0.15;  // a settlement passes word on only from this share
    double refutedDecay = 0.6;    // a refuted rumour's share kept a day
    double clearDaily = 0.5;      // the refutation's own logistic growth where the rumour is
    int maxHops = 6;
    // materialising: a person of a stat settlement comes onto the map
    std::map<std::string, std::string> memoryType = {{"", "heard_rumor"}}; // pred -> memory type
    std::vector<std::string> deedPreds = {"theft", "trespass", "poaching", "banditry", "assault", "murder"};
    std::string deedMemory = "rumor_crime";
    // caps of the book
    int rumorCap = 256, logCap = 1024, carrierCap = 32, rolledCap = 256;
    static RumorRules fromJson(const Json& j);
    double heatOf(const std::string& pred) const;
    double halfLifeOf(const std::string& pred) const;
    std::string memoryOf(const std::string& pred) const;
};

const RumorRules& rumorRules(const Content& c);

struct RumorReach {
    double reach = 0.0;  // share of the settlement that has heard it, 0..1
    double clear = 0.0;  // share that has heard it was false (after a refutation)
    double conf = 0.0;   // how sure people there are of it
    int hops = 0;        // retellings it took to get there
    int since = 0;       // day it came
};

struct Rumor {
    EntityId id = kNone;
    EntityId fact = kNone;
    std::string pred;
    EntityId origin = kNone;          // the first to tell it
    Tick born = 0, lastTold = 0;
    int retellings = 0;
    double heat = 0.0;
    bool faded = false;
    Tick refuted = -1;                // when it was shown false (-1 = not)
    std::vector<EntityId> carriers;   // who passed it on, first first (capped)
    std::map<EntityId, RumorReach> reach; // settlement -> its share
    std::vector<EntityId> rolled;     // people already given (or not) the stat word on coming in
};

// One retelling, by short id: the chronicle of potential lines. kind: t (talk on
// the map), s (one settlement to another, counted), m (a person comes in from a
// counted settlement), w (word from a counted neighbour reaches a full settlement).
struct Retelling {
    std::uint64_t id = 0;
    EntityId rumor = kNone;
    char kind = 't';
    EntityId from = kNone, to = kNone; // people (t, m, w) or settlements (s; from of m/w)
    Tick tick = 0;
    double conf = 0.0;
    int hops = 0;
    Json prop;                         // the meaning the listener got when it differs from the teller's; null = as told
    std::vector<std::string> noise;    // rumour-noise operators that fired
    bool voiced = false;               // said aloud (text rendered) at least once
};

struct RumorBook {
    EntityId nextId = 1;
    std::uint64_t nextLog = 1;
    std::vector<Rumor> rumors;
    std::deque<Retelling> log;
    Rumor* byFact(EntityId fact);
    const Rumor* byFact(EntityId fact) const;
};

void to_json(Json& j, const RumorBook& b);
void from_json(const Json& j, RumorBook& b);
RumorBook loadRumors(const World& w);
void saveRumors(World& w, const RumorBook& b);

// The rumour of a fact; made on first word (heat from the pred). kNone when the fact is unknown.
EntityId rumorOfFact(World& w, EntityId fact, EntityId origin);
// The rumour's fact as the dialogue names a cause (LR-258 Utterance.cause): Ref{kind "prop", id = fact}.
Ref rumorRef(EntityId fact);
// The rumour a line's cause names (Ref kind "prop"), null when none.
const Rumor* rumorOfCause(const RumorBook& b, const Ref& cause);
// A retelling on the map (or any caller's: reactions, asks): logs it by short id, warms the
// rumour, adds the teller to its route. Returns the log id (0 when the fact is unknown).
std::uint64_t recordRetelling(World& w, EntityId fact, EntityId from, EntityId to, double conf, int hops,
                              const Json& prop = Json(), const std::vector<std::string>& noise = {});
// The text of the newest unvoiced retelling of `fact` to `listener` was rendered: marks it.
bool rumorVoiced(World& w, EntityId fact, EntityId listener);
// The fact was shown false to somebody (facts.cpp refute): the rumour starts to die out.
void rumorRefuted(World& w, EntityId fact);
// The day's pass: heat cools, reach grows and crosses, refuted word dies, people from
// counted settlements who are on the map now get the word, faded rumours leave the book.
void rumorsDaily(World& w);
// For tests and the balance harness: active / faded / refuted rumours, log size, voiced,
// mean reach of stat settlements, the hottest.
Json rumorBookReport(const World& w);

} // namespace lr::sim
