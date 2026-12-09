// LR-273: personal taste. See taste.hpp.
#include "sim/taste.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/content.hpp"
#include "sim/craft/craft.hpp"
#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/gear.hpp"
#include "sim/influences.hpp"
#include "sim/regional.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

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
        for (const auto& [k, v] : j.items())
            if (v.is_number()) m[k] = v.get<double>();
    return m;
}

Json readJson(const fs::path& p) {
    if (!data::exists(p)) return Json();
    data::InFile f(p, std::ios::binary);
    if (!f) return Json();
    try {
        return Json::parse(f);
    } catch (const std::exception&) {
        return Json();
    }
}

void pushUnique(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

TasteRules parse(const Json& j) {
    TasteRules r;
    r.cfg = nums(j.value("config", Json::object()));
    const Json normJ = j.value("norm", Json::object());
    for (const auto& [k, v] : normJ.items())
        if (v.is_array() && v.size() == 2 && v[0].is_number() && v[1].is_number())
            r.norm[k] = {v[0].get<double>(), v[1].get<double>()};
    for (const auto& dj : j.value("domains", Json::array())) {
        if (!dj.is_object()) continue;
        r.domains.push_back({dj.value("id", std::string()), strs(dj.value("tags", Json::array()))});
    }
    for (const auto& aj : j.value("axes", Json::array())) {
        if (!aj.is_object()) continue;
        TasteAxis a;
        a.id = aj.value("id", std::string());
        a.domain = aj.value("domain", std::string("*"));
        a.weight = aj.value("weight", 1.0);
        a.read = nums(aj.value("read", Json::object()));
        r.axes.push_back(std::move(a));
    }
    const Json ageJ = j.value("age", Json::object());
    for (const auto& [stage, m] : ageJ.items()) r.age[stage] = nums(m);
    r.legacyCategories = strs(j.value("legacy_categories", Json::array()));
    r.eat = nums(j.value("eat", Json::object()));
    r.tavern = nums(j.value("tavern", Json::object()));
    r.gear = nums(j.value("gear", Json::object()));
    r.fashion = nums(j.value("fashion", Json::object()));
    return r;
}

// What is home to whom: regions.json belts (native things, plain clothes), the regional
// things' belts, and each culture's food likes. All read from the world's own data.
void readHomes(const Content& c, TasteRules& r) {
    const fs::path ai(c.dir);
    const Json regions = readJson(ai / "regional" / "regions.json");
    if (regions.is_object() && regions.contains("belts") && regions["belts"].is_object())
        for (const auto& [belt, bj] : regions["belts"].items()) {
            if (!bj.is_object()) continue;
            auto& home = r.beltHome[belt];
            for (const auto& it : strs(bj.value("native", Json::array()))) pushUnique(home, it);
            const Json clothes = bj.value("clothes", Json::object());
            for (const auto& [who, cj] : clothes.items())
                if (cj.is_object())
                    for (const auto& [it, n] : cj.items()) pushUnique(home, it);
        }
    const Json items = readJson(ai / "regional" / "items.json");
    const Json list = items.is_object() ? items.value("items", Json::array()) : items;
    if (list.is_array())
        for (const auto& ij : list)
            if (ij.is_object() && ij.contains("belts"))
                r.itemBelts[ij.value("id", std::string())] = strs(ij["belts"]);
    for (const auto& [id, cd] : c.peoples.cultures) {
        if (!cd.data.is_object()) continue;
        const Json food = cd.data.value("food", Json::object());
        if (food.is_object()) r.cultureHome[id] = strs(food.value("likes", Json::array()));
    }
}

double clamp1(double v) { return std::clamp(v, -1.0, 1.0); }

// A normal deviate from the person's own stream (Box-Muller).
double gauss(Rng& r) {
    const double u1 = std::max(1e-12, r.uniform()), u2 = r.uniform();
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
}

bool inDomain(const std::string& domain, const std::vector<std::string>& doms) {
    return domain == "*" || std::find(doms.begin(), doms.end(), domain) != doms.end();
}

// cultures: one home profile per (content generation, culture)
std::mutex gHomeMu;
std::map<std::string, std::map<std::string, double>> gHome;

} // namespace

const TasteAxis* TasteRules::axis(const std::string& id) const {
    for (const auto& a : axes)
        if (a.id == id) return &a;
    return nullptr;
}

const TasteRules* tasteRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<TasteRules>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<TasteRules> r;
    const Json j = readJson(fs::path(c.dir) / "taste" / "taste.json");
    if (j.is_object()) {
        r = std::make_unique<TasteRules>(parse(j));
        readHomes(c, *r);
    }
    const TasteRules* out = r.get();
    cache[key] = std::move(r);
    return out;
}

