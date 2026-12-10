// Rumours as objects of the world (rumors.hpp, LR-262).

#include "sim/rumors.hpp"
#include "sim/orders.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/dialogue_gen.hpp"
#include "sim/rumor_noise.hpp"
#include "sim/world.hpp"

namespace fs = std::filesystem;

namespace lr::sim {

namespace {

constexpr const char* kState = "rumors";

double num(const Json& j, const char* k, double v) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : v; }

void readMap(const Json& j, const char* k, std::map<std::string, double>& out) {
    if (!j.contains(k)) return;
    const Json& v = j[k];
    if (v.is_number()) {
        out[""] = v.get<double>();
        return;
    }
    if (!v.is_object()) return;
    for (auto it = v.begin(); it != v.end(); ++it)
        if (it->is_number()) out[it.key() == "default" ? "" : it.key()] = it->get<double>();
}

template <class M>
auto lookup(const M& m, const std::string& key) -> typename M::mapped_type {
    auto it = m.find(key);
    if (it != m.end()) return it->second;
    it = m.find("");
    return it != m.end() ? it->second : typename M::mapped_type{};
}

bool adult(const Character& c) { return !c.isAnimal() && c.body.alive && c.body.stage() != "child"; }

// The settlement a person on the map belongs to: his own, else the map's first full one.
EntityId homeOf(const World& w, const Character& c, EntityId local) {
    if (c.status.settlement != kNone && w.settlements().count(c.status.settlement)) return c.status.settlement;
    return local;
}

EntityId localOf(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.mode != "stat") return id;
    return kNone;
}

bool isStat(const World& w, EntityId s) {
    auto it = w.settlements().find(s);
    return it != w.settlements().end() && it->second.mode == "stat" && !it->second.ruined;
}

const Fact* factOf(const World& w, EntityId id) {
    if (id == kNone) return nullptr;
    // facts are appended with growing ids: binary search, then a scan for safety
    const auto& fs = w.facts();
    auto it = std::lower_bound(fs.begin(), fs.end(), id, [](const Fact& f, EntityId v) { return f.id < v; });
    if (it != fs.end() && it->id == id) return &*it;
    for (const Fact& f : fs)
        if (f.id == id) return &f;
    return nullptr;
}

// The fact as a proposition (the truth; what a rumour of it starts from).
Prop truthProp(const Fact& f) {
    Prop p;
    p.pred = f.pred;
    p.tense = "past";
    p.tick = f.tick;
    p.fact = f.id;
    for (const auto& [role, id] : f.roles) {
        if (id == kNone) continue;
        Ref r;
        r.kind = role == "victim_family" ? "family" : role == "object" ? "object" : "char";
        r.id = id;
        p.roles[role] = r;
    }
    return p;
}

double halving(double perHalfLife) { return perHalfLife > 0.0 ? std::pow(0.5, 1.0 / perHalfLife) : 0.0; }

void pushLog(RumorBook& b, const RumorRules& R, Retelling r) {
    r.id = b.nextLog++;
    b.log.push_back(std::move(r));
    while (static_cast<int>(b.log.size()) > std::max(1, R.logCap)) b.log.pop_front();
}

Rumor& makeRumor(RumorBook& b, const RumorRules& R, const Fact& f, EntityId origin, Tick now) {
    Rumor r;
    r.id = b.nextId++;
    r.fact = f.id;
    r.pred = f.pred;
    r.origin = origin;
    r.born = r.lastTold = now;
    r.heat = std::clamp(R.heatOf(f.pred), 0.0, 1.0);
    b.rumors.push_back(std::move(r));
    // over the cap: the coldest faded ones leave first, then the coldest at all
    while (static_cast<int>(b.rumors.size()) > std::max(1, R.rumorCap)) {
        auto worst = b.rumors.begin();
        for (auto it = b.rumors.begin(); it != b.rumors.end() - 1; ++it)
            if (std::make_pair(!it->faded, it->heat) < std::make_pair(!worst->faded, worst->heat)) worst = it;
        b.rumors.erase(worst);
    }
    return b.rumors.back();
}

