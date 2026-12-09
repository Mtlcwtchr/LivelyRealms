// LR-278 (F2 of epic LR-275): the combat profile of a thing made from parts. See combat_profile.hpp.
#include "sim/craft/combat_profile.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>

#include "sim/combat/combat.hpp"
#include "sim/combat/combat_data.hpp"

namespace lr::sim::craft {

namespace {

// --- loading ------------------------------------------------------------------------------

std::string str(const Json& j, const char* key, const std::string& dflt = "") {
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_string()) return dflt;
    return j.at(key).get<std::string>();
}
double num(const Json& j, const char* key, double dflt) {
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_number()) return dflt;
    return j.at(key).get<double>();
}
std::vector<std::string> strs(const Json& j, const char* key) {
    std::vector<std::string> out;
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_array()) return out;
    for (const auto& v : j.at(key))
        if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}

struct Loader {
    const Json& root;
    std::vector<std::string>& errors;
    Expr expr(const Json& j, const char* key, const std::string& where, bool required = true) {
        if (!j.is_object() || !j.contains(key) || !j.at(key).is_string()) {
            if (required) errors.push_back("combat_map.json " + where + "." + key + ": нет формулы");
            return {};
        }
        std::string err;
        Expr e = Expr::compile(j.at(key).get<std::string>(), &err);
        if (!err.empty()) errors.push_back("combat_map.json " + where + "." + key + ": " + err);
        return e;
    }
};

// --- evaluation helpers ---------------------------------------------------------------------

struct MapCtx : ExprCtx {
    std::map<std::string, double> v;
    double var(const std::string& n) const override {
        auto it = v.find(n);
        return it == v.end() ? 0.0 : it->second;
    }
    double sym(const std::string&, const std::string&) const override { return 0.0; }
};

double clampd(double x, double lo, double hi) { return std::max(lo, std::min(hi, x)); }

