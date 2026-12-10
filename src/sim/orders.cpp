#include "sim/outings.hpp"
#include "sim/orders.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/player_asks.hpp"
#include "sim/rules.hpp"
#include "sim/taste.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

struct OrderKind {
    std::vector<Effect> onDone, onBreach;
};

struct WorkTask {
    std::string task, skill;
    std::vector<Condition> when;
    double min = 0.0;
    int days = 1;
};

struct OrderRules {
    std::vector<WorkTask> work;
    std::map<std::string, double> hire;
    std::map<std::string, double> cfg;
    std::map<std::string, double> chance;
    std::map<std::string, OrderKind> kinds;
    double hireAt() const {
        auto it = hire.find("at_tick");
        return it == hire.end() ? 30.0 : it->second;
    }
    double c(const std::string& k, double def) const {
        auto it = cfg.find(k);
        return it == cfg.end() ? def : it->second;
    }
    double ch(const std::string& k, double def) const {
        auto it = chance.find(k);
        return it == chance.end() ? def : it->second;
    }
};

std::map<std::string, double> nums(const Json& j) {
    std::map<std::string, double> m;
    if (j.is_object())
        for (const auto& [k, v] : j.items())
            if (v.is_number()) m[k] = v.get<double>();
    return m;
}

std::vector<Effect> effs(const Json& j) {
    std::vector<Effect> v;
    if (j.is_array())
        for (const auto& e : j)
            if (e.is_string()) v.push_back(parseEffect(e.get<std::string>()));
    return v;
}

const OrderRules* rulesOf(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<OrderRules>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<OrderRules> r;
    const fs::path p = fs::path(c.dir) / "orders.json";
    if (data::exists(p)) {
        data::InFile f(p, std::ios::binary);
        const Json j = Json::parse(f);
        r = std::make_unique<OrderRules>();
        r->cfg = nums(j.value("config", Json::object()));
        r->chance = nums(j.value("chance", Json::object()));
        const Json kinds = j.value("kinds", Json::object());
        for (const auto& [k, kj] : kinds.items())
            r->kinds[k] = OrderKind{effs(kj.value("on_done", Json::array())), effs(kj.value("on_breach", Json::array()))};
        r->hire = nums(j.value("hire", Json::object()));
        const Json wt = j.value("work_tasks", Json::array());
        for (const Json& t : wt) {
            WorkTask x;
            x.task = t.value("task", std::string());
            x.skill = t.value("skill", std::string());
            x.min = t.value("min", 0.0);
            x.days = std::max(1, t.value("days", 1));
            for (const Json& c : t.value("when", Json::array()))
                if (c.is_string()) x.when.push_back(parseCondition(c.get<std::string>()));
            r->work.push_back(std::move(x));
        }
    }
    const OrderRules* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return out;
}

Json toJson(const Order& o) {
    return {{"id", o.id},         {"kind", o.kind},       {"client", o.client}, {"maker", o.maker},
            {"item", o.item},     {"n", o.n},             {"task", o.task},     {"via", o.via},
            {"price", o.price},   {"advance", o.advance}, {"paid", o.paid},     {"posted", o.posted},
            {"due", o.due},       {"status", o.status}, {"wish", o.wish}};
}

Order fromJson(const Json& j) {
    Order o;
    o.id = j.value("id", 0);
    o.kind = j.value("kind", std::string("make"));
    o.client = j.value("client", kNone);
    o.maker = j.value("maker", kNone);
    o.item = j.value("item", std::string());
    o.n = j.value("n", 1);
    o.task = j.value("task", std::string());
    o.via = j.value("via", std::string());
    o.price = j.value("price", 0);
    o.advance = j.value("advance", 0);
    o.paid = j.value("paid", 0);
    o.posted = j.value("posted", Tick{0});
    o.due = j.value("due", Tick{0});
    o.status = j.value("status", std::string("asked"));
    if (const auto it = j.find("wish"); it != j.end() && it->is_array())
        for (const Json& x : *it)
            if (x.is_string()) o.wish.push_back(x.get<std::string>());
    return o;
}

