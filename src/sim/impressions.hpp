#pragma once
// LR-313: what one person knows of another - the observer's own picture, not the truth.
//
// Every person keeps impressions of the people they met (Character::impressions): for each
// aspect of the other (trait.<id>, skill.<id>, attr.<id>) a believed value and how sure they
// are of it, where it came from (a glance, watching work, a fight, a talk, hearsay) and who
// told it. The picture grows by chances that depend on the observer's eye (perception, insight,
// empathy, wisdom, their own hand at the craft watched) and may be wrong: a value read with an
// error, a trait seen where there is none, word passed on with its noise. More looks set it
// right over time. Kin and one's household are known whole; some traits show on sight
// (undead, the estates).
//
// Sources (content/ai/impressions.json, hot reload):
//   glance  - any act seen (witnesses of an act): the body, the look;
//   work    - an act with a skill seen: that skill and the hand's stats;
//   fight   - a fight fought or seen: the fighting skill, strength, agility, nerve, fighting traits;
//   talk    - a talk between the two: the character (any trait), mind and presence;
//   hearsay - in a talk the teller passes on something they believe of a third person;
//   seed    - people who have known each other for long (familiarity) without a record get a
//             past of looks once (the daily pass), so a village starts with knowing its own.
//
// The mind uses it: the factor kn:<aspect> (factors.cpp, conditions and Utility inputs) reads
// the actor's belief of the target; the dialogue facts listener.trait / listener.skill.* /
// listener.attr.* (dialogue_rules.cpp) are the speaker's belief; courtship interest weighs what
// one believes of the other (village_life.cpp); the live-dialogue context gives the model only
// what the speaker knows of the listener (client2d/llm2d.cpp); "Inspect" shows only what the
// player's person knows (client2d/culture2d.cpp).
//
// Deterministic (World::rng by observer and salt). Saved with the character ("impr").

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct InteractionDef;
struct ValidationReport;

struct ImpressionSource {
    std::string id;
    char code = 'g';
    std::string acuity = "eye";           // acuity id (ImpressionRules::acuity)
    double p = 0.5;                       // chance per roll at acuity 0.5
    double gain = 0.3;                    // how much one look weighs (x 0.5 + 0.5 acuity)
    double noise = 0.25;                  // error of a value read at acuity 0 (x (1 - acuity))
    int rolls = 1;
    double cooldownH = 4.0;               // hours before the same source between the same two counts again
    std::vector<std::string> aspects;     // attr.<id> | skill.<id> | $skill (the act's skills)
    std::vector<std::string> traits;      // traits that show this way; "*" = any
};

struct ImpressionRules {
    std::map<std::string, std::map<std::string, double>> acuity; // id -> {attr.<id> | skill.<id> | own: weight}
    double acuityFloor = 0.1;
    std::map<std::string, ImpressionSource> sources;
    // hearsay
    double hearP = 0.35, hearConfMult = 0.6, hearNoise = 0.12, hearMinConf = 0.3, hearCooldownH = 12.0, hearTrust = 0.5;
    double misread = 0.3;                  // a trait read wrong at acuity 0 (x (1 - acuity))
    double kinConf = 0.9;
    double confCap = 0.95;                 // nobody outside one's kin is known for certain
    std::vector<std::string> obvious;      // traits seen at once
    double minConf = 0.15;                 // below this a belief is not "known"
    double sureConf = 0.6;                 // from this a belief is sure (no "?")
    double attrPrior = 0.5;                // kn:attr.* of an unknown stat
    std::vector<double> levels = {0.2, 0.4, 0.6, 0.8}; // value bands of the words (5 words)
    std::vector<std::string> talkCategories = {"social", "family"};
    // seed: long acquaintance
    double seedMin = 0.2;                  // familiarity from which a past is seeded
    int seedLooks = 8;                     // looks at familiarity 1
    std::vector<std::string> seedSources = {"glance", "talk", "work"};
    // LR-321: a talk the player's person holds makes the two known to each other (familiarity
    // up to at least acqMin, then + acqStep a line) and each takes the other in (source "talk")
    double acqStep = 0.03, acqMin = 0.06;
    // forgetting
    int forgetGraceDays = 56;
    double forgetPerDay = 0.004;
    // caps
    int capPeople = 96, capAspects = 40;
    // courtship: interest += sum of weight x belief (attr.* centred on the prior)
    std::map<std::string, double> interest;
    static ImpressionRules fromJson(const Json& j);
};

