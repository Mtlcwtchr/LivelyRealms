#pragma once
// LR-269 stage 3: the fourth layer of the mind as a behaviour tree (Utility -> HTN ->
// GOAP -> BT). A GOAP leaf (a goto, a catalog act) is carried out by a tree from
// content/ai/bt.json: a sequence of leaf behaviours, each with optional guard
// conditions (factors.hpp) - "walk there", "do the act for its duration", "apply the
// act's effects", "set off its influences", "play a clip". The FSM state (fsm.json)
// stays as the body's state the tree's leaves put it in (what the client draws, what an
// interrupt may break); the order of the steps is data now, not code.
//
//   bt.json: {"trees": {"<id>": {"seq": ["move"] | [{"leaf": "anim:bow", "if": ["age:elder"]}, ...]}},
//             "goto": "<tree>", "act": "<tree>", "by_fsm": {"Eat": "<tree>"}}
//   an act may name its own tree: interactions.json "bt": "<tree>".
//
// Leaves (a leaf returns Running, Success or Failure; a sequence runs its steps in one
// tick until one is Running, and fails at the first Failure):
//   move        walk to the goto's target (follows a moving one)            [Move]
//   perform     the act for its duration (continuous acts apply their effects every tick)
//   effects     the act's effects (or on_fail after a miss), trade, craft, conversation
//   influences  the act's influence nodes (influences.hpp) to their kind's handler
//   anim:<clip> the clip the client plays for the rest of the act
//   duty:<name> in place of perform: a standing duty until released (duty:firefight)
// A step whose `if` does not hold is skipped.

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "sim/rules.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct InteractionDef;
struct InfluenceNode;
struct ValidationReport;
struct WorldObject;

enum class BtStatus { Running, Success, Failure };

struct BtStep {
    std::string leaf; // move | perform | effects | influences | anim:<clip>
    std::vector<Condition> when;
};

struct BtTree {
    std::string id;
    std::vector<BtStep> seq;
};

struct BtBook {
    std::map<std::string, BtTree> trees;
    std::string gotoTree = "goto", actTree = "act";
    std::map<std::string, std::string> byFsm; // fsm state -> tree
    std::vector<std::string> errors;
    // The tree that carries out a plan action: goto, else the act's own (bt), its fsm state's, the default.
    const BtTree* treeFor(const InteractionDef* d, bool isGoto) const;
};

// Reads content/ai/bt.json; without it the built-in trees (goto: move; act: perform,
// effects, influences) - the same order the FSM used before LR-269.
BtBook loadBt(const std::string& dir);

// The content's trees (the built-in ones when it has none).
const BtBook& btBook(const Content& ct);

// The leaves of the mind's executor (ai_mind.cpp): they work on the character's fsm.
BtStatus btMove(World& w, Character& c);
BtStatus btPerform(World& w, Character& c);
BtStatus btEffects(World& w, Character& c);
// duty:<name> - a standing duty the body carries out until released (bt.cpp): firefight - the
// fire crew's work (AL-115, firefight.cpp); social - the actor's side of a social chain drives
// the pair through its stages, the act's effects and influences at its end (AL-40, social_chain.cpp).
BtStatus btDuty(World& w, Character& c, const std::string& duty);
// A leaf name as written in bt.json (anim:<clip> by its head) is one of the leaves above.
bool btLeafKnown(const std::string& leaf);

// Runs the character's current tree (fsm.bt) from fsm.btStep.
BtStatus tickBt(World& w, Character& c, const BtTree& t);

// The handlers of influence nodes set off by an act's `influences` leaf, by node kind
// ("reaction" -> LR-261's on_heard ...). Modifiers are passive (they bend the mind while
// active) and have none. `target` / `other`: the act's object / character, may be null.
using InfluenceHandler = std::function<void(World& w, Character& actor, const InteractionDef& d, WorldObject* target,
                                            Character* other, const InfluenceNode& n)>;
void onInfluence(const std::string& kind, InfluenceHandler fn);
// Sets off `d`'s influences (and the nodes they lead to) - the `influences` leaf.
void fireInfluences(World& w, Character& actor, const InteractionDef& d, WorldObject* target, Character* other);

void validateBt(const Content& c, ValidationReport& r);

} // namespace lr::sim