std::map<std::string, double> itemFeatures(const Content& c, const std::string& item, const craft::Item* made) {
    std::map<std::string, double> f;
    const TasteRules* R = tasteRules(c);
    auto def = c.items.find(item);
    const ItemDef* d = def == c.items.end() ? nullptr : &def->second;
    if (d)
        for (const auto& t : d->tags) f["tag:" + t] = 1.0;
    // the material: the item's own, else the material that comes as this item
    const craft::MaterialDef* mat = nullptr;
    if (c.craft.loaded) {
        if (d && !d->material.empty()) mat = c.craft.material(d->material);
        if (!mat)
            for (const auto& [id, m] : c.craft.materials)
                if (m.item == item) {
                    mat = &m;
                    break;
                }
    }
    if (mat) {
        for (const auto& [k, v] : mat->p) f["p:" + k] = v;
        for (const auto& e : mat->effects) f["eff:" + e.id] = std::max(f["eff:" + e.id], e.k);
        for (const auto& t : mat->tags) f["tag:" + t] = 1.0;
    }
    if (made) {
        for (const auto& [k, v] : made->p) f["p:" + k] = v;
        for (const auto& [k, v] : made->effects) f["eff:" + k] = v;
        for (const auto& t : made->tags) f["tag:" + t] = 1.0;
    }
    // fighting data: what kind of weapon or armour it is
    if (const CombatBridge* b = combatBridge(c); b && b->data) {
        const auto& D = *b->data;
        if (auto wi = b->weaponOfItem.find(item); wi != b->weaponOfItem.end() && D.hasWeapon(wi->second)) {
            const auto& wd = D.weapons[static_cast<size_t>(D.weapon(wi->second))];
            f["w:reach"] = wd.reach;
            f["w:weight"] = wd.weight;
            int n = 0;
            for (char h : wd.hasType) n += h ? 1 : 0;
            for (size_t t = 0; t < wd.hasType.size() && t < D.dtypes.size(); ++t)
                if (wd.hasType[t] && n > 0) f["w:" + D.dtypes[t]] = 1.0 / n;
        }
        if (auto ai = b->armorOfItem.find(item); ai != b->armorOfItem.end()) {
            try {
                const auto& ad = D.armors[static_cast<size_t>(D.armor(ai->second))];
                f["a:heavy"] = ad.staminaPen;
                int n = 0;
                for (char z : ad.cover) n += z ? 1 : 0;
                f["a:cover"] = D.zones.empty() ? 0.0 : static_cast<double>(n) / D.zones.size();
            } catch (const std::exception&) {
            }
        }
    }
    if (d) {
        if (d->warmth > 0) f["warmth"] = d->warmth;
        if (d->value > 0) f["value"] = d->value;
        if (d->quality > 0) f["quality"] = d->quality;
    }
    if (made) f["quality"] = made->q;
    if (R)
        for (auto& [k, v] : f)
            if (auto n = R->norm.find(k); n != R->norm.end()) {
                const double lo = n->second.first, hi = n->second.second;
                v = hi > lo ? clamp1(2.0 * (v - lo) / (hi - lo) - 1.0) : 0.0;
            }
    return f;
}

std::vector<std::string> itemDomains(const Content& c, const std::string& item) {
    std::vector<std::string> out;
    const TasteRules* R = tasteRules(c);
    auto def = c.items.find(item);
    if (!R || def == c.items.end()) return out;
    for (const auto& dm : R->domains)
        for (const auto& t : dm.tags)
            if (std::find(def->second.tags.begin(), def->second.tags.end(), t) != def->second.tags.end()) {
                out.push_back(dm.id);
                break;
            }
    return out;
}

std::map<std::string, double> itemAxes(const Content& c, const std::string& item, const craft::Item* made) {
    std::map<std::string, double> out;
    const TasteRules* R = tasteRules(c);
    if (!R) return out;
    const auto doms = itemDomains(c, item);
    if (doms.empty()) return out; // a thing outside every domain has no taste profile
    const auto f = itemFeatures(c, item, made);
    for (const auto& a : R->axes) {
        if (!inDomain(a.domain, doms) || a.read.count("native")) continue;
        double s = 0.0;
        for (const auto& [k, w] : a.read)
            if (auto it = f.find(k); it != f.end()) s += w * it->second;
        out[a.id] = clamp1(s);
    }
    return out;
}

std::map<std::string, double> homeTaste(const Content& c, const std::string& culture) {
    const TasteRules* R = tasteRules(c);
    if (!R || culture.empty()) return {};
    const std::string key = data::cacheKey(c.dir) + "|" + culture;
    {
        std::lock_guard<std::mutex> lock(gHomeMu);
        if (auto it = gHome.find(key); it != gHome.end()) return it->second;
    }
    std::vector<std::string> things;
    if (auto it = R->cultureHome.find(culture); it != R->cultureHome.end()) things = it->second;
    const std::string belt = regionalBelt(c, culture);
    if (auto it = R->beltHome.find(belt); it != R->beltHome.end())
        for (const auto& t : it->second) pushUnique(things, t);
    std::map<std::string, double> sum, n;
    for (const auto& t : things) {
        if (!c.items.count(t)) continue;
        for (const auto& [ax, v] : itemAxes(c, t)) {
            sum[ax] += v;
            n[ax] += 1.0;
        }
    }
    std::map<std::string, double> out;
    for (const auto& [ax, s] : sum) out[ax] = s / n[ax];
    std::lock_guard<std::mutex> lock(gHomeMu);
    gHome[key] = out;
    return out;
}

