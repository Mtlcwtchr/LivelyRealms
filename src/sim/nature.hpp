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

#include <functional>
#include <set>
#include <map>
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
    std::map<std::string, int> stock; // LR-221: the stock it is claimed with (over the object's own)
};

struct NatureConfig {
    std::vector<NatureRule> rules;
    std::string grassObject = "grass_patch";
    double grassCellM = 2.0;
    // LR-201 ("npc"): each settlement keeps so many things of each nature type claimed within
    // radius_m of its centre (the nearest first), looked over every every_days; 0: off
    double npcRadiusM = 90.0;
    int npcPerType = 4;
    int npcEveryDays = 1;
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
// LR-201: and once a day each settlement's people come to know the land's nature round it
// (the nearest places of the source below claimed for them).
void natureTick(World& w);

// LR-201: where the land's pictures stand: the layer that places them for the client
// (client2d/nature_src: the same placement the window draws) answers for a circle.
struct NatureSpot {
    double x = 0, y = 0;
    std::string art;   // the picture's name, "grass" for a cell of the thick grass
};
using NatureSource = std::function<std::vector<NatureSpot>(const World& w, double x, double y, double r)>;
// One for the process (a game has one land's look); empty: the settlements claim nothing.
void setNatureSource(NatureSource src);
// The settlements' daily claim now (natureTick calls it on its day): the things claimed.
int natureClaimForSettlements(World& w);
void installNature(World& w);   // command nature_claim

} // namespace lr::sim