Json& stateOf(World& w) {
    Json& s = w.moduleState("orders");
    if (!s.is_object()) s = Json::object();
    if (!s.contains("list") || !s["list"].is_array()) s["list"] = Json::array();
    if (!s.contains("next")) s["next"] = 1;
    return s;
}

Json* findJson(World& w, int id) {
    for (Json& o : stateOf(w)["list"])
        if (o.value("id", 0) == id) return &o;
    return nullptr;
}

void save(World& w, const Order& o) {
    if (Json* j = findJson(w, o.id)) *j = toJson(o);
    else stateOf(w)["list"].push_back(toJson(o));
}

} // namespace

std::string coinOf(const Content& C) {
    for (const auto& [id, d] : C.items)
        if (std::find(d.tags.begin(), d.tags.end(), "money") != d.tags.end()) return id;
    return "coin";
}

namespace {

double skillOf(const Character& c, const std::string& id) {
    auto it = c.skills.find(id);
    return it == c.skills.end() ? 0.0 : it->second;
}

bool whenHolds(const World& w, const Character& c, const WorkTask& t) {
    const EvalCtx x{w, c};
    for (const Condition& k : t.when)
        if (!evalCondition(x, k)) return false;
    return true;
}

bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }

void pay(Character& from, Character& to, const std::string& coin, int n) {
    if (n <= 0) return;
    const int k = std::min(n, from.has(coin));
    if (k <= 0) return;
    from.inventory[coin] -= k;
    if (from.inventory[coin] <= 0) from.inventory.erase(coin);
    to.inventory[coin] += k;
}

int openCount(const World& w, EntityId maker) {
    int n = 0;
    for (const Order& o : ordersOf(w, maker)) n += o.maker == maker && o.status == "open";
    return n;
}

Json traceOf(const Order& o) {
    return {{"order", o.id}, {"kind", o.kind}, {"item", o.item}, {"task", o.task}, {"n", o.n}, {"price", o.price}};
}

// Taken: the advance changes hands, an NPC maker sets to work.
void open(World& w, Order& o, Character& client, Character& maker) {
    const std::string coin = coinOf(w.content());
    o.status = "open";
    pay(client, maker, coin, o.advance);
    o.paid = std::min(o.advance, o.paid + o.advance);
    if (o.kind == "work") // LR-286: the hand works for the client's household until the due day
        maker.deal["hired"] = {{"family", client.status.family}, {"order", o.id}, {"acts", 0}};
    if (!maker.controller.isPlayer()) {
        // a maker who has the thing already brings it; else sets to make it
        const std::string task = o.kind == "make" ? (maker.has(o.item) >= o.n ? "" : o.via) : o.task;
        if (!task.empty())
            maker.ai.queue.push_back(QueuedTask{task, o.kind == "work" ? client.id : kNone, 0.72, w.now(),
                                                std::max<Tick>(1, o.due - w.now()), "order",
                                                "order:" + std::to_string(o.id)});
    }
    Json t = traceOf(o);
    t["who"] = client.id;
    trace(w, maker, 'S', "order.taken", t);
    t["who"] = maker.id;
    trace(w, client, 'S', "order.taken", t);
}