namespace {
// One taste per (world, person, tick, what it is made of): the HTN weighs many food methods
// in a row, each asking for the same taste.
struct TasteMemo {
    const World* w = nullptr;
    Tick tick = -1;
    std::map<std::string, Taste> byKey;
};
thread_local TasteMemo gMemo;

std::string memoKey(const World& w, const Character& c) {
    std::string k = std::to_string(c.id) + "|" + data::cacheKey(w.content().dir) + "|" + c.culture + "|" + c.body.stage();
    for (const auto& t : c.traits) k += "|" + t;
    double h = 0.0;
    int i = 1;
    for (const auto& [ax, v] : c.tasteLife.drift) h += v * (i++);
    k += "|" + std::to_string(h);
    for (const auto& [sk, v] : c.skills) k += "|" + std::to_string(static_cast<int>(v * 100)); // modifier applies
    return k;
}

Taste computeTaste(const World& w, const Character& c);
} // namespace

Taste tasteFor(const World& w, const Character& c) {
    if (c.isAnimal() || !tasteRules(w.content())) return Taste{};
    if (gMemo.w != &w || gMemo.tick != w.now()) {
        gMemo.w = &w;
        gMemo.tick = w.now();
        gMemo.byKey.clear();
    }
    const std::string key = memoKey(w, c);
    auto it = gMemo.byKey.find(key);
    if (it != gMemo.byKey.end()) return it->second;
    Taste t = computeTaste(w, c);
    if (gMemo.byKey.size() > 512) gMemo.byKey.clear();
    gMemo.byKey.emplace(key, t);
    return t;
}

namespace {
Taste computeTaste(const World& w, const Character& c) {
    Taste t;
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || c.isAnimal()) return t;
    const std::string culture = c.culture.empty() ? cultureOf(w, c) : c.culture;
    const auto home = homeTaste(C, culture);
    const double homeK = R->c("home_k", 0.8), sigma = R->c("sigma", 0.45);
    std::map<std::string, double> bias;
    for (const InfluenceNode* n : activeModifiers(w, c)) {
        if (!n->raw.is_object() || !n->raw.contains("taste_bias")) continue;
        for (const auto& [ax, v] : nums(n->raw["taste_bias"])) bias[ax] += v;
    }
    if (auto it = R->age.find(c.body.stage()); it != R->age.end())
        for (const auto& [ax, v] : it->second) bias[ax] += v;
    for (const auto& a : R->axes) {
        // one stream per axis: adding an axis to the data does not reshuffle the others
        Rng rng = agentRng(w.seed(), c.id, 0, "taste." + a.id);
        double v = sigma * gauss(rng);
        if (a.id == "native") v += R->c("native_base", 0.25);
        if (auto h = home.find(a.id); h != home.end()) v += homeK * h->second;
        if (auto b = bias.find(a.id); b != bias.end()) v += b->second;
        if (auto d = c.tasteLife.drift.find(a.id); d != c.tasteLife.drift.end()) v += d->second; // habit (T2)
        t.axes[a.id] = clamp1(v);
    }
    Rng rn = agentRng(w.seed(), c.id, 0, "taste.novelty"), rp = agentRng(w.seed(), c.id, 0, "taste.picky");
    t.novelty = std::clamp(R->c("novelty_mid", 0.5) + R->c("novelty_sigma", 0.2) * gauss(rn) - 0.25 * bias["native"],
                           0.0, 1.0);
    t.picky = std::clamp(R->c("picky_mid", 0.5) + R->c("picky_sigma", 0.2) * gauss(rp) + 0.3 * bias["fancy_food"], 0.0,
                         1.0);
    return t;
}
} // namespace

double nativeness(const World& w, const Character& c, const std::string& item) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R) return 0.0;
    const std::string culture = c.culture.empty() ? cultureOf(w, c) : c.culture;
    if (auto it = R->cultureHome.find(culture); it != R->cultureHome.end())
        if (std::find(it->second.begin(), it->second.end(), item) != it->second.end()) return 1.0;
    const std::string belt = regionalBelt(C, culture);
    if (auto it = R->beltHome.find(belt); it != R->beltHome.end())
        if (std::find(it->second.begin(), it->second.end(), item) != it->second.end()) return 1.0;
    if (auto it = R->itemBelts.find(item); it != R->itemBelts.end() && !it->second.empty()) {
        if (std::find(it->second.begin(), it->second.end(), belt) != it->second.end()) return 1.0;
        return belt.empty() ? 0.0 : -1.0;
    }
    return 0.0;
}