std::uint64_t mix64(std::uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    x ^= x >> 33;
    return x;
}
std::uint64_t hashNum(std::uint64_t h, double v) {
    return mix64(h ^ static_cast<std::uint64_t>(std::llround(v * 1e4) + 0x9E3779B9ll));
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

const CmapArmorTag& armorTagOf(const CombatMap& cm, const std::set<std::string>& tags) {
    for (const auto& t : cm.armorTags)
        if (tags.count(t.tag)) return t;
    return cm.armorDefault;
}

// Tags of a material by id (layers carry only the id).
std::set<std::string> matTags(const CraftData& d, const std::string& mat) {
    std::set<std::string> out;
    if (const MaterialDef* m = d.material(mat)) out.insert(m->tags.begin(), m->tags.end());
    return out;
}
std::map<std::string, double> matProps(const CraftData& d, const std::string& mat) {
    if (const MaterialDef* m = d.material(mat)) return m->p;
    return {};
}
double prop(const std::map<std::string, double>& p, const char* k) {
    auto it = p.find(k);
    return it == p.end() ? 0.0 : it->second;
}

// Thickness of a shell-like part (m): its own "thick" size param.
double partThick(const Part& p) {
    auto it = p.size.find("thick");
    return it == p.size.end() ? 0.0 : it->second;
}

// Width over thickness of a part (a blade is wide and thin, a knob or a point is round).
double aspectOf(const Part& p) {
    const auto sz = [&](const char* k) {
        auto it = p.size.find(k);
        return it == p.size.end() ? 0.0 : it->second;
    };
    double w = sz("width");
    if (w <= 0) w = 2.0 * std::max(sz("base"), sz("radius"));
    double t = sz("thick");
    if (t <= 0) t = w;
    return w > 0 ? w / std::max(t, 1e-4) : 1.0;
}

// Parts that strike: by role, else the root.
std::vector<const Part*> strikers(const CombatMap& cm, const Assembly& a) {
    std::vector<const Part*> out;
    for (const auto& p : a.parts)
        if (contains(cm.strikerRoles, p.role)) out.push_back(&p);
    if (out.empty() && !a.parts.empty()) out.push_back(&a.parts.front());
    return out;
}

// One stack of material layers -> pen per cut type and trans per blow (armor.json terms).
struct Stack {
    double cutDepth = 0.0;    // sum of cut * mm * quality
    double absorbDepth = 0.0; // sum of absorb * mm * quality
};
void addLayer(const CraftData& d, const CombatMap& cm, Stack& st, const std::string& mat, double thickM, double q,
              double cond, double coverage = 1.0) {
    const std::set<std::string> tags = matTags(d, mat);
    const CmapArmorTag& t = armorTagOf(cm, tags);
    MapCtx c;
    c.v = {{"q", q}, {"cond", cond}};
    const double qf = cm.layerQ.empty() ? 1.0 : std::max(0.0, cm.layerQ.eval(c, 1.0));
    const double mm = thickM * 1000.0 * std::max(0.0, cond) * clampd(coverage, 0.0, 1.0);
    st.cutDepth += t.cut * mm * qf;
    st.absorbDepth += t.absorb * mm * qf;
}
void stackOut(const CombatMap& cm, const Stack& st, ArmorLayerProfile& L) {
    L.pen["slash"] = clampd(1.0 - std::exp(-st.cutDepth), 0.0, 1.0);
    L.pen["thrust"] = clampd(1.0 - std::exp(-st.cutDepth * cm.thrustShare), 0.0, 1.0);
    const double blow = clampd(std::exp(-st.absorbDepth), 0.0, 1.0);
    L.trans["blunt"] = blow;
    L.trans["slash"] = 1.0 - cm.transCutShare * (1.0 - blow);
    L.trans["thrust"] = 1.0 - cm.transCutShare * (1.0 - blow);
}

// --- mapping onto the combat data -----------------------------------------------------------

void mapWeapon(const ::lr::combat::CombatData& cd, const CombatMap& cm, WeaponProfile& w) {
    double best = 1e18;
    for (const auto& id : cm.baseWeapons) {
        if (!cd.hasWeapon(id)) continue;
        const ::lr::combat::WeaponDef& W = cd.weapons[cd.weapon(id)];
        double dist = cm.reachWeight * std::abs(W.reach - w.reach);
        for (std::size_t t = 0; t < cd.dtypes.size(); ++t) {
            const double base = t < W.hasType.size() && W.hasType[t] ? W.types[t].hi : 0.0;
            auto it = w.dmg.find(cd.dtypes[t]);
            const double mine = it == w.dmg.end() ? 0.0 : it->second.hi;
            dist += std::abs(base - mine);
        }
        if (dist < best) {
            best = dist;
            w.base = id;
        }
    }
    if (w.base.empty()) return;
    const ::lr::combat::WeaponDef& W = cd.weapons[cd.weapon(w.base)];
    // over the types both have: the entry's own spread of types stays (a knife maps onto the
    // dagger and keeps its thrust), the made thing scales how hard it hits
    double sumBase = 0.0, sumMine = 0.0;
    for (std::size_t t = 0; t < cd.dtypes.size(); ++t) {
        if (t >= W.hasType.size() || !W.hasType[t]) continue;
        auto it = w.dmg.find(cd.dtypes[t]);
        if (it == w.dmg.end()) continue;
        sumBase += W.types[t].hi;
        sumMine += it->second.hi;
    }
    w.damageMult = sumBase > 0 ? clampd(sumMine / sumBase, 0.05, 3.0) : 1.0;
    w.durabilityMult = W.durability > 0 ? clampd(w.durability / W.durability, 0.05, 20.0) : 1.0;
}

void mapArmorLayer(const ::lr::combat::CombatData& cd, const CombatMap& cm, ArmorLayerProfile& L) {
    double best = 1e18;
    const auto score = [&](const ::lr::combat::ArmorDef& A, double& dist) {
        // zones it covers that the layer does not, and the other way round
        int miss = 0;
        for (std::size_t z = 0; z < cd.zones.size(); ++z) {
            const bool mine = contains(L.zones, cd.zones[z]);
            const bool its = z < A.cover.size() && A.cover[z];
            if (mine != its) ++miss;
        }
        dist = 0.5 * miss;
        for (std::size_t t = 0; t < cd.dtypes.size(); ++t) {
            const std::string& dt = cd.dtypes[t];
            if (auto p = L.pen.find(dt); p != L.pen.end() && t < A.pen.size()) dist += std::abs(p->second - A.pen[t]);
            if (auto r = L.trans.find(dt); r != L.trans.end() && t < A.trans.size())
                dist += std::abs(r->second - A.trans[t]);
        }
    };
    for (const auto& id : cm.baseArmor) {
        if (!cd.armorIx.count(id)) continue;
        double dist = 0;
        score(cd.armors[cd.armor(id)], dist);
        if (dist < best) {
            best = dist;
            L.base = id;
        }
    }
    if (L.base.empty()) return;
    const ::lr::combat::ArmorDef& A = cd.armors[cd.armor(L.base)];
    double mine = 0.0, its = 0.0;
    for (std::size_t t = 0; t < cd.dtypes.size(); ++t) {
        const std::string& dt = cd.dtypes[t];
        if (auto p = L.pen.find(dt); p != L.pen.end() && t < A.pen.size() && A.pen[t] > 0) {
            mine += p->second;
            its += A.pen[t];
        }
        if (auto r = L.trans.find(dt); r != L.trans.end() && t < A.trans.size()) {
            mine += 1.0 - r->second;
            its += 1.0 - A.trans[t];
        }
    }
    L.eff = its > 0 ? clampd(mine / its, 0.3, 1.2) : 1.0;
    L.gapAdd = std::max(0.0, L.gap - A.gap);
}

void mapShield(const ::lr::combat::CombatData& cd, const CombatMap& cm, ShieldProfile& s) {
    double best = 1e18;
    for (const auto& id : cm.baseShields) {
        if (!cd.shieldIx.count(id)) continue;
        const ::lr::combat::ShieldDef& S = cd.shields[cd.shield(id)];
        const double dist = std::abs(S.guardMult - s.guardMult);
        if (dist < best) {
            best = dist;
            s.base = id;
        }
    }
}

} // namespace

