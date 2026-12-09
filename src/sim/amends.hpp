#pragma once
// Amends (LR-204, content/ai/amends.json).
//
// A wrong done to somebody (a deed memory about the doer, sim/consequences)
// can be made good: an apology is weighed by the one wronged - how they feel
// about the doer, their nature, how bad it was, whether the doer keeps saying
// sorry - and accepted or turned down aloud, with what is still owed; the loss
// is made good by a gift or a given thing worth it (coin or goods, to anyone
// of the wronged household). What is settled stops being brought up (recall
// weighs a settled deed down), the grudge and the mistrust ease, an open case
// of that household against the doer is closed as compensated.
//
// State is ordinary memory, so saves keep it: on the one wronged an "amends"
// entry per (doer, deed object) - confidence = how much of it the apology
// forgave (0..1), goods["coin"] = what was paid toward it; "amends_asked"
// entries count the apologies heard. Deterministic (World::rng).

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct InteractionDef;
struct MemoryEntry;

struct AmendsRules {
    // the act that is an apology (interaction id or its base id)
    std::vector<std::string> apologyActs = {"apologize"};
    // chance an apology is taken: base + rel axes x weights + traits - severity x weight - repeats
    double base = 0.55;
    std::map<std::string, double> rel = {{"affinity", 0.35}, {"trust", 0.2}, {"enmity", -0.5}};
    std::map<std::string, double> traits;
    double severity = 0.45;      // x the grievance's weight (0..~1.6)
    double repeatPenalty = 0.2;  // per apology heard in repeatDays
    double repeatDays = 2.0;
    double debtPenalty = 0.02;   // per coin still owed
    double minChance = 0.03, maxChance = 0.95;
    // what a taken apology forgives: all of a deed that cost the one wronged at most
    // smallDebt coins (or nothing - a witness, an insult), else forgiveShare of it
    int smallDebt = 2;
    double forgiveShare = 0.5;
    // a settled deed keeps (1 - dampen) of its weight in recall
    double dampen = 0.95;
    // coins owed for a deed: its goods' worth (the court's table) x mult, at least tagDebt
    double debtMult = 1.25;
    std::map<std::string, int> tagDebt;
    // relation of the one wronged toward the doer, per outcome (axis -> delta)
    std::map<std::string, std::map<std::string, double>> relShift;
    // a household's case against the doer is closed when the deed is paid for
    bool closeCase = true;
    // LR-263: conscience - a doer who knows his wrong goes to apologize himself (a queued act)
    std::vector<std::string> guiltPreds = {"theft", "poaching", "trespass"}; // misdeeds (facts) he did himself
    double conscienceMinWeight = 0.25; // the grievance must weigh this much
    double conscienceBase = 0.2;       // daily chance to go, before traits
    double conscienceWeight = 0.2;     // x the grievance weight
    std::map<std::string, double> conscienceTraits;
    double consciencePriority = 0.55;
    Tick conscienceTtl = 288;
    double conscienceCooldownDays = 4; // per pair
    static AmendsRules fromJson(const Json& j);
};

const AmendsRules& amendsRules(const Content& c);

// One wrong `doer` did that `self` holds against them.
struct Wrong {
    const MemoryEntry* memory = nullptr;
    EntityId object = kNone;
    double weight = 0.0;   // recall weight now (settled part taken off)
    bool mine = false;     // done to self or self's household (there is a loss to make good)
    std::string item;      // what it took (the first of its goods), "" when nothing
    int owed = 0;          // coins the loss is worth to make good (mine only)
    int paid = 0;
    double forgiven = 0.0;
    int left() const { return owed > paid ? owed - paid : 0; }
};

struct Grievance {
    std::vector<Wrong> wrongs;   // strongest first
    double weight = 0.0;         // the strongest wrong's weight
    int debt = 0;                // coins still owed, all wrongs
    bool any() const { return !wrongs.empty(); }
};

// What `self` holds against `doer` (empty when nothing).
Grievance grievanceOf(const World& w, const Character& self, EntityId doer);

// How settled a remembered deed is for its rememberer, 0..1 (recall dampens by it);
// `owed` = what the loss is worth to them (amendsOwed; 0 when not theirs).
double amendsSettled(const World& w, const Character& self, const MemoryEntry& deed, int owed);
int amendsOwed(const World& w, const MemoryEntry& deed, const std::vector<std::string>& tags);

// The chance `self` takes `doer`'s apology now (0 when there is nothing to forgive).
double apologyChance(const World& w, const Character& self, const Character& doer, const Grievance& g);

// Hooks: an act just done (applyEffects -> afterDeed): an apology is weighed, a
// thing given counts toward the loss. A gift by trade (trade.cpp carryOut).
void amendsAfterAct(World& w, Character& doer, const InteractionDef& d, Character* target, bool success);
// LR-274: the wronged one's answer to an apology (rolled for an NPC, the player's
// own for the player's person): taken forgives small wrongs whole, the rest partly.
void apologyAnswered(World& w, Character& wronged, Character& doer, bool take, double chance);
void amendsAfterGift(World& w, Character& giver, Character& taker, int value);
// LR-263: the daily pass: a doer with a conscience queues an apology to the one he wronged.
void amendsDaily(World& w);
// The daily chance that `doer` goes to apologize to `wronged` (0: no guilt, no grudge, or nothing to mend).
double conscienceChance(const World& w, const Character& doer, const Character& wronged);

} // namespace lr::sim