double liking(const World& w, const Character& c, const std::string& item, const craft::Item* made, bool* has) {
    if (has) *has = false;
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || c.isAnimal()) return 0.0;
    auto ax = itemAxes(C, item, made);
    if (ax.empty()) return 0.0;
    const double nat = nativeness(w, c, item);
    for (const auto& a : R->axes)
        if (a.read.count("native")) ax[a.id] = clamp1(a.read.at("native") * nat);
    const Taste t = tasteFor(w, c);
    double s = 0.0, norm = 0.0;
    for (const auto& [id, v] : ax) {
        const TasteAxis* a = R->axis(id);
        const double wt = a ? a->weight : 1.0;
        auto tv = t.axes.find(id);
        if (tv != t.axes.end()) s += wt * tv->second * v;
        norm += wt * std::abs(v);
    }
    double like = s / std::max(norm, R->c("norm_floor", 0.6));
    const auto f = itemFeatures(C, item, made);
    if (auto q = f.find("quality"); q != f.end()) like += t.picky * R->c("quality_k", 0.6) * 0.5 * q->second;
    // a picky person feels both ways stronger, an easy one less
    like *= 0.6 + 0.8 * t.picky;
    like -= R->e("aversion", 0.9) * aversionOf(w, c, item); // fell ill after it (T2)
    if (has) *has = true;
    return clamp1(like);
}

// --- T2: eating ------------------------------------------------------------------------

std::string eatenItem(const Content& c, const InteractionDef& d) {
    bool feeds = false;
    std::string item;
    for (const Effect& e : d.eff) {
        if (e.onTarget || e.onWitnesses) continue;
        if (e.subject == "need" && e.op == '+' && (e.key == "hunger" || e.key == "thirst")) feeds = true;
        if (e.subject == "has" && e.op == '-' && item.empty() && !e.isParam()) {
            auto it = c.items.find(e.key);
            if (it != c.items.end() &&
                std::find(it->second.tags.begin(), it->second.tags.end(), "money") == it->second.tags.end())
                item = e.key;
        }
    }
    return feeds ? item : std::string();
}

std::string methodEats(const Content& c, const HtnMethod& m) {
    for (auto it = m.steps.rbegin(); it != m.steps.rend(); ++it) {
        if (it->kind != HtnStep::Kind::Do) continue;
        const InteractionDef* d = c.interaction(it->ref);
        if (!d) continue;
        std::string item = eatenItem(c, *d);
        if (!item.empty()) return item;
    }
    return std::string();
}

int recentlyEaten(const Character& c, const std::string& item) {
    int n = 0;
    for (const auto& b : c.tasteLife.recent) n += b.item == item ? 1 : 0;
    return n;
}

double aversionOf(const World& w, const Character& c, const std::string& item) {
    auto it = c.tasteLife.aversion.find(item);
    if (it == c.tasteLife.aversion.end()) return 0.0;
    const TasteRules* R = tasteRules(w.content());
    const double days = static_cast<double>(w.now() - it->second) / kTicksPerDay;
    const double fade = R ? std::max(1.0, R->e("aversion_days", 56)) : 56.0;
    return days < 0 ? 1.0 : std::exp(-days / fade);
}

double tasteMethodBias(const World& w, const Character& c, const HtnMethod& m) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || R->eat.empty() || c.isAnimal()) return 0.0;
    const std::string item = methodEats(C, m);
    if (item.empty()) return 0.0;
    bool has = false;
    const double like = liking(w, c, item, nullptr, &has);
    if (!has) return 0.0;
    // the hungrier (or thirstier), the less the taste counts: a starving man eats anything
    const double full = std::max(0.05, R->e("hunger_full", 0.5));
    const double sated = std::clamp(std::min(c.need("hunger"), c.needs.count("thirst") ? c.need("thirst") : 1.0) / full,
                                    0.0, 1.0);
    const Taste t = tasteFor(w, c);
    double b = -R->e("choice_k", 0.6) * like;
    b += R->e("bore_k", 0.35) * (0.5 + t.novelty) * recentlyEaten(c, item);
    if (like <= R->e("refuse_at", -0.6)) b += R->e("refuse_cost", 3.0);
    return b * (R->e("hunger_floor", 0.15) + (1.0 - R->e("hunger_floor", 0.15)) * sated);
}

void tasteOnAct(World& w, Character& c, const InteractionDef& d) {
    const std::string item = eatenItem(w.content(), d);
    if (!item.empty()) tasteOnEaten(w, c, item);
}

