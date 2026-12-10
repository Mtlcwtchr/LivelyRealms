// LR-313: what one person knows of another (impressions.hpp).

#include "sim/impressions.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include "sim/outings.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/stats.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

constexpr Tick kTicksPerHour = kTicksPerDay / 24;

double num(const Json& j, const char* k, double d) {
    const auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<double>() : d;
}

std::vector<std::string> strs(const Json& j, const char* k, std::vector<std::string> d) {
    const auto it = j.find(k);
    if (it == j.end() || !it->is_array()) return d;
    std::vector<std::string> out;
    for (const auto& x : *it)
        if (x.is_string()) out.push_back(x.get<std::string>());
    return out;
}

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

double unit(double v) { return std::clamp(v, 0.0, 1.0); }

// An error about 0 with spread ~1 (a sum of three uniforms, deterministic).
double gauss(Rng& r) { return (r.uniform() + r.uniform() + r.uniform() - 1.5) * 2.0; }

void merge(Impression& m, double o, double g, double cap, char src, EntityId by, int day) {
    g = unit(g);
    if (m.conf <= 0.0) m.v = o;
    else m.v = (m.v * m.conf + o * g) / (m.conf + g);
    m.conf = std::min(cap, 1.0 - (1.0 - m.conf) * (1.0 - g));
    m.src = src;
    m.by = by;
    m.day = day;
}

void capAspects(PersonImpressions& p, int cap) {
    while (static_cast<int>(p.of.size()) > cap) {
        auto worst = p.of.begin();
        for (auto it = p.of.begin(); it != p.of.end(); ++it)
            if (it->second.conf < worst->second.conf) worst = it;
        p.of.erase(worst);
    }
}

void capPeople(Character& c, int cap) {
    while (static_cast<int>(c.impressions.size()) > cap) {
        auto worst = c.impressions.begin();
        for (auto it = c.impressions.begin(); it != c.impressions.end(); ++it)
            if (it->second.day < worst->second.day) worst = it;
        c.impressions.erase(worst);
    }
}

} // namespace

ImpressionRules ImpressionRules::fromJson(const Json& j) {
    ImpressionRules r;
    if (const auto a = j.find("acuity"); a != j.end() && a->is_object())
        for (auto it = a->begin(); it != a->end(); ++it) {
            std::map<std::string, double> w;
            if (it->is_object())
                for (auto x = it->begin(); x != it->end(); ++x)
                    if (x->is_number()) w[x.key()] = x->get<double>();
            r.acuity[it.key()] = w;
        }
    r.acuityFloor = num(j, "acuity_floor", r.acuityFloor);
    if (const auto s = j.find("sources"); s != j.end() && s->is_object())
        for (auto it = s->begin(); it != s->end(); ++it) {
            if (!it->is_object()) continue;
            ImpressionSource src;
            src.id = it.key();
            const std::string code = it->value("code", std::string(1, src.id.empty() ? 'g' : src.id[0]));
            src.code = code.empty() ? 'g' : code[0];
            src.acuity = it->value("acuity", src.acuity);
            src.p = num(*it, "p", src.p);
            src.gain = num(*it, "gain", src.gain);
            src.noise = num(*it, "noise", src.noise);
            src.rolls = static_cast<int>(num(*it, "rolls", src.rolls));
            src.cooldownH = num(*it, "cooldown_h", src.cooldownH);
            src.aspects = strs(*it, "aspects", {});
            src.traits = strs(*it, "traits", {});
            r.sources[src.id] = src;
        }
    const Json h = j.value("hearsay", Json::object());
    r.hearP = num(h, "p", r.hearP);
    r.hearConfMult = num(h, "conf_mult", r.hearConfMult);
    r.hearNoise = num(h, "noise", r.hearNoise);
    r.hearMinConf = num(h, "min_conf", r.hearMinConf);
    r.hearCooldownH = num(h, "cooldown_h", r.hearCooldownH);
    r.hearTrust = num(h, "trust", r.hearTrust);
    r.misread = num(j, "misread", r.misread);
    r.kinConf = num(j, "kin_conf", r.kinConf);
    r.confCap = num(j, "conf_cap", r.confCap);
    r.obvious = strs(j, "obvious", r.obvious);
    const Json sh = j.value("show", Json::object());
    r.minConf = num(sh, "min_conf", r.minConf);
    r.sureConf = num(sh, "sure_conf", r.sureConf);
    r.attrPrior = num(sh, "attr_prior", r.attrPrior);
    if (const auto lv = sh.find("levels"); lv != sh.end() && lv->is_array()) {
        r.levels.clear();
        for (const auto& x : *lv)
            if (x.is_number()) r.levels.push_back(x.get<double>());
    }
    r.talkCategories = strs(j, "talk_categories", r.talkCategories);
    const Json sd = j.value("seed", Json::object());
    r.seedMin = num(sd, "min_familiarity", r.seedMin);
    r.seedLooks = static_cast<int>(num(sd, "looks", r.seedLooks));
    r.seedSources = strs(sd, "sources", r.seedSources);
    const Json aq = j.value("talk_acquaint", Json::object());
    r.acqStep = std::clamp(num(aq, "familiarity", r.acqStep), 0.0, 1.0);
    r.acqMin = std::clamp(num(aq, "min", r.acqMin), 0.0, 1.0);
    const Json fg = j.value("forget", Json::object());
    r.forgetGraceDays = static_cast<int>(num(fg, "grace_days", r.forgetGraceDays));
    r.forgetPerDay = num(fg, "per_day", r.forgetPerDay);
    const Json cap = j.value("caps", Json::object());
    r.capPeople = static_cast<int>(num(cap, "people", r.capPeople));
    r.capAspects = static_cast<int>(num(cap, "aspects", r.capAspects));
    if (const auto in = j.find("interest"); in != j.end() && in->is_object())
        for (auto it = in->begin(); it != in->end(); ++it)
            if (it->is_number()) r.interest[it.key()] = it->get<double>();
    return r;
}

