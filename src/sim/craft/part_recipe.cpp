// LR-281: recipes as assembly templates (see part_recipe.hpp).
#include "sim/craft/part_recipe.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <sstream>

#include <nlohmann/json.hpp>

#include "sim/content.hpp"
#include "sim/data_fs.hpp"

namespace lr::sim::craft {

namespace {

std::uint64_t hashStr(const std::string& s) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

std::vector<std::string> strs(const Json& j) {
    std::vector<std::string> out;
    if (j.is_array())
        for (const auto& x : j)
            if (x.is_string()) out.push_back(x.get<std::string>());
    return out;
}

const MaterialDef* mat(const CraftData& d, const std::string& id) { return d.material(id); }

bool matAny(const CraftData& d, const std::string& m, const std::vector<std::string>& tags) {
    if (tags.empty()) return true;
    const MaterialDef* md = mat(d, m);
    if (!md) return false;
    for (const auto& t : tags)
        if (has(md->tags, t) || md->id == t) return true;
    return false;
}

// Every material tag the parts content filters by: a learnt slot keeps these.
std::set<std::string> filterVocab(const CraftData& d, const PartRecipeCfg& cfg) {
    std::set<std::string> v = cfg.vocab;
    for (const auto& [id, op] : d.parts.ops)
        for (const auto& in : op.inputs) v.insert(in.tags.begin(), in.tags.end());
    for (const auto& [id, l] : d.parts.layers) v.insert(l.tags.begin(), l.tags.end());
    for (const auto& p : d.parts.assemblyPatterns)
        for (const auto& s : p.slots) v.insert(s.tags.begin(), s.tags.end());
    for (const auto& [k, tags] : cfg.kindTags) v.insert(tags.begin(), tags.end());
    return v;
}

std::vector<std::string> keptTags(const CraftData& d, const std::set<std::string>& vocab, const std::string& m) {
    std::vector<std::string> out;
    const MaterialDef* md = mat(d, m);
    if (!md) return {m};
    for (const auto& t : md->tags)
        if (vocab.count(t)) out.push_back(t);
    if (out.empty()) out = md->tags; // nothing in the vocabulary: keep the material's own kind
    if (out.empty()) out.push_back(m);
    std::sort(out.begin(), out.end());
    return out;
}

// The input slot of an operation that takes the new piece (not the thing itself, not a binder).
const OpInputDef* pieceInput(const PartsOpDef& op) {
    for (const auto& in : op.inputs)
        if (in.slot != "a" && in.slot != "binder" && in.slot != "fastener") return &in;
    return nullptr;
}
const OpInputDef* binderInput(const PartsOpDef& op) {
    for (const auto& in : op.inputs)
        if (in.slot == "binder" || in.slot == "fastener") return &in;
    return nullptr;
}

double sizeOf(const CraftData& d, const Piece& p, const std::string& k) {
    auto it = p.size.find(k);
    if (it != p.size.end()) return it->second;
    if (const PartKindDef* kd = d.parts.kind(p.kind)) {
        auto s = kd->size.find(k);
        if (s != kd->size.end()) return s->second.dflt;
    }
    return 0.0;
}

bool metricsOk(const CraftData& d, const RecipeSlot& s, const Piece& p) {
    if (s.metric.empty()) return true;
    Assembly one = singlePart(d, p, s.role.empty() ? "body" : s.role);
    for (const auto& [k, c] : s.metric) {
        auto it = one.m.find(k);
        const double v = it == one.m.end() ? sizeOf(d, p, k) : it->second;
        if (!c.ok(v)) return false;
    }
    return true;
}

int yieldOf(const PartRecipeCfg& cfg, const std::string& kind) {
    auto it = cfg.shapeYield.find(kind);
    return it == cfg.shapeYield.end() ? 1 : std::max(1, it->second);
}

} // namespace

// ---------------------------------------------------------------------------- config

PartRecipeCfg loadPartRecipeCfg(const std::string& path) {
    PartRecipeCfg c;
    Json j;
    try {
        j = data::readJson(path);
    } catch (const std::exception& e) {
        c.errors.push_back(std::string("part_recipes: ") + e.what());
        return c;
    }
    c.sizeTolerance = j.value("size_tolerance", c.sizeTolerance);
    c.unknownStepDiff = j.value("unknown_step_diff", c.unknownStepDiff);
    c.maxRecipes = j.value("max_recipes", c.maxRecipes);
    if (j.contains("shape_from_raw")) {
        const Json& s = j["shape_from_raw"];
        c.shapeFromRaw = s.value("enabled", c.shapeFromRaw);
        c.shapeTime = s.value("time", c.shapeTime);
        c.shapeQ = s.value("q_mult", c.shapeQ);
        const Json kind_tags_j = s.value("kind_tags", Json::object());
        for (const auto& it : kind_tags_j.items())
            c.kindTags[it.key()] = strs(it.value());
        const Json yield_j = s.value("yield", Json::object());
        for (const auto& it : yield_j.items())
            if (it.value().is_number_integer()) c.shapeYield[it.key()] = it.value().get<int>();
    }
    for (const auto& t : strs(j.value("vocab", Json::array()))) c.vocab.insert(t);
    if (j.contains("npc")) {
        const Json& n = j["npc"];
        c.skillMin = n.value("skill_min", c.skillMin);
        c.npcCostExtra = n.value("cost_extra", c.npcCostExtra);
        const Json skill_patterns_j = n.value("skill_patterns", Json::object());
        for (const auto& it : skill_patterns_j.items())
            c.skillPatterns[it.key()] = strs(it.value());
        c.fnGoals = strs(n.value("fn_goals", Json::array()));
        c.fnMin = n.value("fn_min", c.fnMin);
    }
    return c;
}

const PartRecipeCfg* partRecipeCfg(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<PartRecipeCfg>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    if (auto it = cache.find(key); it != cache.end()) return it->second.get();
    const std::string path = c.dir + "/craft/part_recipes.json";
    std::unique_ptr<PartRecipeCfg> r;
    if (data::exists(path)) {
        r = std::make_unique<PartRecipeCfg>(loadPartRecipeCfg(path));
    }
    const PartRecipeCfg* out = r.get();
    cache[key] = std::move(r);
    return out;
}

// ---------------------------------------------------------------------------- recipe

bool PartRecipe::canFast(const CraftConfig& c, bool player) const {
    if (!allKnown() && !master(c)) return false;
    return player ? byHand >= c.handRepeats : master(c);
}

int PartRecipe::knownCount() const {
    int n = 0;
    for (const auto& s : slots) n += s.known ? 1 : 0;
    return n;
}

PartRecipe* PartBook::find(const std::string& id) {
    for (auto& r : recipes)
        if (r.id == id) return &r;
    return nullptr;
}
const PartRecipe* PartBook::find(const std::string& id) const {
    for (const auto& r : recipes)
        if (r.id == id) return &r;
    return nullptr;
}

PartWork beginWork(const CraftData& d, const Piece& base, const std::string& role) {
    PartWork w;
    w.base = base;
    w.baseRole = !role.empty() ? role : (!base.role.empty() ? base.role : "body");
    w.a = singlePart(d, base, w.baseRole);
    return w;
}

void recordStep(PartWork& w, const OpInput& in, const Assembly& after) {
    w.steps.push_back(in);
    w.a = after;
}

std::string structureId(const std::vector<RecipeSlot>& slots) {
    std::ostringstream os;
    for (const auto& s : slots) {
        os << s.role << "|" << s.op << "|" << s.on << "|" << s.point << "|" << s.pattern << "|";
        for (const auto& k : s.kinds) os << k << ",";
        os << "|";
        for (const auto& x : s.surfaces) os << x << ",";
        os << "|" << s.count << "|" << s.zone;
        for (const auto& t : s.treats) os << "|t:" << t.op;
        os << ";";
    }
    std::ostringstream id;
    id << "pr_" << std::hex << (hashStr(os.str()) & 0xffffffffull);
    return id.str();
}

namespace {

RecipeSlot slotOfPiece(const CraftData& d, const PartRecipeCfg& cfg, const std::set<std::string>& vocab,
                       const Piece& p, const std::string& id, const std::string& role) {
    RecipeSlot s;
    s.id = id;
    s.role = role;
    s.kinds = {p.kind};
    s.tags = keptTags(d, vocab, p.material);
    s.count = std::max(1, p.count);
    s.countLo = s.countHi = s.count;
    s.zone = p.zone;
    if (const PartKindDef* k = d.parts.kind(p.kind))
        for (const auto& [name, sp] : k->size) {
            const double v = sizeOf(d, p, name);
            s.size[name] = {std::max(sp.lo, v * (1.0 - cfg.sizeTolerance)), std::min(sp.hi, v * (1.0 + cfg.sizeTolerance))};
        }
    return s;
}

} // namespace

PartRecipe generalize(const CraftData& d, const PartRecipeCfg& cfg, const PartWork& w) {
    PartRecipe r;
    const std::set<std::string> vocab = filterVocab(d, cfg);
    std::map<int, std::string> slotOfPart; // part id -> slot id
    r.slots.push_back(slotOfPiece(d, cfg, vocab, w.base, "s1", w.baseRole));
    if (!w.a.empty()) slotOfPart[w.a.parts.front().id] = "s1";
    // replay the ids: the root is id 1; a step that adds a child gives it the next id
    Assembly a = singlePart(d, w.base, w.baseRole);
    int n = 1;
    for (const auto& in : w.steps) {
        const PartsOpDef* op = d.parts.op(in.op);
        const int target = in.part == 0 ? a.parts.front().id : in.part;
        if (!op) {
            // F1b: a treatment of a part already in place goes with that part's slot
            const TransformDef* t = d.parts.transform(in.op);
            if (t && (t->cls == "reshape" || t->cls == "condition" || t->cls == "convert")) {
                a = applyOp(d, a, in, 0.6);
                auto sl = slotOfPart.find(target);
                const std::string sid = sl == slotOfPart.end() ? "s1" : sl->second;
                for (auto& rs : r.slots)
                    if (rs.id == sid) rs.treats.push_back({in.op, in.surfaces, in.params});
            }
            continue;
        }
        const int nextId = a.nextId;
        a = applyOp(d, a, in, 0.6);
        if (!in.things.empty()) continue; // a whole thing grafted in: not a template step
        const OpInputDef* pi = pieceInput(*op);
        if (!pi) continue;
        auto v = in.slots.find(pi->slot);
        if (v == in.slots.end() || v->second.empty()) continue;
        Piece p = v->second.front();
        int cnt = 0;
        for (const auto& x : v->second) cnt += std::max(1, x.count);
        p.count = in.count > 0 ? in.count : cnt;
        const std::string role = !in.role.empty() ? in.role : (a.part(nextId) ? a.part(nextId)->role : "");
        RecipeSlot s = slotOfPiece(d, cfg, vocab, p, "s" + std::to_string(++n), role);
        s.op = in.op;
        s.on = slotOfPart.count(target) ? slotOfPart[target] : "s1";
        s.surfaces = in.surfaces;
        s.point = in.point;
        s.pattern = in.pattern;
        s.coverage = in.coverage;
        if (const OpInputDef* bi = binderInput(*op)) {
            auto b = in.slots.find(bi->slot);
            if (b != in.slots.end() && !b->second.empty()) s.binderTags = keptTags(d, vocab, b->second.front().material);
        }
        if (a.part(nextId)) slotOfPart[nextId] = s.id;
        r.slots.push_back(s);
    }
    r.id = structureId(r.slots);
    r.form = w.a.form;
    r.fn = w.a.fn;
    r.pattern = matchPattern(d, r);
    return r;
}

std::string matchPattern(const CraftData& d, const PartRecipe& r) {
    for (const auto& p : d.parts.assemblyPatterns) {
        if (p.slots.empty() || r.slots.empty()) continue;
        const AsmSlotDef& root = p.slots.front();
        if (!root.role.empty() && root.role != r.slots.front().role) continue;
        if (!root.kinds.empty() && !has(root.kinds, r.slots.front().kinds.front())) continue;
        bool ok = true;
        for (size_t i = 1; i < p.slots.size() && ok; ++i) {
            const AsmSlotDef& ps = p.slots[i];
            if (ps.optional) continue;
            bool found = false;
            for (size_t k = 1; k < r.slots.size() && !found; ++k) {
                const RecipeSlot& rs = r.slots[k];
                found = rs.role == ps.role && (ps.op.empty() || rs.op == ps.op) &&
                        (ps.kinds.empty() || has(ps.kinds, rs.kinds.front()));
            }
            ok = found;
        }
        if (ok) return p.id;
    }
    return "";
}

PartRecipe recipeFromPattern(const CraftData& d, const AssemblyPatternDef& p, double mastery, bool allKnown) {
    PartRecipe r;
    for (const auto& ps : p.slots) {
        RecipeSlot s;
        s.id = ps.id;
        s.role = ps.role;
        s.op = ps.op;
        s.kinds = ps.kinds;
        s.tags = ps.tags;
        s.metric = ps.metric;
        s.countLo = ps.countLo;
        s.countHi = ps.countHi;
        s.count = ps.countLo;
        s.optional = ps.optional;
        if (!ps.on.empty()) s.on = ps.on[0];
        if (ps.on.size() > 1) {
            const std::string& x = ps.on[1];
            const PartsOpDef* op = d.parts.op(ps.op);
            const bool isPoint = (op && op->target == "point") || !d.parts.surface(x);
            if (isPoint) s.point = x;
            else s.surfaces = {x};
        }
        if (ps.on.size() > 2) s.pattern = ps.on[2];
        if (s.op == "attach" && s.pattern.empty() && s.point.empty()) s.pattern = "center";
        s.known = allKnown;
        r.slots.push_back(s);
    }
    r.id = "pr_" + p.id;
    r.pattern = p.id;
    r.mastery = mastery;
    if (allKnown) r.successes = d.cfg.masterSuccesses;
    if (!r.slots.empty()) r.slots.front().known = true;
    return r;
}

std::vector<std::string> kindVariants(const PartRecipe& r, int cap) {
    std::vector<std::string> out{""};
    std::vector<std::pair<std::string, std::vector<std::string>>> multi;
    for (const auto& s : r.slots)
        if (s.kinds.size() > 1) multi.push_back({s.id, s.kinds});
    if (multi.empty()) return out;
    std::vector<size_t> pick(multi.size(), 0);
    while (static_cast<int>(out.size()) < cap) {
        std::string v;
        for (size_t i = 0; i < multi.size(); ++i) {
            if (pick[i] == 0) continue; // the first kind is the recipe as it is
            if (!v.empty()) v += ",";
            v += multi[i].first + "=" + multi[i].second[pick[i]];
        }
        if (!v.empty()) out.push_back(v);
        size_t i = 0; // next combination (odometer)
        while (i < pick.size() && ++pick[i] == multi[i].second.size()) pick[i++] = 0;
        if (i == pick.size()) break;
    }
    return out;
}

PartRecipe withVariant(const PartRecipe& r, const std::string& variant) {
    PartRecipe v = r;
    size_t at = 0;
    while (at < variant.size()) {
        size_t end = variant.find(',', at);
        if (end == std::string::npos) end = variant.size();
        const std::string kv = variant.substr(at, end - at);
        const size_t eq = kv.find('=');
        if (eq != std::string::npos)
            for (auto& s : v.slots)
                if (s.id == kv.substr(0, eq)) {
                    const std::string k = kv.substr(eq + 1);
                    if (has(s.kinds, k)) s.kinds = {k}; // only that kind: a raw lump is shaped into it
                }
        at = end + 1;
    }
    return v;
}

namespace {

void widenSizes(RecipeSlot& into, const RecipeSlot& from) {
    // the same structure from another material: the slot takes that material's kind too
    for (const auto& t : from.tags)
        if (!into.tags.empty() && !has(into.tags, t)) into.tags.push_back(t);
    std::sort(into.tags.begin(), into.tags.end());
    for (const auto& t : from.binderTags)
        if (!into.binderTags.empty() && !has(into.binderTags, t)) into.binderTags.push_back(t);
    for (const auto& [k, v] : from.size) {
        auto it = into.size.find(k);
        if (it == into.size.end()) into.size[k] = v;
        else it->second = {std::min(it->second.first, v.first), std::max(it->second.second, v.second)};
    }
}

} // namespace

PartRecipe* learnPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, PartBook& book, const PartWork& w,
                            std::uint64_t seed, std::uint64_t actor, bool byHand) {
    if (w.empty() || w.steps.empty()) return nullptr; // a bare piece is not a recipe
    PartRecipe g = generalize(d, cfg, w);
    Roll roll(seed, actor, hashStr(g.id), 0xF5B00Cull);
    const double gain = d.cfg.masteryPerSuccess * (0.5 + w.a.q);
    PartRecipe* r = book.find(g.id);
    if (!r) {
        if (static_cast<int>(book.recipes.size()) >= cfg.maxRecipes) return nullptr;
        // §17.2: the first success keeps the last step and about a third of the others
        g.slots.back().known = true;
        int want = std::max(0, static_cast<int>(g.slots.size()) / 3);
        for (size_t i = 0; i + 1 < g.slots.size() && want > 0; ++i)
            if (roll.next() < 0.5) {
                g.slots[i].known = true;
                --want;
            }
        g.mastery = clamp01(gain * 0.5);
        book.recipes.push_back(std::move(g));
        r = &book.recipes.back();
    } else {
        r->mastery = clamp01(r->mastery + gain);
        for (size_t i = 0; i < r->slots.size() && i < g.slots.size(); ++i) widenSizes(r->slots[i], g.slots[i]);
        for (int k = 0; k < d.cfg.fragmentsPerSuccess; ++k) {
            std::vector<size_t> unknown;
            for (size_t i = 0; i < r->slots.size(); ++i)
                if (!r->slots[i].known) unknown.push_back(i);
            if (unknown.empty()) break;
            r->slots[unknown[static_cast<size_t>(roll.next() * static_cast<double>(unknown.size())) % unknown.size()]]
                .known = true;
        }
        if (!g.form.empty()) r->form = g.form;
        r->fn = g.fn;
    }
    r->successes += 1;
    if (byHand) r->byHand += 1;
    r->bestQ = std::max(r->bestQ, w.a.q);
    r->qLog.push_back(w.a.q);
    if (r->qLog.size() > 16) r->qLog.erase(r->qLog.begin());
    // mastery, or the player's hand repeats, open the whole record
    if (r->master(d.cfg) || r->byHand >= d.cfg.handRepeats)
        for (auto& s : r->slots) s.known = true;
    return r;
}