double tasteOnEaten(World& w, Character& c, const std::string& item) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || R->eat.empty() || c.isAnimal() || item.empty()) return 0.0;
    bool has = false;
    const double like = liking(w, c, item, nullptr, &has);
    if (!has) return 0.0;
    const Taste t = tasteFor(w, c);
    const int repeats = recentlyEaten(c, item);
    // pleasure: the liking less the boredom of the same again
    const double bored = R->e("bore_pleasure", 0.12) * (0.5 + t.novelty) * repeats;
    const double p = std::clamp(like - bored, -1.0, 1.0);
    auto mood = [&](const std::string& id, double value) {
        const Tick ttl = static_cast<Tick>(R->e("mood_hours", 24) * (kTicksPerDay / 24.0));
        auto it = std::find_if(c.moodlets.begin(), c.moodlets.end(), [&](const Moodlet& m) { return m.id == id; });
        if (it != c.moodlets.end()) {
            it->value = value;
            it->until = w.now() + ttl;
        } else {
            c.moodlets.push_back({id, value, w.now() + ttl});
        }
    };
    const double k = R->e("mood_k", 0.12);
    if (p >= R->e("like_at", 0.25)) mood("taste_delicious", k * p);
    else if (p <= -R->e("like_at", 0.25)) mood("taste_disgusting", k * p);
    if (repeats >= static_cast<int>(R->e("bored_at", 3))) mood("taste_bored", -k * 0.4);
    // remembered: the last few things eaten (boredom, aversion)
    auto& rec = c.tasteLife.recent;
    rec.push_back({item, w.now()});
    const size_t window = static_cast<size_t>(std::max(1.0, R->e("bore_window", 6)));
    if (rec.size() > window) rec.erase(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(rec.size() - window));
    // habit: the axes drift a little towards what one eats (an acquired taste)
    const double rate = R->e("habit_rate", 0.01), cap = R->e("habit_max", 0.4);
    if (rate > 0)
        for (const auto& [ax, v] : itemAxes(C, item)) {
            if (std::abs(v) < 0.05) continue;
            double& dr = c.tasteLife.drift[ax];
            const double cur = t.axes.count(ax) ? t.axes.at(ax) : 0.0;
            dr = std::clamp(dr + rate * std::abs(v) * (v - cur), -cap, cap);
        }
    return p;
}

// --- T3: the tavern and knowing others' taste --------------------------------------------

bool knowsWholeTaste(const World& w, const Character& v, const Character& o) {
    (void)w;
    if (v.id == o.id) return true;
    const Status &a = v.status, &b = o.status;
    if (a.spouse == o.id || b.spouse == v.id) return true;
    if (a.mother == o.id || a.father == o.id || b.mother == v.id || b.father == v.id) return true;
    const bool sameMother = a.mother != kNone && a.mother == b.mother;
    const bool sameFather = a.father != kNone && a.father == b.father;
    return sameMother || sameFather;
}

std::string learnTaste(const World& w, Character& viewer, const Character& other, const std::string& item) {
    const TasteRules* R = tasteRules(w.content());
    if (!R || viewer.id == other.id || other.isAnimal() || knowsWholeTaste(w, viewer, other)) return std::string();
    const auto ax = itemAxes(w.content(), item);
    const Taste t = tasteFor(w, other);
    std::string best;
    double bv = R->tv("learn_min", 0.15);
    for (const auto& [a, v] : ax) {
        auto it = t.axes.find(a);
        if (it == t.axes.end()) continue;
        const double s = std::abs(v * it->second);
        if (s > bv) bv = s, best = a;
    }
    if (best.empty()) return best;
    return viewer.tasteLife.known[other.id].insert(best).second ? best : std::string();
}

std::vector<std::pair<std::string, double>> knownTaste(const World& w, const Character& viewer, const Character& other,
                                                       int n) {
    if (knowsWholeTaste(w, viewer, other)) return tasteTop(w, other, n);
    std::vector<std::pair<std::string, double>> out;
    auto k = viewer.tasteLife.known.find(other.id);
    if (k == viewer.tasteLife.known.end()) return out;
    for (const auto& [a, v] : tasteTop(w, other, 64))
        if (k->second.count(a)) out.emplace_back(a, v);
    if (static_cast<int>(out.size()) > n) out.resize(static_cast<size_t>(n));
    return out;
}

double placeScore(const World& w, const Character& guest, const Character& seller, double distM) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R) return -distM;
    double best = -1.0;
    bool any = false;
    const TasteRules& T = *R;
    for (const auto& [it, n] : seller.inventory) {
        if (n <= 0) continue;
        auto d = C.items.find(it);
        if (d == C.items.end()) continue;
        const auto& tags = d->second.tags;
        if (std::find(tags.begin(), tags.end(), "food") == tags.end() && std::find(tags.begin(), tags.end(), "drink") == tags.end())
            continue;
        bool has = false;
        double l = liking(w, guest, it, nullptr, &has);
        if (!has) l = 0.0;
        l -= T.e("bore_pleasure", 0.12) * recentlyEaten(guest, it);
        best = std::max(best, l);
        any = true;
    }
    if (!any) best = 0.0;
    double s = T.tv("like_k", 1.0) * best - distM / std::max(1.0, T.tv("dist_m", 60.0));
    if (auto p = guest.tasteLife.places.find(seller.id); p != guest.tasteLife.places.end())
        s += T.tv("place_k", 0.8) * p->second;
    return s;
}

