// LR-283 (F7 of epic LR-275): taking things apart, "someone else's" and trophies.
// See sim/craft/salvage.hpp.
#include "sim/craft/salvage.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

namespace lr::sim::craft {

namespace {

double clamp01(double v) { return std::min(1.0, std::max(0.0, v)); }
bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

const SalvageRules& R(const CraftData& d) { return d.salvage; }

std::string facingOf(const CraftData& d, const std::string& surface) {
    const SurfaceDef* s = d.parts.surface(surface);
    return s ? s->facing : "";
}

std::vector<int> childrenOf(const Assembly& a, int id) {
    std::vector<int> c;
    for (const auto& p : a.parts)
        if (p.parent == id) c.push_back(p.id);
    return c;
}

std::set<int> subtree(const Assembly& a, int id) {
    std::set<int> s{id};
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& p : a.parts)
            if (p.parent >= 0 && s.count(p.parent) && !s.count(p.id)) {
                s.insert(p.id);
                grew = true;
            }
    }
    return s;
}

int rootId(const Assembly& a) { return a.parts.empty() ? 0 : a.parts.front().id; }

// Is the part the root of a whole thing grafted in (its parent is not of its graft)?
bool graftRoot(const Assembly& a, const Part& p) {
    if (p.thing == 0 || p.parent < 0) return false;
    const Part* up = a.part(p.parent);
    return !up || up->thing != p.thing;
}

// The subtree of `id` as a thing of its own: ids renumbered, the root free, the graft
// it was (if any) unwrapped one level.
Assembly extract(const CraftData& d, const Assembly& a, int id) {
    Assembly out;
    const Part* top = a.part(id);
    if (!top) return out;
    const std::set<int> ids = subtree(a, id);
    const int baseDepth = top->depth;
    const int ownThing = top->thing;
    std::map<int, int> re;
    std::map<int, int> things;
    // keep the tree order (parents before children): a.parts is in that order already
    for (const auto& p : a.parts)
        if (ids.count(p.id)) re[p.id] = out.nextId++;
    for (const auto& p : a.parts) {
        if (!ids.count(p.id)) continue;
        Part c = p;
        c.id = re[p.id];
        if (p.id == id) {
            c.parent = -1;
            c.onSurface.clear();
            c.onPoint.clear();
            c.pattern.clear();
            c.joint = 1.0;
            c.binder.clear();
        } else {
            c.parent = re.count(p.parent) ? re[p.parent] : re[id];
        }
        c.depth = std::max(0, p.depth - baseDepth);
        if (c.depth == 0 || p.thing == ownThing) c.thing = 0;
        else {
            if (!things.count(p.thing)) things[p.thing] = out.nextThing++;
            c.thing = things[p.thing];
        }
        out.parts.push_back(std::move(c));
    }
    const Part& r = out.parts.front();
    out.q = r.q;
    out.maker = a.maker;
    out.origin = r.origin.empty() ? a.origin : r.origin;
    out.owner = r.owner.empty() ? a.owner : r.owner;
    recognizeAssembly(d, out);
    return out;
}

void dropSubtree(Assembly& a, int id) {
    const std::set<int> ids = subtree(a, id);
    a.parts.erase(std::remove_if(a.parts.begin(), a.parts.end(), [&](const Part& p) { return ids.count(p.id) > 0; }),
                  a.parts.end());
}

// Free size params per kind shape, scaled together to fit a mass.
std::vector<std::string> freeParams(const PartKindDef& k) {
    const std::string& s = k.shape;
    if (s == "sheet" || s == "plate") return {"length", "width"};
    if (s == "cord" || s == "rod" || s == "band") return {"length"};
    if (s == "loose") return {"volume"};
    if (s == "spike") return {"length"};
    if (s == "shell") return {"girth", "height"};
    if (s == "vessel") return {"radius", "height"};
    if (s == "block") return {"length", "width", "height"};
    return {"radius"};
}

