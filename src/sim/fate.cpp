// LR-289: fateful events of the world from parts - see fate.hpp.
#include "sim/fate.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lr::sim::fate {

namespace {

// ------------------------------------------------------------------ chance

std::uint64_t mix(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
struct H {
    std::uint64_t h;
    void part(const std::string& s) {
        for (unsigned char c : s) h = mix(h ^ c);
        h = mix(h ^ 0xFFu);
    }
    void part(double d) {
        char b[48];
        std::snprintf(b, sizeof b, "%.6f", d);
        part(std::string(b));
    }
    void part(int i) { part(std::to_string(i)); }
    void part(const char* s) { part(std::string(s)); }
};
template <class... A> double unit(std::uint64_t seed, double now, const A&... a) {
    H h{mix(seed ^ 0xFA7Eull)};
    h.part(now);
    (h.part(a), ...);
    return double(h.h >> 11) * (1.0 / 9007199254740992.0);
}
Effect E(std::string k, std::string site, std::string site2, std::string person, std::string cause, double v, J drift = J()) {
    Effect e;
    e.kind = std::move(k), e.site = std::move(site), e.site2 = std::move(site2), e.person = std::move(person);
    e.cause = std::move(cause), e.v = v, e.drift = std::move(drift);
    return e;
}
// a chance per year over dt years
double perDt(double rate, double dt) { return 1.0 - std::exp(-std::max(0.0, rate) * dt); }

double num(const J& j, const char* k, double d) {
    auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<double>() : d;
}
std::string str(const J& j, const char* k, const std::string& d = {}) {
    auto it = j.find(k);
    return it != j.end() && it->is_string() ? it->get<std::string>() : d;
}
std::vector<std::string> strs(const J& j, const char* k) {
    std::vector<std::string> out;
    if (auto it = j.find(k); it != j.end() && it->is_array())
        for (const auto& e : *it)
            if (e.is_string()) out.push_back(e.get<std::string>());
    return out;
}
bool forSetting(const std::vector<std::string>& set, const std::string& s) {
    return set.empty() || s.empty() || std::find(set.begin(), set.end(), s) != set.end();
}

EffectDef parseEffect(const J& e) {
    EffectDef d;
    d.kind = str(e, "kind");
    d.target = str(e, "target", "at");
    if (auto it = e.find("v"); it != e.end() && it->is_array() && it->size() == 2) {
        d.v = (*it)[0].get<double>();
        d.v2 = (*it)[1].get<double>();
    } else {
        d.v = d.v2 = num(e, "v", 0.0);
    }
    d.years = num(e, "years", 0.0);
    d.radiusKm = num(e, "radius_km", 0.0);
    d.cause = str(e, "cause");
    if (auto it = e.find("drift"); it != e.end()) d.drift = *it;
    return d;
}

std::pair<double, double> pair2(const J& j, const char* k, std::pair<double, double> d) {
    auto it = j.find(k);
    if (it == j.end()) return d;
    if (it->is_array() && it->size() == 2) return {(*it)[0].get<double>(), (*it)[1].get<double>()};
    if (it->is_number()) return {it->get<double>(), it->get<double>()};
    return d;
}

} // namespace

// ------------------------------------------------------------------ rules

Rules parseRules(const J& j) {
    Rules r;
    r.loaded = true;
    r.enabled = j.value("enabled", true);
    r.intensity = num(j, "intensity", 1.0);
    r.crowdRef = num(j, "crowd_ref", 60.0);
    r.realmCrowdRef = num(j, "realm_crowd_ref", 250.0);
    r.defence = num(j, "defence_per_adult", 0.25);
    r.dreadThreatKm = num(j, "dread_threat_km", 6.0);
    std::set<std::string> inputs = {"deaths_frac", "famine", "raided", "piety_low", "crowd", "dread", "cult",
                                    "sacrilege", "noise", "const", "threat_near", "omen"};
    for (const auto& p : j.value("pressures", J::array())) {
        PressureDef d;
        d.id = str(p, "id");
        d.scope = str(p, "scope", "world");
        d.anchor = str(p, "anchor");
        d.base = num(p, "base", 0.0);
        d.decay = num(p, "decay", 0.0);
        d.max = num(p, "max", 2.0);
        const auto st0 = pair2(p, "start", {0, 0});
        d.start0 = st0.first;
        d.start1 = st0.second;
        const J srcs = p.value("sources", J::object());
        for (const auto& [k, v] : srcs.items()) {
            if (!inputs.count(k)) r.errors.push_back("fate.json: pressure " + d.id + ": unknown input '" + k + "'");
            d.src.push_back({k, v.get<double>()});
        }
        if (d.scope != "world" && d.scope != "site" && d.scope != "anchor")
            r.errors.push_back("fate.json: pressure " + d.id + ": scope " + d.scope);
        r.pressures.push_back(std::move(d));
    }
    for (const auto& a : j.value("anchors", J::array())) {
        AnchorDef d;
        d.id = str(a, "id");
        const auto n = pair2(a, "count", {0, 1});
        d.nmin = int(n.first);
        d.nmax = int(n.second);
        d.radiusKm = num(a, "radius_km", 3.0);
        d.start = num(a, "start", 0.0);
        r.anchors.push_back(d);
    }
    const J threatsJ = j.value("threats", J::object());
    for (const auto& [id, t] : threatsJ.items()) {
        if (id.rfind('_', 0) == 0) continue;
        ThreatDef d;
        d.id = id;
        d.move = str(t, "move", "roam");
        const auto s = pair2(t, "strength", {5, 8});
        d.s0 = s.first;
        d.s1 = s.second;
        d.growth = num(t, "growth", 0.0);
        d.decay = num(t, "decay", 0.1);
        d.feed = num(t, "feed", 0.0);
        d.speedKm = num(t, "speed_km", 5.0);
        d.rangeKm = num(t, "range_km", 3.0);
        d.attack = num(t, "attack", 0.6);
        d.lethality = num(t, "lethality", 0.1);
        d.food = num(t, "food", 0.0);
        d.ruin = num(t, "ruin", 0.0);
        d.flee = num(t, "flee", 0.0);
        d.endAt = num(t, "end_at", 1.0);
        d.unholy = num(t, "unholy", 0.0);
        d.spread = num(t, "spread", 0.0);
        d.blight = num(t, "blight", 1.0);
        d.loss = num(t, "loss", 0.5);
        d.spare = num(t, "spare_summoners", 0.0);
        d.sig = num(t, "sig", 0.7);
        d.sigEnd = num(t, "sig_end", 0.8);
        if (auto it = t.find("drift"); it != t.end()) d.drift = *it;
        if (auto it = t.find("drift_end"); it != t.end()) d.driftEnd = *it;
        d.influences = strs(t, "influences");
        d.settings = strs(t, "settings");
        if (d.move != "roam" && d.move != "lair" && d.move != "spread")
            r.errors.push_back("fate.json: threat " + id + ": move " + d.move);
        r.threats[id] = d;
    }
    const J factionsJ = j.value("factions", J::object());
    for (const auto& [id, f] : factionsJ.items()) {
        if (id.rfind('_', 0) == 0) continue;
        FactionDef d;
        d.id = id;
        d.kind = str(f, "kind", id);
        d.form = num(f, "form", 0.0);
        d.recruit = num(f, "recruit", 0.2);
        d.maxFrac = num(f, "max_frac", 0.3);
        d.rite = num(f, "rite", 0.05);
        d.exposure = num(f, "exposure", 0.0);
        d.fight = num(f, "fight", 1.0);
        d.engage = num(f, "engage", 0.8);
        d.formRangeKm = num(f, "form_range_km", 6.0);
        d.preferAnchor = num(f, "prefer_anchor", 0.6);
        d.idleYears = num(f, "idle_years", 6.0);
        d.minAdults = int(num(f, "min_adults", 4));
        const J leaderJ = f.value("leader", J::object());
        for (const auto& [k, v] : leaderJ.items()) d.leader[k] = v.get<double>();
        d.ritePressure = str(f, "rite_pressure");
        d.anchorPressure = str(f, "anchor_pressure");
        d.sig = num(f, "sig", 0.5);
        if (auto it = f.find("drift"); it != f.end()) d.drift = *it;
        d.settings = strs(f, "settings");
        if (d.kind != "cult" && d.kind != "order") r.errors.push_back("fate.json: faction " + id + ": kind " + d.kind);
        r.factions[id] = d;
    }
    std::set<std::string> pids;
    for (const auto& p : r.pressures) pids.insert(p.id);
    for (const auto& p : j.value("phenomena", J::array())) {
        PhenDef d;
        d.id = str(p, "id");
        d.pressure = str(p, "pressure");
        d.where = str(p, "where", "weighted:dread");
        d.at = num(p, "at", 1.0);
        d.chance = num(p, "chance", 0.3);
        d.chanceK = num(p, "chance_k", 0.5);
        d.mult = num(p, "mult", 1.0);   // LR-296: a world option (a module's slider) scales its chance
        d.reset = num(p, "reset", 1.0);
        d.cooldown = num(p, "cooldown", 0.0);
        d.needFaction = str(p, "need_faction");
        d.spawn = str(p, "spawn");
        d.sig = num(p, "sig", 0.6);
        d.legend = p.value("legend", false);
        d.known = p.value("known", true);
        d.mem = str(p, "mem");
        for (const auto& e : p.value("effects", J::array())) d.eff.push_back(parseEffect(e));
        d.influences = strs(p, "influences");
        d.settings = strs(p, "settings");
        d.omenYears = num(p, "omen_years", 0.0);
        if (!pids.count(d.pressure)) r.errors.push_back("fate.json: phenomenon " + d.id + ": no pressure " + d.pressure);
        if (!d.spawn.empty() && !r.threats.count(d.spawn))
            r.errors.push_back("fate.json: phenomenon " + d.id + ": no threat " + d.spawn);
        r.phenomena.push_back(std::move(d));
    }
    for (const auto& [id, f] : r.factions) {
        if (!f.ritePressure.empty() && !pids.count(f.ritePressure))
            r.errors.push_back("fate.json: faction " + id + ": no pressure " + f.ritePressure);
        if (!f.anchorPressure.empty() && !pids.count(f.anchorPressure))
            r.errors.push_back("fate.json: faction " + id + ": no pressure " + f.anchorPressure);
    }
    return r;
}

std::vector<std::string> chronTypes(const Rules& r) {
    std::vector<std::string> out;
    for (const auto& p : r.phenomena) out.push_back("fate_" + p.id);
    for (const char* t : {"fate_strike", "fate_spread", "fate_threat_faded", "fate_threat_slain", "fate_threat_repelled",
                          "fate_cult_founded", "fate_cult_exposed", "fate_order_founded", "fate_order_falls", "fate_prophecy"})
        out.push_back(t);
    return out;
}

// ------------------------------------------------------------------ state <-> json

J toJson(const State& s) {
    J j = J::object();
    j["inited"] = s.inited;
    j["counter"] = s.counter;
    j["world"] = s.world;
    j["site"] = s.site;
    J an = J::array();
    for (const auto& a : s.anchors) an.push_back({{"id", a.id}, {"kind", a.kind}, {"x", a.x}, {"y", a.y}, {"p", a.p}, {"broken", a.broken}});
    j["anchors"] = an;
    J th = J::array();
    for (const auto& t : s.threats)
        th.push_back({{"id", t.id}, {"kind", t.kind}, {"from", t.from}, {"s", t.s}, {"x", t.x}, {"y", t.y}, {"born", t.born},
                      {"at", t.at}, {"struck", t.struck}, {"home", t.home}});
    j["threats"] = th;
    J fa = J::array();
    for (const auto& f : s.factions)
        fa.push_back({{"id", f.id}, {"kind", f.kind}, {"site", f.site}, {"leader", f.leader}, {"target", f.target},
                      {"members", f.members}, {"since", f.since}, {"idle", f.idle}, {"core", f.core}});
    j["factions"] = fa;
    J mo = J::array();
    for (const auto& m : s.mods) mo.push_back({{"site", m.site}, {"mult", m.mult}, {"until", m.until}});
    j["mods"] = mo;
    j["last"] = s.last;
    j["omen_until"] = s.omenUntil;
    return j;
}

State fromJson(const J& j) {
    State s;
    if (!j.is_object()) return s;
    s.inited = j.value("inited", false);
    s.counter = j.value("counter", 0);
    s.world = j.value("world", std::map<std::string, double>{});
    s.site = j.value("site", std::map<std::string, std::map<std::string, double>>{});
    for (const auto& a : j.value("anchors", J::array()))
        s.anchors.push_back({a.value("id", ""), a.value("kind", ""), a.value("x", 0.0), a.value("y", 0.0), a.value("p", 0.0), a.value("broken", false)});
    for (const auto& t : j.value("threats", J::array())) {
        Threat x;
        x.id = t.value("id", "");
        x.kind = t.value("kind", "");
        x.from = t.value("from", "");
        x.s = t.value("s", 0.0);
        x.x = t.value("x", 0.0);
        x.y = t.value("y", 0.0);
        x.born = t.value("born", 0.0);
        x.at = t.value("at", std::map<std::string, double>{});
        x.struck = t.value("struck", std::set<std::string>{});
        x.home = t.value("home", "");
        s.threats.push_back(std::move(x));
    }
    for (const auto& f : j.value("factions", J::array())) {
        Faction x;
        x.id = f.value("id", "");
        x.kind = f.value("kind", "");
        x.site = f.value("site", "");
        x.leader = f.value("leader", "");
        x.target = f.value("target", "");
        x.members = f.value("members", 0.0);
        x.since = f.value("since", 0.0);
        x.idle = f.value("idle", 0.0);
        x.core = f.value("core", std::vector<std::string>{});
        s.factions.push_back(std::move(x));
    }
    for (const auto& m : j.value("mods", J::array())) s.mods.push_back({m.value("site", ""), m.value("mult", 1.0), m.value("until", 0.0)});
    s.last = j.value("last", std::map<std::string, double>{});
    s.omenUntil = j.value("omen_until", 0.0);
    return s;
}

// ------------------------------------------------------------------ the step

namespace {

struct Step {
    const Rules& r;
    State& s;
    const View& v;
    Out out;
    std::map<std::string, const Site*> byId;
    std::map<std::string, std::map<std::string, double>> in;   // site -> input -> value
    std::map<std::string, double> win;                         // world inputs
    std::set<std::string> deadNow;                             // people the core has killed this step