int tasteOnMeal(World& w, Character& guest, Character& seller, const std::string& item, int price) {
    const TasteRules* R = tasteRules(w.content());
    if (!R) return 0;
    const double p = tasteOnEaten(w, guest, item);
    // the place remembered: a running mean of how its meals pleased
    const double rate = std::clamp(R->tv("place_rate", 0.3), 0.0, 1.0);
    auto [pit, fresh] = guest.tasteLife.places.emplace(seller.id, p);
    if (!fresh) pit->second += rate * (p - pit->second);
    ++guest.tasteLife.visits[seller.id];
    learnTaste(w, seller, guest, item); // the face the guest made
    int tip = 0;
    if (p >= R->tv("tip_at", 0.4) && price > 0) {
        tip = std::max(1, static_cast<int>(std::lround(R->tv("tip_k", 0.5) * price * p)));
        std::string coin;
        for (const auto& [id, d] : w.content().items)
            if (std::find(d.tags.begin(), d.tags.end(), "money") != d.tags.end()) {
                coin = id;
                break;
            }
        const int has = guest.has(coin);
        tip = std::min(tip, has);
        if (tip > 0 && !coin.empty()) {
            guest.inventory[coin] -= tip;
            if (guest.inventory[coin] <= 0) guest.inventory.erase(coin);
            seller.inventory[coin] += tip;
            auto& rel = seller.relations[guest.id];
            rel.affinity = std::clamp(rel.affinity + R->tv("tip_aff", 0.02), -1.0, 1.0);
        }
    }
    if (p <= R->tv("complain_at", -0.4)) {
        auto& rel = guest.relations[seller.id];
        rel.affinity = std::clamp(rel.affinity - R->tv("complain_aff", 0.04), -1.0, 1.0);
    } else if (p >= R->tv("tip_at", 0.4)) {
        auto& rel = guest.relations[seller.id];
        rel.affinity = std::clamp(rel.affinity + R->tv("fine_aff", 0.02), -1.0, 1.0);
    }
    return tip;
}

void tasteOnTreat(World& w, Character& giver, Character& taker, const std::string& item, bool eaten) {
    if (eaten) tasteOnEaten(w, taker, item);
    learnTaste(w, giver, taker, item);
}

void tasteOnIll(World& w, Character& c) {
    const TasteRules* R = tasteRules(w.content());
    if (!R || R->eat.empty()) return;
    const Tick since = w.now() - static_cast<Tick>(R->e("aversion_hours", 12) * (kTicksPerDay / 24.0));
    for (const auto& b : c.tasteLife.recent)
        if (b.tick >= since) c.tasteLife.aversion[b.item] = w.now();
}

std::vector<std::pair<std::string, double>> tasteTop(const World& w, const Character& c, int n) {
    std::vector<std::pair<std::string, double>> out;
    const TasteRules* R = tasteRules(w.content());
    if (!R) return out;
    const double at = R->c("show_at", 0.35);
    for (const auto& [id, v] : tasteFor(w, c).axes)
        if (std::abs(v) >= at) out.emplace_back(id, v);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return std::abs(a.second) != std::abs(b.second) ? std::abs(a.second) > std::abs(b.second) : a.first < b.first;
    });
    if (static_cast<int>(out.size()) > n) out.resize(static_cast<size_t>(n));
    return out;
}

// --- T4: gear and orders ------------------------------------------------------------------

namespace {

// The carried weapons the combat data knows, in its preference order (best first).
std::vector<std::string> carriedWeapons(const Content& C, const Character& c) {
    std::vector<std::string> out;
    const CombatBridge* b = combatBridge(C);
    if (!b || !b->data) return out;
    for (const auto& item : b->weaponItems)
        if (c.has(item) > 0) out.push_back(item);
    return out;
}

bool isWeapon(const Content& C, const std::string& item) {
    const CombatBridge* b = combatBridge(C);
    return b && b->weaponOfItem.count(item);
}

} // namespace

void tasteDress(World& w, Character& c) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    const GearRules* G = gearRules(C);
    if (!R || R->gear.empty() || !G || c.isAnimal() || c.controller.isPlayer()) return;
    // worn layers: the liked one of what is carried for the layer
    for (const auto& s : G->slots)
        for (const auto& l : s.layers) {
            const std::string key = s.id + ":" + l;
            const auto on = c.worn.find(key);
            const std::string cur = on == c.worn.end() ? std::string() : on->second;
            std::vector<std::string> cand;
            for (const auto& [k, n] : c.inventory) {
                if (n <= 0) continue;
                const GearItem& g = G->item(k);
                if (g.slot == s.id && g.layer == l && (k == cur || n - wornCount(c, k) > 0)) cand.push_back(k);
            }
            if (cand.size() < 2 || cur.empty()) continue;
            std::string best = cur;
            double bv = liking(w, c, cur) + R->g("keep", 0.1); // no change for a hair's difference
            for (const auto& k : cand) {
                if (k == cur) continue;
                const double v = liking(w, c, k);
                if (v > bv) bv = v, best = k;
            }
            if (best == cur) continue;
            c.worn.erase(key);
            if (canWear(*G, c, best).empty()) c.worn[key] = best;
            else c.worn[key] = cur;
        }
    // the weapon in hand: the combat order, bent by taste
    const auto ws = carriedWeapons(C, c);
    const std::string held = wielded(c);
    if (!held.empty() && !isWeapon(C, held)) return; // a branch or a stone taken in hand on purpose
    if (ws.size() < 2) { // nothing to choose: the combat data takes what there is
        if (!held.empty()) c.worn.erase(kWieldKey);
        return;
    }
    std::string best;
    double bv = -1e9;
    for (size_t i = 0; i < ws.size(); ++i) {
        const double v = liking(w, c, ws[i]) - R->g("rank_k", 0.5) * static_cast<double>(i) +
                         (ws[i] == (held.empty() ? ws.front() : held) ? R->g("keep", 0.1) : 0.0);
        if (v > bv) bv = v, best = ws[i];
    }
    if (best == ws.front()) c.worn.erase(kWieldKey); // the combat data picks it anyway
    else if (canWield(*G, c, best).empty()) c.worn[kWieldKey] = best;
}

