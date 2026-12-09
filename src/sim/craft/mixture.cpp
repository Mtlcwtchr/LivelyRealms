// LR-282: mixtures (see mixture.hpp).

#include "sim/craft/mixture.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>

#include <nlohmann/json.hpp>

#include "sim/content.hpp"
#include "sim/data_fs.hpp"

namespace lr::sim::craft {

namespace {

using Json = nlohmann::json;

double clamp01(double x) { return std::clamp(x, 0.0, 1.0); }

std::vector<std::string> strs(const Json& j) {
    std::vector<std::string> v;
    if (j.is_array())
        for (const auto& s : j)
            if (s.is_string()) v.push_back(s.get<std::string>());
    return v;
}

std::map<std::string, double> nums(const Json& j) {
    std::map<std::string, double> m;
    if (j.is_object())
        for (auto it = j.begin(); it != j.end(); ++it)
            if (it.value().is_number()) m[it.key()] = it.value().get<double>();
    return m;
}

MixRules parseRules(const Json& j) {
    MixRules r;
    if (!j.is_object()) {
        r.errors.push_back("mixtures.json: not an object");
        return r;
    }
    r.cfg = nums(j.value("config", Json::object()));
    const Json cook = j.value("cook", Json::object());
    r.cookByTag = nums(cook.value("rate_by_tag", Json::object()));
    for (const auto& s : cook.value("stages", Json::array()))
        if (s.is_object()) r.stages.emplace_back(s.value("id", std::string()), s.value("to", 1.0));
    std::sort(r.stages.begin(), r.stages.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    const Json effs = j.value("effects", Json::object());
    for (auto it = effs.begin(); it != effs.end(); ++it) {
        if (!it.value().is_object()) continue;
        if (it.value().contains("volatility")) r.effVolatility[it.key()] = it.value().value("volatility", 0.0);
        if (it.value().contains("soluble")) r.effSoluble[it.key()] = strs(it.value()["soluble"]);
    }
    const Json solv = j.value("solvents", Json::object());
    for (auto it = solv.begin(); it != solv.end(); ++it) r.solvents[it.key()] = strs(it.value());
    r.tasteAxes = strs(j.value("taste_axes", Json::array()));
    r.medicinal = strs(j.value("medicinal", Json::array()));
    r.fallback = j.value("fallback", std::string("slop"));
    r.fermentTo = j.value("ferment_to", std::string("alcohol"));
    for (const auto& a : j.value("archetypes", Json::array())) {
        if (!a.is_object()) continue;
        MixArchetype t;
        t.id = a.value("id", std::string());
        t.category = a.value("category", std::string());
        t.form = a.value("form", std::string());
        t.item = a.value("item", std::string());
        t.tags = strs(a.value("tags", Json::array()));
        std::string err;
        t.when = Expr::compile(a.value("when", std::string()), &err);
        if (!err.empty()) r.errors.push_back("archetype " + t.id + ": " + err);
        if (t.id.empty()) r.errors.push_back("archetype without id");
        r.archetypes.push_back(std::move(t));
    }
    if (r.stages.empty()) r.errors.push_back("cook.stages is empty");
    return r;
}

double cookRate(const MixRules& r, const Ingredient& in) {
    if (in.liquid()) return 0.0;
    double best = 0.0;
    for (const auto& t : in.tags)
        if (auto it = r.cookByTag.find(t); it != r.cookByTag.end()) best = std::max(best, it->second);
    return best;
}

double pget(const std::map<std::string, double>& p, const std::string& k) {
    auto it = p.find(k);
    return it == p.end() ? 0.0 : it->second;
}

void prune(Mixture& m) {
    m.parts.erase(std::remove_if(m.parts.begin(), m.parts.end(), [](const Ingredient& i) { return i.mass <= 1e-6; }),
                  m.parts.end());
    for (auto it = m.dissolved.begin(); it != m.dissolved.end();)
        it = it->second <= 1e-9 ? m.dissolved.erase(it) : std::next(it);
}

// The solvents present: a solvent id is present when a liquid part carries any of its tags.
std::set<std::string> solventsIn(const MixRules& r, const Mixture& m) {
    std::set<std::string> out;
    for (const auto& in : m.parts) {
        if (!in.liquid()) continue;
        for (const auto& [id, tags] : r.solvents)
            for (const auto& t : tags)
                if (in.tags.count(t)) out.insert(id);
    }
    return out;
}

bool solubleIn(const MixRules& r, const std::string& eff, const std::set<std::string>& present) {
    auto it = r.effSoluble.find(eff);
    if (it == r.effSoluble.end() && eff.rfind("aspect.", 0) == 0) it = r.effSoluble.find("aspect.");
    if (it == r.effSoluble.end()) it = r.effSoluble.find("*");
    if (it == r.effSoluble.end()) return !present.empty();
    for (const auto& s : it->second)
        if (present.count(s)) return true;
    return false;
}

bool wet(const MixRules& r, const Mixture& m) {
    const double total = m.mass();
    return total > 0 && m.liquidMass() / total >= r.c("wet_share", 0.25);
}

// One sub-step of extraction into whatever solvent is there.
void extract(const MixRules& r, Mixture& m, double hours, double level) {
    const auto present = solventsIn(r, m);
    if (present.empty() || hours <= 0) return;
    for (auto& in : m.parts) {
        if (in.liquid()) continue;
        const double pull = 1.0 - std::exp(-r.c("soak_rate", 0.35) * (r.c("soak_base", 0.25) + in.fineness) * hours *
                                           (1.0 + r.c("soak_heat", 2.0) * level));
        if (pull <= 0) continue;
        for (auto& [e, k] : in.effects) {
            if (k <= 0 || !solubleIn(r, e, present)) continue;
            const double moved = k * pull;
            m.dissolved[e] += moved * in.mass;
            k -= moved;
        }
        in.soaked = 1.0 - (1.0 - in.soaked) * (1.0 - pull);
        m.steeped[in.material] += pull * in.mass;
    }
}

struct ProfileCtx : ExprCtx {
    const MixProfile& P;
    explicit ProfileCtx(const MixProfile& p) : P(p) {}
    double var(const std::string& n) const override {
        if (n == "liquid") return P.liquid;
        if (n == "solid") return 1.0 - P.liquid;
        if (n == "nutrition") return P.nutrition;
        if (n == "toxic") return P.toxic;
        if (n == "potency") return P.potency;
        if (n == "stability") return P.stability;
        if (n == "temp") return P.temp;
        if (n == "cook") return P.cook;
        if (n == "alcohol") return P.alcohol;
        if (n == "mass") return P.mass;
        if (n.rfind("stage.", 0) == 0) return P.stage == n.substr(6) ? 1.0 : 0.0;
        if (n.rfind("texture.", 0) == 0) return P.texture == n.substr(8) ? 1.0 : 0.0;
        if (n.rfind("taste.", 0) == 0) return pget(P.taste, n.substr(6));
        return 0.0;
    }
    double sym(const std::string& fn, const std::string& arg) const override {
        if (fn == "eff") return pget(P.effects, arg);
        if (fn == "tag") return P.tags.count(arg) ? 1.0 : 0.0;
        if (fn == "mass") return arg.empty() ? P.mass : pget(P.share, arg);
        if (fn == "has") return pget(P.share, arg) > 1e-9 || P.tags.count(arg) ? 1.0 : 0.0;
        return 0.0;
    }
};

} // namespace

// ------------------------------------------------------------------ rules

double MixRules::c(const std::string& k, double dflt) const {
    auto it = cfg.find(k);
    return it == cfg.end() ? dflt : it->second;
}

const MixArchetype* MixRules::archetype(const std::string& id) const {
    for (const auto& a : archetypes)
        if (a.id == id) return &a;
    return nullptr;
}

double MixRules::volatilityOf(const std::string& effect) const {
    if (auto it = effVolatility.find(effect); it != effVolatility.end()) return it->second;
    if (effect.rfind("aspect.", 0) == 0)
        if (auto it = effVolatility.find("aspect."); it != effVolatility.end()) return it->second;
    if (auto it = effVolatility.find("*"); it != effVolatility.end()) return it->second;
    return 0.0;
}

MixRules loadMixRules(const std::string& path) {
    if (!data::exists(path)) {
        MixRules r;
        r.errors.push_back("no " + path);
        return r;
    }
    return parseRules(data::readJson(path));
}

const MixRules* mixRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<MixRules>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    if (auto it = cache.find(key); it != cache.end()) return it->second.get();
    const std::string path = c.dir + "/craft/mixtures.json";
    std::unique_ptr<MixRules> r;
    if (data::exists(path)) r = std::make_unique<MixRules>(loadMixRules(path));
    const MixRules* out = r.get();
    cache[key] = std::move(r);
    return out;
}

// ------------------------------------------------------------------ mixture

double Mixture::mass() const {
    double s = 0.0;
    for (const auto& p : parts) s += p.mass;
    return s;
}

double Mixture::liquidMass() const {
    double s = 0.0;
    for (const auto& p : parts)
        if (p.liquid()) s += p.mass;
    return s;
}

Ingredient ingredientOf(const CraftData& d, const std::string& material, double mass) {
    Ingredient in;
    in.material = material;
    in.mass = mass;
    if (const MaterialDef* m = d.material(material)) {
        in.p = m->p;
        for (const auto& e : m->effects) in.effects[e.id] = std::max(in.effects[e.id], e.k);
        in.tags.insert(m->tags.begin(), m->tags.end());
        if (m->shape == "powder") in.fineness = 1.0;
    }
    return in;
}

Ingredient ingredientOf(const CraftData& d, const Item& it, double mass) {
    Ingredient in = ingredientOf(d, it.material, mass > 0 ? mass : itemMass(d, it));
    for (const auto& [k, v] : it.p) in.p[k] = v;
    if (!it.effects.empty()) in.effects = it.effects;
    in.tags.insert(it.tags.begin(), it.tags.end());
    if (it.shape == "liquid") in.tags.insert("liquid");
    if (it.shape == "powder") in.fineness = 1.0;
    return in;
}

Mixture& add(Mixture& m, Ingredient in) {
    m.log.push_back({"add", in.mass, 0.0});
    m.parts.push_back(std::move(in));
    return m;
}

void cut(const MixRules& r, Mixture& m, size_t i, double fineness) {
    if (i >= m.parts.size()) return;
    auto& in = m.parts[i];
    in.fineness = std::max(in.fineness, std::min(clamp01(fineness), r.c("cut_max", 0.6)));
    in.history.push_back({"cut", fineness, 0.0});
}

void grind(const MixRules& r, Mixture& m, size_t i, double fineness) {
    (void)r;
    if (i >= m.parts.size()) return;
    auto& in = m.parts[i];
    in.fineness = std::max(in.fineness, clamp01(fineness));
    in.history.push_back({"grind", fineness, 0.0});
}

void heat(const CraftData& d, const MixRules& r, Mixture& m, double level, double hours) {
    (void)d;
    level = clamp01(level);
    if (hours <= 0) return;
    const double step = std::max(0.01, r.c("heat_dt", 0.25));
    const int n = std::max(1, static_cast<int>(std::ceil(hours / step - 1e-9)));
    const double dt = hours / n;
    const double boil = r.c("boil_heat", 0.45), aromaMin = r.c("aroma_min", 0.6);
    for (int s = 0; s < n; ++s) {
        const bool isWet = wet(r, m);
        // liquid boils away above the boiling heat, the more volatile the faster
        if (level > boil)
            for (auto& in : m.parts)
                if (in.liquid())
                    in.mass -= in.mass * std::min(1.0, r.c("evap_rate", 0.6) * (level - boil) * dt *
                                                           (0.5 + pget(in.p, "volatility")));
        // cooking: a wet pot never goes past "over"
        for (auto& in : m.parts) {
            const double rate = cookRate(r, in);
            if (rate <= 0) continue;
            const double add = rate * level * dt * (0.6 + 0.4 * in.fineness);
            const double cap = isWet ? std::max(in.cook, r.c("wet_cook_cap", 0.8)) : 1.0;
            in.cook = std::min(cap, in.cook + add);
        }
        // aromas cook off in an open pot
        if (level > 0) {
            auto loss = [&](const std::string& e) {
                const double v = r.volatilityOf(e);
                return v >= aromaMin ? std::exp(-r.c("aroma_loss", 0.8) * v * level * dt) : 1.0;
            };
            for (auto& in : m.parts)
                for (auto& [e, k] : in.effects) k *= loss(e);
            for (auto& [e, a] : m.dissolved) a *= loss(e);
        }
        if (isWet) extract(r, m, dt, level);
        prune(m);
    }
    m.temp = std::max(m.temp, level);
    for (auto& in : m.parts) in.history.push_back({"heat", hours, level});
    m.log.push_back({"heat", hours, level});
}

void soak(const MixRules& r, Mixture& m, double hours, double level) {
    extract(r, m, hours, clamp01(level));
    const char* op = level > 0 ? "infuse" : "soak";
    for (auto& in : m.parts)
        if (!in.liquid()) in.history.push_back({op, hours, level});
    m.log.push_back({op, hours, level});
}

void combine(Mixture& m, const Mixture& other, double share) {
    share = clamp01(share);
    const double a = m.mass(), b = other.mass() * share;
    for (auto in : other.parts) {
        in.mass *= share;
        if (in.mass > 1e-6) m.parts.push_back(std::move(in));
    }
    for (const auto& [e, v] : other.dissolved) m.dissolved[e] += v * share;
    for (const auto& [e, v] : other.steeped) m.steeped[e] += v * share;
    if (a + b > 0) m.temp = (m.temp * a + other.temp * b) / (a + b);
    m.log.push_back({"combine", share, 0.0});
}

void ferment(const CraftData& d, const MixRules& r, Mixture& m, double hours) {
    if (hours <= 0 || !wet(r, m)) return;
    const double conv = 1.0 - std::exp(-r.c("ferment_rate", 0.02) * hours);
    const double yield = r.c("ferment_yield", 0.5), sweetLoss = r.c("ferment_sweet_loss", 0.8);
    double made = 0.0;
    for (auto& in : m.parts) {
        const double sugar = pget(in.p, "sugar");
        if (sugar <= 0) continue;
        const double turned = in.mass * sugar * conv;
        made += turned * yield;
        in.mass -= turned * yield;
        in.p["sugar"] = sugar * (1.0 - conv);
        if (auto it = in.effects.find("sweet"); it != in.effects.end()) it->second *= 1.0 - conv * sweetLoss;
        in.fermented = 1.0 - (1.0 - in.fermented) * (1.0 - conv);
        in.tags.insert("fermented");
        in.history.push_back({"ferment", hours, 0.0});
    }
    if (auto it = m.dissolved.find("sweet"); it != m.dissolved.end()) it->second *= 1.0 - conv * sweetLoss;
    if (made > 1e-6) {
        Ingredient al = ingredientOf(d, r.fermentTo, made);
        al.history.push_back({"ferment", hours, 0.0});
        m.parts.push_back(std::move(al));
    }
    m.log.push_back({"ferment", hours, 0.0});
    prune(m);
}

void dry(const MixRules& r, Mixture& m, double hours) {
    if (hours <= 0) return;
    const double conv = 1.0 - std::exp(-r.c("dry_rate", 0.05) * hours);
    for (auto& in : m.parts) {
        if (in.liquid()) {
            in.mass *= 1.0 - conv;
            continue;
        }
        const double moist = pget(in.p, "moisture");
        in.mass -= in.mass * moist * conv;
        in.p["moisture"] = moist * (1.0 - conv);
        if (auto it = in.effects.find("fresh"); it != in.effects.end()) it->second *= 1.0 - 0.5 * conv;
        in.dried = 1.0 - (1.0 - in.dried) * (1.0 - conv);
        in.tags.insert("dried");
        in.history.push_back({"dry", hours, 0.0});
    }
    m.log.push_back({"dry", hours, 0.0});
    prune(m);
}

void calcine(const CraftData& d, const MixRules& r, Mixture& m, double hours) {
    (void)d;
    if (hours <= 0) return;
    const double conv = 1.0 - std::exp(-r.c("calcine_rate", 0.3) * hours);
    for (auto& in : m.parts) {
        if (in.liquid()) {
            in.mass = 0.0;
            continue;
        }
        const bool mineral = in.tags.count("mineral") || in.tags.count("metal") || in.tags.count("stone") ||
                             in.tags.count("metal_raw");
        if (!mineral) in.mass *= 1.0 - conv * r.c("calcine_loss", 0.7);
        for (auto& [e, k] : in.effects)
            if (e.rfind("aspect.", 0) != 0) k *= 1.0 - conv;
        in.cook = 1.0;
        in.calcined = conv >= 0.5;
        in.fineness = std::max(in.fineness, conv);
        in.tags.insert("calcined");
        in.history.push_back({"calcine", hours, 1.0});
    }
    m.dissolved.clear();
    m.log.push_back({"calcine", hours, 1.0});
    prune(m);
}

Mixture strain(Mixture& m) {
    Mixture out;
    std::vector<Ingredient> keep;
    for (auto& in : m.parts) (in.liquid() ? out.parts : keep).push_back(std::move(in));
    m.parts = std::move(keep);
    out.dissolved = std::move(m.dissolved);
    m.dissolved.clear();
    out.steeped = m.steeped;
    out.temp = m.temp;
    out.log = m.log;
    out.log.push_back({"strain", 1.0, 0.0});
    m.log.push_back({"strain", 0.0, 0.0});
    return out;
}

Mixture distill(const CraftData& d, const MixRules& r, Mixture& m, double level, double fraction) {
    Mixture cond;
    level = clamp01(level);
    fraction = clamp01(fraction);
    const double point = r.c("distill_point", 1.1) - level, soft = std::max(0.01, r.c("distill_soft", 0.2));
    auto share = [&](double v) { return fraction * clamp01((v - point) / soft + 0.5); };
    std::vector<Ingredient> moved;
    for (auto& in : m.parts) {
        const double s = share(pget(in.p, "volatility"));
        if (s <= 0) continue;
        const MaterialDef* md = d.material(in.material);
        std::string to;
        if (md)
            for (const auto& rf : md->refine)
                if (rf.process == "distill") to = rf.to;
        if (!to.empty()) { // wine gives spirit: only its volatile part comes over
            const double out = in.mass * s * r.c("refine_yield", 0.35);
            in.mass -= out;
            Ingredient sp = ingredientOf(d, to, out);
            sp.history = in.history;
            sp.history.push_back({"distill", fraction, level});
            moved.push_back(std::move(sp));
        } else {
            Ingredient cp = in;
            cp.mass = in.mass * s;
            in.mass -= cp.mass;
            cp.history.push_back({"distill", fraction, level});
            moved.push_back(std::move(cp));
        }
    }
    // the volatile part of what is in the pieces and in the liquor comes over as essence
    for (auto& in : m.parts)
        for (auto& [e, k] : in.effects) {
            const double s = share(r.volatilityOf(e));
            if (s <= 0 || k <= 0) continue;
            cond.dissolved[e] += k * s * in.mass;
            k *= 1.0 - s;
        }
    for (auto& [e, a] : m.dissolved) {
        const double s = share(r.volatilityOf(e));
        if (s <= 0) continue;
        cond.dissolved[e] += a * s;
        a *= 1.0 - s;
    }
    if (!cond.dissolved.empty()) cond.steeped = m.steeped;
    cond.parts = std::move(moved);
    cond.log = m.log;
    cond.log.push_back({"distill", fraction, level});
    m.temp = std::max(m.temp, level);
    m.log.push_back({"distill", fraction, level});
    prune(m);
    prune(cond);
    return cond;
}

void rest(const MixRules& r, Mixture& m, double hours) {
    if (hours <= 0) return;
    m.temp *= std::exp(-r.c("cool_rate", 1.0) * hours);
    m.log.push_back({"rest", hours, 0.0});
}

// ------------------------------------------------------------------ profile

std::string cookStage(const MixRules& r, double cook) {
    for (const auto& [id, to] : r.stages)
        if (cook < to) return id;
    return r.stages.empty() ? std::string("raw") : r.stages.back().first;
}

MixProfile profileOf(const CraftData& d, const MixRules& r, const Mixture& m) {
    MixProfile P;
    P.mass = m.mass();
    const double total = std::max(P.mass, 1e-9);
    const double liquid = m.liquidMass();
    P.liquid = liquid / total;
    P.texture = P.liquid >= r.c("liquid_min", 0.6) ? "liquid" : P.liquid >= r.c("thick_min", 0.3) ? "thick" : "solid";
    P.temp = m.temp;
    std::map<std::string, double> amt;
    double cookW = 0.0, cookM = 0.0, nut = 0.0, tox = 0.0, alc = 0.0;
    std::set<std::string> stages;
    for (const auto& in : m.parts) {
        auto eff = in.effects;
        double n = pget(in.p, "nutrition"), t = pget(in.p, "toxic");
        const bool cooks = cookRate(r, in) > 0;
        std::string st;
        if (cooks) {
            st = cookStage(r, in.cook);
            stages.insert(st);
            cookW += in.mass;
            cookM += in.cook * in.mass;
            if (st != "raw") t *= 1.0 - r.c("cook_detox", 0.8);
            if (st == "over" || st == "burnt") {
                if (eff.count("fresh")) eff["fresh"] *= r.c("over_fresh", 0.4);
                n *= r.c("over_nutrition", 0.9);
            }
            if (st == "burnt") {
                eff["bitter"] += r.c("burnt_bitter", 0.5);
                n *= r.c("burnt_nutrition", 0.5);
            }
        }
        nut += n * in.mass;
        tox += t * in.mass;
        for (const auto& [e, k] : eff) amt[e] += k * in.mass;
        if (in.tags.count("alcohol")) alc += in.mass;
        P.share[in.material] += in.mass / total;
        for (const auto& tg : in.tags) {
            P.share[tg] += in.mass / total;
            P.tags.insert(tg);
        }
    }
    for (const auto& [e, a] : m.dissolved) amt[e] += a;
    for (const auto& [mat, v] : m.steeped) {
        if (v <= 1e-9) continue;
        P.tags.insert(mat);
        if (const MaterialDef* md = d.material(mat)) P.tags.insert(md->tags.begin(), md->tags.end());
    }
    P.nutrition = clamp01(nut / total);
    P.toxic = clamp01(tox / total + pget(amt, "poison") / total);
    P.alcohol = alc / total;
    P.cook = cookW > 0 ? cookM / cookW : 0.0;
    // the dish's stage is its worst piece's: one burnt loaf burns the plate's name
    P.stage = "raw";
    for (const auto& [id, to] : r.stages)
        if (stages.count(id)) P.stage = id;
    if (cookW <= 0) P.stage = m.temp >= r.c("hot_min", 0.35) ? "done" : "raw";
    for (const auto& [e, a] : amt) {
        const double conc = clamp01(a / total);
        if (conc <= 1e-9) continue;
        P.effects[e] = conc;
        if (e.rfind("aspect.", 0) == 0) {
            P.aspects[e] = conc;
            P.potency = std::max(P.potency, conc);
        }
    }
    // taste is read against what is eaten, broth counts less than the pieces in it
    const double tasteBase = std::max(1e-9, (P.mass - liquid) + liquid * r.c("taste_dilute", 0.3));
    for (const auto& ax : r.tasteAxes)
        if (auto it = amt.find(ax); it != amt.end()) P.taste[ax] = clamp01(it->second / tasteBase);
    // opposed aspects fight in one flask
    double fight = 0.0;
    for (const auto& [id, info] : d.aspects) {
        const double plus = pget(P.aspects, "aspect." + id), minus = pget(P.aspects, "aspect." + id + ".minus");
        fight += std::min(plus, minus);
        for (const auto& o : info.opposes)
            if (id < o) fight += std::min(plus, pget(P.aspects, "aspect." + o));
    }
    P.stability = clamp01(1.0 - r.c("fight_k", 2.0) * fight);
    // marks a reader of the made thing needs
    if (P.stage == "raw" && cookW > 0) P.tags.insert("raw");
    if (P.stage == "done" || P.stage == "over") P.tags.insert("cooked");
    if (P.stage == "burnt") P.tags.insert("burnt");
    if (P.temp >= r.c("hot_min", 0.35)) P.tags.insert("hot");
    P.tags.insert("mixture");
    // archetype: the first predicate that holds
    ProfileCtx ctx(P);
    P.archetype = r.fallback;
    for (const auto& a : r.archetypes)
        if (!a.when.empty() && a.when.eval(ctx) != 0.0) {
            P.archetype = a.id;
            break;
        }
    // name: the archetype, its strongest taste and its strongest healing (or harming) effect
    P.name.form = "mixture.form." + P.archetype + ".name";
    double bestT = r.c("name_taste_min", 0.2);
    for (const auto& [ax, v] : P.taste)
        if (v >= bestT) {
            bestT = v + 1e-12;
            P.name.taste = "mixture.taste." + ax;
        }
    double bestE = r.c("name_eff_min", 0.08);
    for (const auto& e : r.medicinal)
        if (const double v = pget(P.effects, e); v >= bestE) {
            bestE = v + 1e-12;
            P.name.effect = "mixture.eff." + e;
        }
    return P;
}

Item mixtureToItem(const CraftData& d, const MixRules& r, const Mixture& m) {
    const MixProfile P = profileOf(d, r, m);
    Item it;
    // main material: the heaviest solid, else the heaviest liquid
    double bestS = -1.0, bestL = -1.0;
    std::string mainS, mainL;
    for (const auto& in : m.parts) {
        if (in.liquid()) {
            if (in.mass > bestL) bestL = in.mass, mainL = in.material;
        } else if (in.mass > bestS) {
            bestS = in.mass, mainS = in.material;
        }
    }
    it.material = P.texture == "liquid" || mainS.empty() ? mainL : mainS;
    if (it.material.empty()) it.material = mainS;
    it.shape = P.texture == "solid" ? "lump" : "liquid";
    const double total = std::max(P.mass, 1e-9);
    for (const auto& in : m.parts)
        for (const auto& [k, v] : in.p) it.p[k] += v * in.mass / total;
    it.p["nutrition"] = P.nutrition;
    it.p["toxic"] = P.toxic;
    it.effects = P.effects;
    for (const auto& [ax, v] : P.taste) it.effects[ax] = v; // taste reads eff:<axis>
    it.tags = P.tags;
    const MixArchetype* a = r.archetype(P.archetype);
    if (a) {
        it.tags.insert(a->tags.begin(), a->tags.end());
        if (!a->category.empty()) it.tags.insert(a->category);
        it.form = a->form;
        if (!a->item.empty()) it.derivedStr["item"] = a->item;
    }
    it.derivedStr["archetype"] = P.archetype;
    it.derivedStr["stage"] = P.stage;
    it.derivedStr["texture"] = P.texture;
    it.derived["potency"] = P.potency;
    it.derived["stability"] = P.stability;
    it.derived["temp"] = P.temp;
    it.kind = "consumable";
    const double dens = it.p.count("density") && it.p["density"] > 0 ? it.p["density"] : 0.5;
    it.frac = P.mass / (dens * d.cfg.massUnit);
    it.q = 0.5;
    for (const auto& s : m.log) {
        StepRec rec;
        rec.process = s.op;
        rec.q = s.value;
        rec.heat = static_cast<int>(std::lround(s.heat * 4.0));
        it.trace.push_back(rec);
    }
    return it;
}

} // namespace lr::sim::craft
