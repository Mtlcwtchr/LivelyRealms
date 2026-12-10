#include "sim/outings.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/factors.hpp"
#include "sim/impressions.hpp"
#include "sim/player_asks.hpp"
#include "sim/rumors.hpp"
#include "sim/talk_circle.hpp"
#include "sim/taste.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

constexpr Tick kHour = kTicksPerDay / 24;

namespace {

// --- rules ---------------------------------------------------------------------------------

struct WorkDef {
    std::string id;
    std::vector<std::string> sellTags; // empty = anything but money
    std::vector<std::string> signals;  // object types at the house that show the work (a counter, an anvil)
    std::map<std::string, double> deeds; // sale | order | buy_stolen | sell_stolen -> fame per deed
    bool secret = false;               // never known to all: told only to the trusted
    double perSale() const {
        auto it = deeds.find("sale");
        return it == deeds.end() ? 0.0 : it->second;
    }
};

struct WantDef {
    std::string id;
    double weight = 1.0;
    std::vector<Consideration> cons;
};

struct VenueDef {
    std::string id, kind; // seller | guest | host
    std::vector<std::string> sells;
    std::string prefer;   // drink | food | ""
    double base = 0.0;
    std::map<std::string, double> values, cultures, faiths, traditions;
    int guestsLo = 2, guestsHi = 4;
    int needsFood = 0;
    std::vector<std::string> wants; // only for these wants (empty = any)
};

struct Rules {
    bool loaded = false;
    std::map<std::string, WorkDef> works;
    std::map<std::string, double> work, out, hosp;
    std::vector<int> hours = {17, 23};
    std::vector<std::string> celebrateMem;
    std::vector<WantDef> wants;
    std::vector<VenueDef> venues;
    std::map<std::string, double> serveTraits;
    std::vector<std::string> anySignals;  // a plain sign: shows whatever the house is known for / has on hand
    std::vector<std::string> stolenPreds = {"theft", "banditry"};
    std::string lawPred = "inhospitality", askAct = "host_guest";
    std::vector<std::string> errors;
    double wk(const char* k, double d) const { return get(work, k, d); }
    double ok(const char* k, double d) const { return get(out, k, d); }
    double hk(const char* k, double d) const { return get(hosp, k, d); }
    static double get(const std::map<std::string, double>& m, const char* k, double d) {
        auto it = m.find(k);
        return it == m.end() ? d : it->second;
    }
};

std::vector<std::string> strs(const Json& j) {
    std::vector<std::string> v;
    if (j.is_array())
        for (const auto& x : j)
            if (x.is_string()) v.push_back(x.get<std::string>());
    return v;
}
std::map<std::string, double> nums(const Json& j) {
    std::map<std::string, double> m;
    if (j.is_object())
        for (auto it = j.begin(); it != j.end(); ++it)
            if (it->is_number()) m[it.key()] = it->get<double>();
    return m;
}

Curve curveOf(const Json& j) {
    Curve c;
    c.type = j.value("type", c.type);
    c.m = j.value("m", c.m), c.b = j.value("b", c.b), c.k = j.value("k", c.k), c.x0 = j.value("x0", c.x0);
    c.p = j.value("p", c.p), c.lo = j.value("lo", c.lo), c.hi = j.value("hi", c.hi), c.v = j.value("v", c.v);
    return c;
}

Rules parse(const Json& j) {
    Rules r;
    r.loaded = true;
    const Json wj = j.value("work", Json::object());
    r.work = nums(wj);
    const Json works = wj.value("works", Json::object());
    for (auto it = works.begin(); it != works.end(); ++it) {
        WorkDef d;
        d.id = it.key();
        d.sellTags = strs(it->value("sell_tags", Json::array()));
        d.signals = strs(it->value("signals", Json::array()));
        d.deeds = nums(it->value("deeds", Json::object()));
        d.secret = it->value("secret", false);
        r.works[d.id] = d;
    }
    r.anySignals = strs(wj.value("any_signals", Json::array()));
    if (wj.contains("stolen_preds")) r.stolenPreds = strs(wj["stolen_preds"]);
    const Json oj = j.value("outings", Json::object());
    r.out = nums(oj);
    if (oj.contains("hours") && oj["hours"].is_array() && oj["hours"].size() == 2)
        r.hours = {oj["hours"][0].get<int>(), oj["hours"][1].get<int>()};
    r.celebrateMem = strs(oj.value("celebrate_memories", Json::array()));
    for (const auto& x : oj.value("wants", Json::array())) {
        WantDef d;
        d.id = x.value("id", std::string());
        d.weight = x.value("weight", 1.0);
        for (const auto& cj : x.value("considerations", Json::array())) {
            Consideration k;
            k.input = cj.value("input", std::string("const"));
            k.norm = cj.value("norm", 10.0);
            if (cj.contains("curve")) k.curve = curveOf(cj["curve"]);
            d.cons.push_back(k);
        }
        r.wants.push_back(d);
    }
    for (const auto& x : oj.value("venues", Json::array())) {
        VenueDef v;
        v.id = x.value("id", std::string());
        v.kind = x.value("kind", std::string());
        v.sells = strs(x.value("sells", Json::array()));
        v.prefer = x.value("prefer", std::string());
        v.base = x.value("base", 0.0);
        v.values = nums(x.value("values", Json::object()));
        v.cultures = nums(x.value("cultures", Json::object()));
        v.faiths = nums(x.value("faiths", Json::object()));
        v.traditions = nums(x.value("traditions", Json::object()));
        if (x.contains("guests") && x["guests"].is_array() && x["guests"].size() == 2)
            v.guestsLo = x["guests"][0].get<int>(), v.guestsHi = x["guests"][1].get<int>();
        v.needsFood = x.value("needs_food", 0);
        v.wants = strs(x.value("wants", Json::array()));
        if (v.kind != "seller" && v.kind != "guest" && v.kind != "host")
            r.errors.push_back("outings.json venue " + v.id + ": unknown kind '" + v.kind + "'");
        r.venues.push_back(v);
    }
    const Json hj = j.value("hospitality", Json::object());
    r.hosp = nums(hj);
    r.serveTraits = nums(hj.value("serve_traits", Json::object()));
    r.lawPred = hj.value("law_pred", r.lawPred);
    r.askAct = hj.value("guest_ask_act", r.askAct);
    return r;
}

const Rules& rules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<Rules>> cache;
    static const Rules none;
    if (c.dir.empty()) return none;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<Rules>();
    const fs::path p = fs::path(c.dir) / "outings.json";
    if (data::exists(p)) {
        data::InFile f(p, std::ios::binary);
        *r = parse(Json::parse(f));
    }
    const Rules* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

// --- helpers -------------------------------------------------------------------------------

bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }
bool adult(const Character* c) { return person(c) && c->body.stage() != "child"; }

