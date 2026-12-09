#pragma once
// LR-283 (F7 of epic LR-275): taking things apart, "someone else's" and trophies.
//
// Salvage. A part comes off with what hangs on it (a grafted thing comes off whole, its
// own nesting restored); a layer comes off as a piece of its material (a hide cover as a
// sheet, a plating as plates, a wrapped cord as a cord, stuffing as loose); "all" takes
// the thing apart down to its own parts. Losses go by what held it: binders and glue are
// lost, paint and resin are lost, a layer keeps a share by its kind (salvage.json
// layers), counted pieces lose some instances, a part torn off a strong joint may chip.
// The mass that comes out never exceeds the mass that went in (no duplication).
//
// Someone else's. Every part keeps the owner of the thing it came from; a part that is
// reworked past recognition (salvage.json foreign: a convert/divide/join, or N reshapes)
// is the maker's own. Nothing is forbidden: the marks are for the people who see it.
//
// Trophies. A part or layer from a creature carries its origin (the creature) and a story
// (who took it, when, where, what it was: "by", "at", "kind", "piece", ...). Its weight =
// trophy part weight x creature weight x visibility; the sum is the metric "trophy"
// (intimidate, name mod). Cultures and faiths read it by data (regard: pride or taboo).
//
// Butchering: a carcass gives its creature's features (tusks, a skull) as pieces.
// Deterministic: rolls are a function of (seed, actor, tick, step).

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "sim/craft/assembly.hpp"

namespace lr::sim::craft {

struct SalvageInput {
    int part = 0;   // the part to take off with what hangs on it (0 = the root: only with layer or all)
    int layer = -1; // strip this layer of the part (index into its layers) instead
    bool all = false; // take the whole thing apart down to its own parts
};

struct SalvageResult {
    std::string reason, reasonArg; // "" = done; else a craft.parts.reason code
    Assembly rest;                 // what is left of the thing (empty when nothing is)
    std::vector<Assembly> freed;   // what came off, each a thing of its own
    std::vector<std::string> lost; // materials lost on the way (binder, paint)
    double massIn = 0.0, massOut = 0.0, q = 0.0;
    int time = 0;
    std::map<std::string, double> skillXp;
};

std::string checkSalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, std::string* arg = nullptr);
// The deterministic part at work quality q (no chips, mean count keep).
SalvageResult applySalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, double q);
// With the actor's skill and the rolls.
SalvageResult runSalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, const Actor& actor,
                         std::uint64_t seed, std::uint64_t tick, int stepNo);

// A one-part thing (a freed piece) back into a piece for the bench: keeps origin, story,
// flaws; the owner only while it is not reworked.
bool isBarePiece(const Assembly& a);
Piece pieceOfPart(const CraftData& d, const Part& p);

// --- someone else's ---------------------------------------------------------------
bool reworked(const CraftData& d, const Part& p);
struct ForeignMark {
    int part = 0;
    std::string owner;
};
// Parts whose owner is not `who` (and not empty) and that are still recognisable.
std::vector<ForeignMark> foreignMarks(const CraftData& d, const Assembly& a, const std::string& who);
// The maker takes the thing: parts with no owner become theirs (made from own stock).
void claimParts(Assembly& a, const std::string& owner);

// --- trophies -----------------------------------------------------------------------
struct TrophyMark {
    int part = 0;
    int layer = -1;           // >= 0: a layer of the part (a hide cover)
    std::string creature;     // origin
    std::string piece;        // trophy part id (tusk, fang, pelt, ...)
    double weight = 0.0;      // with count and visibility
    std::map<std::string, std::string> story;
};
std::vector<TrophyMark> trophyMarks(const CraftData& d, const Assembly& a);
double trophyScore(const CraftData& d, const Assembly& a); // the metric "trophy"
// How a person of this culture and faith reads the thing's trophies (sum of rules x weight).
double trophyRegard(const CraftData& d, const Assembly& a, const std::string& culture, const std::string& faith);

// --- butchering -----------------------------------------------------------------------
// The trophy pieces taken whole when a carcass of the creature is butchered (tusks, a
// skull): salvage.json creatures.<id>.features, with origin and story ("piece" set).
// The bulk (meat, hide, bone) is the butchering act's own effects; the sim passes the
// carcass's story on to them (craft_parts_sim: lots).
std::vector<Assembly> carcassFeatures(const CraftData& d, const std::string& creature,
                                      const std::map<std::string, std::string>& story, double q);
// The trophy part id an inventory item stands for ("" = not a trophy piece).
std::string trophyPieceOfItem(const CraftData& d, const std::string& item);

} // namespace lr::sim::craft
