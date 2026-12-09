#pragma once
// LR-281 (F5 of epic LR-275): recipes as assembly templates in the life-sim.
//
// The bench: a person builds a thing from parts by hand (parts_begin -> parts_step ...
// -> parts_finish); every finished build teaches the personal book a template
// (sim/craft/part_recipe.hpp) by fragments. Fast craft (parts_fast) repeats a template
// with whatever fits its slots: the player's opens after recipe_book.hand_repeats hand
// builds, the sim's people by mastery. The sim's people also know the abstract starter
// templates of their trade (part_recipes.json npc.skill_patterns, mastery = skill).
//
// The AI: generated acts craftp:<part form> (GOAP: has:<item>+1 for archetypes that are
// an inventory item; pre part_recipe:<form>) and parts_fn:<fn> (a goal by function: the
// best template whose last thing had that function, "need block"). Orders (orders.cpp)
// find craftp:<form> as the producer of the item. Factors part_recipe:<form|fn> and
// part_fn:<fn> (factors.cpp) let goals and HTN methods read it.
//
// Refs: "inv:<item>" (one unit of a material item), "made:<n>" (an old made thing),
// "thing:<n>" (a thing made from parts, whole: bind/attach as a part).

#include <string>
#include <vector>

#include "sim/craft/part_recipe.hpp"
#include "sim/world.hpp"

namespace lr::sim {

struct PartsOutcome {
    bool started = false;
    std::string reason, reasonArg;  // craft.parts.reason.<code> / craft.parts.recipe.stop.<code>
    craft::OpResult step;           // a hand step
    craft::RecipeRun run;           // fast craft
    int thing = -1;                 // index into c.craft.things of the result
    std::string item;               // inventory item counted for it, if any
    std::string recipe;             // recipe learnt or improved
    int made = 0;                   // fast craft: how many came out
    int time = 0;
};

// What the person has to build with: material items, old made things, own things.
std::vector<craft::PoolPiece> partPool(const World& w, const Character& c);

// The bench (the player and F4's window; NPCs use fast craft).
PartsOutcome partsBegin(World& w, Character& c, const Json& piece, const std::string& role = "");
PartsOutcome partsStep(World& w, Character& c, const Json& op);
PartsOutcome partsFinish(World& w, Character& c);
void partsCancel(Character& c);

// Fast craft of a recipe from the book (or a starter template of the person's trade).
PartsOutcome partsFast(World& w, Character& c, const std::string& recipeId, int count = 1);
craft::RecipePlan partsPlan(const World& w, const Character& c, const std::string& recipeId);

// The person's templates: the book, and for the sim's people the starters of their
// trade that the book does not hold yet (by value).
std::vector<craft::PartRecipe> knownPartRecipes(const World& w, const Character& c);
// The best fast-craftable template making the part form (byFn = false) or a thing with
// the function (byFn = true) whose slots the pool fills now; "" when none.
std::string partRecipeFor(const World& w, const Character& c, const std::string& key, bool byFn);
// Best value of the function among the things the person carries.
double partFnHave(const World& w, const Character& c, const std::string& fn);

// Mixtures: a pot made by hand teaches a pot recipe; fast craft replays it.
craft::MixRecipe* learnPotRecipe(World& w, Character& c, const craft::MixWork& work, const std::string& archetype,
                                 bool byHand);
PartsOutcome potFast(World& w, Character& c, const std::string& recipeId);

// Generated AI acts (Content::load, beside the design acts; dir = content/ai, before ct.dir is set).
std::vector<InteractionDef> partInteractions(const Content& ct, const std::string& dir);
// The act hook for craft = "parts:<form>" | "parts_fn:<fn>" | "parts_recipe" (params.recipe).
void partsAct(World& w, Character& c, const std::string& kind, const Json& params);

// Commands: parts_begin {id, piece, role}, parts_step {id, op}, parts_finish {id},
// parts_cancel {id}, parts_fast {id, recipe, count}, parts_rename {id, recipe, name},
// pot_fast {id, recipe}.
void installPartCrafting(World& w);

} // namespace lr::sim
