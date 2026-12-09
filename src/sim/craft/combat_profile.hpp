#pragma once
// LR-278 (F2 of epic LR-275): the combat profile of a thing made from parts.
// The combat core does not read the tree of parts. combat_map (content/ai/craft/combat_map.json)
// turns the thing's metrics and functions (recognizeAssembly) and its layers into a small fixed
// structure: a weapon block (reach, mass, balance, damage per type lo..hi, speed, durability),
// a protection block (layers by body zone: pen, trans, gap; stamina penalty), a block/shield block
// (area, strength, parry window, bash, guard) and planner tags (can_block, can_pierce, ...).
// Every number is a data formula; the code only gathers the inputs and maps the result onto the
// nearest weapons.json / armor.json / shields.json entry with multipliers, so the combat core and
// its golden runs stay as they are (FighterSpec: weapon id + damageMult/durabilityMult, armour
// id + armorEff/armorGap, shield id).
// Wear goes by parts and layers (Part::cond, PartLayer::cond, Part::joint): a torn hide weakens
// the block, a tusk that fell off takes its point, a torn strap takes the hold. The profile is
// computed over the thing as it is now (worn parts thinner, broken ones gone) and cached by key.
// Deterministic, no rolls.

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "sim/craft/assembly.hpp"
#include "sim/craft/craft_expr.hpp"

namespace lr::combat {
struct CombatData;
struct FighterSpec;
} // namespace lr::combat

namespace lr::sim::craft {

// --- data ---------------------------------------------------------------------------------

struct CmapDamage {
    std::string type; // combat damage type (slash, thrust, blunt)
    Expr hi;          // the top of the span; lo = hi * lo_ratio
};
struct CmapDir {
    std::string dir;                 // combat direction
    std::vector<std::string> prefer; // damage types in order: the first the weapon has
    Expr when;                       // empty = always
};
// Per material tag: how a layer of it stops a cut (per mm) and takes a blow (per mm).
struct CmapArmorTag {
    std::string tag;
    double cut = 0.0, absorb = 0.0;
};
struct CmapWearRule {
    std::vector<std::string> roles;  // parts of these roles wear (as parts)
    std::vector<std::string> joints; // parts of these roles wear at their joint to the parent
    std::vector<std::string> layers; // layers of these kinds wear ...
    std::vector<std::string> on;     // ... on these surfaces ("" = any)
    double share = 1.0;
};

struct CombatMap {
    std::vector<std::string> strikerRoles; // the parts that hit (head, blade, edge); none = the root
    double loRatio = 0.6;
    // weapon
    Expr weaponWhen, reach, stamina, speed, durability, balance, pen;
    std::vector<CmapDamage> damage;
    std::vector<CmapDir> dirs;
    double minHi = 1.0;                    // a type below this does not count
    std::vector<std::string> baseWeapons;  // weapons.json entries a made weapon maps onto
    double reachWeight = 3.0;              // distance: one reach step = this many damage points
    // protection
    Expr armorWhen;
    double minCover = 0.3;                 // a zone counts as covered from this coverage
    std::vector<CmapArmorTag> armorTags;   // first match by the material's tags
    CmapArmorTag armorDefault;
    double thrustShare = 0.7;              // thrust resistance = cut resistance ^ (1/share)... see .cpp
    double transCutShare = 0.85;           // (1 - trans) of a cut = share of (1 - trans) of a blow
    Expr layerQ;                           // quality factor of a layer: vars q, cond
    Expr staminaPen, armorDurability, noise;
    std::vector<std::string> baseArmor;
    // block / shield
    Expr shieldWhen, guard, shieldStamina, parry, bash, blockStrength;
    std::vector<std::string> baseShields;
    // planner tags: tag -> condition
    std::vector<std::pair<std::string, Expr>> tags;
    // wear
    Expr partDurability, layerDurability, jointDurability; // vars of the part/layer: q, toughness, hardness, mass, thick_mm, joint
    std::map<std::string, std::vector<CmapWearRule>> wearEvents; // strike, parry, block, armor_hit
    double jointLost = 0.05;   // a part whose joint falls below this drops off
    double dullMin = 0.6;      // damage at a fully worn striker (as wear.json min_dmg_mult)
    Expr repairRestore;        // cond after repair: vars q, cond
    std::string repairFlaw;    // local flaw a repair leaves

