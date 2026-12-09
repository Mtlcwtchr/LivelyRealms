#pragma once
// LR-281 (F5 of epic LR-275, design doc LR-271 §10): recipes of things made from parts.
//
// A recipe is an assembly template, not a list of materials: slots with a role, part
// kinds, any-of material tags, size ranges and counts, each fixed by one operation onto
// an earlier slot (the same shape as parts.json assembly_patterns, which are the abstract
// starters). Repeating it fills the slots with whatever fits, so "the same shield" comes
// out of other wood and another hide. Mixtures (dishes, potions) get the same treatment:
// ingredient slots by tags and the ordered operations of the pot.
//
// The book is personal and opens by fragments (crafting design §17): the first success
// keeps the last step and about a third of the others, each further success one more,
// all at mastery. Fast craft needs the whole record: the player's opens after
// recipe_book.hand_repeats builds by hand (user decision), the sim's people by mastery.
// The sim's people also get the starter templates by skill (part_recipes.json npc).
//
// Pure functions of their inputs and (seed, actor, tick): no World here (craft_parts_sim).

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "sim/craft/assembly.hpp"
#include "sim/craft/mixture.hpp"

namespace lr::sim {
struct Content;
}

namespace lr::sim::craft {

// ---- config: content/ai/craft/part_recipes.json --------------------------------------

struct PartRecipeCfg {
    double sizeTolerance = 0.35;          // learnt size ranges: value * (1 -+ tol)
    bool shapeFromRaw = true;             // a slot may take a piece of another kind and shape it
    int shapeTime = 20;                   // minutes per shaped piece
    double shapeQ = 0.85;                 // quality multiplier of a shaped piece
    std::map<std::string, std::vector<std::string>> kindTags; // part kind -> tags it can be shaped from
    std::map<std::string, int> shapeYield;  // part kind -> pieces one raw piece gives (default 1)
    std::set<std::string> vocab;          // material tags a learnt slot keeps (plus every filter tag of parts.json)
    double unknownStepDiff = 0.15;        // hand-run fragmentary record: a guessed step is harder
    int maxRecipes = 40;                  // per person
    // the sim's people: starter templates by skill
    std::map<std::string, std::vector<std::string>> skillPatterns; // skill -> assembly pattern ids
    double skillMin = 0.3;
    double npcCostExtra = 6.0;            // GOAP cost on top of the time: the authored designs stay cheaper
    std::vector<std::string> fnGoals;     // functions the sim offers as acts (parts_fn:<fn>)
    double fnMin = 0.3;
    std::vector<std::string> errors;
};
PartRecipeCfg loadPartRecipeCfg(const std::string& path);
// The config of this content (cached by data key; nullptr when the file is absent).
const PartRecipeCfg* partRecipeCfg(const Content& c);

// ---- the recipe ---------------------------------------------------------------------

struct RecipeSlot {
    std::string id, role, op;            // op "" for the root
    std::vector<std::string> kinds;      // any of; the first is the one to shape into
    std::vector<std::string> tags;       // any of (empty = any material the kind takes)
    std::map<std::string, Constraint> metric; // pattern slots: metric of the piece alone
    std::map<std::string, std::pair<double, double>> size; // learnt slots: m
    std::string on;                      // slot id it is fixed to ("" = root)
    std::vector<std::string> surfaces;   // surfaces of that slot's part
    std::string point, pattern;          // attach point; attach pattern
    int countLo = 1, countHi = 1, count = 1; // count = what it was made with
    bool optional = false;
    std::vector<std::string> binderTags; // bind/attach: what held it (any of)
    std::string zone;                    // shells: body zone
    double coverage = -1.0;              // plate: wanted coverage
    // F1b treatments of this slot's part once it is in place (sharpen, harden, cure...):
    // reshape/condition/convert transforms with their surfaces and params, in order
    struct Treat {
        std::string op;
        std::vector<std::string> surfaces;
        std::map<std::string, double> params;
    };
    std::vector<Treat> treats;
    bool known = false;                  // fragment: the owner remembers this step
};

struct PartRecipe {
    std::string id;           // pr_<hash of the structure: roles, kinds, fixings; not materials>
    std::string pattern;      // assembly_patterns id it fits ("" = its own)
    std::string form;         // what it made last time (part_forms / part_improvised id)
    std::string nameUser;
    std::vector<RecipeSlot> slots; // slots[0] is the root
    double mastery = 0.0;
    int successes = 0, byHand = 0;
    double bestQ = 0.0;
    std::vector<double> qLog;      // the last qualities made (at most 16)
    std::map<std::string, double> fn; // functions of the last thing made (goal by function)
    std::vector<std::string> notes, tags;