const ImpressionRules& impressionRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<ImpressionRules>> cache;
    static const ImpressionRules kDefaults;
    if (c.dir.empty()) return kDefaults;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[data::cacheKey(c.dir)];
    if (!slot) {
        const fs::path p = fs::path(c.dir) / "impressions.json";
        if (data::exists(p)) {
            data::InFile f(p, std::ios::binary);
            slot = std::make_unique<ImpressionRules>(ImpressionRules::fromJson(Json::parse(f)));
        } else {
            slot = std::make_unique<ImpressionRules>();
        }
    }
    return *slot;
}

// --- beliefs -------------------------------------------------------------------------------

double aspectTruth(const Character& c, const std::string& a) {
    if (a.rfind("trait.", 0) == 0) return c.hasTrait(a.substr(6)) ? 1.0 : 0.0;
    auto pick = [&](const std::map<std::string, double>& m, size_t skip) {
        auto it = m.find(a.substr(skip));
        return it == m.end() ? 0.0 : it->second;
    };
    if (a.rfind("skill.", 0) == 0) return pick(c.skills, 6);
    // LR-322: what one is known for: the fame of the work (outings.cpp)
    if (a.rfind("work.", 0) == 0) {
        if (!c.deal.is_object() || !c.deal.contains("fame") || !c.deal["fame"].is_object()) return 0.0;
        return c.deal["fame"].value(a.substr(5), 0.0);
    }
    if (a.rfind("attr.", 0) == 0) {
        // the base (saved): attrsNow is not saved and refreshes on its own beat, so a loaded
        // world would read it otherwise than the one that went on
        const auto& m = c.attrs;
        auto it = m.find(a.substr(5));
        return it == m.end() ? 0.5 : it->second;
    }
    return 0.0;
}

bool knowsWhole(const Character& v, const Character& o) {
    if (v.id == o.id) return true;
    const Status &a = v.status, &b = o.status;
    if (a.family != kNone && a.family == b.family) return true;
    if (a.spouse == o.id || b.spouse == v.id) return true;
    if (a.mother == o.id || a.father == o.id || b.mother == v.id || b.father == v.id) return true;
    return (a.mother != kNone && a.mother == b.mother) || (a.father != kNone && a.father == b.father);
}

