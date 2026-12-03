#include "sim/succession.hpp"

#include <algorithm>
#include <set>

#include "sim/ai.hpp"
#include "sim/governance.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

bool kinHouse(const Character& a, const Character& b) {
    return (a.status.family != kNone && a.status.family == b.status.family) ||
           (a.status.dynasty != kNone && a.status.dynasty == b.status.dynasty);
}

bool sibling(const Character& a, const Character& b) {
    if (a.id == b.id) return false;
    return (a.status.mother != kNone && a.status.mother == b.status.mother) || (a.status.father != kNone && a.status.father == b.status.father);
}

bool childOf(const Character& c, const Character& parent) {
    return c.status.mother == parent.id || c.status.father == parent.id ||
           std::find(parent.status.children.begin(), parent.status.children.end(), c.id) != parent.status.children.end();
}

// a person who may keep the hearth at all: alive, a person, nobody's player (unless `players`)
bool able(const Character* c, const Character& dead, bool players) {
    return c && c->id != dead.id && c->body.alive && !c->isAnimal() && (players || !c->controller.isPlayer());
}

struct CouncilRules {
    double law = 0.3, custom = -0.3, adult = 0.1, minor = -0.15, affinity = 0.6, respect = 0.4;
};

CouncilRules councilRules(const Json& j) {
    CouncilRules r;
    if (!j.is_object()) return r;
    r.law = j.value("law", r.law);
    r.custom = j.value("custom", r.custom);
    r.adult = j.value("adult", r.adult);
    r.minor = j.value("minor", r.minor);
    r.affinity = j.value("affinity", r.affinity);
    r.respect = j.value("respect", r.respect);
    return r;
}

const Json& lawJson(const World& w, const Character& dead, const std::string& force) {
    static const Json kNone = Json::object();
    static const Settlement kNoSettlement{};
    auto it = w.settlements().find(dead.status.settlement);
    const Settlement& s = it == w.settlements().end() ? kNoSettlement : it->second;
    if (it == w.settlements().end() && force.empty()) return kNone;
    const GovCulture& g = govCulture(w, s, force);
    return g.succession.is_object() ? g.succession : kNone;
}

constexpr const char* kState = "succession";

} // namespace

SuccessionLaw successionLaw(const World& w, const Character& dead, const std::string& force) {
    SuccessionLaw L;
    const Json& j = lawJson(w, dead, force);
    if (j.empty()) return L;
    L.id = j.value("id", std::string("law"));
    if (j.contains("order") && j["order"].is_array()) L.order = j["order"].get<std::vector<std::string>>();
    L.children = j.value("children", L.children);
    L.minors = j.value("minors", L.minors);
    L.majority = j.value("majority", L.majority);
    if (j.contains("regent") && j["regent"].is_array()) L.regent = j["regent"].get<std::vector<std::string>>();
    if (const Json c = j.value("council", Json::object()); c.is_object()) {
        L.councilPass = c.value("pass", L.councilPass);
        L.councilSize = c.value("size", L.councilSize);
    }
    return L;
}

