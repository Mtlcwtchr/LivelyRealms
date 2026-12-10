#pragma once
// LR-338: ambitions that grow out of the person's character and what they do
// (content/ai/ambitions.json). No ladder to climb is set before anyone: the player is not
// pushed anywhere (a hermit or a beggar is a fine life), and neither is an NPC.
//
// An ambition is a secondary want that forms on its own, slowly, from two things:
//   - what the person does: a work skill they practise and are good at (mastery), a trade
//     role or a sign of trade at the house (wealth) - the kinds and their sources are data;
//   - the drive: the sum of the traits' weights (proud, arrogant, envious... push it up;
//     humble, ascetic, lazy pull it down). Below the drive's minimum nobody forms any: the
//     undemanding have no ambitions at all.
// While the source holds, a seed grows each day by the drive; at form_at the ambition is
// there (a memory the person may talk of, a brief moodlet). It aims at a stage of the
// kind's ladder (good at it - better than most of the settlement; the best of it), the
// next stage only for a drive strong enough. Reached: pride (a moodlet while held), the
// next stage if the drive allows. Overtaken by someone: hurt pride and a rival (relation).
// Long without progress: frustration. The source gone for long (one stopped smithing):
// the ambition fades.
//
// The mind reads it: the factor ambition:<any | kind | kind.subject> (strength 0..1), the
// modifier nodes of modifiers.json built on it, and for an NPC the goals of the work
// lean up (goal_mult mods, source "ambition"). The player's person forms them the same
// way but gets only the moods, memories and talk: no goal is pushed and nothing is shown
// as a task.
//
// The state lives in Character.deal["ambition"] (saved with the person):
//   {"seed": {"<kind>.<subject>": x}, "active": {"<kind>.<subject>": {...}}}
// Deterministic; no storyteller and no random events: only what the people do.

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct ValidationReport;

struct AmbitionStage {
    std::string id;
    double topShare = 0.0; // reached when at most this share of the peers is ahead (0 = the best)
    double minDrive = 0.0; // the drive needed to aim at this stage
};

struct AmbitionKind {
    std::string id;
    std::string from;                             // skill | trade
    std::vector<std::string> skills;              // from skill: the work skills that may be a calling
    std::vector<std::string> occupations;         // from trade: Character.occupation values
    std::string item = "coin";                    // from trade: what is counted
    double minSkill = 0.3;                        // from skill: the level to call it one's work
    int practiceDays = 10;                        // from skill: practised within these days
    std::map<std::string, double> traits;         // the kind's own trait weights on top of the drive
    std::map<std::string, std::string> works;     // LR-322 deal sign/fame work id -> skill (when present)
    std::map<std::string, std::vector<std::string>> goals; // subject -> goals that lean up (NPC only)
    std::vector<AmbitionStage> stages;
};

struct AmbitionRules {
    bool on = true;
    std::map<std::string, double> drive;  // trait -> weight
    double driveBase = 0.0;
    double driveMin = 0.2;               // below: no ambitions at all
    double seedPerDay = 0.15;            // x drive
    double seedDecay = 0.1;              // a day without the source
    double formAt = 1.0;
    int loseDays = 21;                   // the source gone this long: the ambition fades
    int stallDays = 14;                  // no progress this long: frustration
    double goalBoost = 0.25;             // goal_mult delta x strength (NPC)
    // moodlet ids and memory types
    std::string kindledMood = "ambition_kindled", achievedMood = "ambition_achieved",
                frustratedMood = "ambition_frustrated", overtakenMood = "ambition_overtaken";
    std::string formedMemory = "ambition_formed", reachedMemory = "ambition_reached",
                overtakenMemory = "ambition_overtaken", droppedMemory = "ambition_dropped";
    double moodHours = 30.0;             // a daily moodlet lasts this long (refreshed daily)
    std::map<std::string, double> rivalRel = {{"respect", 0.05}, {"enmity", 0.04}};
    std::map<std::string, double> enviousRel = {{"affinity", -0.06}};
    std::string enviousTrait = "envious";
    std::vector<AmbitionKind> kinds;
    static AmbitionRules fromJson(const Json& j);
    const AmbitionKind* kind(const std::string& id) const;
};

const AmbitionRules& ambitionRules(const Content& c);

struct Ambition {
    std::string id;      // <kind>.<subject>
    std::string kind, subject;
    std::string stage;   // the stage aimed at (or held, when reached)
    double strength = 0; // 0..1
    bool reached = false;
};

// The person's drive (traits; < driveMin: no ambitions).
double ambitionDrive(const Content& ct, const Character& c);
// The active ambitions, by id.
std::vector<Ambition> ambitionsOf(const Character& c);
// The factor ambition:<key>: "any" = the strongest, "<kind>" = of the kind, "<kind>.<subject>".
double ambitionValue(const Character& c, const std::string& key);
// The subjects the person's life gives a kind now (the work skills practised, the trade).
std::vector<std::string> ambitionSources(const World& w, const Character& c, const AmbitionKind& k);
// How many peers of the settlement are ahead of `c` in kind/subject, and how many peers.
std::pair<int, int> ambitionRank(const World& w, const Character& c, const AmbitionKind& k, const std::string& subject);

// A day: seeds grow or wither, ambitions form, progress, are reached, fade.
void ambitionsDaily(World& w);

std::vector<std::string> ambitionLocKeys(const Content& c);
void validateAmbitions(const Content& c, ValidationReport& r);

} // namespace lr::sim
