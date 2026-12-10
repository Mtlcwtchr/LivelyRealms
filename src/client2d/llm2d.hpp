#pragma once
// LR-298: the talk window's side of the language model (sim/llm_dialogue.hpp,
// doc/design/LLM_DIALOGUE.md): the player's settings -> the provider, what the model is told
// about the two (who they are, how they feel about each other, what the speaker remembers of
// the listener, the talk so far, the line the rules chose as the draft), the voiced lines put
// into talkJson, the answers applied on the sim's thread, and the player's own words (free
// speech) mapped to one of the options the window offers.
#include <string>
#include <utility>
#include <vector>

#include "client2d/acts2d.hpp"
#include "client2d/talk2d.hpp"
#include "client2d/view2d.hpp"
#include "sim/llm_dialogue.hpp"
#include "sim/world.hpp"

namespace lr::client2d {

// The provider from the player's settings (lr_settings.json):
//   llm_dialogue: bool (off by default), llm_provider: local|openai|anthropic,
//   llm_url, llm_model: override the defaults of content/ai/llm_dialogue.json,
//   llm_key: the API key (also LR_LLM_API_KEY in the environment, which wins when set).
// `enabled` gets the toggle.
sim::llm::ProviderConfig llmConfig(const sim::llm::Rules& R, const sim::Json& settings, bool* enabled = nullptr);

// One line of the talk so far: who said it and the words.
struct TalkLine {
    sim::EntityId who = sim::kNone;
    std::string text;
};

// What the model is told about one turn (no ids of the world beyond the two people's):
// {lang, speaker: {name, sex, age, kind, culture, faith, role, traits, mood, needs},
//  listener: {...}, relation: {axis: v} (speaker -> listener), memories: [{what, days_ago,
//  feeling, heard}], talk: [{who: speaker|listener|<a third one's name>, text}], draft,
//  others_present: [names] (LR-316: the rest of a talk circle hears it all), allowed: {acts, axes, kinds}}
sim::Json llmContext(const sim::World& w, const ViewText& t, const sim::llm::Rules& R, const sim::Character& speaker,
                     const sim::Character& listener, const std::vector<TalkLine>& talk, const std::string& draft,
                     const std::vector<sim::EntityId>& present = {});

// The chat messages of a turn (the system prompt from the rules with {lang} {speaker}
// {listener} filled; the context as the user message).
std::vector<sim::llm::Message> llmMessages(const sim::llm::Rules& R, const std::string& lang, const sim::Json& ctx,
                                           bool freeSpeech = false);

// talkJson's pass over its lines (oldest first; each with "_lk": the line key, "_li": to whom,
// "who", "text"; "_nodraft": an answer the model writes itself): a voiced text replaces the
// draft ("llm": true); the newest NPC line not asked yet is sent (its "llm_wait": true), to its
// own listener (LR-316: in a circle not always the player). Strips the "_" keys.
void llmVoiceLines(sim::World& w, const ViewText& t, sim::llm::Broker& b, sim::EntityId me, sim::Json& lines);

// The answers that came back, applied on the sim's thread: lines cached, intents checked and
// put into the world, free speech performed. Returns how many were applied.
int llmApplyDone(sim::World& w, const ViewText& t, sim::llm::Broker& b);

// LR-316: what the model may make of the player's own words, from a talkJson answer:
// {topics: [{i, label, act}], acts: [{act, name}] (the wheel's that can be done), tones: [id],
//  talk: [{who, text}] (the last lines, the player's own as "player")}.
sim::Json freeOptions(const sim::Json& talk);
// LR-329: freeOptions of the talk now, with the acts of free_speech.extra_acts that can be done
// (the same check as a button); a parametric act is offered as its choices that can.
sim::Json freeOptionsFor(sim::World& w, const ViewText& t, ActCatalog& acts, TalkCatalog& cat, sim::EntityId me,
                         sim::EntityId target);

// The player's own words to `target` (LR-316): said as they are (a "say.line" with "said": the
// talk shows them, never a ready line in their place), and sent with `options` (freeOptions)
// to the model, which only reads what they mean: a topic or an act of the options is done by
// the sim (its ready line of the player's is not shown), none of them is answered by the
// listener in their own words. "" when sent.
std::string llmSayFree(sim::World& w, const ViewText& t, sim::llm::Broker& b, sim::EntityId me, sim::EntityId target,
                       const std::string& words, const sim::Json& options);

} // namespace lr::client2d
