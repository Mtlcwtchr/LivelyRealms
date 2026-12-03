#pragma once
// LR-188 (LR-177 Dynasty): who keeps the hearth when the head of a house dies. The law of
// succession is the culture's (content/culture/government/<id>.json "succession"): the order
// in which kin are looked at (named, children, spouse, siblings, kin), who of the children may
// inherit (equal | sons), whether a minor may (then a regent rules until `majority`) and who
// the regent is. Every living kin is a candidate with a standing: "law" (the one heir the law
// names), "council" (allowed, but the kin council must agree) or "custom" (the custom does not
// know them: taking them goes against it). The kin council is the grown kin of the house; each
// leans by how they regard the candidate.
//
// heirOf (captivity.hpp) takes the "law" candidate; a world without the data keeps the old
// order (named, eldest grown child, spouse, eldest grown kin, any kin).
// Commands: succession_take {id: the candidate, from: the dead} - the player's house goes on
// with another candidate (council: if it agrees; custom: the kin take it ill);
// succession_name {id: the head, heir} - the head names an heir (memory heir_named).

#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

struct Character;
class World;

struct SuccessionLaw {
    std::string id = "default";   // the government file's id ("" / default: none)
    std::vector<std::string> order{"named", "children", "spouse", "siblings", "kin"};
    std::string children = "equal";   // equal | sons
    bool minors = false;              // a child may inherit (with a regent)
    int majority = 16;                // the regent rules until the heir is this old
    std::vector<std::string> regent{"mother", "widow", "uncle", "eldest_kin"};
    double councilPass = 0.5;         // the share of the council's lean that carries it
    int councilSize = 7;
};

struct CouncilVote {
    EntityId who = kNone;
    double lean = 0;   // -1..1
};

struct HeirCandidate {
    EntityId id = kNone;
    std::string kin;        // named | child | spouse | sibling | kin
    std::string standing;   // law | council | custom
    std::string why;        // custom: the custom's reason key (gov.succ.why.*)
    EntityId regent = kNone;
    int regentYears = 0;
    double support = 0;     // the council's lean, 0..1
    std::vector<CouncilVote> votes;
};

// The law of the dead person's settlement's culture (`force`: a government file id, shots/tests).
SuccessionLaw successionLaw(const World& w, const Character& dead, const std::string& force = "");
// Every living kin who could keep the hearth, the law's heir first (at most one "law").
// `players`: also those a player leads (the death screen: the one the house already went to).
std::vector<HeirCandidate> successionCandidates(const World& w, const Character& dead, const std::string& force = "", bool players = false);

void installSuccession(World& w);

} // namespace lr::sim