PartRecipe teachPartRecipe(const CraftData& d, const PartRecipe& r, double teacherSkill, double pupilSkill,
                           std::uint64_t seed, std::uint64_t pupil) {
    PartRecipe n = r;
    n.mastery = std::min(r.mastery, clamp01(teacherSkill * d.cfg.teachShare));
    n.successes = 0;
    n.byHand = 0;
    n.qLog.clear();
    n.bestQ = 0.0;
    Roll roll(seed, pupil, hashStr(r.id), 0x7EAC4ull);
    for (auto& s : n.slots)
        if (s.known) s.known = roll.next() < 0.4 + 0.6 * clamp01(pupilSkill);
    if (!n.slots.empty()) n.slots.back().known = n.slots.back().known || r.slots.back().known;
    return n;
}

// ---------------------------------------------------------------------------- fill

bool pieceFits(const CraftData& d, const RecipeSlot& s, const Piece& p) {
    if (!s.kinds.empty() && !has(s.kinds, p.kind)) return false;
    if (!matAny(d, p.material, s.tags)) return false;
    for (const auto& [k, range] : s.size) {
        const double v = sizeOf(d, p, k);
        if (v < range.first - 1e-9 || v > range.second + 1e-9) return false;
    }
    if (!s.zone.empty() && !p.zone.empty() && s.zone != p.zone) return false;
    return metricsOk(d, s, p);
}

