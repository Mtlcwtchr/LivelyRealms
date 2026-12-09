#include "sim/reactions.hpp"

#include <algorithm>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/influences.hpp"
#include "sim/rules.hpp"
#include "sim/content.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr int kMaxDepth = 2;
thread_local int g_depth = 0;

double relOf(const Character& who, EntityId toward, const char* axis) {
    const auto it = who.relations.find(toward);
    return it == who.relations.end() ? 0.0 : it->second.get(axis);
}

bool listHas(const Json& j, const char* key, const std::string& v) {
    if (!j.contains(key) || !j[key].is_array() || j[key].empty()) return true; // empty = any
    for (const Json& e : j[key])
        if (e.is_string() && e.get<std::string>() == v) return true;
    return false;
}

std::string predOf(const Utterance& u) { return u.content ? u.content->pred : std::string(); }

double scoreOf(const World& w, const Json& s, const Character& l, const Character& sp) {
    if (!s.is_object()) return 0.5;
    double v = s.value("base", 0.0);
    v += s.value("affinity", 0.0) * relOf(l, sp.id, "affinity");
    v += s.value("enmity", 0.0) * relOf(l, sp.id, "enmity");
    v += s.value("mood", 0.0) * l.mood(w.now());
    if (s.contains("traits") && s["traits"].is_object())
        for (const auto& [t, k] : s["traits"].items())
            if (k.is_number() && l.hasTrait(t)) v += k.get<double>();
    return v;
}

} // namespace

namespace {

// The best fitting reaction node of `listener` toward `subject` among the nodes `matches` lets
// through: applies on the listener's factors (t.* the subject), not on cooldown, score above
// its threshold.
template <class F>
const InfluenceNode* pickReaction(World& w, Character& listener, const Character& subject, F matches, double& bestScore) {
    const InfluenceGraph* g = w.content().influences.get();
    if (!g) return nullptr;
    const InfluenceNode* best = nullptr;
    for (const auto& [id, n] : g->nodes) {
        if (n.kind != "reaction" || !matches(n)) continue;
        const EvalCtx x{w, listener, nullptr, &subject};
        bool ok = true;
        for (const Condition& k : n.applies)
            if (!evalCondition(x, k)) {
                ok = false;
                break;
            }
        if (!ok) continue;
        const std::string key = std::to_string(listener.id) + ":" + std::to_string(subject.id) + ":" + id;
        const Json* st = static_cast<const World&>(w).moduleState("reactions");
        if (st && st->contains(key) &&
            w.now() - (*st)[key].get<Tick>() < n.raw.value("cooldown_ticks", static_cast<long long>(kTicksPerDay)))
            continue;
        const double sc = scoreOf(w, n.raw.value("score", Json::object()), listener, subject);
        if (sc < n.raw.value("min_score", 0.3)) continue;
        if (sc > bestScore) {
            best = &n;
            bestScore = sc;
        }
    }
    return best;
}

void runReaction(World& w, Character& listener, Character& subject, const InfluenceNode& n) {
    w.moduleState("reactions")[std::to_string(listener.id) + ":" + std::to_string(subject.id) + ":" + n.id] = w.now();
    std::vector<Effect> effs;
    if (n.raw.contains("eff") && n.raw["eff"].is_array())
        for (const Json& e : n.raw["eff"])
            if (e.is_string()) effs.push_back(parseEffect(e.get<std::string>()));
    applyEffectList(w, listener, effs, nullptr, &subject);
}

} // namespace

std::optional<ReactionOutcome> reactToLine(World& w, Character& listener, Character& speaker, const Utterance& u) {
    if (listener.id == speaker.id || !listener.body.alive) return std::nullopt;
    if (g_depth >= kMaxDepth) return std::nullopt; // answer to an answer, no deeper

    const std::string pred = predOf(u);
    double bestScore = 0.0;
    const InfluenceNode* best = pickReaction(w, listener, speaker, [&](const InfluenceNode& n) {
        if (!n.raw.contains("on_heard")) return false;
        const Json& oh = n.raw["on_heard"];
        return listHas(oh, "acts", u.act) && listHas(oh, "preds", pred);
    }, bestScore);
    if (!best) return std::nullopt;
    runReaction(w, listener, speaker, *best);

    ReactionOutcome out;
    out.id = best->id;
    out.score = bestScore;
    out.answer = best->raw.value("answer", std::string());
    if (!out.answer.empty()) {
        ++g_depth;
        say(w, listener, speaker, out.answer, std::nullopt, Epistemic{}, best->raw.value("answer_tone", std::string()),
            "", {});
        --g_depth;
    }
    return out;
}

