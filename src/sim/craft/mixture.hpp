#pragma once
// LR-282 (F6 of the free procedural crafting, design doc LR-271 §8): mixtures.
//
// Liquid and loose things (dishes, drinks, potions, dyes, perfumes) are not a tree of
// parts but a composition: a set of ingredients, each with its mass and the history of
// what was done to it (cut this fine, cooked this far, soaked this long). Instead of the
// shape metrics of an assembly a mixture has a profile (nutrition, taste axes, toxic,
// aspects, potency, stability, texture, temperature, stage of cooking), and archetypes are
// predicates over that profile (content/ai/craft/mixtures.json): a stew, an ale, a healing
// potion fall out of what is in the pot, never out of a list of recipes. What matches
// nothing is "slop" with an honest profile.
//
// The operations are those of parts.json mixture_ops (cut, grind, heat, soak, infuse,
// distill, combine, ferment, dry, calcine, strain). Heat is continuous: a level 0..1 for
// a time in hours, integrated per ingredient into `cook` (raw -> done -> over -> burnt);
// a pot with enough liquid cannot burn until the liquid boils away. Distilling splits
// by volatility (material property `volatility`, effect volatility in mixtures.json):
// what boils at the current heat goes to the condensate, a new mixture.
//
// Everything is a pure function of its inputs (no rolls): the same pot gives the same
// broth. This module does not touch the step resolver (craft.hpp, F1 owns it); the
// bridge is mixtureToItem(), which gives an ordinary craft::Item (liquid or lump, p,
// effects, tags, form) that the rest of the sim (eating, drinking, taste, trade) reads.
// The vessel's look and the windows (cauldron, mortar, still) come with F3/F4.

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "sim/craft/craft.hpp"
#include "sim/craft/craft_expr.hpp"

namespace lr::sim {
struct Content;
}

namespace lr::sim::craft {

// One thing done to an ingredient (or to the whole pot): the op id of parts.json
// mixture_ops, its parameter value and the heat at which it ran.
struct MixStep {
    std::string op;
    double value = 0.0;
    double heat = 0.0;
};

struct Ingredient {
    std::string material;
    double mass = 1.0;                        // in craft mass units
    std::map<std::string, double> p;          // material properties now (moisture, sugar, toxic, ...)
    std::map<std::string, double> effects;    // effect -> strength k in this piece
    std::set<std::string> tags;
    double fineness = 0.0;                    // 0 whole .. 1 powder (cut, grind)
    double cook = 0.0;                        // 0 raw .. 1 burnt (heat integral)
    double soaked = 0.0;                      // 0..1 how much of its soluble stuff has gone out
    double fermented = 0.0, dried = 0.0;
    bool calcined = false;
    std::vector<MixStep> history;
    bool liquid() const { return tags.count("liquid") > 0; }
};

struct Mixture {
    std::vector<Ingredient> parts;
    std::map<std::string, double> dissolved;  // effect -> amount (k * mass) gone into the liquid
    std::map<std::string, double> steeped;    // material -> mass that has given itself to the liquid
                                              // (a strained tea still "has" its herb, a dye its plant)
    double temp = 0.0;                        // 0 cold .. 1 at the heat it was last held at
    std::vector<MixStep> log;                 // what was done to the whole, in order
    double mass() const;
    double liquidMass() const;
};

struct MixArchetype {
    std::string id;
    std::string category;   // food | drink | potion | medicine | dye | scent | ...
    std::string form;       // forms.json id it stands for (optional)
    std::string item;       // items.json id the made thing counts as
    Expr when;
    std::vector<std::string> tags; // added to the made thing
};

struct MixRules {
    std::map<std::string, double> cfg;
    std::map<std::string, double> cookByTag;      // tag -> cook rate per hour at full heat
    std::vector<std::pair<std::string, double>> stages; // id -> upper bound of cook, ascending
    std::map<std::string, double> effVolatility;  // effect -> volatility 0..1 ("aspect." prefix allowed)
    std::map<std::string, std::vector<std::string>> effSoluble; // effect -> solvents it goes into
    std::map<std::string, std::vector<std::string>> solvents;   // solvent -> tags of the liquids that are it
    std::vector<std::string> tasteAxes;           // effect ids read as taste (sweet, salty, ...)
    std::vector<std::string> medicinal;           // effect ids named in the name ("от боли")
    std::vector<MixArchetype> archetypes;         // first match wins
    std::string fallback = "slop";
    std::string fermentTo = "alcohol";        // material sugar turns into
    std::vector<std::string> errors;