// --- CombatMap ------------------------------------------------------------------------------

CombatMap CombatMap::fromJson(const Json& j) {
    CombatMap m;
    Loader L{j, m.errors};
    if (!j.is_object()) {
        m.errors.push_back("combat_map.json: не объект");
        return m;
    }
    m.strikerRoles = strs(j, "striker_roles");
    m.loRatio = num(j, "lo_ratio", 0.6);
    const Json w = j.value("weapon", Json::object());
    m.weaponWhen = L.expr(w, "when", "weapon");
    m.reach = L.expr(w, "reach", "weapon");
    m.stamina = L.expr(w, "stamina", "weapon");
    m.speed = L.expr(w, "speed", "weapon");
    m.durability = L.expr(w, "durability", "weapon");
    m.balance = L.expr(w, "balance", "weapon");
    m.pen = L.expr(w, "pen", "weapon");
    m.minHi = num(w, "min_hi", 1.0);
    m.reachWeight = num(w, "reach_weight", 3.0);
    m.baseWeapons = strs(w, "base");
    if (w.contains("damage") && w["damage"].is_object())
        for (const auto& [type, f] : w["damage"].items()) {
            if (!type.empty() && type[0] == '_') continue;
            CmapDamage d;
            d.type = type;
            std::string err;
            d.hi = Expr::compile(f.is_string() ? f.get<std::string>() : "", &err);
            if (!err.empty() || !f.is_string()) m.errors.push_back("combat_map.json weapon.damage." + type + ": " + err);
            m.damage.push_back(std::move(d));
        }
    for (const auto& dj : w.value("dirs", Json::array())) {
        CmapDir d;
        d.dir = str(dj, "dir");
        d.prefer = strs(dj, "prefer");
        d.when = L.expr(dj, "when", "weapon.dirs." + d.dir, false);
        if (d.dir.empty() || d.prefer.empty()) m.errors.push_back("combat_map.json weapon.dirs: нужны dir и prefer");
        m.dirs.push_back(std::move(d));
    }
    const Json a = j.value("armor", Json::object());
    m.armorWhen = L.expr(a, "when", "armor");
    m.minCover = num(a, "min_cover", 0.3);
    m.thrustShare = num(a, "thrust_share", 0.7);
    m.transCutShare = num(a, "trans_cut_share", 0.85);
    m.layerQ = L.expr(a, "layer_q", "armor");
    m.staminaPen = L.expr(a, "stamina_pen", "armor");
    m.armorDurability = L.expr(a, "durability", "armor");
    m.noise = L.expr(a, "noise", "armor");
    m.baseArmor = strs(a, "base");
    for (const auto& t : a.value("by_tag", Json::array())) {
        CmapArmorTag x{str(t, "tag"), num(t, "cut", 0.0), num(t, "absorb", 0.0)};
        if (x.tag.empty()) m.errors.push_back("combat_map.json armor.by_tag: нет tag");
        m.armorTags.push_back(x);
    }
    if (a.contains("default")) m.armorDefault = {"", num(a["default"], "cut", 0.0), num(a["default"], "absorb", 0.0)};
    const Json s = j.value("shield", Json::object());
    m.shieldWhen = L.expr(s, "when", "shield");
    m.guard = L.expr(s, "guard", "shield");
    m.shieldStamina = L.expr(s, "stamina", "shield");
    m.parry = L.expr(s, "parry", "shield");
    m.bash = L.expr(s, "bash", "shield");
    m.blockStrength = L.expr(s, "strength", "shield");
    m.baseShields = strs(s, "base");
    if (j.contains("tags") && j["tags"].is_object())
        for (const auto& [tag, f] : j["tags"].items()) {
            if (!tag.empty() && tag[0] == '_') continue;
            std::string err;
            Expr e = Expr::compile(f.is_string() ? f.get<std::string>() : "", &err);
            if (!err.empty() || !f.is_string()) m.errors.push_back("combat_map.json tags." + tag + ": " + err);
            m.tags.emplace_back(tag, std::move(e));
        }
    const Json wr = j.value("wear", Json::object());
    m.partDurability = L.expr(wr, "part_durability", "wear");
    m.layerDurability = L.expr(wr, "layer_durability", "wear");
    m.jointDurability = L.expr(wr, "joint_durability", "wear");
    m.jointLost = num(wr, "joint_lost", 0.05);
    m.dullMin = num(wr, "dull_min", 0.6);
    if (wr.contains("repair")) {
        m.repairRestore = L.expr(wr["repair"], "restore", "wear.repair");
        m.repairFlaw = str(wr["repair"], "flaw");
    }
    if (wr.contains("events") && wr["events"].is_object())
        for (const auto& [ev, rules] : wr["events"].items()) {
            if (!ev.empty() && ev[0] == '_') continue;
            auto& v = m.wearEvents[ev];
            for (const auto& r : rules) {
                CmapWearRule x;
                x.roles = strs(r, "roles");
                x.joints = strs(r, "joints");
                x.layers = strs(r, "layers");
                x.on = strs(r, "on");
                x.share = num(r, "share", 1.0);
                if (x.roles.empty() && x.joints.empty() && x.layers.empty())
                    m.errors.push_back("combat_map.json wear.events." + ev + ": правило без roles/joints/layers");
                v.push_back(std::move(x));
            }
        }
    m.loaded = true;
    return m;
}

