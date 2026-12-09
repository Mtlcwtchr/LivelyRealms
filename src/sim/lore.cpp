// LR-293: the village's past in talk. See lore.hpp.

#include "sim/lore.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include "sim/ai.hpp"
#include "sim/data_fs.hpp"
#include "sim/loc.hpp"
#include "sim/rumors.hpp"
#include "sim/ways.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

const Ref* arg(const Utterance& u, const char* k) {
    auto it = u.args.find(k);
    return it == u.args.end() ? nullptr : &it->second;
}

std::string str(const Json& j, const char* k) {
    if (!j.is_object() || !j.contains(k) || !j[k].is_string()) return {};
    return j[k].get<std::string>();
}

std::map<std::string, double> numMap(const Json& j) {
    std::map<std::string, double> out;
    if (!j.is_object()) return out;
    for (auto it = j.begin(); it != j.end(); ++it)
        if (it->is_number()) out[it.key()] = it->get<double>();
    return out;
}

std::string upperFirst(std::string s) {
    if (s.empty()) return s;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (c0 < 0x80) {
        s[0] = static_cast<char>(std::toupper(c0));
        return s;
    }
    if (s.size() < 2) return s;
    const unsigned char c1 = static_cast<unsigned char>(s[1]);
    if (c0 == 0xD0 && c1 >= 0xB0 && c1 <= 0xBF) s[1] = static_cast<char>(c1 - 0x20);
    else if (c0 == 0xD1 && c1 >= 0x80 && c1 <= 0x8F) {
        s[0] = static_cast<char>(0xD0);
        s[1] = static_cast<char>(c1 + 0x20);
    } else if (c0 == 0xD1 && c1 == 0x91) {
        s[0] = static_cast<char>(0xD0);
        s[1] = static_cast<char>(0x81);
    }
    return s;
}

EntityId homeOf(const World& w, const Character& c) {
    if (c.status.settlement != kNone) return c.status.settlement;
    if (const Family* f = w.familyOf(c)) return f->settlement;
    return c.standing.at;
}

// the legends the back-story left a settlement (ways state), or null
const Json* legendsOf(const World& w, EntityId settlement) {
    const Json* s = w.moduleState("ways");
    if (!s || !s->is_object() || !s->contains("settlements")) return nullptr;
    const Json& ss = (*s)["settlements"];
    const std::string k = std::to_string(settlement);
    if (!ss.is_object() || !ss.contains(k) || !ss[k].contains("legends") || !ss[k]["legends"].is_array()) return nullptr;
    return &ss[k]["legends"];
}

int historyYears(const World& w) {
    const Json* s = w.moduleState("ways");
    return s && s->is_object() && s->contains("years") && (*s)["years"].is_number_integer() ? (*s)["years"].get<int>() : 0;
}

void applyDeltas(Character& from, EntityId to, const std::map<std::string, double>& d) {
    if (d.empty()) return;
    Relation& r = from.relations[to];
    for (const auto& [axis, v] : d)
        if (double* p = r.axis(axis)) *p = std::clamp(*p + v, -1.0, 1.0);
}

// The loc key of a legend's text: lore.legend.<event key without hist.ev.>, else .<type>.
std::string legendKey(const Loc& loc, const std::string& lang, const Json& l) {
    std::string k = str(l, "key");
    if (k.rfind("hist.ev.", 0) == 0) k = k.substr(8);
    // no dead: its own line where there is one (lore.legend.<key>.none)
    const Json& a = l.contains("args") ? l["args"] : Json();
    if (a.is_object() && a.contains("n") && a["n"].is_number() && a["n"].get<double>() <= 0.0 && !k.empty() &&
        loc.has(lang, "lore.legend." + k + ".none"))
        return "lore.legend." + k + ".none";
    if (!k.empty() && loc.has(lang, "lore.legend." + k)) return "lore.legend." + k;
    const std::string t = str(l, "type");
    if (loc.has(lang, "lore.legend." + t)) return "lore.legend." + t;
    return "lore.legend.any";
}

