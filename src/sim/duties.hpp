#pragma once
// LR-325: the duties journal. One read-only overview of what is between a person and
// others: asks waiting for the player's answer (player_asks), orders and hired work
// both ways (orders), coins owed both ways (rel:debt, amends), apprenticeship
// (apprentice), help promised (the queue), realm quests taken (realm), what the gods
// promised in answer to a prayer (pantheon). The journal window (L) shows them as entries,
// the person's log on its own tab, the whole dynasty with its box.
//
// It only reads what the sim already keeps: no goals, no hints, nothing that pushes the
// player anywhere (user, 09.12: the player decides what to do, even to be a hermit).
// Each obligation stays where it lives; the journal gathers them through sources.
//
// Sources are named; a later module adds its own (addDutySource) or takes a built-in
// one's place under the same name (the contracts module replaces "order" and "ask"
// when its common contract absorbs them).

#include <functional>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;

struct Duty {
    std::string source;     // ask | order | debt | amends | apprentice | help | quest | vow | <added>
    std::string kind;       // the source's own kind (ask kind, make/work, master/pupil, quest kind)
    std::string side;       // mine: the person owes / must do; theirs: owed to the person;
                            // answer: waits for the person's answer; bond: both ways
    EntityId other = kNone; // the other side (a person, a figure); kNone for none
    Json ref;               // the source's own id (order id, quest id), null when none
    std::string status;     // the source's status (asked, open, ...), "" when it has none
    Tick since = 0, due = 0; // due 0 = no term
    std::string item, task; // what is made / given, what is done
    int n = 0;              // how many (items)
    int coins = 0;          // coins at stake (price, debt, reward)
    Json args;              // more text arguments for the key (god, aim, ...), an object or null
    EntityId whose = kNone; // the person of the house it belongs to (dutiesOf fills it)
    // The text key: duties.<source>.<kind>.<side> (dutyKey).
    std::string key() const;
};

// Fills `out` with what `who` has from one source.
using DutySource = std::function<void(const World&, EntityId who, std::vector<Duty>& out)>;

// Adds a source, or replaces the one of that name (a built-in too); fn empty removes it.
void addDutySource(const std::string& name, DutySource fn);
std::vector<std::string> dutySourceNames();

// Everything `who` has, the nearest term first (no term last), then the oldest. With
// `dynasty`, everything of the living people of who's dynasty (LR-325: the journal's
// "Dynasty" box); a duty between two of them shows once, from the side that owes.
std::vector<Duty> dutiesOf(const World& w, EntityId who, bool dynasty = false);
// The living people the journal covers: `who`, or its dynasty's living people.
std::vector<EntityId> journalPeople(const World& w, EntityId who, bool dynasty);

// For the API: {now, day, duties: [{source, kind, side, key, other, ref, status, since,
// due, days_left, item, task, n, coins}]}; days_left only with a term (< 0 = overdue).
Json dutiesJson(const World& w, EntityId who, bool dynasty = false);

// Text keys the built-in sources use (duties.*), for the loc check.
std::vector<std::string> dutiesLocKeys();

} // namespace lr::sim