double gearGain(const World& w, const Character& c, const std::string& item) {
    const Content& C = w.content();
    const GearRules* G = gearRules(C);
    constexpr double kNo = -1e9;
    if (!G || c.isAnimal()) return kNo;
    bool has = false;
    const double v = liking(w, c, item, nullptr, &has);
    if (!has) return kNo;
    double own = kNo;
    if (isWeapon(C, item)) {
        for (const auto& k : carriedWeapons(C, c)) own = std::max(own, liking(w, c, k));
    } else {
        const GearItem& g = G->item(item);
        if (g.slot.empty()) return kNo;
        for (const auto& [k, n] : c.inventory) {
            const GearItem& o = G->item(k);
            if (n > 0 && o.slot == g.slot && o.layer == g.layer) own = std::max(own, liking(w, c, k));
        }
    }
    // nothing of the kind yet: only what it adds over going without (neutral 0)
    return v - (own <= kNo ? 0.0 : own);
}

std::vector<std::string> tasteWishes(const World& w, const Character& c, const std::string& item, int n) {
    std::vector<std::string> out;
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || c.isAnimal() || n <= 0) return out;
    const auto doms = itemDomains(C, item);
    if (doms.empty()) return out;
    const Taste t = tasteFor(w, c);
    std::vector<std::pair<double, std::string>> v;
    for (const auto& a : R->axes) {
        if (a.domain != "*" && std::find(doms.begin(), doms.end(), a.domain) == doms.end()) continue;
        auto it = t.axes.find(a.id);
        if (it == t.axes.end() || std::abs(it->second) < R->g("wish_at", 0.4)) continue;
        v.emplace_back(std::abs(it->second) * a.weight, a.id + (it->second > 0 ? "+" : "-"));
    }
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [s, id] : v) {
        if (static_cast<int>(out.size()) >= n) break;
        out.push_back(id);
    }
    return out;
}

double tasteOnOrder(World& w, Character& client, Character& maker, const std::string& item,
                    const std::vector<std::string>& wishes, const craft::Item* made) {
    const Content& C = w.content();
    const TasteRules* R = tasteRules(C);
    if (!R || R->gear.empty() || client.isAnimal()) return 0.0;
    bool has = false;
    double p = liking(w, client, item, made, &has);
    if (!has) return 0.0;
    if (!wishes.empty()) {
        auto ax = itemAxes(C, item, made);
        const double nat = nativeness(w, client, item);
        for (const auto& a : R->axes)
            if (a.read.count("native")) ax[a.id] = clamp1(a.read.at("native") * nat);
        int met = 0;
        for (const auto& wsh : wishes) {
            if (wsh.size() < 2) continue;
            const std::string id = wsh.substr(0, wsh.size() - 1);
            const double sign = wsh.back() == '-' ? -1.0 : 1.0;
            auto it = ax.find(id);
            met += (it != ax.end() && sign * it->second >= R->g("wish_met", 0.2)) ? 1 : -1;
        }
        p = clamp1(p + R->g("wish_k", 0.3) * met / static_cast<double>(wishes.size()));
    }
    auto& rel = client.relations[maker.id];
    if (p >= R->g("like_at", 0.25)) rel.affinity = std::clamp(rel.affinity + R->g("order_aff", 0.04), -1.0, 1.0);
    else if (p <= R->g("dislike_at", -0.3))
        rel.affinity = std::clamp(rel.affinity - R->g("order_aff", 0.04), -1.0, 1.0);
    learnTaste(w, maker, client, item);
    trace(w, client, 'E', "order.liked", {{"item", item}, {"who", maker.id}, {"liking", std::round(p * 100) / 100}});
    return p;
}

// --- T5: fashion ------------------------------------------------------------------------