bool pieceShapeable(const CraftData& d, const PartRecipeCfg& cfg, const RecipeSlot& s, const Piece& p) {
    if (!cfg.shapeFromRaw || s.kinds.empty()) return false;
    if (!matAny(d, p.material, s.tags)) return false;
    auto kt = cfg.kindTags.find(s.kinds.front());
    if (kt == cfg.kindTags.end()) return false; // the kind is not made from raw
    return matAny(d, p.material, kt->second);
}

namespace {

Piece shapeInto(const CraftData& d, const PartRecipeCfg& cfg, const RecipeSlot& s, const Piece& raw) {
    Piece p;
    p.kind = s.kinds.front();
    p.material = raw.material;
    p.origin = raw.origin;
    p.story = raw.story;
    p.owner = raw.owner;
    p.q = clamp01(raw.q * cfg.shapeQ);
    p.zone = s.zone;
    p.role = s.role;
    if (const PartKindDef* k = d.parts.kind(p.kind))
        for (const auto& [name, sp] : k->size) {
            auto it = s.size.find(name);
            p.size[name] = it != s.size.end() ? (it->second.first + it->second.second) / 2 : sp.dflt;
        }
    if (!metricsOk(d, s, p))
        if (const PartKindDef* k = d.parts.kind(p.kind)) // the default too small: take the generous end
            for (const auto& [name, sp] : k->size)
                if (!s.size.count(name)) p.size[name] = sp.dflt + 0.6 * (sp.hi - sp.dflt);
    return p;
}

} // namespace

