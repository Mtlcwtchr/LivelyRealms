#include "sim/outings.hpp"
#include "sim/orders.hpp"
#include "sim/culture.hpp"
// LR-323: the one contract of the sim (orders.hpp): subjects, terms, breach as a deed.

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
#include "sim/pantheon.hpp"
#include "sim/player_asks.hpp"
#include "sim/rules.hpp"
#include "sim/rumors.hpp"
#include "sim/taste.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

struct OrderKind {
    std::vector<Effect> onDone, onBreach;
    // LR-323
    std::string subject, label, act;
    double minSkill = 0.4, pricePerDay = 0.0, priceBase = 0.0, advanceShare = -1.0;
    int lessons = 3, days = 0;
    // loan
    double interest = 0.0, interestPerDay = 0.0, frownAt = 1.05, frownChance = 0.0;
    std::string work, workFrowned, frownTag;
    std::vector<int> amounts;
};

struct SeekRule {
    std::string kind;
    double gap = 0.3, ownMin = 0.05, chance = 0.08, range = 80.0;
    Tick at = 40;
    int coinBelow = 2, amount = 15; // loan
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
    // LR-323
    std::string breachFact = "breach", breachMemory = "contract_broken";
    bool breachRumor = true;
    double breachValence = -0.4;
    std::map<std::string, std::map<std::string, double>> terms;
    std::string oathLaw = "oath";
    double offerShare = 0.8, offerMin = 1, offerKeepCoin = 2;
    std::map<std::string, double> offerTraits;
    Json offerService;
    std::vector<SeekRule> seek;
    double term(const std::string& t, const std::string& k, double def) const {
        auto a = terms.find(t);
        if (a == terms.end()) return def;
        auto b = a->second.find(k);
        return b == a->second.end() ? def : b->second;
    }
    const OrderKind* kind(const std::string& k) const {
        auto it = kinds.find(k);
        return it == kinds.end() ? nullptr : &it->second;
    }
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
        for (const auto& [k, kj] : kinds.items()) {
            if (!kj.is_object()) continue;
            OrderKind ok;
            ok.onDone = effs(kj.value("on_done", Json::array()));
            ok.onBreach = effs(kj.value("on_breach", Json::array()));
            ok.subject = kj.value("subject", k);
            ok.label = kj.value("label", std::string());
            ok.act = kj.value("act", std::string());
            ok.minSkill = kj.value("min_skill", ok.minSkill);
            ok.pricePerDay = kj.value("price_per_day", 0.0);
            ok.priceBase = kj.value("price_base", 0.0);
            ok.advanceShare = kj.value("advance_share", -1.0);
            ok.lessons = std::max(1, kj.value("lessons", ok.lessons));
            ok.days = kj.value("days", 0);
            ok.interest = kj.value("interest", 0.0);
            ok.interestPerDay = kj.value("interest_per_day", 0.0);
            ok.work = kj.value("work", std::string());
            ok.workFrowned = kj.value("work_frowned", std::string());
            ok.frownTag = kj.value("frown_tag", std::string());
            ok.frownAt = kj.value("frown_at", ok.frownAt);
            ok.frownChance = kj.value("frown_chance", 0.0);
            for (const Json& a : kj.value("amounts", Json::array()))
                if (a.is_number_integer()) ok.amounts.push_back(a.get<int>());
            r->kinds[k] = std::move(ok);
        }
        const Json br = j.value("breach", Json::object());
        r->breachFact = br.value("fact", r->breachFact);
        r->breachMemory = br.value("memory", r->breachMemory);
        r->breachRumor = br.value("rumor", r->breachRumor);
        r->breachValence = br.value("valence", r->breachValence);
        const Json termsJ = j.value("terms", Json::object()); // a named copy: items() of a temporary dangles
        for (const auto& [t, tj] : termsJ.items()) {
            r->terms[t] = nums(tj);
            if (t == "oath" && tj.is_object() && tj.contains("law") && tj["law"].is_string()) r->oathLaw = tj["law"].get<std::string>();
        }
        const Json of = j.value("offers", Json::object());
        r->offerShare = of.value("share", r->offerShare);
        r->offerMin = of.value("min", r->offerMin);
        r->offerKeepCoin = of.value("keep_coin", r->offerKeepCoin);
        r->offerTraits = nums(of.value("traits", Json::object()));
        r->offerService = of.value("service", Json());
        for (const Json& sj : j.value("seek", Json::array())) {
            if (!sj.is_object()) continue;
            SeekRule x;
            x.kind = sj.value("kind", std::string());
            x.gap = sj.value("gap", x.gap);
            x.ownMin = sj.value("own_min", x.ownMin);
            x.chance = sj.value("chance_per_day", x.chance);
            x.range = sj.value("range_m", x.range);
            x.at = static_cast<Tick>(sj.value("at_tick", 40));
            x.coinBelow = sj.value("coin_below", x.coinBelow);
            x.amount = sj.value("amount", x.amount);
            if (!x.kind.empty()) r->seek.push_back(x);
        }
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
            {"due", o.due},       {"status", o.status}, {"wish", o.wish}, {"skill", o.skill},
            {"about", o.about},   {"terms", o.terms},     {"acts", o.acts},     {"parent", o.parent}};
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
    o.skill = j.value("skill", std::string());
    o.about = j.value("about", kNone);
    if (const auto it = j.find("terms"); it != j.end() && it->is_array()) o.terms = *it;
    o.acts = j.value("acts", 0);
    o.parent = j.value("parent", 0);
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

// What was really paid (up to what `from` has).
int pay(Character& from, Character& to, const std::string& coin, int n) {
    if (n <= 0) return 0;
    const int k = std::min(n, from.has(coin));
    if (k <= 0) return 0;
    from.inventory[coin] -= k;
    if (from.inventory[coin] <= 0) from.inventory.erase(coin);
    to.inventory[coin] += k;
    return k;
}