bool hasTag(const Content& C, const std::string& item, const std::string& tag) {
    auto it = C.items.find(item);
    return it != C.items.end() && std::find(it->second.tags.begin(), it->second.tags.end(), tag) != it->second.tags.end();
}
bool anyTag(const Content& C, const std::string& item, const std::vector<std::string>& tags) {
    for (const auto& t : tags)
        if (hasTag(C, item, t)) return true;
    return false;
}
bool edible(const Content& C, const std::string& item) { return hasTag(C, item, "food") || hasTag(C, item, "drink"); }

std::string coinOf(const Content& C) {
    for (const auto& [id, d] : C.items)
        if (std::find(d.tags.begin(), d.tags.end(), "money") != d.tags.end()) return id;
    return "coin";
}

Json& dealObj(Character& c, const char* k) {
    if (!c.deal.is_object()) c.deal = Json::object();
    Json& j = c.deal[k];
    if (!j.is_object()) j = Json::object();
    return j;
}

const Json* outingOf(const Character& c) {
    if (!c.deal.is_object() || !c.deal.contains("outing") || !c.deal["outing"].is_object()) return nullptr;
    return &c.deal["outing"];
}

int hourOf(const World& w) { return static_cast<int>((w.now() % kTicksPerDay) / (kTicksPerDay / 24)); }

EntityId homeSettlement(const World& w, const Character& c) {
    auto f = w.families().find(c.status.family);
    return f == w.families().end() ? kNone : f->second.settlement;
}

// One is a stranger where his household does not live (or he has none).
bool strangerIn(const World& w, const Character& c, EntityId settlement) {
    const EntityId hs = homeSettlement(w, c);
    return c.home == kNone || hs == kNone || hs != settlement;
}

const WorldObject* homeStore(const World& w, const Character& c) { return c.home == kNone ? nullptr : w.object(c.home); }

// Food a host can set out: carried first, then the house's store. "" = none.
std::string foodAt(const World& w, const Character& c, const std::string& prefer) {
    const Content& C = w.content();
    std::string best;
    int bestScore = -1;
    auto look = [&](const std::map<std::string, int>& m, int bonus) {
        for (const auto& [it, n] : m) {
            if (n <= 0 || !edible(C, it) || !C.items.count(it)) continue;
            const int s = bonus + (!prefer.empty() && hasTag(C, it, prefer) ? 2 : 0) + (hasTag(C, it, "cooked") ? 1 : 0);
            if (s > bestScore) bestScore = s, best = it;
        }
    };
    look(c.inventory, 1);
    if (const WorldObject* s = homeStore(w, c)) look(s->stock, 0);
    return best;
}
int foodCount(const World& w, const Character& c) {
    const Content& C = w.content();
    int n = 0;
    for (const auto& [it, k] : c.inventory)
        if (k > 0 && edible(C, it)) n += k;
    if (const WorldObject* s = homeStore(w, c))
        for (const auto& [it, k] : s->stock)
            if (k > 0 && edible(C, it)) n += k;
    return n;
}

// What the household holds hospitality worth: the settlement's values and the faith's.
double hospitalityNorm(const World& w, const Character& host) {
    const Rules& R = rules(w.content());
    double v = R.hk("norm_base", 0.2);
    const EntityId s = host.status.settlement != kNone ? host.status.settlement : homeSettlement(w, host);
    if (s != kNone) {
        const auto vals = settlementValues(w, s);
        if (auto it = vals.find("hospitality"); it != vals.end()) v += it->second;
    }
    const CultureRules& CR = cultureRules(w.content());
    if (CR.loaded)
        if (const FaithDef* f = CR.faithDef(faithOf(w, host)))
            if (auto it = f->values.find("hospitality"); it != f->values.end()) v += R.hk("norm_faith_k", 0.5) * it->second;
    return std::clamp(v, 0.0, 1.5);
}

double affinityOf(const Character& a, EntityId b) {
    auto it = a.relations.find(b);
    return it == a.relations.end() ? 0.0 : it->second.affinity;
}
void addRel(Character& from, EntityId to, double aff, double trust) {
    if (from.id == to) return;
    Relation& r = from.relations[to];
    r.affinity = std::clamp(r.affinity + aff, -1.0, 1.0);
    r.trust = std::clamp(r.trust + trust, -1.0, 1.0);
}

bool busy(const World& w, const Character& c) {
    return c.ai.social.active() || c.captivity.held() || c.body.downUntil > w.now();
}

// --- work: fame and knowing ---------------------------------------------------------------

// The work whose sale of `item` it is: the seller's own work first, else by the item's tags.
const WorkDef* workSelling(const Rules& R, const Content& C, const std::string& item, const std::string& own) {
    if (auto it = R.works.find(own); it != R.works.end())
        if (it->second.sellTags.empty() || anyTag(C, item, it->second.sellTags)) return &it->second;
    const WorkDef* best = nullptr;
    for (const auto& [id, d] : R.works)
        if (!d.sellTags.empty() && d.perSale() > 0.0 && anyTag(C, item, d.sellTags) && (!best || d.perSale() > best->perSale()))
            best = &d;
    return best;
}

