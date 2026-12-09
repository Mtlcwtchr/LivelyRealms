#pragma once
// LR-289: fateful events of the world, built from parts (no storyteller).
//
// A world story (a demon invasion, an ancient evil waking, a great quake, a long winter,
// a plague, the restless dead, the wrath of the Powers, an omen and its prophet, a horde
// from beyond the edge) is never a script. It is what the parts below make of a world:
//  - pressures: numbers of the world, of a settlement or of an anchor (a sealed place)
//    that grow from what happens (deaths, famine, raids, impiety, sacrilege, crowding,
//    rites of a cult, plain chance) and fade by themselves;
//  - phenomena: when a pressure stands over its threshold, a chance a year that it breaks
//    out; a phenomenon has effects (deaths, lost stores, ruined houses, flight, piety,
//    a lean harvest for years, the drift of customs), may raise a threat and may need a
//    faction (a cult) at the place;
//  - threats: things of the world with a strength and a will of their own: a host that
//    roams and raids, a lair that blights its land, a contagion that spreads between
//    settlements; they grow, feed on the dead, wane, and fall to defenders or heroes;
//  - factions: people with a goal: a cult (forms where dread and impiety are, recruits,
//    performs rites that raise a pressure - toward a summoning or the breaking of a
//    seal - and may be exposed and punished), an order (forms where a threat is near,
//    led by the brave, hunts the threat).
// So "cultists call up demons" is a cult whose rites raise the pressure of its place
// until the phenomenon that needs a cult breaks out; "demons invade" is the same host
// raised by the world's own thinning veil; a plague is a contagion born of crowding and
// hunger. All numbers and names are data (content/ai/fate.json, hot reload); texts are
// loc keys (content/loc/*/fate.json).
//
// One core, two hosts (sim-unified-lod): the history (src/sim/history, a step a year)
// and the realm of the game (src/sim/realm.cpp, a step a week). The host describes its
// settlements in a View, the core steps its State and answers with effects for the host
// to apply and chronicle entries for the host to record. Deterministic: every chance is
// a hash of (seed, time, tags).

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::sim::fate {

using J = nlohmann::json;

// ------------------------------------------------------------------ rules (data)

struct Source {
    std::string input;   // deaths_frac famine raided piety_low crowd dread cult sacrilege noise const threat_near omen
    double w = 0.0;
};
struct PressureDef {
    std::string id, scope = "world";   // world | site | anchor
    std::string anchor;                // scope anchor: the anchor kind it lives on
    double base = 0.0, decay = 0.0, max = 2.0;
    double start0 = 0.0, start1 = 0.0;   // a world pressure starts somewhere in start: [a, b]
    std::vector<Source> src;
};
struct AnchorDef {
    std::string id;
    int nmin = 0, nmax = 1;
    double radiusKm = 3.0;     // the settlements within it feed its inputs
    double start = 0.0;        // the pressure it starts with
};
struct EffectDef {
    std::string kind;          // deaths food ruin flee piety harvest drift prophet ally
    std::string target = "at"; // at | all | radius
    double v = 0.0, v2 = 0.0;  // v: the amount (v..v2 when v2 > v)
    double years = 0.0, radiusKm = 0.0;
    std::string cause;
    J drift;                   // kind drift: the drift block {values, traditions, piety, orders}
};
struct PhenDef {
    std::string id, pressure, where = "weighted:dread";   // world: weighted:<input> | random | edge | max:<input>
    double at = 1.0, chance = 0.3, chanceK = 0.5, reset = 1.0, cooldown = 0.0;
    double mult = 1.0;         // LR-296: x the chance (a world option, "mult" in fate.json)
    std::string needFaction;   // the faction kind that must be at the place (a cult)
    std::string spawn;         // a threat to raise
    double sig = 0.6;
    bool legend = false, known = true;
    std::string mem;           // the memory kind the people there keep
    std::vector<EffectDef> eff;
    std::vector<std::string> influences, settings;
    double omenYears = 0.0;    // years the world is under an omen (feeds the input omen)
};
struct ThreatDef {
    std::string id, move = "roam";   // roam | lair | spread
    double s0 = 5.0, s1 = 8.0, growth = 0.0, decay = 0.1, feed = 0.0;
    double speedKm = 5.0, rangeKm = 3.0, attack = 0.6, lethality = 0.1, food = 0.0, ruin = 0.0, flee = 0.0;
    double endAt = 1.0, unholy = 0.0, spread = 0.0, blight = 1.0, loss = 0.5, spare = 0.0;
    double sig = 0.7, sigEnd = 0.8;
    J drift, driftEnd;
    std::vector<std::string> influences, settings;
};
struct FactionDef {
    std::string id, kind;            // cult | order
    double form = 0.0, recruit = 0.2, maxFrac = 0.3, rite = 0.05, exposure = 0.0;
    double fight = 1.0, engage = 0.8, formRangeKm = 6.0, preferAnchor = 0.6, idleYears = 6.0;
    int minAdults = 4;
    std::map<std::string, double> leader;   // trait -> weight for its leader
    std::string ritePressure, anchorPressure;
    double sig = 0.5;
    J drift;
    std::vector<std::string> settings;
};
struct Rules {
    bool loaded = false, enabled = true;
    double intensity = 1.0;   // a world setting: the chances of phenomena x this
    double crowdRef = 60.0, defence = 0.25, dreadThreatKm = 6.0;
    double realmCrowdRef = 250.0;   // crowd_ref of the realm of the game (its settlements are towns)
    std::vector<PressureDef> pressures;
    std::vector<AnchorDef> anchors;
    std::vector<PhenDef> phenomena;
    std::map<std::string, ThreatDef> threats;
    std::map<std::string, FactionDef> factions;
    std::vector<std::string> errors;
};
Rules parseRules(const J& j);

// ------------------------------------------------------------------ the host's view

struct Person {
    std::string id;
    std::vector<std::string> traits;
    bool adult = true;
};
struct Site {
    std::string id;
    double x = 0.0, y = 0.0;   // km
    int pop = 0, adults = 0;
    int deaths = 0;            // since the last step
    double famine = 0.0;       // 0..1
    int raided = 0, sacrilege = 0;
    double piety = 0.5;        // 0..1
    std::vector<Person> people;   // sorted by id; the core picks leaders and victims from them
};
struct View {
    std::uint64_t seed = 0;
    double now = 0.0, dt = 1.0;   // years
    std::string setting;          // "" any
    double crowdRef = 0.0;        // people per settlement that count as crowded (0: the rules' crowd_ref)
    std::vector<Site> sites;      // sorted by id
};

// ------------------------------------------------------------------ the state (saved)

struct Anchor { std::string id, kind; double x = 0, y = 0, p = 0; bool broken = false; };
struct Threat {
    std::string id, kind, from;      // from: the cult (faction id) that raised it, if any
    double s = 0, x = 0, y = 0, born = 0;
    std::map<std::string, double> at;   // spread: intensity per settlement
    std::set<std::string> struck;       // settlements it has fallen on (the first time is news)
    std::string home;                   // lair/summoning place
};
struct Faction {
    std::string id, kind, site, leader, target;   // target: "" (its site's rite) | an anchor id | a threat id
    double members = 0, since = 0, idle = 0;
    std::vector<std::string> core;   // known members (people ids), the leader first
};
struct Mod { std::string site; double mult = 1.0, until = 0.0; };   // site "*" = all
struct State {
    bool inited = false;
    int counter = 0;
    std::map<std::string, double> world;                          // world pressures
    std::map<std::string, std::map<std::string, double>> site;    // site -> pressure -> value
    std::vector<Anchor> anchors;
    std::vector<Threat> threats;
    std::vector<Faction> factions;
    std::vector<Mod> mods;
    std::map<std::string, double> last;   // phenomenon -> when it last broke out
    double omenUntil = 0.0;
};
J toJson(const State& s);
State fromJson(const J& j);

// ------------------------------------------------------------------ the answer

struct Effect {
    std::string kind;    // deaths food ruin flee piety drift kill exile ally
    std::string site, site2, person, cause;
    double v = 0.0;
    J drift;
};
struct Chron {
    std::string type;    // fate_<...>: the loc key is <host prefix>.<type>
    std::string site;    // where ("" none)
    J args = J::object();    // a b: people; place place2: settlements; threat: kind; how/n: words, numbers
    std::vector<std::pair<std::string, std::string>> who;
    double sig = 0.5;
    bool legend = false, known = true;
    std::string mem;
    std::vector<std::string> influences;
};
struct Out {
    std::vector<Effect> eff;
    std::vector<Chron> chron;
};

// One step of dt years. Lays out the anchors the first time.
Out step(const Rules& r, State& s, const View& v);

// The harvest of a settlement this year (the lean years after a phenomenon, a lair's blight).
double harvestMult(const Rules& r, const State& s, const std::string& site, double x, double y, double now);

// The names of every chronicle type the rules can write (for loc checks).
std::vector<std::string> chronTypes(const Rules& r);

} // namespace lr::sim::fate