RecipeFill fillRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                      const std::vector<PoolPiece>& pool) {
    RecipeFill f;
    std::vector<bool> taken(pool.size(), false);
    for (size_t i = 0; i < pool.size(); ++i) taken[i] = pool[i].used;
    for (size_t si = 0; si < r.slots.size(); ++si) {
        const RecipeSlot& s = r.slots[si];
        const int want = std::max(1, std::max(s.countLo, s.count));
        SlotFill sf;
        sf.slot = static_cast<int>(si);
        int got = 0;
        // as they are first (best quality first), then shaped from raw
        std::vector<size_t> order;
        for (size_t i = 0; i < pool.size(); ++i) order.push_back(i);
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return pool[a].piece.q > pool[b].piece.q; });
        for (size_t i : order) {
            if (got >= want) break;
            if (taken[i] || !pieceFits(d, s, pool[i].piece)) continue;
            taken[i] = true;
            sf.pool.push_back(static_cast<int>(i));
            if (sf.pool.size() == 1) sf.piece = pool[i].piece;
            got += std::max(1, pool[i].piece.count);
        }
        if (got < want && sf.pool.empty()) {
            const int per = yieldOf(cfg, s.kinds.empty() ? "" : s.kinds.front());
            for (size_t i : order) {
                if (got >= want) break;
                if (taken[i] || !pieceShapeable(d, cfg, s, pool[i].piece)) continue;
                taken[i] = true;
                sf.pool.push_back(static_cast<int>(i));
                if (sf.pool.size() == 1) sf.piece = shapeInto(d, cfg, s, pool[i].piece);
                got += per;
                sf.shaped = true;
                f.shapeTime += cfg.shapeTime;
            }
        }
        if (got < want) {
            for (int i : sf.pool) taken[static_cast<size_t>(i)] = pool[static_cast<size_t>(i)].used;
            if (s.optional) continue;
            f.ok = false;
            f.missing.push_back(s.id);
            continue;
        }
        sf.piece.count = std::min(got, std::max(want, s.countLo));
        if (!s.role.empty()) sf.piece.role = s.role;
        // a binder: what held it last time, else whatever the operation takes
        if (si > 0) {
            const PartsOpDef* op = d.parts.op(s.op);
            const OpInputDef* bi = op ? binderInput(*op) : nullptr;
            if (bi)
                for (size_t i : order) {
                    if (taken[i]) continue;
                    const Piece& p = pool[i].piece;
                    const bool kindOk = bi->kinds.empty() || has(bi->kinds, "any") || has(bi->kinds, p.kind);
                    const std::vector<std::string>& tags = s.binderTags.empty() ? bi->tags : s.binderTags;
                    if (!matAny(d, p.material, tags)) continue;
                    if (!kindOk && !(cfg.shapeFromRaw && !bi->kinds.empty())) continue;
                    taken[i] = true;
                    sf.binder = static_cast<int>(i);
                    break;
                }
        }
        f.fills.push_back(sf);
    }
    return f;
}

// ---------------------------------------------------------------------------- run

namespace {

// The operation input of one slot, given the parts already made.
bool slotInput(const CraftData& d, const PartRecipe& r, const SlotFill& sf, const std::vector<PoolPiece>& pool,
               const std::map<std::string, int>& partOf, OpInput& in) {
    const RecipeSlot& s = r.slots[static_cast<size_t>(sf.slot)];
    const PartsOpDef* op = d.parts.op(s.op);
    if (!op) return false;
    auto t = partOf.find(s.on.empty() ? r.slots.front().id : s.on);
    if (t == partOf.end()) return false; // fixed to an optional slot left out
    in = OpInput{};
    in.op = s.op;
    in.part = t->second;
    if (op->target == "surface" || op->target == "pattern") in.surfaces = s.surfaces;
    if (op->target == "pattern") in.pattern = s.pattern.empty() ? "center" : s.pattern;
    if (op->target == "pattern" || op->target == "point") in.point = s.point;
    in.role = s.role;
    in.coverage = s.coverage;
    if (op->target == "pattern") in.count = sf.piece.count;
    const OpInputDef* pi = pieceInput(*op);
    if (!pi) return false;
    Piece p = sf.piece;
    if (op->target == "point") p.count = 1;
    in.slots[pi->slot] = {p};
    if (sf.binder >= 0) {
        const OpInputDef* bi = binderInput(*op);
        Piece b = pool[static_cast<size_t>(sf.binder)].piece;
        if (bi && !bi->kinds.empty() && !has(bi->kinds, "any") && !has(bi->kinds, b.kind)) {
            // a binder shaped from raw: the first kind the slot takes, its default size
            b.kind = bi->kinds.front();
            b.size.clear();
        }
        if (bi) in.slots[bi->slot] = {b};
    }
    return true;
}

} // namespace