// The rest of a price: what the client cannot pay it owes the maker.
void payRest(Character& client, Character& maker, const std::string& coin, int n) {
    if (n <= 0) return;
    const int k = pay(client, maker, coin, n);
    if (k < n) client.relations[maker.id].debt += n - k;
}

int moveItem(Character& from, Character& to, const std::string& item, int n) {
    const int k = std::min(n, from.has(item));
    if (k <= 0 || item.empty()) return 0;
    from.inventory[item] -= k;
    if (from.inventory[item] <= 0) from.inventory.erase(item);
    to.inventory[item] += k;
    return k;
}

int openCount(const World& w, EntityId maker) {
    int n = 0;
    for (const Order& o : ordersOf(w, maker)) n += o.maker == maker && o.status == "open";
    return n;
}

std::string subj(const World& w, const Order& o) { return contractSubject(w.content(), o.kind); }

Json traceOf(const Order& o) {
    Json t = {{"order", o.id}, {"kind", o.kind}, {"item", o.item}, {"task", o.task}, {"n", o.n}, {"price", o.price}};
    if (!o.skill.empty()) t["skill"] = o.skill;
    return t;
}

int nextId(World& w) {
    Json& s = stateOf(w);
    const int id = s["next"].get<int>();
    s["next"] = id + 1;
    return id;
}

std::string teachAct(const OrderRules* R, const Order& o) {
    const OrderKind* k = R ? R->kind(o.kind) : nullptr;
    const std::string act = k && !k->act.empty() ? k->act : "teach_skill";
    return act + "#skill=" + o.skill;
}

std::string termType(const Json& t) { return t.is_object() ? t.value("t", std::string()) : std::string(); }

const Json* termOf(const Order& o, const std::string& type) {
    for (const Json& t : o.terms)
        if (termType(t) == type) return &t;
    return nullptr;
}

std::string termWhen(const OrderRules* R, const Json& t) {
    if (t.contains("when") && t["when"].is_string()) return t["when"].get<std::string>();
    return R && R->term("item", "advance", 0.0) > 0.5 ? "advance" : "done";
}

// The client's things promised at `when` (advance | done).
bool termItemsReady(const OrderRules* R, const Order& o, const Character& client, const std::string& when) {
    for (const Json& t : o.terms)
        if (termType(t) == "item" && termWhen(R, t) == when && client.has(t.value("item", std::string())) < t.value("n", 1))
            return false;
    return true;
}

void payTermItems(const OrderRules* R, const Order& o, Character& client, Character& maker, const std::string& when) {
    for (const Json& t : o.terms)
        if (termType(t) == "item" && termWhen(R, t) == when) moveItem(client, maker, t.value("item", std::string()), t.value("n", 1));
}

// The Power sworn by: the term's own, else the first god of the maker's faith.
std::string oathBy(const World& w, const Character& maker, const Json& t) {
    const std::string by = t.value("by", std::string());
    if (!by.empty()) return by;
    const auto gods = godsOf(w, maker);
    return gods.empty() ? std::string() : gods.front();
}

// A broken contract is a deed: the world's truth (fact), the client's memory of it
// (amends weighs and settles it as any wrong), a rumour the client starts.
void breachDeed(World& w, const OrderRules& R, const Order& o, Character& client, Character& maker) {
    Fact f;
    f.pred = R.breachFact;
    f.roles["doer"] = maker.id;
    f.roles["victim"] = client.id;
    if (client.status.family != kNone) f.roles["victim_family"] = client.status.family;
    f.place = maker.pos;
    f.tags = {"deed", "breach", o.kind};
    if (subj(w, o) == "loan") {
        if (o.n > o.paid) f.goods[coinOf(w.content())] += o.n - o.paid; // what was not given back
    } else if (o.paid > 0) {
        f.goods[coinOf(w.content())] += o.paid;
    }
    if (subj(w, o) == "keep" && !o.item.empty()) f.goods[o.item] += o.n;
    const EntityId fact = w.addFact(f).id;
    MemoryEntry m{0, R.breachMemory, {maker.id}, kNone, R.breachValence, 0.0, "seen", 1.0};
    m.fact = fact;
    m.goods = f.goods;
    w.remember(client, std::move(m));
    if (R.breachRumor) rumorOfFact(w, fact, client.id);
}

// LR-323 loan: the borrower (client) is the one bound; the lender (maker) gives the coin.
bool clientBound(const World& w, const Order& o) { return subj(w, o) == "loan"; }

int loanRepay(const OrderRules* R, const World& w, const Order& o) {
    const OrderKind* k = R ? R->kind(o.kind) : nullptr;
    const double days = static_cast<double>(std::max<Tick>(1, (o.due - w.now() + kTicksPerDay / 2) / kTicksPerDay));
    const double rate = k ? k->interest + k->interestPerDay * days : 0.0;
    return std::max(o.price, static_cast<int>(std::lround(o.price * (1.0 + rate))));
}

// The work a loan is a deed of: the open one, or the secret one where the lender's faith frowns on usury.
bool usuryFrowned(const World& w, const OrderKind& k, const Character& lender) {
    return !k.frownTag.empty() && faithLegalMult(w, lender, k.frownTag) >= k.frownAt;
}