void addCarrier(Rumor& r, const RumorRules& R, EntityId id) {
    if (id == kNone || std::find(r.carriers.begin(), r.carriers.end(), id) != r.carriers.end()) return;
    if (static_cast<int>(r.carriers.size()) < R.carrierCap) r.carriers.push_back(id);
}

void warm(Rumor& r, const RumorRules& R, Tick now) {
    ++r.retellings;
    r.lastTold = now;
    r.heat = std::clamp(r.heat + R.retellHeat * (1.0 - r.heat), 0.0, 1.0);
    r.faded = false;
}

// The word as a person of a counted settlement holds it: the truth retold `hops` times by
// the rumour noise (no teller known: nobody to swap the blame onto), certainty by hops.
struct Word {
    std::optional<Prop> prop;   // set when it differs from the truth
    std::vector<std::string> noise;
    double conf = 0.0;
    std::vector<EntityId> chain;
};

Word wordOf(const World& w, const Rumor& r, const Fact& f, int hops, double conf, Rng& rng) {
    Word out;
    out.conf = conf;
    const DialogueGenData& D = dialogueGenData(w.content());
    if (!D.predicate(f.pred)) return out;
    const NoiseParams P = NoiseParams::fromJson(D.noise, rumorRules(w.content()).decay);
    Prop p = truthProp(f);
    Epistemic e;
    e.source = "rumor";
    e.confidence = 1.0;
    NoiseContext ctx;
    for (const auto& [id, item] : w.content().items)
        if (!item.tags.empty()) ctx.itemCategory[id] = item.tags.front();
    const int n = std::clamp(hops, 1, rumorRules(w.content()).maxHops);
    for (int i = 0; i < n; ++i) {
        NoiseResult res = retell(D, P, p, e, ctx, rng);
        p = res.prop;
        e.chain.clear(); // the chain of a counted rumour is nobody in particular
        e.confidence = 1.0;
        for (auto& a : res.applied) out.noise.push_back(a);
    }
    p.fact = f.id;
    if (!out.noise.empty()) out.prop = p;
    // the first carrier is the one person the word can name as its source, if any
    if (!r.carriers.empty()) out.chain.push_back(r.carriers.front());
    return out;
}

bool knowsFact(const Character& c, EntityId fact) {
    for (const auto& m : c.memory)
        if (m.fact == fact) return true;
    return false;
}

void giveWord(World& w, RumorBook& b, Rumor& r, const RumorRules& R, const Fact& f, Character& c, char kind,
              EntityId fromSettlement, const RumorReach& at) {
    Rng rng = w.rng(c.id, "rumor_word:" + std::to_string(r.id));
    const double conf = at.conf;
    if (conf < R.confFloor) return;
    Word word = wordOf(w, r, f, at.hops, conf, rng);
    MemoryEntry m;
    m.type = std::find(R.deedPreds.begin(), R.deedPreds.end(), f.pred) != R.deedPreds.end() ? R.deedMemory
                                                                                             : R.memoryOf(f.pred);
    m.fact = f.id;
    m.source = "rumor";
    m.confidence = conf;
    m.valence = m.type == R.deedMemory ? -0.2 : 0.0;
    m.chain = word.chain;
    m.goods = f.goods;
    EntityId doer = f.role("doer");
    if (word.prop)
        if (const Ref* d = word.prop->role("doer"); d && d->kind == "char") doer = d->id;
    if (doer != kNone) m.who.push_back(doer);
    if (EntityId v = f.role("victim"); v != kNone) m.who.push_back(v);
    m.object = f.role("object");
    if (word.prop) m.prop = toJson(*word.prop);
    else if (m.type != R.deedMemory && dialogueGenData(w.content()).predicate(f.pred))
        m.prop = toJson(truthProp(f)); // an event memory carries its own meaning
    w.remember(c, std::move(m));
    Retelling t;
    t.rumor = r.id;
    t.kind = kind;
    t.from = fromSettlement;
    t.to = c.id;
    t.tick = w.now();
    t.conf = conf;
    t.hops = at.hops;
    if (word.prop) t.prop = toJson(*word.prop);
    t.noise = word.noise;
    pushLog(b, R, std::move(t));
}

