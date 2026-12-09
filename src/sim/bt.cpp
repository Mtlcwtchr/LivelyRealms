// LR-269 stage 3: behaviour trees of the fourth layer (bt.hpp).

#include "sim/bt.hpp"

#include <set>

#include "sim/ai.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/factors.hpp"
#include "sim/firefight.hpp"
#include "sim/influences.hpp"
#include "sim/social_chain.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

const std::set<std::string> kLeaves = {"move", "perform", "effects", "influences", "anim", "duty"};
const std::set<std::string> kDuties = {"firefight", "social"};

std::string headOf(const std::string& leaf) { return leaf.substr(0, leaf.find(':')); }
std::string argOf(const std::string& leaf) {
    const auto p = leaf.find(':');
    return p == std::string::npos ? std::string() : leaf.substr(p + 1);
}

BtTree builtIn(const std::string& id, std::vector<std::string> leaves) {
    BtTree t;
    t.id = id;
    for (auto& l : leaves) t.seq.push_back(BtStep{std::move(l), {}});
    return t;
}

std::map<std::string, std::vector<InfluenceHandler>>& handlers() {
    static std::map<std::string, std::vector<InfluenceHandler>> h;
    return h;
}

} // namespace

bool btLeafKnown(const std::string& leaf) {
    const std::string h = headOf(leaf);
    return kLeaves.count(h) > 0 && (h != "duty" || kDuties.count(argOf(leaf)) > 0);
}

const BtTree* BtBook::treeFor(const InteractionDef* d, bool isGoto) const {
    auto find = [&](const std::string& id) -> const BtTree* {
        auto it = trees.find(id);
        return it == trees.end() ? nullptr : &it->second;
    };
    if (isGoto) return find(gotoTree);
    if (d) {
        if (!d->bt.empty())
            if (const BtTree* t = find(d->bt)) return t;
        if (auto it = byFsm.find(d->fsm); it != byFsm.end())
            if (const BtTree* t = find(it->second)) return t;
    }
    return find(actTree);
}

BtBook loadBt(const std::string& dir) {
    BtBook b;
    b.trees["goto"] = builtIn("goto", {"move"});
    b.trees["act"] = builtIn("act", {"perform", "effects", "influences"});
    b.trees["social"] = builtIn("social", {"duty:social"});
    const std::string path = dir + "/bt.json";
    if (dir.empty() || !data::exists(path)) return b;
    Json j;
    try {
        j = data::readJson(path);
    } catch (const std::exception& e) {
        b.errors.push_back(std::string("bt: ") + e.what());
        return b;
    }
    const Json trees = j.value("trees", Json::object());
    for (const auto& [id, tj] : trees.items()) {
        if (id.empty() || id[0] == '_') continue;
        BtTree t;
        t.id = id;
        const Json seq = tj.is_object() ? tj.value("seq", Json::array()) : Json::array();
        for (const auto& sj : seq) {
            BtStep s;
            if (sj.is_string()) s.leaf = sj.get<std::string>();
            else if (sj.is_object()) {
                s.leaf = sj.value("leaf", std::string());
                const Json when = sj.value("if", Json::array());
                for (const auto& cj : when) {
                    if (!cj.is_string()) continue;
                    try {
                        s.when.push_back(parseCondition(cj.get<std::string>()));
                    } catch (const std::exception& e) {
                        b.errors.push_back("bt " + id + ": " + e.what());
                    }
                }
            }
            t.seq.push_back(std::move(s));
        }
        b.trees[id] = std::move(t);
    }
    b.gotoTree = j.value("goto", b.gotoTree);
    b.actTree = j.value("act", b.actTree);
    const Json byFsm = j.value("by_fsm", Json::object());
    for (const auto& [st, tree] : byFsm.items())
        if (tree.is_string()) b.byFsm[st] = tree.get<std::string>();
    return b;
}

BtStatus tickBt(World& w, Character& c, const BtTree& t) {
    while (c.ai.fsm.btStep >= 0 && static_cast<size_t>(c.ai.fsm.btStep) < t.seq.size()) {
        const BtStep& s = t.seq[static_cast<size_t>(c.ai.fsm.btStep)];
        if (!s.when.empty()) {
            const FsmState& f = c.ai.fsm;
            const EvalCtx x{w, c, w.object(f.target), w.character(f.target)};
            bool ok = true;
            for (const auto& k : s.when) ok = ok && evalCondition(x, k);
            if (!ok) {
                ++c.ai.fsm.btStep;
                continue;
            }
        }
        const std::string head = headOf(s.leaf);
        BtStatus st = BtStatus::Success;
        if (head == "move") st = btMove(w, c);
        else if (head == "perform") st = btPerform(w, c);
        else if (head == "effects") st = btEffects(w, c);
        else if (head == "duty") st = btDuty(w, c, argOf(s.leaf));
        else if (head == "influences") {
            const FsmState& f = c.ai.fsm;
            if (const InteractionDef* d = w.content().interaction(f.interaction))
                if (!f.missed) fireInfluences(w, c, *d, w.object(f.target), w.character(f.target));
        } else if (head == "anim") {
            c.ai.fsm.anim = argOf(s.leaf);
        }
        if (st != BtStatus::Success) return st;
        ++c.ai.fsm.btStep;
    }
    return BtStatus::Success;
}

