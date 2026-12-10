// LR-330: the roleplay scenario harness (sim/scenario.hpp, content/scenarios/README.md).

#include "sim/scenario.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <sstream>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/data_fs.hpp"
#include "sim/world_modules.hpp"
#include "sim/worldgen.hpp"

namespace lr::sim {

namespace {

constexpr int kPlayer = 1;

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::string fmtNum(double v) {
    std::ostringstream s;
    s << std::round(v * 1000.0) / 1000.0;
    return s.str();
}

bool isPerson(const Character& c) { return !c.isAnimal() && c.body.alive; }
bool isAdult(const Character& c) { return isPerson(c) && c.body.stage() != "child"; }

struct Run {
    World& w;
    const Json& sc;
    ScenarioResult& res;
    bool verbose;
    std::map<std::string, EntityId> names;            // $me, $<bind> -> character or object id
    std::map<std::string, long> tally0;               // interactionTally() at the baseline
    size_t chron0 = 0, facts0 = 0, cmds0 = 0;
    std::map<const Json*, double> base;               // a check's quantity at the baseline
    Tick tick0 = 0;
    std::string lastResult;

    void note(const std::string& s) {
        if (verbose) res.log.push_back("t" + std::to_string(w.now()) + " " + s);
    }

    // ---- names ------------------------------------------------------------
    EntityId idOf(const std::string& ref) {
        if (ref.find('.') != std::string::npos) {   // $name.home, $name.storage, ...
            const Json v = subst(ref.rfind('$', 0) == 0 ? ref : "$" + ref);
            if (!v.is_number_integer()) throw Failure(ref + " is not an entity");
            return v.get<EntityId>();
        }
        std::string name = ref.rfind('$', 0) == 0 ? ref.substr(1) : ref;
        auto it = names.find(name);
        if (it == names.end()) throw Failure("unknown name $" + name);
        return it->second;
    }
    Character& person(const std::string& ref) {
        Character* c = w.character(idOf(ref));
        if (!c) throw Failure(ref + " is not a character");
        return *c;
    }
    // "$name" or "$name.field" (home, family, settlement, spouse, storage, x, y)
    Json subst(const std::string& s) {
        if (s.empty() || s[0] != '$') return s;
        const size_t dot = s.find('.');
        const std::string name = s.substr(0, dot);
        const EntityId id = idOf(name);
        if (dot == std::string::npos) return id;
        const std::string f = s.substr(dot + 1);
        if (const WorldObject* o = w.object(id)) {
            if (f == "x") return o->pos.x;
            if (f == "y") return o->pos.y;
            throw Failure("no field ." + f + " of an object");
        }
        const Character* c = w.character(id);
        if (!c) throw Failure(name + " is gone");
        if (f == "home") return c->home;
        if (f == "family") return c->status.family;
        if (f == "settlement") return c->status.settlement;
        if (f == "spouse") return c->status.spouse;
        if (f == "x") return c->pos.x;
        if (f == "y") return c->pos.y;
        if (f == "storage") {
            const Family* fam = w.familyOf(*c);
            return fam ? fam->storage : kNone;
        }
        throw Failure("no field ." + f);
    }
    Json substAll(const Json& j) {
        if (j.is_string()) return subst(j.get<std::string>());
        if (j.is_object()) {
            Json o = Json::object();
            for (const auto& [k, v] : j.items()) o[k] = substAll(v);
            return o;
        }
        if (j.is_array()) {
            Json a = Json::array();
            for (const auto& v : j) a.push_back(substAll(v));
            return a;
        }
        return j;
    }