void learnWork(World& w, Character& obs, const Character& seller, const std::string& work, double gain, char src,
               EntityId by = kNone) {
    if (obs.id == seller.id || gain <= 0.0 || !person(&obs)) return;
    learnAspect(w, obs, seller, "work." + work, gain, src, by);
}

// A deed of `work` by `doer` with `other` (the buyer, the client, the seller of stolen goods):
// fame grows, the other learns of it, and - unless the work is a secret one - who stood by too.
void deed(World& w, Character& doer, Character& other, const std::string& work, const std::string& kind, int n,
          const std::string& item) {
    const Rules& R = rules(w.content());
    auto it = R.works.find(work);
    if (it == R.works.end()) return;
    const WorkDef& d = it->second;
    auto g = d.deeds.find(kind);
    if (g == d.deeds.end() || g->second <= 0.0) return;
    double f = workFame(doer, work);
    for (int i = 0; i < std::max(1, n); ++i) f += g->second * (1.0 - f);
    setWorkFame(doer, work, f);
    interactionTally()["work_" + kind + ":" + work] += std::max(1, n); // the balance harness reads it
    trace(w, doer, 'E', "work." + kind, {{"work", work}, {"item", item}, {"target", other.id}, {"fame", std::round(f * 100) / 100}});
    learnWork(w, other, doer, work, R.wk("learn_buyer", 0.5), 'w');
    if (d.secret) return; // done out of sight: only the one dealt with knows
    const double wm = R.wk("witness_m", 10.0);
    for (auto& [id, o] : w.characters()) {
        if (id == doer.id || id == other.id || !person(&o) || dist(o.pos, doer.pos) > wm) continue;
        learnWork(w, o, doer, work, R.wk("learn_witness", 0.2), 'g');
    }
}

// The open misdeed (theft, robbery) whose goods `who` still holds of `item`, if any.
bool heldStolen(const World& w, const Character& who, const std::string& item) {
    const Rules& R = rules(w.content());
    for (auto it = w.facts().rbegin(); it != w.facts().rend(); ++it) {
        const Fact& f = *it;
        if (f.role("doer") != who.id || !f.outcome.empty() || !f.goods.count(item)) continue;
        for (const auto& p : R.stolenPreds)
            if (f.pred == p) return true;
    }
    return false;
}

// One sold `item` x n for coin.
void soldFor(World& w, Character& seller, Character& buyer, const std::string& item, int n) {
    const Rules& R = rules(w.content());
    if (!R.loaded) return;
    const Content& C = w.content();
    // stolen goods: a deed of the dark trades on both sides
    if (heldStolen(w, seller, item)) {
        for (const auto& [id, d] : R.works) {
            if (d.deeds.count("sell_stolen")) deed(w, seller, buyer, id, "sell_stolen", n, item);
            if (d.deeds.count("buy_stolen")) deed(w, buyer, seller, id, "buy_stolen", n, item);
        }
        return;
    }
    if (const WorkDef* d = workSelling(R, C, item, sellingWork(w, seller))) deed(w, seller, buyer, d->id, "sale", n, item);
}

// The house's signs: which work each household shows (a counter, an anvil, a sign hung up),
// and who of it sells by it (the one best known for it, else its head by age).
void refreshSigns(World& w, const Rules& R) {
    const Content& C = w.content();
    std::map<EntityId, std::set<std::string>> shown; // family -> object types that are signs
    std::set<std::string> signTypes(R.anySignals.begin(), R.anySignals.end());
    for (const auto& [id, d] : R.works) signTypes.insert(d.signals.begin(), d.signals.end());
    for (const auto& [oid, o] : w.objects())
        if (o.ownerFamily != kNone && signTypes.count(o.type)) shown[o.ownerFamily].insert(o.type);
    for (auto& [id, c] : w.characters())
        if (c.deal.is_object() && c.deal.contains("sign")) c.deal.erase("sign");
    for (const auto& [fid, types] : shown) {
        auto fam = w.families().find(fid);
        if (fam == w.families().end()) continue;
        std::vector<Character*> people;
        for (EntityId mid : fam->second.members)
            if (Character* m = w.character(mid); adult(m)) people.push_back(m);
        if (people.empty()) continue;
        bool any = false;
        for (const auto& t : R.anySignals) any = any || types.count(t);
        // the works the house shows: by their own signs, or a plain sign for what is known / on hand
        std::vector<std::string> works;
        for (const auto& [wid, d] : R.works) {
            if (d.secret) continue;
            bool own = false;
            for (const auto& s : d.signals) own = own || types.count(s);
            if (own) works.push_back(wid);
        }
        if (works.empty() && any) {
            std::string best;
            double bs = 0.0;
            for (const auto& [wid, d] : R.works) {
                if (d.secret || d.sellTags.empty()) continue;
                double s = 0.0;
                for (Character* m : people) s = std::max(s, 10.0 * workFame(*m, wid));
                for (Character* m : people)
                    for (const auto& [it, n] : m->inventory)
                        if (n > 0 && anyTag(C, it, d.sellTags)) s += n;
                if (const WorldObject* st = w.object(fam->second.storage))
                    for (const auto& [it, n] : st->stock)
                        if (n > 0 && anyTag(C, it, d.sellTags)) s += 0.25 * n;
                if (s > bs) bs = s, best = wid;
            }
            if (!best.empty()) works.push_back(best);
        }
        for (const auto& wid : works) {
            Character* seller = nullptr;
            for (Character* m : people) {
                if (!m->occupation.empty() && m->occupation != wid) continue;
                if (m->deal.is_object() && m->deal.contains("sign")) continue;
                if (!seller || workFame(*m, wid) > workFame(*seller, wid) ||
                    (workFame(*m, wid) == workFame(*seller, wid) && m->body.ageDays > seller->body.ageDays))
                    seller = m;
            }
            if (seller) seller->deal["sign"] = wid;
        }
    }
}

// --- outings -------------------------------------------------------------------------------

