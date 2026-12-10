// LR-281: recipes as assembly templates in the life-sim (see craft_parts_sim.hpp).
#include "sim/craft_parts_sim.hpp"
#include "sim/transport.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "sim/craft/salvage.hpp"
#include "sim/craft_sim.hpp"
#include "sim/culture.hpp"
#include "sim/gear.hpp"
#include "sim/data_fs.hpp"
#include "sim/rules.hpp"
#include "sim/stats.hpp"

namespace lr::sim {

using namespace craft;

namespace {

const PartRecipeCfg& cfgOf(const World& w) {
    static const PartRecipeCfg dflt;
    const PartRecipeCfg* c = partRecipeCfg(w.content());
    return c ? *c : dflt;
}

// The inventory item a made thing counts as: part form -> forms.json archetype -> item.
std::string itemOfForm(const Content& ct, const std::string& partForm) {
    const PartFormDef* pf = ct.craft.parts.form(partForm);
    if (!pf || pf->form.empty()) return "";
    const FormDef* f = ct.craft.form(pf->form);
    if (!f || f->item.empty() || !ct.items.count(f->item)) return "";
    return f->item;
}

Piece pieceOfMaterial(const CraftData& d, const std::string& material, double q) {
    return pieceOf(d, rawItem(d, material, q));
}

bool isPlayerChar(const Character& c) { return c.controller.isPlayer(); }

// LR-283: the provenance of inventory units (oldest first); never more lots than units.
void trimLots(Character& c, const std::string& item) {
    auto it = c.craft.lots.find(item);
    if (it == c.craft.lots.end()) return;
    const int n = std::max(0, c.has(item));
    auto& v = it->second;
    if (static_cast<int>(v.size()) > n) v.erase(v.begin(), v.begin() + (static_cast<long>(v.size()) - n));
    if (v.empty()) c.craft.lots.erase(it);
}

const Lot* lotAt(const Character& c, const std::string& item, int k) {
    auto it = c.craft.lots.find(item);
    if (it == c.craft.lots.end() || k < 0) return nullptr;
    k += std::max(0, static_cast<int>(it->second.size()) - std::max(0, c.has(item))); // stale ones are spent
    if (k >= static_cast<int>(it->second.size())) return nullptr;
    return &it->second[static_cast<size_t>(k)];
}

void withLot(Piece& p, const Lot* l) {
    if (!l) return;
    p.origin = l->origin;
    p.story = l->story;
}

// Pieces reserved by the bench (not yet consumed) do not count as free.
int reserved(const Character& c, const std::string& ref) {
    return static_cast<int>(std::count(c.craft.workRefs.begin(), c.craft.workRefs.end(), ref));
}

void consumeRefs(World& w, Character& c, std::vector<std::string> refs) {
    const CraftData& d = w.content().craft;
    std::vector<int> made, things;
    for (const auto& r : refs) {
        if (r.rfind("inv:", 0) == 0) {
            const std::string it = r.substr(4);
            trimLots(c, it);
            if (auto l = c.craft.lots.find(it); l != c.craft.lots.end() && !l->second.empty())
                l->second.erase(l->second.begin());
            c.inventory[it] = std::max(0, c.inventory[it] - 1);
            trimLots(c, it);
        } else if (r.rfind("made:", 0) == 0) {
            made.push_back(std::atoi(r.c_str() + 5));
        } else if (r.rfind("thing:", 0) == 0) {
            things.push_back(std::atoi(r.c_str() + 6));
        }
    }
    std::sort(made.rbegin(), made.rend());
    made.erase(std::unique(made.begin(), made.end()), made.end());
    for (int i : made) {
        if (i < 0 || i >= static_cast<int>(c.craft.items.size())) continue;
        const FormDef* f = d.form(c.craft.items[static_cast<size_t>(i)].form);
        if (f && !f->item.empty() && c.inventory[f->item] > 0) --c.inventory[f->item];
        c.craft.items.erase(c.craft.items.begin() + i);
    }
    std::sort(things.rbegin(), things.rend());
    things.erase(std::unique(things.begin(), things.end()), things.end());
    for (int i : things) {
        if (i < 0 || i >= static_cast<int>(c.craft.things.size())) continue;
        const std::string item = itemOfForm(w.content(), c.craft.things[static_cast<size_t>(i)].form);
        if (!item.empty() && c.inventory[item] > 0) --c.inventory[item];
        c.craft.things.erase(c.craft.things.begin() + i);
    }
}

int keepThing(World& w, Character& c, Assembly a, std::string* itemOut) {
    a.maker = c.id;
    claimParts(a, std::to_string(c.id)); // LR-283: parts of someone else's thing stay theirs
    const std::string item = itemOfForm(w.content(), a.form);
    if (!item.empty()) c.inventory[item] += 1;
    if (itemOut) *itemOut = item;
    // LR-335: a raft, a boat, a ship is not carried: she goes on the nearest water, her hold what she floats
    if (const std::string vessel = vesselOfForm(w.content(), a.form); !vessel.empty()) {
        const auto b = a.fn.find("buoyancy");
        const TransportRules* R = transportRules(w.content());
        const double cap = R && R->vehicle(vessel) ? R->vehicle(vessel)->capacityKg : 0.0;
        const EntityId v = launchVessel(w, c.status.family, c.pos, vessel, b != a.fn.end() && b->second > 0 ? std::min(cap, b->second) : 0.0);
        c.knownObjects.insert(v);
        if (itemOut) *itemOut = "";
    }
    c.craft.things.push_back(std::move(a));
    return static_cast<int>(c.craft.things.size()) - 1;
}

void practice(World& w, Character& c, const std::map<std::string, double>& xp) {
    for (const auto& [sk, g] : xp)
        if (!sk.empty()) practiceSkill(w, c, sk, g);
}

// A piece from a bench ref: {ref, kind?, size?, count?, zone?, role?}.
bool pieceFromJson(World& w, Character& c, const Json& j, Piece& out, std::string& ref, int& shapeTime,
                   std::vector<std::string>& taken, Assembly* thing) {
    const CraftData& d = w.content().craft;
    ref = j.is_string() ? j.get<std::string>() : j.value("ref", "");
    auto freeCount = [&](const std::string& r) {
        return reserved(c, r) + static_cast<int>(std::count(taken.begin(), taken.end(), r));
    };
    if (ref.rfind("inv:", 0) == 0) {
        const std::string item = ref.substr(4);
        auto def = w.content().items.find(item);
        if (def == w.content().items.end() || def->second.material.empty()) return false;
        if (c.has(item) - freeCount(ref) < 1) return false;
        out = pieceOfMaterial(d, def->second.material, 0.5);
        trimLots(c, item);
        withLot(out, lotAt(c, item, freeCount(ref))); // LR-283: the unit's story (whose tusk)
    } else if (ref.rfind("made:", 0) == 0) {
        const int n = std::atoi(ref.c_str() + 5);
        if (n < 0 || n >= static_cast<int>(c.craft.items.size()) || freeCount(ref) > 0) return false;
        out = pieceOf(d, c.craft.items[static_cast<size_t>(n)]);
    } else if (ref.rfind("thing:", 0) == 0) {
        const int n = std::atoi(ref.c_str() + 6);
        if (n < 0 || n >= static_cast<int>(c.craft.things.size()) || freeCount(ref) > 0) return false;
        const Assembly& t = c.craft.things[static_cast<size_t>(n)];
        if (isBarePiece(t)) { // LR-283: a freed piece is a piece again (a stripped hide, a tusk)
            out = pieceOfPart(d, t.parts.front());
        } else {
            if (!thing) return false;
            *thing = t;
            taken.push_back(ref);
            return true;
        }
    } else {
        return false;
    }
    if (j.is_object()) {
        const std::string kind = j.value("kind", "");
        if (!kind.empty() && kind != out.kind) {
            // shaped by hand (until F1b's transforms): only into a kind the material is made into
            RecipeSlot s;
            s.kinds = {kind};
            if (!pieceShapeable(d, cfgOf(w), s, out)) return false;
            out.kind = kind;
            out.size.clear();
            out.q *= cfgOf(w).shapeQ;
            shapeTime += cfgOf(w).shapeTime;
        }
        if (const PartKindDef* k = d.parts.kind(out.kind)) {
            for (const auto& [name, sp] : k->size)
                if (!out.size.count(name)) out.size[name] = sp.dflt;
            if (j.contains("size") && j["size"].is_object())
                for (auto it = j["size"].begin(); it != j["size"].end(); ++it)
                    if (it.value().is_number() && k->size.count(it.key())) {
                        const SizeParam& sp = k->size.at(it.key());
                        out.size[it.key()] = std::clamp(it.value().get<double>(), sp.lo, sp.hi);
                    }
        }
        out.count = std::max(1, j.value("count", 1));
        out.zone = j.value("zone", out.zone);
        if (j.contains("role")) out.role = j.value("role", "");
    }
    taken.push_back(ref);
    return true;
}

} // namespace

std::vector<PoolPiece> partPool(const World& w, const Character& c) {
    const Content& ct = w.content();
    std::vector<PoolPiece> pool;
    for (size_t i = 0; i < c.craft.items.size(); ++i) {
        const Item& it = c.craft.items[i];
        if (it.isAssembly()) continue; // an old assembly is a thing, not a piece
        pool.push_back({pieceOf(ct.craft, it), "made:" + std::to_string(i), false});
    }
    for (const auto& [item, n] : c.inventory) {
        auto def = ct.items.find(item);
        if (def == ct.items.end() || def->second.material.empty() || n <= 0) continue;
        const std::string ref = "inv:" + item;
        const int free = n - reserved(c, ref);
        if (free <= 0) continue;
        const Piece p = pieceOfMaterial(ct.craft, def->second.material, 0.5);
        const int used = reserved(c, ref);
        for (int k = 0; k < std::min(free, 16); ++k) {
            Piece q = p;
            withLot(q, lotAt(c, item, used + k));
            pool.push_back({q, ref, false});
        }
    }
    for (size_t i = 0; i < c.craft.things.size(); ++i) { // LR-283: freed pieces
        const std::string ref = "thing:" + std::to_string(i);
        if (isBarePiece(c.craft.things[i]) && reserved(c, ref) == 0)
            pool.push_back({pieceOfPart(ct.craft, c.craft.things[i].parts.front()), ref, false});
    }
    return pool;
}

// ---------------------------------------------------------------------------- bench

PartsOutcome partsBegin(World& w, Character& c, const Json& piece, const std::string& role) {
    PartsOutcome o;
    if (!w.content().craft.parts.loaded) {
        o.reason = "no_crafting";
        return o;
    }
    partsCancel(c);
    Piece p;
    std::string ref;
    std::vector<std::string> taken;
    if (!pieceFromJson(w, c, piece, p, ref, o.time, taken, nullptr)) {
        o.reason = "missing";
        o.reasonArg = ref;
        return o;
    }
    c.craft.work = beginWork(w.content().craft, p, role);
    c.craft.workRefs = taken;
    o.started = true;
    o.reason = "begun";
    return o;
}

PartsOutcome partsStep(World& w, Character& c, const Json& j) {
    PartsOutcome o;
    if (c.craft.work.empty()) {
        o.reason = "no_work";
        return o;
    }
    OpInput in;
    in.op = j.value("op", "");
    in.part = j.value("part", 0);
    if (j.contains("surfaces"))
        for (const auto& s : j["surfaces"])
            if (s.is_string()) in.surfaces.push_back(s.get<std::string>());
    in.point = j.value("point", "");
    in.pattern = j.value("pattern", "");
    in.count = j.value("count", 0);
    in.role = j.value("role", "");
    in.coverage = j.value("coverage", -1.0);
    std::vector<std::string> taken;
    int shapeTime = 0;
    if (j.contains("slots") && j["slots"].is_object())
        for (auto it = j["slots"].begin(); it != j["slots"].end(); ++it) {
            const Json list = it.value().is_array() ? it.value() : Json::array({it.value()});
            for (const auto& x : list) {
                Piece p;
                std::string ref;
                Assembly thing;
                if (!pieceFromJson(w, c, x, p, ref, shapeTime, taken, &thing)) {
                    o.reason = "missing";
                    o.reasonArg = ref;
                    return o;
                }
                if (!thing.empty()) in.things.push_back(thing);
                else in.slots[it.key()].push_back(p);
            }
        }
    const Actor a = craftActor(w, c);
    o.step = runOp(w.content().craft, c.craft.work.a, in, a, craftWorkplace(w, c), w.seed(),
                   static_cast<std::uint64_t>(w.now()), static_cast<int>(c.craft.work.steps.size()) + 1);
    o.time = o.step.time + shapeTime;
    if (o.step.outcome == Outcome::NotStarted) {
        o.reason = o.step.reason;
        o.reasonArg = o.step.reasonArg;
        return o;
    }
    o.started = true;
    practice(w, c, o.step.skillXp);
    c.craft.workRefs.insert(c.craft.workRefs.end(), taken.begin(), taken.end()); // used even when it failed
    if (o.step.outcome == Outcome::Ruined || o.step.outcome == Outcome::Catastrophe || !o.step.hasOut) {
        o.reason = "ruined";
        return o;
    }
    recordStep(c.craft.work, in, o.step.out);
    o.reason = outcomeName(o.step.outcome);
    return o;
}

PartsOutcome partsFinish(World& w, Character& c) {
    PartsOutcome o;
    if (c.craft.work.empty()) {
        o.reason = "no_work";
        return o;
    }
    const CraftData& d = w.content().craft;
    PartWork work = c.craft.work;
    std::vector<std::string> refs = c.craft.workRefs;
    partsCancel(c);
    consumeRefs(w, c, refs);
    o.started = true;
    if (PartRecipe* r = learnPartRecipe(d, cfgOf(w), c.craft.parts, work, w.seed(), c.id, true)) o.recipe = r->id;
    o.thing = keepThing(w, c, work.a, &o.item);
    o.reason = "done";
    return o;
}

void partsCancel(Character& c) {
    c.craft.work = PartWork{};
    c.craft.workRefs.clear();
}

// ---------------------------------------------------------------------------- recipes

std::vector<PartRecipe> knownPartRecipes(const World& w, const Character& c) {
    std::vector<PartRecipe> out = c.craft.parts.recipes;
    if (isPlayerChar(c)) return out; // the player's open by hand only
    const CraftData& d = w.content().craft;
    const PartRecipeCfg& cfg = cfgOf(w);
    std::set<std::string> have;
    for (const auto& r : out) have.insert(r.id);
    for (const auto& [skill, pats] : cfg.skillPatterns) {
        auto sk = c.skills.find(skill);
        if (sk == c.skills.end() || sk->second < cfg.skillMin) continue;
        for (const auto& pid : pats)
            for (const auto& p : d.parts.assemblyPatterns) {
                if (p.id != pid || have.count("pr_" + p.id)) continue;
                PartRecipe r = recipeFromPattern(d, p, sk->second, true);
                r.successes = d.cfg.masterSuccesses;
                r.mastery = std::max(sk->second, d.cfg.masterThreshold); // a trade's own way: known whole
                out.push_back(r);
                have.insert(r.id);
            }
    }
    return out;
}

namespace {

const PartRecipe* bookOrStarter(const World& w, const Character& c, const std::string& id,
                                std::vector<PartRecipe>& known) {
    known = knownPartRecipes(w, c);
    const std::string base = id.substr(0, id.find('#'));
    for (const auto& r : known)
        if (r.id == base) return &r;
    return nullptr;
}

std::string variantOf(const std::string& id) {
    const size_t h = id.find('#');
    return h == std::string::npos ? "" : id.substr(h + 1);
}

} // namespace

std::string partRecipeFor(const World& w, const Character& c, const std::string& key, bool byFn) {
    const CraftData& d = w.content().craft;
    const PartRecipeCfg& cfg = cfgOf(w);
    if (!d.parts.loaded) return "";
    // the AI asks this for every craftp act at every plan: one answer per person, key and tick
    // (and what they carry: the inventory size changes when a piece is used)
    struct Memo {
        const World* w = nullptr;
        Tick tick = -1;
        std::map<std::string, std::string> answers;
    };
    thread_local Memo memo;
    if (memo.w != &w || memo.tick != w.now()) {
        memo = Memo{};
        memo.w = &w;
        memo.tick = w.now();
    }
    int carried = 0;
    for (const auto& [item, n] : c.inventory) carried += n;
    const std::string mk = std::to_string(c.id) + "|" + (byFn ? "fn." : "") + key + "|" +
                           std::to_string(carried) + "|" + std::to_string(c.craft.items.size()) + "|" +
                           std::to_string(c.craft.parts.recipes.size());
    if (auto it = memo.answers.find(mk); it != memo.answers.end()) return it->second;
    std::string& answer = memo.answers[mk];
    const std::vector<PartRecipe> known = knownPartRecipes(w, c);
    if (known.empty()) return answer;
    std::vector<PoolPiece> pool;
    bool poolMade = false;
    std::string best;
    double bestScore = -1.0;
    const Actor a = craftActor(w, c);
    const Workplace wp = craftWorkplace(w, c);
    for (const auto& r : known) {
        if (!r.canFast(d.cfg, isPlayerChar(c))) continue;
        if (!poolMade) {
            pool = partPool(w, c);
            poolMade = true;
        }
        // what it would make from this pool (the same template gives another thing from other
        // stuff), with each kind a many-kind slot takes
        for (const auto& v : kindVariants(r)) {
            const RecipePlan p = planPartRecipe(d, cfg, v.empty() ? r : withVariant(r, v), pool, a, wp);
            if (!p.ok) continue;
            double score = 0.0;
            if (!byFn) {
                if (p.likelyForm != key) continue;
                score = p.expectedQ;
            } else {
                auto f = p.fn.find(key);
                const double fv = f == p.fn.end() ? 0.0 : f->second;
                if (fv < cfg.fnMin) continue;
                score = fv * (0.5 + p.expectedQ);
            }
            if (score > bestScore + 1e-9) {
                bestScore = score;
                best = v.empty() ? r.id : r.id + "#" + v;
            }
        }
    }
    answer = best;
    return best;
}

double partFnHave(const World& w, const Character& c, const std::string& fn) {
    (void)w;
    double best = 0.0;
    for (const auto& t : c.craft.things) {
        auto it = t.fn.find(fn);
        if (it != t.fn.end()) best = std::max(best, it->second);
    }
    return best;
}

craft::RecipePlan partsPlan(const World& w, const Character& c, const std::string& recipeId) {
    std::vector<PartRecipe> known;
    const PartRecipe* r = bookOrStarter(w, c, recipeId, known);
    if (!r) {
        RecipePlan p;
        p.stop = "unknown";
        return p;
    }
    const std::string v = variantOf(recipeId);
    RecipePlan p = planPartRecipe(w.content().craft, cfgOf(w), v.empty() ? *r : withVariant(*r, v), partPool(w, c),
                                  craftActor(w, c), craftWorkplace(w, c));
    if (!r->canFast(w.content().craft.cfg, isPlayerChar(c))) {
        p.ok = false;
        p.stop = "not_master";
    }
    return p;
}

PartsOutcome partsFast(World& w, Character& c, const std::string& recipeId, int count) {
    PartsOutcome o;
    const CraftData& d = w.content().craft;
    const PartRecipeCfg& cfg = cfgOf(w);
    std::vector<PartRecipe> known;
    const PartRecipe* rp = bookOrStarter(w, c, recipeId, known);
    if (!rp) {
        o.reason = "unknown";
        return o;
    }
    if (!rp->canFast(d.cfg, isPlayerChar(c))) {
        o.reason = "not_master";
        return o;
    }
    // a trade's starter goes into the book the first time it is used
    if (!c.craft.parts.find(rp->id)) {
        PartRecipe copy = *rp;
        copy.successes = 0;
        c.craft.parts.recipes.push_back(copy);
        c.craft.parts.find(rp->id)->successes = d.cfg.masterSuccesses;
    }
    PartRecipe* r = c.craft.parts.find(rp->id);
    for (int n = 0; n < std::max(1, count); ++n) {
        std::vector<PoolPiece> pool = partPool(w, c);
        const std::string v = variantOf(recipeId);
        const RecipeRun run = runPartRecipe(d, cfg, v.empty() ? *r : withVariant(*r, v), pool, craftActor(w, c), craftWorkplace(w, c), w.seed(),
                                            static_cast<std::uint64_t>(w.now()) + static_cast<std::uint64_t>(o.time) +
                                                static_cast<std::uint64_t>(r->successes) * 7919ull);
        o.run = run;
        o.time += run.time;
        if (!run.results.empty()) o.started = true;
        practice(w, c, run.skillXp);
        std::vector<std::string> used;
        for (const auto& p : pool)
            if (p.used) used.push_back(p.ref);
        consumeRefs(w, c, used);
        if (!run.done) {
            o.reason = run.stop;
            o.reasonArg = run.stopArg;
            return o;
        }
        // the fast build is a success too: mastery grows, quality is logged (not by hand)
        r->mastery = clamp01(r->mastery + d.cfg.masteryPerSuccess * 0.25 * (0.5 + run.out.q));
        r->successes += 1;
        r->bestQ = std::max(r->bestQ, run.out.q);
        r->qLog.push_back(run.out.q);
        if (r->qLog.size() > 16) r->qLog.erase(r->qLog.begin());
        if (!run.out.form.empty()) r->form = run.out.form;
        r->fn = run.out.fn;
        o.recipe = r->id;
        o.thing = keepThing(w, c, run.out, &o.item);
        ++o.made;
    }
    o.reason = "done";
    return o;
}

// ---------------------------------------------------------------------------- pots

craft::MixRecipe* learnPotRecipe(World& w, Character& c, const MixWork& work, const std::string& archetype,
                                 bool byHand) {
    return learnMixRecipe(w.content().craft, cfgOf(w), c.craft.mixes, work, archetype, w.seed(), c.id, byHand);
}

PartsOutcome potFast(World& w, Character& c, const std::string& recipeId) {
    PartsOutcome o;
    const CraftData& d = w.content().craft;
    const MixRules* rules = mixRules(w.content());
    MixRecipe* r = c.craft.mixes.find(recipeId);
    if (!rules || !r) {
        o.reason = "unknown";
        return o;
    }
    if (!r->canFast(d.cfg, isPlayerChar(c))) {
        o.reason = "not_master";
        return o;
    }
    std::map<std::string, double> have;          // material -> units carried
    std::map<std::string, std::string> itemOfMat;
    for (const auto& [item, n] : c.inventory) {
        auto def = w.content().items.find(item);
        if (def == w.content().items.end() || def->second.material.empty() || n <= 0) continue;
        have[def->second.material] += n;
        itemOfMat.emplace(def->second.material, item);
    }
    std::map<std::string, double> before = have;
    MixRun run = runMixRecipe(d, *rules, *r, have);
    if (!run.done) {
        o.reason = run.stop;
        o.reasonArg = run.stopArg;
        return o;
    }
    o.started = true;
    for (const auto& [m, q] : run.used) {
        auto it = itemOfMat.find(m);
        if (it != itemOfMat.end())
            c.inventory[it->second] = std::max(0, c.inventory[it->second] - static_cast<int>(std::ceil(q - 1e-9)));
    }
    const MixProfile prof = profileOf(d, *rules, run.out);
    if (const MixArchetype* ar = rules->archetype(prof.archetype))
        if (!ar->item.empty() && w.content().items.count(ar->item)) {
            c.inventory[ar->item] += 1;
            o.item = ar->item;
        }
    r->mastery = clamp01(r->mastery + d.cfg.masteryPerSuccess * 0.25);
    r->successes += 1;
    if (!prof.archetype.empty()) r->archetype = prof.archetype;
    o.recipe = r->id;
    o.made = 1;
    o.reason = "done";
    return o;
}

// ---------------------------------------------------------------------------- the AI

// ---------------------------------------------------------------------------- LR-283

PartsOutcome partsSalvage(World& w, Character& c, int thing, const SalvageInput& in) {
    PartsOutcome o;
    const CraftData& d = w.content().craft;
    if (thing < 0 || thing >= static_cast<int>(c.craft.things.size())) {
        o.reason = "missing";
        o.reasonArg = "thing:" + std::to_string(thing);
        return o;
    }
    if (reserved(c, "thing:" + std::to_string(thing)) > 0) { // on the bench
        o.reason = "missing";
        o.reasonArg = "thing:" + std::to_string(thing);
        return o;
    }
    const Assembly before = c.craft.things[static_cast<size_t>(thing)];
    SalvageResult r = runSalvage(d, before, in, craftActor(w, c), w.seed(), static_cast<std::uint64_t>(w.now()),
                                 static_cast<int>(c.craft.lastSeq) + thing * 31 + 7);
    if (!r.reason.empty()) {
        o.reason = r.reason;
        o.reasonArg = r.reasonArg;
        return o;
    }
    o.started = true;
    o.time = r.time;
    practice(w, c, r.skillXp);
    // the thing as the sim's item: the old form's item goes, the rest's comes
    const std::string oldItem = itemOfForm(w.content(), before.form);
    if (!oldItem.empty() && c.inventory[oldItem] > 0 && --c.inventory[oldItem] == 0) c.inventory.erase(oldItem);
    if (r.rest.parts.empty()) {
        c.craft.things.erase(c.craft.things.begin() + thing);
        o.thing = -1;
    } else {
        Assembly rest = r.rest;
        const std::string item = itemOfForm(w.content(), rest.form);
        if (!item.empty()) c.inventory[item] += 1;
        c.craft.things[static_cast<size_t>(thing)] = std::move(rest);
        o.thing = thing;
    }
    for (auto& f : r.freed) {
        const std::uint64_t maker = f.maker;
        const int k = keepThing(w, c, f, nullptr);
        c.craft.things[static_cast<size_t>(k)].maker = maker; // who made it stays
        if (o.thing < 0) o.thing = k;
        ++o.made;
    }
    if (!c.worn.empty() || !c.gearPins.empty()) pruneGear(c);
    o.reason = "salvaged";
    return o;
}

void lotsTaken(World& w, Character& c, const std::string& item, int n, LotFlow& f) {
    const SalvageRules& r = w.content().craft.salvage;
    if (!r.loaded || n <= 0) return;
    auto it = c.craft.lots.find(item);
    if (it == c.craft.lots.end()) return;
    // before the change: the inventory still holds the units
    const int have = std::max(0, c.has(item));
    auto& v = it->second;
    if (static_cast<int>(v.size()) > have) v.erase(v.begin(), v.begin() + (static_cast<long>(v.size()) - have));
    const bool carcass = std::find(r.carcassItems.begin(), r.carcassItems.end(), item) != r.carcassItems.end();
    for (int k = 0; k < n && !v.empty(); ++k) {
        f.taken.push_back(v.front());
        f.carcass.push_back(carcass);
        v.erase(v.begin());
    }
    if (v.empty()) c.craft.lots.erase(it);
}

void lotsGained(World& w, Character& c, const std::string& item, int n, const Character* creature, LotFlow& f) {
    const Content& ct = w.content();
    const SalvageRules& r = ct.craft.salvage;
    if (!r.loaded || n <= 0) return;
    auto def = ct.items.find(item);
    if (def != ct.items.end() && materialTagged(ct.craft, def->second.material, {"animal", "monster_part"}))
        f.gainedAnimal = true;
    const std::string piece = trophyPieceOfItem(ct.craft, item);
    const bool carcass = std::find(r.carcassItems.begin(), r.carcassItems.end(), item) != r.carcassItems.end();
    if (piece.empty() && !carcass) return; // meat keeps no story
    Lot l;
    if (creature) {
        l.origin = creature->species;
        l.story["kind"] = creature->species;
        l.story["by"] = std::to_string(c.id);
        l.story["at"] = std::to_string(w.now());
        const std::string cu = cultureOf(w, c);
        if (!cu.empty()) l.story["culture"] = cu;
    } else if (!f.taken.empty()) {
        l = f.taken.front(); // made of it in the same act (a boar's hide from its carcass)
    } else {
        return;
    }
    if (!piece.empty()) l.story["piece"] = piece;
    else l.story.erase("piece");
    trimLots(c, item);
    auto& v = c.craft.lots[item];
    // the gain is applied after this call: the new units are the newest
    for (int k = 0; k < n && v.size() < 64; ++k) v.push_back(l);
}

void lotsDone(World& w, Character& c, LotFlow& f) {
    const CraftData& d = w.content().craft;
    if (!f.gainedAnimal) return; // a carcass sold or given away keeps its tusks
    for (size_t i = 0; i < f.taken.size(); ++i) {
        if (!f.carcass[i]) continue;
        const Lot& l = f.taken[i];
        auto sk = c.skills.find("hunting");
        const double q = sk == c.skills.end() ? 0.3 : sk->second;
        for (auto& a : carcassFeatures(d, l.origin, l.story, q)) keepThing(w, c, a, nullptr);
    }
}

std::vector<ForeignMark> thingForeign(const World& w, const Character& c, const Assembly& a) {
    return foreignMarks(w.content().craft, a, std::to_string(c.id));
}

double thingRegard(const World& w, const Character& viewer, const Assembly& a) {
    return trophyRegard(w.content().craft, a, cultureOf(w, viewer), faithOf(w, viewer));
}

std::vector<InteractionDef> partInteractions(const Content& ct, const std::string& dir) {
    std::vector<InteractionDef> out;
    if (!ct.craft.loaded || !ct.craft.parts.loaded) return out;
    const std::string path = dir + "/craft/part_recipes.json";
    if (!data::exists(path)) return out;
    const PartRecipeCfg loaded = loadPartRecipeCfg(path);
    const PartRecipeCfg* cfg = &loaded;
    for (const auto& pf : ct.craft.parts.forms) {
        const std::string item = itemOfForm(ct, pf.id);
        if (item.empty()) continue;
        InteractionDef a;
        a.id = "craftp:" + pf.id;
        a.category = "craft";
        a.target = "self";
        a.pre.push_back(parseCondition("part_recipe:" + pf.id));
        a.eff.push_back(parseEffect("has:" + item + "+1"));
        a.duration = 60;
        a.cost = static_cast<double>(a.duration) + cfg->npcCostExtra;
        a.fsm = "Work";
        a.goap = true;
        a.craft = "parts:" + pf.id;
        out.push_back(a);
    }
    for (const auto& fn : cfg->fnGoals) {
        InteractionDef a;
        a.id = "craftp_fn:" + fn;
        a.category = "craft";
        a.target = "self";
        a.pre.push_back(parseCondition("part_recipe:fn." + fn));
        a.duration = 60;
        a.cost = static_cast<double>(a.duration) + cfg->npcCostExtra;
        a.fsm = "Work";
        a.goap = false; // a goal by function is not an item: HTN methods and orders call it
        a.craft = "parts_fn:" + fn;
        out.push_back(a);
    }
    return out;
}

void partsAct(World& w, Character& c, const std::string& kind, const Json& params) {
    std::string id;
    if (kind.rfind("parts:", 0) == 0) id = partRecipeFor(w, c, kind.substr(6), false);
    else if (kind.rfind("parts_fn:", 0) == 0) id = partRecipeFor(w, c, kind.substr(9), true);
    else if (kind == "parts_recipe") id = params.value("recipe", "");
    if (id.empty()) return;
    partsFast(w, c, id, params.value("count", 1));
}

// ---------------------------------------------------------------------------- commands

namespace {

void note(Character& c, const PartsOutcome& o) {
    c.craft.lastOutcome = o.reason;
    c.craft.lastArg = o.reasonArg;
    c.craft.lastMade = o.thing;
    c.craft.lastRecipe = o.recipe;
    ++c.craft.lastSeq;
}

std::string resultOf(const PartsOutcome& o) {
    if (!o.started) return "rejected:" + o.reason + (o.reasonArg.empty() ? "" : ":" + o.reasonArg);
    return "ok:" + o.reason + (o.recipe.empty() ? "" : ":" + o.recipe);
}

bool handleParts(World& w, Command& cmd) {
    const std::string& t = cmd.type;
    if (t.rfind("parts_", 0) != 0 && t != "pot_fast") return false;
    Character* c = cmd.args.contains("id") ? w.character(cmd.args.at("id").get<EntityId>()) : nullptr;
    if (!c || !c->body.alive || c->isAnimal()) {
        cmd.result = "rejected:no_such_character";
        return true;
    }
    if (!w.content().craft.loaded || !w.content().craft.parts.loaded) {
        cmd.result = "rejected:no_crafting";
        return true;
    }
    const Json& a = cmd.args;
    PartsOutcome o;
    if (t == "parts_begin") o = partsBegin(w, *c, a.value("piece", Json()), a.value("role", ""));
    else if (t == "parts_step") o = partsStep(w, *c, a.value("op", Json::object()));
    else if (t == "parts_finish") o = partsFinish(w, *c);
    else if (t == "parts_cancel") {
        partsCancel(*c);
        cmd.result = "ok";
        return true;
    } else if (t == "parts_fast") o = partsFast(w, *c, a.value("recipe", ""), a.value("count", 1));
    else if (t == "pot_fast") o = potFast(w, *c, a.value("recipe", ""));
    else if (t == "parts_salvage") {
        SalvageInput in;
        in.part = a.value("part", 0);
        in.layer = a.value("layer", -1);
        in.all = a.value("all", false);
        o = partsSalvage(w, *c, a.value("thing", -1), in);
    }
    else if (t == "parts_rename") {
        PartRecipe* r = c->craft.parts.find(a.value("recipe", ""));
        if (!r) cmd.result = "rejected:no_such_recipe";
        else {
            r->nameUser = a.value("name", "");
            cmd.result = "ok";
        }
        return true;
    } else {
        cmd.result = "rejected:unknown_command";
        return true;
    }
    note(*c, o);
    cmd.result = resultOf(o);
    return true;
}

} // namespace

void installPartCrafting(World& w) { w.addCommandHandler(handleParts); }

} // namespace lr::sim
