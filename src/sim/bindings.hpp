#pragma once
// Bindings (content/ai/bindings.json): the content ids the code itself has to name.
//
// A mechanic in code needs a handle on some content: "the money", "the need hunger stands
// for", "the moodlet a new parent gets". Instead of a string literal in the code, the code
// reads a role here, and the data says which id plays it. Renaming the coin or making a
// people that pays in cattle is then a JSON edit. Every bound id is checked at load
// (validateBindings): a role must point at a thing the content defines.
//
// The defaults below are the ids the base content uses, so content built in tests without
// a bindings file behaves as before.
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::sim {

struct Content;
struct ValidationReport;

struct StartKit {
    std::vector<std::string> adult;                          // each adult of a starting household
    std::map<std::string, std::vector<std::string>> byKnowledge; // knowledge -> items its holder gets
    std::vector<std::string> household;                       // into the household store, one each
};

struct Bindings {
    // items
    std::string currency = "coin";
    std::string stapleGrain = "grain";
    std::string firewood = "firewood";
    // a starting household's stores from last year's fishing, hunting and gathering
    std::string provisionFish = "smoked_fish", provisionMeat = "dried_meat", provisionBerries = "dried_berries";
    // needs
    std::string hunger = "hunger";
    std::string thirst = "thirst";
    // item tags
    std::string foodTag = "food";
    std::string drinkTag = "drink";
    // moodlets of life events
    std::string pregnant = "pregnant";
    std::string inLove = "in_love";
    std::string newParent = "new_parent";
    std::string grieving = "grieving";
    std::string alarmed = "alarmed";
    std::string rejected = "rejected"; // a courtship turned down
    // traits
    std::string undead = "undead";
    // what a household starts with (worldgen's "kept from last year")
    StartKit startKit = {{"stone_blade"}, {{"hunting", {"spear"}}, {"fishing", {"fishing_line"}}}, {"digging_stick"}};
    // numbers the code used to carry
    double drinkRelief = 0.35; // thirst a drink takes away

    std::vector<std::string> errors; // parse problems (reported by validateBindings)
    bool fromFile = false;           // read from a bindings.json (only then are the ids checked)
};

// Reads bindings.json over the defaults; unknown kinds/roles are errors (a typo must not
// silently fall back to a default).
Bindings parseBindings(const nlohmann::json& j);
// Every bound id exists in the content (when the content has a bindings.json: a
// cut-down content without one, like a test set, keeps the defaults unchecked).
void validateBindings(const Content& c, ValidationReport& r);
// role name -> id, for reports and the source lint test ("item.currency" -> "coin").
std::vector<std::pair<std::string, std::string>> boundIds(const Bindings& b);

} // namespace lr::sim