    Step(const Rules& r_, State& s_, const View& v_) : r(r_), s(s_), v(v_) {
        for (const auto& x : v.sites) byId[x.id] = &x;
    }

    double u(const std::string& a, const std::string& b = {}, int i = 0) const { return unit(v.seed, v.now, a, b, i); }
    std::string newId(const char* k) { return std::string(k) + std::to_string(++s.counter); }
    static double dist(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }
    double dist(const Site& a, double x, double y) const { return dist(a.x, a.y, x, y); }

    const ThreatDef* tdef(const Threat& t) const {
        auto it = r.threats.find(t.kind);
        return it == r.threats.end() ? nullptr : &it->second;
    }
    const FactionDef* fdef(const Faction& f) const {
        auto it = r.factions.find(f.id.substr(0, f.id.find('#')));
        return it == r.factions.end() ? nullptr : &it->second;
    }
    Faction* factionAt(const std::string& site, const std::string& kind) {
        for (auto& f : s.factions)
            if (f.site == site && f.kind == kind) return &f;
        return nullptr;
    }
    bool aliveHere(const Site& st, const std::string& pid) const {
        if (pid.empty() || deadNow.count(pid)) return false;
        return std::binary_search(st.people.begin(), st.people.end(), Person{pid, {}, true},
                                  [](const Person& a, const Person& b) { return a.id < b.id; });
    }