double logistic(double r, double rate) { return std::clamp(r + rate * r * (1.0 - r), 0.0, 1.0); }

} // namespace

// --- rules ------------------------------------------------------------------

double RumorRules::heatOf(const std::string& pred) const { return lookup(heat, pred); }
double RumorRules::halfLifeOf(const std::string& pred) const { return lookup(halfLifeDays, pred); }
std::string RumorRules::memoryOf(const std::string& pred) const { return lookup(memoryType, pred); }

RumorRules RumorRules::fromJson(const Json& j) {
    RumorRules r;
    readMap(j, "heat", r.heat);
    readMap(j, "half_life_days", r.halfLifeDays);
    if (!r.heat.count("")) r.heat[""] = 0.5;
    if (!r.halfLifeDays.count("")) r.halfLifeDays[""] = 6.0;
    r.retellHeat = num(j, "retell_heat", r.retellHeat);
    r.heatMin = num(j, "heat_min", r.heatMin);
    r.quietDays = static_cast<int>(num(j, "quiet_days", r.quietDays));
    r.decay = num(j, "decay", r.decay);
    r.confFloor = num(j, "conf_floor", r.confFloor);
    r.maxHops = static_cast<int>(num(j, "max_hops", r.maxHops));
    const Json st = j.value("stat", Json::object());
    r.spreadDaily = num(st, "spread_daily", r.spreadDaily);
    r.seedReach = num(st, "seed_reach", r.seedReach);
    r.crossDaily = num(st, "cross_daily", r.crossDaily);
    r.crossKm = num(st, "cross_km", r.crossKm);
    r.crossMinReach = num(st, "cross_min_reach", r.crossMinReach);
    r.refutedDecay = num(st, "refuted_decay", r.refutedDecay);
    r.clearDaily = num(st, "clear_daily", r.clearDaily);
    const Json me = j.value("memory", Json::object());
    if (me.contains("by_pred") && me["by_pred"].is_object())
        for (auto it = me["by_pred"].begin(); it != me["by_pred"].end(); ++it)
            if (it->is_string()) r.memoryType[it.key()] = it->get<std::string>();
    if (me.contains("default") && me["default"].is_string()) r.memoryType[""] = me["default"].get<std::string>();
    if (me.contains("deed") && me["deed"].is_string()) r.deedMemory = me["deed"].get<std::string>();
    if (me.contains("deed_preds") && me["deed_preds"].is_array()) r.deedPreds = me["deed_preds"].get<std::vector<std::string>>();
    const Json cap = j.value("caps", Json::object());
    r.rumorCap = static_cast<int>(num(cap, "rumors", r.rumorCap));
    r.logCap = static_cast<int>(num(cap, "log", r.logCap));
    r.carrierCap = static_cast<int>(num(cap, "carriers", r.carrierCap));
    r.rolledCap = static_cast<int>(num(cap, "rolled", r.rolledCap));
    return r;
}

const RumorRules& rumorRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<RumorRules>> cache;
    static const RumorRules kDefaults;
    if (c.dir.empty()) return kDefaults;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[data::cacheKey(c.dir)];
    if (!slot) {
        const fs::path p = fs::path(c.dir) / "rumors.json";
        if (data::exists(p)) {
            data::InFile f(p, std::ios::binary);
            slot = std::make_unique<RumorRules>(RumorRules::fromJson(Json::parse(f)));
        } else {
            slot = std::make_unique<RumorRules>();
        }
    }
    return *slot;
}

// --- the book ------------------------------------------------------------------

Rumor* RumorBook::byFact(EntityId fact) {
    for (auto& r : rumors)
        if (r.fact == fact) return &r;
    return nullptr;
}
const Rumor* RumorBook::byFact(EntityId fact) const {
    for (const auto& r : rumors)
        if (r.fact == fact) return &r;
    return nullptr;
}