void finish(World& w, Order& o, Character& client, Character& maker, bool done) {
    const OrderRules* R = rulesOf(w.content());
    o.status = done ? "done" : "broken";
    if (maker.deal.is_object() && maker.deal.contains("hired") && maker.deal["hired"].value("order", 0) == o.id)
        maker.deal.erase("hired");
    if (R)
        if (auto k = R->kinds.find(o.kind); k != R->kinds.end())
            applyEffectList(w, maker, done ? k->second.onDone : k->second.onBreach, nullptr, &client, nullptr);
    if (!done && o.paid > 0) maker.relations[client.id].debt += o.paid; // the advance is owed back
    Json t = traceOf(o);
    t["who"] = client.id;
    trace(w, maker, 'S', done ? "order.done" : "order.broken", t);
    t["who"] = maker.id;
    trace(w, client, 'S', done ? "order.done" : "order.broken", t);
    if (!done) w.remember(client, MemoryEntry{0, "order_broken", {maker.id}, kNone, -0.4, 0.0, "seen", 1.0});
    // LR-273: the client weighs the made thing by its taste and what it asked for
    if (done && o.kind == "make" && !client.controller.isPlayer()) tasteOnOrder(w, client, maker, o.item, o.wish);
    // LR-322: an order made and handed over is a deed of the maker's work
    if (done && o.kind == "make") workAfterOrder(w, maker, client, o.item, o.n);
}

// The made thing handed over within reach: the rest paid, the order done.
bool handOver(World& w, Order& o, Character& maker, Character& client) {
    if (maker.has(o.item) < o.n) return false;
    const std::string coin = coinOf(w.content());
    maker.inventory[o.item] -= o.n;
    if (maker.inventory[o.item] <= 0) maker.inventory.erase(o.item);
    client.inventory[o.item] += o.n;
    pay(client, maker, coin, o.price - o.paid);
    o.paid = o.price;
    finish(w, o, client, maker, true);
    return true;
}

int playerOf(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

Order orderFromArgs(const World& w, const Character& client, const Character& maker, const Json& a) {
    const OrderRules* R = rulesOf(w.content());
    Order o;
    o.kind = a.value("kind", std::string("make"));
    o.client = client.id;
    o.maker = maker.id;
    o.item = a.value("item", std::string());
    o.task = a.value("task", std::string());
    o.n = std::max(1, a.value("n", 1));
    if (const auto it = a.find("wish"); it != a.end() && it->is_array())
        for (const Json& x : *it)
            if (x.is_string()) o.wish.push_back(x.get<std::string>());
    const int days = std::max(1, a.value("days", static_cast<int>(R ? R->c(o.kind == "work" ? "work_days" : "due_days", 3) : 3)));
    o.due = w.now() + static_cast<Tick>(days) * kTicksPerDay;
    o.price = a.value("price", 0);
    if (o.price <= 0)
        o.price = o.kind == "make" ? askingPrice(w, maker, client, o.item, o.n)
                                   : static_cast<int>(std::lround((R ? R->c("work_price_per_day", 6) : 6) * days));
    return o;
}

bool handle(World& w, Command& cmd) {
    const std::string& t = cmd.type;
    if (t != "order_quote" && t != "order_place" && t != "order_deliver") return false;
    Character* c = w.character(cmd.args.at("id").get<EntityId>());
    if (!c) throw std::runtime_error("no such character");
    const bool byPlayer = cmd.source.rfind("player:", 0) == 0 || cmd.args.contains("player");
    if (byPlayer && (!c->controller.isPlayer() || c->controller.playerId != playerOf(cmd)))
        throw std::runtime_error("not controlled by player");
    std::string why;
    if (t == "order_deliver") {
        if (!deliverOrder(w, *c, cmd.args.value("order", 0), why)) cmd.result = "rejected:" + why;
        return true;
    }
    Character* maker = w.character(cmd.args.value("maker", kNone));
    if (!person(maker) || maker->id == c->id) return cmd.result = "rejected:wrong_target", true;
    Order o = orderFromArgs(w, *c, *maker, cmd.args);
    if (t == "order_quote") {
        if (o.kind == "make") o.via = producerOf(w, *maker, o.item);
        const double p = maker->controller.isPlayer() ? -1.0 : orderChance(w, *c, *maker, o);
        cmd.result = "ok:" + std::to_string(static_cast<int>(std::lround(p * 100))) + ":" + std::to_string(o.price);
        return true;
    }
    int id = 0;
    if (!placeOrder(w, *c, *maker, o, why, &id)) cmd.result = "rejected:" + why;
    else cmd.result = "ok:" + std::to_string(id);
    return true;
}

} // namespace

