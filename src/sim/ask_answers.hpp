#pragma once
// LR-286: the player's answers to an NPC's ask beyond yes and no (content/ai/ask_answers.json).
// A variant opens to the player's person by its traits, skills and attributes against a
// hidden roll (one per ask, deterministic, never shown); an open one shows its chance.
// Picking it rolls once: a success changes the ask (price, due, pay) or settles it, a
// failure applies on_fail and the asker says no. The player still answers yes or no after.

#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct ValidationReport;

struct AnswerVariant {
    std::string id, label;
    double chance = 0.0;   // of success, 0..1
    std::string result;    // "" = not tried, "ok" | "fail"
};

// The variants open to the player for this ask (from ask_answers.json), in file order.
std::vector<AnswerVariant> answerVariants(const World& w, const Character& player, const Json& ask);

// The player picks a variant on the live ask from `from`. False + why when it cannot
// (not open, tried already, no ask); true otherwise, `won` = the roll succeeded.
bool answerWith(World& w, Character& player, const std::string& variant, bool& won, std::string& why,
                EntityId from = kNone);

// ask_answers.json: formulas compile and name known things, do and kinds are known, labels are keys.
void validateAskAnswers(const Content& c, ValidationReport& r);

} // namespace lr::sim
