// Layer 3 - GOAP: "out of which physical actions?" A* over a small state
// summary (inventory counts + which kind of object the character stands at),
// with the catalog interactions as actions and implicit goto-<type> moves whose
// cost is the walking distance. Depth and node budgets bound the search;
// reservations keep two people off one bush.

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>

#include "sim/ai.hpp"

namespace lr::sim {

namespace {

struct Node {
    std::map<std::string, int> has;
    std::string at;
    Vec2 pos;
    double g = 0.0;
    double f = 0.0;
    int depth = 0;
    int parent = -1;
    PlanAction act;
    std::uint64_t order = 0;
};

// LR-272: the state key counts an item only up to what the plan could ever use
// of it (`cap`); more of it than that is no different a state. Without it every
// extra stick or stone picked up on the way is a new state, and with a few
// hundred catalog acts the search spent its budget on heaps of spare stones
// before it reached a two-step "break a branch, make a stone axe". An item not in
// `cap` is counted as it is (a condition that wants less of it, say).
using Caps = std::map<std::string, int>;

std::string keyOf(const Node& n, const Caps& cap) {
    std::string k = n.at + "|";
    for (const auto& [item, cnt] : n.has) {
        int v = cnt;
        if (const auto it = cap.find(item); it != cap.end()) v = std::min(v, it->second);
        if (v > 0) k += item + "=" + std::to_string(v) + ";";
    }
    return k;
}

// The least count a ">= / > / truthy" condition wants; -1 when it wants less or
// exactly (more of it would not be at least as good).
int wantAtLeast(const Condition& k) {
    if (k.negate) return -1;
    switch (k.op) {
    case Condition::Op::Truthy: return 1;
    case Condition::Op::Ge: return std::max(0, static_cast<int>(std::ceil(k.value - 1e-9)));
    case Condition::Op::Gt: return std::max(0, static_cast<int>(std::floor(k.value)) + 1);
    default: return -1;
    }
}

bool satisfied(const Node& n, const Condition& k) {
    if (k.subject == "at") return k.test(n.at == k.key ? 1.0 : 0.0);
    auto it = n.has.find(k.key);
    return k.test(it == n.has.end() ? 0.0 : it->second);
}

bool staticOk(const World& w, const Character& c, const InteractionDef& d, std::string* why,
              const Character* person = nullptr) {
    // A creature act is judged against the herd it would go to (t.has:eggs,
    // herd:cull of that herd).
    const Character* beast = nullptr;
    if (!person && d.targetsCreature()) {
        // the herd the player named (another household's too), else the nearest of ours
        EntityId b = pickedTarget(w, c, d);
        if (b == kNone) b = findCreature(w, d.targetType, c.pos, w.content().config.trackRadiusM, c.status.family);
        beast = w.character(b);
    }
    const EvalCtx x{w, c, nullptr, person ? person : beast};
    for (const auto& k : d.pre) {
        if (goapFact(k) || k.subject == "target_stock" || k.subject == "target_owner" || k.subject == "site") continue;
        if (!evalCondition(x, k)) {
            if (why) *why = d.id + ":" + k.text;
            return false;
        }
    }
    return true;
}

} // namespace

GoapResult planStep(const World& w, const Character& c, const PlanStep& step) {
    const Content& ct = w.content();
    const AiConfig& cfg = ct.config;
    GoapResult res;

    // Goal facts and the final action.
    std::vector<Condition> goal;
    EntityId personId = kNone;
    const InteractionDef* finalAction = nullptr;
    if (step.kind == "do") {
        finalAction = ct.interaction(step.ref);
        if (!finalAction) {
            res.why = "goap.unknown_action:" + step.ref;
            return res;
        }
        std::string why;
        if (finalAction->targetsPerson()) {
            std::string pw;
            personId = findPerson(w, c, *finalAction, c.ai.goal.target, &pw, c.ai.goal.source == "player");
            if (personId == kNone) {
                res.why = "goap.no_person:" + finalAction->id + ":" + pw;
                return res;
            }
        }
        if (!staticOk(w, c, *finalAction, &why, w.character(personId))) {
            res.why = "goap.cannot:" + why;
            return res;
        }
        for (const auto& k : finalAction->pre)
            if ((k.subject == "has" && !k.onTarget)) goal.push_back(k);
        if (finalAction->targetsObject() || finalAction->targetsCreature() || finalAction->targetsPerson()) {
            Condition at;
            at.subject = "at";
            at.key = finalAction->targetType;
            at.text = "at:" + at.key;
            goal.push_back(at);
        }
    } else {
        for (const auto& t : step.achieve) goal.push_back(parseCondition(t));
    }

    // Allowed actions: the step's whitelist, else every lawful GOAP action.
    std::vector<const InteractionDef*> allowed;
    std::string skipWhy;
    auto consider = [&](const InteractionDef* d) {
        if (!d) return;
        std::string why;
        if (!staticOk(w, c, *d, &why)) {
            skipWhy = why;
            return;
        }
        allowed.push_back(d);
    };
    if (!step.allow.empty()) {
        for (const auto& a : step.allow) consider(ct.interaction(a));
    } else {
        for (const auto& [id, d] : ct.interactions)
            if (d.goap && d.legal.empty()) consider(&d);
    }
    // Relevance pruning (README_B §6): keep only actions that produce an item
    // the goal needs, or an item a kept action needs (backward closure). With
    // ~150 catalog entries an unpruned search burns its node budget on
    // unrelated crafts.
    {
        std::set<std::string> need;
        for (const auto& k : goal)
            if ((k.subject == "has" && !k.onTarget)) need.insert(k.key);
        if (finalAction)
            for (const auto& k : finalAction->pre)
                if ((k.subject == "has" && !k.onTarget)) need.insert(k.key);
        std::vector<bool> keep(allowed.size(), false);
        // An at:<type> goal keeps one action of that type so the type is located.
        for (const auto& k : goal)
            if (k.subject == "at")
                for (size_t i = 0; i < allowed.size(); ++i)
                    if (allowed[i]->targetType == k.key) {
                        keep[i] = true;
                        break;
                    }
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t i = 0; i < allowed.size(); ++i) {
                if (keep[i]) continue;
                bool produces = false;
                for (const auto& e : allowed[i]->eff)
                    if (e.subject == "has" && !e.onTarget && e.signedDelta() > 0.0 && need.count(e.key)) produces = true;
                if (!produces) continue;
                keep[i] = true;
                changed = true;
                for (const auto& k : allowed[i]->pre)
                    if ((k.subject == "has" && !k.onTarget)) need.insert(k.key);
            }
        }
        std::vector<const InteractionDef*> kept;
        for (size_t i = 0; i < allowed.size(); ++i)
            if (keep[i]) kept.push_back(allowed[i]);
        allowed.swap(kept);
    }
    // LR-272: how much of each item the plan could ever use - each kept act's
    // need of it (what it wants on hand or uses up, whichever is more) plus the
    // goal's; an item wanted "at most" or "exactly" is left uncapped.
    Caps cap;
    {
        std::set<std::string> free;
        auto want = [&](const Condition& k, std::map<std::string, int>& m) {
            if (k.subject != "has" || k.onTarget) return;
            const int a = wantAtLeast(k);
            if (a < 0) free.insert(k.key);
            else m[k.key] = std::max(m[k.key], a);
        };
        std::map<std::string, int> g;
        for (const auto& k : goal) want(k, g);
        for (const auto& [item, n] : g) cap[item] += n;
        auto addAct = [&](const InteractionDef* d) {
            if (!d) return;
            std::map<std::string, int> m;
            for (const auto& k : d->pre) want(k, m);
            for (const auto& e : d->eff)
                if (e.subject == "has" && !e.onTarget && e.op == '-')
                    m[e.key] = std::max(m[e.key], static_cast<int>(std::ceil(e.value - 1e-9)));
            for (const auto& [item, n] : m) cap[item] += n;
        };
        for (const auto* d : allowed) addAct(d);
        addAct(finalAction);
        for (const auto& item : free) cap.erase(item);
        // an item no act wants is a by-product: it never tells two states apart
        for (const auto* d : allowed)
            for (const auto& e : d->eff)
                if (e.subject == "has" && !e.onTarget && !free.count(e.key)) cap.emplace(e.key, 0);
        for (const auto& [item, n] : c.inventory)
            if (!free.count(item)) cap.emplace(item, 0);
    }
    // Representative instance per object type (nearest valid for the first
    // interaction needing it), and the types we can actually reach.
    std::map<std::string, Vec2> typePos;
    std::map<std::string, std::string> typeWhy;
    auto locate = [&](const InteractionDef* d) {
        if (!d || !(d->targetsObject() || d->targetsCreature()) || typePos.count(d->targetType)) return;
        std::string why;
        const EntityId t = findTarget(w, c, *d, c.pos, &why, true);
        Vec2 p;
        if (t != kNone && targetPos(w, t, p)) typePos[d->targetType] = p;
        else typeWhy[d->targetType] = why;
    };
    for (const auto* d : allowed) locate(d);
    locate(finalAction);
    if (personId != kNone) {
        const Character* pc = w.character(personId);
        typePos["person"] = pc->pos;
    }
    if (finalAction && (finalAction->targetsObject() || finalAction->targetsCreature()) &&
        !typePos.count(finalAction->targetType)) {
        res.why = "goap.no_target:" + typeWhy[finalAction->targetType];
        return res;
    }

    // Start node.
    Node start;
    for (const auto& [item, n] : c.inventory) start.has[item] = n;
    start.pos = c.pos;
    for (const auto& [type, p] : typePos) {
        // AL-78: "there already" by the act's own reach when it is the act at the end
        // (a drink at the well wants one by its rim, not fifteen metres off)
        // AL-108: every other act is done up close too (a thing by its stand_m)
        double near = cfg.contactM + cfg.contactSlackM;
        if (finalAction && finalAction->targetType == type) near = workReachOf(w, *finalAction);
        if (const auto od = w.content().objects.find(type); od != w.content().objects.end())
            near = std::max(near, od->second.standM + 0.25);
        if (dist(p, c.pos) <= near) {
            start.at = type;
            start.pos = p;
            break;
        }
    }

    auto isGoal = [&](const Node& n) {
        for (const auto& k : goal)
            if (!satisfied(n, k)) return false;
        return true;
    };
    // LR-272: an unmet "has" fact costs at least its cheapest maker; the dearest
    // of those is still a lower bound (admissible), and far tighter than a count
    // of unmet facts next to walks counted in ticks.
    std::vector<double> makeCost(goal.size(), 0.0);
    for (size_t i = 0; i < goal.size(); ++i) {
        if (goal[i].subject != "has" || goal[i].onTarget) continue;
        double m = -1.0;
        for (const auto* d : allowed)
            for (const auto& e : d->eff)
                if (e.subject == "has" && !e.onTarget && e.key == goal[i].key && e.signedDelta() > 0.0 &&
                    (m < 0.0 || d->cost < m))
                    m = d->cost;
        makeCost[i] = std::max(0.0, m);
    }
    auto h = [&](const Node& n) {
        int u = 0;
        double dear = 0.0;
        for (size_t i = 0; i < goal.size(); ++i) {
            if (satisfied(n, goal[i])) continue;
            ++u;
            dear = std::max(dear, makeCost[i]);
            // not at the place the goal wants: at least the walk there (a goto's own cost)
            if (goal[i].subject == "at")
                if (const auto p = typePos.find(goal[i].key); p != typePos.end())
                    dear = std::max(dear, dist(n.pos, p->second) / std::max(1.0, cfg.walkMPerTick) + 0.5);
        }
        return std::max(static_cast<double>(u), dear);
    };

    std::vector<Node> nodes;
    nodes.reserve(256);
    auto cmp = [&](int a, int b) {
        const Node& x = nodes[static_cast<size_t>(a)];
        const Node& y = nodes[static_cast<size_t>(b)];
        return x.f != y.f ? x.f > y.f : x.order > y.order;
    };
    std::priority_queue<int, std::vector<int>, decltype(cmp)> open(cmp);
    std::map<std::string, double> best;
    std::uint64_t order = 0;
    start.f = h(start);
    start.order = order++;
    nodes.push_back(start);
    open.push(0);
    best[keyOf(start, cap)] = 0.0;
    int found = -1;
    while (!open.empty()) {
        const int cur = open.top();
        open.pop();
        const Node n = nodes[static_cast<size_t>(cur)];
        if (best.count(keyOf(n, cap)) && best[keyOf(n, cap)] < n.g - 1e-9) continue;
        if (isGoal(n)) {
            found = cur;
            break;
        }
        if (n.depth >= cfg.goapMaxDepth) continue;
        if (static_cast<int>(nodes.size()) >= cfg.goapMaxNodes) {
            res.why = "goap.budget";
            break;
        }
        auto push = [&](Node m) {
            m.parent = cur;
            m.depth = n.depth + 1;
            m.f = m.g + h(m);
            m.order = order++;
            const std::string k = keyOf(m, cap);
            auto it = best.find(k);
            if (it != best.end() && it->second <= m.g + 1e-9) return;
            best[k] = m.g;
            nodes.push_back(std::move(m));
            open.push(static_cast<int>(nodes.size()) - 1);
        };
        // Moves.
        for (const auto& [type, p] : typePos) {
            if (type == n.at) continue;
            Node m = n;
            m.at = type;
            m.pos = p;
            const double walk = dist(n.pos, p) / std::max(1.0, cfg.walkMPerTick);
            m.g = n.g + walk + 0.5;
            m.act = PlanAction{"goto", kNone, type, walk + 0.5};
            push(std::move(m));
        }
        // Interactions.
        for (const auto* d : allowed) {
            if ((d->targetsObject() || d->targetsCreature()) && d->targetType != n.at) continue;
            bool ok = true;
            for (const auto& k : d->pre)
                if ((k.subject == "has" && !k.onTarget) && !satisfied(n, k)) ok = false;
            if (!ok) continue;
            Node m = n;
            bool progress = false;
            for (const auto& e : d->eff) {
                if (e.subject != "has" || e.onTarget) continue; // t.has: the target's, not the plan's
                int& v = m.has[e.key];
                v = e.op == '=' ? static_cast<int>(e.value) : v + static_cast<int>(e.signedDelta());
                if (v < 0) ok = false;
                progress = true;
            }
            if (!ok || !progress) continue;
            m.g = n.g + d->cost;
            m.act = PlanAction{d->id, kNone, d->targetType, d->cost};
            push(std::move(m));
        }
    }
    res.nodes = static_cast<int>(nodes.size());
    if (found < 0) {
        if (res.why.empty()) {
            std::string missing;
            for (const auto& k : goal)
                if (!satisfied(start, k)) missing = k.text;
            res.why = "goap.no_chain:" + missing;
            if (!typeWhy.empty()) res.why += " (" + typeWhy.begin()->second + ")";
            else if (!skipWhy.empty()) res.why += " (" + skipWhy + ")";
        }
        return res;
    }
    std::vector<PlanAction> rev;
    for (int i = found; i > 0; i = nodes[static_cast<size_t>(i)].parent) rev.push_back(nodes[static_cast<size_t>(i)].act);
    res.actions.assign(rev.rbegin(), rev.rend());
    res.cost = nodes[static_cast<size_t>(found)].g;
    if (finalAction) {
        res.actions.push_back(PlanAction{finalAction->id, personId, finalAction->targetType, finalAction->cost});
        if (personId != kNone)
            for (auto& a : res.actions)
                if (a.interaction == "goto" && a.targetType == "person") a.target = personId;
        res.cost += finalAction->cost;
    }
    res.ok = true;
    return res;
}

} // namespace lr::sim
