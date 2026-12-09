// LR-298: the language model of the talk - providers, the answer's parsing, the intents' check
// and the broker between the sim and the network worker (see llm_dialogue.hpp).
#include "sim/llm_dialogue.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <memory>

#include "sim/ai.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim::llm {

namespace {

std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string noSlash(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool startsWith(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }

// The first balanced {...} in the text (strings and escapes respected), "" when none.
std::string firstObject(const std::string& t) {
    for (size_t start = t.find('{'); start != std::string::npos; start = t.find('{', start + 1)) {
        int depth = 0;
        bool str = false, esc = false;
        for (size_t i = start; i < t.size(); ++i) {
            const char ch = t[i];
            if (str) {
                if (esc) esc = false;
                else if (ch == '\\') esc = true;
                else if (ch == '"') str = false;
                continue;
            }
            if (ch == '"') str = true;
            else if (ch == '{') ++depth;
            else if (ch == '}' && --depth == 0) {
                const std::string cand = t.substr(start, i - start + 1);
                if (Json::accept(cand)) return cand;
                break;
            }
        }
    }
    return {};
}

// A reasoning model's <think>...</think> block dropped.
std::string noThink(std::string t) {
    for (;;) {
        const size_t a = t.find("<think>");
        if (a == std::string::npos) break;
        const size_t b = t.find("</think>", a);
        t.erase(a, b == std::string::npos ? std::string::npos : b + 8 - a);
    }
    return t;
}

std::set<std::string> strSet(const Json& j) {
    std::set<std::string> s;
    if (j.is_array())
        for (const auto& v : j)
            if (v.is_string()) s.insert(v.get<std::string>());
    return s;
}

std::vector<std::string> strLines(const Json& j) {
    std::vector<std::string> v;
    if (j.is_string()) v.push_back(j.get<std::string>());
    else if (j.is_array())
        for (const auto& x : j)
            if (x.is_string()) v.push_back(x.get<std::string>());
    return v;
}

ProviderConfig providerFromJson(const std::string& kind, const Json& j) {
    ProviderConfig p;
    p.kind = kind;
    p.baseUrl = j.value("base_url", std::string());
    p.model = j.value("model", std::string());
    p.timeoutMs = j.value("timeout_ms", p.timeoutMs);
    p.maxTokens = j.value("max_tokens", p.maxTokens);
    // null: not sent (models that take only their own default, as Claude Haiku 5.5)
    if (j.contains("temperature")) p.temperature = j["temperature"].is_number() ? j["temperature"].get<double>() : -1.0;
    if (j.contains("extra_body") && j["extra_body"].is_object()) p.extraBody = j["extra_body"];
    return p;
}

// The size of a UTF-8 prefix of at most n bytes that does not cut a character.
size_t utf8Cut(const std::string& s, size_t n) {
    if (n >= s.size()) return s.size();
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

} // namespace

// --- providers -------------------------------------------------------------------------------

std::string ProviderConfig::problem() const {
    if (kind != "local" && kind != "openai" && kind != "anthropic") return "bad_kind";
    Url u;
    if (baseUrl.empty() || !splitUrl(baseUrl, u)) return "no_url";
    if (model.empty() && kind != "local") return "no_model";   // llama-server answers with its one model
    if (apiKey.empty() && kind != "local") return "no_key";
    return {};
}

bool splitUrl(const std::string& url, Url& out) {
    out = Url{};
    const size_t sep = url.find("://");
    if (sep == std::string::npos) return false;
    out.scheme = url.substr(0, sep);
    std::transform(out.scheme.begin(), out.scheme.end(), out.scheme.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (out.scheme != "http" && out.scheme != "https") return false;
    std::string rest = url.substr(sep + 3);
    const size_t slash = rest.find('/');
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);
    std::string hostPort = slash == std::string::npos ? rest : rest.substr(0, slash);
    if (hostPort.empty() || hostPort.find('@') != std::string::npos) return false;   // no user:pass@
    const size_t colon = hostPort.rfind(':');
    out.port = out.scheme == "https" ? 443 : 80;
    if (colon != std::string::npos && hostPort.find(']') == std::string::npos) {
        try {
            out.port = std::stoi(hostPort.substr(colon + 1));
        } catch (...) {
            return false;
        }
        hostPort.resize(colon);
    }
    out.host = hostPort;
    return !out.host.empty() && out.port > 0 && out.port < 65536;
}

HttpRequest buildRequest(const ProviderConfig& cfg, const std::vector<Message>& msgs, bool jsonOut) {
    HttpRequest r;
    r.headers.push_back({"Content-Type", "application/json"});
    Json body;
    if (cfg.kind == "anthropic") {
        r.url = noSlash(cfg.baseUrl) + "/v1/messages";
        r.headers.push_back({"x-api-key", cfg.apiKey});
        r.headers.push_back({"anthropic-version", "2023-06-01"});
        std::string system;
        Json ms = Json::array();
        for (const auto& m : msgs) {
            if (m.role == "system") system += (system.empty() ? "" : "\n") + m.content;
            else ms.push_back({{"role", m.role}, {"content", m.content}});
        }
        // no "{" prefill: the current models refuse a last assistant turn (400); the prompt asks
        // for the JSON object and parseResponse cuts it out of whatever wraps it
        body = {{"model", cfg.model}, {"max_tokens", cfg.maxTokens}, {"messages", ms}};
        if (cfg.temperature >= 0) body["temperature"] = cfg.temperature;
        if (!system.empty()) body["system"] = system;
    } else {
        // OpenAI-compatible: OpenAI itself, llama-server, LM Studio, vLLM, OpenRouter...
        const std::string base = noSlash(cfg.baseUrl);
        // a base that already ends in /v1 is not doubled
        r.url = base + (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0 ? "" : "/v1") + "/chat/completions";
        if (!cfg.apiKey.empty()) r.headers.push_back({"Authorization", "Bearer " + cfg.apiKey});
        Json ms = Json::array();
        for (const auto& m : msgs) ms.push_back({{"role", m.role}, {"content", m.content}});
        body = {{"messages", ms}, {"max_tokens", cfg.maxTokens}, {"stream", false}};
        if (cfg.temperature >= 0) body["temperature"] = cfg.temperature;
        if (!cfg.model.empty()) body["model"] = cfg.model;
        if (jsonOut) body["response_format"] = {{"type", "json_object"}};
    }
    for (const auto& [k, v] : cfg.extraBody.items()) body[k] = v;
    r.body = body.dump();
    return r;
}

bool parseResponse(const ProviderConfig& cfg, const HttpResponse& r, std::string& text, std::string& err) {
    text.clear();
    err.clear();
    if (r.code == 0) return err = "no_connection", false;
    Json j;
    try {
        j = Json::parse(r.body);
    } catch (...) {
        if (r.code != 200) return err = "http_" + std::to_string(r.code), false;
        return err = "bad_json", false;
    }
    if (r.code != 200) {
        err = "http_" + std::to_string(r.code);
        // both APIs say why in error.message; kept short for the status line
        if (j.contains("error") && j["error"].is_object()) {
            const std::string m = j["error"].value("message", std::string());
            if (!m.empty()) err += ": " + m.substr(0, utf8Cut(m, 160));
        }
        return false;
    }
    if (cfg.kind == "anthropic") {
        if (j.value("stop_reason", std::string()) == "refusal") return err = "refused", false;
        for (const auto& b : j.value("content", Json::array()))
            if (b.value("type", std::string()) == "text") text += b.value("text", std::string());
        // the object alone: a ```json fence or a word before it cut away
        const size_t a = text.find('{'), z = text.rfind('}');
        if (a != std::string::npos && z != std::string::npos && z > a) text = text.substr(a, z - a + 1);
    } else {
        const Json& ch = j.value("choices", Json::array());
        if (ch.is_array() && !ch.empty()) {
            const Json& m = ch[0].value("message", Json::object());
            if (m.contains("content") && m["content"].is_string()) text = m["content"].get<std::string>();
            if (m.contains("refusal") && m["refusal"].is_string() && text.empty()) return err = "refused", false;
        }
    }
    if (trimmed(text).empty()) return err = "empty", false;
    return true;
}

// --- rules -----------------------------------------------------------------------------------

const IntentRule* Rules::intent(const std::string& id) const {
    for (const auto& r : intents)
        if (r.id == id) return &r;
    return nullptr;
}

Rules Rules::fromJson(const Json& j) {
    Rules R;
    const Json providers = j.value("providers", Json::object());   // items() of a temporary dangles
    for (const auto& [kind, p] : providers.items())
        if (p.is_object()) {
            R.providers[kind] = providerFromJson(kind, p);
            if (kind == "local" && p.contains("server") && p["server"].is_object()) R.localServer = p["server"];
        }
    const Json pr = j.value("prompt", Json::object());
    R.system = strLines(pr.value("system", Json::array()));
    R.systemFree = strLines(pr.value("system_free", Json::array()));
    const Json langs = pr.value("lang_names", Json::object());
    for (const auto& [k, v] : langs.items())
        if (v.is_string()) R.langNames[k] = v.get<std::string>();
    for (const auto& i : j.value("intents", Json::array())) {
        if (!i.is_object() || !i.contains("id")) continue;
        IntentRule r;
        r.id = i.value("id", std::string());
        r.acts = strSet(i.value("acts", Json::array()));
        r.axes = strSet(i.value("axes", Json::array()));
        r.kinds = strSet(i.value("kinds", Json::array()));
        R.intents.push_back(std::move(r));
    }
    const Json L = j.value("limits", Json::object());
    R.memories = L.value("memories", R.memories);
    R.lines = L.value("lines", R.lines);
    R.maxLineChars = L.value("max_line_chars", R.maxLineChars);
    R.intentsPerTurn = L.value("intents_per_turn", R.intentsPerTurn);
    R.relCap = L.value("rel_cap", R.relCap);
    R.relCapTalk = L.value("rel_cap_talk", R.relCapTalk);
    R.queuePriority = L.value("queue_priority", R.queuePriority);
    R.queueTtlHours = L.value("queue_ttl_hours", R.queueTtlHours);
    R.memoryWeight = L.value("memory_weight", R.memoryWeight);
    R.pendingMax = L.value("pending_max", R.pendingMax);
    {
        const Json fs = j.value("free_speech", Json::object());   // a local copy: items() of a temporary dangles
        R.freeActs = strLines(fs.value("extra_acts", Json::array()));
    }
    return R;
}

const Rules& rules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<Rules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    auto it = cache.find(key);
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<Rules>();
    if (!c.dir.empty()) {
        data::InFile f(std::filesystem::path(c.dir) / "llm_dialogue.json");
        if (f) {
            try {
                *r = Rules::fromJson(Json::parse(f));
            } catch (const std::exception&) {
                // a broken file: no intents are allowed, lines still voiced; validate_content reports it
            }
        }
    }
    auto* out = r.get();
    cache[key] = std::move(r);
    return *out;
}

// --- one turn --------------------------------------------------------------------------------

Json Intent::toJson() const {
    Json j = {{"kind", kind}};
    if (!act.empty()) j["act"] = act;
    if (!target.empty()) j["target"] = target;
    if (!axis.empty()) j["axis"] = axis;
    if (delta != 0.0) j["delta"] = delta;
    if (!memKind.empty()) j["mem"] = memKind;
    if (!note.empty()) j["note"] = note;
    return j;
}

bool parseTurn(const std::string& textIn, Turn& out) {
    out = Turn{};
    const std::string text = trimmed(noThink(textIn));
    if (text.empty()) return false;
    const std::string obj = firstObject(text);
    if (obj.empty()) {
        out.line = text;   // a model that ignored the format still said something
        return true;
    }
    const Json j = Json::parse(obj);
    for (const char* k : {"line", "say", "text", "reply"})
        if (j.contains(k) && j[k].is_string()) {
            out.line = j[k].get<std::string>();
            break;
        }
    for (const auto& i : j.value("intents", Json::array())) {
        if (!i.is_object()) continue;
        Intent in;
        in.kind = i.value("kind", i.value("type", std::string()));   // a model that wrote "type" means the same
        in.act = i.value("act", std::string());
        in.target = i.value("target", std::string());
        in.axis = i.value("axis", std::string());
        if (i.contains("delta") && i["delta"].is_number()) in.delta = i["delta"].get<double>();
        if (i.contains("valence") && i["valence"].is_number()) in.delta = i["valence"].get<double>();
        in.memKind = i.value("mem", i.value("memory", std::string()));
        in.note = i.value("note", std::string());
        if (!in.kind.empty()) out.intents.push_back(std::move(in));
    }
    if (j.contains("pick") && j["pick"].is_object()) {
        const Json& p = j["pick"];
        if (p.contains("topic")) out.pickTopic = p["topic"].is_number_integer() ? std::to_string(p["topic"].get<int>())
                                                : p["topic"].is_string() ? p["topic"].get<std::string>() : "";
        out.pickAct = p.value("act", std::string());
        out.pickTone = p.value("tone", std::string());
        if (p.contains("offer"))
            out.pickOffer = p["offer"].is_number_integer() ? std::to_string(p["offer"].get<int>())
                            : p["offer"].is_string()       ? p["offer"].get<std::string>()
                                                           : "";
        out.pickNone = out.pickTopic.empty() && out.pickAct.empty() && out.pickOffer.empty();
    }
    return !out.line.empty() || !out.intents.empty() || !out.pickTopic.empty() || !out.pickAct.empty() || !out.pickOffer.empty() ||
           out.pickNone;
}

std::vector<Intent> validate(const Rules& R, const Content& C, const std::vector<Intent>& in, std::vector<std::string>* why) {
    std::vector<Intent> out;
    auto drop = [&](const Intent& i, const std::string& reason) {
        if (why) why->push_back(i.kind + ":" + reason);
    };
    for (const Intent& i0 : in) {
        Intent i = i0;
        const IntentRule* r = R.intent(i.kind);
        if (!r) {
            drop(i, "kind");
            continue;
        }
        if (int(out.size()) >= R.intentsPerTurn) {
            drop(i, "too_many");
            continue;
        }
        if (i.kind == "want") {
            if (!r->acts.count(i.act) || !C.interaction(i.act)) {
                drop(i, "act");
                continue;
            }
            if (i.target != "self") i.target = "listener";
        } else if (i.kind == "feel") {
            if (!r->axes.count(i.axis) || !std::isfinite(i.delta) || i.delta == 0.0) {
                drop(i, "axis");
                continue;
            }
            i.delta = std::clamp(i.delta, -1.0, 1.0);
        } else if (i.kind == "remember") {
            if (!r->kinds.count(i.memKind)) {
                drop(i, "mem");
                continue;
            }
            i.delta = std::isfinite(i.delta) ? std::clamp(i.delta, -1.0, 1.0) : 0.0;
            i.note = trimmed(i.note).substr(0, utf8Cut(trimmed(i.note), 120));
        }
        out.push_back(std::move(i));
    }
    return out;
}

bool applyIntents(World& w, Character& speaker, Character& listener, const Rules& R, const std::vector<Intent>& intents) {
    bool end = false;
    for (const Intent& i : intents) {
        Json tp = i.toJson();
        tp["with"] = listener.id;
        if (i.kind == "want") {
            const EntityId target = i.target == "self" ? kNone : listener.id;
            // the wish joins the queue every other system feeds; Utility weighs it like the rest
            speaker.ai.queue.push_back(QueuedTask{i.act, target, R.queuePriority, w.now(),
                                                  Tick(R.queueTtlHours) * kTicksPerDay / 24, "llm:want", "llm"});
        } else if (i.kind == "feel") {
            Relation& rel = speaker.relations[listener.id];
            double* ax = rel.axis(i.axis);
            if (!ax) continue;
            // what this speaker already moved toward the listener today (the trace keeps it)
            double today = 0.0;
            const Tick day0 = w.now() - w.now() % kTicksPerDay;
            for (const auto& t : speaker.ai.trace)
                if (t.tick >= day0 && t.code == "llm.intent" && t.params.value("kind", std::string()) == "feel" &&
                    t.params.value("with", kNone) == listener.id && t.params.value("axis", std::string()) == i.axis)
                    today += std::abs(t.params.value("moved", 0.0));
            const double room = std::max(0.0, R.relCapTalk - today);
            const double d = std::clamp(i.delta * R.relCap, -room, room);
            if (d == 0.0) continue;
            const double before = *ax;
            *ax = std::clamp(*ax + d, i.axis == "familiarity" || i.axis == "fear" || i.axis == "enmity" || i.axis == "debt" ? 0.0 : -1.0, 1.0);
            tp["moved"] = *ax - before;
        } else if (i.kind == "remember") {
            MemoryEntry m;
            m.tick = w.now();
            m.type = "llm." + i.memKind;
            m.who = {listener.id};
            m.valence = i.delta;
            m.salience = R.memoryWeight;
            m.source = "told";
            if (!i.note.empty()) m.prop = Json{{"note", i.note}};
            w.remember(speaker, std::move(m));
        } else if (i.kind == "end") {
            end = true;
        }
        trace(w, speaker, 'C', "llm.intent", std::move(tp));
    }
    return end;
}

std::string cleanLine(const std::string& s0, int maxChars) {
    std::string s = trimmed(noThink(s0));
    // "Имя: «...»" -> the words alone
    if (const size_t c = s.find(':'); c != std::string::npos && c < 40 && s.find(' ') > c) s = trimmed(s.substr(c + 1));
    auto strip = [&](const std::string& a, const std::string& b) {
        if (s.size() >= a.size() + b.size() && startsWith(s, a) && s.compare(s.size() - b.size(), b.size(), b) == 0)
            s = trimmed(s.substr(a.size(), s.size() - a.size() - b.size()));
    };
    strip("\"", "\"");
    strip("\xC2\xAB", "\xC2\xBB");   // « »
    strip("\xE2\x80\x9C", "\xE2\x80\x9D");   // “ ”
    for (char& ch : s)
        if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
    if (maxChars > 0 && int(s.size()) > maxChars) {
        const size_t cut = utf8Cut(s, size_t(maxChars));
        size_t end = std::string::npos;
        for (const char* p : {". ", "! ", "? ", "\xE2\x80\xA6 "}) {
            const size_t e = s.rfind(p, cut);
            if (e != std::string::npos && e > cut / 3 && (end == std::string::npos || e > end)) end = e;
        }
        s = end != std::string::npos ? s.substr(0, end + 1) : s.substr(0, cut) + "\xE2\x80\xA6";
    }
    return s;
}

// --- the broker ------------------------------------------------------------------------------

std::string lineKey(Tick tick, EntityId speaker, EntityId listener, const std::string& key) {
    return std::to_string(tick) + ":" + std::to_string(speaker) + ":" + std::to_string(listener) + ":" + key;
}

void Broker::configure(bool enabled, const ProviderConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    enabled_ = enabled;
    cfg_ = cfg;
    if (!enabled) {
        for (const auto& j : pending_) asked_.erase(j.key);
        pending_.clear();
    }
}

bool Broker::enabled() const {
    std::lock_guard<std::mutex> lock(mu_);
    return enabled_;
}

ProviderConfig Broker::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_;
}

