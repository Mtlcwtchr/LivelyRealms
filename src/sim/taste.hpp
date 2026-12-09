#pragma once
// LR-273: personal taste (content/ai/taste/taste.json).
//
// A taste is a set of axes -1..1 (sweet, salty, meaty, strong drink, long weapon, heavy
// armour, showy, one's own vs foreign ...) plus two general traits: novelty (the pull to
// the unfamiliar) and picky (how much taste and quality weigh at all). The data holds only
// abstract templates: the domains of things, the axes and how an axis is read from a
// thing's profile (tags, the effects and properties of its material or of the made thing,
// its fighting data, warmth, worth, quality). No "likes roast lamb" anywhere: that falls
// out of the axes.
//
// A person's taste is put together at run time and is fixed by the world's seed and the
// person, not by the tick:
//   home   - the mean profile of what the person's culture eats and its belt makes and wears
//            (culture food.likes, regions.json belts.<belt>.native and clothes) x home_k
//   traits - taste_bias of the active modifier nodes (content/ai/modifiers.json, LR-269)
//   age    - taste.json age.<stage> (children like sweet, elders warmth)
//   own    - noise per axis from the seed (sigma): what makes two neighbours differ
//
// liking(person, thing) -1..1 is read by trade (worth, gifts, treats), food choice (T2),
// the tavern (T3), worn and wielded gear, buying gear and orders (T4); tastes drift towards
// the admired (fashion, T5) (design doc LR-273).

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct ValidationReport;
struct InteractionDef;
struct HtnMethod;
namespace craft {
struct Item;
}

struct TasteAxis {
    std::string id;
    std::string domain;                   // a domain id, or "*" for every thing
    double weight = 1.0;
    std::map<std::string, double> read;   // feature -> weight
};

struct TasteDomain {
    std::string id;
    std::vector<std::string> tags;        // a thing with any of these tags is in the domain
};

struct TasteRules {
    std::map<std::string, double> cfg;
    std::map<std::string, std::pair<double, double>> norm; // feature -> [lo, hi] -> -1..1
    std::vector<TasteDomain> domains;
    std::vector<TasteAxis> axes;
    std::map<std::string, std::map<std::string, double>> age; // life stage -> axis -> bias
    std::vector<std::string> legacyCategories;
    std::map<std::string, double> eat;    // taste.json eat: choice, boredom, pleasure, habit, aversion
    std::map<std::string, double> tavern; // taste.json tavern: choosing a seller, tips, learning
    std::map<std::string, double> gear;   // taste.json gear: wearing, wielding, buying, orders (T4)
    std::map<std::string, double> fashion; // taste.json fashion: drift towards the admired (T5)
    double f(const std::string& k, double def = 0.0) const {
        auto it = fashion.find(k);
        return it == fashion.end() ? def : it->second;
    }
    double g(const std::string& k, double def = 0.0) const {
        auto it = gear.find(k);
        return it == gear.end() ? def : it->second;
    }
    double tv(const std::string& k, double def = 0.0) const {
        auto it = tavern.find(k);
        return it == tavern.end() ? def : it->second;
    }
    double e(const std::string& k, double def = 0.0) const {
        auto it = eat.find(k);
        return it == eat.end() ? def : it->second;
    } // trade.json categories still shown/used where no axis applies
    // from the world's data (not taste.json): what is home to whom
    std::map<std::string, std::vector<std::string>> beltHome;    // belt -> native things and clothes
    std::map<std::string, std::vector<std::string>> cultureHome; // culture -> food likes
    std::map<std::string, std::vector<std::string>> itemBelts;   // thing -> belts it belongs to
    double c(const std::string& k, double def = 0.0) const {
        auto it = cfg.find(k);
        return it == cfg.end() ? def : it->second;
    }
    const TasteAxis* axis(const std::string& id) const;
};

// nullptr without content/ai/taste/taste.json.
const TasteRules* tasteRules(const Content& c);

// The raw features of a thing (tag:, eff:, p:, w:, a:, warmth, value, quality), normalised
// by taste.json norm; `made` = a made instance (its own effects, properties, quality).
std::map<std::string, double> itemFeatures(const Content& c, const std::string& item, const craft::Item* made = nullptr);
// The domains a thing is in.
std::vector<std::string> itemDomains(const Content& c, const std::string& item);
// The thing's value on each axis that applies to it (its domains and "*"), -1..1.
// The person-relative "native" feature is not in it (liking adds it).
std::map<std::string, double> itemAxes(const Content& c, const std::string& item, const craft::Item* made = nullptr);

struct Taste {
    std::map<std::string, double> axes; // axis -> -1..1
    double novelty = 0.5, picky = 0.5;  // 0..1
};

// The person's taste now (empty for beasts or without taste.json).
Taste tasteFor(const World& w, const Character& c);
// The home profile of a culture: mean axis values over its home things (cached).
std::map<std::string, double> homeTaste(const Content& c, const std::string& culture);
// +1 the thing is of the person's belt or culture, -1 of another belt, 0 nobody's.
double nativeness(const World& w, const Character& c, const std::string& item);
// How much the person likes the thing, -1..1; `has` = false when no axis applies to it
// (the caller falls back to its own categories).
double liking(const World& w, const Character& c, const std::string& item, const craft::Item* made = nullptr,
              bool* has = nullptr);