Belief beliefOf(const Content& ct, const Character& viewer, const Character& target, const std::string& aspect) {
    const ImpressionRules& R = impressionRules(ct);
    Belief b;
    const bool obvious = aspect.rfind("trait.", 0) == 0 && has(R.obvious, aspect.substr(6));
    if (viewer.id == target.id || obvious || knowsWhole(viewer, target)) {
        b.known = b.exact = true;
        b.v = aspectTruth(target, aspect);
        b.conf = viewer.id == target.id || obvious ? 1.0 : R.kinConf;
        b.src = viewer.id == target.id ? 'm' : obvious ? 'o' : 'k';
        return b;
    }
    const auto p = viewer.impressions.find(target.id);
    if (p == viewer.impressions.end()) return b;
    const auto it = p->second.of.find(aspect);
    if (it == p->second.of.end()) return b;
    b.v = it->second.v;
    b.conf = it->second.conf;
    b.src = it->second.src;
    b.by = it->second.by;
    b.known = b.conf >= R.minConf;
    return b;
}

std::vector<std::pair<std::string, Belief>> believedTraits(const Content& ct, const Character& viewer, const Character& target) {
    std::vector<std::pair<std::string, Belief>> out;
    std::set<std::string> seen;
    auto add = [&](const std::string& tr) {
        if (!seen.insert(tr).second) return;
        const Belief b = beliefOf(ct, viewer, target, "trait." + tr);
        if (b.known && b.v >= 0.5) out.emplace_back(tr, b);
    };
    if (viewer.id == target.id || knowsWhole(viewer, target)) {
        for (const auto& t : target.traits) add(t);
        return out;
    }
    for (const auto& t : impressionRules(ct).obvious)
        if (target.hasTrait(t)) add(t);
    if (const auto p = viewer.impressions.find(target.id); p != viewer.impressions.end())
        for (const auto& [k, m] : p->second.of)
            if (k.rfind("trait.", 0) == 0) add(k.substr(6));
    return out;
}

std::vector<std::pair<std::string, Belief>> believedOf(const Content& ct, const Character& viewer, const Character& target,
                                                       const std::string& prefix) {
    std::vector<std::pair<std::string, Belief>> out;
    if (viewer.id == target.id || knowsWhole(viewer, target)) {
        if (prefix == "skill.")
            for (const auto& [k, v] : target.skills) out.emplace_back(k, beliefOf(ct, viewer, target, prefix + k));
        if (prefix == "attr.")
            for (const auto& [k, v] : target.attrs)
                out.emplace_back(k, beliefOf(ct, viewer, target, prefix + k));
        return out;
    }
    if (const auto p = viewer.impressions.find(target.id); p != viewer.impressions.end())
        for (const auto& [k, m] : p->second.of)
            if (k.rfind(prefix, 0) == 0) {
                const Belief b = beliefOf(ct, viewer, target, k);
                if (b.known) out.emplace_back(k.substr(prefix.size()), b);
            }
    return out;
}

int impressionLevel(const ImpressionRules& R, double v) {
    int l = 0;
    for (double x : R.levels)
        if (v >= x) ++l;
    return l;
}

// --- learning ------------------------------------------------------------------------------

double impressionAcuity(const ImpressionRules& R, const std::string& id, const Character& obs, const std::vector<std::string>& skills) {
    const auto it = R.acuity.find(id);
    if (it == R.acuity.end()) return 0.5;
    double s = 0.0, wsum = 0.0;
    for (const auto& [k, w] : it->second) {
        double v = 0.0;
        if (k == "own") {
            for (const auto& sk : skills) v = std::max(v, aspectTruth(obs, "skill." + sk));
        } else {
            v = aspectTruth(obs, k);
        }
        s += w * std::min(1.0, v);
        wsum += std::abs(w);
    }
    const double a = wsum > 0 ? s / wsum : 0.5;
    return unit(R.acuityFloor + (1.0 - R.acuityFloor) * unit(a));
}