double wantInput(const World& w, const Character& c, const Rules& R, const std::string& input, double norm) {
    if (input == "outing:stranger") return strangerIn(w, c, c.status.settlement) ? 1.0 : 0.0;
    if (input == "outing:celebrate") {
        const Tick since = w.now() - static_cast<Tick>(R.ok("celebrate_days", 3) * kTicksPerDay);
        for (const auto& m : c.memory)
            if (m.tick >= since && std::find(R.celebrateMem.begin(), R.celebrateMem.end(), m.type) != R.celebrateMem.end())
                return 1.0;
        return 0.0;
    }
    if (input == "outing:likes_drink") {
        double best = 0.0;
        const Content& C = w.content();
        for (const auto& id : {"ale", "wine", "mead", "cider"})
            if (C.items.count(id)) best = std::max(best, itemTaste(w, c, id));
        return std::clamp(0.3 + best, 0.0, 1.0);
    }
    if (input == "outing:holy") {
        const CultureRules& CR = cultureRules(w.content());
        if (!CR.loaded) return 0.0;
        const FaithDef* f = CR.faithDef(faithOf(w, c));
        return f && !holyDayOn(*f, dayOfYear(w)).empty() ? 1.0 : 0.0;
    }
    return factorInput(w, c, input, norm);
}

// Each want 0..1 (its considerations' product), by id.
std::map<std::string, double> wantsOf(const World& w, const Character& c, const Rules& R) {
    std::map<std::string, double> out;
    for (const auto& d : R.wants) {
        double v = 1.0;
        for (const auto& k : d.cons) v *= k.curve.eval(wantInput(w, c, R, k.input, k.norm));
        out[d.id] = std::clamp(v, 0.0, 1.0) * d.weight;
    }
    return out;
}

double venueWeight(const World& w, const Character& c, const VenueDef& v) {
    double wt = v.base;
    const EntityId s = c.status.settlement;
    if (s != kNone) {
        const auto vals = settlementValues(w, s);
        for (const auto& [k, x] : v.values)
            if (auto it = vals.find(k); it != vals.end()) wt += x * it->second;
        const auto tr = settlementTraditions(w, s);
        for (const auto& [k, x] : v.traditions)
            if (auto it = tr.find(k); it != tr.end()) wt += x * it->second.strength;
    }
    if (!v.cultures.empty())
        if (auto it = v.cultures.find(cultureOf(w, c)); it != v.cultures.end()) wt *= it->second;
    if (!v.faiths.empty())
        if (auto it = v.faiths.find(faithOf(w, c)); it != v.faiths.end()) wt *= it->second;
    return std::max(0.0, wt);
}

// The item to take at a seller: the preferred tag first, then any of what the venue sells.
std::string pickAtSeller(const World& w, const Character& c, const Character& k, const VenueDef& v, int coins) {
    const Content& C = w.content();
    std::string best;
    double bs = -1e18;
    for (const auto& [it, n] : k.inventory) {
        if (n <= 0 || spare(k, it) <= 0 || hasTag(C, it, "money") || !edible(C, it)) continue;
        if (!v.sells.empty() && !anyTag(C, it, v.sells)) continue;
        const int p = askingPrice(w, k, c, it, 1);
        if (p > coins) continue;
        const double s = (!v.prefer.empty() && hasTag(C, it, v.prefer) ? 1.0 : 0.0) + 0.5 * itemTaste(w, c, it) - 0.02 * p;
        if (s > bs) bs = s, best = it;
    }
    return best;
}

void setOuting(World& w, Character& c, const VenueDef& v, EntityId at, const std::string& kind) {
    const Rules& R = rules(w.content());
    Json o = {{"venue", v.id}, {"kind", kind}, {"at", at}, {"since", w.now()},
              {"until", w.now() + static_cast<Tick>(R.ok("stay_h", 3) * kHour) + kHour * 2},
              {"served", false}};
    c.deal["outing"] = o;
    c.deal["outing_last"] = w.now();
    ++interactionTally()["outing:" + v.id];
    trace(w, c, 'S', "outing." + kind, {{"venue", v.id}, {"target", at}});
}

// Paying in kind (the custom in a village short of coin): the least thing, carried or from the
// house's store, that the seller holds worth at least `price`. "" none; `home` when from the store.
std::string payInKind(const World& w, const Character& c, const Character& k, int price, bool& home) {
    const Content& C = w.content();
    std::string best;
    double bw = 1e18;
    auto look = [&](const std::map<std::string, int>& m, bool fromHome) {
        for (const auto& [it, n] : m) {
            if (n <= 0 || hasTag(C, it, "money") || !C.items.count(it)) continue;
            if (!fromHome && spare(c, it) <= 0) continue;
            const double v = worthTo(w, k, it, c);
            if (v + 1e-9 < price || v >= bw) continue;
            bw = v, best = it, home = fromHome;
        }
    };
    look(c.inventory, false);
    if (best.empty())
        if (const WorldObject* st = homeStore(w, c)) look(st->stock, true);
    return best;
}

bool goToSeller(World& w, Character& c, const VenueDef& v, const std::vector<Character*>& sellers) {
    const Content& C = w.content();
    const std::string coin = coinOf(C);
    const int coins = c.has(coin);
    Character* best = nullptr;
    std::string item, kind;
    bool kindHome = false;
    double bs = -1e18;
    for (Character* k : sellers) {
        if (k->id == c.id || k->status.settlement != c.status.settlement) continue;
        const std::string work = sellingWork(w, *k);
        if (!knowsWork(w, c, *k, work)) continue;
        const double d = dist(k->pos, c.pos);
        if (d > C.config.trackRadiusM) continue;
        std::string it = pickAtSeller(w, c, *k, v, coins), pay;
        bool home = false;
        if (it.empty()) { // short of coin: what could be had for a thing in kind
            it = pickAtSeller(w, c, *k, v, 1 << 20);
            if (it.empty()) continue;
            pay = payInKind(w, c, *k, askingPrice(w, *k, c, it, 1), home);
            if (pay.empty()) continue;
        }
        const double sc = placeScore(w, c, *k, d);
        if (sc > bs) bs = sc, best = k, item = it, kind = pay, kindHome = home;
    }
    if (!best) return false;
    Offer o;
    o.mode = "meal";
    if (kind.empty()) {
        o.give[coin] = askingPrice(w, *best, c, item, 1);
    } else {
        if (kindHome) // taken along from the house's store
            if (WorldObject* st = w.object(c.home); st && st->stock[kind] > 0) {
                st->stock[kind] -= 1;
                c.inventory[kind] += 1;
            }
        o.give[kind] = 1;
    }
    o.take[item] = 1;
    std::string why;
    if (!startTrade(w, c, *best, o, false, why)) return false;
    setOuting(w, c, v, best->id, "seller");
    return true;
}