// The strongest axes of the person's taste, by |value|, at least show_at, at most n.
std::vector<std::pair<std::string, double>> tasteTop(const World& w, const Character& c, int n = 4);

// --- T2: eating ----------------------------------------------------------------------
// The thing an act eats or drinks (an eff has:<item>- next to need:hunger+ or need:thirst+),
// "" when it eats nothing.
std::string eatenItem(const Content& c, const InteractionDef& d);
// The thing an HTN method ends by eating ("" = none).
std::string methodEats(const Content& c, const HtnMethod& m);
// How many of the last eaten things (taste.json eat.bore_window) were this one.
int recentlyEaten(const Character& c, const std::string& item);
// The HTN cost the taste adds to a method that eats something: liked cheaper, disliked,
// eaten too often or turned from dearer; the hungrier, the less taste counts.
double tasteMethodBias(const World& w, const Character& c, const HtnMethod& m);
// Called when an act is done: an eating act gives pleasure or disgust (a moodlet whose
// value follows the liking and the boredom), is remembered, and nudges the taste by habit.
void tasteOnAct(World& w, Character& c, const InteractionDef& d);
// Called when the person falls ill: what they ate in the last eat.aversion_hours is
// turned from (the aversion fades over eat.aversion_days).
void tasteOnIll(World& w, Character& c);
// The strength 0..1 of the person's aversion to the thing now.
double aversionOf(const World& w, const Character& c, const std::string& item);

// --- T3: the tavern and knowing others' taste -----------------------------------------
// The eating itself, wherever it happens (an act, a meal bought, a treat): pleasure,
// moodlets, memory, habit. Returns the pleasure -1..1 (0 when the thing has no taste).
double tasteOnEaten(World& w, Character& c, const std::string& item);
// How the guest rates a seller's food now: the best liked dish it has (less boredom), the
// memory of meals there (taste.json tavern.place_k), a step's worth of distance.
double placeScore(const World& w, const Character& guest, const Character& seller, double distM);
// A meal bought and eaten: pleasure, the place remembered, a tip for a fine one, a cold word
// for a bad one; the seller learns the guest's taste from the face it made. Returns the tip.
int tasteOnMeal(World& w, Character& guest, Character& seller, const std::string& item, int price);
// A treat or a gift eaten / taken: the giver learns from the face.
void tasteOnTreat(World& w, Character& giver, Character& taker, const std::string& item, bool eaten);
// Kin (self, spouse, parents, children, siblings) know each other's taste whole.
bool knowsWholeTaste(const World& w, const Character& viewer, const Character& other);
// Learns the axis of `other`'s taste that `item` speaks of most; returns it ("" = nothing new).
std::string learnTaste(const World& w, Character& viewer, const Character& other, const std::string& item);
// What `viewer` knows of `other`'s taste: the strongest axes, only the known ones.
std::vector<std::pair<std::string, double>> knownTaste(const World& w, const Character& viewer, const Character& other,
                                                       int n = 4);

// --- T4: gear and orders ------------------------------------------------------------------
// The liked one of what is carried for each worn layer goes on, and an NPC takes in hand the
// carried weapon it likes, unless one ranked better by the combat data is worth more than the
// taste (gear.rank_k per place in weapon_items). Called hourly from dressTick for NPCs.
void tasteDress(World& w, Character& c);
// How much better `item` pleases than the best of what `c` has for the same place (the same
// worn layer, or the weapons): liking(item) - liking(best own). Not gear: a very low number.
double gearGain(const World& w, const Character& c, const std::string& item);
// What a client asks of a made thing: its strongest axes on the thing's domains, signed
// ("blade+", "showy-"), at most n, no weaker than gear.wish_at.
std::vector<std::string> tasteWishes(const World& w, const Character& c, const std::string& item, int n = 3);
// The ordered thing handed over: the client weighs it (liking, the wishes the made thing meets),
// warms or cools to the maker, and the maker learns the client's taste from the face.
// Returns the client's liking.
double tasteOnOrder(World& w, Character& client, Character& maker, const std::string& item,
                    const std::vector<std::string>& wishes, const craft::Item* made = nullptr);

// --- T5: fashion ------------------------------------------------------------------------
// Whom `c` looks up to, with weights: the living people of its settlement it knows whose
// respect + affinity x affinity_k reaches fashion.admire_at, weighed by that plus renown.
std::vector<std::pair<EntityId, double>> admiredBy(const World& w, const Character& c);
// The taste `c` is pulled to: the weighted mean of the admired ones' tastes (empty = nobody).
std::map<std::string, double> fashionPull(const World& w, const Character& c);
// Once a day: each adult's taste drifts towards its pull (rate x (0.5 + novelty)), all pulls
// read before any drift moves; the drift stays within fashion.max. Kin count like anyone.
void tasteFashionDaily(World& w);
// What a settlement's admired people like: the mean taste of its people weighed by how many
// look up to them (and renown), the strongest axes first, at most n.
std::vector<std::pair<std::string, double>> settlementFashion(const World& w, EntityId settlement, int n = 4);

// Unknown axes in age/taste_bias, unknown domains, empty reads.
void validateTaste(const Content& c, ValidationReport& r);

} // namespace lr::sim