// A part of `kind` in `material` whose mass is at most `target` (the largest that fits);
// more than one instance when one at its largest is still lighter. false = too little
// material for the smallest piece (it is lost as scraps).
bool partOfMass(const CraftData& d, Part& p, const std::string& kind, double target,
                const std::map<std::string, double>& fixed) {
    const PartKindDef* k = d.parts.kind(kind);
    if (!k || target <= 0.0) return false;
    p.kind = kind;
    p.size.clear();
    for (const auto& [n, sp] : k->size) p.size[n] = sp.dflt;
    for (const auto& [n, v] : fixed)
        if (k->size.count(n)) p.size[n] = std::clamp(v, k->size.at(n).lo, k->size.at(n).hi);
    const std::vector<std::string> fp = freeParams(*k);
    auto setScale = [&](double s) {
        for (const auto& n : fp)
            if (k->size.count(n)) {
                const SizeParam& sp = k->size.at(n);
                p.size[n] = std::clamp(sp.dflt * s, sp.lo, sp.hi);
            }
    };
    p.count = 1;
    auto mass = [&]() { return partMassKg(d, p); };
    setScale(1e-6);
    if (mass() > target) return false;
    setScale(1e6);
    const double big = mass();
    if (big <= target) { // many of the largest piece
        p.count = std::max(1, static_cast<int>(std::floor(target / std::max(1e-12, big))));
        return true;
    }
    double lo = 1e-6, hi = 1e6;
    for (int i = 0; i < 80; ++i) {
        const double mid = std::sqrt(lo * hi);
        setScale(mid);
        if (mass() <= target) lo = mid;
        else hi = mid;
    }
    setScale(lo);
    return mass() <= target * (1.0 + 1e-9);
}

struct Work {
    const CraftData& d;
    double q;
    Roll* roll;
    SalvageResult* res;
    double draw() { return roll ? roll->next() : 0.5; }
};

// Detach one part (and what hangs on it) from `a` into the freed list.
void detach(Work& w, Assembly& a, int id) {
    const SalvageCfg& c = R(w.d).salvage;
    const Part* p = a.part(id);
    if (!p) return;
    const double joint = p->joint;
    if (!p->binder.empty()) w.res->lost.push_back(p->binder);
    Assembly f = extract(w.d, a, id);
    dropSubtree(a, id);
    w.res->time += c.timePerPart;
    Part& r = f.parts.front();
    if (r.count > 1) {
        const double keep = c.countKeepLo + (c.countKeepHi - c.countKeepLo) * w.q;
        int n = 0;
        if (w.roll) {
            for (int i = 0; i < r.count; ++i) n += w.draw() < keep ? 1 : 0;
        } else {
            n = static_cast<int>(std::floor(r.count * keep + 1e-9));
        }
        if (n < r.count) w.res->lost.push_back(r.material);
        r.count = n;
        if (n <= 0) {
            if (f.parts.size() == 1) return; // every instance broke
            r.count = 1;
        }
    }
    // torn off a strong joint by a poor hand: the piece chips
    const double chip = c.chipChance * joint * (1.0 - w.q);
    if (!c.chipFlaw.empty() && (w.roll ? w.draw() < chip : chip >= 0.5) && !has(r.flaws, c.chipFlaw))
        r.flaws.push_back(c.chipFlaw);
    recognizeAssembly(w.d, f);
    w.res->freed.push_back(std::move(f));
}

// Strip layer `li` of part `id` of `a`: it comes off as a piece of its material, or is lost.
void strip(Work& w, Assembly& a, int id, int li) {
    const SalvageCfg& c = R(w.d).salvage;
    Part* p = a.part(id);
    if (!p || li < 0 || li >= static_cast<int>(p->layers.size())) return;
    const PartLayer l = p->layers[static_cast<size_t>(li)];
    const double m = layerMassKg(w.d, *p, l);
    const std::string owner = p->owner;
    p->layers.erase(p->layers.begin() + li);
    w.res->time += c.timePerLayer;
    auto it = c.layers.find(l.kind);
    const LayerSalvageDef* def = it == c.layers.end() ? nullptr : &it->second;
    bool lost = !def || def->kind.empty() || def->keep <= 0.0;
    if (!lost && !def->lostTags.empty() && materialTagged(w.d, l.material, def->lostTags)) lost = true;
    if (!lost && !def->keepTags.empty() && !materialTagged(w.d, l.material, def->keepTags)) lost = true;
    if (lost) {
        w.res->lost.push_back(l.material);
        return;
    }
    const double keep = def->keep * (c.qFloor + (1.0 - c.qFloor) * w.q);
    Piece pc;
    pc.kind = def->kind;
    pc.material = l.material;
    pc.q = l.q;
    pc.origin = l.origin;
    pc.story = l.story;
    pc.owner = owner;
    pc.flaws = l.flaws;
    Part np = partFrom(w.d, pc, "");
    std::map<std::string, double> fixed;
    if (l.thick > 0.0) fixed["thick"] = l.thick;
    if (!partOfMass(w.d, np, def->kind, m * keep, fixed)) {
        w.res->lost.push_back(l.material);
        return;
    }
    np.treated = l.treated;
    if (const PartKindDef* k = w.d.parts.kind(np.kind))
        for (const auto& r : k->roles) {
            np.role = r;
            break;
        }
    Assembly f;
    np.id = f.nextId++;
    np.parent = -1;
    f.parts.push_back(np);
    f.q = np.q;
    f.origin = np.origin;
    f.owner = owner;
    recognizeAssembly(w.d, f);
    w.res->freed.push_back(std::move(f));
}

