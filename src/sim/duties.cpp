#include "sim/duties.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

#include "sim/amends.hpp"
#include "sim/apprentice.hpp"
#include "sim/character.hpp"
#include "sim/orders.hpp"
#include "sim/realm.hpp"
#include "sim/social_chain.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

bool aliveOther(const World& w, EntityId id) {
    const Character* c = w.character(id);
    return c && c->body.alive;
}

// --- built-in sources ---------------------------------------------------------

// What NPCs ask of the player's person and wait for (player_asks: deal["asks"]).
void fromAsks(const World& w, EntityId who, std::vector<Duty>& out) {
    const Character* c = w.character(who);
    if (!c || !c->deal.is_object() || !c->deal.contains("asks") || !c->deal["asks"].is_array()) return;
    const SocialRules* R = socialRules(w.content());
    const Tick ttl = R ? R->playerAnswerTicks : 36;
    for (const Json& a : c->deal["asks"]) {
        const Tick t = a.value("tick", Tick{0});
        if (w.now() - t > ttl || !aliveOther(w, a.value("from", kNone))) continue;
        Duty d;
        d.source = "ask";
        d.kind = a.value("kind", std::string("other"));
        d.side = "answer";
        d.other = a.value("from", kNone);
        d.since = t;
        d.due = t + ttl;
        d.item = a.value("want", std::string());
        d.task = a.value("task", std::string());
        if (a.contains("order")) d.ref = a["order"];
        if (a.contains("ward")) d.ref = a["ward"];
        out.push_back(std::move(d));
    }
}

// Orders and hired work, both ways (orders.cpp); the live ones only.
void fromOrders(const World& w, EntityId who, std::vector<Duty>& out) {
    for (const Order& o : ordersOf(w, who)) {
        const bool open = o.status == "open";
        // an order asked of the player's person is an ask (above); one the person asked waits on the maker
        if (!open && !(o.status == "asked" && o.client == who)) continue;
        Duty d;
        d.source = "order";
        d.kind = o.kind;
        d.side = o.maker == who ? "mine" : "theirs";
        d.other = o.maker == who ? o.client : o.maker;
        d.ref = o.id;
        d.status = o.status;
        d.since = o.posted;
        d.due = o.due;
        d.item = o.item;
        d.task = o.task;
        d.n = o.n;
        d.coins = o.price - o.paid; // what is still to be paid on delivery
        out.push_back(std::move(d));
    }
}

int coinsOf(double debt) { return static_cast<int>(std::lround(debt)); }

// Coins owed (rel:debt: A->B debt = A owes B), both ways.
void fromDebts(const World& w, EntityId who, std::vector<Duty>& out) {
    const Character* me = w.character(who);
    if (!me) return;
    auto add = [&](EntityId other, double debt, const char* side) {
        const int n = coinsOf(debt);
        if (n <= 0 || !aliveOther(w, other)) return;
        Duty d;
        d.source = "debt";
        d.kind = "coin";
        d.side = side;
        d.other = other;
        d.coins = n;
        out.push_back(std::move(d));
    };
    for (const auto& [id, r] : me->relations) add(id, r.debt, "mine");
    for (const auto& [id, c] : w.characters()) {
        if (id == who) continue;
        auto it = c.relations.find(who);
        if (it != c.relations.end()) add(id, it->second.debt, "theirs");
    }
}

// A loss not yet made good (amends.cpp): what the wronged one holds as owed, both ways.
// Only between people who know each other (a relation either way).
void fromAmends(const World& w, EntityId who, std::vector<Duty>& out) {
    const Character* me = w.character(who);
    if (!me) return;
    for (const auto& [id, c] : w.characters()) {
        if (id == who || !c.body.alive || c.isAnimal()) continue;
        if (!me->relations.count(id) && !c.relations.count(who)) continue;
        for (int dir = 0; dir < 2; ++dir) {
            const Character& self = dir == 0 ? c : *me;  // the wronged one
            const EntityId doer = dir == 0 ? who : id;
            const Grievance g = grievanceOf(w, self, doer);
            if (g.debt <= 0) continue;
            Duty d;
            d.source = "amends";
            d.kind = "loss";
            d.side = dir == 0 ? "mine" : "theirs";
            d.other = id;
            d.coins = g.debt;
            for (const Wrong& wr : g.wrongs)
                if (wr.left() > 0) {
                    d.item = wr.item;
                    if (wr.memory) d.since = wr.memory->tick;
                    break;
                }
            out.push_back(std::move(d));
        }
    }
}

