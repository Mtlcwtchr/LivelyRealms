// LR-289: world events set off their influence nodes - see world_events.hpp.
#include "sim/world_events.hpp"

#include <algorithm>
#include <map>

#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/influences.hpp"
#include "sim/reactions.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

std::map<std::string, std::vector<WorldEventHandler>>& handlers() {
    static std::map<std::string, std::vector<WorldEventHandler>> h;
    return h;
}

// kind "event": the touched people keep a memory of it (its type, how bad, how much it weighs)
void rememberEvent(World& w, const InfluenceNode& n, EntityId place, const std::vector<EntityId>& who) {
    const Json mem = n.raw.value("memory", Json::object());
    if (!mem.is_object() || !mem.contains("type")) return;
    for (EntityId id : who) {
        Character* c = w.character(id);
        if (!c || !c->body.alive) continue;
        MemoryEntry m;
        m.type = mem.value("type", std::string());
        m.valence = mem.value("valence", -0.5);
        m.salience = mem.value("salience", 0.7);
        m.object = place;
        w.remember(*c, m);
    }
}

bool registered = [] {
    onWorldEvent("event", rememberEvent);
    return true;
}();

} // namespace

void onWorldEvent(const std::string& kind, WorldEventHandler fn) { handlers()[kind].push_back(std::move(fn)); }

std::vector<std::string> fireWorldEvent(World& w, const std::vector<std::string>& ids, EntityId place,
                                        const std::vector<EntityId>& who) {
    std::vector<std::string> fired;
    (void)registered;
    const InfluenceGraph* g = w.content().influences.get();
    if (!g || ids.empty()) return fired;
    for (const InfluenceNode* n : g->reach(ids)) {
        auto it = handlers().find(n->kind);
        if (it == handlers().end()) continue;
        for (const auto& h : it->second) h(w, *n, place, who);
        fired.push_back(n->id);
    }
    return fired;
}

void installWorldEvents(World& w) {
    w.addChronicleHook([](World& w, const ChronicleEntry& e) {
        static thread_local int depth = 0;
        if (depth > 0) return; // what a reaction chronicles is not reacted to again
        const InfluenceGraph* g = w.content().influences.get();
        if (!g) return;
        ++depth;
        // event nodes the entry's type sets off (on_chronicle), with the people it touched
        std::vector<std::string> ids;
        for (const auto& [id, n] : g->nodes) {
            if (n.kind != "event" || !n.raw.contains("on_chronicle") || !n.raw["on_chronicle"].is_array()) continue;
            for (const Json& t : n.raw["on_chronicle"])
                if (t.is_string() && t.get<std::string>() == e.type) ids.push_back(id);
        }
        if (!ids.empty()) fireWorldEvent(w, ids, kNone, e.who);
        // the people related to whom it touched react (reaction nodes with on_event)
        if (reactsToEvents(w, e.type)) {
            std::vector<EntityId> people;
            for (const auto& [id, c] : w.characters())
                if (!c.isAnimal() && c.body.alive && std::find(e.who.begin(), e.who.end(), id) == e.who.end())
                    people.push_back(id);
            for (EntityId id : people)
                if (Character* c = w.character(id)) reactToEvent(w, *c, e);
        }
        --depth;
    });
}

} // namespace lr::sim