void stripAll(Work& w, Assembly& a, int id) {
    while (true) {
        const Part* p = a.part(id);
        if (!p || p->layers.empty()) return;
        strip(w, a, id, static_cast<int>(p->layers.size()) - 1);
    }
}

// Take the thing apart: grafted things come off whole, own parts leaf first and bare.
void dismantle(Work& w, Assembly& a) {
    for (int guard = 0; guard < 512 && a.parts.size() > 1; ++guard) {
        int pick = 0;
        for (const auto& p : a.parts)
            if (graftRoot(a, p)) {
                pick = p.id;
                break;
            }
        if (!pick)
            for (auto it = a.parts.rbegin(); it != a.parts.rend(); ++it)
                if (it->parent >= 0 && childrenOf(a, it->id).empty()) {
                    pick = it->id;
                    break;
                }
        if (!pick) break;
        const bool whole = graftRoot(a, *a.part(pick));
        const size_t before = w.res->freed.size();
        detach(w, a, pick);
        if (!whole && w.res->freed.size() > before) {
            Assembly f = std::move(w.res->freed.back());
            w.res->freed.pop_back();
            stripAll(w, f, rootId(f));
            recognizeAssembly(w.d, f);
            w.res->freed.push_back(std::move(f));
        }
    }
    if (a.parts.empty()) return;
    stripAll(w, a, rootId(a));
    recognizeAssembly(w.d, a);
    w.res->freed.push_back(a);
    a = Assembly{};
}

SalvageResult doSalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, double q, Roll* roll) {
    SalvageResult res;
    res.reason = checkSalvage(d, a, in, &res.reasonArg);
    if (!res.reason.empty()) return res;
    res.q = q;
    res.massIn = assemblyMass(d, a);
    res.time = R(d).salvage.time;
    Work w{d, q, roll, &res};
    Assembly cur = a;
    const int target = in.part == 0 ? rootId(a) : in.part;
    if (in.all) dismantle(w, cur);
    else if (in.layer >= 0) strip(w, cur, target, in.layer);
    else detach(w, cur, target);
    if (!cur.parts.empty()) {
        const double n = static_cast<double>(cur.history.size()) + 1.0;
        cur.q = clamp01((cur.q * n + 0.5 * q) / (n + 0.5));
        cur.history.push_back("salvage");
        recognizeAssembly(d, cur);
    }
    res.rest = std::move(cur);
    double out = res.rest.parts.empty() ? 0.0 : assemblyMass(d, res.rest);
    for (const auto& f : res.freed) out += assemblyMass(d, f);
    res.massOut = out;
    return res;
}

} // namespace

std::string checkSalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, std::string* arg) {
    if (!d.parts.loaded || !R(d).loaded) return "no_pattern_match";
    if (a.parts.empty()) return "nothing_left";
    const int target = in.part == 0 ? rootId(a) : in.part;
    const Part* p = a.part(target);
    if (!p) {
        if (arg) *arg = std::to_string(in.part);
        return "no_part";
    }
    if (in.all) {
        if (a.parts.size() == 1 && p->layers.empty()) return "nothing_left";
        return "";
    }
    if (in.layer >= 0) {
        if (in.layer >= static_cast<int>(p->layers.size())) return "no_layer";
        return "";
    }
    if (target == rootId(a)) return "is_root";
    return "";
}