BtStatus btDuty(World& w, Character& c, const std::string& duty) {
    // the fire crew: Running while the person is of the crew and there is fire to fight
    if (duty == "firefight") return firefighting(w, c) ? BtStatus::Running : BtStatus::Success;
    if (duty == "social") return socialDuty(w, c);
    return BtStatus::Failure;
}

void onInfluence(const std::string& kind, InfluenceHandler fn) { handlers()[kind].push_back(std::move(fn)); }

void fireInfluences(World& w, Character& actor, const InteractionDef& d, WorldObject* target, Character* other) {
    if (d.influences.empty()) return;
    const InfluenceGraph* g = w.content().influences.get();
    if (!g) return;
    Json fired = Json::array();
    for (const InfluenceNode* n : g->reach(d.influences)) {
        auto it = handlers().find(n->kind);
        if (it == handlers().end()) continue;
        for (const auto& h : it->second) h(w, actor, d, target, other, *n);
        fired.push_back(n->id);
    }
    if (!fired.empty()) trace(w, actor, 'B', "bt.influences", {{"action", d.id}, {"nodes", fired}});
}

void validateBt(const Content& c, ValidationReport& r) {
    const BtBook* b = c.bt.get();
    if (!b) return;
    for (const auto& e : b->errors) r.errors.push_back(e);
    auto count = [](const BtTree& t, const char* leaf) {
        int n = 0;
        for (const auto& s : t.seq) n += headOf(s.leaf) == leaf;
        return n;
    };
    for (const auto& [id, t] : b->trees) {
        const std::string where = "bt " + id;
        if (t.seq.empty()) r.errors.push_back(where + ": an empty tree");
        for (const auto& s : t.seq) {
            if (!btLeafKnown(s.leaf)) r.errors.push_back(where + ": unknown leaf '" + s.leaf + "'");
            for (const auto& k : s.when)
                if (!factorDef(c, k.subject)) r.errors.push_back(where + ": if on unknown factor '" + k.subject + "'");
        }
        const bool isGoto = id == b->gotoTree;
        if (isGoto && (count(t, "move") != 1 || count(t, "perform") || count(t, "effects")))
            r.errors.push_back(where + ": the goto tree walks (one move) and does no act");
        if (!isGoto && (count(t, "perform") + count(t, "duty") != 1 || count(t, "move")))
            r.errors.push_back(where + ": an act tree performs the act (or one duty) once and does not walk");
        if (!isGoto && count(t, "effects") > 1) r.errors.push_back(where + ": effects twice");
        // the act must be done before what follows from it
        if (!isGoto) {
            bool performed = false;
            for (const auto& s : t.seq) {
                const std::string h = headOf(s.leaf);
                if (h == "perform" || h == "duty") performed = true;
                if ((h == "effects" || h == "influences") && !performed)
                    r.errors.push_back(where + ": '" + h + "' before perform");
                if ((h == "perform" || h == "duty") && !s.when.empty())
                    r.errors.push_back(where + ": " + h + " cannot be skipped");
            }
        }
    }
    for (const char* id : {"goto", "act"}) {
        const std::string& t = std::string(id) == "goto" ? b->gotoTree : b->actTree;
        if (!b->trees.count(t)) r.errors.push_back(std::string("bt: the ") + id + " tree '" + t + "' is not defined");
    }
    for (const auto& [st, tree] : b->byFsm) {
        if (!c.fsm.count(st)) r.errors.push_back("bt: by_fsm names unknown fsm state '" + st + "'");
        if (!b->trees.count(tree)) r.errors.push_back("bt: by_fsm names unknown tree '" + tree + "'");
    }
    for (const auto& [id, d] : c.interactions)
        if (!d.bt.empty() && !b->trees.count(d.bt))
            r.errors.push_back("interaction " + id + ": bt names unknown tree '" + d.bt + "'");
}

} // namespace lr::sim