namespace {

OpInput treatInput(const RecipeSlot::Treat& t, int part) {
    OpInput in;
    in.op = t.op;
    in.part = part;
    in.surfaces = t.surfaces;
    in.params = t.params;
    return in;
}

} // namespace

RecipeRun runPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                        std::vector<PoolPiece>& pool, const Actor& actor, const Workplace& wp, std::uint64_t seed,
                        std::uint64_t tick) {
    RecipeRun R;
    if (r.slots.empty()) {
        R.stop = "missing";
        return R;
    }
    R.fill = fillRecipe(d, cfg, r, pool);
    if (!R.fill.ok) {
        R.stop = "missing";
        R.stopArg = R.fill.missing.empty() ? "" : R.fill.missing.front();
        return R;
    }
    R.time = R.fill.shapeTime;
    Actor a = actor;
    a.repeat = std::max(a.repeat, std::min(1.0, r.mastery));
    std::map<std::string, int> partOf;
    const SlotFill& rootFill = R.fill.fills.front();
    Piece root = rootFill.piece;
    root.count = 1;
    R.out = singlePart(d, root, r.slots.front().role.empty() ? "body" : r.slots.front().role);
    partOf[r.slots.front().id] = R.out.parts.front().id;
    for (int i : rootFill.pool) pool[static_cast<size_t>(i)].used = true;
    int stepNo = 0;
    // a slot's treatments, rolled like any step (a ruined one stops the build)
    auto treat = [&](const RecipeSlot& s, int part) -> bool {
        for (const auto& t : s.treats) {
            OpResult res = runOp(d, R.out, treatInput(t, part), a, wp, seed,
                                 tick + static_cast<std::uint64_t>(R.time), ++stepNo);
            R.time += res.time;
            for (const auto& [sk, xp] : res.skillXp) R.skillXp[sk] += xp;
            R.results.push_back(res);
            if (res.outcome == Outcome::NotStarted) continue; // nothing to do (already sharp): go on
            if (res.outcome == Outcome::Ruined || res.outcome == Outcome::Catastrophe || !res.hasOut) {
                R.stop = "ruined";
                R.stopArg = s.id;
                return false;
            }
            R.out = res.out;
        }
        return true;
    };
    if (!treat(r.slots.front(), R.out.parts.front().id)) return R;
    for (size_t k = 1; k < R.fill.fills.size(); ++k) {
        const SlotFill& sf = R.fill.fills[k];
        const RecipeSlot& s = r.slots[static_cast<size_t>(sf.slot)];
        OpInput in;
        if (!slotInput(d, r, sf, pool, partOf, in)) {
            if (s.optional) continue;
            R.stop = "cannot_start";
            R.stopArg = s.id;
            R.stopSlot = sf.slot;
            return R;
        }
        const int nextId = R.out.nextId;
        OpResult res = runOp(d, R.out, in, a, wp, seed, tick + static_cast<std::uint64_t>(R.time), ++stepNo);
        R.time += res.time;
        for (const auto& [sk, xp] : res.skillXp) R.skillXp[sk] += xp;
        if (res.outcome != Outcome::NotStarted) {
            for (int i : sf.pool) pool[static_cast<size_t>(i)].used = true;
            if (sf.binder >= 0) pool[static_cast<size_t>(sf.binder)].used = true;
        }
        R.results.push_back(res);
        if (res.outcome == Outcome::NotStarted) {
            if (s.optional) continue;
            R.stop = "cannot_start";
            R.stopArg = res.reason;
            R.stopSlot = sf.slot;
            return R;
        }
        if (res.outcome == Outcome::Ruined || res.outcome == Outcome::Catastrophe || !res.hasOut) {
            R.stop = "ruined";
            R.stopArg = s.id;
            R.stopSlot = sf.slot;
            return R;
        }
        R.out = res.out;
        if (R.out.part(nextId)) partOf[s.id] = nextId;
        if (!s.treats.empty() && partOf.count(s.id) && !treat(s, partOf[s.id])) {
            R.stopSlot = sf.slot;
            return R;
        }
    }
    R.done = true;
    return R;
}

RecipePlan planPartRecipe(const CraftData& d, const PartRecipeCfg& cfg, const PartRecipe& r,
                          const std::vector<PoolPiece>& pool, const Actor& actor, const Workplace& wp) {
    RecipePlan P;
    if (r.slots.empty()) {
        P.stop = "missing";
        return P;
    }
    RecipeFill f = fillRecipe(d, cfg, r, pool);
    P.missing = f.missing;
    if (!f.ok) {
        P.stop = "missing";
        return P;
    }
    P.time = f.shapeTime;
    Actor a = actor;
    a.repeat = std::max(a.repeat, std::min(1.0, r.mastery));
    std::map<std::string, int> partOf;
    Piece root = f.fills.front().piece;
    root.count = 1;
    Assembly as = singlePart(d, root, r.slots.front().role.empty() ? "body" : r.slots.front().role);
    partOf[r.slots.front().id] = as.parts.front().id;
    double qs = 0.0;
    int n = 0;
    auto treat = [&](const RecipeSlot& s, int part) {
        for (const auto& t : s.treats) {
            const OpInput in = treatInput(t, part);
            OpPreview pv = previewOp(d, as, in, a, wp);
            if (!pv.canStart) continue;
            as = applyOp(d, as, in, pv.expectedQ);
            P.time += pv.time;
            qs += pv.expectedQ;
            ++n;
        }
    };
    treat(r.slots.front(), as.parts.front().id);
    for (size_t k = 1; k < f.fills.size(); ++k) {
        const SlotFill& sf = f.fills[k];
        const RecipeSlot& s = r.slots[static_cast<size_t>(sf.slot)];
        OpInput in;
        if (!slotInput(d, r, sf, pool, partOf, in)) {
            if (s.optional) continue;
            P.stop = "cannot_start";
            P.stopArg = s.id;
            return P;
        }
        OpPreview pv = previewOp(d, as, in, a, wp);
        if (!pv.canStart) {
            if (s.optional) continue;
            P.stop = "cannot_start";
            P.stopArg = pv.reason;
            return P;
        }
        const int nextId = as.nextId;
        as = applyOp(d, as, in, pv.expectedQ);
        if (as.part(nextId)) partOf[s.id] = nextId;
        P.time += pv.time;
        qs += pv.expectedQ;
        ++n;
        if (partOf.count(s.id)) treat(s, partOf[s.id]);
    }
    P.ok = true;
    P.expectedQ = n > 0 ? qs / n : root.q;
    P.likelyForm = as.form;
    P.fn = as.fn;
    return P;
}

