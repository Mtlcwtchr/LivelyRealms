// LR-269: the factor registry (factors.hpp). One table: the definition of a subject
// (where it may be used, what its key names) and how it is read.

#include "sim/underground_dig.hpp"
#include "sim/factors.hpp"
#include "sim/transport.hpp"

#include <algorithm>
#include <unordered_map>

#include "sim/ambitions.hpp"
#include "sim/building.hpp"
#include "sim/impressions.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/craft_parts_sim.hpp"
#include "sim/need_tiers.hpp"
#include "sim/news.hpp"
#include "sim/village_life.hpp"
#include "sim/world_fields.hpp"

namespace lr::sim {

namespace {

// x: the context; c: the character read (the target for t.<subject>); key: subject:<key>;
// s: the subject as written (crop subjects name their crop object type).
using Reader = double (*)(const EvalCtx& x, const Character& c, const std::string& key, const std::string& s);

struct Entry {
    FactorDef def;
    Reader read;
};

double stockOf(const WorldObject* o, const std::string& key) {
    if (!o) return 0.0;
    auto it = o->stock.find(key);
    return it == o->stock.end() ? 0.0 : it->second;
}

// Objects of a type (or live groups of a species) the character knows of / stands at.
double knownOrAt(const EvalCtx& x, const Character& c, const std::string& key, const std::string& s) {
    const Content& ct = x.w.content();
    if (const auto* sp = ct.speciesOf(key)) {
        // Animals move: known = a live group within the tracking radius.
        const double radius = s == "known" ? ct.config.trackRadiusM : ct.config.interactionRangeM * 4;
        int n = 0;
        const bool tame = sp->domestic;
        for (const auto& [id, o] : x.w.characters())
            if (o.body.alive && o.species == key && dist(o.pos, c.pos) <= radius &&
                (!tame || o.status.family == c.status.family)) // livestock: only the household's own
                ++n;
        return n;
    }
    const double range = ct.config.interactionRangeM;
    int n = 0;
    for (EntityId id : x.w.objectsOfType(key)) {
        if (!c.knownObjects.count(id)) continue;
        const WorldObject* o = x.w.object(id);
        if (!o) continue;
        if (o->reservedFor(c.id, x.w.now())) continue;
        if (!x.w.inSeason(*o)) continue;
        if (s == "at" && dist(o->pos, c.pos) > range) continue;
        ++n;
    }
    return n;
}

// The lean days of the next 150 (winter and the hungry gap of early spring, before
// anything grows to be gathered) - AL-82.
int leanDaysAhead(const World& w) {
    const int doy = (w.startDay() + w.day()) % kDaysPerYear;
    int lean = 0;
    for (int d = 0; d < calendarDays(150); ++d) {
        const int x = (doy + d) % kDaysPerYear;
        if (x >= 3 * (kDaysPerYear / 4) || x < kDaysPerYear / 6) ++lean;
    }
    return lean;
}

FactorDef def(std::string id, bool onTarget, bool scaled, std::string keyType, std::string doc) {
    FactorDef d;
    d.id = std::move(id);
    d.onTarget = onTarget;
    d.scaled = scaled;
    d.keyType = std::move(keyType);
    d.doc = std::move(doc);
    return d;
}

const std::vector<Entry>& table() {
    static const std::vector<Entry> t = {
        // ---- the person ----------------------------------------------------
        {def("need", true, false, "need", "a need's level 0..1 (as an input: its pull, LR-140)"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double { return c.need(k); }},
        {def("moodlet", true, false, "", "1 while the moodlet lasts"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return c.hasMoodlet(k, x.w.now()) ? 1.0 : 0.0;
         }},
        {def("mood", false, false, "", "mood 0..1 (0.5 = even)"),
         [](const EvalCtx& x, const Character& c, const std::string&, const std::string&) -> double {
             return (c.mood(x.w.now()) + 1.0) * 0.5;
         }},
        {def("body", true, false, "", "body:health | body:fatigue 0..1, body:pregnant 0/1"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             if (k == "pregnant") return isPregnant(x.w, c) ? 1.0 : 0.0;
             return k == "health" ? c.body.health : (k == "fatigue" ? c.body.fatigue : 0.0);
         }},
        {def("age", true, false, "", "1 at the life stage (child | adult | elder)"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return c.body.stage() == k ? 1.0 : 0.0;
         }},
        {def("trait", true, false, "trait", "1 with the trait"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return c.hasTrait(k) ? 1.0 : 0.0;
         }},
        {def("skill", true, false, "skill", "skill level 0..1"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             auto it = c.skills.find(k);
             return it == c.skills.end() ? 0.0 : it->second;
         }},
        {def("ambition", true, false, "",
             "LR-338: strength 0..1 of an ambition: ambition:any, ambition:<kind>, ambition:<kind>.<subject>"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return ambitionValue(c, k);
         }},
        {def("knows", true, false, "skill", "1 with the knowledge"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return c.knowledge.count(k) ? 1.0 : 0.0;
         }},
        // LR-281: recipes as assembly templates (craft_parts_sim.hpp)
        {def("part_recipe", true, false, "",
             "1 when a fast-craftable template makes the part form (part_recipe:<form>) or a thing with "
             "the function (part_recipe:fn.<fn>) from what is carried now"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             const bool byFn = k.rfind("fn.", 0) == 0;
             return partRecipeFor(x.w, c, byFn ? k.substr(3) : k, byFn).empty() ? 0.0 : 1.0;
         }},
        {def("part_fn", true, false, "", "best value of the function among the things made from parts carried"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return partFnHave(x.w, c, k);
         }},
        {def("reputation", true, false, "", "standing in the named reputation"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             auto it = c.reputation.find(k);
             return it == c.reputation.end() ? 0.0 : it->second;
         }},
        {def("has", true, true, "item", "items carried"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double { return c.has(k); }},
        {def("afloat", false, false, "", "afloat:any = 1 in a vessel on the water; afloat:<vessel type> in that kind (LR-335)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             if (!afloat(x.w, c)) return 0.0;
             if (k.empty() || k == "any") return 1.0;
             const WorldObject* o = x.w.object(vehicleOf(x.w, c.id));
             return o && o->type == k ? 1.0 : 0.0;
         }},
        {def("arms", false, false, "", "arms:ranged = carries a bow, sling... with what it shoots (LR-234)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             const CombatBridge* b = combatBridge(x.w.content());
             return k == "ranged" && b && rangedWeaponOf(*b, c) >= 0 ? 1.0 : 0.0;
         }},
        {def("right", true, false, "", "1 with the right (status)"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return c.status.rights.count(k) ? 1.0 : 0.0;
         }},
        {def("status_pair_any", true, false, "", "1 in any pair of the kind (married, betrothed...)"),
         [](const EvalCtx&, const Character& c, const std::string& k, const std::string&) -> double {
             return c.status.hasPairAny(k) ? 1.0 : 0.0;
         }},
        {def("verdict", true, false, "", "1 under the sentence; read from the target when there is one"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             const Character& who = x.targetChar ? *x.targetChar : c;
             return who.status.verdicts.count(k) ? 1.0 : 0.0;
         }},
        {def("fire", false, false, "", "fire:crew = 1 when called to put out a fire near the village (AL-115)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return k == "crew" && x.w.fields().firefighters.count(c.id) ? 1.0 : 0.0;
         }},
        {def("news", false, true, "", "weight of fresh news to tell (AL-111)"),
         [](const EvalCtx& x, const Character& c, const std::string&, const std::string&) -> double {
             return freshNewsWeight(x.w, c);
         }},
        // ---- the world -----------------------------------------------------
        {def("time", false, false, "", "time:night | time:day: 1 when it is"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             return (k == "night") == x.w.isNight() ? 1.0 : 0.0;
         }},
        {def("season", false, false, "", "1 in the season"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             return x.w.season() == k ? 1.0 : 0.0;
         }},
        {def("known", false, true, "place", "known free objects of a type (live groups of a species near)"),
         knownOrAt},
        {def("at", false, true, "place", "known free objects of a type within reach"), knownOrAt},
        // ---- the household -------------------------------------------------
        {def("home", false, true, "item", "items in the home store"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return stockOf(x.w.object(c.home), k);
         }},
        {def("home_food_days", false, true, "", "food in the home store, days per member"),
         [](const EvalCtx& x, const Character& c, const std::string&, const std::string&) -> double {
             return homeFoodDays(x.w, c);
         }},
        {def("home_food_cover", false, true, "",
             "food days against what is to come (as an input: days / (norm + lean days ahead), AL-82)"),
         [](const EvalCtx& x, const Character& c, const std::string&, const std::string&) -> double {
             return homeFoodDays(x.w, c);
         }},
        {def("home_food_spare", false, true, "", "food days beyond the next staple harvest (AL-93)"),
         [](const EvalCtx& x, const Character& c, const std::string&, const std::string&) -> double {
             return homeFoodDays(x.w, c) - daysToStapleHarvest(x.w);
         }},
        {def("farm", false, true, "", "farm:<key> of the target field, else of the household's fields; "
                                       "<crop type>:<key> the same for any crop object type"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string& s) -> double {
             return farmValue(x.w, c, x.target, k, cropSubjectType(x.w.content(), s));
         }},
        {def("herd", false, true, "", "herd:<key> of the target herd, else of the household's herds"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return herdValue(x.w, c, x.targetChar && x.targetChar->isAnimal() ? x.targetChar : nullptr, k);
         }},
        {def("care", false, true, "", "care:need = the most pressing ward's urgency, care:<need> its shortfall"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return careValue(x.w, c, k);
         }},
        {def("build", false, true, "", "what building work waits (building.hpp)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return buildValue(x.w, c, k);
         }},
        {def("dig", false, true, "", "dig:work = the household has a dig its member can go on with, dig:sites (underground_dig.hpp)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return digValue(x.w, c, k);
         }},
        {def("charity", false, true, "", "charity:need, charity:target (care.cpp)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return charityValue(x.w, c, x.targetChar, k);
         }},
        // ---- the target ----------------------------------------------------
        {def("target_stock", false, true, "item", "items in the target object"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             return stockOf(x.target, k);
         }},
        {def("target_owner", false, false, "", "target_owner:family | other | none | self"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             const std::string r = ownerRelation(c, x.target, x.targetChar);
             return (r == k || (k == "self" && r == "family")) ? 1.0 : 0.0;
         }},
        {def("site", false, true, "", "a build site's state (building.hpp)"),
         [](const EvalCtx& x, const Character& c, const std::string& k, const std::string&) -> double {
             return siteValue(x.w, c, x.target, k);
         }},
        {def("rel", false, false, "", "the actor's relation toward the target character (affinity, enmity...)"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             if (!x.targetChar) return 0.0;
             auto it = x.c.relations.find(x.targetChar->id);
             return it == x.c.relations.end() ? 0.0 : it->second.get(k);
         }},
        {def("status_pair", false, false, "", "1 when actor and target are a pair of the kind"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             if (!x.targetChar) return 0.0;
             return x.c.status.hasPair(x.targetChar->id, k) ? 1.0 : 0.0;
         }},
        {def("kn", false, false, "", "LR-313: what the actor believes of the target: kn:trait.<id> (0..1), kn:skill.<id>, kn:attr.<id> (unknown: 0 / the prior), kn:conf.<aspect> how sure"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             if (!x.targetChar) return 0.0;
             const bool conf = k.rfind("conf.", 0) == 0;
             const std::string aspect = conf ? k.substr(5) : k;
             const Belief b = beliefOf(x.w.content(), x.c, *x.targetChar, aspect);
             if (conf) return b.known ? b.conf : 0.0;
             if (b.known) return b.v;
             return aspect.rfind("attr.", 0) == 0 ? impressionRules(x.w.content()).attrPrior : 0.0;
         }},
        {def("kin", false, false, "", "kin:blood | kin:spouse | kin:household toward the target (LR-126)"),
         [](const EvalCtx& x, const Character&, const std::string& k, const std::string&) -> double {
             if (!x.targetChar) return 0.0;
             const Character& o = *x.targetChar;
             if (k == "blood") return bloodKin(x.w, x.c, o) ? 1.0 : 0.0;
             if (k == "spouse") return x.c.status.spouse == o.id || x.c.status.hasPair(o.id, "married") ? 1.0 : 0.0;
             if (k == "household") return x.c.status.family != kNone && x.c.status.family == o.status.family ? 1.0 : 0.0;
             return 0.0;
         }},
    };
    return t;
}

const std::unordered_map<std::string, const Entry*>& index() {
    static const std::unordered_map<std::string, const Entry*> m = [] {
        std::unordered_map<std::string, const Entry*> r;
        for (const Entry& e : table()) r.emplace(e.def.id, &e);
        return r;
    }();
    return m;
}

const Entry* entryOf(const Content& ct, const std::string& subject) {
    const auto& m = index();
    if (auto it = m.find(subject); it != m.end()) return it->second;
    if (!cropSubjectType(ct, subject).empty()) return m.at("farm");
    return nullptr;
}

} // namespace

const std::vector<FactorDef>& factorDefs() {
    static const std::vector<FactorDef> d = [] {
        std::vector<FactorDef> r;
        for (const Entry& e : table()) r.push_back(e.def);
        return r;
    }();
    return d;
}

const FactorDef* factorDef(const Content& ct, const std::string& subject) {
    const Entry* e = entryOf(ct, subject);
    return e ? &e->def : nullptr;
}

double factorValue(const EvalCtx& x, const std::string& subject, const std::string& key, bool onTarget) {
    // t.<subject>: the same subjects, read from the target character.
    if (onTarget && !x.targetChar) return 0.0;
    const Character& c = onTarget ? *x.targetChar : x.c;
    const Entry* e = entryOf(x.w.content(), subject);
    return e ? e->read(x, c, key, subject) : 0.0;
}

double factorInput(const World& w, const Character& c, const std::string& input, double norm) {
    const auto colon = input.find(':');
    const std::string subj = input.substr(0, colon);
    const std::string key = colon == std::string::npos ? "" : input.substr(colon + 1);
    if (subj == "need") return needPull(w.content(), c, key); // LR-140: a derived need weighs by care
    const Entry* e = entryOf(w.content(), subj);
    if (!e) return 1.0; // const
    const EvalCtx x{w, c, nullptr, nullptr};
    const double v = e->read(x, c, key, subj);
    if (!e->def.scaled) return v;
    if (norm <= 0.0) norm = 1.0;
    if (subj == "home_food_cover") norm += leanDaysAhead(w);
    return clamp01(v / norm);
}

} // namespace lr::sim