SalvageResult applySalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, double q) {
    return doSalvage(d, a, in, clamp01(q), nullptr);
}

SalvageResult runSalvage(const CraftData& d, const Assembly& a, const SalvageInput& in, const Actor& actor,
                         std::uint64_t seed, std::uint64_t tick, int stepNo) {
    const SalvageCfg& c = R(d).salvage;
    Roll roll(seed, actor.id, tick, static_cast<std::uint64_t>(stepNo) + 0x5A1Full);
    auto sk = actor.skills.find(c.skill);
    const double skill = sk == actor.skills.end() ? d.cfg.novice : sk->second;
    const double q = clamp01(c.qBase + c.qSkill * skill + c.qNoise * (roll.next() - 0.5));
    SalvageResult res = doSalvage(d, a, in, q, &roll);
    if (res.reason.empty()) res.skillXp[c.skill] = c.xp * (1.0 - std::min(1.0, skill));
    return res;
}

bool isBarePiece(const Assembly& a) { return a.parts.size() == 1 && a.parts.front().layers.empty(); }

Piece pieceOfPart(const CraftData& d, const Part& p) {
    Piece pc;
    pc.kind = p.kind;
    pc.material = p.material;
    pc.size = p.size;
    pc.q = p.q;
    pc.count = std::max(1, p.count);
    pc.zone = p.zone;
    pc.origin = p.origin;
    pc.story = p.story;
    pc.flaws = p.flaws;
    pc.owner = reworked(d, p) ? "" : p.owner;
    return pc;
}

// --- someone else's ---------------------------------------------------------------

bool reworked(const CraftData& d, const Part& p) {
    const ForeignCfg& f = R(d).foreign;
    int reshapes = 0;
    for (const auto& t : p.treated) {
        const TransformDef* td = d.parts.transform(t);
        if (!td) continue;
        if (has(f.erasedBy, td->cls)) return true;
        if (td->cls == "reshape") ++reshapes;
    }
    return f.reshapeSteps > 0 && reshapes >= f.reshapeSteps;
}

std::vector<ForeignMark> foreignMarks(const CraftData& d, const Assembly& a, const std::string& who) {
    std::vector<ForeignMark> out;
    for (const auto& p : a.parts)
        if (!p.owner.empty() && p.owner != who && !reworked(d, p)) out.push_back({p.id, p.owner});
    return out;
}

void claimParts(Assembly& a, const std::string& owner) {
    for (auto& p : a.parts)
        if (p.owner.empty()) p.owner = owner;
    if (a.owner.empty()) a.owner = owner;
}

// --- trophies -----------------------------------------------------------------------

namespace {

bool wildMaterial(const CraftData& d, const std::string& mat) {
    return materialTagged(d, mat, {"animal", "monster_part"});
}

std::string storyOr(const std::map<std::string, std::string>& s, const char* k, const std::string& dflt) {
    auto it = s.find(k);
    return it == s.end() || it->second.empty() ? dflt : it->second;
}

double creatureWeight(const CraftData& d, const std::string& creature) {
    const CreatureDef* c = R(d).creature(creature);
    return c ? c->trophy : 1.0;
}

double pieceWeight(const TrophyCfg& t, const std::string& piece) {
    auto it = t.parts.find(piece);
    if (it != t.parts.end()) return it->second;
    auto any = t.parts.find("*");
    return any == t.parts.end() ? 1.0 : any->second;
}

} // namespace