bool reactsToEvents(const World& w, const std::string& type) {
    const InfluenceGraph* g = w.content().influences.get();
    if (!g) return false;
    for (const auto& [id, n] : g->nodes)
        if (n.kind == "reaction" && n.raw.contains("on_event") && listHas(n.raw["on_event"], "types", type) &&
            n.raw["on_event"].contains("types"))
            return true;
    return false;
}

std::optional<ReactionOutcome> reactToEvent(World& w, Character& listener, const ChronicleEntry& e) {
    if (!listener.body.alive || g_depth >= kMaxDepth) return std::nullopt;
    const InfluenceNode* best = nullptr;
    Character* bestSubject = nullptr;
    double bestScore = 0.0;
    for (size_t i = 0; i < e.who.size(); ++i) {
        Character* s = w.character(e.who[i]);
        if (!s || s->id == listener.id) continue;
        if (listener.relations.find(s->id) == listener.relations.end()) continue; // a stranger's fate is news, not a loss
        double sc = bestScore;
        const InfluenceNode* n = pickReaction(w, listener, *s, [&](const InfluenceNode& node) {
            if (!node.raw.contains("on_event")) return false;
            const Json& oe = node.raw["on_event"];
            if (!oe.contains("types") || !listHas(oe, "types", e.type)) return false;
            const Json role = oe.value("role", Json());
            return !role.is_number_integer() || role.get<long long>() == static_cast<long long>(i);
        }, sc);
        if (n && sc > bestScore) {
            best = n;
            bestSubject = s;
            bestScore = sc;
        }
    }
    if (!best) return std::nullopt;
    ++g_depth;
    runReaction(w, listener, *bestSubject, *best);
    --g_depth;
    return ReactionOutcome{best->id, "", bestScore};
}

void validateReactions(const Content& c, ValidationReport& r) {
    const InfluenceGraph* g = c.influences.get();
    if (!g) return;
    for (const auto& [id, n] : g->nodes) {
        if (n.kind != "reaction") continue;
        const std::string where = "reaction " + id + " (" + n.file + ")";
        const bool heard = n.raw.contains("on_heard") && n.raw["on_heard"].is_object();
        const bool event = n.raw.contains("on_event") && n.raw["on_event"].is_object();
        if (!heard && !event) r.errors.push_back(where + ": no on_heard or on_event object");
        if (event) {
            const Json& oe = n.raw["on_event"];
            if (!oe.contains("types") || !oe["types"].is_array() || oe["types"].empty())
                r.errors.push_back(where + ": on_event needs a non-empty types list (chronicle types)");
            if (oe.contains("role") && !oe["role"].is_number_integer())
                r.errors.push_back(where + ": on_event role is a participant's index");
        }
        if (n.raw.contains("eff")) {
            if (!n.raw["eff"].is_array()) r.errors.push_back(where + ": eff is not a list");
            else
                for (const Json& e : n.raw["eff"]) {
                    try {
                        if (!e.is_string()) throw std::runtime_error("eff entry is not a string");
                        parseEffect(e.get<std::string>());
                    } catch (const std::exception& ex) {
                        r.errors.push_back(where + ": " + ex.what());
                    }
                }
        }
        if (n.raw.contains("score") && !n.raw["score"].is_object()) r.errors.push_back(where + ": score is not an object");
        if (n.raw.contains("answer") && !n.raw["answer"].is_string()) r.errors.push_back(where + ": answer is not a string");
        if (n.raw.value("min_score", 0.3) > 5.0) r.errors.push_back(where + ": min_score out of range");
        if (n.raw.contains("answer") && n.raw.value("score", Json::object()).empty())
            r.warnings.push_back(where + ": has an answer but no score (always 0)");
    }
}

} // namespace lr::sim