    // --------------------------------------------------------------- inputs
    double threatNear(const Site& st) const {
        double sum = 0;
        for (const auto& t : s.threats) {
            if (t.kind.empty()) continue;
            const ThreatDef* d = tdef(t);
            if (!d) continue;
            if (d->move == "spread") {
                for (const auto& [sid, iv] : t.at)
                    if (auto it = byId.find(sid); it != byId.end() && dist(st, it->second->x, it->second->y) < r.dreadThreatKm)
                        sum += iv * 3.0;
                continue;
            }
            const double dd = dist(st, t.x, t.y);
            if (dd < r.dreadThreatKm) sum += t.s * (1.0 - dd / r.dreadThreatKm);
        }
        return sum / 10.0;
    }
    void inputs() {
        const bool omen = v.now < s.omenUntil;
        double popSum = 0;
        for (const auto& st : v.sites) {
            auto& m = in[st.id];
            const double pop = std::max(1, st.pop);
            m["deaths_frac"] = double(st.deaths) / pop / std::max(0.05, v.dt);
            m["famine"] = st.famine;
            m["raided"] = st.raided / std::max(0.05, v.dt);
            m["piety_low"] = std::max(0.0, 0.5 - st.piety) * 2.0;
            m["crowd"] = st.pop / (v.crowdRef > 0 ? v.crowdRef : r.crowdRef);
            m["threat_near"] = threatNear(st);
            m["sacrilege"] = st.sacrilege / std::max(0.05, v.dt);
            m["omen"] = omen ? 1.0 : 0.0;
            m["const"] = 1.0;
            m["noise"] = u("noise", st.id);
            m["dread"] = std::min(2.0, st.famine + m["threat_near"] + m["deaths_frac"] * 4.0 + (omen ? 0.3 : 0.0));
            double cult = 0;
            for (const auto& f : s.factions)
                if (f.kind == "cult" && f.site == st.id && f.target.empty())
                    if (const FactionDef* d = fdef(f)) cult += f.members * d->rite;
            m["cult"] = cult;
            popSum += pop;
        }
        // the world: people-weighted means, sums of counts
        for (const char* k : {"deaths_frac", "famine", "piety_low", "crowd", "dread", "threat_near"}) {
            double a = 0;
            for (const auto& st : v.sites) a += in[st.id][k] * std::max(1, st.pop);
            win[k] = popSum > 0 ? a / popSum : 0.0;
        }
        for (const char* k : {"raided", "sacrilege", "cult"}) {
            double a = 0;
            for (const auto& st : v.sites) a += in[st.id][k];
            win[k] = a;
        }
        win["omen"] = omen ? 1.0 : 0.0;
        win["const"] = 1.0;
        win["noise"] = u("noise", "world");
    }
    double anchorInput(const Anchor& a, const AnchorDef& d, const std::string& k) const {
        if (k == "const" || k == "omen") return k == "const" ? 1.0 : (v.now < s.omenUntil ? 1.0 : 0.0);
        if (k == "noise") return u("noise", a.id + "a");
        double sum = 0;
        if (k == "cult") {
            for (const auto& f : s.factions)
                if (f.kind == "cult" && f.target == a.id)
                    if (const FactionDef* fd = fdef(f)) sum += f.members * fd->rite;
            return sum;
        }
        for (const auto& st : v.sites)
            if (dist(st, a.x, a.y) <= d.radiusKm) sum += in.at(st.id).at(k);
        return sum;
    }