    // ---- picks --------------------------------------------------------------
    // {"pick": "adult|child|person|animal", "of": "$x" (same family) | "not_of": "$x",
    //  "not": ["$a", ...], "near": "$x", "sex": "m|f", "spouse": true, "children": true,
    //  "occupation": "id", "skill": "id" (the best at it), "nth": 0}
    EntityId pickCharacter(const Json& p) {
        const std::string kind = p.value("pick", std::string("adult"));
        std::vector<EntityId> excl;
        for (const auto& n : p.value("not", Json::array())) excl.push_back(idOf(n.get<std::string>()));
        const EntityId of = p.contains("of") ? person(p["of"].get<std::string>()).status.family : kNone;
        const EntityId notOf = p.contains("not_of") ? person(p["not_of"].get<std::string>()).status.family : kNone;
        std::vector<Character*> pool;
        for (auto& [id, c] : w.characters()) {
            if (kind == "animal" ? !(c.isAnimal() && c.body.alive)
                : kind == "child" ? !(isPerson(c) && c.body.stage() == "child")
                : kind == "person" ? !isPerson(c)
                                   : !isAdult(c))
                continue;
            if (std::find(excl.begin(), excl.end(), id) != excl.end()) continue;
            if (c.controller.isPlayer()) continue;
            if (of != kNone && c.status.family != of) continue;
            if (notOf != kNone && c.status.family == notOf) continue;
            if (p.contains("sex") && std::string(1, c.body.sex) != p["sex"].get<std::string>()) continue;
            if (p.value("spouse", false) && c.status.spouse == kNone) continue;
            if (p.value("children", false) && c.status.children.empty()) continue;
            if (p.contains("species") && c.species != p["species"].get<std::string>()) continue;
            if (p.contains("occupation") && c.occupation != p["occupation"].get<std::string>()) continue;
            pool.push_back(&c);
        }
        if (p.contains("near")) {
            const Vec2 at = person(p["near"].get<std::string>()).pos;
            std::stable_sort(pool.begin(), pool.end(), [&](Character* a, Character* b) { return dist(a->pos, at) < dist(b->pos, at); });
        }
        if (p.contains("skill")) {
            const std::string sk = p["skill"].get<std::string>();
            auto sv = [&](const Character* c) { auto it = c->skills.find(sk); return it == c->skills.end() ? 0.0 : it->second; };
            std::stable_sort(pool.begin(), pool.end(), [&](Character* a, Character* b) { return sv(a) > sv(b); });
        }
        const size_t nth = p.value("nth", 0);
        if (nth >= pool.size()) throw Failure("nobody fits the pick " + p.dump());
        return pool[nth]->id;
    }
    // {"object": "type", "of": "$x" (the family's), "near": "$x", "nth": 0}
    EntityId pickObject(const Json& p) {
        const std::string type = p.at("object").get<std::string>();
        const EntityId of = p.contains("of") ? person(p["of"].get<std::string>()).status.family : kNone;
        std::vector<const WorldObject*> pool;
        for (const auto& [id, o] : w.objects()) {
            if (o.type != type) continue;
            if (of != kNone && o.ownerFamily != of) continue;
            pool.push_back(&o);
        }
        if (p.contains("near")) {
            const Vec2 at = person(p["near"].get<std::string>()).pos;
            std::stable_sort(pool.begin(), pool.end(), [&](auto* a, auto* b) { return dist(a->pos, at) < dist(b->pos, at); });
        }
        const size_t nth = p.value("nth", 0);
        if (nth >= pool.size()) throw Failure("no object fits " + p.dump());
        return pool[nth]->id;
    }
    void bind(const Json& binds) {
        for (const auto& [name, p] : binds.items()) {
            names[name] = p.contains("object") ? pickObject(p) : pickCharacter(p);
            note("bind $" + name + " = " + std::to_string(names[name]));
        }
    }