std::vector<TrophyMark> trophyMarks(const CraftData& d, const Assembly& a) {
    std::vector<TrophyMark> out;
    const bool rules = R(d).loaded;
    const TrophyCfg& t = R(d).trophy;
    auto vis = [&](const std::string& surface) { return facingOf(d, surface) == "in" ? t.hidden : 1.0; };
    auto one = [&](int part, int layer, const std::string& origin, const std::map<std::string, std::string>& story,
                   const std::string& material, double n, const std::string& surface) {
        const std::string creature = storyOr(story, "kind", origin);
        if (creature.empty()) return;
        TrophyMark m;
        m.part = part;
        m.layer = layer;
        m.creature = creature;
        m.story = story;
        if (!rules) {
            if (!wildMaterial(d, material)) return;
            m.weight = n;
        } else {
            auto mp = t.materials.find(material);
            m.piece = storyOr(story, "piece", mp == t.materials.end() ? "" : mp->second);
            if (m.piece.empty() && !wildMaterial(d, material)) return;
            const double base = story.empty() && m.piece.empty() ? t.legacy : pieceWeight(t, m.piece);
            m.weight = base * creatureWeight(d, creature) * n * vis(surface) * (layer >= 0 ? t.layer : 1.0);
        }
        if (m.weight > 0.0) out.push_back(std::move(m));
    };
    for (const auto& p : a.parts) {
        one(p.id, -1, p.origin, p.story, p.material, std::max(1, p.count), p.onSurface);
        for (size_t i = 0; i < p.layers.size(); ++i) {
            const PartLayer& l = p.layers[i];
            one(p.id, static_cast<int>(i), l.origin, l.story, l.material, 1.0, l.surface);
        }
    }
    return out;
}

double trophyScore(const CraftData& d, const Assembly& a) {
    double s = 0.0;
    for (const auto& m : trophyMarks(d, a)) s += m.weight;
    return s;
}

double trophyRegard(const CraftData& d, const Assembly& a, const std::string& culture, const std::string& faith) {
    if (!R(d).loaded) return 0.0;
    double v = 0.0;
    for (const auto& m : trophyMarks(d, a)) {
        const CreatureDef* c = R(d).creature(m.creature);
        for (const auto& r : R(d).regard) {
            if (r.culture.empty() && r.faith.empty()) continue;
            if (!r.culture.empty() && r.culture != culture) continue;
            if (!r.faith.empty() && r.faith != faith) continue;
            if (!r.parts.empty() && !has(r.parts, m.piece)) continue;
            if (!r.creatureTags.empty()) {
                bool hit = false;
                if (c)
                    for (const auto& tg : c->tags) hit = hit || has(r.creatureTags, tg);
                if (!hit) continue;
            }
            v += r.v * m.weight;
        }
    }
    return v;
}

// --- butchering -----------------------------------------------------------------------

std::vector<Assembly> carcassFeatures(const CraftData& d, const std::string& creature,
                                      const std::map<std::string, std::string>& story, double q) {
    std::vector<Assembly> out;
    const CreatureDef* c = R(d).creature(creature);
    if (!c) return out;
    for (const auto& f : c->features) {
        Piece pc;
        pc.kind = f.kind;
        pc.material = f.material;
        pc.size = f.size;
        pc.count = f.count;
        pc.q = clamp01(0.35 + 0.5 * clamp01(q));
        pc.origin = creature;
        pc.story = story;
        pc.story["kind"] = creature;
        pc.story["piece"] = f.id;
        out.push_back(singlePart(d, pc, "trim"));
    }
    return out;
}

std::string trophyPieceOfItem(const CraftData& d, const std::string& item) {
    auto it = R(d).trophy.items.find(item);
    return it == R(d).trophy.items.end() ? "" : it->second;
}

// --- rules ---------------------------------------------------------------------------

const CreatureDef* SalvageRules::creature(const std::string& id) const {
    auto it = creatures.find(id);
    return it == creatures.end() ? nullptr : &it->second;
}