void to_json(Json& j, const RumorBook& b) {
    Json rs = Json::array();
    for (const auto& r : b.rumors) {
        Json reach = Json::object();
        for (const auto& [s, x] : r.reach)
            reach[std::to_string(s)] = {x.reach, x.clear, x.conf, x.hops, x.since};
        rs.push_back({{"id", r.id}, {"fact", r.fact}, {"pred", r.pred}, {"origin", r.origin}, {"born", r.born},
                      {"last", r.lastTold}, {"n", r.retellings}, {"heat", r.heat}, {"faded", r.faded},
                      {"refuted", r.refuted}, {"carriers", r.carriers}, {"reach", reach}, {"rolled", r.rolled}});
    }
    Json log = Json::array();
    for (const auto& t : b.log) {
        Json e = {t.id, t.rumor, std::string(1, t.kind), t.from, t.to, t.tick, t.conf, t.hops, t.voiced};
        if (!t.prop.is_null() || !t.noise.empty()) {
            e.push_back(t.prop);
            e.push_back(t.noise);
        }
        log.push_back(std::move(e));
    }
    j = {{"next_id", b.nextId}, {"next_log", b.nextLog}, {"rumors", rs}, {"log", log}};
}

void from_json(const Json& j, RumorBook& b) {
    b = RumorBook{};
    b.nextId = j.value("next_id", static_cast<EntityId>(1));
    b.nextLog = j.value("next_log", static_cast<std::uint64_t>(1));
    const Json rumors = j.value("rumors", Json::array());
    for (const auto& x : rumors) {
        Rumor r;
        r.id = x.value("id", kNone);
        r.fact = x.value("fact", kNone);
        r.pred = x.value("pred", std::string());
        r.origin = x.value("origin", kNone);
        r.born = x.value("born", static_cast<Tick>(0));
        r.lastTold = x.value("last", static_cast<Tick>(0));
        r.retellings = x.value("n", 0);
        r.heat = x.value("heat", 0.0);
        r.faded = x.value("faded", false);
        r.refuted = x.value("refuted", static_cast<Tick>(-1));
        r.carriers = x.value("carriers", std::vector<EntityId>{});
        r.rolled = x.value("rolled", std::vector<EntityId>{});
        const Json reach = x.value("reach", Json::object());
        for (const auto& [k, v] : reach.items()) {
            if (!v.is_array() || v.size() < 5) continue;
            RumorReach rr{v[0].get<double>(), v[1].get<double>(), v[2].get<double>(), v[3].get<int>(), v[4].get<int>()};
            r.reach[static_cast<EntityId>(std::stoull(k))] = rr;
        }
        b.rumors.push_back(std::move(r));
    }
    const Json log = j.value("log", Json::array());
    for (const auto& e : log) {
        if (!e.is_array() || e.size() < 9) continue;
        Retelling t;
        t.id = e[0].get<std::uint64_t>();
        t.rumor = e[1].get<EntityId>();
        const std::string k = e[2].get<std::string>();
        t.kind = k.empty() ? 't' : k[0];
        t.from = e[3].get<EntityId>();
        t.to = e[4].get<EntityId>();
        t.tick = e[5].get<Tick>();
        t.conf = e[6].get<double>();
        t.hops = e[7].get<int>();
        t.voiced = e[8].get<bool>();
        if (e.size() >= 11) {
            t.prop = e[9];
            t.noise = e[10].get<std::vector<std::string>>();
        }
        b.log.push_back(std::move(t));
    }
}

RumorBook loadRumors(const World& w) {
    RumorBook b;
    if (const Json* j = w.moduleState(kState); j && j->is_object()) from_json(*j, b);
    return b;
}

void saveRumors(World& w, const RumorBook& b) { w.moduleState(kState) = Json(b); }

// --- the map's side ---------------------------------------------------------------

