// LR-269 stage 2: influence nodes (influences.hpp).

#include "sim/influences.hpp"

#include <algorithm>
#include <deque>

#include "sim/ai.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/factors.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

// Node files of a content/ai directory: the node lists of LR-269 (modifiers), LR-261
// (reactions) and the template catalog of LR-270.
std::vector<std::string> nodeFiles(const std::string& dir) {
    std::vector<std::string> out;
    for (const char* f : {"modifiers.json", "reactions.json"})
        if (data::exists(dir + "/" + f)) out.push_back(f);
    if (data::isDir(dir + "/catalog"))
        for (const auto& f : data::listFiles(dir + "/catalog")) out.push_back("catalog/" + f);
    return out;
}

std::vector<std::string> stringList(const Json& j, const char* key) {
    std::vector<std::string> out;
    if (!j.is_object() || !j.contains(key) || !j[key].is_array()) return out;
    for (const auto& s : j[key])
        if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}

std::map<std::string, double> numberMap(const Json& j, const char* key) {
    std::map<std::string, double> out;
    if (!j.is_object() || !j.contains(key) || !j[key].is_object()) return out;
    for (const auto& [k, v] : j[key].items())
        if (v.is_number()) out[k] = v.get<double>();
    return out;
}

void readNode(InfluenceGraph& g, const Json& j, const std::string& file) {
    if (!j.is_object() || !j.contains("id") || !j["id"].is_string()) return;
    InfluenceNode n;
    n.id = j["id"].get<std::string>();
    n.kind = j.value("kind", std::string("template"));
    n.file = file;
    for (const auto& s : stringList(j, "applies")) {
        try {
            n.applies.push_back(parseCondition(s));
        } catch (const std::exception& e) {
            g.errors.push_back("influence " + n.id + " (" + file + "): " + e.what());
        }
    }
    n.goalMult = numberMap(j, "goal_mult");
    n.methodBias = numberMap(j, "method_bias");
    if (j.contains("need_gain") && j["need_gain"].is_object())
        for (const auto& [need, gj] : j["need_gain"].items()) {
            InfluenceNode::Gain gn;
            for (const auto& a : stringList(gj, "acts")) gn.acts.insert(a);
            gn.mult = gj.is_object() ? gj.value("mult", 1.0) : 1.0;
            gn.add = gj.is_object() ? gj.value("add", 0.0) : 0.0;
            n.needGain[need] = gn;
        }
    n.topics = stringList(j, "topics");
    n.influences = stringList(j, "influences");
    n.raw = j;
    const std::string id = n.id;
    if (!g.nodes.emplace(id, std::move(n)).second)
        g.errors.push_back("influence " + id + " (" + file + "): duplicate id (already in " + g.nodes[id].file + ")");
}

bool holds(const World& w, const Character& c, const InfluenceNode& n) {
    const EvalCtx x{w, c, nullptr, nullptr};
    for (const auto& k : n.applies)
        if (!evalCondition(x, k)) return false;
    return true;
}

} // namespace

const InfluenceNode* InfluenceGraph::node(const std::string& id) const {
    auto it = nodes.find(id);
    return it == nodes.end() ? nullptr : &it->second;
}

std::vector<const InfluenceNode*> InfluenceGraph::reach(const std::vector<std::string>& from, int maxDepth) const {
    std::vector<const InfluenceNode*> out;
    std::set<std::string> seen;
    std::deque<std::pair<std::string, int>> q;
    for (const auto& id : from) q.emplace_back(id, 0);
    while (!q.empty()) {
        auto [id, depth] = q.front();
        q.pop_front();
        if (!seen.insert(id).second) continue;
        const InfluenceNode* n = node(id);
        if (!n) continue;
        out.push_back(n);
        if (depth >= maxDepth) continue;
        for (const auto& next : n->influences) q.emplace_back(next, depth + 1);
    }
    return out;
}

InfluenceGraph loadInfluences(const std::string& dir,
                              const std::map<std::string, std::vector<std::string>>& traitInfluences) {
    InfluenceGraph g;
    for (const auto& file : nodeFiles(dir)) {
        Json j;
        try {
            j = data::readJson(dir + "/" + file);
        } catch (const std::exception& e) {
            g.errors.push_back(std::string("influences: ") + e.what());
            continue;
        }
        if (!j.is_object()) continue;
        for (const auto& [key, v] : j.items()) {
            if (key.empty() || key[0] == '_' || !v.is_array()) continue;
            for (const auto& e : v) readNode(g, e, file);
        }
    }
    for (const auto& [id, n] : g.nodes)
        if (n.kind == "modifier" && !n.applies.empty()) g.global.push_back(&n);
    for (const auto& [trait, ids] : traitInfluences)
        for (const InfluenceNode* n : g.reach(ids))
            if (n->kind == "modifier") g.byTrait[trait].push_back(n);
    return g;
}