std::vector<Character*> friendsOf(World& w, Character& c, double minAff) {
    std::vector<Character*> out;
    for (const auto& [oid, rel] : c.relations) {
        if (rel.affinity < minAff) continue;
        Character* o = w.character(oid);
        if (!adult(o) || o->status.family == c.status.family || o->status.settlement != c.status.settlement) continue;
        if (o->captivity.held()) continue;
        out.push_back(o);
    }
    std::sort(out.begin(), out.end(), [&](const Character* a, const Character* b) {
        const double x = affinityOf(c, a->id), y = affinityOf(c, b->id);
        return x != y ? x > y : a->id < b->id;
    });
    return out;
}

void queueVisit(World& w, Character& guest, Character& host) {
    const Rules& R = rules(w.content());
    guest.ai.queue.push_back(QueuedTask{"chat", host.id, R.ok("queue_priority", 0.72), w.now(),
                                        static_cast<Tick>(R.ok("stay_h", 3) * kHour), "outing", "outing"});
}

bool visitFriend(World& w, Character& c, const VenueDef& v) {
    const Rules& R = rules(w.content());
    auto fr = friendsOf(w, c, R.ok("friend_affinity", 0.15));
    for (Character* h : fr) {
        if (h->body.downUntil > w.now()) continue;
        if (dist(h->pos, c.pos) > w.content().config.trackRadiusM) continue;
        queueVisit(w, c, *h);
        setOuting(w, c, v, h->id, "guest");
        return true;
    }
    return false;
}

bool hostFriends(World& w, Character& c, const VenueDef& v) {
    const Rules& R = rules(w.content());
    if (c.home == kNone || foodCount(w, c) < v.needsFood) return false;
    const WorldObject* home = homeStore(w, c);
    if (!home || dist(home->pos, c.pos) > R.wk("sign_home_m", 10.0) * 2.0) return false;
    auto fr = friendsOf(w, c, R.ok("friend_affinity", 0.15));
    Rng rng = w.rng(c.id, "outing.host");
    const int want = rng.irange(v.guestsLo, std::max(v.guestsLo, v.guestsHi));
    int n = 0;
    for (Character* g : fr) {
        if (n >= want) break;
        if (g->controller.isPlayer() || busy(w, *g) || outingOf(*g)) continue;
        queueVisit(w, *g, c);
        setOuting(w, *g, v, c.id, "guest");
        ++n;
    }
    if (n < std::max(1, v.guestsLo - 1)) return n > 0; // a small gathering still counts
    setOuting(w, c, v, c.id, "host");
    trace(w, c, 'S', "outing.invited", {{"venue", v.id}, {"n", n}});
    return true;
}

// --- hospitality ---------------------------------------------------------------------------

void breach(World& w, Character& host, Character& guest, const std::string& why) {
    const Rules& R = rules(w.content());
    const double norm = hospitalityNorm(w, host);
    addRel(guest, host.id, R.hk("guest_affinity", -0.15) * (0.5 + norm), R.hk("guest_trust", -0.1) * (0.5 + norm));
    w.remember(guest, MemoryEntry{0, "was_refused", {host.id}, kNone, -0.3 * (0.5 + norm), 0.5, "seen", 1.0});
    trace(w, host, 'S', "hospitality.refused", {{"target", guest.id}, {"why", why}, {"norm", std::round(norm * 100) / 100}});
    trace(w, guest, 'S', "hospitality.refused", {{"who", host.id}, {"target", host.id}, {"why", why}});
    if (norm < R.hk("breach_from", 0.25)) return; // the custom is held lightly here: a cold host, no more
    Fact f;
    f.pred = R.lawPred;
    f.roles["doer"] = host.id;
    f.roles["victim"] = guest.id;
    f.place = host.pos;
    f.tags = {"custom", "hospitality"};
    const double wm = R.wk("witness_m", 10.0);
    for (auto& [id, o] : w.characters()) {
        if (id == host.id || !person(&o) || dist(o.pos, host.pos) > wm) continue;
        f.witnesses.push_back(id);
        f.evidence.push_back({{"kind", "seen"}, {"who", id}});
        if (id != guest.id) addRel(o, host.id, R.hk("witness_affinity", -0.06) * norm, 0.0);
    }
    const EntityId fact = w.addFact(std::move(f)).id;
    rumorOfFact(w, fact, guest.id);
    host.reputation["generosity"] = std::clamp(host.reputation["generosity"] + R.hk("generosity_rep", -0.05) * norm, -1.0, 1.0);
    ++interactionTally()["hospitality:breach"];
    trace(w, host, 'S', "hospitality.breach", {{"target", guest.id}, {"fact", fact}});
}

