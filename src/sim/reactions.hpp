#pragma once
// LR-261: reactions of a listener to a line (design doc LR-257, "Реакции как граф нод").
// A reaction is an influence node (kind "reaction", content/ai/reactions.json, influences.hpp):
//   on_heard: {acts: [...], preds: [...]}    what it reacts to (empty list = any)
//   applies:  [conditions]                   factors of the listener; t.* reads the speaker
//   score:    {base, affinity, enmity, mood, traits: {trait: k}}   how strongly it fits now
//   min_score: threshold (default 0.3)
//   eff:      [effects]                      on the listener, t.* on the speaker
//   answer:   speech act the listener says back (optional), answer_tone
//   cooldown_ticks: per listener, speaker and node (default one day)
//   influences: next nodes - candidates for the speaker's reaction to the answer
// Links give candidates, never a script: the best fitting node above its threshold runs.
// Answers to answers go two deep at most.

#include <optional>
#include <string>

#include "sim/dialogue_gen.hpp"

namespace lr::sim {

class World;
struct Character;

struct ReactionOutcome {
    std::string id;     // the node that ran
    std::string answer; // the act said back, "" = none
    double score = 0.0;
};

// Picks and runs the listener's reaction to `u` (said by `speaker`). nullopt: nothing fits.
std::optional<ReactionOutcome> reactToLine(World& w, Character& listener, Character& speaker, const Utterance& u);

struct Content;
struct ValidationReport;
// Reaction nodes: eff strings parse, a score is a number object, answer is a string, min_score sane.
void validateReactions(const Content& c, ValidationReport& r);

} // namespace lr::sim