std::string producerOf(const World& w, const Character& maker, const std::string& item) {
    if (item.empty()) return "";
    std::string best;
    double bestCost = 1e18;
    for (const auto& [id, d] : w.content().interactions) {
        if (!d.target.empty() && d.target != "self") continue;
        if (d.parametric()) continue;
        bool yields = false;
        for (const auto& e : d.eff)
            if (!e.onTarget && e.subject == "has" && e.key == item && e.signedDelta() > 0.0) yields = true;
        if (!yields) continue;
        PlanStep step;
        step.kind = "do";
        step.ref = id;
        const GoapResult r = planStep(w, maker, step);
        if (r.ok && r.cost < bestCost) {
            bestCost = r.cost;
            best = id;
        }
    }
    return best;
}

double orderChance(const World& w, const Character& client, const Character& maker, const Order& o) {
    const OrderRules* R = rulesOf(w.content());
    if (!R) return 0.0;
    if (o.kind == "make" && o.via.empty() && maker.has(o.item) < o.n) return 0.0; // cannot make it
    double worth = o.kind == "make" ? askingPrice(w, maker, client, o.item, o.n)
                                    : R->c("work_price_per_day", 6) * std::max<Tick>(1, (o.due - w.now()) / kTicksPerDay);
    const double ratio = static_cast<double>(o.price) / std::max(1.0, worth);
    double p = R->ch("base", 0.4) + R->ch("price_k", 0.5) * (ratio - 1.0);
    auto rel = maker.relations.find(client.id);
    if (rel != maker.relations.end()) {
        p += R->ch("affinity", 0.25) * rel->second.affinity;
        p += R->ch("trust", 0.2) * rel->second.trust;
        p -= R->ch("enmity", 0.4) * rel->second.enmity;
    }
    p += R->ch("busy_per_order", -0.15) * openCount(w, maker.id);
    if (o.kind == "work") {
        if (hiredFamily(maker) != kNone) return 0.0; // works for someone already
        for (const WorkTask& t : R->work)
            if (t.task == o.task && !t.skill.empty() && skillOf(maker, t.skill) < t.min) return 0.0;
    }
    return std::clamp(p, R->ch("min", 0.02), R->ch("max", 0.97));
}

bool placeOrder(World& w, Character& client, Character& maker, Order o, std::string& why, int* id) {
    const OrderRules* R = rulesOf(w.content());
    if (!R) return why = "no_orders", false;
    if (!person(&client) || !person(&maker) || client.id == maker.id) return why = "wrong_target", false;
    if (o.kind == "make" && !w.content().items.count(o.item)) return why = "no_item", false;
    if (o.kind == "work" && !w.content().task(o.task) && !w.content().interaction(o.task)) return why = "no_task", false;
    if (o.kind != "make" && o.kind != "work") return why = "no_kind", false;
    const std::string coin = coinOf(w.content());
    o.advance = static_cast<int>(std::lround(o.price * R->c("advance_share", 0.3)));
    if (client.has(coin) < o.advance) return why = "no_means", false;
    if (o.kind == "make" && !maker.controller.isPlayer()) o.via = producerOf(w, maker, o.item);
    Json& s = stateOf(w);
    o.id = s["next"].get<int>();
    s["next"] = o.id + 1;
    o.posted = w.now();
    o.client = client.id;
    o.maker = maker.id;
    o.status = "asked";
    if (id) *id = o.id;
    Json t = traceOf(o);
    t["who"] = maker.id;
    trace(w, client, 'S', "order.asked", t);
    if (asksPlayer(client, maker)) {
        save(w, o);
        Json a = traceOf(o);
        a["due_days"] = std::max<Tick>(1, (o.due - w.now()) / kTicksPerDay);
        if (!o.wish.empty()) a["wish"] = o.wish; // LR-273
        a["order_kind"] = o.kind; // postAsk's own kind is "order"
        postAsk(w, maker, client, "order", a);
        return true;
    }
    // an NPC maker answers by its own weights (the player sees the chance before asking)
    const double p = orderChance(w, client, maker, o);
    Rng r = agentRng(w.seed(), maker.id, w.now(), "order:" + std::to_string(client.id));
    if (r.uniform() < p) {
        open(w, o, client, maker);
    } else {
        o.status = "refused";
        trace(w, client, 'S', "order.refused", {{"who", maker.id}, {"order", o.id}, {"chance", std::round(p * 100) / 100}});
        if (!maker.controller.isPlayer()) sayRefusal(w, maker, client, "consent", "ui2d.talk.ask.order");
    }
    save(w, o);
    return true;
}