    std::vector<std::string> errors;
    bool loaded = false;

    static CombatMap fromJson(const Json& j);
    static CombatMap load(const std::string& craftDir); // <dir>/combat_map.json
};

// --- profile ------------------------------------------------------------------------------

struct DmgSpan {
    double lo = 0.0, hi = 0.0;
};

struct WeaponProfile {
    bool valid = false;
    int reach = 0;
    double reachM = 0.0, weight = 0.0, stamina = 0.0, speed = 1.0, durability = 0.0, balance = 0.0, pen = 0.0;
    std::map<std::string, DmgSpan> dmg;          // damage type -> span
    std::map<std::string, std::string> dirType;  // direction -> damage type
    // onto the combat data
    std::string base;
    double damageMult = 1.0, durabilityMult = 1.0;
};

struct ArmorLayerProfile {
    std::string what;                      // "shell" (the body and its covers) | "plating"
    std::vector<std::string> zones;        // combat zones it covers
    std::map<std::string, double> pen;     // slash, thrust
    std::map<std::string, double> trans;   // slash, thrust, blunt
    double gap = 0.0;
    std::string base;
    double eff = 1.0, gapAdd = 0.0;
};

struct ArmorProfile {
    bool valid = false;
    std::vector<ArmorLayerProfile> layers;
    std::map<std::string, double> cover; // combat zone -> coverage
    double staminaPen = 0.0, durability = 0.0, noise = 0.0;
};

struct ShieldProfile {
    bool valid = false;
    double blockArea = 0.0, blockStrength = 0.0, parryWindow = 0.0, bash = 0.0;
    double guardMult = 1.0, stamina = 0.0, weight = 0.0;
    std::string base;
};

struct CombatProfile {
    std::uint64_t key = 0; // assembly hash with its wear: recompute when it changes
    std::string form;      // the archetype the worn thing is now
    WeaponProfile weapon;
    ArmorProfile armor;
    ShieldProfile shield;
    std::set<std::string> tags;
    bool has(const std::string& tag) const { return tags.count(tag) > 0; }
};

// The thing as it is now: parts broken or fallen off are gone (with what hangs on them),
// worn layers thinner, counted parts fewer; recognized again.
Assembly wornAssembly(const CraftData& d, const CombatMap& cm, const Assembly& a);
// Key of the thing with its wear (assemblyHash + conditions and joints).
std::uint64_t profileKey(const Assembly& a);

// The profile. cd may be null: then no mapping onto weapons.json/armor.json (base empty).
CombatProfile combatProfile(const CraftData& d, const CombatMap& cm, const ::lr::combat::CombatData* cd,
                            const Assembly& a);

// Cache by key (the instance keeps its profile until it wears, is repaired or changes).
class ProfileCache {
public:
    const CombatProfile& get(const CraftData& d, const CombatMap& cm, const ::lr::combat::CombatData* cd, const Assembly& a);
    void clear() { m_.clear(); }
    std::size_t size() const { return m_.size(); }
    int misses = 0;

private:
    std::map<std::uint64_t, CombatProfile> m_;
};

// --- wear and repair ----------------------------------------------------------------------

struct WearReport {
    std::vector<int> broken;  // parts that broke or fell off by this event
    std::vector<std::pair<int, std::string>> torn; // layers worn through: part id, layer kind
};
// One combat event of `amount` (wear.json cost units) on the thing: strike, parry, block, armor_hit.
WearReport wearAssembly(const CraftData& d, const CombatMap& cm, Assembly& a, const std::string& event, double amount);
// Repair a part (and its layers, its joint) at quality q: the same skill as the operation that
// made it; the condition comes back by combat_map repair.restore, a local flaw marks it.
void repairPart(const CraftData& d, const CombatMap& cm, Assembly& a, int partId, double q);

// --- onto the combat core -----------------------------------------------------------------

// Put a made weapon / armour / shield into a fighter: weapon id + multipliers, armour layers with
// eff and gap, shield id. Only the blocks the profile has; the rest of the spec stays.
void applyWeapon(const CombatProfile& p, ::lr::combat::FighterSpec& s);
void applyArmor(const CombatProfile& p, ::lr::combat::FighterSpec& s);
void applyShield(const CombatProfile& p, ::lr::combat::FighterSpec& s);

} // namespace lr::sim::craft
