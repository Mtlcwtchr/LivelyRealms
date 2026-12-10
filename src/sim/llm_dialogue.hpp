#pragma once
// LR-298: an optional language model that voices the talk (doc/design/LLM_DIALOGUE.md).
//
// The sim still decides WHAT happens in a talk: the rules choose the act, the meaning (Prop),
// the tone; the line is kept in the trace as meaning ("say.line"), never as words. With the
// player's toggle on, a model only re-words that line in the speaker's own voice (the template
// text is its draft) and, beside the line, proposes a few structured intents: what the speaker
// now wants to do (a catalog interaction queued for Utility, the same queue the other systems
// use), how the talk moved their feelings (a small capped nudge of a relation axis), what they
// keep in memory (a promise, a grudge). Every intent is checked against a whitelist in
// content/ai/llm_dialogue.json before it touches the world; an unknown or malformed one is
// dropped. No storyteller: the model never writes events, it only speaks and wishes.
//
// This module is pure (stdlib + nlohmann/json): it builds the HTTP request of a provider and
// parses its answer, but sends nothing. The game's worker thread runs the transport
// (tools/game_2d/llm_net.*), the tests run a mock. Off (the default) nothing here is called
// and the world is byte for byte the same.
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Content;
struct Character;

namespace llm {

// --- providers -------------------------------------------------------------------------------
// local:     the bundled llama.cpp server (llama-server, OpenAI-compatible) on 127.0.0.1
// openai:    any OpenAI-compatible chat completions endpoint (OpenAI, OpenRouter, LM Studio, vLLM...)
// anthropic: the Anthropic Messages API
struct ProviderConfig {
    std::string kind = "local";
    std::string baseUrl;              // "http://127.0.0.1:8777", "https://api.openai.com"
    std::string model;
    std::string apiKey;               // never in content/: the player's settings or LR_LLM_API_KEY
    int timeoutMs = 8000;
    int maxTokens = 220;
    double temperature = 0.8;         // < 0 (null in the data): not sent
    Json extraBody = Json::object();  // merged into the request body (chat_template_kwargs, top_p...)
    // "" when the config can be used, else why not (no_url, no_model, no_key, bad_kind)
    std::string problem() const;
};

struct Message {
    std::string role;   // system | user | assistant
    std::string content;
};

struct HttpRequest {
    std::string method = "POST";
    std::string url;    // full URL
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

struct HttpResponse {
    int code = 0;       // 0: no connection
    std::string body;
    std::string error;  // transport's own words when code == 0
};

// The request of one chat turn for the provider. `jsonOut` asks for a JSON object answer
// (response_format for OpenAI-compatible; Anthropic: the prompt alone, no prefill).
HttpRequest buildRequest(const ProviderConfig& cfg, const std::vector<Message>& msgs, bool jsonOut = true);

// The model's text out of the provider's answer; false + `err` (http_<code>, no_connection,
// bad_json, empty, refused) otherwise. Anthropic's prefill "{" is put back.
bool parseResponse(const ProviderConfig& cfg, const HttpResponse& r, std::string& text, std::string& err);

// The URL split for a plain socket client: scheme, host, port, path. False when it is no URL.
struct Url {
    std::string scheme, host, path;
    int port = 0;
};
bool splitUrl(const std::string& url, Url& out);

// --- rules (content/ai/llm_dialogue.json) ----------------------------------------------------
struct IntentRule {
    std::string id;                         // want | feel | remember | end
    std::set<std::string> acts;             // want: the interactions a model may queue
    std::set<std::string> axes;             // feel: the relation axes it may move
    std::set<std::string> kinds;            // remember: the memory kinds (llm.<kind>)
};

struct Rules {
    std::map<std::string, ProviderConfig> providers;   // defaults per kind (no keys)
    Json localServer = Json::object();                 // providers.local.server: the bundled llama-server
    std::vector<std::string> system;                   // the system prompt's lines ({lang} {speaker} ...)
    std::vector<std::string> systemFree;               // the same for the player's free speech
    std::map<std::string, std::string> langNames;      // ru -> "русский"
    std::vector<IntentRule> intents;
    int memories = 6;          // memory entries given to the model
    int lines = 8;             // last lines of the talk given to it
    int maxLineChars = 260;    // longer lines are cut at a sentence end
    int intentsPerTurn = 2;
    double relCap = 0.06;      // the largest move of one axis by one turn
    double relCapTalk = 0.15;  // ... and by one talk (speaker -> listener, per day)
    double queuePriority = 0.62;
    int queueTtlHours = 24;
    double memoryWeight = 0.4; // salience of a remembered llm.<kind>
    int pendingMax = 6;        // jobs waiting at most (older ones are dropped)
    // LR-329: what the player's own words may do beyond the talk wheel (free_speech.extra_acts):
    // interactions offered to the model with the same checks as a button (actsJson's "can")
    std::vector<std::string> freeActs;
    const IntentRule* intent(const std::string& id) const;
    static Rules fromJson(const Json& j);
};

// The rules of the content's folder (cached per data generation, hot reload).
const Rules& rules(const Content& c);

// --- one turn ------------------------------------------------------------------------------
struct Intent {
    std::string kind;       // want | feel | remember | end
    std::string act;        // want: interaction id
    std::string target;     // want: listener | self ; feel/remember: always the listener
    std::string axis;       // feel
    double delta = 0.0;     // feel: -1..1 (scaled by relCap); remember: valence -1..1
    std::string memKind;    // remember
    std::string note;       // remember: a short phrase (kept for the model's next turns, never shown as a fact)
    Json toJson() const;
};

struct Turn {
    std::string line;                // what is said (may be empty: keep the template)
    std::vector<Intent> intents;
    // the player's free speech: what of the offered options it means
    std::string pickTopic;           // index of the topic as text ("" = none)
    std::string pickAct, pickTone;
    std::string pickOffer;   // LR-329: an offer of the talk (a deal, an order, hire, apprenticeship), by its index
    bool pickNone = false;   // LR-316: the words carry none of the options (the listener answers them)
};

// The model's answer as a Turn: the JSON object in the text (code fences, <think> blocks and
// talk around it are ignored); a plain text answer becomes the line. False only when empty.
bool parseTurn(const std::string& text, Turn& out);

// Drops what the rules do not allow (unknown kind, act, axis, memory kind; too many) and clamps
// numbers. `why` lists what was dropped (for the trace and the tests).
std::vector<Intent> validate(const Rules& R, const Content& C, const std::vector<Intent>& in,
                             std::vector<std::string>* why = nullptr);

// Puts accepted intents into the world: want -> QueuedTask (source "llm", through Utility),
// feel -> the relation axis (capped per turn and per talk-day), remember -> MemoryEntry
// "llm.<kind>" about the listener; each leaves a trace "llm.intent". end -> returns true.
bool applyIntents(World& w, Character& speaker, Character& listener, const Rules& R,
                  const std::vector<Intent>& intents);

// The line as said: trimmed, quotes and the speaker's "Name:" stripped, cut to maxChars.
std::string cleanLine(const std::string& s, int maxChars);

// --- the broker: jobs between the sim thread and the network worker --------------------------
struct Job {
    std::uint64_t id = 0;
    std::string kind = "line";       // line: voice an NPC's line; free: the player's own words
    std::string key;                 // the line's key in the cache (lineKey)
    EntityId speaker = kNone, listener = kNone;
    Tick tick = 0;
    HttpRequest req;
    ProviderConfig cfg;              // to parse the answer
    Json meta = Json::object();      // free: the options offered; line: the draft
};

struct Done {
    Job job;
    HttpResponse resp;
};

// The key of a "say.line" trace entry: tick, speaker, listener, loc key.
std::string lineKey(Tick tick, EntityId speaker, EntityId listener, const std::string& key);

class Broker {
public:
    // on/off and the provider; turning it off forgets the pending jobs (the cache stays)
    void configure(bool enabled, const ProviderConfig& cfg);
    bool enabled() const;
    ProviderConfig config() const;