std::uint64_t Broker::submit(Job j, int pendingMax) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!enabled_) return 0;
    if (!j.key.empty() && asked_.count(j.key)) return 0;
    j.id = nextId_++;
    if (!j.key.empty()) asked_.insert(j.key);
    pending_.push_back(std::move(j));
    // the player moved on: the oldest lines are not worth waiting for
    while (int(pending_.size()) > std::max(1, pendingMax)) {
        asked_.erase(pending_.front().key);
        pending_.pop_front();
    }
    return pending_.back().id;
}

std::vector<Done> Broker::takeDone() {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<Done> out;
    out.swap(done_);
    return out;
}

std::optional<std::string> Broker::line(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = lines_.find(key);
    if (it == lines_.end()) return std::nullopt;
    return it->second;
}

void Broker::setLine(const std::string& key, const std::string& text) {
    std::lock_guard<std::mutex> lock(mu_);
    lines_[key] = text;
    // a long game: the cache keeps the last few thousand lines
    if (lines_.size() > 4000) lines_.erase(lines_.begin());
}

bool Broker::asked(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mu_);
    return asked_.count(key) > 0;
}

void Broker::setFree(EntityId speaker, EntityId listener, Json state) {
    std::lock_guard<std::mutex> lock(mu_);
    free_[{speaker, listener}] = std::move(state);
}