const ImpressionRules& impressionRules(const Content& c);

// What `viewer` believes of `target`'s aspect.
struct Belief {
    bool known = false; // conf >= minConf (or exact)
    bool exact = false; // oneself, kin, an obvious trait: the truth
    double v = 0.0;     // the believed value (a trait: 0..1 that it is there)
    double conf = 0.0;
    char src = 0;       // g w f t h s k(kin) o(obvious) m(self)
    EntityId by = kNone;
};

// The truth of an aspect (attr: the stat's base, saved; skill: 0 when none; trait: 1/0).
double aspectTruth(const Character& c, const std::string& aspect);
// One's kin known whole: oneself, spouse, parents, children, siblings, the household.
bool knowsWhole(const Character& viewer, const Character& target);
Belief beliefOf(const Content& ct, const Character& viewer, const Character& target, const std::string& aspect);
// Traits the viewer believes the target has (belief >= 0.5 and known), with the belief.
std::vector<std::pair<std::string, Belief>> believedTraits(const Content& ct, const Character& viewer, const Character& target);
// Known skills / stats (attr.<id>) of the target in the viewer's eyes.
std::vector<std::pair<std::string, Belief>> believedOf(const Content& ct, const Character& viewer, const Character& target,
                                                       const std::string& prefix);
// The word band 0..4 of a value (rules levels).
int impressionLevel(const ImpressionRules& R, double v);

// How sharp the observer is for a source's acuity (0..1); `skills` are the act's, read as "own".
double impressionAcuity(const ImpressionRules& R, const std::string& acuity, const Character& obs,
                        const std::vector<std::string>& skills = {});
// One look of `src` at the target: rolls, picks aspects, reads them with noise, merges.
// `force` skips the cooldown (seeding). Returns the aspects touched.
int observePerson(World& w, Character& obs, const Character& target, const std::string& src,
                  const std::vector<std::string>& skills = {}, bool force = false);
// The teller passes on one belief of a third person to the listener. True when something passed.
bool passImpression(World& w, Character& teller, Character& listener);
// LR-322: `obs` learns the aspect of `target` straight (a deal seen, a sign, his own word):
// the truth merged with weight `gain` under the source code `src` (told by `by`).
void learnAspect(World& w, Character& obs, const Character& target, const std::string& aspect, double gain, char src,
                 EntityId by = kNone);
// The skills an act shows (its skill effects, its chance skill, its combat skills).
std::vector<std::string> actSkills(const InteractionDef& d);
// After an act (ai_eval.cpp): witnesses and the target learn of the doer and back.
void impressionsAfterAct(World& w, Character& doer, const InteractionDef& d, Character* targetChar, bool success,
                         const std::vector<EntityId>& witnesses);
// LR-321: a line said face to face (the player's talk window): both know each other a little more.
void acquaintByTalk(World& w, Character& a, Character& b);
// "Inspect" of the player's person: a look (glance, cooldown) and the long acquaintance's seed.
int impressionsLook(World& w, EntityId viewer, EntityId target);
// Seeds the past of a long acquaintance once (familiarity >= seedMin). Returns the looks taken.
int seedImpressions(World& w, Character& obs, const Character& target);
// The day's pass: seeds long acquaintances, slowly fades what was not renewed, keeps the caps.
void impressionsDaily(World& w);
// Courtship: what a believes of b, weighed by the rules' interest.
double believedInterest(const Content& ct, const Character& a, const Character& b);
// For tests: {people, aspects, wrong (beliefs off the truth by > 0.25 or false traits), by source}.
Json impressionsReport(const World& w, const Character& c);
void validateImpressions(const Content& c, ValidationReport& r);

} // namespace lr::sim