namespace {

// The trait pool for a misreading: the source's traits ("*" = every trait not obvious).
std::vector<std::string> traitPool(const Content& ct, const ImpressionRules& R, const ImpressionSource& S) {
    std::vector<std::string> out;
    if (has(S.traits, "*")) {
        for (const auto& [id, d] : ct.traits)
            if (!has(R.obvious, id)) out.push_back(id);
    } else {
        for (const auto& t : S.traits)
            if (!has(R.obvious, t)) out.push_back(t);
    }
    return out;
}

int lookOnce(World& w, Character& obs, const Character& t, const ImpressionRules& R, const ImpressionSource& S,
             const std::vector<std::string>& skills, Rng& rng, PersonImpressions& P) {
    const double a = impressionAcuity(R, S.acuity, obs, skills);
    if (!rng.chance(unit(S.p * (0.5 + a)))) return 0;
    // what may be seen this way, the less known the likelier
    std::vector<std::string> cand;
    for (const auto& as : S.aspects) {
        if (as == "$skill") {
            for (const auto& sk : skills) cand.push_back("skill." + sk);
        } else {
            cand.push_back(as);
        }
    }
    const bool any = has(S.traits, "*");
    for (const auto& tr : t.traits)
        if (!has(R.obvious, tr) && (any || has(S.traits, tr))) cand.push_back("trait." + tr);
    for (const auto& [k, m] : P.of) // a trait believed wrongly may be set right
        if (k.rfind("trait.", 0) == 0 && !has(cand, k) && (any || has(S.traits, k.substr(6)))) cand.push_back(k);
    const std::vector<std::string> pool = traitPool(w.content(), R, S);
    if (cand.empty() && pool.empty()) return 0;
    std::string pick;
    double o = 0.0;
    // a misreading: a trait seen where there is none
    if (!pool.empty() && rng.chance(R.misread * (1.0 - a))) {
        std::vector<std::string> notHeld;
        for (const auto& tr : pool)
            if (!t.hasTrait(tr)) notHeld.push_back(tr);
        if (!notHeld.empty()) {
            pick = "trait." + notHeld[static_cast<size_t>(rng.irange(0, static_cast<int>(notHeld.size()) - 1))];
            o = 1.0;
        }
    }
    if (pick.empty()) {
        if (cand.empty()) return 0;
        double sum = 0.0;
        std::vector<double> wts;
        for (const auto& c : cand) {
            const auto it = P.of.find(c);
            const double wv = 1.1 - (it == P.of.end() ? 0.0 : it->second.conf);
            wts.push_back(wv);
            sum += wv;
        }
        double r = rng.uniform() * sum;
        size_t i = 0;
        for (; i + 1 < cand.size() && r >= wts[i]; ++i) r -= wts[i];
        pick = cand[i];
        o = aspectTruth(t, pick);
        if (pick.rfind("trait.", 0) != 0) o = std::max(0.0, o + S.noise * (1.0 - a) * gauss(rng));
    }
    merge(P.of[pick], o, S.gain * (0.5 + 0.5 * a), R.confCap, S.code, kNone, w.day());
    return 1;
}

} // namespace

int observePerson(World& w, Character& obs, const Character& t, const std::string& src, const std::vector<std::string>& skills,
                  bool force) {
    if (obs.id == t.id || obs.isAnimal() || t.isAnimal() || !obs.body.alive) return 0;
    if (knowsWhole(obs, t)) return 0;
    const ImpressionRules& R = impressionRules(w.content());
    const auto sit = R.sources.find(src);
    if (sit == R.sources.end()) return 0;
    const ImpressionSource& S = sit->second;
    PersonImpressions& P = obs.impressions[t.id];
    const Tick now = w.now();
    if (!force)
        if (const auto l = P.last.find(S.code); l != P.last.end() && now - l->second < static_cast<Tick>(S.cooldownH * kTicksPerHour))
            return 0;
    P.last[S.code] = now;
    Rng rng = w.rng(obs.id, "impr:" + src + ":" + std::to_string(t.id) + ":" + std::to_string(P.looks++));
    int n = 0;
    for (int i = 0; i < S.rolls; ++i) n += lookOnce(w, obs, t, R, S, skills, rng, P);
    if (n > 0) P.day = w.day();
    capAspects(P, R.capAspects);
    capPeople(obs, R.capPeople);
    return n;
}

