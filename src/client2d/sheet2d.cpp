#include "client2d/sheet2d.hpp"
#include "client2d/acts2d.hpp"
#include "client2d/craft2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>

#include "sim/ai.hpp"
#include "sim/captivity.hpp"
#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/pantheon.hpp"
#include "sim/stamina.hpp"
#include "sim/succession.hpp"
#include "sim/gear.hpp"
#include "sim/trade.hpp"

namespace lr::client2d {

using namespace lr::sim;

namespace {

double r2(double v) { return std::round(v * 100) / 100; }

std::string hhmm(Tick t) {
    const int m = static_cast<int>(t % kTicksPerDay) * 10;
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", m / 60, m % 60);
    return b;
}

// a key's text when the language has it, else `fallback`
std::string textOr(const ViewText& t, const std::string& key, const std::string& fallback) {
    if (t.loc && t.loc->has(t.lang, key)) return t.loc->text(t.lang, key);
    return fallback;
}

std::string nameOf(const ViewText& t, const Character& c) {
    if (c.isAnimal()) return t.name("species", c.species);
    if (!t.loc) return c.name;
    const Json n = t.loc->personNoun(t.lang, c);
    return n.is_object() ? n.value("nom", c.name) : c.name;
}

std::string goalName(const ViewText& t, const Character& c) {
    if (!c.ai.goal.valid()) return "";
    if (c.ai.goal.id == "player_action") return t.name("interaction", c.ai.goal.task);
    return t.name("goal", c.ai.goal.id);
}

std::string actName(const ViewText& t, const Character& c) {
    if (!c.body.alive) return "";
    const std::string& ia = c.ai.fsm.interaction;
    if (!ia.empty() && ia != "goto") return t.name("interaction", ia);
    return "";
}

// How `other` is kin to `c` (ui2d.sheet.kin.* keys): spouse, mother, father, child, sibling.
std::vector<std::string> kinOf(const World& w, const Character& c, const Character& o) {
    std::vector<std::string> k;
    const Status& s = c.status;
    if (s.spouse == o.id) k.push_back("spouse");
    if (s.mother == o.id) k.push_back("mother");
    if (s.father == o.id) k.push_back("father");
    if (std::find(s.children.begin(), s.children.end(), o.id) != s.children.end() || o.status.mother == c.id ||
        o.status.father == c.id)
        k.push_back("child");
    const bool sameMother = s.mother != kNone && s.mother == o.status.mother;
    const bool sameFather = s.father != kNone && s.father == o.status.father;
    if (o.id != c.id && (sameMother || sameFather)) k.push_back("sibling");
    if (k.empty() && s.family != kNone && s.family == o.status.family) k.push_back("household");
    (void)w;
    return k;
}

Json axesJson(const Relation& r) {
    Json a = Json::object();
    for (const char* ax : {"familiarity", "trust", "affinity", "fear", "debt", "enmity", "respect", "attraction"})
        a[ax] = r2(r.get(ax));
    return a;
}

// all | family | friends | foes | known (the page's filters)
std::string groupOf(const std::vector<std::string>& kin, const Relation& r) {
    if (!kin.empty()) return "family";
    if (r.enmity >= 0.3 || r.affinity <= -0.3 || r.fear >= 0.5) return "foes";
    if (r.affinity >= 0.3 || (r.trust >= 0.4 && r.affinity >= 0.15)) return "friends";
    return "known";
}

Json memJson(const World& w, const ViewText& t, const Character& c, const MemoryEntry& m) {
    return {{"day", m.tick / kTicksPerDay},
            {"t", hhmm(m.tick)},
            {"text", memoryText(w, t, c, m)},
            {"type", m.type},
            {"v", r2(m.valence)},
            {"sal", r2(m.salience)},
            {"src", m.source},
            {"conf", r2(m.confidence)},
            {"who", m.who}};
}


// LR-187: a data file beside content/ai (content/<rel>), read again when the data changes
const Json& contentFile(const World& w, const std::string& rel) {
    static std::map<std::string, std::pair<std::string, Json>> cache;
    const std::string k = data::cacheKey(w.content().dir);
    auto& e = cache[rel];
    if (e.first != k || e.second.is_null()) {
        e.first = k;
        try {
            e.second = data::readJsonOr((std::filesystem::path(w.content().dir).parent_path() / rel).string(), Json::object());
        } catch (...) {
            e.second = Json::object();
        }
        if (!e.second.is_object()) e.second = Json::object();
    }
    return e.second;
}

const Json& member(const Json& j, const char* k) {
    static const Json kNull;
    return j.is_object() && j.contains(k) ? j[k] : kNull;
}

// a copy of the person with one cause of a lower stamina cap taken away (hero.json cap_reasons)
void applySet(Character& c, const Json& set) {
    if (!set.is_object()) return;
    for (const auto& [k, v] : set.items()) {
        if (!v.is_number()) continue;
        const double x = v.get<double>();
        if (k == "body.fatigue") c.body.fatigue = x;
        else if (k == "body.health") c.body.health = x;
        else if (k == "body.blood") c.body.blood = x;
        else if (k.rfind("need.", 0) == 0) c.needs[k.substr(5)] = x;
        else if (k.rfind("attr.", 0) == 0) c.attrs[k.substr(5)] = x;
    }
}

// LR-187: the hero sheet (design Hero.dc.html): the body by zones, ills, the stamina and why
// its cap is lower, what acts cost, the gods' favour, the ten gear places with protection,
// warmth and the stamina the armour takes, the traits of the blood
Json heroJson(const World& w, const ViewText& t, const Character& c) {
    const Content& ct = w.content();
    const Json& R = contentFile(w, "ui/hero.json");
    const Json& WJ = contentFile(w, "combat/wounds.json");
    const Json& AJ = contentFile(w, "combat/armor.json");
    const Json& BJ = contentFile(w, "combat/sim_bridge.json");
    Json h = Json::object();
    // --- the body: each zone's share left (an unhealed wound takes dmg * left / total) --------
    std::map<std::string, int> sevIdx;
    {
        int i = 0;
        for (const auto& s : member(WJ, "severity")) sevIdx[s.value("id", std::string())] = i++;
    }
    Json doll = Json::array();
    for (const auto& z : member(R, "doll")) {
        const std::string zone = z.value("zone", std::string());
        const Json& zh = member(WJ, "zone_hp");
        const double hp = zh.is_object() && zh.contains(zone) && zh[zone].is_number() ? zh[zone].get<double>() : 50.0;
        double lost = 0;
        for (const Wound& wd : c.wounds)
            if (wd.zone == zone) lost += wd.dmg * (wd.daysTotal > 0 ? wd.daysLeft / wd.daysTotal : 1.0);
        bool injured = false;
        for (const Injury& in : c.injuries) injured = injured || in.zone == zone;
        Json e = z;
        e["name"] = textOr(t, "ui2d.sheet.zone." + zone, zone);
        e["hp"] = r2(std::clamp(1.0 - lost / std::max(1.0, hp), 0.0, 1.0));
        e["injured"] = injured;
        doll.push_back(e);
    }
    h["doll"] = doll;
    int pain = 0;
    for (const Wound& wd : c.wounds) pain = std::max(pain, (sevIdx.count(wd.severity) ? sevIdx[wd.severity] : 0) + 1);
    h["pain"] = textOr(t, "ui2d.hero.pain." + std::to_string(std::min(pain, 4)), std::to_string(pain));
    h["blood"] = r2(std::clamp(c.body.blood / 100.0, 0.0, 1.0));
    Json ills = Json::array();
    for (const Wound& wd : c.wounds) {
        std::string d = t.loc && t.loc->has(t.lang, "ui2d.hero.heals") ? t.loc->text(t.lang, "ui2d.hero.heals", {{"n", std::to_string(int(std::ceil(wd.daysLeft)))}}) : "";
        if (wd.bleeding) d += (d.empty() ? "" : " · ") + textOr(t, "ui2d.sheet.bleeding", "bleeding");
        if (wd.infected) d += (d.empty() ? "" : " · ") + textOr(t, "ui2d.sheet.infected", "infected");
        const int si = sevIdx.count(wd.severity) ? sevIdx[wd.severity] : 0;
        ills.push_back({{"name", textOr(t, "ui2d.sheet.sev." + wd.severity, wd.severity) + ": " + textOr(t, "ui2d.sheet.zone." + wd.zone, wd.zone)},
                        {"desc", d},
                        {"tone", si >= 2 ? "bad" : "warn"}});
    }
    for (const Injury& in : c.injuries)
        ills.push_back({{"name", textOr(t, "ui2d.sheet.injury." + in.kind, in.kind) + ": " + textOr(t, "ui2d.sheet.zone." + in.zone, in.zone)},
                        {"desc", textOr(t, "ui2d.hero.lasting", "")},
                        {"tone", "bad"}});
    h["ills"] = ills;

    // --- the stamina: now, the cap, the cap with every cause taken away, the causes -----------
    const double cap = staminaCap(ct, c);
    Character all = c;
    Json reasons = Json::array();
    for (const auto& r : member(R, "cap_reasons")) {
        Character x = c;
        applySet(x, member(r, "set"));
        applySet(all, member(r, "set"));
        const double loss = staminaCap(ct, x) - cap;
        if (loss >= 0.5) {
            const std::string id = r.value("id", std::string());
            reasons.push_back({{"id", id}, {"name", textOr(t, "ui2d.hero.cap." + id, id)}, {"v", -std::round(loss)}});
        }
    }
    const double full = std::max(cap, staminaCap(ct, all));
    h["stamina"] = {{"cur", std::round(c.body.stamina < 0 ? cap : std::min(cap, c.body.stamina))},
                    {"max", std::round(cap)},
                    {"full", std::round(full)},
                    {"reasons", reasons}};
    Json costs = Json::array();
    if (const StaminaRules* sr = staminaRules(ct))
        for (const auto& k : member(R, "costs")) {
            double v = 0;
            bool has = false;
            auto from = [&](const std::map<std::string, double>& m, const char* key) {
                if (has || !k.contains(key)) return;
                auto it = m.find(k[key].get<std::string>());
                if (it != m.end()) v = it->second, has = true;
            };
            from(sr->byAct, "act");
            from(sr->byCategory, "category");
            from(sr->byFsm, "fsm");
            if (!has && k.contains("move")) {
                const std::string m = k["move"].get<std::string>();
                if (m == "run_per_s") v = sr->move.runPerS, has = true;
                else if (m == "walk_per_s") v = sr->move.walkPerS, has = true;
            }
            if (!has) continue;
            const std::string id = k.value("id", std::string());
            costs.push_back({{"id", id}, {"name", textOr(t, "ui2d.hero.cost." + id, id)}, {"v", -v}});
        }
    h["costs"] = costs;

    // --- the gods of the person's faith and their favour toward them --------------------------
    Json gods = Json::array();
    if (!c.isAnimal()) {
        const CultureRules& cr = cultureRules(ct);
        if (const FaithDef* f = cr.faithDef(faithOf(w, c))) {
            const PantheonRules& pr = pantheonRules(ct);
            for (const auto& g : f->deities) {
                const std::string name = pr.lik(g.id) ? textOr(t, "god." + g.id + ".name", g.id)
                                                      : textOr(t, "faith." + faithOf(w, c) + ".god." + g.id + ".name", g.id);
                gods.push_back({{"id", g.id}, {"name", name}, {"favor", r2(favorOf(w, c.id, g.id))}});
                if (gods.size() >= 4) break;
            }
        }
    }
    h["gods"] = gods;

    // --- the ten gear places ------------------------------------------------------------------
    const GearRules* G = gearRules(ct);
    std::vector<std::string> weapons, shields;
    if (const std::string h = wielded(c); !h.empty()) weapons.push_back(h);   // LR-213: in hand first
    for (const auto& x : member(BJ, "weapon_items"))
        if (x.is_string() && c.inventory.count(x.get<std::string>()) && x.get<std::string>() != wielded(c))
            weapons.push_back(x.get<std::string>());
    if (const Json& so = member(BJ, "shield_of_item"); so.is_object())
        for (const auto& [it, v] : so.items())
            if (c.inventory.count(it)) shields.push_back(it);
    std::vector<std::string> charms;
    for (const auto& x : member(R, "charms"))
        if (x.is_string() && c.inventory.count(x.get<std::string>())) charms.push_back(x.get<std::string>());
    double protS = 0, warmth = 0, stamPen = 0;
    auto place = [&](const Json& def) {
        const std::string id = def.value("id", std::string());
        std::string item;
        if (def.contains("worn"))
            for (const auto& sl : def["worn"])
                if (item.empty()) {
                    auto it = c.worn.find(sl.get<std::string>());
                    if (it != c.worn.end()) item = it->second;
                }
        if (def.contains("carried")) {
            const std::string kind = def["carried"].get<std::string>();
            const std::size_t n = std::size_t(def.value("nth", 0));
            const auto& v = kind == "weapon" ? weapons : kind == "shield" ? shields : charms;
            if (n < v.size()) item = v[n];
        }
        const std::string layer = member(R, "layer_of").value(id, std::string());
        Json e = {{"id", id}, {"glyph", def.value("glyph", std::string("eye"))}, {"slot", textOr(t, "ui2d.hero.slot." + id, id)},
                  {"layer", layer}, {"layerName", textOr(t, "ui2d.hero.layer." + layer, layer)}, {"item", item},
                  {"name", item.empty() ? "" : t.name("item", item)}};
        if (!item.empty()) {
            e["uses"] = itemUsesJson(w, t, c.id, item);   // LR-216: what to do with it, on the thing itself
            if (item == wielded(c)) e["inHand"] = true;
            if (G) {
                e["kg"] = r2(G->item(item).kg);
                e["warmth"] = r2(G->item(item).warmth);
                warmth += G->item(item).warmth;
            }
            const Json& ao = member(BJ, "armor_of_item");
            if (ao.is_object() && ao.contains(item)) {
                const Json& a = member(AJ, ao[item].get<std::string>().c_str());
                const Json& pen = member(a, "pen");
                const Json& tr = member(a, "trans");
                auto p = [](const Json& j, const char* k) { return j.is_object() && j.contains(k) ? j[k].get<double>() : 1.0; };
                const int s = int(std::lround((1 - p(pen, "slash")) * 10)), th = int(std::lround((1 - p(pen, "thrust")) * 10)),
                          b = int(std::lround((1 - p(tr, "blunt")) * 10));
                e["prot"] = {s, b, th};
                protS += s + b + th;
                if (a.contains("stamina_pen") && a["stamina_pen"].is_number()) {
                    e["stamPen"] = r2(a["stamina_pen"].get<double>());
                    stamPen += 1 - a["stamina_pen"].get<double>();
                }
            }
        }
        return e;
    };
    Json left = Json::array(), right = Json::array();
    for (const auto& d : member(R, "equip_left")) left.push_back(place(d));
    for (const auto& d : member(R, "equip_right")) right.push_back(place(d));
    h["equip_left"] = left;
    h["equip_right"] = right;
    h["prot"] = protS;
    h["warmth"] = r2(warmth);
    h["armorPen"] = -std::round(stamPen * 100);

    // --- the traits of the blood: an inheritable trait a parent carries too ------------------
    Json legacy = Json::array();
    for (const auto& tr : c.traits) {
        auto it = ct.traits.find(tr);
        if (it == ct.traits.end() || it->second.inherit <= 0) continue;
        for (EntityId pid : {c.status.mother, c.status.father}) {
            const Character* par = w.character(pid);
            if (!par || std::find(par->traits.begin(), par->traits.end(), tr) == par->traits.end()) continue;
            legacy.push_back({{"id", tr}, {"name", t.name("trait", tr)}, {"from", nameOf(t, *par)},
                              {"who", pid == c.status.mother ? "mother" : "father"}});
            break;
        }
    }
    h["legacy"] = legacy;
    return h;
}
} // namespace

std::string memoryText(const World& w, const ViewText& t, const Character& self, const MemoryEntry& m) {
    const std::string key = "memory." + m.type + ".text";
    if (!t.loc || !t.loc->has(t.lang, key)) return t.name("memory", m.type);
    Json p = Json::object();
    if (!m.who.empty()) {
        p["who"] = m.who[0];
        p["target"] = m.who.size() > 1 ? m.who[1] : m.who[0];
    }
    if (m.object != kNone) p["object"] = m.object;
    if (!m.goods.empty()) p["item"] = m.goods.begin()->first;
    return t.loc->text(t.lang, key, locArgs(*t.loc, t.lang, w, p, &self));
}

Json sheetJson(const World& w, const ViewText& t, EntityId id) {
    const Character* cp = w.character(id);
    if (!cp) return nullptr;
    const Character& c = *cp;
    const Content& ct = w.content();
    const Tick now = w.now();
    const Family* fam = w.familyOf(c);

    Json d = {{"id", id},
              {"name", nameOf(t, c)},
              {"sp", c.species},
              {"alive", c.body.alive},
              {"cause", c.body.causeOfDeath.empty() ? "" : t.name("cause", c.body.causeOfDeath)},
              {"sex", std::string(1, c.body.sex)},
              {"age", c.body.ageDays / kDaysPerYear},
              {"stage", textOr(t, "life_stage." + c.body.stage() + ".name", c.body.stage())},
              {"fam", !fam ? "" : t.loc ? t.loc->personNoun(t.lang, fam->name, 'm').value("nom", fam->name) : fam->name},   // LR-137: shown
              {"house", c.standing.house},
              {"role", textOr(t, "ui2d.sheet.role." + c.status.role + "." + std::string(1, c.body.sex),
                              textOr(t, "household_role." + c.status.role + ".name", c.status.role))},
              {"standing", c.standing.role.empty() ? "" : textOr(t, "ui2d.sheet.standing." + c.standing.role, c.standing.role)},
              {"life", textOr(t, "ui2d.sheet.life." + c.standing.life, c.standing.life)},
              {"occ", c.occupation.empty() ? "" : textOr(t, "ui2d.sheet.occ." + c.occupation, c.occupation)},
              {"backstory", c.backstory.empty() ? "" : t.name("backstory", c.backstory)},
              {"pl", c.controller.isPlayer()},
              {"pid", c.controller.isPlayer() ? c.controller.playerId : 0},   // LR-160: whose person
              {"lead", mayLead(w, t.player, c)}}; // LR-138: only one's own kin
    if (!c.isAnimal()) {   // LR-155: the person's culture and faith (the window: /api/culture)
        const std::string cu = cultureOf(w, c), fa = faithOf(w, c);
        d["belief"] = {{"culture", cu}, {"cultureName", t.name("culture", cu)}, {"bond", r2(cultureBondOf(w, c))},
                       {"faith", fa}, {"faithName", t.name("faith", fa)}, {"piety", r2(pietyOf(w, c))}};
    }

    // --- overview -----------------------------------------------------------------
    Json ov;
    ov["hp"] = r2(c.body.health);
    ov["fatigue"] = r2(c.body.fatigue);
    ov["blood"] = r2(c.body.blood / 100.0);
    ov["mood"] = r2(c.mood(now));
    Json moodlets = Json::array();
    for (const Moodlet& m : c.moodlets) {
        if (m.until != 0 && m.until <= now) continue;
        moodlets.push_back({{"id", m.id},
                            {"name", t.name("moodlet", m.id)},
                            {"v", r2(m.value)},
                            {"h", m.until == 0 ? -1.0 : std::round(double(m.until - now) / (kTicksPerDay / 24.0) * 10) / 10}});
    }
    std::sort(moodlets.begin(), moodlets.end(), [](const Json& a, const Json& b) { return a["v"].get<double>() > b["v"].get<double>(); });
    ov["moodlets"] = moodlets;
    Json needs, tiers;
    needsJson(w, t, c, needs, tiers, true); // LR-140: all needs with their tier
    ov["needs"] = needs;
    ov["tiers"] = tiers;
    ov["goal"] = goalName(t, c);
    ov["act"] = actName(t, c);
    Json plan = Json::array();
    for (std::size_t i = 0; i < c.ai.plan.actions.size(); ++i) {
        const PlanAction& a = c.ai.plan.actions[i];
        if (i < c.ai.plan.actionIndex) continue;
        if (a.interaction == "goto") continue;
        plan.push_back({{"name", t.name("interaction", a.interaction)}, {"now", i == c.ai.plan.actionIndex}});
        if (plan.size() >= 6) break;
    }
    ov["plan"] = plan;
    Json wounds = Json::array();
    for (const Wound& wd : c.wounds)
        wounds.push_back({{"zone", textOr(t, "ui2d.sheet.zone." + wd.zone, wd.zone)},
                          {"sev", textOr(t, "ui2d.sheet.sev." + wd.severity, wd.severity)},
                          {"days", std::round(wd.daysLeft * 10) / 10},
                          {"bleeding", wd.bleeding},
                          {"infected", wd.infected}});
    ov["wounds"] = wounds;
    Json injuries = Json::array();
    for (const Injury& in : c.injuries)
        injuries.push_back({{"zone", textOr(t, "ui2d.sheet.zone." + in.zone, in.zone)}, {"kind", textOr(t, "ui2d.sheet.injury." + in.kind, in.kind)}});
    ov["injuries"] = injuries;
    ov["captive"] = c.captivity.held();
    d["overview"] = ov;

    // --- relations ------------------------------------------------------------------
    // everyone the person has a relation to, and the kin even without one
    std::set<EntityId> others;
    for (const auto& [oid, r] : c.relations) others.insert(oid);
    for (EntityId k : {c.status.spouse, c.status.mother, c.status.father})
        if (k != kNone) others.insert(k);
    for (EntityId k : c.status.children) others.insert(k);
    if (c.status.family != kNone)
        for (const auto& [oid, o] : w.characters())
            if (!o.isAnimal() && o.status.family == c.status.family) others.insert(oid);
    others.erase(id);
    Json rels = Json::array();
    for (EntityId oid : others) {
        const Character* o = w.character(oid);
        if (!o || o->isAnimal()) continue;
        static const Relation kNoRel{};
        auto rit = c.relations.find(oid);
        const Relation& r = rit == c.relations.end() ? kNoRel : rit->second;
        const auto kin = kinOf(w, c, *o);
        Json kinNames = Json::array();
        for (const auto& k : kin) kinNames.push_back(textOr(t, "ui2d.sheet.kin." + k + "." + std::string(1, o->body.sex), k));
        Json pairs = Json::array();
        if (auto pit = c.status.pairs.find(oid); pit != c.status.pairs.end())
            for (const auto& p : pit->second) pairs.push_back(t.name("status_pair", p));
        Json traits = Json::array();
        for (const auto& tr : o->traits) traits.push_back(t.name("trait", tr));
        Json mem = Json::array();
        for (std::size_t i = c.memory.size(); i-- > 0 && mem.size() < 8;) {
            const MemoryEntry& m = c.memory[i];
            if (std::find(m.who.begin(), m.who.end(), oid) != m.who.end()) mem.push_back(memJson(w, t, c, m));
        }
        const Family* of = w.familyOf(*o);
        rels.push_back({{"id", oid},
                        {"name", nameOf(t, *o)},
                        {"fam", of ? of->name : ""},
                        {"alive", o->body.alive},
                        {"age", o->body.ageDays / kDaysPerYear},
                        {"sex", std::string(1, o->body.sex)},
                        {"kin", kinNames},
                        {"pairs", pairs},
                        {"group", groupOf(kin, r)},
                        {"axes", axesJson(r)},
                        {"traits", traits},
                        {"mem", mem},
                        {"act", actName(t, *o)},
                        {"goal", goalName(t, *o)}});
    }
    // kin first, then by how well they are known
    std::stable_sort(rels.begin(), rels.end(), [](const Json& a, const Json& b) {
        const bool ka = a["group"] == "family", kb = b["group"] == "family";
        if (ka != kb) return ka;
        return a["axes"]["familiarity"].get<double>() > b["axes"]["familiarity"].get<double>();
    });
    d["relations"] = rels;

    // --- things -------------------------------------------------------------------------
    Json th;
    const GearRules* G = gearRules(ct);
    Json worn = Json::array();
    std::map<std::string, int> wornN;
    for (const auto& [sl, item] : c.worn) {
        const auto colon = sl.find(':');
        const std::string slot = sl.substr(0, colon), layer = colon == std::string::npos ? "" : sl.substr(colon + 1);
        worn.push_back({{"slot", slot},
                        {"slotName", textOr(t, "hud.gear.slot." + slot, slot)},
                        {"layer", layer},
                        {"layerName", layer.empty() ? "" : textOr(t, "hud.gear.layer." + layer, layer)},
                        {"id", item},
                        {"name", t.name("item", item)},
                        {"kg", G ? r2(G->item(item).kg) : 0.0}});
        ++wornN[item];
    }
    th["worn"] = worn;
    Json slots = Json::array();   // every body place, worn or not (the doll)
    if (G)
        for (const GearSlot& gs : G->slots) {
            Json layers = Json::array();   // LR-145: inner to outer, for the sheet's layer grid
            for (const auto& l : gs.layers) layers.push_back({{"id", l}, {"name", textOr(t, "hud.gear.layer." + l, l)}});
            slots.push_back({{"id", gs.id}, {"name", textOr(t, "hud.gear.slot." + gs.id, gs.id)}, {"layers", layers}});
        }
    th["slots"] = slots;
    Json carried = Json::array();
    for (const auto& [item, n] : c.inventory) {
        const int left = n - wornN[item];
        if (left <= 0) continue;
        carried.push_back({{"id", item},
                           {"name", t.name("item", item)},
                           {"n", left},
                           {"kg", G ? r2(G->item(item).kg) : 0.0},
                           {"worth", r2(baseValue(ct, item) * itemWorthMult(ct, c, item))},
                           {"uses", itemUsesJson(w, t, c.id, item)}});   // LR-216
    }
    // LR-216: made things one can drink (a potion, a draught) are carried too, with their «drink»
    for (const auto& m : madeThingsJson(w, t, c))
        if (m.value("drinkable", false))
            carried.push_back({{"id", m.value("ref", std::string())},
                               {"icon", m.value("item", std::string())},
                               {"name", m.value("name", std::string())},
                               {"n", 1},
                               {"kg", 0.3},
                               {"uses", Json::array({{{"id", "drink:" + m.value("ref", std::string())},
                                                      {"name", textOr(t, "ui2d.sheet.h.drink", "drink")},
                                                      {"can", true}, {"why", ""}, {"cmd", "alchemy_drink"},
                                                      {"args", {{"item", m.value("i", 0)}}}}})}});
    th["carried"] = carried;
    // LR-145: what is carried where: the hands' grid, each worn container's (belt, satchel,
    // pack) and what is hauled on the shoulder, as sim/gear arrange() lays them out
    Json carry = Json::array();
    if (G) {
        const GearLayout L = arrange(*G, c);
        for (const GearGrid& g : L.grids) {
            const bool hands = g.id == "hands";
            const std::string slot = hands ? "hands" : G->item(g.id).slot;
            Json items = Json::array();
            int used = 0;
            double kg = 0;
            std::map<std::string, int> n;
            std::vector<std::string> order;
            for (const GearSpot& sp : L.spots)
                if (sp.grid == g.id) {
                    used += sp.w * sp.h;
                    if (!n.count(sp.item)) order.push_back(sp.item);
                    n[sp.item] += sp.count;
                }
            for (const auto& it : order) {
                kg += G->item(it).kg * n[it];
                items.push_back({{"id", it}, {"name", t.name("item", it)}, {"n", n[it]}});
            }
            carry.push_back({{"id", g.id},
                             {"slot", slot},
                             {"name", hands ? textOr(t, "hud.gear.hands", "hands") : t.name("item", g.id)},
                             {"cells", g.w * g.h},
                             {"used", used},
                             {"kg", r2(kg)},
                             {"items", items}});
        }
        if (!L.hauled.empty()) {
            Json items = Json::array();
            double kg = 0;
            for (const auto& [it, k] : L.hauled) {
                kg += G->item(it).kg * k;
                items.push_back({{"id", it}, {"name", t.name("item", it)}, {"n", k}});
            }
            carry.push_back({{"id", "haul"}, {"slot", "haul"}, {"name", textOr(t, "hud.gear.haul", "on the shoulder")}, {"cells", 0}, {"used", 0},
                             {"kg", r2(kg)}, {"items", items}});
        }
        if (!L.overflow.empty()) {
            Json items = Json::array();
            for (const auto& [it, k] : L.overflow) items.push_back({{"id", it}, {"name", t.name("item", it)}, {"n", k}});
            carry.push_back({{"id", "overflow"}, {"slot", "overflow"}, {"name", textOr(t, "hud.gear.overflow", "no room")}, {"cells", 0},
                             {"used", 0}, {"kg", 0.0}, {"items", items}});
        }
    }
    th["carry"] = carry;
    th["kg"] = G ? r2(loadKg(*G, c)) : 0.0;
    th["maxKg"] = G ? r2(maxLoadKg(*G, c)) : 0.0;
    d["things"] = th;

    // --- skills and traits ----------------------------------------------------------------
    Json sk;
    Json skills = Json::array();
    for (const auto& [kid, v] : c.skills) {
        std::string cat;
        if (auto it = ct.expansion.knowledgeExt.find(kid); it != ct.expansion.knowledgeExt.end() && it->second.is_object())
            cat = it->second.value("category", "");
        skills.push_back({{"id", kid},
                          {"name", t.name("knowledge", kid)},
                          {"cat", cat},
                          {"catName", cat.empty() ? "" : t.name("skill_category", cat)},
                          {"v", r2(v)}});
    }
    std::stable_sort(skills.begin(), skills.end(), [](const Json& a, const Json& b) { return a["v"].get<double>() > b["v"].get<double>(); });
    sk["skills"] = skills;
    Json traits = Json::array();
    for (const auto& tr : c.traits)
        traits.push_back({{"id", tr}, {"name", t.name("trait", tr)}, {"desc", textOr(t, "trait." + tr + ".desc", "")}});
    sk["traits"] = traits;
    Json attrs = Json::array();
    for (const auto& [aid, v] : c.attrs)
        attrs.push_back({{"id", aid}, {"name", t.name("attr", aid)}, {"desc", textOr(t, "attr." + aid + ".desc", "")}, {"v", r2(v)}});
    // LR-137: the ones never rolled (the first villagers) at the mean the sim reads for them
    for (const auto& aid : ct.expansion.attributes)
        if (!c.attrs.count(aid))
            attrs.push_back({{"id", aid}, {"name", t.name("attr", aid)}, {"desc", textOr(t, "attr." + aid + ".desc", "")}, {"v", 0.5}, {"base", true}});
    sk["attrs"] = attrs;
    Json knows = Json::array();
    for (const auto& k : c.knowledge)
        if (!c.skills.count(k)) knows.push_back({{"id", k}, {"name", t.name("knowledge", k)}});
    sk["knows"] = knows;
    Json rep = Json::array();
    for (const auto& [ax, v] : c.reputation) rep.push_back({{"id", ax}, {"name", t.name("reputation", ax)}, {"v", r2(v)}});
    sk["rep"] = rep;
    Json values = Json::array();
    const Standing& s = c.standing;
    // the axes are the person's own only once rolled (else the realm reads them from the traits)
    if (s.drawn)
        for (const auto& [ax, v] : std::vector<std::pair<std::string, double>>{
             {"martial", s.martial}, {"ambition", s.ambition}, {"greed", s.greed}, {"honor", s.honor}, {"wanderlust", s.wanderlust}})
            values.push_back({{"id", ax}, {"name", textOr(t, "ui2d.sheet.value." + ax, ax)}, {"v", r2(v)}});
    sk["values"] = values;
    sk["renown"] = r2(s.renown);
    sk["purse"] = r2(s.purse);
    d["skills"] = sk;

    // --- chronicle: what the person remembers, and what the village saw of them ---------------------
    Json ch;
    Json mem = Json::array();
    for (std::size_t i = c.memory.size(); i-- > 0 && mem.size() < 120;) mem.push_back(memJson(w, t, c, c.memory[i]));
    ch["mem"] = mem;
    Json log = Json::array();
    const auto& L = w.chronicleLog();
    for (std::size_t i = L.size(); i-- > 0 && log.size() < 80;) {
        const ChronicleEntry& e = L[i];
        if (std::find(e.who.begin(), e.who.end(), id) == e.who.end()) continue;
        std::string text = e.code;
        if (t.loc && t.loc->has(t.lang, e.code)) text = t.loc->text(t.lang, e.code, locArgs(*t.loc, t.lang, w, e.params));
        log.push_back({{"day", e.tick / kTicksPerDay}, {"t", hhmm(e.tick)}, {"text", text}});
    }
    ch["log"] = log;
    d["chronicle"] = ch;
    if (!c.isAnimal()) d["hero"] = heroJson(w, t, c);   // LR-187
    return d;
}


// LR-145: the dynasty window: the viewer's dynasty, its households, every member (alive and
// dead) with how they are kin to the viewer, the heir (sim heirOf) and the house's chronicle.
// LR-188: the candidates to keep the hearth after `dead`, as the dynasty and death screens show them
Json candidatesJson(const World& w, const ViewText& t, const Character& dead, const std::string& gov, bool players) {
    const SuccessionLaw L = successionLaw(w, dead, gov);
    auto loc = [&](const std::string& k, const Json& a = Json::object()) { return t.loc && t.loc->has(t.lang, k) ? t.loc->text(t.lang, k, a) : k; };
    Json out = Json::array();
    for (const HeirCandidate& h : successionCandidates(w, dead, gov, players)) {
        const Character* c = w.character(h.id);
        if (!c) continue;
        int yes = 0, no = 0;
        for (const auto& v : h.votes) (v.lean >= 0 ? yes : no)++;
        Json pts = Json::array();
        auto pt = [&](const char* m, const std::string& text, const char* tone) { pts.push_back({{"m", m}, {"text", text}, {"tone", tone}}); };
        if (h.kin == "named") pt("+", loc("ui2d.dyn.pt.named"), "good");
        if (h.standing == "law") pt("+", loc("ui2d.dyn.pt.law"), "good");
        if (h.standing == "custom") pt("-", loc("ui2d.dyn.pt.custom." + h.why), "bad");
        if (h.standing == "council" || (!h.votes.empty() && no > 0))
            pt(h.support >= L.councilPass ? "+" : "-", loc("ui2d.dyn.pt.council", {{"yes", std::to_string(yes)}, {"no", std::to_string(no)}}), h.support >= L.councilPass ? "good" : "bad");
        if (h.regentYears > 0) {
            const Character* r = w.character(h.regent);
            if (r) pt("-", loc("ui2d.dyn.pt.regent", {{"age", std::to_string(L.majority)}, {"name", nameOf(t, *r)}}), "bad");
            else pt("-", loc("ui2d.dyn.pt.no_regent"), "bad");
        } else if (c->body.stage() != "child") pt("+", loc("ui2d.dyn.pt.grown"), "good");
        int k = 0;
        for (const auto& tr : c->traits)
            if (k++ < 2) pt("*", t.name("trait", tr), "magic");
        std::string kinWord;
        for (const auto& kk : kinOf(w, dead, *c)) kinWord += (kinWord.empty() ? "" : ", ") + textOr(t, "ui2d.sheet.kin." + kk + "." + std::string(1, c->body.sex), kk);
        out.push_back({{"id", h.id},
                       {"name", nameOf(t, *c)},
                       {"age", c->body.ageDays / kDaysPerYear},
                       {"sex", std::string(1, c->body.sex)},
                       {"kin", kinWord},
                       {"standing", h.standing},
                       {"standingName", loc("ui2d.dyn.standing." + h.standing)},
                       {"why", h.why},
                       {"regent", h.regent},
                       {"regentName", w.character(h.regent) ? nameOf(t, *w.character(h.regent)) : ""},
                       {"regentYears", h.regentYears},
                       {"support", r2(h.support)},
                       {"yes", yes},
                       {"no", no},
                       {"points", pts},
                       {"led", c->controller.isPlayer()}});
    }
    return out;
}

Json lawJsonOf(const World& w, const ViewText& t, const Character& dead, const std::string& gov) {
    const SuccessionLaw L = successionLaw(w, dead, gov);
    const std::string k = "gov.succ.law." + L.id;
    return {{"id", L.id}, {"text", textOr(t, k, textOr(t, "gov.succ.law.default", ""))}, {"majority", L.majority},
            {"funeral", textOr(t, "gov.succ.funeral." + L.id, textOr(t, "gov.succ.funeral.default", ""))}};
}

Json deathJson(const World& w, const ViewText& t, EntityId deadId, const std::string& gov) {
    const Character* d = w.character(deadId);
    if (!d || d->body.alive || d->isAnimal()) return nullptr;
    Json j;
    j["dead"] = {{"id", deadId},
                 {"name", nameOf(t, *d)},
                 {"age", d->body.ageDays / kDaysPerYear},
                 {"cause", d->body.causeOfDeath.empty() ? "" : t.name("cause", d->body.causeOfDeath)},
                 {"role", textOr(t, "ui2d.sheet.role." + d->status.role + "." + std::string(1, d->body.sex),
                                 textOr(t, "household_role." + d->status.role + ".name", d->status.role))},
                 {"occ", d->occupation.empty() ? "" : textOr(t, "ui2d.sheet.occ." + d->occupation, d->occupation)}};
    const std::string year = std::to_string(w.now() / kTicksPerDay / kDaysPerYear + 1);
    j["era"] = t.loc && t.loc->has(t.lang, "ui2d.dyn.year") ? t.loc->text(t.lang, "ui2d.dyn.year", {{"n", year}}) : year;
    // the deeds of a life: what the dead one remembered doing, by memory types (counted)
    int won = 0, prayed = 0, rites = 0;
    for (const auto& m : d->memory) {
        if (m.type == "won_fight") ++won;
        else if (m.type == "prayed") ++prayed;
        else if (m.type.rfind("rite", 0) == 0) ++rites;
    }
    int kids = 0;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && (c.status.mother == deadId || c.status.father == deadId)) ++kids;
    Json deeds = Json::array();
    deeds.push_back({{"v", d->body.ageDays / kDaysPerYear}, {"n", textOr(t, "ui2d.dyn.deed.years", "years")}});
    deeds.push_back({{"v", kids}, {"n", textOr(t, "ui2d.dyn.deed.children", "children")}});
    deeds.push_back({{"v", prayed + rites}, {"n", textOr(t, "ui2d.dyn.deed.prayers", "prayers")}});
    deeds.push_back({{"v", won}, {"n", textOr(t, "ui2d.dyn.deed.won", "fights won")}});
    j["deeds"] = deeds;
    j["law"] = lawJsonOf(w, t, *d, gov);
    j["candidates"] = candidatesJson(w, t, *d, gov, true);
    const Json* st = w.moduleState("succession");
    j["chosen"] = st && st->is_object() && st->contains("chosen") && (*st)["chosen"].contains(std::to_string(deadId)) ? (*st)["chosen"][std::to_string(deadId)] : Json();
    return j;
}