    // ---- quantities -------------------------------------------------------
    const Character* who(const Json& c) {
        return &person(c.value("who", std::string("$me")));
    }
    double quantity(const Json& c) {
        if (c.contains("any")) {   // how many of the sub-checks hold (>= 1 by default: any of them)
            int n = 0;
            for (const auto& sub : c["any"]) {
                std::string said;
                if (holds(sub, quantity(sub), said)) ++n;
            }
            return n;
        }
        if (c.contains("inv")) {
            const std::string item = c["inv"].get<std::string>();
            if (c.value("who", std::string()) != "" && w.object(idOf(c["who"].get<std::string>()))) {
                const WorldObject* o = w.object(idOf(c["who"].get<std::string>()));
                auto it = o->stock.find(item);
                return it == o->stock.end() ? 0 : it->second;
            }
            return who(c)->has(item);
        }
        if (c.contains("tally")) {   // acts done since the baseline (a trailing * matches a prefix)
            std::string a = c["tally"].get<std::string>();
            const bool pre = !a.empty() && a.back() == '*';
            if (pre) a.pop_back();
            long n = 0;
            for (const auto& [k, v] : interactionTally())
                if (pre ? k.rfind(a, 0) == 0 : k == a) {
                    auto b = tally0.find(k);
                    n += v - (b == tally0.end() ? 0 : b->second);
                }
            return static_cast<double>(n);
        }
        if (c.contains("chronicle")) {   // entries whose code starts with it, since the baseline
            const std::string code = c["chronicle"].get<std::string>();
            const EntityId about = c.contains("about") ? idOf(c["about"].get<std::string>()) : kNone;
            int n = 0;
            const auto& log = w.chronicleLog();
            for (size_t i = chron0; i < log.size(); ++i) {
                if (log[i].code.rfind(code, 0) != 0) continue;
                if (about != kNone && std::find(log[i].who.begin(), log[i].who.end(), about) == log[i].who.end()) continue;
                ++n;
            }
            return n;
        }
        if (c.contains("fact")) {   // facts of that pred since the baseline; "doer"/"victim" filter
            const std::string pred = c["fact"].get<std::string>();
            int n = 0;
            const auto& fs = w.facts();
            for (size_t i = facts0; i < fs.size(); ++i) {
                if (!pred.empty() && fs[i].pred != pred) continue;
                bool okRoles = true;
                for (const char* r : {"doer", "victim"})
                    if (c.contains(r) && fs[i].role(r) != idOf(c[r].get<std::string>())) okRoles = false;
                if (c.contains("witnessed") && fs[i].witnesses.empty() == c["witnessed"].get<bool>()) okRoles = false;
                if (c.contains("settled") && fs[i].outcome.empty() == c["settled"].get<bool>()) okRoles = false;
                if (okRoles) ++n;
            }
            return n;
        }
        if (c.contains("memory")) {   // memories of that type ("" any); "who": "$x" | "any"; "about": "$y"
            const std::string type = c["memory"].get<std::string>();
            const std::string whoRef = c.value("who", std::string("any"));
            const EntityId about = c.contains("about") ? idOf(c["about"].get<std::string>()) : kNone;
            const std::string source = c.value("source", std::string());
            int n = 0;
            auto count = [&](const Character& ch) {
                for (const auto& m : ch.memory) {
                    if (m.tick < tick0) continue;
                    if (!type.empty() && m.type != type) continue;
                    if (!source.empty() && m.source != source) continue;
                    if (about != kNone && std::find(m.who.begin(), m.who.end(), about) == m.who.end()) continue;
                    ++n;
                }
            };
            if (whoRef == "any") {
                const EntityId me = names.count("me") ? names["me"] : kNone;
                for (const auto& [id, ch] : w.characters())
                    if (id != me || c.value("self", false)) count(ch);
            } else {
                count(person(whoRef));
            }
            return n;
        }
        if (c.contains("rel")) {   // a relation's value: "from" toward "to"
            const Character& from = person(c.at("from").get<std::string>());
            const EntityId to = idOf(c.at("to").get<std::string>());
            auto it = from.relations.find(to);
            if (it == from.relations.end()) return 0.0;
            const std::string k = c["rel"].get<std::string>();
            const Relation& r = it->second;
            if (k == "familiarity") return r.familiarity;
            if (k == "trust") return r.trust;
            if (k == "affinity") return r.affinity;
            if (k == "fear") return r.fear;
            if (k == "debt") return r.debt;
            if (k == "enmity") return r.enmity;
            if (k == "respect") return r.respect;
            if (k == "attraction") return r.attraction;
            throw Failure("unknown relation " + k);
        }
        if (c.contains("skill")) {
            const Character* ch = who(c);
            auto it = ch->skills.find(c["skill"].get<std::string>());
            return it == ch->skills.end() ? 0.0 : it->second;
        }
        if (c.contains("need")) return who(c)->need(c["need"].get<std::string>());
        if (c.contains("health")) return person(c["health"].get<std::string>()).body.health;
        if (c.contains("alive")) {
            const Character* ch = w.character(idOf(c["alive"].get<std::string>()));
            return ch && ch->body.alive ? 1 : 0;
        }
        if (c.contains("cmd")) {   // commands of that type applied since the baseline, by result prefix
            const std::string type = c["cmd"].get<std::string>();
            const std::string pre = c.value("result", std::string("ok"));
            int n = 0;
            const auto& log = w.commandLog();
            for (size_t i = cmds0; i < log.size(); ++i)
                if (log[i].type == type && log[i].result.rfind(pre, 0) == 0) ++n;
            return n;
        }
        if (c.contains("json")) {   // a JSON pointer into a person's state ("who") or the world's ("world": true)
            Json root;
            if (c.contains("module")) {   // a higher layer's saved state (rites, realm, gov, rumors, ...)
                const Json* m = static_cast<const World&>(w).moduleState(c["module"].get<std::string>());
                if (m) root = *m;
            } else if (c.value("world", false)) {
                root = w.toJson();
            } else {
                to_json(root, *who(c));
            }
            const Json::json_pointer ptr(c["json"].get<std::string>());
            if (!root.contains(ptr)) return 0.0;
            const Json& v = root[ptr];
            if (c.contains("equals")) return v == c["equals"] ? 1 : 0;
            if (v.is_number()) return v.get<double>();
            if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
            if (v.is_array() || v.is_object()) return static_cast<double>(v.size());
            if (v.is_string()) return v.get<std::string>().empty() ? 0 : 1;
            return 0.0;
        }
        throw Failure("unknown check " + c.dump());
    }
    // ops: >= <= > < == != (default ">=": 1), "rise"/"fall": against the baseline,
    // "delta>=": n against the baseline
    bool holds(const Json& c, double v, std::string& said) {
        said = fmtNum(v);
        auto b = base.find(&c);
        const double b0 = b == base.end() ? 0.0 : b->second;
        bool any = false, ok = true;
        auto num = [&](const char* k) { return c[k].get<double>(); };
        if (c.contains(">=")) any = true, ok = ok && v >= num(">=");
        if (c.contains("<=")) any = true, ok = ok && v <= num("<=");
        if (c.contains(">")) any = true, ok = ok && v > num(">");
        if (c.contains("<")) any = true, ok = ok && v < num("<");
        if (c.contains("==")) any = true, ok = ok && std::abs(v - num("==")) < 1e-9;
        if (c.contains("!=")) any = true, ok = ok && std::abs(v - num("!=")) >= 1e-9;
        if (c.value("rise", false)) any = true, ok = ok && v > b0 + 1e-9, said += " (was " + fmtNum(b0) + ")";
        if (c.value("fall", false)) any = true, ok = ok && v < b0 - 1e-9, said += " (was " + fmtNum(b0) + ")";
        if (c.contains("delta>=")) any = true, ok = ok && v - b0 >= num("delta>=") - 1e-9, said += " (was " + fmtNum(b0) + ")";
        if (c.contains("delta<=")) any = true, ok = ok && v - b0 <= num("delta<=") + 1e-9, said += " (was " + fmtNum(b0) + ")";
        if (!any) ok = v >= 1.0;
        return ok;
    }
    // The first check of the list that does not hold, as text; "" when all hold.
    std::string failing(const Json& checks) {
        for (const auto& c : checks) {
            std::string said;
            if (!holds(c, quantity(c), said)) {
                Json shown = c;
                shown.erase("_doc");
                return shown.dump() + " = " + said;
            }
        }
        return {};
    }
    void baseline(const Json& steps) {
        tally0 = interactionTally();
        chron0 = w.chronicleLog().size();
        facts0 = w.facts().size();
        cmds0 = w.commandLog().size();
        tick0 = w.now();
        // every check's quantity now, for rise / fall / delta (the parts of an "any" too)
        std::function<void(const Json&)> keep = [&](const Json& c) {
            try {
                base[&c] = quantity(c);
            } catch (const Failure&) {
                base[&c] = 0.0;   // a name bound later
            }
            if (c.contains("any"))
                for (const auto& sub : c["any"]) keep(sub);
        };
        std::function<void(const Json&)> walk = [&](const Json& j) {
            if (j.is_array()) {
                for (const auto& e : j) walk(e);
            } else if (j.is_object()) {
                for (const char* k : {"expect", "until"})
                    if (j.contains(k))
                        for (const auto& c : j[k]) keep(c);
            }
        };
        walk(steps);
    }