SalvageRules SalvageRules::fromJson(const Json& j) {
    SalvageRules r;
    if (!j.is_object()) return r;
    auto strs = [](const Json& x, const char* k) {
        std::vector<std::string> v;
        if (x.contains(k) && x[k].is_array())
            for (const auto& s : x[k])
                if (s.is_string()) v.push_back(s.get<std::string>());
        return v;
    };
    if (j.contains("salvage") && j["salvage"].is_object()) {
        const Json& s = j["salvage"];
        SalvageCfg& c = r.salvage;
        c.skill = s.value("skill", c.skill);
        c.time = s.value("time", c.time);
        c.timePerPart = s.value("time_per_part", c.timePerPart);
        c.timePerLayer = s.value("time_per_layer", c.timePerLayer);
        c.qBase = s.value("q_base", c.qBase);
        c.qSkill = s.value("q_skill", c.qSkill);
        c.qNoise = s.value("q_noise", c.qNoise);
        c.qFloor = s.value("q_floor", c.qFloor);
        if (s.contains("count_keep") && s["count_keep"].is_array() && s["count_keep"].size() == 2) {
            c.countKeepLo = s["count_keep"][0].get<double>();
            c.countKeepHi = s["count_keep"][1].get<double>();
        }
        c.chipChance = s.value("chip_chance", c.chipChance);
        c.chipFlaw = s.value("chip_flaw", c.chipFlaw);
        c.xp = s.value("xp", c.xp);
        if (s.contains("layers") && s["layers"].is_object())
            for (auto it = s["layers"].begin(); it != s["layers"].end(); ++it) {
                if (it.key().rfind('_', 0) == 0 || !it.value().is_object()) continue;
                LayerSalvageDef l;
                l.kind = it.value().value("kind", "");
                l.keep = it.value().value("keep", 0.0);
                l.lostTags = strs(it.value(), "lost_tags");
                l.keepTags = strs(it.value(), "keep_tags");
                if (l.keep < 0.0 || l.keep > 1.0) r.errors.push_back("salvage.json: layers." + it.key() + ".keep not in 0..1");
                c.layers[it.key()] = l;
            }
    }
    if (j.contains("foreign") && j["foreign"].is_object()) {
        r.foreign.erasedBy = strs(j["foreign"], "erased_by");
        r.foreign.reshapeSteps = j["foreign"].value("reshape_steps", r.foreign.reshapeSteps);
    }
    if (j.contains("trophy") && j["trophy"].is_object()) {
        const Json& t = j["trophy"];
        auto numMap = [&](const char* k) {
            std::map<std::string, double> m;
            if (t.contains(k) && t[k].is_object())
                for (auto it = t[k].begin(); it != t[k].end(); ++it)
                    if (it.value().is_number()) m[it.key()] = it.value().get<double>();
            return m;
        };
        auto strMap = [&](const char* k) {
            std::map<std::string, std::string> m;
            if (t.contains(k) && t[k].is_object())
                for (auto it = t[k].begin(); it != t[k].end(); ++it)
                    if (it.value().is_string()) m[it.key()] = it.value().get<std::string>();
            return m;
        };
        r.trophy.parts = numMap("parts");
        r.trophy.items = strMap("items");
        r.trophy.materials = strMap("materials");
        r.trophy.hidden = t.value("hidden", r.trophy.hidden);
        r.trophy.layer = t.value("layer", r.trophy.layer);
        r.trophy.legacy = t.value("legacy", r.trophy.legacy);
    }
    if (j.contains("creatures") && j["creatures"].is_object())
        for (auto it = j["creatures"].begin(); it != j["creatures"].end(); ++it) {
            if (it.key().rfind('_', 0) == 0 || !it.value().is_object()) continue;
            const Json& x = it.value();
            CreatureDef c;
            c.id = it.key();
            c.tags = strs(x, "tags");
            c.trophy = x.value("trophy", 1.0);
            for (const auto& f : x.value("features", Json::array())) {
                BodyFeatureDef fd;
                fd.id = f.value("id", "");
                fd.kind = f.value("kind", "");
                fd.material = f.value("material", "");
                fd.count = f.value("count", 1);
                if (f.contains("size") && f["size"].is_object())
                    for (auto s = f["size"].begin(); s != f["size"].end(); ++s)
                        if (s.value().is_number()) fd.size[s.key()] = s.value().get<double>();
                c.features.push_back(fd);
            }
            r.creatures[c.id] = c;
        }
    r.carcassItems = strs(j, "carcass_items");
    for (const auto& x : j.value("regard", Json::array())) {
        if (!x.is_object()) continue;
        RegardRule g;
        g.culture = x.value("culture", "");
        g.faith = x.value("faith", "");
        g.creatureTags = strs(x, "creature_tags");
        g.parts = strs(x, "parts");
        g.v = x.value("v", 0.0);
        if (g.culture.empty() && g.faith.empty()) r.errors.push_back("salvage.json: a regard rule needs a culture or a faith");
        r.regard.push_back(g);
    }
    r.loaded = true;
    return r;
}

} // namespace lr::sim::craft