Json dynastyJson(const World& w, const ViewText& t, EntityId viewer, const std::string& gov) {
    const Character* me = w.character(viewer);
    if (!me) return nullptr;
    const Family* mf = w.familyOf(*me);
    if (!mf) return nullptr;
    const EntityId dyn = mf->dynasty;
    std::set<EntityId> fams;
    for (const auto& [fid, f] : w.families())
        if (fid == mf->id || (dyn != kNone && f.dynasty == dyn)) fams.insert(fid);
    Json d = {{"me", viewer}, {"name", mf->name}};
    if (dyn != kNone)
        if (auto it = w.dynasties().find(dyn); it != w.dynasties().end()) {
            if (!it->second.name.empty()) d["name"] = it->second.name;
            if (const Character* fo = w.character(it->second.founder)) d["founder"] = nameOf(t, *fo);
        }
    Json households = Json::array();
    for (EntityId fid : fams) {
        const Family& f = w.families().at(fid);
        auto st = w.settlements().find(f.settlement);
        households.push_back({{"id", fid}, {"name", f.name}, {"where", st == w.settlements().end() ? "" : st->second.name}});
    }
    d["households"] = households;
    Json members = Json::array();
    int alive = 0, dead = 0, grown = 0, kids = 0;
    double purse = 0, renown = 0;
    std::set<EntityId> ids;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && fams.count(c.status.family)) ids.insert(id);
    for (EntityId id : ids) {
        const Character& c = *w.character(id);
        const bool child = c.body.stage() == "child";
        if (c.body.alive) {
            ++alive;
            (child ? kids : grown)++;
            purse += c.standing.purse;
            renown = std::max(renown, c.standing.renown);
        } else ++dead;
        Json kin = Json::array();
        if (id != viewer)
            for (const auto& k : kinOf(w, *me, c)) kin.push_back(textOr(t, "ui2d.sheet.kin." + k + "." + std::string(1, c.body.sex), k));
        const Family* f = w.familyOf(c);
        members.push_back({{"id", id},
                           {"name", nameOf(t, c)},
                           {"alive", c.body.alive},
                           {"age", r2(c.body.ageDays / kDaysPerYear)},
                           {"sex", std::string(1, c.body.sex)},
                           {"child", child},
                           {"house", f ? f->name : ""},
                           {"occ", c.occupation.empty() ? "" : textOr(t, "ui2d.sheet.occ." + c.occupation, c.occupation)},
                           {"act", actName(t, c)},
                           {"goal", goalName(t, c)},
                           {"hp", r2(c.body.health)},
                           {"pl", c.controller.isPlayer()},
                           {"pid", c.controller.isPlayer() ? c.controller.playerId : 0},   // LR-160: whose person
                           {"cause", c.body.causeOfDeath.empty() ? "" : t.name("cause", c.body.causeOfDeath)},   // LR-188
                           {"lead", c.body.alive && mayLead(w, t.player, c)},
                           {"spouse", c.status.spouse},
                           {"mother", c.status.mother},
                           {"father", c.status.father},
                           {"kin", kin}});
    }
    d["members"] = members;
    d["alive"] = alive;
    d["dead"] = dead;
    d["grown"] = grown;
    d["kids"] = kids;
    d["purse"] = r2(purse);
    d["renown"] = r2(renown);
    const EntityId heir = heirOf(w, *me);
    d["heir"] = heir;
    // the house's chronicle: what the village saw of its people
    Json log = Json::array();
    const auto& L = w.chronicleLog();
    for (std::size_t i = L.size(); i-- > 0 && log.size() < 60;) {
        const ChronicleEntry& e = L[i];
        bool ours = false;
        for (EntityId x : e.who) ours = ours || ids.count(x);
        if (!ours) continue;
        std::string text = e.code;
        if (t.loc && t.loc->has(t.lang, e.code)) text = t.loc->text(t.lang, e.code, locArgs(*t.loc, t.lang, w, e.params));
        log.push_back({{"day", e.tick / kTicksPerDay}, {"t", hhmm(e.tick)}, {"text", text}});
    }
    d["log"] = log;
    // LR-188: the law, who would keep the hearth were the viewer to die now, the legacy
    d["law"] = lawJsonOf(w, t, *me, gov);
    d["cultureName"] = t.name("culture", cultureOf(w, *me));
    d["faithName"] = t.name("faith", faithOf(w, *me));
    d["meName"] = nameOf(t, *me);
    d["candidates"] = candidatesJson(w, t, *me, gov, false);
    {
        Json lg;
        // the blood: inheritable traits that run in the house (two or more carry them)
        std::map<std::string, int> tr;
        for (EntityId id : ids)
            for (const auto& x : w.character(id)->traits)
                if (auto it = w.content().traits.find(x); it != w.content().traits.end() && it->second.inherit > 0) ++tr[x];
        std::string blood;
        for (const auto& [x, n] : tr)
            if (n >= 2) blood += (blood.empty() ? "" : ", ") + t.name("trait", x);
        lg["blood"] = blood;
        // feuds: houses whose people the kin hate; allies: houses married into
        std::map<EntityId, double> hate;
        std::set<EntityId> allies;
        for (EntityId id : ids) {
            const Character& c = *w.character(id);
            if (!c.body.alive) continue;
            for (const auto& [oid, r] : c.relations) {
                const Character* o = w.character(oid);
                if (!o || o->isAnimal() || o->status.family == kNone || fams.count(o->status.family)) continue;
                if (r.enmity >= 0.3 || r.affinity <= -0.3) hate[o->status.family] += std::max(r.enmity, -r.affinity);
            }
            if (const Character* sp = w.character(c.status.spouse); sp && sp->status.family != kNone && !fams.count(sp->status.family))
                allies.insert(sp->status.family);
            if (const Character* mo = w.character(c.status.mother); mo && mo->status.family != kNone && !fams.count(mo->status.family))
                allies.insert(mo->status.family);
        }
        auto famName = [&](EntityId f) {
            auto it = w.families().find(f);
            return it == w.families().end() ? std::string() : it->second.name;
        };
        std::string feud, ally;
        for (const auto& [f, v] : hate) feud += (feud.empty() ? "" : ", ") + famName(f);
        for (EntityId f : allies) ally += (ally.empty() ? "" : ", ") + famName(f);
        lg["feud"] = feud;
        lg["allies"] = ally;
        lg["funeral"] = d["law"]["funeral"];
        auto st = w.settlements().find(mf->settlement);
        lg["seat"] = st == w.settlements().end() ? "" : st->second.name;
        d["legacy"] = lg;
    }
    return d;
}

} // namespace lr::client2d