// A place or a house of the history as a noun of its cases: lore.place.<case> with {name}
// ("селение Воград", "селения Воград"...), its gender lore.place.g.
Json namedNoun(const Loc& loc, const std::string& lang, const std::string& base, const std::string& name) {
    Json out = Json::object();
    const Json a = Json{{"name", name.empty() ? std::string("?") : name}};
    for (const char* cs : {"nom", "gen", "dat", "acc", "ins", "pre"}) {
        const std::string k = base + "." + cs;
        out[cs] = loc.has(lang, k) ? loc.text(lang, k, a) : name;
    }
    out["g"] = loc.has(lang, base + ".g") ? loc.text(lang, base + ".g") : std::string("n");
    return out;
}

// The arguments of a legend's text in `lang`: persons declined, the village itself lore.here.
// `ours`: told by one of the legend's own village (its place reads "our village"), else by
// somebody who heard it elsewhere (LR-295: the place keeps its name).
Json legendArgs(const Loc& loc, const std::string& lang, const LoreRules& R, const Json& l, bool ours = true) {
    Json out = Json::object();
    const Json a = l.value("args", Json::object());
    for (auto it = a.begin(); it != a.end(); ++it) {
        const Json& v = *it;
        if (v.is_number() || v.is_string()) {
            out[it.key()] = v;
            continue;
        }
        if (!v.is_object()) continue;
        std::string name = str(v, lang.c_str());
        if (name.empty()) name = str(v, "en");
        if (v.contains("p")) {
            const std::string sx = str(v, "sex");
            out[it.key()] = loc.personNoun(lang, name.empty() ? std::string("?") : name, sx == "m" ? 'm' : 'f');
        } else if (v.contains("s")) {
            if (ours && v.value("here", false)) out[it.key()] = loc.noun(lang, "lore.here", "");
            else out[it.key()] = namedNoun(loc, lang, "lore.place", name);
        } else if (v.contains("d")) {
            out[it.key()] = namedNoun(loc, lang, "lore.house", name);
        } else if (v.contains("t")) {
            const std::string t = str(v, "t"), id = str(v, "id");
            if (t == "faith" || t == "culture")
                if (const std::string* rn = runtimeName(t, id, lang)) {
                    out[it.key()] = *rn;
                    continue;
                }
            auto p = R.terms.find(t);
            std::string key = p == R.terms.end() ? std::string() : p->second;
            if (const auto at = key.find("{id}"); at != std::string::npos) key.replace(at, 4, id);
            if (!key.empty() && loc.has(lang, key)) out[it.key()] = loc.noun(lang, key, "");
            else out[it.key()] = loc.noun(lang, "lore.term." + t, "");
        }
    }
    return out;
}

} // namespace

// --- rules ------------------------------------------------------------------------------

const LoreKind* LoreRules::of(const std::string& type) const {
    auto it = types.find(type);
    return it == types.end() || it->second.interest <= 0.0 ? nullptr : &it->second;
}

LoreRules LoreRules::fromJson(const Json& j) {
    LoreRules r;
    const Json pick = j.value("pick", Json::object());
    r.maxLegends = pick.value("max", r.maxLegends);
    r.perKindFirst = pick.value("per_kind_first", r.perKindFirst);
    r.perKindMax = pick.value("per_kind_max", r.perKindMax);
    r.minAge = j.value("min_age", r.minAge);
    for (const auto& b : j.value("when", Json::array()))
        if (b.is_array() && b.size() == 2 && b[0].is_number() && b[1].is_string())
            r.when.emplace_back(b[0].get<double>(), b[1].get<std::string>());
    std::sort(r.when.begin(), r.when.end());
    r.whenBeyond = j.value("when_beyond", r.whenBeyond);
    r.afterTold = numMap(j.value("after_told", Json::object()));
    const Json talks = j.value("talks", Json::object());
    for (auto it = talks.begin(); it != talks.end(); ++it) {
        if (!it->is_object()) continue;
        LoreTalk t;
        t.firstEvery = it->value("first_every", 0);
        t.after = it->value("after", true);
        t.minAge = it->value("min_age", 0);
        r.talks[it.key()] = t;
    }
    const Json types = j.value("types", Json::object());
    for (auto it = types.begin(); it != types.end(); ++it) {
        if (!it->is_object()) continue;
        LoreKind k;
        k.kind = it->value("kind", it.key());
        k.mood = it->value("mood", k.mood);
        k.interest = it->value("interest", 0.0);
        k.anyPlace = it->value("any_place", false);
        r.types[it.key()] = k;
    }
    const Json terms = j.value("terms", Json::object());
    for (auto it = terms.begin(); it != terms.end(); ++it)
        if (it->is_string()) r.terms[it.key()] = it->get<std::string>();
    const Json rum = j.value("rumor", Json::object());
    if (rum.is_object()) {
        if (rum.contains("pred") && rum["pred"].is_string()) r.rumorPred = rum["pred"].get<std::string>();
        if (rum.contains("memory") && rum["memory"].is_string()) r.heardMemory = rum["memory"].get<std::string>();
        if (rum.contains("heard_mult") && rum["heard_mult"].is_number()) r.heardMult = rum["heard_mult"].get<double>();
    }
    return r;
}

