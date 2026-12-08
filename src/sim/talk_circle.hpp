#pragma once
// LR-266: the talk circle - several people talking together, the player's
// person among them or not (social_chains.json "circle").
//
// A pair talking (a talk chain at its stage, a talk the player leads or began
// with say_topic) is a circle of two; passers-by near it may join (the chance:
// how well they know and like the ones in it, whether they have anything to
// do, their mood and traits), members go when their patience runs out or a
// critical need calls, the circle ends when fewer than two are left.
//
// Every line said in it is heard by all of it: the speaker's line gets the
// circle's id, the others get a copy in their trace ("say.line" with
// overheard), and each of them may react to it - agree or frown, by how they
// feel about the speaker - which moves that feeling a little and is kept on the
// line (params.reacts) for the talk window. A line goes to one of the circle
// (params.listener) or to all of it (params.to_all).
//
// Who speaks next is chosen by weight (data): the one who just spoke less,
// sociable ones more; whom they speak to by how well they know and like each
// and whether they have a thing to tell them, now and then to all. The player's
// person is never answered for: a line said to them makes the circle wait for
// the player (the talk window, "awaiting"), the player may let the others talk
// on (circle_listen), call a passer-by in, step aside with one of the circle,
// or leave.
//
// The circle keeps no object of its own: its members are those whose seat
// (AiState::circle) names the same host, and the host's seat holds its state.
// Deterministic (agentRng); every step leaves a trace code (trace.circle.*).
// LR-261 (on_heard through Utility) is to replace reactionOf's thresholds.

#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct CircleRules;

const CircleRules* circleRules(const World& w); // nullptr: no circle in the data

// The members of the circle of `host` (alive, the host first, then by when they came).
std::vector<Character*> circleMembers(World& w, EntityId host);
std::vector<const Character*> circleMembers(const World& w, EntityId host);
// The middle of the circle (the mean of its members' places).
Vec2 circleMiddle(const World& w, EntityId host);

// `a` and `b` talk: a circle of the two (b joins a's circle, or a joins b's, or a new one
// with `a` the host). False when there are no circle rules or one cannot be in it.
bool formCircle(World& w, Character& a, Character& b);
// `c` joins the circle of `host` (leaving another first); says hello to one there.
bool joinCircle(World& w, Character& c, EntityId host, const std::string& why);
// `c` leaves its circle (with a goodbye aloud if `bye`); the circle ends below two.
void leaveCircle(World& w, Character& c, const std::string& why, bool bye);
// The chance a passer-by joins the circle (what "call in" shows too); `invited`: asked to.
double joinChance(const World& w, const Character& c, EntityId host, bool invited = false);

// One tick of a member (thinkCharacter): true when the circle holds the body this tick
// (an NPC member stands in it; the player's person is never held). The host drives the
// circle: who joins, who goes, who speaks.
bool tickCircle(World& w, Character& c);
// One exchange in the circle: one speaks to another (who answers) or to all; `noTo`:
// none may speak to this one (the player who let them talk on). False: nobody could speak.
bool circleExchange(World& w, EntityId host, EntityId noTo = kNone);
// Every line said in the circle and not heard yet: heard by all, reacted to.
void circleHeard(World& w, EntityId host);
// The player's person said a line in the circle to `to` (or to all of it): all hear it,
// the one spoken to answers, another may speak up after.
void circleAfterPlayerLine(World& w, Character& player, Character& to, bool toAll);
// How `o` takes a line of `speaker` said in a circle: agree | frown | "" (no sign).
std::string circleReaction(const World& w, const Character& o, const Character& speaker);
// Does a chain's talk beat give way to the circle's (three and more in it).
bool circleTalks(const World& w, const Character& c);

// Commands (player's person `id`): circle_join {id, with}, circle_listen {id},
// circle_invite {id, who}, circle_leave {id}, circle_aside {id, with}.
void installCircle(World& w);

} // namespace lr::sim