CombatMap CombatMap::load(const std::string& craftDir) {
    std::ifstream f(craftDir + "/combat_map.json");
    if (!f) {
        CombatMap m;
        m.errors.push_back("combat_map.json: нет файла в " + craftDir);
        return m;
    }
    Json j;
    try {
        f >> j;
    } catch (const std::exception& e) {
        CombatMap m;
        m.errors.push_back(std::string("combat_map.json: ") + e.what());
        return m;
    }
    return fromJson(j);
}

// --- the worn thing -------------------------------------------------------------------------

std::uint64_t profileKey(const Assembly& a) {
    std::uint64_t h = assemblyHash(a);
    for (const auto& p : a.parts) {
        h = hashNum(hashNum(h, p.cond), p.joint);
        for (const auto& l : p.layers) h = hashNum(h, l.cond);
    }
    return h;
}

Assembly wornAssembly(const CraftData& d, const CombatMap& cm, const Assembly& a) {
    Assembly w = a;
    if (w.parts.empty()) return w;
    // gone: broken, or fallen off its joint; and everything that hangs on a gone part
    std::set<int> gone;
    for (const auto& p : w.parts)
        if (p.cond <= 0.0 || (p.parent >= 0 && p.joint < cm.jointLost)) gone.insert(p.id);
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& p : w.parts)
            if (!gone.count(p.id) && p.parent >= 0 && gone.count(p.parent)) grew = gone.insert(p.id).second || grew;
    }
    const bool rootGone = gone.count(w.parts.front().id) > 0;
    std::vector<Part> keep;
    for (auto& p : w.parts) {
        if (gone.count(p.id) && !(rootGone && &p == &w.parts.front())) continue;
        if (p.count > 1 && p.cond < 1.0) p.count = std::max(1, static_cast<int>(std::ceil(p.count * p.cond - 1e-9)));
        std::vector<PartLayer> ls;
        for (auto& l : p.layers) {
            if (l.cond <= 0.0) continue;
            l.thick *= l.cond;
            ls.push_back(l);
        }
        p.layers = std::move(ls);
        keep.push_back(p);
    }
    w.parts = std::move(keep);
    if (rootGone) {
        // the carrying part broke: what is left is a heap of pieces, not a working thing
        w.parts.resize(1);
        w.parts.front().layers.clear();
    }
    recognizeAssembly(d, w);
    return w;
}

