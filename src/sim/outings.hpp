#pragma once
// LR-322: work one is known for, going out among people, hospitality (content/ai/outings.json).
//
// Work from deeds. A trade is not handed out by an archetype: selling things of a work's tags
// for coin raises one's fame in that work (Character.deal["fame"]); the best fame above
// occupation_from is the occupation (trade.json roles give the margin and what is sold), and it
// fades without deeds. Others know what one does through their picture of him (impressions,
// aspect work.<id>): the buyer, those who saw the deal, passers-by at an open house, one told by
// him in a talk, then word of mouth (hearsay). A fame from public_fame is known to the whole
// settlement. NPC buyers go only to sellers they know of. There is no "open shop" switch: a
// house shows its work by its things (a counter, an anvil, a sign hung up or driven into the
// ground: work signals / any_signals) - one of the household sells by it (deal["sign"]) - and
// by its deeds (sales, orders made, stolen goods bought or sold). Secret works (a fence) have
// no sign and are never known to all: told only to those trusted (mayTellWork).
//
// Going out. In the evening and on holy days a person may want company, fun, news, a drink, a
// meal out, a roof on the road, to celebrate (wants: Utility inputs). Where to go is chosen by
// the venues of the data by the settlement's values, the culture, the faith and the
// traditions: a known seller (a tavern), a friend's house (a guest), or one calls friends to
// his own (a symposium, a feast). There the talk circle forms (LR-266).
//
// Hospitality. A host serves a guest; one who refuses while there is food in the house breaks
// the custom as hard as his settlement and faith hold it: the guest and those who saw it take
// offence, word goes round (a fact "inhospitality" and its rumour), the giver's name for
// generosity falls, and the gods' law of hospitality (content/laws) watches over strangers.
// A stranger near a house in the evening is called in by its host. The player's person is
// asked by its guest and answers itself (favor host_guest); a refusal or silence is a breach.
//
// Deterministic (World::rng by person and salt); traces trace.work.*, trace.outing.*,
// trace.hospitality.*.
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct ValidationReport;
struct Offer;

// The work a person sells (an occupation that is a work, else the house opened for one); "" none.
std::string sellingWork(const World& w, const Character& c);
// The fame of `c` in `work` (0..1).
double workFame(const Character& c, const std::string& work);
void setWorkFame(Character& c, const std::string& work, double v);
// Secret works are known only by deeds and word among the trusted.
bool workIsSecret(const Content& C, const std::string& work);
// May `teller` pass on the aspect (work.<secret> only to one it trusts)?
bool mayTellWork(const World& w, const Character& teller, const Character& listener, const std::string& aspect);
// Does `buyer` know `seller` sells by `work`? (kin, public fame, or their own belief)
bool knowsWork(const World& w, const Character& buyer, const Character& seller, const std::string& work);
// After a trade carried out (trade.cpp carryOut): fame for the seller(s), the buyer and those who
// saw it learn, an outing at that seller is served.
void workAfterDeal(World& w, Character& a, Character& b, const Offer& o);
// An order made and handed over (orders.cpp finish): a deed of the maker's work.
void workAfterOrder(World& w, Character& maker, Character& client, const std::string& item, int n);
// LR-323: a deed of `work` by `doer` with `other` of the deed kind (outings.json works.<w>.deeds),
// e.g. a loan given (orders.cpp): fame, the other learns of it, onlookers unless the work is secret.
void workDeed(World& w, Character& doer, Character& other, const std::string& work, const std::string& kind, int n,
              const std::string& item);
// In a talk (social_chain talkBeat): the teller says what he does.
void workInTalk(World& w, Character& teller, Character& hearer);

// Every tick (cheap; its own period): signs of open houses, outings, guests and hosts.
void outingsTick(World& w);
// The day's pass: fame fades, occupations follow the deeds.
void workDaily(World& w);
// A guest of the player's person was served (player_asks favor host_guest).
void guestServed(World& w, Character& host, Character& guest);

void validateOutings(const Content& c, ValidationReport& r);

} // namespace lr::sim
