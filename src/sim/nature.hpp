#pragma once
// LR-200: living nature. The client draws the land's trees, shrubs, stones and
// grass by rules of its own (nature_art.json: scatter, forests, clusters, the
// thick grass) — far too many to keep as objects. Each of them becomes a sim
// object the moment someone turns to it (command nature_claim {x, y, art}): the
// object stands where the picture stands, its type from content/world/nature.json
// by the picture's name, so the acts of that type (fell, break, pull, mow) work
// on it like on any other. When the stock that makes it what it is runs out
// (rule "spent": the logs of a tree, the stone of a boulder) it leaves the world
// for good, perhaps leaving a stump behind ("leaves"); the client stops drawing
// the picture there. State: World::moduleState("nature") — claimed places and
// the places gone, by centimetres, so the same tree is the same for every
// player and after a load.

#include <set>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;

struct NatureRule {
    std::vector<std::string> match;   // substrings of the picture's name
    std::string object;               // the object type; empty with none
    bool none = false;                // not to be touched (idols, barrows, cliffs)
    std::vector<std::string> spent;   // the stock that, run out, takes it out of the world
    std::string leaves;               // the picture left where it stood ("stump")
};

struct NatureConfig {
    std::vector<NatureRule> rules;
    std::string grassObject = "grass_patch";
    double grassCellM = 2.0;
    std::vector<std::string> warnings;
    // The rule of a picture (the grass layer: "grass"); null: no rule or none.
    const NatureRule* ruleOf(const std::string& art) const;
};

NatureConfig parseNatureConfig(const Json& j);
// content/world/nature.json of the world's content (cached per content).
const NatureConfig& natureConfig(const World& w);

// The place's key: whole centimetres "x:y".
std::string natureKey(double x, double y);

struct NatureGone {
    double x = 0, y = 0;
    std::string left;   // the picture left there ("stump"), empty: nothing
};

// The object for the picture `art` at (x, y): the one claimed before, or a new
// one. kNone with `why` set when there is none to have (no rule, none, gone).
EntityId natureClaim(World& w, double x, double y, const std::string& art, std::string* why = nullptr);
// The places gone in [x0, x1) x [y0, y1).
std::vector<NatureGone> natureGoneIn(const World& w, double x0, double y0, double x1, double y1);
// The objects claimed from pictures (the client draws the picture, not the thing).
std::set<EntityId> natureClaimedIds(const World& w);
// Every few ticks: claimed things whose spent stock ran out leave the world.
void natureTick(World& w);
void installNature(World& w);   // command nature_claim

} // namespace lr::sim
