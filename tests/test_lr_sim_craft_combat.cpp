// LR-278 (F2 of epic LR-275): the combat profile of things made from parts. Reference
// assemblies (spear, clubs, axe, knife, a long blade nobody named, shield, armour) give numbers
// close to weapons.json / armor.json / shields.json and map onto the matching entry; wear goes by
// parts and layers (a torn hide weakens the block, a torn strap drops the shield, fallen tusks take
// the point), repair brings it back; the profile is deterministic and cached by key.
// LR_CMAP_DUMP=1 prints every reference's profile.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/combat/combat.hpp"
#include "sim/combat/combat_data.hpp"
#include "sim/craft/combat_profile.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;
namespace combat = lr::combat;

namespace {

const std::string kDir = std::string(LR_SIM_SOURCE_DIR) + "/content/ai/craft";

const CraftData& data() {
    static const CraftData d = CraftData::load(kDir);
    return d;
}
const CombatMap& cmap() {
    static const CombatMap m = CombatMap::load(kDir);
    return m;
}
const combat::CombatData& cdata() {
    static const combat::CombatData d = combat::CombatData::load(std::string(LR_SIM_SOURCE_DIR) + "/content/combat");
    return d;
}

Piece pc(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {}, int count = 1,
         const std::string& role = "", const std::string& origin = "") {
    Piece p;
    p.kind = kind;
    p.material = mat;
    p.size = std::move(size);
    p.count = count;
    p.role = role;
    p.origin = origin;
    p.q = 0.6;
    return p;
}

Workplace shop() {
    Workplace wp;
    wp.tools.push_back(Tool{{"striking"}, 0.6, 0.6});
    wp.tools.push_back(Tool{{"cutting"}, 0.6, 0.6});
    return wp;
}

Assembly step(const Assembly& a, const OpInput& in) {
    std::string arg;
    const std::string why = checkOp(data(), a, in, shop(), &arg);
    if (!why.empty()) std::cerr << "  step " << in.op << " refused: " << why << " (" << arg << ")\n";
    CHECK(why.empty());
    if (!why.empty()) return a;
    return applyOp(data(), a, in, 0.65);
}

OpInput cover(std::vector<std::string> surfaces, Piece sheet) {
    OpInput in;
    in.op = "cover";
    in.surfaces = std::move(surfaces);
    in.slots["sheet"] = {std::move(sheet)};
    return in;
}
OpInput attach(const std::string& surface, const std::string& pattern, Piece piece, int part = 0,
               const std::string& role = "", const std::string& point = "") {
    OpInput in;
    in.op = "attach";
    in.part = part;
    if (!surface.empty()) in.surfaces = {surface};
    in.pattern = pattern;
    in.point = point;
    in.role = role;
    in.count = piece.count;
    in.slots["pieces"] = {std::move(piece)};
    return in;
}
OpInput bind(const std::string& point, Piece b, const std::string& binder = "", int part = 0,
             const std::string& role = "") {
    OpInput in;
    in.op = "bind";
    in.part = part;
    in.point = point;
    in.role = role;
    in.slots["b"] = {std::move(b)};
    if (!binder.empty()) in.slots["binder"] = {pc("cord", binder)};
    return in;
}
OpInput plate(const std::string& surface, Piece plates) {
    OpInput in;
    in.op = "plate";
    in.surfaces = {surface};
    in.slots["plates"] = {std::move(plates)};
    return in;
}
Assembly base(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {},
              const std::string& role = "body") {
    return singlePart(data(), pc(kind, mat, std::move(size)), role);
}

// --- references (as in test_lr_sim_craft_parts.cpp) ------------------------------------------

Assembly roundShield(bool tusks = false) {
    Assembly a = base("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    a = step(a, cover({"front", "back"}, pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}}, 1, "", "boar")));
    if (tusks) a = step(a, attach("front", "ring", pc("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8, "trim", "boar")));
    a = step(a, attach("back", "center", pc("band", "leather", {{"length", 0.5}, {"width", 0.04}})));
    return a;
}
Assembly leatherArmour() {
    Piece sh = pc("shell", "leather", {{"girth", 1.0}, {"height", 0.55}, {"thick", 0.004}});
    sh.zone = "torso";
    Assembly a = singlePart(data(), sh, "body");
    return step(a, attach("outer", "line", pc("cord", "leather", {{"length", 0.3}}, 6, "fastener")));
}
Assembly bronzeArmour() {
    return step(leatherArmour(), plate("outer", pc("plate", "bronze", {{"length", 0.15}, {"width", 0.06}, {"thick", 0.002}}, 32)));
}
Assembly spear(const std::string& tipMat) {
    Assembly a = base("rod", "ash_wood", {{"length", 2.0}, {"radius", 0.015}}, "shaft");
    return step(a, bind("tip", pc("spike", tipMat, {{"length", 0.14}, {"base", 0.02}}), "sinew"));
}
Assembly club(const std::string& headMat, double r) {
    Assembly a = base("rod", "ash_wood", {{"length", 0.7}, {"radius", 0.018}}, "shaft");
    return step(a, bind("tip", pc("lump", headMat, {{"radius", r}}), "sinew"));
}
Assembly axe() {
    Assembly ax = base("rod", "ash_wood", {{"length", 0.7}, {"radius", 0.018}}, "shaft");
    return step(ax, bind("tip", pc("plate", "bronze", {{"length", 0.16}, {"width", 0.09}, {"thick", 0.004}}), "sinew"));
}
Assembly knife() {
    Assembly kn = base("plate", "flint", {{"length", 0.12}, {"width", 0.03}, {"thick", 0.004}}, "blade");
    return step(kn, bind("butt", pc("rod", "oak_wood", {{"length", 0.1}, {"radius", 0.012}}), "sinew", 0, "handle"));
}
// a long bronze blade with a handle: no archetype for it, the profile comes from its functions
Assembly longBlade() {
    Assembly b = base("plate", "bronze", {{"length", 0.6}, {"width", 0.045}, {"thick", 0.005}}, "blade");
    return step(b, bind("butt", pc("rod", "oak_wood", {{"length", 0.14}, {"radius", 0.014}}), "sinew", 0, "handle"));
}

CombatProfile prof(const Assembly& a) { return combatProfile(data(), cmap(), &cdata(), a); }

void dump(const std::string& name, const Assembly& a, const CombatProfile& p) {
    if (!std::getenv("LR_CMAP_DUMP")) return;
    std::cerr << "== " << name << " form=" << a.form << " ->" << p.form << "\n   m:";
    for (const auto& [k, v] : a.m)
        if (k.find('.') == std::string::npos) std::cerr << " " << k << "=" << v;
    std::cerr << "\n   fn:";
    for (const auto& [k, v] : a.fn) std::cerr << " " << k << "=" << v;
    const auto& W = p.weapon;
    if (W.valid) {
        std::cerr << "\n   weapon base=" << W.base << " reach=" << W.reach << " w=" << W.weight << " st=" << W.stamina
                  << " sp=" << W.speed << " dur=" << W.durability << " dm=" << W.damageMult << " durm=" << W.durabilityMult;
        for (const auto& [t, s] : W.dmg) std::cerr << " " << t << "=" << s.lo << ".." << s.hi;
        for (const auto& [dir, t] : W.dirType) std::cerr << " " << dir << ":" << t;
    }
    if (p.armor.valid) {
        std::cerr << "\n   armor stpen=" << p.armor.staminaPen << " dur=" << p.armor.durability;
        for (const auto& L : p.armor.layers) {
            std::cerr << "\n     " << L.what << " base=" << L.base << " eff=" << L.eff << " gap=" << L.gap << " gapAdd=" << L.gapAdd;
            for (const auto& [t, v] : L.pen) std::cerr << " pen." << t << "=" << v;
            for (const auto& [t, v] : L.trans) std::cerr << " tr." << t << "=" << v;
        }
    }
    if (p.shield.valid)
        std::cerr << "\n   shield base=" << p.shield.base << " guard=" << p.shield.guardMult << " st=" << p.shield.stamina
                  << " w=" << p.shield.weight << " str=" << p.shield.blockStrength << " bash=" << p.shield.bash
                  << " parry=" << p.shield.parryWindow << " area=" << p.shield.blockArea;
    std::cerr << "\n   tags:";
    for (const auto& t : p.tags) std::cerr << " " << t;
    std::cerr << "\n";
}

const combat::WeaponDef& W(const std::string& id) { return cdata().weapons[cdata().weapon(id)]; }
double hiOf(const combat::WeaponDef& w, const std::string& type) {
    for (std::size_t t = 0; t < cdata().dtypes.size(); ++t)
        if (cdata().dtypes[t] == type && t < w.hasType.size() && w.hasType[t]) return w.types[t].hi;
    return 0.0;
}
bool near(double v, double want, double tol) { return std::abs(v - want) <= tol * std::max(1.0, std::abs(want)); }
void checkNear(const char* what, double v, double want, double tol) {
    if (!near(v, want, tol)) std::cerr << "  " << what << ": " << v << " vs " << want << " (tol " << tol << ")\n";
    CHECK(near(v, want, tol));
}

// A weapon from parts maps onto `id` and its top damage of `type` is within tol of the data.
void checkWeapon(const std::string& name, const Assembly& a, const std::string& id, const std::string& type, double tol) {
    const CombatProfile p = prof(a);
    dump(name, a, p);
    CHECK(p.weapon.valid);
    if (p.weapon.base != id) std::cerr << "  " << name << ": base " << p.weapon.base << ", want " << id << "\n";
    CHECK_EQ(p.weapon.base, id);
    CHECK_EQ(p.weapon.reach, W(id).reach);
    const auto it = p.weapon.dmg.find(type);
    CHECK(it != p.weapon.dmg.end());
    if (it != p.weapon.dmg.end()) checkNear((name + " " + type).c_str(), it->second.hi, hiOf(W(id), type), tol);
    checkNear((name + " damageMult").c_str(), p.weapon.damageMult, 1.0, tol);
}

// An armour layer maps onto an armor.json entry that covers exactly its zones (the combat core
// protects by the entry's cover), and the entry's pen scaled by eff is the layer's own.
void checkMapped(const ArmorLayerProfile& L) {
    CHECK(!L.base.empty());
    if (L.base.empty()) return;
    const combat::ArmorDef& A = cdata().armors[cdata().armor(L.base)];
    for (std::size_t z = 0; z < cdata().zones.size(); ++z) {
        const bool mine = std::find(L.zones.begin(), L.zones.end(), cdata().zones[z]) != L.zones.end();
        CHECK_EQ(mine, z < A.cover.size() && A.cover[z] != 0);
    }
    const int slash = cdata().dtypeIx.at("slash");
    checkNear((L.base + " pen.slash*eff").c_str(), A.pen[slash] * L.eff, L.pen.at("slash"), 0.35);
}

int partOfRole(const Assembly& a, const std::string& role) {
    for (const auto& p : a.parts)
        if (p.role == role) return p.id;
    return -1;
}

} // namespace

TEST(lr_cmap_loaded) {
    const CombatMap& m = cmap();
    for (const auto& e : m.errors) std::cerr << "  " << e << "\n";
    CHECK(m.errors.empty());
    CHECK(m.loaded);
    const auto& cd = cdata();
    for (const auto& id : m.baseWeapons) CHECK(cd.hasWeapon(id));
    for (const auto& id : m.baseArmor) CHECK(cd.armorIx.count(id) == 1);
    for (const auto& id : m.baseShields) CHECK(cd.shieldIx.count(id) == 1);
    for (const auto& dmg : m.damage) CHECK(cd.dtypeIx.count(dmg.type) == 1);
    for (const auto& dir : m.dirs) CHECK(cd.dirIx.count(dir.dir) == 1);
    // every armour zone of the combat core has a body zone of the parts
    for (const auto& z : cd.zones) {
        bool found = false;
        for (const auto& bz : data().parts.zones) found = found || bz.combat == z;
        CHECK(found);
    }
    // every wear event names roles / layer kinds the parts know
    for (const auto& [ev, rules] : m.wearEvents)
        for (const auto& r : rules) {
            for (const auto& role : r.roles) CHECK(data().parts.role(role) != nullptr);
            for (const auto& role : r.joints) CHECK(data().parts.role(role) != nullptr);
            for (const auto& l : r.layers) CHECK(data().parts.layer(l) != nullptr);
        }
}

TEST(lr_cmap_weapons_match_data) {
    // the old weapons.json entries are the references: a thing from parts that is one of them
    // gives numbers close to it (one formula for all, so the tolerance is wide but bounded)
    checkWeapon("spear bronze", spear("bronze"), "spear", "thrust", 0.25);
    checkWeapon("club granite", club("granite", 0.045), "stone_club", "blunt", 0.25);
    checkWeapon("club oak", club("oak_wood", 0.05), "cudgel", "blunt", 0.3);
    checkWeapon("axe bronze", axe(), "axe", "slash", 0.25);
    checkWeapon("knife flint", knife(), "dagger", "slash", 0.35);
    // a flint point is weaker than bronze, still a spear
    const CombatProfile fs = prof(spear("flint")), bs = prof(spear("bronze"));
    dump("spear flint", spear("flint"), fs);
    CHECK(fs.weapon.valid);
    CHECK(fs.weapon.dmg.at("thrust").hi < bs.weapon.dmg.at("thrust").hi);
    // directions: the spear thrusts with its point and swings blunt, no under-swing at reach 3
    CHECK_EQ(bs.weapon.dirType.at("thrust"), std::string("thrust"));
    CHECK_EQ(bs.weapon.dirType.at("overhead"), std::string("blunt"));
    CHECK(bs.weapon.dirType.count("under") == 0);
    // speed and stamina follow mass and balance: the axe is slower than the knife
    const CombatProfile ax = prof(axe()), kn = prof(knife());
    CHECK(ax.weapon.speed < kn.weapon.speed);
    CHECK(ax.weapon.stamina > kn.weapon.stamina);
    // planner tags
    CHECK(bs.has("can_pierce"));
    CHECK(bs.has("two_handed"));
    CHECK(bs.has("can_throw"));
    CHECK(!ax.has("can_pierce"));
    CHECK(!ax.has("can_block"));
}

TEST(lr_cmap_profile_from_functions) {
    // nobody named the long blade: the profile still comes from its functions, a sword-like cutter
    const Assembly b = longBlade();
    const CombatProfile p = prof(b);
    dump("long blade", b, p);
    CHECK(p.weapon.valid);
    CHECK(p.weapon.dmg.count("slash") == 1);
    CHECK(p.weapon.base == "sword" || p.weapon.base == "axe"); // no point: a cutter of the nearest kind
    CHECK(p.weapon.dmg.count("thrust") == 0);
    // a staff (no head, no point, no edge) is no weapon at all by the data
    Assembly st = base("rod", "ash_wood", {{"length", 1.8}, {"radius", 0.017}}, "shaft");
    const CombatProfile sp = prof(st);
    dump("staff", st, sp);
    if (sp.weapon.valid) CHECK(sp.weapon.dmg.count("thrust") == 0 && sp.weapon.dmg.count("slash") == 0);
}

TEST(lr_cmap_armor_match_data) {
    const Assembly la = leatherArmour();
    const CombatProfile lp = prof(la);
    dump("leather armour", la, lp);
    CHECK(lp.armor.valid);
    CHECK(!lp.weapon.valid);
    CHECK(lp.armor.cover.count("torso") == 1);
    CHECK_EQ(lp.armor.layers.size(), std::size_t(1));
    if (!lp.armor.layers.empty()) {
        const auto& L = lp.armor.layers[0];
        checkNear("leather pen.slash", L.pen.at("slash"), 0.15, 0.6); // hide-like leather
        CHECK(L.gap == 0.0);
        checkMapped(L);
    }
    const Assembly ba = bronzeArmour();
    const CombatProfile bp = prof(ba);
    dump("bronze armour", ba, bp);
    CHECK_EQ(bp.armor.layers.size(), std::size_t(2));
    if (bp.armor.layers.size() == 2) {
        const auto& P = bp.armor.layers[1];
        CHECK_EQ(P.what, std::string("plating"));
        CHECK_EQ(P.base, std::string("bronze_plate"));
        checkNear("bronze pen.slash", P.pen.at("slash"), 0.85, 0.15);
        checkNear("bronze pen.thrust", P.pen.at("thrust"), 0.75, 0.2);
        CHECK(P.gap > 0.3 && P.gap < 0.7); // the strips leave gaps: more metal closes them
        checkMapped(P);
    }
    CHECK(bp.armor.staminaPen > lp.armor.staminaPen);
}

TEST(lr_cmap_shield_match_data) {
    const Assembly s = roundShield();
    const CombatProfile p = prof(s);
    dump("round shield", s, p);
    CHECK(p.shield.valid);
    CHECK_EQ(p.shield.base, std::string("round"));
    checkNear("round guard", p.shield.guardMult, cdata().shields[cdata().shield("round")].guardMult, 0.1);
    CHECK(p.has("can_block"));
    const Assembly t = roundShield(true);
    const CombatProfile pt = prof(t);
    dump("tusk shield", t, pt);
    CHECK(pt.shield.bash > p.shield.bash);
    CHECK(pt.has("scary") || pt.shield.bash > p.shield.bash + 1.0);
}

TEST(lr_cmap_wear_by_parts) {
    const CraftData& d = data();
    const CombatMap& m = cmap();
    // shield: blocks tear the hide on the face; the block gets weaker, then the strap gives
    Assembly s = roundShield(true);
    const CombatProfile fresh = prof(s);
    bool torn = false;
    for (int i = 0; i < 400 && !torn; ++i) torn = !wearAssembly(d, m, s, "block", 1.5).torn.empty();
    CHECK(torn);
    const CombatProfile worn = prof(s);
    dump("worn shield", s, worn);
    CHECK(worn.key != fresh.key);
    CHECK(worn.shield.blockStrength < fresh.shield.blockStrength);
    // tusks fall off one by one: the point goes down with them
    const int tusks = partOfRole(s, "trim");
    CHECK(tusks >= 0);
    Assembly s2 = roundShield(true);
    s2.part(tusks)->cond = 0.5;
    const Assembly w2 = wornAssembly(d, m, s2);
    CHECK(w2.part(tusks) && w2.part(tusks)->count == 4);
    CHECK(w2.m.at("point") < roundShield(true).m.at("point"));
    // the strap tears off its joint: no hold, no shield, the planner loses can_block
    Assembly s3 = roundShield();
    const int strap = partOfRole(s3, "handle") >= 0 ? partOfRole(s3, "handle") : partOfRole(s3, "strap");
    CHECK(strap >= 0);
    if (strap >= 0) s3.part(strap)->joint = 0.0;
    const CombatProfile dropped = prof(s3);
    CHECK(!dropped.shield.valid);
    CHECK(!dropped.has("can_block"));
    // repair the strap: the shield is back
    repairPart(d, m, s3, strap, 0.7);
    CHECK(prof(s3).shield.valid);

    // spear: strikes dull the point, damage falls toward dull_min; repair sharpens it back
    Assembly sp = spear("bronze");
    const double fresh0 = prof(sp).weapon.dmg.at("thrust").hi;
    for (int i = 0; i < 60; ++i) wearAssembly(d, m, sp, "strike", 1.0);
    const CombatProfile dull = prof(sp);
    dump("dull spear", sp, dull);
    const int head = partOfRole(sp, "head");
    CHECK(head >= 0);
    if (head >= 0) CHECK(sp.part(head)->cond < 1.0);
    CHECK(dull.weapon.valid);
    if (dull.weapon.valid) {
        CHECK(dull.weapon.dmg.at("thrust").hi < fresh0);
        CHECK(dull.weapon.dmg.at("thrust").hi >= fresh0 * m.dullMin - 1e-9);
        CHECK(dull.weapon.damageMult < prof(spear("bronze")).weapon.damageMult);
    }
    if (head >= 0) repairPart(d, m, sp, head, 0.9);
    CHECK(prof(sp).weapon.dmg.at("thrust").hi > dull.weapon.dmg.at("thrust").hi);
    // the shaft breaks: the carrying part is gone, nothing to fight with
    Assembly br = spear("bronze");
    br.parts.front().cond = 0.0;
    const CombatProfile none = prof(br);
    CHECK(!none.weapon.valid);
    CHECK(none.tags.empty());

    // armour: hits wear the plates, then the leather under them
    Assembly ar = bronzeArmour();
    const CombatProfile a0 = prof(ar);
    for (int i = 0; i < 60; ++i) wearAssembly(d, m, ar, "armor_hit", 1.0);
    const CombatProfile a1 = prof(ar);
    dump("worn armour", ar, a1);
    CHECK(a1.armor.valid);
    if (a1.armor.valid && a0.armor.layers.size() == 2 && a1.armor.layers.size() == 2)
        CHECK(a1.armor.layers[1].pen.at("slash") < a0.armor.layers[1].pen.at("slash"));
}

TEST(lr_cmap_deterministic_cached) {
    const Assembly a = spear("bronze");
    const CombatProfile p1 = prof(a), p2 = prof(spear("bronze"));
    CHECK_EQ(p1.key, p2.key);
    CHECK_EQ(p1.weapon.dmg.at("thrust").hi, p2.weapon.dmg.at("thrust").hi);
    ProfileCache cache;
    cache.get(data(), cmap(), &cdata(), a);
    cache.get(data(), cmap(), &cdata(), a);
    CHECK_EQ(cache.misses, 1);
    Assembly w = a;
    wearAssembly(data(), cmap(), w, "strike", 3.0);
    cache.get(data(), cmap(), &cdata(), w);
    CHECK_EQ(cache.misses, 2);
    // without combat data there is no mapping, the profile itself is the same
    const CombatProfile raw = combatProfile(data(), cmap(), nullptr, a);
    CHECK(raw.weapon.base.empty());
    CHECK_EQ(raw.weapon.dmg.at("thrust").hi, p1.weapon.dmg.at("thrust").hi);
}

TEST(lr_cmap_onto_fighter) {
    // the combat core gets a weapons.json id with multipliers, armour ids with eff/gap, a shield id
    combat::FighterSpec s;
    s.weapon = "fists";
    applyWeapon(prof(spear("bronze")), s);
    CHECK_EQ(s.weapon, std::string("spear"));
    CHECK(s.damageMult > 0.7 && s.damageMult < 1.3);
    applyArmor(prof(bronzeArmour()), s);
    CHECK_EQ(s.armor.size(), std::size_t(2));
    CHECK_EQ(s.armorEff.size(), s.armor.size());
    CHECK_EQ(s.armorGap.size(), s.armor.size());
    applyShield(prof(roundShield()), s);
    CHECK_EQ(s.shield, std::string("round"));
    // every id it gives is one the combat core knows
    CHECK(cdata().hasWeapon(s.weapon));
    for (const auto& id : s.armor) CHECK(cdata().armorIx.count(id) == 1);
    CHECK(cdata().shieldIx.count(s.shield) == 1);
}