    // --------------------------------------------------------------- pressures
    void pressures() {
        for (const auto& p : r.pressures) {
            auto grow = [&](double& val, auto&& input) {
                double g = p.base;
                for (const auto& src : p.src) g += src.w * input(src.input);
                val += v.dt * g;
                val -= val * std::min(1.0, p.decay * v.dt);
                val = std::clamp(val, 0.0, p.max);
            };
            if (p.scope == "world") {
                grow(s.world[p.id], [&](const std::string& k) {
                    if (k == "noise") return u("noise", p.id);
                    return win.count(k) ? win.at(k) : 0.0;
                });
            } else if (p.scope == "site") {
                for (const auto& st : v.sites)
                    grow(s.site[st.id][p.id], [&](const std::string& k) {
                        if (k == "noise") return u("noise", p.id + st.id);
                        return in[st.id].count(k) ? in[st.id].at(k) : 0.0;
                    });
            } else {
                for (auto& a : s.anchors) {
                    if (a.broken || a.kind != p.anchor) continue;
                    const AnchorDef* ad = nullptr;
                    for (const auto& d : r.anchors)
                        if (d.id == a.kind) ad = &d;
                    if (!ad) continue;
                    grow(a.p, [&](const std::string& k) { return anchorInput(a, *ad, k); });
                }
            }
        }
        // forget settlements that are gone
        for (auto it = s.site.begin(); it != s.site.end();)
            it = byId.count(it->first) ? std::next(it) : s.site.erase(it);
    }

    // --------------------------------------------------------------- effects
    std::vector<std::pair<const Site*, double>> targets(const EffectDef& e, const Site* at, double x, double y) const {
        std::vector<std::pair<const Site*, double>> out;
        if (e.target == "all") {
            for (const auto& st : v.sites) out.push_back({&st, 1.0});
        } else if (e.target == "radius") {
            for (const auto& st : v.sites) {
                const double d = dist(st, x, y);
                if (d <= e.radiusKm) out.push_back({&st, 1.0 - 0.7 * d / std::max(0.1, e.radiusKm)});
            }
        } else if (at) {
            out.push_back({at, 1.0});
        }
        return out;
    }
    void apply(const EffectDef& e, const Site* at, double x, double y, const std::string& tag, Chron* c) {
        for (const auto& [st, k] : targets(e, at, x, y)) {
            const double amount = (e.v + (e.v2 - e.v) * u(tag, st->id + e.kind)) * k;
            if (e.kind == "harvest") {
                s.mods.push_back({st->id, std::max(0.05, 1.0 - (1.0 - e.v) * k), v.now + std::max(e.years, v.dt)});
                continue;
            }
            if (e.kind == "prophet") {
                const Person* best = nullptr;
                double bw = -1;
                for (const auto& p : st->people) {
                    if (!p.adult || deadNow.count(p.id)) continue;
                    double w = u("prophet", p.id);
                    for (const auto& t : p.traits)
                        if (t == "pious" || t == "gifted" || t == "death_touched") w += 1.0;
                    if (w > bw) bw = w, best = &p;
                }
                if (best) {
                    Chron pc;
                    pc.type = "fate_prophecy";
                    pc.site = st->id;
                    pc.args = {{"a", best->id}, {"place", st->id}};
                    if (c) pc.args["omen"] = c->type;
                    pc.who = {{best->id, "prophet"}};
                    pc.sig = 0.6;
                    pc.legend = true;
                    pc.mem = "fate_witnessed";
                    out.chron.push_back(pc);
                    out.eff.push_back(E("piety", st->id, {}, {}, {}, std::max(0.05, amount)));
                }
                continue;
            }
            Effect f;
            f.kind = e.kind;
            f.site = st->id;
            f.cause = e.cause;
            f.v = amount;
            f.drift = e.drift;
            out.eff.push_back(std::move(f));
            if (c && e.kind == "deaths") c->args["n"] = c->args.value("n", 0) + int(std::round(amount * st->pop));
        }
    }