EntityId rumorOfFact(World& w, EntityId fact, EntityId origin) {
    const Fact* f = factOf(w, fact);
    if (!f) return kNone;
    RumorBook b = loadRumors(w);
    if (const Rumor* r = b.byFact(fact)) return r->id;
    const RumorRules& R = rumorRules(w.content());
    Rumor& r = makeRumor(b, R, *f, origin, w.now());
    addCarrier(r, R, origin);
    const EntityId id = r.id;
    saveRumors(w, b);
    return id;
}

Ref rumorRef(EntityId fact) {
    Ref r;
    r.kind = "prop";
    r.id = fact;
    return r;
}

const Rumor* rumorOfCause(const RumorBook& b, const Ref& cause) {
    return cause.kind == "prop" && cause.id != kNone ? b.byFact(cause.id) : nullptr;
}

std::uint64_t recordRetelling(World& w, EntityId fact, EntityId from, EntityId to, double conf, int hops,
                              const Json& prop, const std::vector<std::string>& noise) {
    const Fact* f = factOf(w, fact);
    if (!f) return 0;
    const RumorRules& R = rumorRules(w.content());
    RumorBook b = loadRumors(w);
    Rumor* r = b.byFact(fact);
    if (!r) r = &makeRumor(b, R, *f, from, w.now());
    warm(*r, R, w.now());
    addCarrier(*r, R, from);
    Retelling t;
    t.rumor = r->id;
    t.kind = 't';
    t.from = from;
    t.to = to;
    t.tick = w.now();
    t.conf = conf;
    t.hops = hops;
    t.prop = prop;
    t.noise = noise;
    pushLog(b, R, std::move(t));
    const std::uint64_t id = b.log.back().id;
    saveRumors(w, b);
    contractSpoke(w, from, fact); // LR-323: one who promised silence told it
    return id;
}

bool rumorVoiced(World& w, EntityId fact, EntityId listener) {
    const Json* j = static_cast<const World&>(w).moduleState(kState);
    if (!j || !j->is_object()) return false;
    RumorBook b = loadRumors(w);
    const Rumor* r = b.byFact(fact);
    if (!r) return false;
    for (auto it = b.log.rbegin(); it != b.log.rend(); ++it)
        if (it->rumor == r->id && it->to == listener && !it->voiced) {
            it->voiced = true;
            saveRumors(w, b);
            return true;
        }
    return false;
}

void rumorRefuted(World& w, EntityId fact) {
    RumorBook b = loadRumors(w);
    Rumor* r = b.byFact(fact);
    if (!r || r->refuted >= 0) return;
    r->refuted = w.now();
    r->heat *= 0.5;
    const RumorRules& R = rumorRules(w.content());
    for (auto& [s, x] : r->reach) x.clear = std::max(x.clear, R.seedReach);
    saveRumors(w, b);
}

// --- the day's pass -----------------------------------------------------------------