// --- the profile ----------------------------------------------------------------------------

CombatProfile combatProfile(const CraftData& d, const CombatMap& cm, const ::lr::combat::CombatData* cd,
                            const Assembly& a0) {
    CombatProfile out;
    out.key = profileKey(a0);
    if (a0.parts.empty() || !cm.loaded) return out;
    const Assembly a = wornAssembly(d, cm, a0);
    out.form = a.form;
    const bool rootBroken = a0.parts.front().cond <= 0.0;

    // inputs the data reads on top of metrics and functions
    std::map<std::string, double> x;
    {
        double m = 0, h = 0, t = 0, e = 0, c = 0, q = 0, asp = 0;
        for (const Part* p : strikers(cm, a)) {
            const double pm = std::max(partMassKg(d, *p), 1e-9);
            m += pm;
            asp += pm * aspectOf(*p);
            h += pm * prop(p->p, "hardness");
            t += pm * prop(p->p, "toughness");
            e += pm * prop(p->p, "edge");
            q += pm * p->q;
        }
        for (const Part* p : strikers(cm, a0)) c = std::max(c, p->cond); // the worn original: how dull
        if (m > 0) {
            x["striker.mass"] = m;
            x["striker.hardness"] = h / m;
            x["striker.toughness"] = t / m;
            x["striker.edge"] = e / m;
            x["striker.q"] = q / m;
            x["striker.aspect"] = asp / m;
        }
        // lever: how far the mass sits from the hand (m); swing: mass times lever (kg m)
        const double len = a.m.count("length") ? a.m.at("length") : 0.0;
        const double com = a.m.count("com") ? a.m.at("com") : 0.5;
        const double grip = a.m.count("grip_pos") ? a.m.at("grip_pos") : 0.0;
        x["lever"] = std::abs(com - grip) * len;
        x["swing"] = assemblyMass(d, a) * x["lever"];
        x["striker.cond"] = c;
        x["broken"] = rootBroken ? 1.0 : 0.0;
    }
    const auto ev = [&](const Expr& e, double dflt = 0.0) { return evalOnAssembly(d, a, e, x, dflt); };

    // weapon
    WeaponProfile& W = out.weapon;
    if (!rootBroken && ev(cm.weaponWhen) != 0.0) {
        W.reachM = a.m.count("length") ? a.m.at("length") : 0.0;
        W.reach = static_cast<int>(std::lround(clampd(ev(cm.reach), 0.0, 3.0)));
        W.weight = assemblyMass(d, a);
        x["reach"] = W.reach;
        const double dull = cm.dullMin + (1.0 - cm.dullMin) * clampd(x["striker.cond"], 0.0, 1.0);
        for (const auto& dm : cm.damage) {
            const double hi = ev(dm.hi) * dull;
            if (hi < cm.minHi) continue;
            W.dmg[dm.type] = {hi * cm.loRatio, hi};
        }
        W.stamina = ev(cm.stamina);
        W.speed = ev(cm.speed, 1.0);
        W.durability = ev(cm.durability);
        W.balance = ev(cm.balance);
        W.pen = ev(cm.pen);
        for (const auto& dr : cm.dirs) {
            if (!dr.when.empty() && ev(dr.when) == 0.0) continue;
            for (const auto& t : dr.prefer)
                if (W.dmg.count(t)) {
                    W.dirType[dr.dir] = t;
                    break;
                }
        }
        W.valid = !W.dmg.empty() && !W.dirType.empty();
        if (W.valid && cd) mapWeapon(*cd, cm, W);
        if (!W.valid) W = WeaponProfile{};
    }

    // protection: the shell and its covers in one stack, plates in another (gaps between them)
    ArmorProfile& A = out.armor;
    if (!rootBroken && ev(cm.armorWhen) != 0.0) {
        std::vector<std::string> zones;
        for (const auto& z : d.parts.zones) {
            if (z.combat.empty()) continue;
            auto it = a.m.find("coverage." + z.id);
            const double cov = it == a.m.end() ? 0.0 : it->second;
            if (cov >= cm.minCover) {
                zones.push_back(z.combat);
                A.cover[z.combat] = cov;
            }
        }
        if (!zones.empty()) {
            Stack shell, plates;
            double plateGap = 0.0;
            int gapN = 0;
            for (const auto& z : d.parts.zones)
                if (!z.combat.empty() && A.cover.count(z.combat)) {
                    if (auto g = a.m.find("gap." + z.id); g != a.m.end()) {
                        plateGap += g->second;
                        ++gapN;
                    }
                }
            plateGap = gapN ? plateGap / gapN : 0.0;
            bool anyPlate = false;
            for (const auto& p : a.parts) {
                const RoleDef* r = d.parts.role(p.role);
                const bool structure = !r || r->group == "structure";
                if (structure && (p.id == a.parts.front().id || !p.zone.empty()))
                    addLayer(d, cm, shell, p.material, partThick(p), p.q, p.cond);
                for (const auto& l : p.layers) {
                    const LayerKindDef* lk = d.parts.layer(l.kind);
                    if (lk && lk->cosmetic) continue;
                    if (lk && lk->gaps) {
                        anyPlate = true;
                        addLayer(d, cm, plates, l.material, l.thick, l.q, 1.0);
                    } else {
                        addLayer(d, cm, shell, l.material, l.thick, l.q, 1.0, l.coverage);
                    }
                }
            }
            ArmorLayerProfile S;
            S.what = "shell";
            S.zones = zones;
            stackOut(cm, shell, S);
            A.layers.push_back(S);
            if (anyPlate) {
                ArmorLayerProfile P;
                P.what = "plating";
                P.zones = zones;
                stackOut(cm, plates, P);
                P.gap = clampd(plateGap, 0.0, 1.0);
                A.layers.push_back(P);
            }
            A.staminaPen = std::max(0.0, ev(cm.staminaPen));
            A.durability = std::max(0.0, ev(cm.armorDurability));
            A.noise = std::max(0.0, ev(cm.noise));
            A.valid = true;
            if (cd)
                for (auto& L : A.layers) mapArmorLayer(*cd, cm, L);
        }
    }

    // block / shield
    ShieldProfile& S = out.shield;
    if (!rootBroken && ev(cm.shieldWhen) != 0.0) {
        S.blockArea = a.m.count("area") ? a.m.at("area") : 0.0;
        S.blockStrength = ev(cm.blockStrength);
        S.guardMult = clampd(ev(cm.guard, 1.0), 0.3, 1.0);
        S.stamina = std::max(0.0, ev(cm.shieldStamina));
        S.parryWindow = std::max(0.0, ev(cm.parry));
        S.bash = std::max(0.0, ev(cm.bash));
        S.weight = assemblyMass(d, a);
        S.valid = true;
        if (cd) mapShield(*cd, cm, S);
    }

    // planner tags: over everything above
    x["weapon"] = W.valid ? 1.0 : 0.0;
    x["armor"] = A.valid ? 1.0 : 0.0;
    x["shield"] = S.valid ? 1.0 : 0.0;
    for (const char* t : {"slash", "thrust", "blunt"}) {
        auto it = W.dmg.find(t);
        x[std::string("dmg.") + t] = it == W.dmg.end() ? 0.0 : it->second.hi;
    }
    x["weight"] = assemblyMass(d, a);
    for (const auto& [tag, e] : cm.tags)
        if (!rootBroken && ev(e) != 0.0) out.tags.insert(tag);
    return out;
}