    // --------------------------------------------------------------- phenomena
    const Site* pickSite(const std::string& where, const std::string& tag, double x = 0, double y = 0, bool atXY = false) const {
        if (v.sites.empty()) return nullptr;
        if (atXY) {
            const Site* best = nullptr;
            double bd = 1e18;
            for (const auto& st : v.sites)
                if (const double d = dist(st, x, y); d < bd) bd = d, best = &st;
            return best;
        }
        const auto colon = where.find(':');
        const std::string how = where.substr(0, colon), k = colon == std::string::npos ? "" : where.substr(colon + 1);
        if (how == "max") {
            const Site* best = nullptr;
            double bw = -1;
            for (const auto& st : v.sites) {
                const double w = in.at(st.id).count(k) ? in.at(st.id).at(k) : 0.0;
                if (w > bw) bw = w, best = &st;
            }
            return best;
        }
        double sum = 0;
        std::vector<double> w;
        for (const auto& st : v.sites) {
            double x_ = how == "weighted" && in.at(st.id).count(k) ? in.at(st.id).at(k) : 0.0;
            x_ = 0.05 + x_ * std::max(1, st.pop);
            w.push_back(x_);
            sum += x_;
        }
        double pick = u("pick", tag) * sum;
        for (std::size_t i = 0; i < v.sites.size(); ++i) {
            if (pick < w[i]) return &v.sites[i];
            pick -= w[i];
        }
        return &v.sites.back();
    }
    std::pair<double, double> edgePoint(const std::string& tag) const {
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (const auto& st : v.sites) x0 = std::min(x0, st.x), y0 = std::min(y0, st.y), x1 = std::max(x1, st.x), y1 = std::max(y1, st.y);
        const double m = 4.0, a = u("edge", tag) * 6.283185307179586;
        const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, rr = std::max(x1 - x0, y1 - y0) / 2 + m;
        return {cx + std::cos(a) * rr, cy + std::sin(a) * rr};
    }
    Threat& spawn(const ThreatDef& d, double x, double y, const std::string& home, const std::string& from, double excess) {
        Threat t;
        t.id = newId("t");
        t.kind = d.id;
        t.from = from;
        t.x = x;
        t.y = y;
        t.home = home;
        t.born = v.now;
        t.s = (d.s0 + (d.s1 - d.s0) * u("s0", t.id)) * (1.0 + 0.5 * std::min(1.0, excess));
        if (d.move == "spread" && !home.empty()) t.at[home] = 1.0, t.struck.insert(home);
        s.threats.push_back(t);
        return s.threats.back();
    }
    void phenomena() {
        for (const auto& p : r.phenomena) {
            if (!forSetting(p.settings, v.setting)) continue;
            if (auto it = s.last.find(p.id); it != s.last.end() && v.now - it->second < p.cooldown) continue;
            const PressureDef* pd = nullptr;
            for (const auto& q : r.pressures)
                if (q.id == p.pressure) pd = &q;
            if (!pd) continue;
            auto chance = [&](double val) {
                return perDt(r.intensity * p.mult * (p.chance + p.chanceK * (val - p.at)), v.dt);
            };
            if (pd->scope == "world") {
                double& val = s.world[p.pressure];
                if (val < p.at || u("ph", p.id) >= chance(val)) continue;
                const double excess = val - p.at;
                if (p.where == "edge") {
                    const auto [x, y] = edgePoint(p.id);
                    if (!fire(p, pickSite("", p.id, x, y, true), x, y, excess, true)) continue;
                } else {
                    const Site* at = pickSite(p.where, p.id);
                    if (!at || !fire(p, at, at->x, at->y, excess, false)) continue;
                }
                val = std::max(0.0, val - p.reset);
            } else if (pd->scope == "site") {
                for (const auto& st : v.sites) {
                    double& val = s.site[st.id][p.pressure];
                    if (val < p.at || u("ph", p.id, int(&st - v.sites.data())) >= chance(val)) continue;
                    if (!fire(p, &st, st.x, st.y, val - p.at, false)) continue;
                    val = std::max(0.0, val - p.reset);
                    break;   // one place a step
                }
            } else {
                for (auto& a : s.anchors) {
                    if (a.broken || a.kind != pd->anchor || a.p < p.at || u("ph", p.id + a.id) >= chance(a.p)) continue;
                    if (!fire(p, pickSite("", p.id, a.x, a.y, true), a.x, a.y, a.p - p.at, true, &a)) continue;
                    a.broken = true;
                    break;
                }
            }
        }
    }
    bool fire(const PhenDef& p, const Site* at, double x, double y, double excess, bool atPoint, Anchor* anchor = nullptr) {
        Faction* cult = nullptr;
        if (!p.needFaction.empty()) {
            if (!at) return false;
            cult = factionAt(at->id, p.needFaction);
            if (!cult) return false;
            if (anchor && cult->target != anchor->id) cult = nullptr;   // the cult of another place
        }
        if (anchor && !cult)
            for (auto& f : s.factions)
                if (f.kind == "cult" && f.target == anchor->id) cult = &f;
        if (anchor && !p.needFaction.empty() && !cult) {
            // a seal may break by itself; a faction-bound phenomenon needs its cult
            return false;
        }
        Chron c;
        c.type = "fate_" + p.id;
        c.site = at ? at->id : "";
        if (at) c.args["place"] = at->id;
        c.sig = p.sig;
        c.legend = p.legend;
        c.known = p.known;
        c.mem = p.mem;
        c.influences = p.influences;
        if (cult) {
            auto home = byId.find(cult->site);
            if (!cult->leader.empty() && home != byId.end() && aliveHere(*home->second, cult->leader)) {
                c.args["a"] = cult->leader;
                c.who.push_back({cult->leader, "summoner"});
            }
        }
        if (at)
            for (std::size_t i = 0; i < at->people.size() && c.who.size() < 6; ++i)
                if (at->people[i].adult && !deadNow.count(at->people[i].id) && u("w", p.id, int(i)) < 0.5)
                    c.who.push_back({at->people[i].id, "witness"});
        const std::string tag = p.id + std::to_string(s.counter);
        if (!p.spawn.empty()) {
            const ThreatDef& d = r.threats.at(p.spawn);
            if (!forSetting(d.settings, v.setting)) return false;
            Threat& t = spawn(d, x, y, at && !atPoint ? at->id : (at ? at->id : ""), cult ? cult->id : "", excess);
            c.args["threat"] = t.kind;
            c.args["tid"] = t.id;
            if (cult) cult->target = t.id;
        }
        for (const auto& e : p.eff) apply(e, at, x, y, tag, &c);
        if (p.omenYears > 0) s.omenUntil = std::max(s.omenUntil, v.now + p.omenYears);
        s.last[p.id] = v.now;
        // the chronicle line goes before the prophecy it brought
        auto pos = out.chron.end();
        for (auto it = out.chron.begin(); it != out.chron.end(); ++it)
            if (it->type == "fate_prophecy" && it->args.value("omen", "") == c.type) pos = it;
        out.chron.insert(pos, std::move(c));
        return true;
    }