// Master and pupil (apprentice.cpp): the bond, its term.
void fromApprentice(const World& w, EntityId who, std::vector<Duty>& out) {
    const Json* s = w.moduleState("apprentice");
    if (!s || !s->is_object() || !s->contains("bonds") || !(*s)["bonds"].is_array()) return;
    for (const Json& b : (*s)["bonds"]) {
        const EntityId m = b.value("master", kNone), p = b.value("pupil", kNone);
        if (m != who && p != who) continue;
        Duty d;
        d.source = "apprentice";
        d.kind = m == who ? "master" : "pupil";
        d.side = "bond";
        d.other = m == who ? p : m;
        d.since = b.value("since", Tick{0});
        d.due = b.value("until", Tick{0});
        out.push_back(std::move(d));
    }
}

// Help promised to someone who asked (the queued task, reason asked_help).
void fromHelp(const World& w, EntityId who, std::vector<Duty>& out) {
    const Character* c = w.character(who);
    if (!c) return;
    for (const QueuedTask& q : c->ai.queue) {
        if (q.reason != "asked_help") continue;
        Duty d;
        d.source = "help";
        d.kind = "task";
        d.side = "mine";
        d.other = q.target;
        d.since = q.created;
        d.due = q.ttl > 0 ? q.created + q.ttl : 0;
        d.task = q.task;
        out.push_back(std::move(d));
    }
}

// Realm quests the person took (realm.cpp), open ones.
void fromQuests(const World& w, EntityId who, std::vector<Duty>& out) {
    if (!realmLoaded(w.content())) return;
    const Json* raw = w.moduleState("realm");
    if (!raw || !raw->is_object()) return;
    const RealmState s = loadRealm(w);
    for (const RealmQuest& q : s.quests) {
        if (q.status != "open" || std::find(q.takers.begin(), q.takers.end(), who) == q.takers.end()) continue;
        Duty d;
        d.source = "quest";
        d.kind = q.kind;
        d.side = "mine";
        d.other = q.giver;
        d.ref = q.id;
        d.status = q.status;
        d.since = static_cast<Tick>(q.posted) * kTicksPerDay;
        d.due = static_cast<Tick>(q.deadline) * kTicksPerDay;
        d.coins = static_cast<int>(std::lround(q.reward));
        out.push_back(std::move(d));
    }
}

// What the gods promised in answer to a prayer, not yet come (pantheon: pending, by day).
void fromVows(const World& w, EntityId who, std::vector<Duty>& out) {
    const Json* s = w.moduleState("pantheon");
    if (!s || !s->is_object() || !s->contains("pending") || !(*s)["pending"].is_array()) return;
    for (const Json& e : (*s)["pending"]) {
        if (e.value("who", kNone) != who) continue;
        Duty d;
        d.source = "vow";
        d.kind = "god";
        d.side = "theirs";
        d.since = static_cast<Tick>(std::max(0, e.value("day", 0))) * kTicksPerDay;
        d.due = static_cast<Tick>(std::max(0, e.value("due", 0))) * kTicksPerDay;
        d.args = {{"god", e.value("lik", std::string())}, {"aim", e.value("aim", std::string())}};
        out.push_back(std::move(d));
    }
}

struct Registry {
    std::mutex m;
    std::vector<std::pair<std::string, DutySource>> list = {
        {"ask", fromAsks},       {"order", fromOrders}, {"debt", fromDebts},   {"amends", fromAmends},
        {"apprentice", fromApprentice}, {"help", fromHelp}, {"quest", fromQuests}, {"vow", fromVows},
    };
};

Registry& reg() {
    static Registry r;
    return r;
}

} // namespace

std::string Duty::key() const {
    if (source == "quest") return "duties.quest.any"; // the kind is the quest's own name (realm.quest.<kind>.name)
    if (source == "ask") {
        static const char* known[] = {"trade", "apology", "favor", "help", "order", "apprentice", "adopt"};
        for (const char* k : known)
            if (kind == k) return "duties.ask." + kind;
        return "duties.ask.other";
    }
    if (source == "order" && kind != "make" && kind != "work") // LR-323: any contract kind from orders.json
        return "duties.order.other." + side;
    return "duties." + source + "." + kind + "." + side;
}

void addDutySource(const std::string& name, DutySource fn) {
    Registry& r = reg();
    std::lock_guard<std::mutex> lk(r.m);
    auto it = std::find_if(r.list.begin(), r.list.end(), [&](const auto& p) { return p.first == name; });
    if (!fn) {
        if (it != r.list.end()) r.list.erase(it);
        return;
    }
    if (it != r.list.end())
        it->second = std::move(fn);
    else
        r.list.emplace_back(name, std::move(fn));
}

