#pragma once
// What a person carries of crafting (gdd crafting design v0.2 §7, §17): the
// made things with their history and numbers, the personal recipe book, how
// well each material is known, the last breakthrough. Saved with the character.

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/craft/craft_chain.hpp"
#include "sim/craft/part_recipe.hpp"

namespace lr::sim::craft {

// LR-283: the provenance of an inventory unit (whose carcass, whose tusk): a trophy's story.
struct Lot {
    std::string origin;                       // the creature (or source) kind
    std::map<std::string, std::string> story; // kind, piece, by, at, culture
};

struct CraftState {
    std::vector<Item> items;                 // made things (instances); inventory counts them by form item
    RecipeBook book;
    std::map<std::string, double> knowsMaterial;
    std::int64_t lastBreakthrough = -1;      // tick
    std::map<std::string, int> tried;        // novelty: how often a chain signature was tried
    // the last outcome for the interface (not saved): outcome / stop code, what came out
    std::string lastOutcome, lastArg;
    int lastMade = -1;
    bool lastBreakthrough_ = false;
    std::string lastRecipe;                  // recipe learnt or improved by it
    int lastSeq = 0;                         // counts outcomes: the interface shows each once
    // LR-281: things made from parts, their recipes (assembly templates), pot recipes, the bench
    std::vector<Assembly> things;            // made from parts; inventory counts them by form item
    PartBook parts;
    MixBook mixes;
    PartWork work;                           // the build on the bench (not saved: a half-made thing falls apart)
    std::vector<std::string> workRefs;       // what the build has taken so far (refs, consumed at finish)
    std::map<std::string, std::vector<Lot>> lots; // LR-283: inventory item -> its units' stories, oldest first
    bool empty() const {
        return items.empty() && book.recipes.empty() && knowsMaterial.empty() && things.empty() &&
               parts.recipes.empty() && mixes.recipes.empty() && lots.empty();
    }
};

void to_json(Json& j, const ItemFlaw& f);
void from_json(const Json& j, ItemFlaw& f);
void to_json(Json& j, const StepRec& s);
void from_json(const Json& j, StepRec& s);
void to_json(Json& j, const Item& it);
void from_json(const Json& j, Item& it);
void to_json(Json& j, const Recipe& r);
void from_json(const Json& j, Recipe& r);
void to_json(Json& j, const CraftState& s);
void from_json(const Json& j, CraftState& s);

} // namespace lr::sim::craft