Json Broker::free(EntityId speaker, EntityId listener) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = free_.find({speaker, listener});
    return it == free_.end() ? Json() : it->second;
}

bool Broker::next(Job& out) {
    std::lock_guard<std::mutex> lock(mu_);
    if (pending_.empty()) return false;
    out = std::move(pending_.front());
    pending_.pop_front();
    return true;
}

void Broker::finish(const Job& j, const HttpResponse& r) {
    std::lock_guard<std::mutex> lock(mu_);
    if (r.code == 200) ++ok_;
    else {
        ++fail_;
        lastError_ = r.code == 0 ? "no_connection" + (r.error.empty() ? std::string() : ": " + r.error)
                                 : "http_" + std::to_string(r.code);
    }
    done_.push_back({j, r});
}

Json Broker::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return {{"enabled", enabled_}, {"provider", cfg_.kind}, {"model", cfg_.model}, {"url", cfg_.baseUrl},
            {"key_set", !cfg_.apiKey.empty()}, {"problem", cfg_.problem()}, {"pending", pending_.size()},
            {"ok", ok_}, {"fail", fail_}, {"last_error", lastError_}};
}

void Broker::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    pending_.clear();
    done_.clear();
    lines_.clear();
    asked_.clear();
    free_.clear();
    ok_ = fail_ = 0;
    lastError_.clear();
}

Broker& broker() {
    static Broker b;
    return b;
}

int pump(Broker& b, const Transport& t) {
    int n = 0;
    Job j;
    while (b.next(j)) {
        b.finish(j, t(j.req, j.cfg.timeoutMs));
        ++n;
    }
    return n;
}

} // namespace lr::sim::llm