const CombatProfile& ProfileCache::get(const CraftData& d, const CombatMap& cm, const ::lr::combat::CombatData* cd,
                                       const Assembly& a) {
    const std::uint64_t k = profileKey(a);
    auto it = m_.find(k);
    if (it != m_.end()) return it->second;
    ++misses;
    if (m_.size() > 512) m_.clear();
    return m_.emplace(k, combatProfile(d, cm, cd, a)).first->second;
}

// --- wear and repair ------------------------------------------------------------------------

namespace {

double partDur(const CraftData& d, const CombatMap& cm, const Part& p) {
    MapCtx c;
    c.v = p.p;
    c.v["q"] = p.q;
    c.v["mass"] = partMassKg(d, p) / std::max(1, p.count);
    c.v["thick_mm"] = partThick(p) * 1000.0;
    c.v["count"] = p.count;
    c.v["joint"] = p.joint;
    return std::max(1e-3, cm.partDurability.eval(c, 50.0));
}
double layerDur(const CraftData& d, const CombatMap& cm, const PartLayer& l) {
    MapCtx c;
    c.v = matProps(d, l.material);
    c.v["q"] = l.q;
    c.v["thick_mm"] = l.thick * 1000.0;
    c.v["coverage"] = l.coverage;
    return std::max(1e-3, cm.layerDurability.eval(c, 30.0));
}
double jointDur(const CraftData& d, const CombatMap& cm, const Part& p) {
    MapCtx c;
    c.v = p.p;
    for (const auto& [k, v] : matProps(d, p.binder)) c.v["binder." + k] = v;
    c.v["q"] = p.q;
    c.v["joint"] = p.joint;
    c.v["mass"] = partMassKg(d, p);
    c.v["bound"] = p.binder.empty() ? 0.0 : 1.0;
    return std::max(1e-3, cm.jointDurability.eval(c, 40.0));
}

} // namespace