bool passImpression(World& w, Character& teller, Character& listener) {
    if (teller.id == listener.id || teller.isAnimal() || listener.isAnimal()) return false;
    const ImpressionRules& R = impressionRules(w.content());
    Rng rng = w.rng(teller.id, "impr:hear:" + std::to_string(listener.id));
    if (!rng.chance(R.hearP)) return false;
    // whom to tell of: someone the teller believes something of; one the listener knows is better
    struct Cand {
        EntityId who;
        double wt;
    };
    std::vector<Cand> people;
    double sum = 0.0;
    for (const auto& [id, p] : teller.impressions) {
        if (id == listener.id || id == teller.id) continue;
        const Character* s = w.character(id);
        if (!s || s->isAnimal() || knowsWhole(listener, *s)) continue;
        bool any = false;
        for (const auto& [k, m] : p.of) any = any || m.conf >= R.hearMinConf;
        if (!any) continue;
        const double wt = (listener.relations.count(id) || listener.impressions.count(id)) ? 2.0 : 1.0;
        people.push_back({id, wt});
        sum += wt;
    }
    if (people.empty()) return false;
    double r = rng.uniform() * sum;
    size_t i = 0;
    for (; i + 1 < people.size() && r >= people[i].wt; ++i) r -= people[i].wt;
    const EntityId about = people[i].who;
    const PersonImpressions& tp = teller.impressions.at(about);
    // the belief told: the surest, ties by the roll
    std::string pick;
    double best = -1.0;
    for (const auto& [k, m] : tp.of) {
        if (m.conf < R.hearMinConf) continue;
        const double s = m.conf + 0.3 * rng.uniform();
        if (s > best) best = s, pick = k;
    }
    if (pick.empty()) return false;
    if (!mayTellWork(w, teller, listener, pick)) return false; // LR-322: a secret trade only to the trusted
    const Impression& said = tp.of.at(pick);
    PersonImpressions& P = listener.impressions[about];
    const Tick now = w.now();
    if (const auto l = P.last.find('h'); l != P.last.end() && now - l->second < static_cast<Tick>(R.hearCooldownH * kTicksPerHour))
        return false;
    P.last['h'] = now;
    double o = said.v;
    if (pick.rfind("trait.", 0) == 0) {
        if (rng.chance(R.hearNoise)) o = o >= 0.5 ? 0.0 : 1.0; // word gets twisted
    } else {
        o = std::max(0.0, o + R.hearNoise * gauss(rng));
    }
    double trust = 0.0;
    if (const auto rel = listener.relations.find(teller.id); rel != listener.relations.end()) trust = rel->second.trust;
    const double g = said.conf * R.hearConfMult * (1.0 - R.hearTrust + R.hearTrust * unit(0.5 + 0.5 * trust));
    merge(P.of[pick], o, g, std::min(R.confCap, said.conf), 'h', teller.id, w.day());
    P.day = w.day();
    capAspects(P, R.capAspects);
    capPeople(listener, R.capPeople);
    return true;
}

void learnAspect(World& w, Character& obs, const Character& t, const std::string& aspect, double gain, char src, EntityId by) {
    if (obs.id == t.id || obs.isAnimal() || t.isAnimal() || !obs.body.alive || gain <= 0.0) return;
    if (knowsWhole(obs, t)) return;
    const ImpressionRules& R = impressionRules(w.content());
    PersonImpressions& P = obs.impressions[t.id];
    merge(P.of[aspect], aspectTruth(t, aspect), gain, R.confCap, src, by, w.day());
    P.day = w.day();
    capAspects(P, R.capAspects);
    capPeople(obs, R.capPeople);
}

std::vector<std::string> actSkills(const InteractionDef& d) {
    std::vector<std::string> out;
    auto add = [&](const std::string& s) {
        if (!s.empty() && s[0] != '$' && !has(out, s)) out.push_back(s);
    };
    for (const auto& e : d.eff)
        if (e.subject == "skill" && !e.onTarget && !e.onWitnesses && e.signedDelta() > 0.0) add(e.key);
    add(d.chance.skill);
    if (d.combat.set) add(d.combat.attackSkill);
    return out;
}

