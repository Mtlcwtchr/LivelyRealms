#pragma once
// LR-319: teaching, apprentices and taking into the family (content/ai/apprentice.json).
//
// Apprenticeship is a bond between a master and a pupil (moduleState "apprentice",
// status pair master_apprentice, both saved). The master teaches what they know well
// (a skill at teach_min or better): a knowledge the pupil lacks first (knows:<id>, its
// knowledge.json learn_ticks of lessons, against self_ticks alone), then the skill up
// toward the master's. A lesson counts while the two are together (range_m) and with
// each learn act of the pupil at the master; the pupil's own practice near a teacher
// (the master, or an elder of the household who knows it better) goes faster. A minor
// pupil lives in the master's house; the pupil works for the master's household
// (hiredFamily). The bond ends at the term, when nothing is left to teach, or by either.
//
// Ways in, all both ways and the player a target like anyone: a youth asks a master
// (NPC by the master's weights; the player's person answers an ask "apprentice"), a
// master takes a pupil (the pupil's consent), the player's person asks or takes by
// command (the chance shown first, one roll a day per pair).
//
// Taking into the family: a child whose household has no living adult goes to kin, else
// to the settlement's shelter (the household keeping a shrine, else the most pious one:
// a monastery is one) as a ward. A childless couple adopts a ward; the shelter's keeper
// asks the player's household too. The player's person may take a ward or an orphan (the
// keeper's consent) or an adult (their own) into the house: the dynasty takes them in, so
// the player may lead them. The catalog act adopt (household_adopt) does the same.
//
// Deterministic (World rng / agentRng); no storyteller: only possibilities the sim uses.

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct InteractionDef;

struct ApprenticeRules {
    bool on = true;
    // teaching
    double teachMin = 0.35;        // the master's skill to teach it
    double graduateShare = 0.8;    // a skill is taught once the pupil has this share of the master's
    int pupilMinYears = 8, pupilMaxYears = 30; // NPC pupils (the player's person: any adult or youth)
    int maxPupils = 2;
    int termDays = 84;
    double rangeM = 40.0;          // together for a lesson
    Tick lessonEvery = 6;          // ticks between the counted lessons
    double knowledgeMult = 1.0;    // x the lesson ticks toward learn_ticks
    double skillPerLesson = 0.02;  // skill toward the master's: x (master - pupil)
    double startSkill = 0.1;       // a knowledge learned starts at this skill
    double practiceMult = 1.5;     // own practice near the master
    double householdMult = 1.2;    // own practice near an elder of the household who knows it better
    int livesInUnderYears = 14;    // a younger pupil lives in the master's house
    double learnActMult = 1.0;     // a learn act counts its duration x this toward the lesson
    // NPCs seeking (a day)
    double seekDaily = 0.08;
    int seekUntilKnows = 2;        // a youth who knows fewer trades than this looks for a master
    double pupilPriority = 0.45;   // the queued learn act of an NPC pupil
    // acceptance: base + relation axes (of the one who decides toward the other) + kin
    double acceptBase = 0.2;
    std::map<std::string, double> acceptRel = {{"affinity", 0.35}, {"respect", 0.2}, {"familiarity", 0.2}, {"trust", 0.15}};
    double acceptKin = 0.25;
    std::map<std::string, double> acceptPupilAttrs = {{"intellect", 0.15}, {"memory", 0.1}}; // the master weighs the pupil
    double acceptMasterSkill = 0.3; // the pupil weighs the master's best skill to teach
    double perPupil = 0.15;         // the master: less for each pupil held
    double minChance = 0.02, maxChance = 0.95;
    // relations on a bond's end (axis -> delta, both ways)
    std::map<std::string, double> doneRel = {{"respect", 0.15}, {"affinity", 0.1}};
    // taking into the family
    bool adoptOn = true;
    int childUnderYears = 14;      // an orphan: younger than this with no living adult at home
    std::vector<std::string> shelterObjects = {"shrine"};
    double shelterMinPiety = 0.3;  // no shrine: the most pious household at least this pious
    double adoptDaily = 0.05;      // a childless couple takes a ward
    double askPlayerDaily = 0.03;  // the keeper asks the player's household to take a ward
    bool renameChild = true;       // an adopted child takes the house's name
    double adoptAdultBase = 0.05;  // an adult joining another house: base + rel axes
    std::map<std::string, double> adoptAdultRel = {{"affinity", 0.45}, {"trust", 0.25}, {"respect", 0.15}};
    double keeperBase = 0.5;       // the keeper gives a ward: base + rel axes toward the taker
    std::map<std::string, double> keeperRel = {{"trust", 0.3}, {"affinity", 0.2}};
    double keeperFoodDays = 3.0;   // the taker should have this many days of food at home
    static ApprenticeRules fromJson(const Json& j);
};

