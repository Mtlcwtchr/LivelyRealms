#pragma once
// LR-289 (towards LR-269 stage 5 "world events as nodes"): a world event - a phenomenon of
// fate.hpp, a threat striking - sets off its influence nodes the way an act's `influences`
// leaf does (bt.hpp fireInfluences), but without an actor or an act: the place and the
// people it touched. Nodes of kind "event" live in content/ai/catalog/evt_*.json:
//   {"id", "kind": "event", "applies": [...], "influences": [...], "topics": [...],
//    "memory": {"type", "valence", "salience"},   - what the touched people keep of it
//    "roles": [{"of": [i...], "memory": {..., "about": i|"other"}, "moodlet": id}]}
//                                                   - LR-294: by each one's place in who
// Handlers by node kind; the built-in one for "event" writes the memory. Stage 5 of
// LR-269 lifts this into the common pipeline.
#include <functional>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct InfluenceNode;

using WorldEventHandler =
    std::function<void(World& w, const InfluenceNode& n, EntityId place, const std::vector<EntityId>& who)>;
void onWorldEvent(const std::string& kind, WorldEventHandler fn);

// LR-269 stage 5: every chronicle entry (what happened: a death, a birth, a quarrel, a fate) sets
// off the event nodes that list its type in `on_chronicle`, with the people it touched, and lets
// the people related to them react (reaction nodes with on_event, reactions.hpp). installAi calls it.
void installWorldEvents(World& w);

// Sets off `ids` and every node they lead to; returns the ids of the nodes fired.
std::vector<std::string> fireWorldEvent(World& w, const std::vector<std::string>& ids, EntityId place,
                                        const std::vector<EntityId>& who);

} // namespace lr::sim