    // the sim side ------------------------------------------------------------------------
    // A job unless one with the same key was asked already. Returns its id (0 = not queued).
    std::uint64_t submit(Job j, int pendingMax = 6);
    // What came back since the last call (the sim applies it on its own thread).
    std::vector<Done> takeDone();
    // The voiced text of a line: nullopt while not asked or waiting; "" when it failed.
    std::optional<std::string> line(const std::string& key) const;
    void setLine(const std::string& key, const std::string& text);
    bool asked(const std::string& key) const;
    // the free speech of a talk: the last state ({status: wait|ok|fail, text, pick...})
    void setFree(EntityId speaker, EntityId listener, Json state);
    Json free(EntityId speaker, EntityId listener) const;

    // the worker side ---------------------------------------------------------------------
    // The oldest pending job; false when none.
    bool next(Job& out);
    void finish(const Job& j, const HttpResponse& r);

    // {enabled, provider, model, pending, done, ok, fail, last_error}
    Json status() const;
    void clear();

private:
    mutable std::mutex mu_;
    bool enabled_ = false;
    ProviderConfig cfg_;
    std::uint64_t nextId_ = 1;
    std::deque<Job> pending_;
    std::vector<Done> done_;
    std::map<std::string, std::string> lines_;   // key -> text ("" = failed)
    std::set<std::string> asked_;
    std::map<std::pair<EntityId, EntityId>, Json> free_;
    int ok_ = 0, fail_ = 0;
    std::string lastError_;
};

// The game's broker (one per process).
Broker& broker();

// One blocking round of the worker with any transport (the tests' mock, the game's sockets):
// takes jobs until none is left. Returns how many ran.
using Transport = std::function<HttpResponse(const HttpRequest&, int timeoutMs)>;
int pump(Broker& b, const Transport& t);

} // namespace llm
} // namespace lr::sim