// ---------------------------------------------------------------------------- mixtures

bool MixRecipe::canFast(const CraftConfig& c, bool player) const {
    const bool master = mastery >= c.masterThreshold && successes >= c.masterSuccesses;
    if (!allKnown() && !master) return false;
    return player ? byHand >= c.handRepeats : master;
}

bool MixRecipe::allKnown() const {
    for (const auto& s : slots)
        if (!s.known) return false;
    for (const auto& s : steps)
        if (!s.known) return false;
    return true;
}

MixRecipe* MixBook::find(const std::string& id) {
    for (auto& r : recipes)
        if (r.id == id) return &r;
    return nullptr;
}

MixRecipe generalizeMix(const CraftData& d, const PartRecipeCfg& cfg, const MixWork& w, const std::string& archetype) {
    MixRecipe r;
    r.archetype = archetype;
    std::set<std::string> vocab = filterVocab(d, cfg);
    std::ostringstream os;
    for (size_t i = 0; i < w.ingredients.size(); ++i) {
        MixSlot s;
        s.id = "i" + std::to_string(i + 1);
        s.material = w.ingredients[i].first;
        s.mass = w.ingredients[i].second;
        s.tags = keptTags(d, vocab, s.material);
        r.slots.push_back(s);
        os << s.id << ":";
        for (const auto& t : s.tags) os << t << ",";
        os << ";";
    }
    for (const auto& st : w.steps) {
        r.steps.push_back(st);
        // the hash keeps the op and its target, not the exact numbers (a little more salt is the same dish)
        os << st.op << "@" << st.slot << "/" << std::lround(st.heat * 4) << ";";
    }
    std::ostringstream id;
    id << "mr_" << std::hex << (hashStr(os.str()) & 0xffffffffull);
    r.id = id.str();
    return r;
}

MixRun runMixRecipe(const CraftData& d, const MixRules& rules, const MixRecipe& r,
                    std::map<std::string, double>& have) {
    MixRun R;
    std::map<std::string, double> left = have;
    std::vector<std::string> picked;
    for (const auto& s : r.slots) {
        std::string m;
        if (left.count(s.material) && left[s.material] + 1e-9 >= s.mass) m = s.material;
        for (auto it = left.begin(); m.empty() && it != left.end(); ++it)
            if (it->second + 1e-9 >= s.mass && matAny(d, it->first, s.tags)) m = it->first;
        if (m.empty()) {
            R.stop = "missing";
            R.stopArg = s.id;
            return R;
        }
        left[m] -= s.mass;
        R.used[m] += s.mass;
        picked.push_back(m);
    }
    for (size_t i = 0; i < r.slots.size(); ++i) add(R.pot, ingredientOf(d, picked[i], r.slots[i].mass));
    for (const auto& st : r.steps) {
        const size_t i = st.slot >= 0 ? static_cast<size_t>(st.slot) : 0;
        if (st.op == "cut" && i < R.pot.parts.size()) cut(rules, R.pot, i, st.value);
        else if (st.op == "grind" && i < R.pot.parts.size()) grind(rules, R.pot, i, st.value);
        else if (st.op == "heat") heat(d, rules, R.pot, st.heat, st.value);
        else if (st.op == "soak") soak(rules, R.pot, st.value, 0.0);
        else if (st.op == "infuse") soak(rules, R.pot, st.value, st.heat);
        else if (st.op == "ferment") ferment(d, rules, R.pot, st.value);
        else if (st.op == "dry") dry(rules, R.pot, st.value);
        else if (st.op == "calcine") calcine(d, rules, R.pot, st.value);
        else if (st.op == "rest") rest(rules, R.pot, st.value);
        else if (st.op == "strain") R.pot = strain(R.pot);
        else if (st.op == "distill") R.pot = distill(d, rules, R.pot, st.heat, st.value);
    }
    for (const auto& [m, q] : R.used) have[m] -= q;
    R.out = R.pot;
    R.done = true;
    return R;
}

MixRecipe* learnMixRecipe(const CraftData& d, const PartRecipeCfg& cfg, MixBook& book, const MixWork& w,
                          const std::string& archetype, std::uint64_t seed, std::uint64_t actor, bool byHand) {
    if (w.ingredients.empty()) return nullptr;
    MixRecipe g = generalizeMix(d, cfg, w, archetype);
    Roll roll(seed, actor, hashStr(g.id), 0xF5313Cull);
    MixRecipe* r = book.find(g.id);
    const double gain = d.cfg.masteryPerSuccess;
    if (!r) {
        if (static_cast<int>(book.recipes.size()) >= cfg.maxRecipes) return nullptr;
        if (!g.steps.empty()) g.steps.back().known = true;
        for (auto& s : g.slots) s.known = roll.next() < 0.5;
        for (auto& s : g.steps) s.known = s.known || roll.next() < 0.34;
        g.mastery = clamp01(gain * 0.5);
        book.recipes.push_back(std::move(g));
        r = &book.recipes.back();
    } else {
        r->mastery = clamp01(r->mastery + gain);
        for (int k = 0; k < d.cfg.fragmentsPerSuccess; ++k) {
            std::vector<bool*> unknown;
            for (auto& s : r->slots)
                if (!s.known) unknown.push_back(&s.known);
            for (auto& s : r->steps)
                if (!s.known) unknown.push_back(&s.known);
            if (unknown.empty()) break;
            *unknown[static_cast<size_t>(roll.next() * static_cast<double>(unknown.size())) % unknown.size()] = true;
        }
        if (!archetype.empty()) r->archetype = archetype;
    }
    r->successes += 1;
    if (byHand) r->byHand += 1;
    const bool master = r->mastery >= d.cfg.masterThreshold && r->successes >= d.cfg.masterSuccesses;
    if (master || r->byHand >= d.cfg.handRepeats) {
        for (auto& s : r->slots) s.known = true;
        for (auto& s : r->steps) s.known = true;
    }
    return r;
}