std::vector<std::pair<EntityId, double>> admiredBy(const World& w, const Character& c) {
    std::vector<std::pair<EntityId, double>> out;
    const TasteRules* R = tasteRules(w.content());
    if (!R || R->fashion.empty() || c.isAnimal()) return out;
    const double at = R->f("admire_at", 0.2), ak = R->f("affinity_k", 0.5), rk = R->f("renown_k", 0.5);
    for (const auto& [id, rel] : c.relations) {
        if (id == c.id) continue;
        const Character* o = w.character(id);
        if (!o || !o->body.alive || o->isAnimal() || o->body.stage() == "child") continue;
        if (o->status.settlement != c.status.settlement) continue;
        const double a = rel.respect + ak * rel.affinity;
        if (a < at) continue;
        out.emplace_back(id, a + rk * std::max(0.0, o->standing.renown));
    }
    return out;
}

std::map<std::string, double> fashionPull(const World& w, const Character& c) {
    std::map<std::string, double> out;
    double sum = 0.0;
    for (const auto& [id, wt] : admiredBy(w, c)) {
        const Character* o = w.character(id);
        if (!o || wt <= 0) continue;
        for (const auto& [a, v] : tasteFor(w, *o).axes) out[a] += wt * v;
        sum += wt;
    }
    if (sum <= 0) return {};
    for (auto& [a, v] : out) v /= sum;
    return out;
}

void tasteFashionDaily(World& w) {
    const TasteRules* R = tasteRules(w.content());
    if (!R || R->fashion.empty()) return;
    const double rate = R->f("rate", 0.02), cap = R->f("max", 0.5);
    if (rate <= 0) return;
    // every pull read first, so who comes first in the list does not matter
    std::vector<std::pair<EntityId, std::map<std::string, double>>> pulls;
    for (const auto& [id, c] : w.characters()) {
        if (!c.body.alive || c.isAnimal() || c.body.stage() == "child") continue;
        auto p = fashionPull(w, c);
        if (!p.empty()) pulls.emplace_back(id, std::move(p));
    }
    for (auto& [id, pull] : pulls) {
        Character* c = w.character(id);
        if (!c) continue;
        const Taste t = tasteFor(w, *c);
        const double k = rate * (0.5 + t.novelty);
        for (const auto& [a, target] : pull) {
            const double cur = t.axes.count(a) ? t.axes.at(a) : 0.0;
            double& dr = c->tasteLife.drift[a];
            dr = std::clamp(dr + k * (target - cur), -cap, cap);
        }
    }
}

std::vector<std::pair<std::string, double>> settlementFashion(const World& w, EntityId settlement, int n) {
    std::vector<std::pair<std::string, double>> out;
    std::map<EntityId, double> weight; // the admired, by how much they are looked up to
    for (const auto& [id, c] : w.characters()) {
        if (!c.body.alive || c.isAnimal() || c.status.settlement != settlement) continue;
        for (const auto& [o, wt] : admiredBy(w, c)) weight[o] += wt;
    }
    std::map<std::string, double> mean;
    double sum = 0.0;
    for (const auto& [id, wt] : weight) {
        const Character* o = w.character(id);
        if (!o) continue;
        for (const auto& [a, v] : tasteFor(w, *o).axes) mean[a] += wt * v;
        sum += wt;
    }
    if (sum <= 0) return out;
    for (const auto& [a, v] : mean) out.emplace_back(a, v / sum);
    std::stable_sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return std::abs(x.second) > std::abs(y.second); });
    if (static_cast<int>(out.size()) > n) out.resize(static_cast<size_t>(std::max(0, n)));
    return out;
}

void validateTaste(const Content& c, ValidationReport& r) {
    const TasteRules* R = tasteRules(c);
    if (!R) return;
    std::set<std::string> doms;
    for (const auto& d : R->domains) {
        if (d.id.empty() || d.tags.empty()) r.errors.push_back("taste.json: a domain without id or tags");
        doms.insert(d.id);
    }
    std::set<std::string> axes;
    for (const auto& a : R->axes) {
        if (a.id.empty() || !axes.insert(a.id).second) r.errors.push_back("taste.json: axis id empty or twice: " + a.id);
        if (a.domain != "*" && !doms.count(a.domain))
            r.errors.push_back("taste.json: axis " + a.id + " in unknown domain '" + a.domain + "'");
        if (a.read.empty()) r.errors.push_back("taste.json: axis " + a.id + " reads nothing");
    }
    for (const auto& [stage, m] : R->age)
        for (const auto& [ax, v] : m)
            if (!axes.count(ax)) r.errors.push_back("taste.json: age." + stage + " names unknown axis '" + ax + "'");
    if (const InfluenceGraph* g = c.influences.get())
        for (const auto& [id, n] : g->nodes)
            if (n.raw.is_object() && n.raw.contains("taste_bias"))
                for (const auto& [ax, v] : n.raw["taste_bias"].items())
                    if (!axes.count(ax)) r.errors.push_back(n.file + " " + id + ": taste_bias names unknown axis '" + ax + "'");
}

} // namespace lr::sim