const LoreRules& loreRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<LoreRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<LoreRules>();
    if (!c.dir.empty()) {
        data::InFile f(std::filesystem::path(c.dir) / "lore.json");
        if (f) {
            try {
                *r = LoreRules::fromJson(Json::parse(f));
            } catch (const std::exception&) {
                // a broken file means no legends told; validate_content reports it
            }
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

std::vector<size_t> pickLegends(const LoreRules& r, const Json& events, const std::string& place) {
    struct Cand {
        size_t i;
        double score;
        std::string kind;
    };
    std::vector<Cand> cands;
    if (!events.is_array()) return {};
    for (size_t i = 0; i < events.size(); ++i) {
        const Json& e = events[i];
        const LoreKind* k = r.of(str(e, "type"));
        if (!k) continue;
        const bool here = e.contains("place") && e["place"].is_string() && e["place"].get<std::string>() == place;
        const bool nowhere = !e.contains("place") || e["place"].is_null();
        if (!here && !(k->anyPlace && nowhere)) continue;
        if (e.contains("known") && e["known"].is_boolean() && !e["known"].get<bool>()) continue; // a secret is no legend
        const double sig = e.contains("sig") && e["sig"].is_number() ? e["sig"].get<double>() : 0.0;
        cands.push_back({i, sig * k->interest, k->kind});
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
    std::vector<size_t> out;
    std::map<std::string, size_t> perKind;
    std::vector<bool> taken(cands.size(), false);
    // first a legend of every kind (the weightiest of it), then the weightiest of the rest
    for (int pass = 0; pass < 2; ++pass) {
        const size_t cap = pass == 0 ? r.perKindFirst : r.perKindMax;
        for (size_t c = 0; c < cands.size() && out.size() < r.maxLegends; ++c) {
            if (taken[c] || perKind[cands[c].kind] >= cap) continue;
            taken[c] = true;
            ++perKind[cands[c].kind];
            out.push_back(cands[c].i);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

double legendYears(const World& w, const Json& legend) {
    const int y = legend.contains("y") && legend["y"].is_number_integer() ? legend["y"].get<int>() : 0;
    return static_cast<double>(-y) + static_cast<double>(w.now()) / static_cast<double>(kTicksPerYear);
}

std::vector<Legend> legendsToTell(const World& w, const Character& c, const Character* other) {
    std::vector<Legend> out;
    const LoreRules& R = loreRules(w.content());
    if (R.types.empty() || !c.body.alive || c.isAnimal() || c.body.lifeYears() < R.minAge) return out;
    const EntityId home = homeOf(w, c);
    auto add = [&](EntityId sid, size_t i, bool heard, double conf, int hops) {
        const Json* ls = legendsOf(w, sid);
        if (!ls || i >= ls->size()) return;
        const Json& l = (*ls)[i];
        const LoreKind* k = R.of(str(l, "type"));
        if (!k) return;
        Legend g;
        g.settlement = sid;
        g.index = i;
        g.data = &l;
        g.kind = *k;
        g.topic = "lore:" + std::to_string(sid) + ":" + std::to_string(i);
        g.heard = heard;
        g.conf = conf;
        g.hops = hops;
        for (const auto& o : out)
            if (o.topic == g.topic) return;
        const double sig = l.contains("sig") && l["sig"].is_number() ? l["sig"].get<double>() : 0.5;
        g.weight = k->interest * sig * (heard ? R.heardMult * conf : 1.0);
        if (other && w.said().topicCount(kNone, other->id, g.topic) > 0) return; // the listener has heard it
        if (other && heard && homeOf(w, *other) == sid) return; // nobody tells a village its own story as hearsay
        out.push_back(g);
    };
    if (home != kNone)
        if (const Json* ls = legendsOf(w, home))
            for (size_t i = 0; i < ls->size(); ++i) add(home, i, false, 1.0, 0);
    // LR-295: legends of other villages the teller heard (told on the map, or word that came in)
    for (const auto& m : c.memory) {
        if (m.type != R.heardMemory || m.fact == kNone || m.source == "refuted") continue;
        EntityId sid = kNone;
        size_t i = 0;
        if (!legendOfFact(w, m.fact, sid, i) || sid == home) continue;
        add(sid, i, true, std::clamp(m.confidence, 0.0, 1.0), static_cast<int>(m.chain.size()));
    }
    // the weightiest first; among equals the one a person of this age is likelier to tell
    std::stable_sort(out.begin(), out.end(), [](const Legend& a, const Legend& b) { return a.weight > b.weight; });
    // a teller has his own favourite: the order turns by who he is, so not everybody tells the same one
    if (out.size() > 1) std::rotate(out.begin(), out.begin() + static_cast<long>(c.id % std::min<size_t>(out.size(), 3)), out.end());
    return out;
}

EntityId legendFact(World& w, EntityId settlement, size_t index) {
    Json& s = w.moduleState("ways");
    const std::string k = std::to_string(settlement);
    if (!s.is_object() || !s.contains("settlements") || !s["settlements"].contains(k)) return kNone;
    Json& ls = s["settlements"][k]["legends"];
    if (!ls.is_array() || index >= ls.size()) return kNone;
    Json& l = ls[index];
    if (l.contains("fact") && l["fact"].is_number_integer()) {
        const EntityId id = l["fact"].get<EntityId>();
        if (id != kNone && id <= static_cast<EntityId>(w.facts().size())) return id;
    }
    Fact f;
    f.pred = loreRules(w.content()).rumorPred;
    f.roles["settlement"] = settlement;
    f.tags = {"lore", "lore:" + k + ":" + std::to_string(index), "lore.type:" + str(l, "type")};
    f.outcome = "event";
    const EntityId id = w.addFact(std::move(f)).id;
    l["fact"] = id;
    return id;
}

bool legendOfFact(const World& w, EntityId fact, EntityId& settlement, size_t& index) {
    const auto& fs = w.facts();
    if (fact == kNone || fact > static_cast<EntityId>(fs.size())) return false;
    const Fact& f = fs[static_cast<size_t>(fact - 1)];
    if (f.id != fact) return false;
    for (const auto& t : f.tags) {
        if (t.rfind("lore:", 0) != 0) continue;
        const size_t c = t.find(':', 5);
        if (c == std::string::npos) return false;
        try {
            settlement = static_cast<EntityId>(std::stoull(t.substr(5, c - 5)));
            index = static_cast<size_t>(std::stoul(t.substr(c + 1)));
        } catch (...) {
            return false;
        }
        return true;
    }
    return false;
}

bool loreFirst(const World& w, const std::string& talk, int turn) {
    const LoreRules& R = loreRules(w.content());
    auto it = R.talks.find(talk);
    if (it == R.talks.end() || it->second.firstEvery <= 0) return false;
    const int n = it->second.firstEvery;
    return std::max(0, turn) % n == n - 1;
}

namespace {

bool tellLegend(World& w, Character& teller, Character& hearer, const Legend& g, const std::string& intent) {
    const LoreRules& R = loreRules(w.content());
    std::map<std::string, Ref> args;
    args["legend"] = Ref{"legend", g.settlement, std::to_string(g.index), 0.0, {}};
    if (!say(w, teller, hearer, "tell_legend", std::nullopt, Epistemic{}, "", intent, args).ok()) return false;
    w.said().record("lore", teller.id, hearer.id, g.topic, w.now());
    say(w, hearer, teller, "react_legend", std::nullopt, Epistemic{}, "", intent, args);
    // LR-295: the telling is a retelling of the legend's fact (rumours, LR-262): it goes round and
    // crosses to other villages; a hearer of another village keeps it to tell at home.
    if (const EntityId fact = legendFact(w, g.settlement, g.index); fact != kNone) {
        const RumorRules& RR = rumorRules(w.content());
        const double conf = g.heard ? g.conf * RR.decay : 1.0;
        recordRetelling(w, fact, teller.id, hearer.id, conf, g.hops + 1);
        if (homeOf(w, hearer) != g.settlement && conf >= RR.confFloor) {
            bool known = false;
            for (const auto& m : hearer.memory) known = known || (m.type == R.heardMemory && m.fact == fact);
            if (!known) {
                MemoryEntry m;
                m.type = R.heardMemory;
                m.fact = fact;
                m.source = "told";
                m.confidence = conf;
                m.who = {teller.id};
                m.chain = {teller.id};
                m.salience = 0.3;
                w.remember(hearer, std::move(m));
            }
        }
    }
    applyDeltas(hearer, teller.id, R.afterTold);
    trace(w, teller, 'D', "lore.told", {{"type", str(*g.data, "type")}, {"to", hearer.id}});
    return true;
}

} // namespace

bool talkOverLore(World& w, Character& teller, Character& hearer, const std::string& talk, int turn) {
    if (teller.id == hearer.id || hearer.isAnimal() || !hearer.body.alive) return false;
    const LoreRules& R = loreRules(w.content());
    auto t = R.talks.find(talk);
    if (t == R.talks.end() || teller.body.lifeYears() < t->second.minAge) return false;
    if (!t->second.after && !loreFirst(w, talk, turn)) return false;
    const auto ls = legendsToTell(w, teller, &hearer);
    if (ls.empty()) return false;
    return tellLegend(w, teller, hearer, ls.front(), talk);
}

int answerLore(World& w, Character& answerer, Character& asker) {
    const auto ls = legendsToTell(w, answerer, &asker);
    if (ls.empty()) return say(w, answerer, asker, "no_lore", std::nullopt, Epistemic{}, "", "ask_lore").ok() ? 1 : 0;
    const size_t before = answerer.ai.trace.size();
    if (!tellLegend(w, answerer, asker, ls.front(), "ask_lore")) return 0;
    int n = 0;
    for (size_t i = before; i < answerer.ai.trace.size(); ++i)
        n += answerer.ai.trace[i].code == "say.line" && answerer.ai.trace[i].params.value("speaker", kNone) == answerer.id;
    return std::max(1, n);
}

// --- lines --------------------------------------------------------------------------------

namespace {

const Json* legendOf(const World& w, const Ref& r) {
    if (r.kind != "legend") return nullptr;
    const Json* ls = legendsOf(w, r.id);
    if (!ls) return nullptr;
    size_t i = 0;
    try {
        i = static_cast<size_t>(std::stoul(r.key));
    } catch (...) {
        return nullptr;
    }
    return i < ls->size() ? &(*ls)[i] : nullptr;
}

std::string whenBucket(const LoreRules& R, double years) {
    for (const auto& [upTo, b] : R.when)
        if (years <= upTo) return b;
    return R.whenBeyond;
}

void addUpper(Json& args) {
    for (const char* k : {"legend", "ago"})
        if (args.contains(k) && args[k].is_string()) args[std::string(k) + "_up"] = upperFirst(args[k].get<std::string>());
}

} // namespace

void addLoreArgs(const Loc& loc, const std::string& lang, const World& w, const Utterance& u, Json& args) {
    const Ref* r = arg(u, "legend");
    const LoreRules& R = loreRules(w.content());
    if (!r || r->kind != "legend") { // a line that may ask for these without a legend: nothing raw is left
        if (!args.contains("legend") || !args["legend"].is_string()) args["legend"] = loc.text(lang, "lore.legend.any", args);
        if (!args.contains("ago") || !args["ago"].is_string())
            args["ago"] = loc.text(lang, "lore.when." + R.whenBeyond, Json{{"years", 0}});
        if (!args.contains("hero")) args["hero"] = args.value("speaker", Json());
        if (!args.contains("from")) args["from"] = loc.noun(lang, "lore.here", "");
        addUpper(args);
        return;
    }
    const Json* l = legendOf(w, *r);
    if (!l) {
        args["from"] = loc.noun(lang, "lore.here", "");
        args["legend"] = loc.text(lang, "lore.legend.any", args);
        args["ago"] = loc.text(lang, "lore.when." + R.whenBeyond, Json{{"years", 0}});
        addUpper(args);
        return;
    }
    const Character* sp = w.person(u.speaker);
    const bool ours = !sp || homeOf(w, *sp) == r->id;
    const Json la = legendArgs(loc, lang, R, *l, ours);
    // {from}: the legend's village by name (a heard legend says where it is told)
    args["from"] = loc.noun(lang, "lore.here", "");
    const Json largs = l->value("args", Json::object()); // a local: items() of a temporary is UB
    for (const auto& [k, v] : largs.items())
        if (v.is_object() && v.contains("s") && v.value("here", false)) {
            std::string nm = str(v, lang.c_str());
            if (nm.empty()) nm = str(v, "en");
            args["from"] = namedNoun(loc, lang, "lore.place", nm);
            break;
        }
    args["legend"] = loc.text(lang, legendKey(loc, lang, *l), la);
    const double years = legendYears(w, *l);
    args["ago"] = loc.text(lang, "lore.when." + whenBucket(R, years), Json{{"years", static_cast<int>(std::lround(years))}});
    if (la.contains("a")) args["hero"] = la["a"];
    addUpper(args);
}

void installLoreFacts() {
    registerFactProvider(
        "lore",
        [](ContextFacts& f, const World& w, const Utterance& u) {
            const Ref* r = arg(u, "legend");
            if (!r || r->kind != "legend") return;
            const Json* l = legendOf(w, *r);
            f.set("lore", 1.0);
            if (!l) return;
            // LR-295: told by somebody of another village, who heard it
            const Character* sp = w.person(u.speaker);
            const bool ours = !sp || homeOf(w, *sp) == r->id;
            if (!ours) f.set("lore.heard", 1.0);
            const LoreRules& R = loreRules(w.content());
            const std::string type = str(*l, "type");
            f.set("lore.type", type);
            if (const LoreKind* k = R.of(type)) {
                f.set("lore.kind", k->kind);
                f.set("lore.mood", k->mood);
            }
            f.set("lore.years", legendYears(w, *l));
            const Json a = l->value("args", Json::object());
            if (a.contains("a") && a["a"].is_object() && a["a"].contains("p")) f.set("lore.hero", 1.0);
            for (const char* p : {"place", "place2"})
                if (ours && a.contains(p) && a[p].is_object() && a[p].value("here", false)) f.set("lore.here", 1.0);
        },
        {"lore"});
}

namespace {
[[maybe_unused]] const bool kLoreFactsInstalled = (installLoreFacts(), true);
} // namespace

bool loreFactKey(const std::string& k) { return k == "lore" || k.rfind("lore.", 0) == 0; }

void sampleLoreFacts(const std::string& act, const DialogueRuleDef* target, ContextFacts& f) {
    static const std::set<std::string> acts = {"tell_legend", "react_legend"};
    if (acts.count(act)) {
        f.set("lore", 1.0);
        f.set("lore.type", "raid");
        f.set("lore.kind", "war");
        f.set("lore.mood", "alarm");
        f.set("lore.years", 80.0);
        f.set("lore.here", 1.0);
        f.set("lore.hero", 1.0);
    }
    if (!target) return;
    for (const auto& c : target->when) {
        if (!loreFactKey(c.key)) continue;
        switch (c.op) {
        case Criterion::Op::Eq:
            if (!c.values.empty()) f.set(c.key, c.values.front());
            break;
        case Criterion::Op::Has: f.set(c.key, 1.0); break;
        case Criterion::Op::Gt: f.set(c.key, c.number + 0.1); break;
        case Criterion::Op::Ge: f.set(c.key, c.number); break;
        case Criterion::Op::Lt: f.set(c.key, c.number - 0.1); break;
        case Criterion::Op::Le: f.set(c.key, c.number); break;
        case Criterion::Op::Not:
            f.str.erase(c.key);
            f.num.erase(c.key);
            f.list.erase(c.key);
            break;
        default: break;
        }
    }
}

void sampleLoreArgs(const Loc& loc, const std::string& lang, Json& args) {
    Json a = Json::object();
    a["a"] = args.value("person", args.value("listener", Json()));
    a["place"] = "Sample";
    a["place2"] = loc.noun(lang, "lore.here", "");
    a["n"] = 3;
    args["legend"] = loc.text(lang, "lore.legend.raid", a);
    args["ago"] = loc.text(lang, "lore.when.grandfathers", Json{{"years", 80}});
    args["hero"] = a["a"];
    args["from"] = namedNoun(loc, lang, "lore.place", "Sample");
    addUpper(args);
}

} // namespace lr::sim