// ---------------------------------------------------------------------------- json

void to_json(Json& j, const PartRecipe& r) {
    j = Json{{"id", r.id}, {"mastery", r.mastery}, {"successes", r.successes}, {"by_hand", r.byHand}, {"best_q", r.bestQ}};
    if (!r.pattern.empty()) j["pattern"] = r.pattern;
    if (!r.form.empty()) j["form"] = r.form;
    if (!r.nameUser.empty()) j["name_user"] = r.nameUser;
    if (!r.qLog.empty()) j["q_log"] = r.qLog;
    if (!r.fn.empty()) j["fn"] = r.fn;
    if (!r.notes.empty()) j["notes"] = r.notes;
    if (!r.tags.empty()) j["tags"] = r.tags;
    Json slots = Json::array();
    for (const auto& s : r.slots) {
        Json x{{"id", s.id}, {"role", s.role}, {"kinds", s.kinds}, {"known", s.known}};
        if (!s.op.empty()) x["op"] = s.op;
        if (!s.tags.empty()) x["tags"] = s.tags;
        if (!s.on.empty()) x["on"] = s.on;
        if (!s.surfaces.empty()) x["surfaces"] = s.surfaces;
        if (!s.point.empty()) x["point"] = s.point;
        if (!s.pattern.empty()) x["pattern"] = s.pattern;
        if (s.count != 1 || s.countLo != 1 || s.countHi != 1) x["count"] = Json::array({s.countLo, s.countHi, s.count});
        if (s.optional) x["optional"] = true;
        if (!s.binderTags.empty()) x["binder"] = s.binderTags;
        if (!s.zone.empty()) x["zone"] = s.zone;
        if (s.coverage >= 0) x["coverage"] = s.coverage;
        if (!s.treats.empty()) {
            Json ts = Json::array();
            for (const auto& t : s.treats) ts.push_back({{"op", t.op}, {"surfaces", t.surfaces}, {"params", t.params}});
            x["treats"] = ts;
        }
        if (!s.size.empty()) {
            Json sz = Json::object();
            for (const auto& [k, v] : s.size) sz[k] = Json::array({v.first, v.second});
            x["size"] = sz;
        }
        if (!s.metric.empty()) {
            Json m = Json::object();
            for (const auto& [k, c] : s.metric) m[k] = Json::array({c.lo, c.hi});
            x["metric"] = m;
        }
        slots.push_back(x);
    }
    j["slots"] = slots;
}

void from_json(const Json& j, PartRecipe& r) {
    r = PartRecipe{};
    r.id = j.value("id", "");
    r.pattern = j.value("pattern", "");
    r.form = j.value("form", "");
    r.nameUser = j.value("name_user", "");
    r.mastery = j.value("mastery", 0.0);
    r.successes = j.value("successes", 0);
    r.byHand = j.value("by_hand", 0);
    r.bestQ = j.value("best_q", 0.0);
    if (j.contains("q_log")) r.qLog = j["q_log"].get<std::vector<double>>();
    if (j.contains("fn")) r.fn = j["fn"].get<std::map<std::string, double>>();
    r.notes = strs(j.value("notes", Json::array()));
    r.tags = strs(j.value("tags", Json::array()));
    for (const auto& x : j.value("slots", Json::array())) {
        RecipeSlot s;
        s.id = x.value("id", "");
        s.role = x.value("role", "");
        s.op = x.value("op", "");
        s.kinds = strs(x.value("kinds", Json::array()));
        s.tags = strs(x.value("tags", Json::array()));
        s.on = x.value("on", "");
        s.surfaces = strs(x.value("surfaces", Json::array()));
        s.point = x.value("point", "");
        s.pattern = x.value("pattern", "");
        if (x.contains("count") && x["count"].is_array() && x["count"].size() == 3) {
            s.countLo = x["count"][0].get<int>();
            s.countHi = x["count"][1].get<int>();
            s.count = x["count"][2].get<int>();
        }
        s.optional = x.value("optional", false);
        s.binderTags = strs(x.value("binder", Json::array()));
        s.zone = x.value("zone", "");
        s.coverage = x.value("coverage", -1.0);
        for (const auto& t : x.value("treats", Json::array()))
            s.treats.push_back({t.value("op", ""), strs(t.value("surfaces", Json::array())),
                                t.value("params", std::map<std::string, double>{})});
        s.known = x.value("known", false);
        const Json size_j = x.value("size", Json::object());
        for (const auto& it : size_j.items())
            s.size[it.key()] = {it.value()[0].get<double>(), it.value()[1].get<double>()};
        const Json metric_j = x.value("metric", Json::object());
        for (const auto& it : metric_j.items()) {
            Constraint c;
            c.lo = it.value()[0].get<double>();
            c.hi = it.value()[1].get<double>();
            s.metric[it.key()] = c;
        }
        r.slots.push_back(s);
    }
}

void to_json(Json& j, const MixRecipe& r) {
    j = Json{{"id", r.id}, {"archetype", r.archetype}, {"mastery", r.mastery}, {"successes", r.successes},
             {"by_hand", r.byHand}, {"best_q", r.bestQ}};
    Json slots = Json::array(), steps = Json::array();
    for (const auto& s : r.slots)
        slots.push_back({{"id", s.id}, {"tags", s.tags}, {"material", s.material}, {"mass", s.mass}, {"known", s.known}});
    for (const auto& s : r.steps)
        steps.push_back({{"op", s.op}, {"slot", s.slot}, {"value", s.value}, {"heat", s.heat}, {"known", s.known}});
    j["slots"] = slots;
    j["steps"] = steps;
}