void rumorsDaily(World& w) {
    const Json* st = static_cast<const World&>(w).moduleState(kState);
    if (!st || !st->is_object()) return; // nobody has passed any word yet
    const RumorRules& R = rumorRules(w.content());
    RumorBook b = loadRumors(w);
    const Tick now = w.now();
    const int day = w.day();
    const EntityId local = localOf(w);

    // Who on the map knows what: one pass over the people's memories.
    std::map<EntityId, int> mapPeople;                       // full settlement -> adults on the map
    std::map<EntityId, std::map<EntityId, int>> knowers;     // fact -> settlement -> people who hold it
    std::map<EntityId, std::map<EntityId, double>> confSum;  // fact -> settlement -> sum of certainty
    std::map<EntityId, std::map<EntityId, int>> hopSum;
    std::set<EntityId> active;
    for (const auto& r : b.rumors)
        if (!r.faded) active.insert(r.fact);
    for (const auto& [id, c] : w.characters()) {
        if (!adult(c)) continue;
        const EntityId s = homeOf(w, c, local);
        if (s == kNone || isStat(w, s)) continue;
        ++mapPeople[s];
        std::set<EntityId> seen;
        for (const auto& m : c.memory) {
            if (m.fact == kNone || !active.count(m.fact) || !seen.insert(m.fact).second) continue;
            if (m.source == "refuted") continue;
            ++knowers[m.fact][s];
            confSum[m.fact][s] += m.confidence;
            hopSum[m.fact][s] += static_cast<int>(m.chain.size());
        }
    }
    // Word carried off the map: people offstage who hold it seed their settlement.
    std::map<EntityId, std::map<EntityId, std::pair<int, double>>> offKnowers; // fact -> settlement -> (n, conf)
    for (const auto& [id, c] : w.offstage()) {
        if (!adult(c) || !isStat(w, c.status.settlement)) continue;
        for (const auto& m : c.memory)
            if (m.fact != kNone && active.count(m.fact) && m.source != "refuted") {
                auto& x = offKnowers[m.fact][c.status.settlement];
                ++x.first;
                x.second = std::max(x.second, m.confidence);
            }
    }

    for (auto& r : b.rumors) {
        if (r.faded) continue;
        const Fact* f = factOf(w, r.fact);
        if (!f) {
            r.faded = true;
            continue;
        }
        // heat cools by its half-life; quiet and cold, it fades
        r.heat *= halving(R.halfLifeOf(r.pred));
        if (r.heat < R.heatMin && now - r.lastTold > static_cast<Tick>(R.quietDays) * kTicksPerDay) {
            r.faded = true;
            continue;
        }
        const bool refuted = r.refuted >= 0;

        // full settlements: their reach is what their people hold
        for (const auto& [s, n] : mapPeople) {
            auto kit = knowers[r.fact].find(s);
            const int k = kit == knowers[r.fact].end() ? 0 : kit->second;
            if (k == 0 && !r.reach.count(s)) continue;
            RumorReach& x = r.reach[s];
            if (x.since == 0 && x.reach == 0.0) x.since = day;
            x.reach = n > 0 ? static_cast<double>(k) / n : 0.0;
            if (k > 0) {
                x.conf = confSum[r.fact][s] / k;
                x.hops = static_cast<int>(std::lround(static_cast<double>(hopSum[r.fact][s]) / k));
            }
        }
        // stat settlements: seeded by carriers who live there
        for (const auto& [s, kc] : offKnowers[r.fact]) {
            const auto it = w.settlements().find(s);
            const double pop = std::max(1.0, it->second.pop);
            RumorReach& x = r.reach[s];
            if (x.reach == 0.0) {
                x.since = day;
                x.hops = 1;
            }
            x.reach = std::max(x.reach, std::min(1.0, kc.first / pop));
            x.conf = std::max(x.conf, kc.second * R.decay);
        }
        // the counted spread inside each stat settlement
        for (auto& [s, x] : r.reach) {
            if (!isStat(w, s)) continue;
            if (refuted) {
                x.clear = logistic(std::max(x.clear, R.seedReach), R.clearDaily);
                x.reach *= R.refutedDecay;
            } else {
                x.reach = logistic(x.reach, R.spreadDaily * r.heat);
            }
        }
        // ...and between settlements, by distance (both ways: full and stat alike)
        if (!refuted) {
            std::vector<std::pair<EntityId, RumorReach>> senders(r.reach.begin(), r.reach.end());
            for (const auto& [from, xs] : senders) {
                if (xs.reach < R.crossMinReach || xs.hops + 1 > R.maxHops) continue;
                const auto fi = w.settlements().find(from);
                if (fi == w.settlements().end()) continue;
                for (const auto& [to, s] : w.settlements()) {
                    if (to == from || s.ruined) continue;
                    const double km = dist(fi->second.km, s.km);
                    const double pass = R.crossDaily * xs.reach * r.heat * std::pow(0.5, km / std::max(0.1, R.crossKm));
                    if (pass <= 1e-4) continue;
                    const double conf = xs.conf * R.decay;
                    if (conf < R.confFloor) continue;
                    if (s.mode == "stat") {
                        RumorReach& x = r.reach[to];
                        if (x.reach == 0.0) {
                            x.since = day;
                            x.hops = xs.hops + 1;
                            x.conf = conf;
                            x.reach = std::min(pass, R.seedReach);
                            Retelling t;
                            t.rumor = r.id;
                            t.kind = 's';
                            t.from = from;
                            t.to = to;
                            t.tick = now;
                            t.conf = conf;
                            t.hops = x.hops;
                            pushLog(b, R, std::move(t));
                        } else {
                            x.reach = std::clamp(x.reach + pass * (1.0 - x.reach), 0.0, 1.0);
                            x.conf = std::max(x.conf, conf);
                        }
                    } else if (isStat(w, from)) {
                        // word from a counted neighbour reaches one person of a full settlement
                        Rng rng = w.rng(r.id, "rumor_cross:" + std::to_string(from) + ":" + std::to_string(to));
                        if (rng.uniform() >= pass) continue;
                        std::vector<Character*> pool;
                        for (auto& [id, c] : w.characters())
                            if (adult(c) && homeOf(w, c, local) == to && !c.controller.isPlayer() && !knowsFact(c, r.fact))
                                pool.push_back(&c);
                        if (pool.empty()) continue;
                        Character& c = *pool[static_cast<size_t>(rng.uniform() * pool.size()) % pool.size()];
                        RumorReach at = xs;
                        at.hops = xs.hops + 1;
                        at.conf = conf;
                        giveWord(w, b, r, R, *f, c, 'w', from, at);
                    }
                }
            }
        }
        // people of counted settlements on the map now: each rolled once
        for (auto& [id, c] : w.characters()) {
            if (!adult(c) || !isStat(w, c.status.settlement)) continue;
            if (std::find(r.rolled.begin(), r.rolled.end(), id) != r.rolled.end()) continue;
            const auto at = r.reach.find(c.status.settlement);
            if (at == r.reach.end() || knowsFact(c, r.fact)) continue;
            if (static_cast<int>(r.rolled.size()) < R.rolledCap) r.rolled.push_back(id);
            Rng rng = w.rng(id, "rumor_roll:" + std::to_string(r.id));
            const double u = rng.uniform();
            if (u < at->second.clear) continue;     // heard it was false: nothing to hold
            if (u >= at->second.clear + at->second.reach) continue;
            giveWord(w, b, r, R, *f, c, 'm', c.status.settlement, at->second);
        }
    }
    // faded rumours leave the book once nothing in the log names them
    std::set<EntityId> logged;
    for (const auto& t : b.log) logged.insert(t.rumor);
    b.rumors.erase(std::remove_if(b.rumors.begin(), b.rumors.end(),
                                  [&](const Rumor& r) { return r.faded && !logged.count(r.id); }),
                   b.rumors.end());
    saveRumors(w, b);
}