// Taken: the advance and the terms due now change hands, an NPC maker sets to work.
bool open(World& w, Order& o, Character& client, Character& maker, std::string& why) {
    const OrderRules* R = rulesOf(w.content());
    const std::string coin = coinOf(w.content());
    const std::string s = subj(w, o);
    if (client.has(coin) < o.advance) return why = "no_means", false;
    if (!termItemsReady(R, o, client, "advance")) return why = "no_terms", false;
    const Json* pledge = termOf(o, "pledge");
    Character& bound = s == "loan" ? client : maker;   // who promises (and pledges)
    Character& owed = s == "loan" ? maker : client;
    if (pledge && bound.has(pledge->value("item", std::string())) < pledge->value("n", 1)) return why = "no_pledge", false;
    if (s == "keep" && client.has(o.item) < o.n) return why = "no_" + o.item, false;
    if (s == "loan" && maker.has(coin) < o.price) return why = "no_means", false;
    o.status = "open";
    o.paid = std::min(o.advance, o.paid + pay(client, maker, coin, o.advance));
    payTermItems(R, o, client, maker, "advance");
    if (pledge) moveItem(bound, owed, pledge->value("item", std::string()), pledge->value("n", 1)); // held until done
    if (s == "loan") {
        // the lender gives the coin; every loan is a deed of its work (a secret one where usury is a sin)
        pay(maker, client, coin, o.price);
        o.paid = 0;   // given back so far
        if (const OrderKind* k = R ? R->kind(o.kind) : nullptr) {
            const std::string work = usuryFrowned(w, *k, maker) && !k->workFrowned.empty() ? k->workFrowned : k->work;
            if (!work.empty()) workDeed(w, maker, client, work, "loan", 1, coin);
        }
    }
    if (s == "keep") moveItem(client, maker, o.item, o.n);
    if (s == "work") // LR-286: the hand works for the client's household until the due day
        maker.deal["hired"] = {{"family", client.status.family}, {"order", o.id}, {"acts", 0}};
    if (!maker.controller.isPlayer()) {
        // a maker who has the thing already brings it; else sets to make it
        std::string task;
        EntityId at = kNone;
        if (s == "make") task = maker.has(o.item) >= o.n ? "" : o.via;
        else if (s == "work") task = o.task, at = client.id;
        else if (s == "teach") task = teachAct(R, o), at = client.id;
        if (!task.empty())
            maker.ai.queue.push_back(QueuedTask{task, at, 0.72, w.now(), std::max<Tick>(1, o.due - w.now()), "order",
                                                "order:" + std::to_string(o.id)});
    }
    Json t = traceOf(o);
    t["who"] = client.id;
    trace(w, maker, 'S', "order.taken", t);
    t["who"] = maker.id;
    trace(w, client, 'S', "order.taken", t);
    return true;
}

// A service owed in return: a contract the other way, agreed already (open at once).
void openService(World& w, const Order& o, const Json& t, Character& client, Character& maker) {
    Order x;
    x.kind = t.value("kind", std::string("work"));
    if (contractSubject(w.content(), x.kind).empty()) return;
    x.id = nextId(w);
    x.client = maker.id;   // the maker of this one is served
    x.maker = client.id;
    x.item = t.value("item", std::string());
    x.n = std::max(1, t.value("n", 1));
    x.task = t.value("task", std::string());
    x.skill = t.value("skill", std::string());
    x.posted = w.now();
    x.due = w.now() + static_cast<Tick>(std::max(1, t.value("days", 1))) * kTicksPerDay;
    x.parent = o.id;
    if (contractSubject(w.content(), x.kind) == "make") x.via = producerOf(w, client, x.item);
    std::string why;
    if (open(w, x, maker, client, why)) save(w, x);
}

void finish(World& w, Order& o, Character& client, Character& maker, bool done) {
    const OrderRules* R = rulesOf(w.content());
    o.status = done ? "done" : "broken";
    if (maker.deal.is_object() && maker.deal.contains("hired") && maker.deal["hired"].value("order", 0) == o.id)
        maker.deal.erase("hired");
    // who promised (the maker; a loan's borrower) and to whom
    const bool loan = clientBound(w, o);
    Character& bound = loan ? client : maker;
    Character& owed = loan ? maker : client;
    if (R)
        if (const OrderKind* k = R->kind(o.kind))
            applyEffectList(w, bound, done ? k->onDone : k->onBreach, nullptr, &owed, nullptr);
    const Json* pledge = termOf(o, "pledge");
    if (done) {
        payTermItems(R, o, client, maker, "done");
        if (pledge) moveItem(owed, bound, pledge->value("item", std::string()), pledge->value("n", 1));
        for (const Json& t : o.terms)
            if (termType(t) == "service") openService(w, o, t, client, maker);
    } else {
        if (loan) {
            if (o.n > o.paid) client.relations[maker.id].debt += o.n - o.paid; // the loan still owed
        } else if (o.paid > 0) {
            maker.relations[client.id].debt += o.paid; // the advance is owed back
        }
        if (const Json* oath = termOf(o, "oath")) {
            Breach b;
            b.law = R ? R->oathLaw : "oath";
            b.doer = bound.id;
            b.victim = owed.id;
            b.weight = R ? R->term("oath", "weight", 1.0) : 1.0;
            b.sworn = oathBy(w, bound, *oath);
            b.why = "contract";
            reportBreach(w, b);
        }
        if (R) breachDeed(w, *R, o, owed, bound);
        else w.remember(owed, MemoryEntry{0, "order_broken", {bound.id}, kNone, -0.4, 0.0, "seen", 1.0});
    }
    Json t = traceOf(o);
    t["who"] = client.id;
    trace(w, maker, 'S', done ? "order.done" : "order.broken", t);
    t["who"] = maker.id;
    trace(w, client, 'S', done ? "order.done" : "order.broken", t);
    // LR-273: the client weighs the made thing by its taste and what it asked for
    if (done && o.kind == "make" && !client.controller.isPlayer()) tasteOnOrder(w, client, maker, o.item, o.wish);
    // LR-322: an order made and handed over is a deed of the maker's work
    if (done && o.kind == "make") workAfterOrder(w, maker, client, o.item, o.n);
}