    bool master(const CraftConfig& c) const { return mastery >= c.masterThreshold && successes >= c.masterSuccesses; }
    // fast craft: the player's opens by hand only (LR-191), the sim's by mastery
    bool canFast(const CraftConfig& c, bool player) const;
    int knownCount() const;
    bool allKnown() const { return knownCount() == static_cast<int>(slots.size()); }
};

struct PartBook {
    std::vector<PartRecipe> recipes;
    PartRecipe* find(const std::string& id);
    const PartRecipe* find(const std::string& id) const;
};

// A hand build: the base piece and every operation, in order (what F4's bench records).
struct PartWork {
    Piece base;
    std::string baseRole = "body";
    std::vector<OpInput> steps;
    Assembly a;
    bool empty() const { return a.empty(); }
};
PartWork beginWork(const CraftData& d, const Piece& base, const std::string& role = "");
// Append a step that ran (its result is the new assembly).
void recordStep(PartWork& w, const OpInput& in, const Assembly& after);

// The template of a hand build: each piece becomes a slot (kind, role, any-of tags kept
// from the vocabulary, size range), each operation the slot's fixing.
PartRecipe generalize(const CraftData& d, const PartRecipeCfg& cfg, const PartWork& w);
std::string structureId(const std::vector<RecipeSlot>& slots);
// The assembly_patterns id whose required slots the recipe covers ("" = none).
std::string matchPattern(const CraftData& d, const PartRecipe& r);
// A starter recipe from an abstract assembly pattern (the sim's people, teaching).
PartRecipe recipeFromPattern(const CraftData& d, const AssemblyPatternDef& p, double mastery, bool allKnown);

// A template slot that takes several kinds (head: lump | spike | plate) makes different things
// from raw stuff: a variant fixes the kind of each such slot ("s2=spike"). The variants of a
// recipe, "" first (as it is), at most `cap`; a recipe id may carry one after '#'.
std::vector<std::string> kindVariants(const PartRecipe& r, int cap = 8);
PartRecipe withVariant(const PartRecipe& r, const std::string& variant);

// After a success: a new fragmentary record or one more fragment and mastery for the
// same structure. Returns the record (nullptr when the book is full).
PartRecipe* learnPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, PartBook& book, const PartWork& w,
                            std::uint64_t seed, std::uint64_t actor, bool byHand);
// A copy for a pupil: mastery <= teacher's skill share, fragments by the pupil's level.
PartRecipe teachPartRecipe(const CraftData& d, const PartRecipe& r, double teacherSkill, double pupilSkill,
                           std::uint64_t seed, std::uint64_t pupil);

// ---- filling the slots ---------------------------------------------------------------

struct PoolPiece {
    Piece piece;
    std::string ref;   // where it came from (inv:<item>, made:<n>, thing:<n>), for the caller
    bool used = false;
};

struct SlotFill {
    int slot = -1;
    std::vector<int> pool;   // pool indices used (count pieces may take several)
    Piece piece;             // what goes in (shaped when shaped)
    bool shaped = false;
    int binder = -1;         // pool index of the binder, -1 none
};