std::vector<HeirCandidate> successionCandidates(const World& w, const Character& dead, const std::string& force, bool players) {
    const SuccessionLaw L = successionLaw(w, dead, force);
    const CouncilRules CR = councilRules(lawJson(w, dead, force).value("council", Json::object()));
    std::vector<HeirCandidate> out;
    std::set<EntityId> seen;
    auto byAge = [&](std::vector<const Character*> v) {
        std::stable_sort(v.begin(), v.end(), [](const Character* a, const Character* b) { return a->body.ageDays > b->body.ageDays; });
        return v;
    };
    auto add = [&](const Character* c, const std::string& kin) {
        if (!able(c, dead, players) || seen.count(c->id)) return;
        seen.insert(c->id);
        HeirCandidate h;
        h.id = c->id;
        h.kin = kin;
        out.push_back(h);
    };
    for (const std::string& k : L.order) {
        if (k == "named") {
            for (auto it = dead.memory.rbegin(); it != dead.memory.rend(); ++it)
                if (it->type == "heir_named" && !it->who.empty()) {
                    add(w.character(it->who.front()), "named");
                    break;
                }
        } else if (k == "spouse") {
            add(w.character(dead.status.spouse), "spouse");
        } else {
            std::vector<const Character*> v;
            for (const auto& [id, c] : w.characters()) {
                if (!able(&c, dead, players)) continue;
                if (k == "children" ? childOf(c, dead) : k == "siblings" ? sibling(c, dead) : kinHouse(c, dead)) v.push_back(&c);
            }
            v = byAge(v);
            // the grown before the minors (the old order), sons before daughters where the law says
            std::stable_sort(v.begin(), v.end(), [&](const Character* a, const Character* b) {
                const bool ga = a->body.stage() != "child", gb = b->body.stage() != "child";
                if (ga != gb) return ga;
                if (L.children == "sons" && a->body.sex != b->body.sex) return a->body.sex == 'm';
                return false;
            });
            for (const Character* c : v) add(c, k == "children" ? "child" : k == "siblings" ? "sibling" : "kin");
        }
    }
    // the standing of each: the custom first, then the one heir of the law
    bool lawTaken = false;
    for (HeirCandidate& h : out) {
        const Character& c = *w.character(h.id);
        const bool grown = c.body.stage() != "child";
        if (h.kin == "named") h.standing = "law";
        else if (L.children == "sons" && c.body.sex != 'm' && h.kin != "spouse") h.standing = "custom", h.why = "daughter";
        else if (!grown && !L.minors) h.standing = "custom", h.why = "minor";
        else if (!lawTaken) h.standing = "law";
        else h.standing = "council";
        if (h.standing == "law" && lawTaken) h.standing = "council";   // a second named one
        if (h.standing == "law") lawTaken = true;
        // a regent while the heir is under age
        if (c.body.lifeYears() < L.majority) {
            h.regentYears = L.majority - c.body.lifeYears();
            for (const std::string& r : L.regent) {
                const Character* g = nullptr;
                if (r == "mother") g = w.character(c.status.mother);
                else if (r == "widow") g = w.character(dead.status.spouse);
                else
                    for (const auto& [id, o] : w.characters()) {
                        if (!o.body.alive || o.isAnimal() || o.id == c.id || o.id == dead.id || o.body.stage() == "child") continue;
                        if (r == "uncle" && !(sibling(o, dead) && o.body.sex == 'm')) continue;
                        if (r == "eldest_kin" && !kinHouse(o, dead)) continue;
                        if (!g || o.body.ageDays > g->body.ageDays) g = &o;
                    }
                if (g && g->body.alive && g->id != c.id && g->id != dead.id && g->body.stage() != "child") {
                    h.regent = g->id;
                    break;
                }
            }
        }
        // the kin council: the grown kin of the house, eldest first
        std::vector<const Character*> council;
        for (const auto& [id, o] : w.characters())
            if (o.body.alive && !o.isAnimal() && o.id != c.id && o.id != dead.id && o.body.stage() != "child" && kinHouse(o, dead)) council.push_back(&o);
        council = byAge(council);
        if (int(council.size()) > L.councilSize) council.resize(std::size_t(L.councilSize));
        double sum = 0;
        for (const Character* m : council) {
            double lean = h.standing == "law" ? CR.law : h.standing == "custom" ? CR.custom : 0.0;
            lean += c.body.lifeYears() >= L.majority ? CR.adult : CR.minor;
            if (auto it = m->relations.find(c.id); it != m->relations.end()) lean += it->second.affinity * CR.affinity + it->second.respect * CR.respect;
            lean = std::clamp(lean, -1.0, 1.0);
            h.votes.push_back({m->id, lean});
            sum += lean;
        }
        h.support = council.empty() ? (h.standing == "custom" ? 0.0 : 1.0) : std::clamp((sum / double(council.size()) + 1) / 2, 0.0, 1.0);
    }
    // the law's heir first
    std::stable_sort(out.begin(), out.end(), [](const HeirCandidate& a, const HeirCandidate& b) { return a.standing == "law" && b.standing != "law"; });
    return out;
}