// The host sets food before the guest (an NPC host decides by custom and heart).
void serveGuest(World& w, Character& host, Character& guest, Json& outing) {
    const Rules& R = rules(w.content());
    const std::string venue = outing.value("venue", std::string());
    std::string prefer;
    for (const auto& v : R.venues)
        if (v.id == venue) prefer = v.prefer;
    const std::string food = foodAt(w, host, prefer);
    outing["served"] = true;
    if (host.controller.isPlayer()) {
        // the player answers for the player's person: the guest asks
        if (food.empty()) return;
        outing["asked"] = w.now();
        postAsk(w, host, guest, "favor", {{"want", food}, {"act", R.askAct}, {"consume", true}, {"guest", true}});
        outing["served"] = false;
        return;
    }
    if (food.empty()) {
        trace(w, host, 'S', "hospitality.nothing", {{"target", guest.id}});
        return;
    }
    const double norm = hospitalityNorm(w, host);
    double p = R.hk("serve_base", 0.55) + R.hk("serve_norm_k", 0.6) * norm + R.hk("serve_affinity_k", 0.4) * affinityOf(host, guest.id);
    for (const auto& [t, k] : R.serveTraits)
        if (host.hasTrait(t)) p += k;
    Rng rng = w.rng(host.id, "hospitality.serve:" + std::to_string(guest.id));
    if (!rng.chance(std::clamp(p, 0.02, 0.99))) {
        breach(w, host, guest, "refused");
        return;
    }
    if (host.has(food) <= 0)
        if (WorldObject* s = w.object(host.home); s && s->stock[food] > 0) {
            s->stock[food] -= 1;
            host.inventory[food] += 1;
        }
    const DealResult r = makeOffer(w, host, guest, {"treat", {{food, 1}}, {}});
    if (r.done) {
        w.remember(host, MemoryEntry{0, "gave_food", {guest.id}, kNone, 0.2, 0.2, "seen", 1.0});
        w.remember(guest, MemoryEntry{0, "was_given_food", {host.id}, kNone, 0.2, 0.2, "seen", 1.0});
        ++interactionTally()["hospitality:served"];
        trace(w, host, 'S', "hospitality.served", {{"target", guest.id}, {"item", food}});
    }
}

// The player's person was asked by a guest: a refusal or silence while there is food is a breach.
void checkPlayerHost(World& w, Character& guest, Json& outing) {
    if (!outing.contains("asked") || outing.value("served", false)) return;
    Character* host = w.character(outing.value("at", kNone));
    if (!host || !host->controller.isPlayer()) return;
    if (pendingAsk(w, *host, guest.id)) return; // still waiting for the answer
    outing["served"] = true;
    outing.erase("asked");
    if (foodCount(w, *host) > 0) breach(w, *host, guest, "player_refused");
}

void endOuting(World& w, Character& c, const char* why) {
    if (!c.deal.is_object() || !c.deal.contains("outing")) return;
    if (const Json& o = c.deal["outing"]; o.value("kind", std::string()) == "seller" && !o.value("served", false)) {
        std::string last = "none";
        for (auto it = c.ai.trace.rbegin(); it != c.ai.trace.rend(); ++it)
            if (it->code.rfind("trade.", 0) == 0 || it->code.rfind("goap.", 0) == 0 || it->code.rfind("fsm.fail", 0) == 0) {
                last = it->code;
                break;
            }
        ++interactionTally()["outing_unserved:" + last]; // the harness: why a visit to a seller came to nothing
    }
    trace(w, c, 'S', "outing.end", {{"why", why}, {"venue", c.deal["outing"].value("venue", std::string())}});
    c.deal.erase("outing");
}

// A stranger near a house in the evening is called in by its host.
void callStrangers(World& w, const Rules& R) {
    const Tick once = static_cast<Tick>(R.hk("stranger_once_h", 20) * kHour);
    for (auto& [sid, s] : w.characters()) {
        if (!adult(&s)) continue;
        if (!strangerIn(w, s, s.status.settlement) || s.need("hunger") >= R.hk("stranger_hungry_below", 0.6)) continue;
        if (s.ai.social.active() || s.captivity.held()) continue;
        if (s.deal.is_object() && s.deal.contains("guest_last") && w.now() - s.deal["guest_last"].get<Tick>() < once) continue;
        Character* host = nullptr;
        double bd = R.hk("stranger_m", 8.0);
        for (auto& [hid, h] : w.characters()) {
            if (hid == sid || !adult(&h) || h.controller.isPlayer() || h.home == kNone) continue;
            if (strangerIn(w, h, h.status.settlement) || busy(w, h)) continue;
            const WorldObject* home = homeStore(w, h);
            if (!home || dist(home->pos, h.pos) > R.hk("stranger_home_m", 12.0)) continue;
            const double d = dist(h.pos, s.pos);
            if (d < bd) bd = d, host = &h;
        }
        if (!host) continue;
        s.deal["guest_last"] = w.now();
        trace(w, *host, 'S', "hospitality.stranger", {{"target", s.id}});
        Json o = {{"venue", "stranger"}, {"kind", "guest"}, {"at", host->id}, {"since", w.now()}, {"served", false}};
        serveGuest(w, *host, s, o);
        if (s.controller.isPlayer()) continue; // the player's person decides itself whether to stay
        formCircle(w, *host, s);
    }
}

} // namespace

// --- public: work ----------------------------------------------------------------------------

double workFame(const Character& c, const std::string& work) {
    if (!c.deal.is_object() || !c.deal.contains("fame") || !c.deal["fame"].is_object()) return 0.0;
    return c.deal["fame"].value(work, 0.0);
}

void setWorkFame(Character& c, const std::string& work, double v) {
    Json& f = dealObj(c, "fame");
    v = std::clamp(v, 0.0, 1.0);
    if (v < 0.005) f.erase(work);
    else f[work] = std::round(v * 1000.0) / 1000.0;
}

std::string sellingWork(const World& w, const Character& c) {
    const Rules& R = rules(w.content());
    if (!c.occupation.empty() && (R.works.count(c.occupation) || roleOf(w, c))) return c.occupation;
    if (c.deal.is_object() && c.deal.contains("sign") && c.deal["sign"].is_string()) return c.deal["sign"].get<std::string>();
    return "";
}

bool workIsSecret(const Content& C, const std::string& work) {
    const Rules& R = rules(C);
    auto it = R.works.find(work);
    return it != R.works.end() && it->second.secret;
}

bool mayTellWork(const World& w, const Character& teller, const Character& listener, const std::string& aspect) {
    if (aspect.rfind("work.", 0) != 0 || !workIsSecret(w.content(), aspect.substr(5))) return true;
    auto it = teller.relations.find(listener.id);
    return it != teller.relations.end() && it->second.trust >= rules(w.content()).wk("secret_trust", 0.4);
}