WearReport wearAssembly(const CraftData& d, const CombatMap& cm, Assembly& a, const std::string& event, double amount) {
    WearReport rep;
    auto it = cm.wearEvents.find(event);
    if (it == cm.wearEvents.end() || amount <= 0.0 || a.parts.empty()) return rep;
    // only what is still on the thing wears
    const Assembly now = wornAssembly(d, cm, a);
    std::set<int> present;
    for (const auto& p : now.parts) present.insert(p.id);
    for (const auto& rule : it->second) {
        for (auto& p : a.parts) {
            if (!present.count(p.id)) continue;
            if (contains(rule.roles, p.role) && p.cond > 0.0) {
                p.cond = std::max(0.0, p.cond - amount * rule.share / partDur(d, cm, p));
                if (p.cond <= 0.0) rep.broken.push_back(p.id);
            }
            if (contains(rule.joints, p.role) && p.parent >= 0 && p.joint >= cm.jointLost) {
                p.joint = std::max(0.0, p.joint - amount * rule.share / jointDur(d, cm, p));
                if (p.joint < cm.jointLost) rep.broken.push_back(p.id);
            }
            if (!rule.layers.empty())
                for (auto& l : p.layers) {
                    if (l.cond <= 0.0 || !contains(rule.layers, l.kind)) continue;
                    if (!rule.on.empty() && !contains(rule.on, l.surface)) continue;
                    l.cond = std::max(0.0, l.cond - amount * rule.share / layerDur(d, cm, l));
                    if (l.cond <= 0.0) rep.torn.emplace_back(p.id, l.kind);
                }
        }
    }
    return rep;
}