const ApprenticeRules& apprenticeRules(const Content& c);

// The master of `pupil` (kNone = none) and the pupils of `master`.
EntityId masterOf(const World& w, EntityId pupil);
std::vector<EntityId> pupilsOf(const World& w, EntityId master);

// What `master` could teach `pupil` now, the next lesson first (knowledge ids).
std::vector<std::string> teachable(const World& w, const Character& master, const Character& pupil);

// The chance that `decider` agrees: as master to take `pupil` (asMaster), else as pupil to
// learn from `other`. 0 when it cannot be (full, nothing to teach, already bound...).
double apprenticeChance(const World& w, const Character& decider, const Character& other, bool asMaster);

// The bond starts / ends (reason: term | graduated | left | death). False when it cannot be.
bool startApprenticeship(World& w, Character& master, Character& pupil);
bool endApprenticeship(World& w, EntityId master, EntityId pupil, const std::string& reason);

// x on the own practice of `c` in `skill` (a teacher near): 1 = none.
double teacherPracticeMult(const World& w, const Character& c, const std::string& skill);

// Taking into the family. A child (orphan or ward) or an adult joins `taker`'s household
// and dynasty. The chance: a child = its keeper's consent (1 if none keeps it), an adult =
// their own. 0 when it cannot be.
bool isOrphan(const World& w, const Character& c);
bool isWard(const Character& c);
double adoptChance(const World& w, const Character& taker, const Character& who);
bool adoptInto(World& w, Character& taker, Character& who, const std::string& how);

// After an act (ai_eval): a learn act counts toward the pupil's lesson.
void apprenticeAfterAct(World& w, Character& actor, const InteractionDef& d, Character* targetChar, bool success);

// player_asks: the player's answer to an ask "apprentice" ({}) or "adopt" ({ward}).
bool apprenticeAskAnswered(World& w, Character& player, Character& from, const Json& ask, bool accept, std::string& why);

// What the player's person could do with `them` (the talk window): [{cmd, args, text, chance}].
Json bondOffers(const World& w, const Character& me, const Character& them);

// Every tick (by lessonEvery): lessons, the bonds' ends. A day: seekers, orphans, adoptions.
void apprenticeTick(World& w);
void apprenticeDaily(World& w);

// The loc keys the module says (none when the content has no apprentice.json).
std::vector<std::string> apprenticeLocKeys(const Content& c);
std::vector<std::string> checkApprentice(const Content& c);

// Commands (the player's person, {id, ...}):
//   apprentice_quote {other, as: pupil|master}  -> "ok:<chance>"
//   apprentice_ask   {master}   the player's person asks to learn: "ok" | "refused"
//   apprentice_take  {pupil}    the player's person takes a pupil: "ok" | "refused"
//   apprentice_end   {other}    either side ends the bond
//   adopt_quote      {who}      -> "ok:<chance>"
//   adopt            {who}      into the house: "ok" | "refused"
void installApprentice(World& w);

} // namespace lr::sim