    double c(const std::string& k, double dflt) const;
    const MixArchetype* archetype(const std::string& id) const;
    double volatilityOf(const std::string& effect) const;
};

struct MixName {          // loc keys; the client composes "{taste} {form} {eff}"
    std::string form;     // mixture.form.<archetype>.name
    std::string taste;    // mixture.taste.<axis> or ""
    std::string effect;   // mixture.eff.<effect> or ""
};

struct MixProfile {
    double mass = 0.0;
    double liquid = 0.0;                     // share of liquid mass
    std::string texture;                     // liquid | thick | solid
    double nutrition = 0.0, toxic = 0.0;
    double potency = 0.0;                    // strongest aspect
    double stability = 1.0;                  // 1 - opposed aspects fighting
    double temp = 0.0;
    double cook = 0.0;                       // mass-weighted over what cooks
    std::string stage = "raw";               // raw | done | over | burnt
    double alcohol = 0.0;                    // share of alcohol-tagged mass
    std::map<std::string, double> taste;     // axis -> 0..1 (as the tongue reads it)
    std::map<std::string, double> effects;   // effect -> concentration 0..1 (a dose)
    std::map<std::string, double> aspects;   // aspect.<id>[.minus|.shift] -> concentration
    std::map<std::string, double> share;     // material id and tag -> share of mass
    std::set<std::string> tags;
    std::string archetype;                   // MixArchetype id, or the fallback
    MixName name;
};

// The rules of content/ai/craft/mixtures.json for this content (cached; hot reload by data key).
const MixRules* mixRules(const Content& c);
MixRules loadMixRules(const std::string& path);

// A fresh ingredient: a raw material, or a made thing put in the pot.
Ingredient ingredientOf(const CraftData& d, const std::string& material, double mass);
Ingredient ingredientOf(const CraftData& d, const Item& it, double mass);

Mixture& add(Mixture& m, Ingredient in);
// cut (cap cfg cut_max) or grind (to 1) the i-th ingredient to `fineness`.
void cut(const MixRules& r, Mixture& m, size_t i, double fineness);
void grind(const MixRules& r, Mixture& m, size_t i, double fineness);
// Hold at heat 0..1 for `hours`: cook, boil off liquid and aromas, extract into a hot solvent.
void heat(const CraftData& d, const MixRules& r, Mixture& m, double level, double hours);
// Let the solids give their soluble effects to the solvent (soak cold, infuse hot).
void soak(const MixRules& r, Mixture& m, double hours, double level = 0.0);
// Pour another mixture in (a share of it); order is kept in the log.
void combine(Mixture& m, const Mixture& other, double share = 1.0);
// Sugar -> alcohol in a wet pot over `hours`.
void ferment(const CraftData& d, const MixRules& r, Mixture& m, double hours);
void dry(const MixRules& r, Mixture& m, double hours);
void calcine(const CraftData& d, const MixRules& r, Mixture& m, double hours);
// Pour the liquid off: returns the liquor (liquids + what is dissolved), `m` keeps the solids.
Mixture strain(Mixture& m);
// Distil at heat 0..1 taking `fraction` of what boils: returns the condensate, `m` keeps the rest.
Mixture distill(const CraftData& d, const MixRules& r, Mixture& m, double level, double fraction);
// Cool towards cold over `hours`.
void rest(const MixRules& r, Mixture& m, double hours);

std::string cookStage(const MixRules& r, double cook);
MixProfile profileOf(const CraftData& d, const MixRules& r, const Mixture& m);
// The made thing (an ordinary craft::Item): what eating, drinking, taste and trade read.
Item mixtureToItem(const CraftData& d, const MixRules& r, const Mixture& m);

} // namespace lr::sim::craft