struct RecipeFill {
    bool ok = true;
    std::vector<SlotFill> fills;          // in slot order; optional slots left out when nothing fits
    std::vector<std::string> missing;     // slot ids that nothing fits
    int shapeTime = 0;
};
// Does a piece fit a slot as it is (kind, tags, size, metric)?
bool pieceFits(const CraftData& d, const RecipeSlot& s, const Piece& p);
// Could the piece be shaped into the slot (material tags only)?
bool pieceShapeable(const CraftData& d, const PartRecipeCfg& cfg, const RecipeSlot& s, const Piece& p);
RecipeFill fillRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                      const std::vector<PoolPiece>& pool);

// ---- running ------------------------------------------------------------------------

struct RecipeRun {
    bool done = false;
    std::string stop;        // missing | not_master | cannot_start | ruined | too_many
    std::string stopArg;
    int stopSlot = -1;
    Assembly out;
    std::vector<OpResult> results;
    RecipeFill fill;
    int time = 0;
    std::map<std::string, double> skillXp;
};
// Build it from the pool (pieces taken are marked used): root piece, then each slot's
// operation rolled like a hand step. `fragmentary` lets a hand run guess unknown steps.
RecipeRun runPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                        std::vector<PoolPiece>& pool, const Actor& actor, const Workplace& wp, std::uint64_t seed,
                        std::uint64_t tick);

struct RecipePlan {
    bool ok = false;
    std::string stop, stopArg;
    std::vector<std::string> missing;
    int time = 0;
    double expectedQ = 0.0;
    std::string likelyForm;
    std::map<std::string, double> fn; // functions of the thing it would make
};
// The same without rolls (preview, the AI's check): fill, then the deterministic steps.
RecipePlan planPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                          const std::vector<PoolPiece>& pool, const Actor& actor, const Workplace& wp);

// ---- mixtures -----------------------------------------------------------------------

struct MixSlot {
    std::string id;
    std::vector<std::string> tags;   // any of
    std::string material;            // what it was last time (a hint, not a requirement)
    double mass = 1.0;
    bool known = false;
};
struct MixRecipeStep {
    std::string op;     // cut grind heat soak infuse ferment dry calcine rest strain distill combine_*
    int slot = -1;      // ingredient slot (cut/grind), -1 = the whole pot
    double value = 0.0, heat = 0.0;
    bool known = false;
};
struct MixRecipe {
    std::string id;          // mr_<hash>
    std::string archetype;   // what it made last time
    std::vector<MixSlot> slots;
    std::vector<MixRecipeStep> steps;
    double mastery = 0.0;
    int successes = 0, byHand = 0;
    double bestQ = 0.0;
    bool canFast(const CraftConfig& c, bool player) const;
    bool allKnown() const;
};
// A pot's ingredients (material, mass) and the ops done, as the window records them.
struct MixWork {
    std::vector<std::pair<std::string, double>> ingredients;
    std::vector<MixRecipeStep> steps;
};
MixRecipe generalizeMix(const CraftData& d, const PartRecipeCfg& cfg, const MixWork& w, const std::string& archetype);
// Replay with materials picked from `have` (material -> mass available, taken).
struct MixRun {
    bool done = false;
    std::string stop, stopArg;
    Mixture pot, out;        // out = the pot, or the liquor/condensate of the last strain/distill
    std::map<std::string, double> used;
};
MixRun runMixRecipe(const CraftData& d, const MixRules& rules, const MixRecipe& r,
                    std::map<std::string, double>& have);
struct MixBook {
    std::vector<MixRecipe> recipes;
    MixRecipe* find(const std::string& id);
};
MixRecipe* learnMixRecipe(const CraftData& d, const PartRecipeCfg& cfg, MixBook& book, const MixWork& w,
                          const std::string& archetype, std::uint64_t seed, std::uint64_t actor, bool byHand);

// ---- save ---------------------------------------------------------------------------

void to_json(Json& j, const PartRecipe& r);
void from_json(const Json& j, PartRecipe& r);
void to_json(Json& j, const MixRecipe& r);
void from_json(const Json& j, MixRecipe& r);
void to_json(Json& j, const Assembly& a);
void from_json(const Json& j, Assembly& a);

} // namespace lr::sim::craft