void impressionsAfterAct(World& w, Character& doer, const InteractionDef& d, Character* tc, bool success,
                         const std::vector<EntityId>& wit) {
    if (doer.isAnimal()) return;
    const ImpressionRules& R = impressionRules(w.content());
    const std::vector<std::string> skills = actSkills(d);
    const bool fight = d.combat.set || d.category == "violence";
    const std::string src = fight ? "fight" : !skills.empty() ? "work" : "glance";
    for (EntityId id : wit)
        if (Character* o = w.character(id); o && o->id != doer.id) observePerson(w, *o, doer, src, skills);
    if (!tc || tc->isAnimal() || tc->id == doer.id || !tc->body.alive) return;
    if (fight) {
        observePerson(w, *tc, doer, "fight", skills);
        std::vector<std::string> back;
        if (d.combat.set) back.push_back(d.combat.defenseSkill);
        observePerson(w, doer, *tc, "fight", back);
        return;
    }
    const bool talk = has(R.talkCategories, d.category) || (d.social.is_object() && !d.social.empty());
    if (talk && success) {
        observePerson(w, *tc, doer, "talk");
        observePerson(w, doer, *tc, "talk");
        passImpression(w, doer, *tc);
        passImpression(w, *tc, doer);
        return;
    }
    observePerson(w, *tc, doer, src, skills);
    observePerson(w, doer, *tc, "glance");
}

void acquaintByTalk(World& w, Character& a, Character& b) {
    if (&a == &b || a.isAnimal() || b.isAnimal() || !a.body.alive || !b.body.alive) return;
    const ImpressionRules& R = impressionRules(w.content());
    for (auto [x, y] : {std::pair<Character*, Character*>{&a, &b}, {&b, &a}}) {
        double& f = x->relations[y->id].familiarity;
        f = std::clamp(std::max(f, R.acqMin) + R.acqStep, 0.0, 1.0);
        observePerson(w, *x, *y, "talk");
    }
}

int seedImpressions(World& w, Character& obs, const Character& t) {
    if (obs.id == t.id || obs.isAnimal() || t.isAnimal() || knowsWhole(obs, t)) return 0;
    const ImpressionRules& R = impressionRules(w.content());
    const auto rel = obs.relations.find(t.id);
    const double fam = rel == obs.relations.end() ? 0.0 : rel->second.familiarity;
    if (fam < R.seedMin) return 0;
    auto pit = obs.impressions.find(t.id);
    if (pit != obs.impressions.end() && pit->second.seeded) return 0;
    obs.impressions[t.id].seeded = true;
    // the other's own work: the skills they practise most
    std::vector<std::pair<double, std::string>> top;
    for (const auto& [k, v] : t.skills) top.push_back({v, k});
    std::sort(top.rbegin(), top.rend());
    std::vector<std::string> skills;
    for (size_t i = 0; i < top.size() && i < 2; ++i) skills.push_back(top[i].second);
    const int looks = static_cast<int>(std::lround(fam * R.seedLooks));
    int n = 0;
    for (int i = 0; i < looks && !R.seedSources.empty(); ++i)
        n += observePerson(w, obs, t, R.seedSources[static_cast<size_t>(i) % R.seedSources.size()], skills, true);
    for (auto& [k, m] : obs.impressions[t.id].of)
        if (m.src != 'h') m.src = 's';
    return n;
}

int impressionsLook(World& w, EntityId viewer, EntityId target) {
    Character* v = w.character(viewer);
    const Character* t = w.character(target);
    if (!v || !t || v->id == t->id || v->isAnimal() || t->isAnimal()) return 0;
    int n = seedImpressions(w, *v, *t);
    if (dist(v->pos, t->pos) <= w.content().config.perceptionRadiusM) n += observePerson(w, *v, *t, "glance");
    return n;
}

