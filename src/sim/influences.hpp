#pragma once
// LR-269 stage 2: influence nodes - the one format in which actions, world events, BT
// leaves, traits and roles point at what they bring about (AI pipeline Utility -> HTN ->
// GOAP -> BT, design doc LR-257 "Конвейер и влияния").
//
//   an act / event / trait:  "influences": ["mod_hunter_leisure", "react_theft", ...]
//   a node:                  {"id": ..., "kind": "modifier" | "reaction" | "rumor" | "goal" |
//                             "dialogue" | <template kinds>, ..., "influences": [next ids]}
//
// Nodes are generic templates (a theft, a reaction to a death, worry for one's property),
// never concrete stories: the concrete case is put together at run time from who takes
// part and how they stand to each other (user, 08.12).
//
// One id space over content/ai/modifiers.json, content/ai/reactions.json (LR-261) and the
// template catalog content/ai/catalog/*.json (LR-270): any top-level array of objects
// with an "id" is read as nodes. Conditions and weights use the factor registry
// (factors.hpp). The old inline `eff` lists stay as the short form of simple influences.
//
// kind "modifier" is interpreted here: it bends the person's mind while active -
//   applies:    conditions (factors) that make it active for everyone they hold for;
//               a modifier reached from a trait's influences is active for that trait's
//               carriers (and its applies must hold too, when it has any)
//   goal_mult:  {goal: factor}      Utility score of the goal x factor
//   method_bias:{method: cost}      HTN cost of the method + cost
//   need_gain:  {need: {"acts": [...], "mult": m, "add": a}}  the act satisfies the need m times
//               as much, or by +a when it does not touch the need at all (hunting as leisure)
//   topics:     what it makes the person talk about (read by the talk layers)
// Other kinds are loaded, linked and validated here and run by their own layers.

#include <map>
#include <set>
#include <string>
#include <vector>

#include "sim/rules.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct Effect;
struct InteractionDef;
struct ValidationReport;

struct InfluenceNode {
    std::string id;
    std::string kind;
    std::string file; // where it came from (content-relative), for messages
    std::vector<Condition> applies;
    std::map<std::string, double> goalMult;
    std::map<std::string, double> methodBias;
    struct Gain {
        std::set<std::string> acts;
        double mult = 1.0; // the act's own need:+ effects x mult
        double add = 0.0;  // and +add to the need when the act has none of its own
    };
    std::map<std::string, Gain> needGain;
    std::vector<std::string> topics;
    std::vector<std::string> influences; // the next nodes
    Json raw;                            // the node as written (other layers read their fields)
};

struct InfluenceGraph {
    std::map<std::string, InfluenceNode> nodes;
    std::vector<std::string> errors; // load problems (duplicate ids, bad conditions)
    // modifiers that apply on their own (have `applies`), in id order
    std::vector<const InfluenceNode*> global;
    // trait id -> modifiers reached from it
    std::map<std::string, std::vector<const InfluenceNode*>> byTrait;

    const InfluenceNode* node(const std::string& id) const;
    // `from` and every node reachable from it over influences, each once, in breadth-first
    // order, at most maxDepth links deep: cycles cannot loop.
    std::vector<const InfluenceNode*> reach(const std::vector<std::string>& from, int maxDepth = 8) const;
};

// Reads the node files of a content/ai directory; `traitInfluences` (trait id -> its
// influences) links traits to the modifiers they carry.
InfluenceGraph loadInfluences(const std::string& dir, const std::map<std::string, std::vector<std::string>>& traitInfluences);

// The modifiers active for `c` now (traits' modifiers whose applies hold, then the global ones).
std::vector<const InfluenceNode*> activeModifiers(const World& w, const Character& c);
// Product of the goal_mult factors of `mods` for `goal` (1 = none).
double modGoalMult(const std::vector<const InfluenceNode*>& mods, const std::string& goal);
// Sum of the method_bias of the active modifiers for `method` (0 = none).
double modMethodBias(const World& w, const Character& c, const std::string& method);
// The act's effects with the actor's need gains scaled by need_gain of the active
// modifiers; false (and `out` untouched) when nothing changes.
bool scaleNeedGains(const World& w, const Character& c, const InteractionDef& d, const std::vector<Effect>& list,
                    std::vector<Effect>& out);

// Dangling ids (nodes, acts, traits), unknown goals/methods/needs/acts in modifiers,
// conditions on unknown factors.
void validateInfluences(const Content& c, ValidationReport& r);

} // namespace lr::sim