std::vector<const InfluenceNode*> activeModifiers(const World& w, const Character& c) {
    std::vector<const InfluenceNode*> out;
    const InfluenceGraph* g = w.content().influences.get();
    if (!g || g->nodes.empty()) return out;
    for (const auto& t : c.traits) {
        auto it = g->byTrait.find(t);
        if (it == g->byTrait.end()) continue;
        for (const InfluenceNode* n : it->second)
            if (std::find(out.begin(), out.end(), n) == out.end() && holds(w, c, *n)) out.push_back(n);
    }
    for (const InfluenceNode* n : g->global)
        if (std::find(out.begin(), out.end(), n) == out.end() && holds(w, c, *n)) out.push_back(n);
    return out;
}

double modGoalMult(const std::vector<const InfluenceNode*>& mods, const std::string& goal) {
    double m = 1.0;
    for (const InfluenceNode* n : mods)
        if (auto it = n->goalMult.find(goal); it != n->goalMult.end()) m *= it->second;
    return m;
}

double modMethodBias(const World& w, const Character& c, const std::string& method) {
    double s = 0.0;
    for (const InfluenceNode* n : activeModifiers(w, c))
        if (auto it = n->methodBias.find(method); it != n->methodBias.end()) s += it->second;
    return s;
}

bool scaleNeedGains(const World& w, const Character& c, const InteractionDef& d, const std::vector<Effect>& list,
                    std::vector<Effect>& out) {
    const InfluenceGraph* g = w.content().influences.get();
    if (!g || g->nodes.empty()) return false;
    bool any = false;
    for (const InfluenceNode* n : activeModifiers(w, c))
        for (const auto& [need, gn] : n->needGain) {
            if (!gn.acts.count(d.id)) continue;
            bool touched = false;
            for (size_t i = 0; i < list.size(); ++i) {
                const Effect& e = list[i];
                if (e.onTarget || e.onWitnesses || e.subject != "need" || e.key != need || e.op != '+') continue;
                if (!any) out = list;
                any = touched = true;
                out[i].value *= gn.mult;
            }
            if (!touched && gn.add > 0.0) {
                if (!any) out = list;
                any = true;
                Effect e;
                e.subject = "need";
                e.key = need;
                e.op = '+';
                e.value = gn.add;
                e.text = "need:" + need + "+" + std::to_string(gn.add) + " (" + n->id + ")";
                out.push_back(e);
            }
        }
    return any;
}

void validateInfluences(const Content& c, ValidationReport& r) {
    const InfluenceGraph* g = c.influences.get();
    if (!g) return;
    for (const auto& e : g->errors) r.errors.push_back(e);
    static const std::set<std::string> kKinds = {"modifier", "reaction", "rumor", "goal", "dialogue",
                                                 "template", "event", "act"};
    std::set<std::string> methods;
    for (const auto& [tid, t] : c.tasks)
        for (const auto& m : t.methods) methods.insert(m.id);
    for (const auto& [id, n] : g->nodes) {
        const std::string where = "influence " + id + " (" + n.file + ")";
        if (!kKinds.count(n.kind)) r.errors.push_back(where + ": unknown kind '" + n.kind + "'");
        for (const auto& next : n.influences)
            if (!g->node(next)) r.errors.push_back(where + ": influences names unknown node '" + next + "'");
        for (const auto& k : n.applies)
            if (!factorDef(c, k.subject)) r.errors.push_back(where + ": applies on unknown factor '" + k.subject + "'");
        for (const auto& [goal, m] : n.goalMult)
            if (!c.goal(goal)) r.errors.push_back(where + ": goal_mult names unknown goal '" + goal + "'");
        for (const auto& [m, b] : n.methodBias)
            if (!methods.count(m)) r.errors.push_back(where + ": method_bias names unknown method '" + m + "'");
        for (const auto& [need, gn] : n.needGain) {
            if (!c.need(need)) r.errors.push_back(where + ": need_gain names unknown need '" + need + "'");
            for (const auto& a : gn.acts)
                if (!c.interaction(a)) r.errors.push_back(where + ": need_gain names unknown act '" + a + "'");
            if (gn.mult < 0.0) r.errors.push_back(where + ": need_gain mult below 0");
        }
        if (n.kind == "modifier" && n.goalMult.empty() && n.methodBias.empty() && n.needGain.empty() &&
            n.topics.empty() && n.influences.empty() &&
            !(n.raw.is_object() && n.raw.contains("taste_bias"))) // LR-273: read by taste.cpp
            r.warnings.push_back(where + ": a modifier that changes nothing");
    }
    for (const auto& [id, t] : c.traits)
        for (const auto& ref : t.influences)
            if (!g->node(ref)) r.errors.push_back("trait " + id + ": influences names unknown node '" + ref + "'");
    for (const auto& [id, d] : c.interactions)
        for (const auto& ref : d.influences)
            if (!g->node(ref)) r.errors.push_back("interaction " + id + ": influences names unknown node '" + ref + "'");
}

} // namespace lr::sim