void impressionsDaily(World& w) {
    const ImpressionRules& R = impressionRules(w.content());
    const int today = w.day();
    std::vector<EntityId> ids;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) ids.push_back(id);
    for (EntityId id : ids) {
        Character* c = w.character(id);
        if (!c) continue;
        // long acquaintances not yet seeded
        std::vector<EntityId> seed;
        for (const auto& [oid, rel] : c->relations)
            if (rel.familiarity >= R.seedMin) {
                const auto p = c->impressions.find(oid);
                if (p == c->impressions.end() || !p->second.seeded) seed.push_back(oid);
            }
        for (EntityId oid : seed)
            if (const Character* o = w.character(oid); o && !o->isAnimal()) seedImpressions(w, *c, *o);
        // what was not renewed fades
        for (auto it = c->impressions.begin(); it != c->impressions.end();) {
            const Character* o = w.character(it->first);
            if (!o) {
                it = c->impressions.erase(it);
                continue;
            }
            if (today - it->second.day > R.forgetGraceDays)
                for (auto& [k, m] : it->second.of) m.conf *= 1.0 - R.forgetPerDay;
            ++it;
        }
    }
}

double believedInterest(const Content& ct, const Character& a, const Character& b) {
    const ImpressionRules& R = impressionRules(ct);
    double s = 0.0;
    for (const auto& [aspect, wt] : R.interest) {
        const Belief bl = beliefOf(ct, a, b, aspect);
        if (!bl.known) continue;
        const double v = aspect.rfind("attr.", 0) == 0 ? bl.v - R.attrPrior : bl.v;
        s += wt * v * bl.conf;
    }
    return s;
}

Json impressionsReport(const World& w, const Character& c) {
    int people = 0, aspects = 0, wrong = 0;
    std::map<std::string, int> bySrc;
    for (const auto& [id, p] : c.impressions) {
        const Character* o = w.character(id);
        if (!o) continue;
        ++people;
        for (const auto& [k, m] : p.of) {
            ++aspects;
            ++bySrc[std::string(1, m.src)];
            if (std::abs(m.v - aspectTruth(*o, k)) > 0.25) ++wrong;
        }
    }
    return {{"people", people}, {"aspects", aspects}, {"wrong", wrong}, {"src", bySrc}};
}

void validateImpressions(const Content& c, ValidationReport& r) {
    const ImpressionRules& R = impressionRules(c);
    const StatRules* sr = statRules(c);
    auto statKnown = [&](const std::string& id) {
        if (!sr) return true;
        for (const auto& s : sr->stats)
            if (s.id == id) return true;
        return false;
    };
    auto check = [&](const std::string& where, const std::string& k) {
        if (k == "own" || k == "$skill") return;
        if (k.rfind("attr.", 0) == 0) {
            if (!statKnown(k.substr(5))) r.errors.push_back("impressions.json: " + where + " names unknown stat '" + k + "'");
        } else if (k.rfind("trait.", 0) == 0) {
            if (!c.traits.count(k.substr(6))) r.errors.push_back("impressions.json: " + where + " names unknown trait '" + k + "'");
        } else if (k.rfind("skill.", 0) != 0) {
            r.errors.push_back("impressions.json: " + where + ": '" + k + "' is not attr.|skill.|trait.");
        }
    };
    for (const auto& [id, w] : R.acuity)
        for (const auto& [k, x] : w) check("acuity." + id, k);
    for (const auto& [id, s] : R.sources) {
        if (!R.acuity.count(s.acuity)) r.errors.push_back("impressions.json: source " + id + " has unknown acuity '" + s.acuity + "'");
        for (const auto& a : s.aspects) check("sources." + id, a);
        for (const auto& t : s.traits)
            if (t != "*" && !c.traits.count(t)) r.errors.push_back("impressions.json: source " + id + " names unknown trait '" + t + "'");
    }
    for (const auto& t : R.obvious)
        if (!c.traits.count(t) && t != "noble" && t != "clergy" && t != "burgher")
            r.warnings.push_back("impressions.json: obvious trait '" + t + "' is not in traits");
    for (const auto& s : R.seedSources) // no file (a test pack): no sources, nothing seeded
        if (!R.sources.empty() && !R.sources.count(s)) r.errors.push_back("impressions.json: seed source '" + s + "' is not a source");
    for (const auto& [k, x] : R.interest) check("interest", k);
    if (R.levels.size() != 4) r.errors.push_back("impressions.json: show.levels must have 4 bands");
}

} // namespace lr::sim