bool orderAnswered(World& w, Character& maker, Character& client, int orderId, bool accept, std::string& why) {
    Json* j = findJson(w, orderId);
    if (!j) return why = "no_order", false;
    Order o = fromJson(*j);
    if (o.status != "asked" || o.maker != maker.id || o.client != client.id) return why = "no_order", false;
    if (accept) {
        if (client.has(coinOf(w.content())) < o.advance) return why = "no_means", false;
        open(w, o, client, maker);
    } else {
        o.status = "refused";
        trace(w, client, 'S', "order.refused", {{"who", maker.id}, {"order", o.id}});
    }
    save(w, o);
    return true;
}

bool deliverOrder(World& w, Character& maker, int orderId, std::string& why) {
    Json* j = findJson(w, orderId);
    if (!j) return why = "no_order", false;
    Order o = fromJson(*j);
    if (o.status != "open" || o.maker != maker.id || o.kind != "make") return why = "no_order", false;
    Character* client = w.character(o.client);
    if (!person(client)) return why = "no_client", false;
    const OrderRules* R = rulesOf(w.content());
    if (dist(maker.pos, client->pos) > (R ? R->c("deliver_range_m", 3.0) : 3.0) * 2.0) return why = "out_of_range", false;
    if (!handOver(w, o, maker, *client)) return why = "no_" + o.item, false;
    save(w, o);
    return true;
}

std::vector<Order> ordersOf(const World& w, EntityId who) {
    std::vector<Order> out;
    const Json* s = w.moduleState("orders");
    if (!s || !s->contains("list")) return out;
    for (const Json& j : (*s)["list"]) {
        Order o = fromJson(j);
        if (o.client == who || o.maker == who) out.push_back(o);
    }
    std::stable_sort(out.begin(), out.end(), [](const Order& a, const Order& b) {
        return (a.status == "open") > (b.status == "open");
    });
    return out;
}

std::optional<Order> orderById(const World& w, int id) {
    const Json* s = w.moduleState("orders");
    if (!s || !s->contains("list")) return std::nullopt;
    for (const Json& j : (*s)["list"])
        if (j.value("id", 0) == id) return fromJson(j);
    return std::nullopt;
}

void orderDelivered(World& w, Character& maker, Character& client, const std::string& item, int n) {
    Json* s = w.moduleState("orders").is_object() ? &w.moduleState("orders") : nullptr;
    if (!s || !s->contains("list")) return;
    for (Json& j : (*s)["list"]) {
        Order o = fromJson(j);
        if (o.status != "open" || o.kind != "make" || o.maker != maker.id || o.client != client.id || o.item != item ||
            n < o.n)
            continue;
        o.paid = o.price;
        finish(w, o, client, maker, true);
        j = toJson(o);
        return;
    }
}