    // ---- steps ------------------------------------------------------------
    void command(const Json& s) {
        Command cmd;
        cmd.source = "player:" + std::to_string(kPlayer);
        cmd.type = s.at("do").get<std::string>();
        cmd.args = substAll(s.value("args", Json::object()));
        if (!cmd.args.contains("id") && names.count("me")) cmd.args["id"] = names["me"];
        cmd.args["player"] = kPlayer;
        const Command done = w.applyNow(cmd);
        lastResult = done.result;
        note(cmd.type + " " + cmd.args.dump() + " -> " + done.result);
        if (s.contains("result")) {
            const std::string want = s["result"].get<std::string>();
            if (done.result.rfind(want, 0) != 0)
                throw Failure("command " + cmd.type + " " + s.value("args", Json::object()).dump() + ": result '" +
                              done.result + "', want '" + want + "'");
        }
    }
    void give(const Json& g) {
        const EntityId id = idOf(g.value("who", std::string("$me")));
        for (const auto& [item, n] : g.at("items").items()) {
            if (WorldObject* o = w.object(id)) o->stock[item] += n.get<int>();
            else if (Character* c = w.character(id)) c->inventory[item] += n.get<int>();
            else throw Failure("give: no such entity");
        }
    }
    // put $who next to $to (m metres off) - a setup move, not a walk
    void put(const Json& p) {
        Character& c = person(p.value("who", std::string("$me")));
        const EntityId to = idOf(p.at("near").get<std::string>());
        Vec2 at;
        if (const WorldObject* o = w.object(to)) at = o->pos;
        else at = person(p["near"].get<std::string>()).pos;
        const double m = p.value("m", 1.5);
        c.pos = {at.x + m, at.y};
        if (c.ai.goal.valid()) dropGoal(w, c, "scenario_put", false);
    }
    void setRel(const Json& r) {
        Character& from = person(r.at("from").get<std::string>());
        Relation& rel = from.relations[idOf(r.at("to").get<std::string>())];
        for (const auto& [k, v] : r.items()) {
            const double x = v.is_number() ? v.get<double>() : 0.0;
            if (k == "familiarity") rel.familiarity = x;
            else if (k == "trust") rel.trust = x;
            else if (k == "affinity") rel.affinity = x;
            else if (k == "fear") rel.fear = x;
            else if (k == "debt") rel.debt = x;
            else if (k == "enmity") rel.enmity = x;
            else if (k == "respect") rel.respect = x;
        }
    }
    void runTicks(Tick n) {
        for (Tick i = 0; i < n; ++i) w.step();
    }
    void until(const Json& s) {
        const double hours = s.value("within_hours", 6.0);
        const Tick limit = std::max<Tick>(1, static_cast<Tick>(std::ceil(hours * kTicksPerDay / 24.0)));
        const Tick every = std::max<Tick>(1, s.value("every", 1));
        std::string why = failing(s["until"]);
        const Json each = s.value("each", Json::array());   // steps done before every wait (answer an ask, keep close)
        for (Tick t = 0; !why.empty() && t < limit; t += every) {
            const bool was = verbose;
            verbose = false;
            for (const auto& e : each) step(e);
            verbose = was;
            runTicks(every);
            why = failing(s["until"]);
        }
        if (!why.empty()) throw Failure("not within " + fmtNum(hours) + " h: " + why);
        note("until ok");
    }
    void step(const Json& s) {
        if (s.contains("do")) command(s);
        else if (s.contains("run_ticks")) runTicks(s["run_ticks"].get<Tick>());
        else if (s.contains("run_hours")) runTicks(static_cast<Tick>(std::lround(s["run_hours"].get<double>() * kTicksPerDay / 24.0)));
        else if (s.contains("until")) until(s);
        else if (s.contains("expect")) {
            if (const std::string why = failing(s["expect"]); !why.empty()) throw Failure("expect: " + why);
            note("expect ok");
        } else if (s.contains("give")) give(s["give"]);
        else if (s.contains("put")) put(s["put"]);
        else if (s.contains("rel")) setRel(s["rel"]);
        else if (s.contains("bind")) bind(s["bind"]);
        else if (s.contains("set_need")) {
            Character& c = person(s["set_need"].value("who", std::string("$me")));
            for (const auto& [k, v] : s["set_need"].items())
                if (v.is_number()) c.needs[k] = v.get<double>();
        } else if (s.contains("set_body")) {   // health, fatigue
            Character& c = person(s["set_body"].value("who", std::string("$me")));
            if (s["set_body"].contains("health")) c.body.health = s["set_body"]["health"].get<double>();
            if (s["set_body"].contains("fatigue")) c.body.fatigue = s["set_body"]["fatigue"].get<double>();
        } else if (s.contains("die")) {   // a death by a cause, as the sim's own deaths: the chronicle's hooks follow
            Character& c = person(s["die"].value("who", std::string("$me")));
            if (c.body.alive) {
                c.body.alive = false;
                c.body.health = 0.0;
                c.body.causeOfDeath = s["die"].value("cause", std::string("old_age"));
                w.chronicle("death", {c.id}, "chronicle.death", {{"who", c.id}, {"cause", c.body.causeOfDeath}});
            }
        } else if (s.contains("set_skill")) {
            Character& c = person(s["set_skill"].value("who", std::string("$me")));
            for (const auto& [k, v] : s["set_skill"].items())
                if (v.is_number()) c.skills[k] = v.get<double>();
        } else if (s.contains("set_trait")) {
            Character& c = person(s["set_trait"].value("who", std::string("$me")));
            const std::string t = s["set_trait"].at("trait").get<std::string>();
            if (std::find(c.traits.begin(), c.traits.end(), t) == c.traits.end()) c.traits.push_back(t);
        } else if (s.contains("dump_tally")) {   // the acts done since the baseline (a prefix filters)
            const std::string pre = s["dump_tally"].is_string() ? s["dump_tally"].get<std::string>() : std::string();
            std::string text;
            for (const auto& [k, v] : interactionTally()) {
                auto b = tally0.find(k);
                const long d = v - (b == tally0.end() ? 0 : b->second);
                if (d > 0 && k.rfind(pre, 0) == 0) text += k + ":" + std::to_string(d) + " ";
            }
            res.log.push_back("t" + std::to_string(w.now()) + " tally " + text.substr(0, 1500));
        } else if (s.contains("dump")) {   // a scenario author's look: a JSON pointer into a state, to the log
            Json root;
            if (s.contains("module")) {
                const Json* m = static_cast<const World&>(w).moduleState(s["module"].get<std::string>());
                if (m) root = *m;
            } else if (s.value("world", false)) {
                root = w.toJson();
            } else {
                to_json(root, person(s.value("who", std::string("$me"))));
            }
            const Json::json_pointer ptr(s["dump"].get<std::string>());
            const std::string text = root.contains(ptr) ? root[ptr].dump() : std::string("(none)");
            res.log.push_back("t" + std::to_string(w.now()) + " dump " + s["dump"].get<std::string>() + " = " +
                              text.substr(0, s.value("max", 1500)));
        } else if (s.contains("_doc") && s.size() == 1) {
            // a comment line among the steps
        } else {
            throw Failure("unknown step " + s.dump());
        }
    }