std::vector<std::string> dutySourceNames() {
    Registry& r = reg();
    std::lock_guard<std::mutex> lk(r.m);
    std::vector<std::string> out;
    for (const auto& [n, f] : r.list) out.push_back(n);
    return out;
}

std::vector<EntityId> journalPeople(const World& w, EntityId who, bool dynasty) {
    std::vector<EntityId> out;
    const Character* me = w.character(who);
    if (!me) return out;
    out.push_back(who);
    if (!dynasty || me->status.dynasty == kNone) return out;
    for (const auto& [id, c] : w.characters())
        if (id != who && c.body.alive && !c.isAnimal() && c.status.dynasty == me->status.dynasty) out.push_back(id);
    return out;
}

std::vector<Duty> dutiesOf(const World& w, EntityId who, bool dynasty) {
    std::vector<std::pair<std::string, DutySource>> list;
    {
        Registry& r = reg();
        std::lock_guard<std::mutex> lk(r.m);
        list = r.list;
    }
    std::vector<Duty> out;
    const std::vector<EntityId> people = journalPeople(w, who, dynasty);
    for (EntityId p : people) {
        std::vector<Duty> own;
        for (const auto& [name, fn] : list) fn(w, p, own);
        for (Duty& d : own) {
            d.whose = p;
            // between two of the house: once, from the side that owes (or the master)
            const bool inside = people.size() > 1 && d.other != kNone &&
                                std::find(people.begin(), people.end(), d.other) != people.end();
            if (inside && (d.side == "theirs" || (d.side == "bond" && d.kind == "pupil"))) continue;
            out.push_back(std::move(d));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Duty& a, const Duty& b) {
        if ((a.due > 0) != (b.due > 0)) return a.due > 0;
        if (a.due != b.due) return a.due < b.due;
        return a.since < b.since;
    });
    return out;
}

Json dutiesJson(const World& w, EntityId who, bool dynasty) {
    Json list = Json::array();
    for (const Duty& d : dutiesOf(w, who, dynasty)) {
        Json j = {{"source", d.source}, {"kind", d.kind}, {"side", d.side}, {"key", d.key()},
                  {"other", d.other},   {"ref", d.ref},   {"status", d.status}, {"since", d.since},
                  {"due", d.due},       {"item", d.item}, {"task", d.task},   {"n", d.n},
                  {"coins", d.coins}, {"whose", d.whose}};
        if (d.args.is_object()) j["args"] = d.args;
        if (d.due > 0)
            j["days_left"] = std::floor(static_cast<double>(d.due - w.now()) / kTicksPerDay * 10.0) / 10.0;
        list.push_back(std::move(j));
    }
    return {{"now", w.now()}, {"day", w.day()}, {"duties", list}};
}

std::vector<std::string> dutiesLocKeys() {
    std::vector<std::string> k = {"ui2d.duties.title", "ui2d.duties.empty", "ui2d.duties.due", "ui2d.duties.overdue",
                                  "ui2d.duties.no_term", "ui2d.duties.coins", "ui2d.screen.duties", "ui2d.hv.rail.duties"};
    for (const char* f : {"all", "mine", "theirs"}) k.push_back(std::string("ui2d.duties.filter.") + f);
    for (const char* g : {"answer", "mine", "theirs", "bond"}) k.push_back(std::string("ui2d.duties.group.") + g);
    for (const char* a : {"trade", "apology", "favor", "help", "order", "apprentice", "adopt", "other"})
        k.push_back(std::string("duties.ask.") + a);
    for (const char* kind : {"make", "work", "other"})
        for (const char* side : {"mine", "theirs"}) k.push_back(std::string("duties.order.") + kind + "." + side);
    for (const char* side : {"mine", "theirs"}) {
        k.push_back(std::string("duties.debt.coin.") + side);
        k.push_back(std::string("duties.amends.loss.") + side);
    }
    k.push_back("duties.apprentice.master.bond");
    k.push_back("duties.apprentice.pupil.bond");
    k.push_back("duties.help.task.mine");
    k.push_back("duties.quest.any");
    k.push_back("duties.vow.god.theirs");
    for (const char* t : {"entries", "log"}) k.push_back(std::string("ui2d.duties.tab.") + t);
    k.push_back("ui2d.duties.dynasty");
    k.push_back("ui2d.duties.log_empty");
    return k;
}

} // namespace lr::sim