void repairPart(const CraftData&, const CombatMap& cm, Assembly& a, int partId, double q) {
    Part* p = a.part(partId);
    if (!p) return;
    const auto restore = [&](double cond) {
        MapCtx c;
        c.v = {{"q", q}, {"cond", cond}};
        return clampd(std::max(cond, cm.repairRestore.eval(c, cond)), 0.0, 1.0);
    };
    bool did = false;
    if (p->cond < 1.0) {
        p->cond = restore(p->cond);
        did = true;
    }
    for (auto& l : p->layers)
        if (l.cond < 1.0) {
            l.cond = restore(l.cond);
            did = true;
        }
    if (p->parent >= 0 && p->joint < cm.jointLost) {
        p->joint = std::max(cm.jointLost, restore(p->joint));
        did = true;
    }
    if (did && !cm.repairFlaw.empty() && std::find(p->flaws.begin(), p->flaws.end(), cm.repairFlaw) == p->flaws.end())
        p->flaws.push_back(cm.repairFlaw);
}

// --- onto the combat core -------------------------------------------------------------------

void applyWeapon(const CombatProfile& p, ::lr::combat::FighterSpec& s) {
    if (!p.weapon.valid || p.weapon.base.empty()) return;
    s.weapon = p.weapon.base;
    s.damageMult = p.weapon.damageMult;
    s.durabilityMult = p.weapon.durabilityMult;
}

void applyArmor(const CombatProfile& p, ::lr::combat::FighterSpec& s) {
    if (!p.armor.valid) return;
    for (const auto& L : p.armor.layers) {
        if (L.base.empty()) continue;
        s.armorEff.resize(s.armor.size(), 1.0);
        s.armorGap.resize(s.armor.size(), 0.0);
        s.armor.push_back(L.base);
        s.armorEff.push_back(L.eff);
        s.armorGap.push_back(L.gapAdd);
    }
}

void applyShield(const CombatProfile& p, ::lr::combat::FighterSpec& s) {
    if (p.shield.valid && !p.shield.base.empty()) s.shield = p.shield.base;
}

} // namespace lr::sim::craft