// LR-286: once a day a household with more work than hands (work_tasks when) may hire
// one: the best hand nearby by skill and liking, the player's person too (it answers).
void hireTick(World& w, const OrderRules& R) {
    if (R.work.empty()) return;
    const double chance = R.hire.count("chance_per_day") ? R.hire.at("chance_per_day") : 0.25;
    const double range = R.hire.count("range_m") ? R.hire.at("range_m") : 80.0;
    const double perDay = R.c("work_price_per_day", 6);
    std::set<EntityId> asked; // families that hire or have a hand already
    const Json& st = w.moduleState("orders");
    const Json list = st.is_object() ? st.value("list", Json::array()) : Json::array();
    for (const Json& j : list) {
        const Order o = fromJson(j);
        if (o.kind != "work" || (o.status != "asked" && o.status != "open")) continue;
        if (const Character* c = w.character(o.client)) asked.insert(c->status.family);
    }
    std::vector<EntityId> clients;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && !c.controller.isPlayer() && c.body.stage() == "adult" && c.status.family != kNone &&
            hiredFamily(c) == kNone && !asked.count(c.status.family))
            clients.push_back(id);
    for (EntityId cid : clients) {
        Character* c = w.character(cid);
        if (!c || asked.count(c->status.family)) continue;
        Rng r = agentRng(w.seed(), cid, w.now(), "hire");
        if (r.uniform() >= chance) continue;
        for (const WorkTask& t : R.work) {
            if (!whenHolds(w, *c, t)) continue;
            asked.insert(c->status.family);
            Character* best = nullptr;
            double bestScore = -1e9;
            for (auto& [wid, h] : w.characters()) {
                if (!person(&h) || h.id == c->id || h.status.family == c->status.family || h.body.stage() != "adult")
                    continue;
                if (hiredFamily(h) != kNone || dist(h.pos, c->pos) > range) continue;
                const double sk = t.skill.empty() ? 0.0 : skillOf(h, t.skill);
                if (sk < t.min) continue;
                auto rel = c->relations.find(h.id);
                const double score = sk + (rel == c->relations.end() ? 0.0 : 0.3 * rel->second.affinity - 0.5 * rel->second.enmity);
                if (score > bestScore) bestScore = score, best = &h;
            }
            if (!best) break;
            Order o;
            o.kind = "work";
            o.task = t.task;
            o.due = w.now() + static_cast<Tick>(t.days) * kTicksPerDay;
            o.price = static_cast<int>(std::lround(perDay * t.days));
            std::string why;
            if (placeOrder(w, *c, *best, o, why))
                trace(w, *c, 'S', "order.hire", {{"who", best->id}, {"task", t.task}});
            break;
        }
    }
}

void ordersTick(World& w) {
    const OrderRules* R = rulesOf(w.content());
    if (!R) return;
    if (w.now() > 0 && w.now() % kTicksPerDay == static_cast<Tick>(R->hireAt())) hireTick(w, *R);
    const Tick period = std::max<Tick>(1, static_cast<Tick>(R->c("period_ticks", 6)));
    if (w.now() == 0 || w.now() % period != 0) return;
    Json* s = w.moduleState("orders").is_object() ? &w.moduleState("orders") : nullptr;
    if (!s || !s->contains("list")) return;
    const Tick keep = static_cast<Tick>(R->c("keep_closed_days", 28)) * kTicksPerDay;
    Json kept = Json::array();
    for (Json& j : (*s)["list"]) {
        Order o = fromJson(j);
        Character* client = w.character(o.client);
        Character* maker = w.character(o.maker);
        if (o.status == "asked" && (!person(maker) || !pendingAsk(w, *maker, o.client)) && w.now() - o.posted > period) {
            o.status = "refused"; // the player let it lapse
        } else if (o.status == "open") {
            if (!person(client) || !person(maker)) {
                o.status = "broken";
            } else if (o.kind == "make" && maker->has(o.item) >= o.n && !maker->controller.isPlayer()) {
                // an NPC maker brings the thing over (walks there, hands it within reach)
                if (dist(maker->pos, client->pos) <= R->c("deliver_range_m", 3.0)) {
                    handOver(w, o, *maker, *client);
                } else if (std::none_of(maker->ai.queue.begin(), maker->ai.queue.end(),
                                        [](const QueuedTask& q) { return q.reason == "trade"; })) {
                    // walks over with it and offers it for the rest (the player's person answers it)
                    Offer of;
                    of.mode = "sell";
                    of.give[o.item] = o.n;
                    if (o.price > o.paid) of.take[coinOf(w.content())] = o.price - o.paid;
                    std::string why;
                    startTrade(w, *maker, *client, of, false, why);
                }
            } else if (o.kind == "work" && w.now() >= o.due) {
                // LR-286: paid for work done on the client's things (acts counted), else broken
                const int acts = maker->deal.contains("hired") ? maker->deal["hired"].value("acts", 0) : 0;
                const bool done = acts >= static_cast<int>(R->c("work_min_acts", 2));
                if (done) {
                    pay(*client, *maker, coinOf(w.content()), o.price - o.paid);
                    o.paid = o.price;
                }
                finish(w, o, *client, *maker, done);
            } else if (w.now() >= o.due) {
                finish(w, o, *client, *maker, false);
            }
        }
        const bool closed = o.status != "asked" && o.status != "open";
        if (!closed || w.now() - o.posted < keep) kept.push_back(toJson(o));
    }
    (*s)["list"] = kept;
}

