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

// LR-294: what each participant of the event keeps, by their place in the chronicle's who:
//   "roles": [{"of": [0, 1], "memory": {"type", "valence", "salience", "about": i | "other"},
//              "moodlet": "<id>"}]
// about: the participant the memory is about (index in who; "other" - the other one of a pair).
// All memories first, then the moodlets, as the daily passes wrote them.
EntityId aboutOf(const Json& a, const std::vector<EntityId>& who, size_t self) {
    if (a.is_number_integer()) {
        const long long i = a.get<long long>();
        return i >= 0 && static_cast<size_t>(i) < who.size() ? who[static_cast<size_t>(i)] : kNone;
    }
    if (a.is_string() && a.get<std::string>() == "other" && who.size() == 2) return who[1 - self];
    return kNone;
}

std::vector<size_t> roleOf(const Json& role, const std::vector<EntityId>& who) {
    std::vector<size_t> out;
    const Json of = role.value("of", Json::array());
    for (const Json& i : of)
        if (i.is_number_integer() && i.get<long long>() >= 0 && static_cast<size_t>(i.get<long long>()) < who.size())
            out.push_back(static_cast<size_t>(i.get<long long>()));
    return out;
}

void eventRoles(World& w, const InfluenceNode& n, EntityId, const std::vector<EntityId>& who) {
    const Json roles = n.raw.value("roles", Json::array());
    if (!roles.is_array() || roles.empty()) return;
    for (const Json& role : roles) {
        const Json mem = role.value("memory", Json::object());
        if (!mem.is_object() || !mem.contains("type")) continue;
        for (size_t i : roleOf(role, who)) {
            Character* c = w.character(who[i]);
            if (!c || !c->body.alive) continue;
            MemoryEntry m;
            m.type = mem.value("type", std::string());
            m.valence = mem.value("valence", 0.0);
            m.salience = mem.value("salience", 0.0);
            const EntityId about = aboutOf(mem.value("about", Json()), who, i);
            if (about != kNone) m.who = {about};
            w.remember(*c, std::move(m));
        }
    }
    for (const Json& role : roles) {
        const std::string id = role.value("moodlet", std::string());
        if (id.empty()) continue;
        for (size_t i : roleOf(role, who)) {
            Character* c = w.character(who[i]);
            if (!c || !c->body.alive) continue;
            const auto md = w.content().moodlets.find(id);
            const double value = md == w.content().moodlets.end() ? 0.0 : md->second.value;
            const Tick until = w.now() + (md == w.content().moodlets.end() ? 72 : md->second.ttl);
            bool had = false;
            for (auto& m : c->moodlets)
                if (m.id == id) {
                    m.until = std::max(m.until, until);
                    had = true;
                }
            if (!had) c->moodlets.push_back({id, value, until});
        }
    }
}

bool registered = [] {
    onWorldEvent("event", rememberEvent);
    onWorldEvent("event", eventRoles);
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
