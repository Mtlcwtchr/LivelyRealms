// Amends: apology and making a loss good (LR-204). See amends.hpp.

#include "sim/amends.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/consequences.hpp"
#include "sim/data_fs.hpp"
#include "sim/dialogue_memory.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/justice.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"
#include "sim/player_asks.hpp"

namespace lr::sim {

namespace {

constexpr const char* kAmends = "amends";       // on the one wronged: who = {doer}, object = the deed's
constexpr const char* kAsked = "amends_asked";  // an apology heard: who = {doer}

double num(const Json& j, const char* k, double d) {
    auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<double>() : d;
}

template <class T>
void numMap(const Json& j, const char* k, std::map<std::string, T>& out) {
    auto it = j.find(k);
    if (it == j.end() || !it->is_object()) return;
    for (auto e = it->begin(); e != it->end(); ++e)
        if (e->is_number()) out[e.key()] = e->get<T>();
}

const MemoryEntry* recordOf(const Character& self, EntityId doer, EntityId object) {
    for (const auto& m : self.memory)
        if (m.type == kAmends && !m.who.empty() && m.who[0] == doer && m.object == object) return &m;
    return nullptr;
}

MemoryEntry& recordFor(World& w, Character& self, EntityId doer, EntityId object) {
    for (auto& m : self.memory)
        if (m.type == kAmends && !m.who.empty() && m.who[0] == doer && m.object == object) return m;
    MemoryEntry m;
    m.type = kAmends;
    m.who = {doer};
    m.object = object;
    m.source = "told";
    m.confidence = 0.0; // forgiven share
    m.valence = 0.1;
    m.salience = 0.3;
    w.remember(self, std::move(m));
    for (auto& e : self.memory)
        if (e.type == kAmends && !e.who.empty() && e.who[0] == doer && e.object == object) return e;
    return self.memory.back(); // remember() always keeps the newest
}

int paidOf(const MemoryEntry* rec) {
    if (!rec) return 0;
    auto it = rec->goods.find("coin");
    return it == rec->goods.end() ? 0 : it->second;
}

double settledOf(const MemoryEntry* rec, int owed) {
    if (!rec) return 0.0;
    const int paid = paidOf(rec);
    double s = std::clamp(rec->confidence, 0.0, 1.0);
    if (paid > 0) s = std::max(s, owed > 0 ? std::min(1.0, static_cast<double>(paid) / owed) : 1.0);
    return s;
}

int owedFor(const World& w, const MemoryEntry& deed, const std::vector<std::string>& tags) {
    const AmendsRules& R = amendsRules(w.content());
    double v = 0.0;
    for (const auto& [item, n] : deed.goods) v += baseValue(w.content(), item) * n;
    int owed = v > 0.0 ? static_cast<int>(std::ceil(v * R.debtMult)) : 0;
    for (const auto& t : tags)
        if (auto it = R.tagDebt.find(t); it != R.tagDebt.end()) owed = std::max(owed, it->second);
    return owed;
}

void shift(Character& self, EntityId other, const AmendsRules& R, const std::string& outcome, double mult = 1.0) {
    auto it = R.relShift.find(outcome);
    if (it == R.relShift.end()) return;
    Relation& rel = self.relations[other];
    for (const auto& [axis, dv] : it->second)
        if (double* v = rel.axis(axis)) {
            const double lo = axis == "affinity" || axis == "trust" ? -1.0 : 0.0;
            *v = std::clamp(*v + dv * mult, lo, 1.0);
        }
}

int asked(const World& w, const Character& self, EntityId doer, double days) {
    const Tick since = w.now() - static_cast<Tick>(days * kTicksPerDay);
    int n = 0;
    for (const auto& m : self.memory) n += m.type == kAsked && !m.who.empty() && m.who[0] == doer && m.tick >= since;
    return n;
}

bool isApology(const AmendsRules& R, const InteractionDef& d) {
    for (const auto& a : R.apologyActs)
        if (d.id == a || d.baseId == a || d.id.rfind(a + "#", 0) == 0) return true;
    return false;
}

// The thing the strongest wrong took (for the lines: "за эль").
std::string lostItem(const Grievance& g) {
    for (const auto& wr : g.wrongs)
        if (!wr.item.empty()) return wr.item;
    return {};
}

// The verdict aloud: the one wronged to the doer.
void verdict(World& w, Character& self, Character& doer, const std::string& intent, const Grievance& g, int extra = 0) {
    std::map<std::string, Ref> args;
    args["debt"] = Ref{"num", kNone, "", static_cast<double>(g.debt), {}};
    args["paid"] = Ref{"num", kNone, "", static_cast<double>(extra), {}};
    if (const std::string item = lostItem(g); !item.empty()) args["loss"] = Ref{"item", kNone, item, 0.0, {}};
    else args["loss"] = Ref{"text", kNone, "amends.loss", 0.0, {}};
    say(w, self, doer, "amends", std::nullopt, Epistemic{}, "", intent, std::move(args));
}

// Ends an open case of anyone of `self`'s household against the doer once a deed is made good.
void closeCases(World& w, Character& self, Character& doer, EntityId object) {
    const std::string& accuse = consequenceRules(w.content()).accuseTask;
    std::vector<EntityId> people{self.id};
    if (auto f = w.families().find(self.status.family); f != w.families().end())
        for (EntityId id : f->second.members)
            if (id != self.id) people.push_back(id);
    for (EntityId id : people) {
        Character* c = w.character(id);
        if (!c) continue;
        if (casePending(doer, c->id, object)) closeCase(w, *c, doer, object, "compensated", {{"by", "amends"}});
        // a plan to accuse is let go
        c->ai.queue.erase(std::remove_if(c->ai.queue.begin(), c->ai.queue.end(),
                                         [&](const QueuedTask& q) {
                                             return q.target == doer.id && q.source == "consequence" && q.task == accuse;
                                         }),
                          c->ai.queue.end());
    }
}

// Everyone of `self`'s household who holds the deed on `object` against the doer.
std::vector<Character*> householdOf(World& w, Character& self) {
    std::vector<Character*> out{&self};
    if (self.status.family == kNone) return out;
    if (auto f = w.families().find(self.status.family); f != w.families().end())
        for (EntityId id : f->second.members)
            if (Character* c = w.character(id); c && c->id != self.id && c->body.alive) out.push_back(c);
    return out;
}

} // namespace

AmendsRules AmendsRules::fromJson(const Json& j) {
    AmendsRules r;
    if (!j.is_object()) return r;
    if (auto it = j.find("apology_acts"); it != j.end() && it->is_array()) {
        r.apologyActs.clear();
        for (const auto& a : *it)
            if (a.is_string()) r.apologyActs.push_back(a.get<std::string>());
    }
    const Json ap = j.value("apology", Json::object());
    r.base = num(ap, "base", r.base);
    if (ap.contains("rel")) {
        r.rel.clear();
        numMap(ap, "rel", r.rel);
    }
    numMap(ap, "traits", r.traits);
    r.severity = num(ap, "severity", r.severity);
    r.repeatPenalty = num(ap, "repeat_penalty", r.repeatPenalty);
    r.repeatDays = num(ap, "repeat_days", r.repeatDays);
    r.debtPenalty = num(ap, "debt_penalty", r.debtPenalty);
    r.minChance = num(ap, "min", r.minChance);
    r.maxChance = num(ap, "max", r.maxChance);
    r.smallDebt = static_cast<int>(num(ap, "small_debt", r.smallDebt));
    r.forgiveShare = num(ap, "forgive_share", r.forgiveShare);
    const Json cs = j.value("conscience", Json::object());
    if (cs.contains("guilt_preds") && cs["guilt_preds"].is_array()) {
        r.guiltPreds.clear();
        for (const auto& a : cs["guilt_preds"])
            if (a.is_string()) r.guiltPreds.push_back(a.get<std::string>());
    }
    r.conscienceMinWeight = num(cs, "min_weight", r.conscienceMinWeight);
    r.conscienceBase = num(cs, "base", r.conscienceBase);
    r.conscienceWeight = num(cs, "weight", r.conscienceWeight);
    numMap(cs, "traits", r.conscienceTraits);
    r.consciencePriority = num(cs, "priority", r.consciencePriority);
    r.conscienceTtl = static_cast<Tick>(num(cs, "ttl", static_cast<double>(r.conscienceTtl)));
    r.conscienceCooldownDays = num(cs, "cooldown_days", r.conscienceCooldownDays);
    const Json debt = j.value("debt", Json::object());
    r.debtMult = num(debt, "mult", r.debtMult);
    numMap(debt, "by_tag", r.tagDebt);
    r.dampen = num(j, "dampen", r.dampen);
    r.closeCase = j.value("close_case", r.closeCase);
    if (auto it = j.find("rel_shift"); it != j.end() && it->is_object())
        for (auto o = it->begin(); o != it->end(); ++o)
            if (o->is_object())
                for (auto a = o->begin(); a != o->end(); ++a)
                    if (a->is_number()) r.relShift[o.key()][a.key()] = a->get<double>();
    return r;
}

const AmendsRules& amendsRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<AmendsRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<AmendsRules>();
    if (!c.dir.empty()) {
        data::InFile f(std::filesystem::path(c.dir) / "amends.json");
        if (f) {
            try {
                *r = AmendsRules::fromJson(Json::parse(f));
            } catch (const std::exception&) {
                // a broken file keeps the defaults; validate_content reports it
            }
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

double amendsSettled(const World& w, const Character& self, const MemoryEntry& deed, int owed) {
    (void)w;
    if (deed.who.empty()) return 0.0;
    return settledOf(recordOf(self, deed.who[0], deed.object), owed);
}

int amendsOwed(const World& w, const MemoryEntry& deed, const std::vector<std::string>& tags) {
    return owedFor(w, deed, tags);
}

Grievance grievanceOf(const World& w, const Character& self, EntityId doer) {
    Grievance g;
    if (doer == kNone || doer == self.id) return g;
    if (std::none_of(self.memory.begin(), self.memory.end(),
                     [&](const MemoryEntry& m) { return !m.who.empty() && m.who[0] == doer; }))
        return g;
    const DialogueGenData& D = dialogueGenData(w.content());
    for (const auto& rc : recall(w, self, doer)) {
        if (rc.kind != "deed" || !rc.memory) continue;
        Wrong wr;
        wr.memory = rc.memory;
        wr.object = rc.memory->object;
        wr.weight = rc.weight;
        wr.mine = rc.mine;
        if (!rc.memory->goods.empty()) wr.item = rc.memory->goods.begin()->first;
        std::vector<std::string> tags;
        if (const PredicateDef* p = D.predicate(rc.prop.pred)) tags = p->tags;
        wr.owed = rc.mine ? owedFor(w, *rc.memory, tags) : 0;
        const MemoryEntry* rec = recordOf(self, doer, wr.object);
        wr.paid = paidOf(rec);
        wr.forgiven = rec ? rec->confidence : 0.0;
        g.debt += wr.left();
        g.weight = std::max(g.weight, wr.weight);
        g.wrongs.push_back(wr);
    }
    return g;
}

double apologyChance(const World& w, const Character& self, const Character& doer, const Grievance& g) {
    if (!g.any()) return 0.0;
    const AmendsRules& R = amendsRules(w.content());
    double p = R.base;
    if (auto it = self.relations.find(doer.id); it != self.relations.end())
        for (const auto& [axis, k] : R.rel) p += k * it->second.get(axis);
    for (const auto& [t, k] : R.traits)
        if (self.hasTrait(t)) p += k;
    p -= R.severity * g.weight;
    p -= R.repeatPenalty * asked(w, self, doer.id, R.repeatDays);
    p -= R.debtPenalty * g.debt;
    return std::clamp(p, R.minChance, R.maxChance);
}

static void amendsGiven(World& w, Character& doer, const InteractionDef& d, Character* target, bool success);

void amendsAfterAct(World& w, Character& doer, const InteractionDef& d, Character* target, bool success) {
    if (!target || target->isAnimal() || target->id == doer.id || !target->body.alive) return;
    if (isApology(amendsRules(w.content()), d)) {
        if (!success) return; // fell flat: the act's own fail reaction is said
        const Grievance g = grievanceOf(w, *target, doer.id);
        if (!g.any()) {
            verdict(w, *target, doer, "apology_nothing", g);
            return;
        }
        const double p = apologyChance(w, *target, doer, g);
        // LR-274: the player's person forgives or not by the player's own answer
        if (asksPlayer(doer, *target)) {
            postAsk(w, *target, doer, "apology", {{"chance", std::round(p * 100.0) / 100.0}});
            return;
        }
        Rng rng = w.rng(target->id, "amends:" + std::to_string(doer.id));
        apologyAnswered(w, *target, doer, rng.uniform() < p, p);
        return;
    }
    // a thing given (give#item=...): what it is worth counts toward the loss
    amendsGiven(w, doer, d, target, success);
}

void apologyAnswered(World& w, Character& wronged, Character& doer, bool take, double p) {
    Character* target = &wronged;
    const AmendsRules& R = amendsRules(w.content());
    const Grievance g = grievanceOf(w, *target, doer.id);
    {
        MemoryEntry heard;
        heard.type = kAsked;
        heard.who = {doer.id};
        heard.source = take ? "taken" : "refused";
        heard.salience = 0.1;
        w.remember(*target, std::move(heard));
        trace(w, *target, 'S', "amends.apology",
              {{"who", doer.id}, {"taken", take}, {"chance", std::round(p * 100.0) / 100.0}, {"debt", g.debt}});
        trace(w, doer, 'S', "amends.apology",
              {{"who", target->id}, {"taken", take}, {"chance", std::round(p * 100.0) / 100.0}, {"debt", g.debt}});
        if (!take) {
            shift(*target, doer.id, R, "apology_refused");
            verdict(w, *target, doer, g.debt > 0 ? "apology_refuse_pay" : "apology_refuse", g);
            return;
        }
        // taken: small wrongs and wrongs with no loss of theirs are forgiven, the rest partly
        int debtAfter = 0;
        for (const auto& wr : g.wrongs) {
            MemoryEntry& rec = recordFor(w, *target, doer.id, wr.object);
            const bool whole = wr.left() <= R.smallDebt;
            rec.confidence = std::max(rec.confidence, whole ? 1.0 : R.forgiveShare);
            rec.tick = w.now();
            if (whole && wr.owed > 0) rec.goods["coin"] = std::max(paidOf(&rec), wr.owed); // a trifle let go
            if (!whole) debtAfter += wr.left();
        }
        shift(*target, doer.id, R, "apology_taken");
        Grievance after = g;
        after.debt = debtAfter;
        verdict(w, *target, doer, debtAfter > 0 ? "apology_taken_pay" : "apology_taken", after);
    }
}

static void amendsGiven(World& w, Character& doer, const InteractionDef& d, Character* target, bool success) {
    if (!success) return;
    int value = 0;
    for (const auto& e : d.eff)
        if (e.onTarget && e.subject == "has" && !e.isParam() && e.signedDelta() > 0.0)
            value += static_cast<int>(std::lround(baseValue(w.content(), e.key) * e.signedDelta()));
    if (value > 0) amendsAfterGift(w, doer, *target, value);
}

void amendsAfterGift(World& w, Character& giver, Character& taker, int value) {
    if (value <= 0 || taker.isAnimal() || taker.id == giver.id) return;
    const AmendsRules& R = amendsRules(w.content());
    // the household's wrongs: the taker's own list, else any member's (a gift to the wife pays for the husband's ale)
    Grievance g = grievanceOf(w, taker, giver.id);
    Character* holder = &taker;
    if (g.debt <= 0)
        for (Character* c : householdOf(w, taker)) {
            Grievance h = grievanceOf(w, *c, giver.id);
            if (h.debt > 0) {
                g = std::move(h);
                holder = c;
                break;
            }
        }
    if (g.debt <= 0) return;
    int left = value;
    int stillOwed = 0;
    std::vector<EntityId> settledObjects;
    for (const auto& wr : g.wrongs) {
        if (wr.left() <= 0) continue;
        const int put = std::min(left, wr.left());
        left -= put;
        if (put < wr.left()) stillOwed += wr.left() - put;
        if (put <= 0) continue;
        if (put >= wr.left()) settledObjects.push_back(wr.object);
        // the household shares the reckoning: each member who holds this deed gets the payment noted
        for (Character* c : householdOf(w, *holder)) {
            const bool holds = c == holder || std::any_of(c->memory.begin(), c->memory.end(), [&](const MemoryEntry& m) {
                                   return isDeedMemory(m.type) && !m.who.empty() && m.who[0] == giver.id &&
                                          m.object == wr.object;
                               });
            if (!holds) continue;
            MemoryEntry& rec = recordFor(w, *c, giver.id, wr.object);
            rec.goods["coin"] = paidOf(&rec) + put;
            rec.tick = w.now();
        }
    }
    const bool full = stillOwed <= 0;
    for (Character* c : householdOf(w, *holder))
        if (c == &taker || c == holder) shift(*c, giver.id, R, full ? "paid_full" : "paid_part", 1.0);
    if (full && R.closeCase)
        for (EntityId obj : settledObjects) closeCases(w, *holder, giver, obj);
    trace(w, taker, 'S', "amends.paid", {{"who", giver.id}, {"value", value}, {"left", stillOwed}});
    trace(w, giver, 'S', "amends.paid", {{"who", taker.id}, {"value", value}, {"left", stillOwed}});
    Grievance after = g;
    after.debt = stillOwed;
    verdict(w, taker, giver, full ? "paid_full" : "paid_part", after, value);
}

double conscienceChance(const World& w, const Character& doer, const Character& wronged) {
    const AmendsRules& R = amendsRules(w.content());
    if (doer.isAnimal() || wronged.isAnimal() || doer.id == wronged.id) return 0.0;
    bool guilty = false; // he knows his own deed: the world's true record names him the doer
    for (const Fact& f : w.facts())
        if (f.role("doer") == doer.id && std::find(R.guiltPreds.begin(), R.guiltPreds.end(), f.pred) != R.guiltPreds.end()) {
            guilty = true;
            break;
        }
    if (!guilty) return 0.0;
    const Grievance g = grievanceOf(w, wronged, doer.id);
    if (!g.any() || g.weight < R.conscienceMinWeight) return 0.0;
    double traitSum = 0.0;
    for (const auto& [t, k] : R.conscienceTraits)
        if (doer.hasTrait(t)) traitSum += k;
    return std::clamp(R.conscienceBase + traitSum + R.conscienceWeight * g.weight, 0.0, 0.95);
}

void amendsDaily(World& w) {
    const AmendsRules& R = amendsRules(w.content());
    if (R.guiltPreds.empty() || R.apologyActs.empty() || !w.content().interaction(R.apologyActs.front())) return;
    const std::string act = R.apologyActs.front();
    Json& st = w.moduleState("conscience");
    if (!st.is_object()) st = Json::object();
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.controller.isPlayer() || c.body.stage() == "child") continue;
        for (const auto& [oid, rel] : c.relations) {
            Character* o = w.character(oid);
            if (!o || !o->body.alive) continue;
            const double p = conscienceChance(w, c, *o);
            if (p <= 0.0) continue;
            bool queued = false;
            for (const auto& q : c.ai.queue) queued = queued || (q.task == act && q.target == oid);
            if (queued) continue;
            const std::string key = std::to_string(id) + ":" + std::to_string(oid);
            if (st.contains(key) && w.now() - st[key].get<Tick>() < static_cast<Tick>(R.conscienceCooldownDays * kTicksPerDay))
                continue;
            // each day's roll differs: the pair's own counter salts it
            const std::string rk = "roll:" + key;
            const long long n = st.value(rk, 0LL);
            st[rk] = n + 1;
            if (w.rng(id, "conscience:" + std::to_string(oid) + ":" + std::to_string(n)).uniform() >= p) continue;
            st[key] = w.now();
            c.ai.queue.push_back(QueuedTask{act, oid, R.consciencePriority, w.now(), R.conscienceTtl, "conscience", "conscience"});
            trace(w, c, 'S', "deed.amends_queued", {{"wronged", oid}, {"weight", p}});
        }
    }
}

} // namespace lr::sim