    // --------------------------------------------------------------- threats
    double defence(const Site& st, const ThreatDef& d) const {
        double def = st.adults * r.defence * (1.0 + d.unholy * st.piety);
        for (const auto& f : s.factions)
            if (f.kind == "order" && f.site == st.id)
                if (const FactionDef* fd = fdef(f)) def += f.members * fd->fight;
        return def;
    }
    void strike(Threat& t, const ThreatDef& d, const Site& st) {
        const double D = defence(st, d), S = t.s;
        const double p = S / (S + D + 1e-9);
        const double frac = std::min(0.6, d.lethality * p * (0.6 + 0.8 * u("strike", t.id + st.id)));
        const int dead = int(std::round(frac * st.pop));
        Effect e = E("deaths", st.id, {}, {}, t.kind, frac);
        out.eff.push_back(e);
        if (d.food > 0) out.eff.push_back(E("food", st.id, {}, {}, t.kind, d.food * p));
        if (d.ruin > 0) out.eff.push_back(E("ruin", st.id, {}, {}, t.kind, d.ruin * p));
        if (d.flee > 0 && p > 0.4) out.eff.push_back(E("flee", st.id, {}, {}, t.kind, d.flee * p));
        if (!d.drift.is_null()) out.eff.push_back(E("drift", st.id, {}, {}, t.kind, 1.0, d.drift));
        t.s += d.feed * dead;
        t.s -= t.s * d.loss * (1.0 - p);
        const bool first = t.struck.insert(st.id).second;
        if (first || frac >= 0.12) {
            Chron c;
            c.type = "fate_strike";
            c.site = st.id;
            c.args = {{"threat", t.kind}, {"tid", t.id}, {"place", st.id}, {"n", dead}, {"how", p > 0.5 ? "ravaged" : "held"}};
            c.sig = d.sig * (first ? 1.0 : 0.8);
            c.mem = "fate_attacked";
            for (std::size_t i = 0; i < st.people.size() && c.who.size() < 5; ++i)
                if (st.people[i].adult && u("sw", t.id + st.id, int(i)) < 0.4) c.who.push_back({st.people[i].id, "defender"});
            c.influences = d.influences;
            out.chron.push_back(std::move(c));
        }
        // the neighbours close ranks against it
        for (const auto& o : v.sites)
            if (o.id != st.id && dist(o, st.x, st.y) < d.rangeKm * 2.5) out.eff.push_back(E("ally", st.id, o.id, {}, t.kind, 0.2));
    }
    void endThreat(Threat& t, const ThreatDef& d, const std::string& how, const std::string& hero, const std::string& site) {
        Chron c;
        c.type = "fate_threat_" + how;
        c.site = site;
        c.args = {{"threat", t.kind}, {"tid", t.id}};
        if (!site.empty()) c.args["place"] = site;
        if (!hero.empty()) {
            c.args["a"] = hero;
            c.who.push_back({hero, "hero"});
        }
        c.sig = how == "faded" ? d.sigEnd * 0.6 : d.sigEnd;
        c.legend = how != "faded";
        c.mem = how == "slain" ? "fate_deliverance" : "";
        out.chron.push_back(std::move(c));
        if (!d.driftEnd.is_null() && !site.empty()) out.eff.push_back(E("drift", site, {}, {}, t.kind, 1.0, d.driftEnd));
        t.kind.clear();   // removed after the walk
    }
    const Site* nearest(double x, double y, const std::string& skip) const {
        const Site* best = nullptr;
        double bd = 1e18;
        for (const auto& st : v.sites) {
            if (st.id == skip || st.pop <= 0) continue;
            if (const double d = dist(st, x, y); d < bd) bd = d, best = &st;
        }
        return best;
    }
    void threats() {
        for (std::size_t ti = 0; ti < s.threats.size(); ++ti) {
            Threat& t = s.threats[ti];
            const ThreatDef* dp = tdef(t);
            if (!dp) {
                t.kind.clear();
                continue;
            }
            const ThreatDef& d = *dp;
            if (d.move == "spread") {
                std::map<std::string, double> next = t.at;
                for (auto& [sid, iv] : t.at) {
                    auto it = byId.find(sid);
                    if (it == byId.end()) {
                        next.erase(sid);
                        continue;
                    }
                    const Site& st = *it->second;
                    const double frac = std::min(0.5, d.lethality * iv * v.dt * (0.5 + st.famine) * (0.7 + 0.6 * u("pl", t.id + sid)));
                    if (frac > 0.002) out.eff.push_back(E("deaths", sid, {}, {}, t.kind, frac));
                    if (!d.drift.is_null()) out.eff.push_back(E("drift", sid, {}, {}, t.kind, 1.0, d.drift));
                    for (const auto& o : v.sites) {
                        if (o.id == sid || next.count(o.id) || t.struck.count(o.id) || dist(o, st.x, st.y) > d.rangeKm) continue;
                        if (u("spr", t.id + sid + o.id) < perDt(d.spread * iv, v.dt)) {
                            next[o.id] = iv * 0.8;
                            t.struck.insert(o.id);
                            Chron c;
                            c.type = "fate_spread";
                            c.site = o.id;
                            c.args = {{"threat", t.kind}, {"tid", t.id}, {"place", o.id}, {"place2", sid}};
                            c.sig = d.sig * 0.8;
                            c.mem = "fate_attacked";
                            c.influences = d.influences;
                            out.chron.push_back(std::move(c));
                        }
                    }
                    next[sid] = iv - iv * std::min(1.0, d.decay * v.dt);
                }
                t.at.clear();
                double top = 0;
                for (const auto& [sid, iv] : next)
                    if (iv >= d.endAt * 0.2) t.at[sid] = iv, top = std::max(top, iv);
                t.s = top;
                if (t.at.empty()) endThreat(t, d, "faded", "", t.home);
                continue;
            }
            t.s += v.dt * d.growth;
            t.s -= t.s * std::min(1.0, d.decay * v.dt);
            if (t.s < d.endAt) {
                endThreat(t, d, "faded", "", t.home);
                continue;
            }
            const Site* target = nullptr;
            if (d.move == "roam") {
                std::string skip;
                if (!t.from.empty() && d.spare > 0 && u("spare", t.id) < d.spare)
                    for (const auto& f : s.factions)
                        if (f.id == t.from) skip = f.site;
                target = nearest(t.x, t.y, skip);
                if (target) {
                    const double dd = dist(*target, t.x, t.y);
                    if (dd > d.rangeKm * 0.5) {
                        const double stepKm = std::min(dd - d.rangeKm * 0.5, d.speedKm * v.dt);
                        t.x += (target->x - t.x) / dd * stepKm;
                        t.y += (target->y - t.y) / dd * stepKm;
                    }
                }
            } else {   // lair
                target = nearest(t.x, t.y, "");
            }
            if (target && dist(*target, t.x, t.y) <= d.rangeKm && u("atk", t.id) < perDt(d.attack, v.dt)) strike(t, d, *target);
            if (t.s < d.endAt) endThreat(t, d, "repelled", "", target ? target->id : t.home);
        }
    }