void installOrders(World& w) { w.addCommandHandler(handle); }

// player_asks: kind order
bool reviseOrder(World& w, int id, int price, Tick due) {
    const OrderRules* R = rulesOf(w.content());
    Json* j = findJson(w, id);
    if (!R || !j) return false;
    Order o = fromJson(*j);
    if (o.status != "asked") return false;
    o.price = std::max(0, price);
    o.advance = static_cast<int>(std::lround(o.price * R->c("advance_share", 0.3)));
    o.due = std::max(due, w.now() + kTicksPerDay / 4);
    save(w, o);
    return true;
}

EntityId hiredFamily(const Character& c) {
    if (!c.deal.is_object()) return kNone;
    if (c.deal.contains("hired") && c.deal["hired"].is_object()) return c.deal["hired"].value("family", kNone);
    // LR-319: a pupil works for the master's household
    if (c.deal.contains("apprentice") && c.deal["apprentice"].is_object()) return c.deal["apprentice"].value("family", kNone);
    return kNone;
}

void hiredActDone(Character& c, EntityId family) {
    if (family == kNone || family == c.status.family || hiredFamily(c) != family) return;
    if (!c.deal.contains("hired")) return; // a pupil's work is not paid by the act
    Json& h = c.deal["hired"];
    h["acts"] = h.value("acts", 0) + 1;
}

std::vector<HireOffer> hireOffers(const World& w, const Character& client, const Character& worker) {
    std::vector<HireOffer> out;
    const OrderRules* R = rulesOf(w.content());
    if (!R || client.id == worker.id) return out;
    for (const WorkTask& t : R->work) {
        if (!whenHolds(w, client, t)) continue;
        if (!t.skill.empty() && skillOf(worker, t.skill) < t.min) continue;
        HireOffer h;
        h.task = t.task;
        h.days = t.days;
        h.price = static_cast<int>(std::lround(R->c("work_price_per_day", 6) * t.days));
        if (!worker.controller.isPlayer()) {
            Order o;
            o.kind = "work";
            o.task = t.task;
            o.price = h.price;
            o.due = w.now() + static_cast<Tick>(t.days) * kTicksPerDay;
            h.chance = orderChance(w, client, worker, o);
        }
        out.push_back(h);
    }
    return out;
}

void payCoins(Character& from, Character& to, int n, const Content& C) { pay(from, to, coinOf(C), n); }

bool orderAskAnswered(World& w, Character& maker, Character& client, const Json& ask, bool accept, std::string& why) {
    return orderAnswered(w, maker, client, ask.value("order", 0), accept, why);
}

} // namespace lr::sim