    void start() {
        const Json& st = sc.value("start", Json::object());
        Command cmd;
        cmd.source = "player:" + std::to_string(kPlayer);
        cmd.args["player"] = kPlayer;
        if (st.contains("backstory")) {
            cmd.type = "start_backstory";
            cmd.args["backstory"] = st["backstory"];
            if (st.contains("sex")) cmd.args["sex"] = st["sex"];
        } else {
            cmd.type = "take_control";
            cmd.args["id"] = pickCharacter(st.value("take", Json::object()));
        }
        const Command done = w.applyNow(cmd);
        if (done.result.rfind("ok", 0) != 0) throw Failure("start: " + cmd.type + " -> " + done.result);
        Character* me = nullptr;
        for (auto& [id, c] : w.characters())
            if (c.controller.isPlayer() && c.controller.playerId == kPlayer) me = &c;
        if (!me) throw Failure("start: the player controls nobody");
        names["me"] = me->id;
        note("start " + cmd.type + " -> $me = " + std::to_string(me->id) + " " + me->name);
    }
};

} // namespace

ScenarioResult runScenario(const Content& content, const Json& sc, const ScenarioOptions& opt) {
    ScenarioResult res;
    res.id = sc.value("id", std::string("?"));
    res.file = sc.value("_file", std::string());
    if (sc.contains("known_failure")) res.jira = sc["known_failure"].value("jira", std::string());
    const auto t0 = std::chrono::steady_clock::now();
    bool passed = false;
    try {
        std::string worldFile = sc.value("world", std::string("content/sim/test_world.json"));
        if (!opt.sourceDir.empty() && !std::filesystem::path(worldFile).is_absolute())
            worldFile = (std::filesystem::path(opt.sourceDir) / worldFile).string();
        Json cfg = loadJsonFile(worldFile);
        data::mergeJson(cfg, modules::worldCfg());   // LR-296: the modules' world options, as the runner
        if (sc.contains("world_cfg")) data::mergeJson(cfg, sc["world_cfg"]);
        World w = makeTestWorld(content, cfg, sc.value("seed", 7ULL));
        installAi(w);
        Run r{w, sc, res, opt.verbose};
        if (sc.contains("warmup_hours")) r.runTicks(static_cast<Tick>(std::lround(sc["warmup_hours"].get<double>() * kTicksPerDay / 24.0)));
        r.start();
        if (sc.contains("bind")) r.bind(sc["bind"]);
        for (const auto& s : sc.value("setup", Json::array())) r.step(s);
        const Json& steps = sc.at("steps");
        r.baseline(steps);
        try {
            for (size_t i = 0; i < steps.size(); ++i) {
                try {
                    r.step(steps[i]);
                } catch (const Failure& f) {
                    throw Failure("step " + std::to_string(i + 1) + ": " + f.what());
                }
            }
            passed = true;
        } catch (const Failure& f) {
            res.why = f.what();
        }
        res.ticks = w.now() - r.tick0;
    } catch (const std::exception& e) {
        res.status = "error";
        res.why = std::string("setup: ") + e.what();
    }
    res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (res.status == "error") return res;   // a broken scenario is never an expected failure
    const bool known = sc.contains("known_failure");
    res.status = passed ? (known ? "xpass" : "pass") : (known ? "xfail" : "fail");
    return res;
}

std::vector<Json> loadScenarios(const std::string& path, const std::string& only) {
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    if (fs::is_directory(path)) {
        for (const auto& e : fs::directory_iterator(path))
            if (e.is_regular_file() && e.path().extension() == ".json") files.push_back(e.path().string());
        std::sort(files.begin(), files.end());
    } else {
        files.push_back(path);
    }
    std::vector<Json> out;
    for (const auto& f : files) {
        Json j = loadJsonFile(f);
        std::vector<Json> list;
        if (j.is_object() && j.contains("scenarios")) for (const auto& s : j["scenarios"]) list.push_back(s);
        else list.push_back(j);
        for (auto& s : list) {
            if (!only.empty() && s.value("id", std::string()) != only) continue;
            s["_file"] = fs::path(f).filename().string();
            out.push_back(std::move(s));
        }
    }
    return out;
}

} // namespace lr::sim