    // --------------------------------------------------------------- factions
    std::string pickLeader(const Site& st, const FactionDef& d, const std::string& tag) const {
        const Person* best = nullptr;
        double bw = 0.0;
        for (const auto& p : st.people) {
            if (!p.adult || deadNow.count(p.id)) continue;
            bool taken = false;
            for (const auto& f : s.factions) taken = taken || f.leader == p.id;
            if (taken) continue;
            double w = 0.2 * u(tag, p.id);
            for (const auto& t : p.traits)
                if (auto it = d.leader.find(t); it != d.leader.end()) w += it->second;
            if (w > bw) bw = w, best = &p;
        }
        return best && bw > 0.3 ? best->id : std::string();
    }
    void factions() {
        // forming
        for (const auto& [fid, d] : r.factions) {
            if (!forSetting(d.settings, v.setting)) continue;
            for (const auto& st : v.sites) {
                if (st.adults < d.minAdults || factionAt(st.id, d.kind)) continue;
                double rate = 0;
                if (d.kind == "cult") {
                    const auto& m = in.at(st.id);
                    rate = d.form * m.at("dread") * (0.3 + m.at("piety_low")) * (1.0 + m.at("omen"));
                } else {
                    rate = d.form * in.at(st.id).at("threat_near");
                }
                if (rate <= 0 || u("form", fid, int(&st - v.sites.data())) >= perDt(r.intensity * rate, v.dt)) continue;
                const std::string leader = pickLeader(st, d, fid + st.id);
                if (leader.empty()) continue;
                Faction f;
                f.id = fid + "#" + std::to_string(++s.counter);
                f.kind = d.kind;
                f.site = st.id;
                f.leader = leader;
                f.since = v.now;
                f.members = std::max(2.0, st.adults * 0.05);
                f.core = {leader};
                if (d.kind == "cult") {
                    // a sealed place near: its rites go to the seal
                    for (const auto& a : s.anchors) {
                        double radius = 3.0;
                        for (const auto& ad : r.anchors)
                            if (ad.id == a.kind) radius = ad.radiusKm;
                        if (!a.broken && dist(st, a.x, a.y) <= radius * 1.5 && u("anch", f.id + a.id) < d.preferAnchor) f.target = a.id;
                    }
                }
                Chron c;
                c.type = d.kind == "cult" ? "fate_cult_founded" : "fate_order_founded";
                c.site = st.id;
                c.args = {{"a", leader}, {"place", st.id}, {"faction", fid}};
                if (!f.target.empty()) c.args["anchor"] = f.target.substr(0, f.target.find('#'));
                c.who = {{leader, d.kind == "cult" ? "cult_leader" : "order_leader"}};
                c.sig = d.sig;
                c.known = d.kind != "cult";
                out.chron.push_back(std::move(c));
                if (!d.drift.is_null()) out.eff.push_back(E("drift", st.id, {}, {}, fid, 1.0, d.drift));
                s.factions.push_back(std::move(f));
            }
        }
        // living
        for (auto& f : s.factions) {
            const FactionDef* dp = fdef(f);
            auto it = byId.find(f.site);
            if (!dp || it == byId.end()) {
                f.kind.clear();
                continue;
            }
            const FactionDef& d = *dp;
            const Site& st = *it->second;
            if (!aliveHere(st, f.leader)) {
                // a new leader from the faithful, else it breaks up
                f.leader.clear();
                for (const auto& q : f.core)
                    if (aliveHere(st, q)) {
                        f.leader = q;
                        break;
                    }
                if (f.leader.empty()) f.leader = pickLeader(st, d, f.id + "lead");
                if (f.leader.empty()) {
                    f.kind.clear();
                    continue;
                }
            }
            std::vector<std::string> core;
            for (const auto& q : f.core)
                if (aliveHere(st, q)) core.push_back(q);
            if (std::find(core.begin(), core.end(), f.leader) == core.end()) core.insert(core.begin(), f.leader);
            f.core = core;
            const double cap = std::max(2.0, st.adults * d.maxFrac);
            const double drive = d.kind == "cult" ? in.at(st.id).at("dread") + 0.2 : in.at(st.id).at("threat_near") + 0.1;
            f.members = std::min(cap, f.members + v.dt * d.recruit * drive * st.adults);
            for (std::size_t i = 0; i < st.people.size() && f.core.size() < 5; ++i) {
                const Person& p = st.people[i];
                if (!p.adult || std::find(f.core.begin(), f.core.end(), p.id) != f.core.end()) continue;
                if (u("core", f.id + p.id) < 0.04 * v.dt * f.members) f.core.push_back(p.id);
            }
            if (d.kind == "cult") {
                if (!f.target.empty() && f.target[0] != 't') {
                    // its rites wear the seal (anchor pressure reads its members)
                }
                const double expose = d.exposure * (f.members / std::max(1, st.adults)) * (0.5 + st.piety);
                if (u("expose", f.id) < perDt(expose, v.dt)) {
                    Chron c;
                    c.type = "fate_cult_exposed";
                    c.site = st.id;
                    c.args = {{"a", f.leader}, {"place", st.id}, {"faction", f.id.substr(0, f.id.find('#'))}};
                    c.who = {{f.leader, "cult_leader"}};
                    c.sig = d.sig + 0.1;
                    c.legend = false;
                    out.chron.push_back(std::move(c));
                    const bool burn = u("burn", f.id) < 0.5;
                    out.eff.push_back(E(burn ? "kill" : "exile", st.id, {}, f.leader, "cult_punished", 1.0));
                    deadNow.insert(f.leader);
                    out.eff.push_back(E("piety", st.id, {}, {}, {}, 0.08));
                    f.kind.clear();
                }
                continue;
            }
            // an order hunts the threats near
            Threat* prey = nullptr;
            double pd = 1e18;
            for (auto& t : s.threats) {
                const ThreatDef* td = tdef(t);
                if (t.kind.empty() || !td || td->move == "spread") continue;
                const double dd = dist(st, t.x, t.y);
                if (dd < d.formRangeKm && dd < pd) pd = dd, prey = &t;
            }
            if (!prey) {
                f.idle += v.dt;
                if (f.idle >= d.idleYears) f.kind.clear();   // disbands quietly
                continue;
            }
            f.idle = 0;
            if (u("engage", f.id) >= perDt(d.engage, v.dt)) continue;
            const ThreatDef& td = *tdef(*prey);
            // the orders near it hunt it together
            double P = f.members * d.fight * (1.0 + 0.1 * f.core.size());
            for (const auto& g : s.factions)
                if (&g != &f && g.kind == "order")
                    if (auto gi = byId.find(g.site); gi != byId.end() && dist(*gi->second, prey->x, prey->y) < d.formRangeKm)
                        P += g.members * d.fight * 0.7;
            const double pWin = P / (P + prey->s);
            if (u("duel", f.id + prey->id) < pWin) {
                prey->s -= P * (0.5 + u("blow", f.id));
                if (prey->s < td.endAt) endThreat(*prey, td, "slain", f.leader, st.id);
            } else {
                // the hunt goes badly: some of the order fall, maybe its head
                const bool headFalls = u("head", f.id) < 0.2;
                f.members *= 0.7;
                if (headFalls) {
                    Chron c;
                    c.type = "fate_order_falls";
                    c.site = st.id;
                    c.args = {{"a", f.leader}, {"place", st.id}, {"threat", prey->kind}, {"tid", prey->id}};
                    c.who = {{f.leader, "hero"}};
                    c.sig = 0.6;
                    c.legend = true;
                    c.mem = "fate_attacked";
                    out.chron.push_back(std::move(c));
                    out.eff.push_back(E("kill", st.id, {}, f.leader, prey->kind, 1.0));
                    deadNow.insert(f.leader);
                }
                out.eff.push_back(E("deaths", st.id, {}, {}, prey->kind, std::min(0.03, f.members * 0.2 / std::max(1, st.pop))));
                prey->s += td.feed * 2;
            }
        }
    }