// The thing handed over within reach (make, give): the rest paid, the contract done.
bool handOver(World& w, Order& o, Character& maker, Character& client) {
    if (maker.has(o.item) < o.n) return false;
    moveItem(maker, client, o.item, o.n);
    payRest(client, maker, coinOf(w.content()), o.price - o.paid);
    o.paid = o.price;
    finish(w, o, client, maker, true);
    return true;
}

// keep: the kept thing given back at the due day; the keeper paid the rest.
bool giveBack(World& w, Order& o, Character& maker, Character& client) {
    if (maker.has(o.item) < o.n) return false;
    moveItem(maker, client, o.item, o.n);
    payRest(client, maker, coinOf(w.content()), o.price - o.paid);
    o.paid = o.price;
    finish(w, o, client, maker, true);
    return true;
}

int playerOf(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

int defaultDays(const OrderRules* R, const std::string& kind, const std::string& s) {
    if (R)
        if (const OrderKind* k = R->kind(kind); k && k->days > 0) return k->days;
    return static_cast<int>(R ? R->c(s == "work" ? "work_days" : "due_days", 3) : 3);
}

Order orderFromArgs(const World& w, const Character& client, const Character& maker, const Json& a) {
    const OrderRules* R = rulesOf(w.content());
    Order o;
    o.kind = a.value("kind", std::string("make"));
    o.client = client.id;
    o.maker = maker.id;
    o.item = a.value("item", std::string());
    o.task = a.value("task", std::string());
    o.skill = a.value("skill", std::string());
    o.about = a.value("about", kNone);
    o.n = std::max(1, a.value("n", 1));
    if (const auto it = a.find("terms"); it != a.end() && it->is_array()) o.terms = *it;
    if (const auto it = a.find("wish"); it != a.end() && it->is_array())
        for (const Json& x : *it)
            if (x.is_string()) o.wish.push_back(x.get<std::string>());
    const int days = std::max(1, a.value("days", defaultDays(R, o.kind, contractSubject(w.content(), o.kind))));
    o.due = w.now() + static_cast<Tick>(days) * kTicksPerDay;
    o.price = a.value("price", -1);
    if (o.price < 0) o.price = static_cast<int>(std::lround(contractWorth(w, client, maker, o)));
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
        if (subj(w, o) == "make") o.via = producerOf(w, *maker, o.item);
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
    const std::string sj = subj(w, o);
    if (sj.empty()) return 0.0;
    if (sj == "make" && o.via.empty() && maker.has(o.item) < o.n) return 0.0; // cannot make it
    if ((sj == "give") && maker.has(o.item) < o.n) return 0.0;                  // has none to give
    if (sj == "teach") {
        const OrderKind* k = R->kind(o.kind);
        const double ts = skillOf(maker, o.skill);
        if (o.skill.empty() || ts < (k ? k->minSkill : 0.4) || ts <= skillOf(client, o.skill)) return 0.0;
    }
    const Json* pledge = termOf(o, "pledge");
    const Character& bound = sj == "loan" ? client : maker;
    if (pledge && bound.has(pledge->value("item", std::string())) < pledge->value("n", 1)) return 0.0;
    if (sj == "loan" && maker.has(coinOf(w.content())) < o.price) return 0.0;   // has not that much
    // LR-323: the coin and the terms against what the subject is worth to the maker
    const double worth = contractWorth(w, client, maker, o);
    const double offered = (sj == "loan" ? std::max(o.n, loanRepay(R, w, o)) : o.price) + termsWorth(w, client, maker, o.terms);
    const double ratio = offered / std::max(1.0, worth);
    double p = R->ch("base", 0.4) + R->ch("price_k", 0.5) * (ratio - 1.0);
    auto rel = maker.relations.find(client.id);
    if (rel != maker.relations.end()) {
        p += R->ch("affinity", 0.25) * rel->second.affinity;
        p += R->ch("trust", 0.2) * rel->second.trust;
        p -= R->ch("enmity", 0.4) * rel->second.enmity;
    }
    p += R->ch("busy_per_order", -0.15) * openCount(w, maker.id);
    for (const Json& t : o.terms) p += R->term(termType(t), "chance", 0.0);
    if (sj == "loan")
        if (const OrderKind* k = R->kind(o.kind); k && usuryFrowned(w, *k, maker)) p += k->frownChance; // a sin to it
    if (sj == "work") {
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
    const std::string sj = subj(w, o);
    if (sj.empty()) return why = "no_kind", false;
    if ((sj == "make" || sj == "give" || sj == "keep") && !w.content().items.count(o.item)) return why = "no_item", false;
    if (sj == "work" && !w.content().task(o.task) && !w.content().interaction(o.task)) return why = "no_task", false;
    if (sj == "teach" && (o.skill.empty() || !w.content().knowledge.count(o.skill))) return why = "no_skill", false;
    if (sj == "silence" && o.about == kNone) return why = "no_fact", false;
    if (sj == "loan" && o.price <= 0) return why = "no_amount", false;
    if (sj == "keep" && client.has(o.item) < o.n) return why = "no_" + o.item, false;
    for (const Json& t : o.terms) {
        const std::string tt = termType(t);
        if (tt != "item" && tt != "service" && tt != "pledge" && tt != "oath") return why = "bad_term", false;
        if ((tt == "item" || tt == "pledge") && !w.content().items.count(t.value("item", std::string())))
            return why = "bad_term", false;
        if (tt == "service" && contractSubject(w.content(), t.value("kind", std::string("work"))).empty())
            return why = "bad_term", false;
    }
    const std::string coin = coinOf(w.content());
    const OrderKind* K = R->kind(o.kind);
    const double share = K && K->advanceShare >= 0.0 ? K->advanceShare : R->c("advance_share", 0.3);
    o.advance = sj == "loan" ? 0 : static_cast<int>(std::lround(o.price * share));
    if (sj == "loan") {
        o.item = coin;
        if (o.n <= 1) o.n = loanRepay(R, w, o);
    }
    if (client.has(coin) < o.advance) return why = "no_means", false;
    if (!termItemsReady(R, o, client, "advance")) return why = "no_terms", false;
    if (sj == "make" && !maker.controller.isPlayer()) o.via = producerOf(w, maker, o.item);
    o.id = nextId(w);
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
        if (!o.terms.empty()) a["terms"] = o.terms; // LR-323
        postAsk(w, maker, client, "order", a);
        return true;
    }
    // an NPC maker answers by its own weights (the player sees the chance before asking)
    const double p = orderChance(w, client, maker, o);
    Rng r = agentRng(w.seed(), maker.id, w.now(), "order:" + std::to_string(client.id));
    std::string why2;
    if (r.uniform() < p && open(w, o, client, maker, why2)) {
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
        if (!open(w, o, client, maker, why)) return false;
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
    const std::string sj = subj(w, o);
    if (sj == "loan") { // LR-323: the borrower gives the loan back (all it can of the rest)
        Character& borrower = maker;
        Character* lender = w.character(o.maker);
        if (o.status != "open" || o.client != borrower.id || !person(lender)) return why = "no_order", false;
        const int k = pay(borrower, *lender, coinOf(w.content()), o.n - o.paid);
        if (k <= 0) return why = "no_means", false;
        o.paid += k;
        if (o.paid >= o.n) finish(w, o, borrower, *lender, true);
        save(w, o);
        return true;
    }
    if (o.status != "open" || o.maker != maker.id || (sj != "make" && sj != "give" && sj != "keep")) return why = "no_order", false;
    Character* client = w.character(o.client);
    if (!person(client)) return why = "no_client", false;
    const OrderRules* R = rulesOf(w.content());
    if (dist(maker.pos, client->pos) > (R ? R->c("deliver_range_m", 3.0) : 3.0) * 2.0) return why = "out_of_range", false;
    if (!(sj == "keep" ? giveBack(w, o, maker, *client) : handOver(w, o, maker, *client))) return why = "no_" + o.item, false;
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
        const std::string sj = subj(w, o);
        if (o.status != "open" || (sj != "make" && sj != "give") || o.maker != maker.id || o.client != client.id || o.item != item ||
            n < o.n)
            continue;
        o.paid = o.price;
        finish(w, o, client, maker, true);
        if (Json* jj = findJson(w, o.id)) *jj = toJson(o); // finish may have added a service (the list grew)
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

// LR-323: once a day a grown person may look for a teacher of a skill it works at,
// one nearby (not of its household) who is much better at it: a teach contract asked
// (an NPC teacher answers by its weights, the player's person by the player).
// LR-323: once a day one with (almost) no coin may ask a loan of the richest nearby (not of its
// household): an NPC lender answers by its weights, the player's person by the player.
static void seekLoanTick(World& w, const OrderRules& R, const SeekRule& sr) {
    const std::string coin = coinOf(w.content());
    std::set<EntityId> busy;
    if (const Json& st = w.moduleState("orders"); st.is_object() && st.contains("list"))
        for (const Json& j : st["list"]) {
            const std::string status = j.value("status", std::string());
            if ((status == "asked" || status == "open") && contractSubject(w.content(), j.value("kind", std::string())) == "loan")
                busy.insert(j.value("client", kNone));
        }
    std::vector<EntityId> needy;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && !c.controller.isPlayer() && c.body.stage() == "adult" && !busy.count(id) && c.has(coin) < sr.coinBelow)
            needy.push_back(id);
    for (EntityId nid : needy) {
        Rng r = agentRng(w.seed(), nid, w.now(), "seek:" + sr.kind);
        if (r.uniform() >= sr.chance) continue;
        Character* c = w.character(nid);
        if (!c) continue;
        Character* best = nullptr;
        for (auto& [hid, h] : w.characters()) {
            if (!person(&h) || h.id == c->id || h.body.stage() != "adult" || h.has(coin) < 2 * sr.amount) continue;
            if (h.status.family != kNone && h.status.family == c->status.family) continue;
            if (dist(h.pos, c->pos) > sr.range) continue;
            if (!best || h.has(coin) > best->has(coin)) best = &h;
        }
        if (!best) continue;
        Order o;
        o.kind = sr.kind;
        o.price = sr.amount;
        o.due = w.now() + static_cast<Tick>(contractDays(w.content(), sr.kind)) * kTicksPerDay;
        std::string why;
        if (placeOrder(w, *c, *best, o, why)) trace(w, *c, 'S', "order.seek", {{"who", best->id}, {"kind", sr.kind}, {"price", sr.amount}});
    }
}

static void seekTick(World& w, const OrderRules& R, const SeekRule& sr) {
    const OrderKind* K = R.kind(sr.kind);
    if (!K || K->subject != "teach") return;
    std::set<EntityId> busy;
    if (const Json& st = w.moduleState("orders"); st.is_object() && st.contains("list"))
        for (const Json& j : st["list"]) {
            const std::string status = j.value("status", std::string());
            if ((status == "asked" || status == "open") && contractSubject(w.content(), j.value("kind", std::string())) == "teach")
                busy.insert(j.value("client", kNone));
        }
    std::vector<EntityId> learners;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && !c.controller.isPlayer() && c.body.stage() == "adult" && !busy.count(id)) learners.push_back(id);
    for (EntityId lid : learners) {
        Rng r = agentRng(w.seed(), lid, w.now(), "seek:" + sr.kind);
        if (r.uniform() >= sr.chance) continue;
        Character* c = w.character(lid);
        if (!c) continue;
        Character* best = nullptr;
        std::string bestSkill;
        double bestScore = 0.0;
        for (auto& [hid, h] : w.characters()) {
            if (!person(&h) || h.id == c->id || h.body.stage() != "adult") continue;
            if (h.status.family != kNone && h.status.family == c->status.family) continue; // kin teach for nothing
            if (dist(h.pos, c->pos) > sr.range) continue;
            for (const auto& [sk, own] : c->skills) {
                if (own < sr.ownMin) continue;
                const double ts = skillOf(h, sk);
                if (ts < K->minSkill || ts < own + sr.gap) continue;
                auto rel = c->relations.find(h.id);
                const double score = (ts - own) + (rel == c->relations.end() ? 0.0 : 0.3 * rel->second.affinity - 0.5 * rel->second.enmity);
                if (score > bestScore) bestScore = score, best = &h, bestSkill = sk;
            }
        }
        if (!best) continue;
        Order o;
        o.kind = sr.kind;
        o.skill = bestSkill;
        o.client = c->id;
        o.maker = best->id;
        o.due = w.now() + static_cast<Tick>(std::max(1, K->days > 0 ? K->days : 3)) * kTicksPerDay;
        o.price = static_cast<int>(std::lround(contractWorth(w, *c, *best, o)));
        std::string why;
        if (placeOrder(w, *c, *best, o, why)) trace(w, *c, 'S', "order.seek", {{"who", best->id}, {"kind", sr.kind}, {"skill", bestSkill}});
    }
}

void ordersTick(World& w) {
    const OrderRules* R = rulesOf(w.content());
    if (!R) return;
    if (w.now() > 0 && w.now() % kTicksPerDay == static_cast<Tick>(R->hireAt())) hireTick(w, *R);
    for (const SeekRule& sr : R->seek)
        if (w.now() > 0 && w.now() % kTicksPerDay == sr.at) {
            if (contractSubject(w.content(), sr.kind) == "loan") seekLoanTick(w, *R, sr);
            else seekTick(w, *R, sr);
        }
    const Tick period = std::max<Tick>(1, static_cast<Tick>(R->c("period_ticks", 6)));
    if (w.now() == 0 || w.now() % period != 0) return;
    Json* s = w.moduleState("orders").is_object() ? &w.moduleState("orders") : nullptr;
    if (!s || !s->contains("list")) return;
    const Tick keep = static_cast<Tick>(R->c("keep_closed_days", 28)) * kTicksPerDay;
    const std::string coin = coinOf(w.content());
    // a copy: a contract done may open a service (the list grows while we walk it)
    const Json list = (*s)["list"];
    std::set<int> seen;
    Json kept = Json::array();
    for (const Json& j : list) {
        Order o = fromJson(j);
        seen.insert(o.id);
        Character* client = w.character(o.client);
        Character* maker = w.character(o.maker);
        const std::string sj = subj(w, o);
        if (o.status == "asked" && (!person(maker) || !pendingAsk(w, *maker, o.client)) && w.now() - o.posted > period) {
            o.status = "refused"; // the player let it lapse
        } else if (o.status == "open") {
            if (!person(client) || !person(maker)) {
                o.status = "broken";
            } else if ((sj == "make" || sj == "give") && maker->has(o.item) >= o.n && !maker->controller.isPlayer()) {
                // an NPC maker brings the thing over (walks there, hands it within reach)
                if (dist(maker->pos, client->pos) <= R->c("deliver_range_m", 3.0)) {
                    handOver(w, o, *maker, *client);
                } else if (std::none_of(maker->ai.queue.begin(), maker->ai.queue.end(),
                                        [](const QueuedTask& q) { return q.reason == "trade"; })) {
                    // walks over with it and offers it for the rest (the player's person answers it)
                    Offer of;
                    of.mode = "sell";
                    of.give[o.item] = o.n;
                    if (o.price > o.paid) of.take[coin] = o.price - o.paid;
                    std::string why;
                    startTrade(w, *maker, *client, of, false, why);
                }
            } else if (sj == "work" && w.now() >= o.due) {
                // LR-286: paid for work done on the client's things (acts counted), else broken
                const int acts = maker->deal.contains("hired") ? maker->deal["hired"].value("acts", 0) : 0;
                const bool done = acts >= static_cast<int>(R->c("work_min_acts", 2));
                if (done) {
                    payRest(*client, *maker, coin, o.price - o.paid);
                    o.paid = o.price;
                }
                finish(w, o, *client, *maker, done);
            } else if (sj == "teach" && o.acts >= (R->kind(o.kind) ? R->kind(o.kind)->lessons : 3)) {
                // LR-323: the lessons given: the rest paid, done (even before the due day)
                payRest(*client, *maker, coin, o.price - o.paid);
                o.paid = o.price;
                finish(w, o, *client, *maker, true);
            } else if (sj == "keep" && w.now() >= o.due) {
                // the kept thing comes back at the due day; gone = the trust broken
                if (!giveBack(w, o, *maker, *client)) finish(w, o, *client, *maker, false);
            } else if (sj == "loan" && w.now() >= o.due) {
                // LR-323: an NPC borrower gives back what it can; the player's person by its own
                // hand (order_deliver) before the day. Short of it = broken, the rest a debt.
                if (!client->controller.isPlayer()) o.paid += pay(*client, *maker, coin, o.n - o.paid);
                finish(w, o, *client, *maker, o.paid >= o.n);
            } else if (sj == "silence" && w.now() >= o.due) {
                payRest(*client, *maker, coin, o.price - o.paid); // kept quiet the whole time
                o.paid = o.price;
                finish(w, o, *client, *maker, true);
            } else if (w.now() >= o.due) {
                finish(w, o, *client, *maker, false);
            } else if (sj == "teach" && !maker->controller.isPlayer() &&
                       std::none_of(maker->ai.queue.begin(), maker->ai.queue.end(), [&](const QueuedTask& q) {
                           return q.source == "order:" + std::to_string(o.id);
                       })) {
                // the next lesson
                maker->ai.queue.push_back(QueuedTask{teachAct(R, o), client->id, 0.7, w.now(),
                                                     std::max<Tick>(1, o.due - w.now()), "order",
                                                     "order:" + std::to_string(o.id)});
            }
        }
        const bool closed = o.status != "asked" && o.status != "open";
        if (!closed || w.now() - o.posted < keep) kept.push_back(toJson(o));
    }
    for (const Json& j : (*s)["list"]) // services opened while we walked
        if (!seen.count(j.value("id", 0))) kept.push_back(j);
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
    const OrderKind* K = R->kind(o.kind);
    o.advance = static_cast<int>(std::lround(o.price * (K && K->advanceShare >= 0.0 ? K->advanceShare : R->c("advance_share", 0.3))));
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

// --- LR-323: the contract -------------------------------------------------------------------

std::string contractSubject(const Content& C, const std::string& kind) {
    static const std::set<std::string> known = {"make", "give", "work", "teach", "keep", "silence", "loan"};
    const OrderRules* R = rulesOf(C);
    if (!R) return kind == "make" || kind == "work" ? kind : std::string();
    const OrderKind* k = R->kind(kind);
    if (!k) return kind == "make" || kind == "work" ? kind : std::string();
    return known.count(k->subject) ? k->subject : std::string();
}

int contractDays(const Content& C, const std::string& kind) {
    return std::max(1, defaultDays(rulesOf(C), kind, contractSubject(C, kind)));
}

std::vector<int> loanAmounts(const Content& C, const std::string& kind) {
    const OrderRules* R = rulesOf(C);
    const OrderKind* k = R ? R->kind(kind) : nullptr;
    return k ? k->amounts : std::vector<int>{};
}

int loanRepayOf(const World& w, const Order& o) { return loanRepay(rulesOf(w.content()), w, o); }

double contractWorth(const World& w, const Character& client, const Character& maker, const Order& o) {
    const OrderRules* R = rulesOf(w.content());
    const std::string sj = contractSubject(w.content(), o.kind);
    const OrderKind* K = R ? R->kind(o.kind) : nullptr;
    const double days = static_cast<double>(std::max<Tick>(1, (o.due - w.now() + kTicksPerDay / 2) / kTicksPerDay));
    const double perDay = K && K->pricePerDay > 0.0 ? K->pricePerDay : (R ? R->c("work_price_per_day", 6) : 6.0);
    if (sj == "make" || sj == "give") return o.item.empty() ? 0.0 : askingPrice(w, maker, client, o.item, o.n);
    if (sj == "work") return perDay * days;
    if (sj == "teach") return perDay * days * (0.5 + skillOf(maker, o.skill));
    if (sj == "keep") return perDay * days;
    if (sj == "silence") return (K ? K->priceBase : 0.0) + (K && K->pricePerDay > 0.0 ? K->pricePerDay * days : 0.0);
    if (sj == "loan") return o.price * (1.0 + (K ? K->interest + K->interestPerDay * days : 0.0));
    return 0.0;
}

double termsWorth(const World& w, const Character& client, const Character& maker, const Json& terms) {
    const OrderRules* R = rulesOf(w.content());
    double v = 0.0;
    if (!terms.is_array()) return v;
    for (const Json& t : terms) {
        const std::string tt = termType(t);
        if (tt == "item") v += baseValue(w.content(), t.value("item", std::string())) * t.value("n", 1);
        if (tt == "service") {
            Order x;
            x.kind = t.value("kind", std::string("work"));
            x.item = t.value("item", std::string());
            x.n = std::max(1, t.value("n", 1));
            x.task = t.value("task", std::string());
            x.skill = t.value("skill", std::string());
            x.due = w.now() + static_cast<Tick>(std::max(1, t.value("days", 1))) * kTicksPerDay;
            v += contractWorth(w, maker, client, x) * (R ? R->term("service", "value_share", 1.0) : 1.0);
        }
    }
    return v;
}

Json offerFor(const World& w, const Character& asker, const Character& other, double worth) {
    (void)other;
    const OrderRules* R = rulesOf(w.content());
    if (!R || worth <= 0.0) return Json::object();
    double share = R->offerShare;
    for (const auto& [t, k] : R->offerTraits)
        if (asker.hasTrait(t)) share += k;
    const int want = static_cast<int>(std::lround(worth * std::max(0.0, share)));
    if (want < static_cast<int>(R->offerMin)) return Json::object();
    const std::string coin = coinOf(w.content());
    if (asker.has(coin) - static_cast<int>(R->offerKeepCoin) >= want) return {{"coin", want}};
    // no coin to spare: a thing it has plenty of, worth about as much
    std::string best;
    int bestN = 0;
    double bestV = 0.0;
    for (const auto& [item, n] : asker.inventory) {
        if (item == coin || n < 2) continue;
        const double v = baseValue(w.content(), item);
        if (v <= 0.0) continue;
        const int k = std::min(n / 2, static_cast<int>(std::ceil(want / v)));
        if (k >= 1 && k * v > bestV) best = item, bestN = k, bestV = k * v;
    }
    if (!best.empty()) return {{"item", best}, {"n", bestN}};
    if (R->offerService.is_object() && !R->offerService.empty()) return {{"service", R->offerService}};
    return Json::object();
}

double helpWorth(const World& w) {
    const OrderRules* R = rulesOf(w.content());
    return R ? R->c("work_price_per_day", 6) : 0.0;
}

namespace {

Json offerTerms(const Json& offer) {
    Json t = Json::array();
    if (!offer.is_object()) return t;
    if (offer.contains("item")) t.push_back({{"t", "item"}, {"item", offer["item"]}, {"n", offer.value("n", 1)}, {"when", "done"}});
    if (offer.contains("service") && offer["service"].is_object()) {
        Json s = offer["service"];
        s["t"] = "service";
        t.push_back(s);
    }
    return t;
}

} // namespace

double contractConsentBonus(const World& w, const Character& actor, const Character& target, const std::string& actId) {
    const Json* st = w.moduleState("orders");
    if (!st || !st->is_object() || !st->contains("list") || actId.find('#') == std::string::npos) return 0.0;
    const OrderRules* R = rulesOf(w.content());
    for (const Json& j : (*st)["list"]) {
        if (j.value("status", std::string()) != "open" || j.value("maker", kNone) != actor.id || j.value("client", kNone) != target.id)
            continue;
        const Order o = fromJson(j);
        if (contractSubject(w.content(), o.kind) == "teach" && teachAct(R, o) == actId) return R ? R->c("consent_bonus", 0.45) : 0.45;
    }
    return 0.0;
}

void contractActDone(World& w, Character& c, const std::string& actId, Character* target) {
    if (!target || actId.find('#') == std::string::npos) return;
    const Json* cs = static_cast<const World&>(w).moduleState("orders");
    if (!cs || !cs->is_object() || !cs->contains("list")) return;
    Json& st = w.moduleState("orders");
    const OrderRules* R = rulesOf(w.content());
    for (Json& j : st["list"]) {
        if (j.value("status", std::string()) != "open" || j.value("maker", kNone) != c.id || j.value("client", kNone) != target->id)
            continue;
        const Order o = fromJson(j);
        if (contractSubject(w.content(), o.kind) != "teach" || teachAct(R, o) != actId) continue;
        j["acts"] = o.acts + 1;
        trace(w, c, 'S', "order.lesson", {{"order", o.id}, {"who", target->id}, {"skill", o.skill}, {"n", o.acts + 1}});
        return;
    }
}

void contractSpoke(World& w, EntityId teller, EntityId fact) {
    const Json* cs = static_cast<const World&>(w).moduleState("orders");
    if (!cs || !cs->is_object() || !cs->contains("list") || fact == kNone) return;
    const Json& st = *cs;
    std::vector<int> broken;
    for (const Json& j : st["list"])
        if (j.value("status", std::string()) == "open" && j.value("maker", kNone) == teller && j.value("about", kNone) == fact &&
            contractSubject(w.content(), j.value("kind", std::string())) == "silence")
            broken.push_back(j.value("id", 0));
    for (int id : broken) {
        Json* j = findJson(w, id);
        if (!j) continue;
        Order o = fromJson(*j);
        Character* client = w.character(o.client);
        Character* maker = w.character(o.maker);
        if (!client || !maker) continue;
        finish(w, o, *client, *maker, false);
        save(w, o);
    }
}

void favorContractDone(World& w, Character& giver, Character& asker, const std::string& item, int n, const Json& offer) {
    if (contractSubject(w.content(), "give").empty()) return;
    Order o;
    o.kind = "give";
    o.id = nextId(w);
    o.client = asker.id;
    o.maker = giver.id;
    o.item = item;
    o.n = std::max(1, n);
    o.posted = w.now();
    o.due = w.now();
    o.price = offer.is_object() ? offer.value("coin", 0) : 0;
    o.terms = offerTerms(offer);
    o.status = "open";
    payRest(asker, giver, coinOf(w.content()), o.price);
    o.paid = o.price;
    finish(w, o, asker, giver, true);
    save(w, o);
}

bool helpContract(World& w, Character& helper, Character& asker, const std::string& task, const Json& offer, std::string& why) {
    const OrderRules* R = rulesOf(w.content());
    if (!R || contractSubject(w.content(), "work").empty() || hiredFamily(helper) != kNone) return true; // help as it was
    Order o;
    o.kind = "work";
    o.id = nextId(w);
    o.client = asker.id;
    o.maker = helper.id;
    o.task = task;
    o.posted = w.now();
    o.due = w.now() + static_cast<Tick>(std::max(1.0, R->c("work_days", 1))) * kTicksPerDay;
    o.price = offer.is_object() ? offer.value("coin", 0) : 0;
    o.advance = 0; // help is paid when done
    o.terms = offerTerms(offer);
    if (!open(w, o, asker, helper, why)) return false;
    save(w, o);
    return true;
}

void validateContracts(const Content& C, ValidationReport& r) {
    const OrderRules* R = rulesOf(C);
    if (!R) return;
    static const std::set<std::string> subjects = {"make", "give", "work", "teach", "keep", "silence", "loan"};
    for (const auto& [id, k] : R->kinds) {
        const std::string where = "orders.json kinds." + id;
        if (!subjects.count(k.subject)) r.errors.push_back(where + ": unknown subject '" + k.subject + "'");
        if (!k.label.empty() && k.label.rfind("ui2d.", 0) != 0) r.errors.push_back(where + ": label is not a loc key");
        if (k.subject == "loan" && k.work.empty()) r.errors.push_back(where + ": a loan names the work it is a deed of");
        if (k.subject == "teach") {
            const std::string act = k.act.empty() ? "teach_skill" : k.act;
            const InteractionDef* d = C.interaction(act);
            if (!d || !d->parametric()) r.errors.push_back(where + ": act '" + act + "' is not a parametric act");
        }
    }
    for (const auto& [t, v] : R->terms)
        if (t != "item" && t != "service" && t != "pledge" && t != "oath") r.errors.push_back("orders.json terms: unknown term '" + t + "'");
    for (const SeekRule& s2 : R->seek)
        if (!R->kind(s2.kind) || (R->kind(s2.kind)->subject != "teach" && R->kind(s2.kind)->subject != "loan"))
            r.errors.push_back("orders.json seek: kind '" + s2.kind + "' is not a teach or loan contract");
    if (R->offerService.is_object() && !R->offerService.empty() &&
        !R->kind(R->offerService.value("kind", std::string("work"))))
        r.errors.push_back("orders.json offers.service: unknown kind");
}

} // namespace lr::sim