Json rumorBookReport(const World& w) {
    const RumorBook b = loadRumors(w);
    int active = 0, faded = 0, refuted = 0, voiced = 0, statSettl = 0;
    double statReach = 0.0;
    const Rumor* hottest = nullptr;
    std::map<char, int> kinds;
    for (const auto& r : b.rumors) {
        (r.faded ? faded : active)++;
        if (r.refuted >= 0) ++refuted;
        if (!r.faded && (!hottest || r.heat > hottest->heat)) hottest = &r;
        for (const auto& [s, x] : r.reach)
            if (isStat(w, s)) {
                ++statSettl;
                statReach += x.reach;
            }
    }
    for (const auto& t : b.log) {
        voiced += t.voiced;
        ++kinds[t.kind];
    }
    Json byKind = Json::object();
    for (const auto& [k, n] : kinds) byKind[std::string(1, k)] = n;
    Json out = {{"active", active},     {"faded", faded},         {"refuted", refuted},
                {"log", b.log.size()},  {"voiced", voiced},       {"by_kind", byKind},
                {"stat_settlements", statSettl}, {"stat_mean_reach", statSettl ? statReach / statSettl : 0.0}};
    if (hottest) out["hottest"] = {{"fact", hottest->fact}, {"pred", hottest->pred}, {"heat", hottest->heat},
                                   {"retellings", hottest->retellings}};
    return out;
}

} // namespace lr::sim