bool knowsWork(const World& w, const Character& buyer, const Character& seller, const std::string& work) {
    if (work.empty()) return false;
    if (buyer.id == seller.id) return true;
    const Rules& R = rules(w.content());
    if (!R.loaded) return true;
    if (knowsWhole(buyer, seller)) return true;
    if (!workIsSecret(w.content(), work) && workFame(seller, work) >= R.wk("public_fame", 0.5) &&
        seller.status.settlement == buyer.status.settlement && !strangerIn(w, buyer, buyer.status.settlement))
        return true;
    const Belief b = beliefOf(w.content(), buyer, seller, "work." + work);
    return b.known && b.v >= R.wk("known_belief", 0.2);
}

void workAfterDeal(World& w, Character& a, Character& b, const Offer& o) {
    const Content& C = w.content();
    const std::string coin = coinOf(C);
    // a sale: for coin, or for a thing in kind when one came to buy (a meal, a purchase)
    const bool aPaid = o.give.count(coin) > 0 || o.mode == "meal" || o.mode == "buy";
    const bool bPaid = o.take.count(coin) > 0 || o.mode == "sell";
    if (aPaid)
        for (const auto& [it, n] : o.take)
            if (it != coin) soldFor(w, b, a, it, n);
    if (bPaid)
        for (const auto& [it, n] : o.give)
            if (it != coin) soldFor(w, a, b, it, n);
    // an outing at that seller: served, and company there
    if (a.deal.is_object() && a.deal.contains("outing") && a.deal["outing"].value("at", kNone) == b.id) {
        Json& out = a.deal["outing"];
        out["served"] = true;
        Character* pal = nullptr;
        for (auto& [id, x] : w.characters()) {
            if (id == a.id || id == b.id || !adult(&x) || dist(x.pos, b.pos) > rules(C).ok("range_m", 6.0)) continue;
            if (const Json* xo = outingOf(x); xo && xo->value("at", kNone) == b.id) {
                pal = &x;
                break;
            }
        }
        const bool formed = pal ? formCircle(w, a, *pal) : (!b.controller.isPlayer() && formCircle(w, a, b));
        trace(w, a, 'S', "outing.company", {{"target", pal ? pal->id : b.id}, {"circle", formed}});
    }
}

void workDeed(World& w, Character& doer, Character& other, const std::string& work, const std::string& kind, int n,
              const std::string& item) {
    if (!rules(w.content()).loaded) return;
    deed(w, doer, other, work, kind, n, item);
}

void workAfterOrder(World& w, Character& maker, Character& client, const std::string& item, int n) {
    const Rules& R = rules(w.content());
    if (!R.loaded) return;
    const Content& C = w.content();
    const std::string own = sellingWork(w, maker);
    for (const auto& [id, d] : R.works) {
        if (!d.deeds.count("order")) continue;
        if (id != own && (d.sellTags.empty() || !anyTag(C, item, d.sellTags))) continue;
        deed(w, maker, client, id, "order", n, item);
        return;
    }
}

void workInTalk(World& w, Character& teller, Character& hearer) {
    const Rules& R = rules(w.content());
    if (!R.loaded) return;
    // what one is known for, said of oneself (a secret trade only to the trusted)
    std::string work = sellingWork(w, teller);
    double bf = 0.0;
    if (work.empty() && teller.deal.is_object() && teller.deal.contains("fame") && teller.deal["fame"].is_object())
        for (auto it = teller.deal["fame"].begin(); it != teller.deal["fame"].end(); ++it)
            if (it->is_number() && it->get<double>() > bf) bf = it->get<double>(), work = it.key();
    if (work.empty() || !mayTellWork(w, teller, hearer, "work." + work)) return;
    learnWork(w, hearer, teller, work, R.wk("learn_talk", 0.35), 't', teller.id);
}

void guestServed(World& w, Character& host, Character& guest) {
    if (!guest.deal.is_object() || !guest.deal.contains("outing")) return;
    Json& o = guest.deal["outing"];
    if (o.value("at", kNone) != host.id) return;
    o["served"] = true;
    o.erase("asked");
    w.remember(host, MemoryEntry{0, "gave_food", {guest.id}, kNone, 0.2, 0.2, "seen", 1.0});
    w.remember(guest, MemoryEntry{0, "was_given_food", {host.id}, kNone, 0.2, 0.2, "seen", 1.0});
    ++interactionTally()["hospitality:served"];
    trace(w, host, 'S', "hospitality.served", {{"target", guest.id}, {"item", o.value("want", std::string())}});
}

void workDaily(World& w) {
    const Rules& R = rules(w.content());
    if (!R.loaded) return;
    const double decay = R.wk("decay_per_day", 0.01), from = R.wk("occupation_from", 0.3), keep = R.wk("keep_until", 0.12);
    for (auto& [id, c] : w.characters()) {
        if (!adult(&c)) continue;
        std::string best;
        double bf = 0.0;
        if (c.deal.is_object() && c.deal.contains("fame") && c.deal["fame"].is_object()) {
            std::vector<std::pair<std::string, double>> f;
            for (auto it = c.deal["fame"].begin(); it != c.deal["fame"].end(); ++it)
                if (it->is_number()) f.push_back({it.key(), it->get<double>()});
            for (auto& [k, v] : f) {
                setWorkFame(c, k, v * (1.0 - decay));
                if (v > bf) bf = v, best = k;
            }
        }
        const bool isWork = !c.occupation.empty() && R.works.count(c.occupation);
        if (c.occupation.empty() && !best.empty() && bf >= from) {
            // the deeds make the trade: occupation by what one is known for
            c.occupation = best;
            if (!roleOf(w, c)) {
                c.occupation.clear();
                continue;
            }
            trace(w, c, 'E', "work.known", {{"work", best}, {"fame", std::round(bf * 100) / 100}});
        } else if (isWork && workFame(c, c.occupation) < keep &&
                   !(c.deal.is_object() && c.deal.value("sign", std::string()) == c.occupation)) {
            trace(w, c, 'E', "work.left", {{"work", c.occupation}});
            c.occupation.clear();
        }
    }
}