void from_json(const Json& j, MixRecipe& r) {
    r = MixRecipe{};
    r.id = j.value("id", "");
    r.archetype = j.value("archetype", "");
    r.mastery = j.value("mastery", 0.0);
    r.successes = j.value("successes", 0);
    r.byHand = j.value("by_hand", 0);
    r.bestQ = j.value("best_q", 0.0);
    for (const auto& x : j.value("slots", Json::array())) {
        MixSlot s;
        s.id = x.value("id", "");
        s.tags = strs(x.value("tags", Json::array()));
        s.material = x.value("material", "");
        s.mass = x.value("mass", 1.0);
        s.known = x.value("known", false);
        r.slots.push_back(s);
    }
    for (const auto& x : j.value("steps", Json::array())) {
        MixRecipeStep s;
        s.op = x.value("op", "");
        s.slot = x.value("slot", -1);
        s.value = x.value("value", 0.0);
        s.heat = x.value("heat", 0.0);
        s.known = x.value("known", false);
        r.steps.push_back(s);
    }
}

void to_json(Json& j, const Assembly& a) {
    Json parts = Json::array();
    for (const auto& p : a.parts) {
        Json x{{"id", p.id}, {"kind", p.kind}, {"role", p.role}, {"mat", p.material}, {"size", p.size}, {"q", p.q}};
        if (p.count != 1) x["count"] = p.count;
        if (p.parent >= 0) x["parent"] = p.parent;
        if (!p.onSurface.empty()) x["surface"] = p.onSurface;
        if (!p.onPoint.empty()) x["point"] = p.onPoint;
        if (!p.pattern.empty()) x["pattern"] = p.pattern;
        if (p.joint != 1.0) x["joint"] = p.joint;
        if (!p.binder.empty()) x["binder"] = p.binder;
        if (!p.zone.empty()) x["zone"] = p.zone;
        if (!p.flaws.empty()) x["flaws"] = p.flaws;
        if (!p.origin.empty()) x["origin"] = p.origin;
        if (!p.owner.empty()) x["owner"] = p.owner;
        if (!p.story.empty()) x["story"] = p.story;
        if (p.thing) x["thing"] = p.thing;
        if (p.depth) x["depth"] = p.depth;
        if (!p.p.empty()) x["p"] = p.p;
        if (!p.treated.empty()) x["treated"] = p.treated;
        if (!p.tags.empty()) x["tags"] = std::vector<std::string>(p.tags.begin(), p.tags.end());
        if (!p.layers.empty()) {
            Json ls = Json::array();
            for (const auto& l : p.layers) {
                Json y{{"surface", l.surface}, {"kind", l.kind}, {"mat", l.material}, {"thick", l.thick},
                       {"coverage", l.coverage}, {"q", l.q}};
                if (!l.flaws.empty()) y["flaws"] = l.flaws;
                if (!l.origin.empty()) y["origin"] = l.origin;
                if (!l.story.empty()) y["story"] = l.story;
                if (!l.treated.empty()) y["treated"] = l.treated;
                ls.push_back(y);
            }
            x["layers"] = ls;
        }
        if (!p.log.empty()) {
            Json lg = Json::array();
            for (const auto& e : p.log) lg.push_back(Json::array({e.event, e.at, e.minutes}));
            x["log"] = lg;
        }
        parts.push_back(x);
    }
    j = Json{{"parts", parts}, {"next_id", a.nextId}, {"next_thing", a.nextThing}, {"q", a.q}, {"history", a.history},
             {"maker", a.maker}};
    if (!a.origin.empty()) j["origin"] = a.origin;
    if (!a.owner.empty()) j["owner"] = a.owner;
    // what it was recognised as (the AI reads it without the data at hand: part_fn)
    if (!a.form.empty()) j["form"] = a.form;
    if (!a.fn.empty()) j["fn"] = a.fn;
    if (a.improvised) j["improvised"] = true;
}

void from_json(const Json& j, Assembly& a) {
    a = Assembly{};
    for (const auto& x : j.value("parts", Json::array())) {
        Part p;
        p.id = x.value("id", 0);
        p.kind = x.value("kind", "");
        p.role = x.value("role", "");
        p.material = x.value("mat", "");
        if (x.contains("size")) p.size = x["size"].get<std::map<std::string, double>>();
        p.q = x.value("q", 0.5);
        p.count = x.value("count", 1);
        p.parent = x.value("parent", -1);
        p.onSurface = x.value("surface", "");
        p.onPoint = x.value("point", "");
        p.pattern = x.value("pattern", "");
        p.joint = x.value("joint", 1.0);
        p.binder = x.value("binder", "");
        p.zone = x.value("zone", "");
        p.flaws = strs(x.value("flaws", Json::array()));
        p.origin = x.value("origin", "");
        p.owner = x.value("owner", "");
        if (x.contains("story") && x["story"].is_object()) p.story = x["story"].get<std::map<std::string, std::string>>();
        p.thing = x.value("thing", 0);
        p.depth = x.value("depth", 0);
        if (x.contains("p")) p.p = x["p"].get<std::map<std::string, double>>();
        for (const auto& t : strs(x.value("tags", Json::array()))) p.tags.insert(t);
        p.treated = strs(x.value("treated", Json::array()));
        for (const auto& y : x.value("layers", Json::array())) {
            PartLayer l;
            l.surface = y.value("surface", "");
            l.kind = y.value("kind", "");
            l.material = y.value("mat", "");
            l.thick = y.value("thick", 0.0);
            l.coverage = y.value("coverage", 1.0);
            l.q = y.value("q", 0.5);
            l.flaws = strs(y.value("flaws", Json::array()));
            l.origin = y.value("origin", "");
            if (y.contains("story") && y["story"].is_object()) l.story = y["story"].get<std::map<std::string, std::string>>();
            l.treated = strs(y.value("treated", Json::array()));
            p.layers.push_back(l);
        }
        for (const auto& e : x.value("log", Json::array()))
            if (e.is_array() && e.size() == 3) p.log.push_back(PartEvent{e[0].get<std::string>(), e[1].get<double>(), e[2].get<int>()});
        a.parts.push_back(p);
    }
    a.nextId = j.value("next_id", static_cast<int>(a.parts.size()) + 1);
    a.nextThing = j.value("next_thing", 1);
    a.q = j.value("q", 0.5);
    a.history = strs(j.value("history", Json::array()));
    a.maker = j.value("maker", static_cast<std::uint64_t>(0));
    a.origin = j.value("origin", "");
    a.owner = j.value("owner", "");
    a.form = j.value("form", "");
    if (j.contains("fn")) a.fn = j["fn"].get<std::map<std::string, double>>();
    a.improvised = j.value("improvised", false);
}

} // namespace lr::sim::craft