    void sweep() {
        s.threats.erase(std::remove_if(s.threats.begin(), s.threats.end(), [](const Threat& t) { return t.kind.empty(); }),
                        s.threats.end());
        s.factions.erase(std::remove_if(s.factions.begin(), s.factions.end(), [](const Faction& f) { return f.kind.empty(); }),
                         s.factions.end());
        s.mods.erase(std::remove_if(s.mods.begin(), s.mods.end(), [&](const Mod& m) { return m.until <= v.now; }), s.mods.end());
        // a cult whose summoned threat is gone looks for its next goal
        for (auto& f : s.factions)
            if (f.kind == "cult" && !f.target.empty() && f.target[0] == 't') {
                bool alive = false;
                for (const auto& t : s.threats) alive = alive || t.id == f.target;
                if (!alive) f.target.clear();
            }
    }

    void layout() {
        s.inited = true;
        if (v.sites.empty()) return;
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (const auto& st : v.sites) x0 = std::min(x0, st.x), y0 = std::min(y0, st.y), x1 = std::max(x1, st.x), y1 = std::max(y1, st.y);
        for (const auto& p : r.pressures)
            if (p.scope == "world" && p.start1 > 0) s.world[p.id] = p.start0 + (p.start1 - p.start0) * u("start", p.id);
        const double pad = 2.0;
        for (const auto& d : r.anchors) {
            const int n = d.nmin + int(u("anchors", d.id) * (d.nmax - d.nmin + 1));
            for (int i = 0; i < n; ++i) {
                Anchor a;
                a.id = d.id + "#" + std::to_string(++s.counter);
                a.kind = d.id;
                a.x = x0 - pad + u("ax", a.id) * (x1 - x0 + 2 * pad);
                a.y = y0 - pad + u("ay", a.id) * (y1 - y0 + 2 * pad);
                a.p = d.start * (0.5 + u("ap", a.id));
                s.anchors.push_back(a);
            }
        }
    }
};

} // namespace

Out step(const Rules& r, State& s, const View& v) {
    Step st(r, s, v);
    if (!r.loaded || !r.enabled) return {};
    if (!s.inited) st.layout();
    st.inputs();
    st.pressures();
    st.factions();
    st.phenomena();
    st.threats();
    st.sweep();
    return std::move(st.out);
}

double harvestMult(const Rules& r, const State& s, const std::string& site, double x, double y, double now) {
    double m = 1.0;
    for (const auto& md : s.mods)
        if ((md.site == site || md.site == "*") && md.until > now) m *= md.mult;
    for (const auto& t : s.threats) {
        auto it = r.threats.find(t.kind);
        if (it == r.threats.end() || it->second.move != "lair" || it->second.blight >= 1.0) continue;
        if (std::hypot(t.x - x, t.y - y) <= it->second.rangeKm) m *= it->second.blight;
    }
    return m;
}

} // namespace lr::sim::fate