// --- public: outings -----------------------------------------------------------------------------

void outingsTick(World& w) {
    const Rules& R = rules(w.content());
    if (!R.loaded) return;
    const Tick period = std::max<Tick>(1, static_cast<Tick>(R.ok("period_ticks", 6)));
    if (w.now() == 0 || w.now() % period != 0) return;
    const Content& C = w.content();
    const std::string coin = coinOf(C);
    refreshSigns(w, R);

    // signs: passers-by see a house's trade at work (its counter, its anvil, a sign hung up)
    std::vector<Character*> sellers;
    for (auto& [id, c] : w.characters())
        if (adult(&c) && !sellingWork(w, c).empty() && roleOf(w, c)) sellers.push_back(&c);
    for (Character* k : sellers) {
        const WorldObject* home = homeStore(w, *k);
        if (!home || dist(home->pos, k->pos) > R.wk("sign_home_m", 10.0)) continue;
        const std::string work = sellingWork(w, *k);
        for (auto& [id, o] : w.characters()) {
            if (id == k->id || !adult(&o) || dist(o.pos, k->pos) > R.wk("sign_m", 12.0)) continue;
            const Belief b = beliefOf(C, o, *k, "work." + work);
            if (b.known && b.conf >= 0.6) continue;
            learnWork(w, o, *k, work, R.wk("learn_sign", 0.12), 'g');
        }
    }

    // guests at their host: served; outings over
    for (auto& [id, c] : w.characters()) {
        if (!c.deal.is_object() || !c.deal.contains("outing")) continue;
        if (!person(&c)) {
            c.deal.erase("outing");
            continue;
        }
        Json& o = c.deal["outing"];
        if (w.now() > o.value("until", Tick{0})) {
            endOuting(w, c, "time");
            continue;
        }
        if (o.value("kind", std::string()) != "guest") continue;
        Character* host = w.character(o.value("at", kNone));
        if (!person(host)) {
            endOuting(w, c, "no_host");
            continue;
        }
        checkPlayerHost(w, c, o);
        if (o.value("served", false) || o.contains("asked")) continue;
        if (dist(host->pos, c.pos) > R.ok("range_m", 6.0)) continue;
        serveGuest(w, *host, c, o);
        if (!host->controller.isPlayer()) formCircle(w, c, *host);
    }

    const int h = hourOf(w);
    const bool evening = h >= R.hours[0] && h < R.hours[1];
    if (evening) callStrangers(w, R);
    if (!evening) return;

    // going out
    const Tick cool = static_cast<Tick>(R.ok("cooldown_h", 30) * kHour);
    for (auto& [id, c] : w.characters()) {
        if (!adult(&c) || c.controller.isPlayer() || outingOf(c) || busy(w, c)) continue;
        if (c.deal.is_object() && c.deal.contains("outing_last") && w.now() - c.deal["outing_last"].get<Tick>() < cool) continue;
        const auto wants = wantsOf(w, c, R);
        double sum = 0.0;
        for (const auto& [k, v] : wants) sum += v;
        Rng rng = w.rng(c.id, "outing");
        if (!rng.chance(std::clamp(R.ok("chance_k", 0.12) * sum, 0.0, 0.9))) continue;
        // the venue: weights of the culture, faith, traditions; those that cannot be had drop out
        std::vector<std::pair<const VenueDef*, double>> vs;
        double tot = 0.0;
        for (const auto& v : R.venues) {
            if (!v.wants.empty()) {
                bool any = false;
                for (const auto& wid : v.wants)
                    if (auto it = wants.find(wid); it != wants.end() && it->second > 0.05) any = true;
                if (!any) continue;
            }
            if (v.kind == "seller" && c.has(coin) < static_cast<int>(R.ok("min_coin", 1))) continue;
            const double wt = venueWeight(w, c, v);
            if (wt <= 0.0) continue;
            vs.push_back({&v, wt});
            tot += wt;
        }
        while (!vs.empty() && tot > 0.0) {
            double r = rng.uniform() * tot;
            size_t i = 0;
            for (; i + 1 < vs.size() && r >= vs[i].second; ++i) r -= vs[i].second;
            const VenueDef& v = *vs[i].first;
            bool ok = false;
            if (v.kind == "seller") ok = goToSeller(w, c, v, sellers);
            else if (v.kind == "guest") ok = visitFriend(w, c, v);
            else if (v.kind == "host") ok = hostFriends(w, c, v);
            if (ok) break;
            ++interactionTally()["outing_none:" + v.id]; // the harness: a venue chosen with nothing to be had
            tot -= vs[i].second;
            vs.erase(vs.begin() + static_cast<std::ptrdiff_t>(i));
        }
        if (!outingOf(c)) c.deal["outing_last"] = w.now() - cool / 2; // nothing to be had: try again later
    }
}

// --- validation ----------------------------------------------------------------------------------

void validateOutings(const Content& c, ValidationReport& rep) {
    const Rules& R = rules(c);
    for (const auto& e : R.errors) rep.errors.push_back(e);
    if (!R.loaded) return;
    const TradeRules* T = tradeRules(c);
    for (const auto& [id, d] : R.works)
        if (!T || !T->roles.count(id)) rep.errors.push_back("outings.json work " + id + ": no trade.json role of that id");
    if (!c.interaction(R.askAct)) rep.errors.push_back("outings.json hospitality.guest_ask_act: unknown act " + R.askAct);
    for (const auto& wd : R.wants)
        for (const auto& k : wd.cons)
            if (k.input.rfind("outing:", 0) != 0 && k.input != "const") {
                const std::string subj = k.input.substr(0, k.input.find(':'));
                if (subj != "need" && !factorDef(c, subj)) rep.errors.push_back("outings.json want " + wd.id + ": unknown input " + k.input);
            }
}

} // namespace lr::sim
