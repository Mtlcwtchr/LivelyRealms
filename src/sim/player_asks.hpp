#pragma once
// LR-274: the player's person never answers for the player. What an NPC asks of
// the player's person (a deal, forgiveness, a favour, help) waits here for the
// player's own answer (answer_ask), shown in the talk window; unanswered for
// social_chains.json player_answer_ticks, it lapses and the asker goes.
//
// Kinds and what a yes does:
//   trade    {mode, give, take}  the deal is carried out (trade.cpp)
//   apology  {}                  the wrong is forgiven as an NPC forgives (amends.cpp)
//   favor    {want, offer?}      the player's person hands the thing over now (LR-323: the offer paid)
//   help     {task, at, offer?}  the task goes into the player's own orders: a work contract on the
//                                asker's household, the offer paid when done (orders.hpp)
//   order    {order, ...}        the player's person takes the order (orders.cpp)
//   apprentice {}                the asker becomes the pupil of the player's person (apprentice.cpp)
//   adopt    {ward}              the ward joins the player's household and dynasty (apprentice.cpp)
// The asks live in Character.deal["asks"] (an array, saved with the person).

#include <string>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;

// True when `to` is led by a player and `from` is not: `from` asks, the player answers.
bool asksPlayer(const Character& from, const Character& to);

// Puts the ask on the player's person (one per asker and kind: a new one replaces it).
void postAsk(World& w, Character& player, const Character& from, const std::string& kind, Json payload);

// The first live ask (from `from` when given); nullptr = none. {from, kind, tick, ...payload}
const Json* pendingAsk(const World& w, const Character& player, EntityId from = kNone);

// The same, to change in place (ask_answers: a haggled price, a promised pay).
Json* pendingAskMut(const World& w, Character& player, EntityId from = kNone);

// The player's answer to the first live ask (from `from` when given). False + why
// when there is none or a yes cannot be carried out (the ask stays then).
bool answerAsk(World& w, Character& player, bool accept, std::string& why, EntityId from = kNone);

// Every tick (cheap): lapsed asks leave, the asker notes the silence.
void asksTick(World& w);

// Command: answer_ask {id, accept, from?, variant?} (variant: ask_answers.cpp)
void installPlayerAsks(World& w);

} // namespace lr::sim