namespace {

int playerOfCmd(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

void makeHead(World& w, Character& heir, const Character& dead) {
    if (heir.status.family != kNone)
        for (auto& [id, o] : w.characters())
            if (o.status.family == heir.status.family && o.status.role == "head" && o.id != heir.id) o.status.role = o.body.alive ? "member" : "kin";
    heir.status.role = "head";
    (void)dead;
}

bool handleSuccession(World& w, Command& cmd) {
    const std::string& t = cmd.type;
    if (t != "succession_take" && t != "succession_name") return false;
    if (t == "succession_name") {
        Character* head = w.character(cmd.args.value("id", kNone));
        Character* heir = w.character(cmd.args.value("heir", kNone));
        if (!head || !head->body.alive || !heir || !heir->body.alive || heir->isAnimal() || !kinHouse(*head, *heir) || heir->id == head->id) {
            cmd.result = "rejected:not_kin";
            return true;
        }
        MemoryEntry m;
        m.tick = w.now();
        m.type = "heir_named";
        m.who = {heir->id};
        m.salience = 1.0;
        w.remember(*head, m);
        w.chronicle("heir_named", {head->id, heir->id}, "chronicle.succession.named", {{"who", head->id}, {"heir", heir->id}});
        return true;
    }
    Character* dead = w.character(cmd.args.value("from", kNone));
    Character* heir = w.character(cmd.args.value("id", kNone));
    if (!dead || dead->body.alive) {
        cmd.result = "rejected:not_dead";
        return true;
    }
    Json& st = w.moduleState(kState);
    if (!st.is_object()) st = Json::object();
    const std::string key = std::to_string(dead->id);
    if (st.value("chosen", Json::object()).contains(key)) {
        cmd.result = "rejected:already_chosen";
        return true;
    }
    // the one the sim already gave the house to is a candidate too (a player leads it now)
    const auto cs = successionCandidates(w, *dead, cmd.args.value("gov", std::string()), true);
    const HeirCandidate* h = nullptr;
    for (const auto& c : cs)
        if (heir && c.id == heir->id) h = &c;
    if (!h) {
        cmd.result = "rejected:not_a_candidate";
        return true;
    }
    const SuccessionLaw L = successionLaw(w, *dead, cmd.args.value("gov", std::string()));
    if (h->standing == "council" && h->support < L.councilPass) {
        w.chronicle("succession", {dead->id, heir->id}, "chronicle.succession.council_no", {{"who", dead->id}, {"heir", heir->id}});
        cmd.result = "rejected:council_refused";
        return true;
    }
    const int player = playerOfCmd(cmd);
    std::string why;
    if (!heir->controller.isPlayer() && !switchControl(w, player, heir->id, why)) {
        cmd.result = "rejected:" + why;
        return true;
    }
    makeHead(w, *heir, *dead);
    if (h->standing == "custom") {
        // against the custom: the council takes it ill
        const double hurt = lawJson(w, *dead, cmd.args.value("gov", std::string())).value("custom_hurt", 0.15);
        for (const auto& v : h->votes)
            if (Character* m = w.character(v.who)) {
                Relation& r = m->relations[heir->id];
                r.affinity = std::max(-1.0, r.affinity - hurt);
                r.respect = std::max(-1.0, r.respect - hurt);
            }
    }
    st["chosen"][key] = heir->id;
    if (h->regent != kNone) st["regents"][std::to_string(heir->id)] = {{"regent", h->regent}, {"years", h->regentYears}, {"since", w.now()}};
    w.chronicle("succession", {dead->id, heir->id}, "chronicle.succession." + h->standing,
                {{"who", dead->id}, {"heir", heir->id}, {"regent", h->regent}});
    return true;
}

} // namespace

void installSuccession(World& w) { w.addCommandHandler(handleSuccession); }

} // namespace lr::sim
