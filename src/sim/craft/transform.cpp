#include "sim/craft/transform.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace lr::sim::craft {

namespace {

double clamp01(double v) { return std::min(1.0, std::max(0.0, v)); }
double clampd(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

double getOr(const std::map<std::string, double>& m, const std::string& k, double dflt) {
    auto it = m.find(k);
    return it == m.end() ? dflt : it->second;
}

bool anyTag(const std::set<std::string>& tags, const std::vector<std::string>& want) {
    if (want.empty()) return true;
    for (const auto& w : want)
        if (tags.count(w)) return true;
    return false;
}

bool noTag(const std::set<std::string>& tags, const std::vector<std::string>& bad) {
    for (const auto& b : bad)
        if (tags.count(b)) return false;
    return true;
}

std::set<std::string> tagsOf(const CraftData& d, const std::string& material) {
    std::set<std::string> t;
    if (const MaterialDef* m = d.material(material)) t.insert(m->tags.begin(), m->tags.end());
    return t;
}

bool tagsFit(const TransformDef& t, const std::set<std::string>& tags) {
    return anyTag(tags, t.requiresTags) && noTag(tags, t.requiresNot);
}

std::string shapeOf(const CraftData& d, const Part& p) {
    const PartKindDef* k = d.parts.kind(p.kind);
    return k ? k->shape : "";
}

struct VarCtx : ExprCtx {
    std::map<std::string, double> v;
    double var(const std::string& name) const override { return getOr(v, name, 0.0); }
    double sym(const std::string&, const std::string&) const override { return 0.0; }
};

int targetId(const Assembly& a, const OpInput& in) { return in.part == 0 && !a.parts.empty() ? a.parts.front().id : in.part; }

bool hasChildren(const Assembly& a, int id) {
    for (const auto& p : a.parts)
        if (p.parent == id) return true;
    return false;
}

bool toolAt(const Workplace& wp, const std::vector<std::string>& tags) {
    if (tags.empty()) return true;
    for (const auto& tl : wp.tools)
        for (const auto& t : tags)
            if (contains(tl.tags, t)) return true;
    return false;
}

// --- reshape -----------------------------------------------------------------------------

// The size param an "extent" cut on this surface shortens.
std::string extentParam(const std::string& shape, const std::string& surf) {
    if (surf == "tip" || surf == "butt") return shape == "disc" || shape == "bead" || shape == "lump" ? "radius" : "length";
    if (surf == "rim") return shape == "shell" ? "height" : "radius";
    if (surf == "edge") return shape == "disc" ? "radius" : "width";
    if (surf == "side") {
        if (shape == "rod" || shape == "cord") return "radius";
        if (shape == "spike") return "base";
        if (shape == "block") return "width";
    }
    if (surf == "outer") {
        if (shape == "shell") return "girth";
        if (shape == "spike") return "base";
        return "radius";
    }
    if (surf == "top" || surf == "bottom") return "height";
    if (surf == "front" || surf == "back") return "thick";
    return "";
}

bool axisFits(const std::string& axis, const std::string& shape) {
    if (axis == "edge_angle") return shape == "plate" || shape == "disc" || shape == "spike" || shape == "block";
    if (axis == "taper") return shape == "rod";
    if (axis == "hollow") return shape == "block" || shape == "rod";
    return true; // extent, roughness
}

double axisRest(const TransformDef& t) { // the value of a part nobody has worked on this axis
    if (t.raw.contains("rest") && t.raw.at("rest").is_number()) return t.raw.at("rest").get<double>();
    if (t.axis == "edge_angle") return 1.0;
    if (t.axis == "roughness") return 0.5;
    return 0.0;
}

std::string reshapeSurface(const CraftData& d, const TransformDef& t, const Part& p, const OpInput& in) {
    if (!in.surfaces.empty()) return in.surfaces.front();
    const PartKindDef* k = d.parts.kind(p.kind);
    for (const auto& s : t.on)
        if (k && k->hasSurface(s)) return s;
    return "";
}

// --- condition ---------------------------------------------------------------------------

bool isMarker(const PartEvent& e) { return !e.event.empty() && e.event[0] == '@'; }

bool stepMatches(const CondStepDef& s, const PartEvent& e) {
    if (e.event != s.event) return false;
    if (s.hasAt && !s.at.ok(e.at)) return false;
    if (s.hasRate && !s.rate.ok(e.at)) return false;
    return e.minutes >= s.hold;
}

// Does the journal end with the pattern? Only entries after the last marker of this
// transform (and, with `after`, after the marker of that one) are read.
bool journalEndsWith(const std::vector<PartEvent>& log, const TransformDef& t) {
    if (t.pattern.empty() || log.empty()) return false;
    int from = 0;
    for (int i = static_cast<int>(log.size()) - 1; i >= 0; --i)
        if (log[i].event == "@" + t.id || (!t.after.empty() && log[i].event == "@" + t.after)) {
            from = i + 1;
            break;
        }
    int j = static_cast<int>(log.size()) - 1;
    while (j >= from && isMarker(log[j])) --j;
    if (j < from) return false;
    if (!stepMatches(t.pattern.back(), log[j])) return false;
    int next = j; // index matched by step k+1
    for (int k = static_cast<int>(t.pattern.size()) - 2; k >= 0; --k) {
        const CondStepDef& later = t.pattern[k + 1];
        int gap = 0, found = -1;
        for (int i = next - 1; i >= from; --i) {
            if (stepMatches(t.pattern[k], log[i])) {
                found = i;
                break;
            }
            gap += log[i].minutes;
            if (later.within >= 0 && gap > later.within) break;
        }
        if (found < 0) return false;
        next = found;
    }
    return true;
}

bool conditionApplies(const CraftData& d, const TransformDef& t, const Part& p, bool* onLayer) {
    if (onLayer) *onLayer = false;
    const PartKindDef* k = d.parts.kind(p.kind);
    if (!t.on.empty()) {
        bool ok = false;
        for (const auto& s : t.on)
            if (k && k->hasSurface(s)) ok = true;
        if (!ok) return false;
    }
    if (!t.after.empty() && !contains(p.treated, t.after)) return false;
    if (tagsFit(t, p.tags)) return true;
    for (const auto& l : p.layers)
        if (tagsFit(t, tagsOf(d, l.material))) {
            if (onLayer) *onLayer = true;
            return true;
        }
    return false;
}

void logEvent(Part& p, const PartEvent& ev) {
    if (!p.log.empty()) {
        PartEvent& last = p.log.back();
        if (last.event == ev.event && std::fabs(last.at - ev.at) < 1e-9) {
            last.minutes += ev.minutes;
            return;
        }
    }
    p.log.push_back(ev);
}

// Fire every condition the journal of part p now ends with. rollFlaws: nullptr = no flaws.
void settle(const CraftData& d, Part& p, double q, Roll* roll, ExposeResult& R) {
    for (const auto& t : d.parts.transforms) {
        if (t.cls != "condition") continue;
        bool onLayer = false;
        if (!conditionApplies(d, t, p, &onLayer)) continue;
        if (!journalEndsWith(p.log, t)) continue;
        if (onLayer) {
            for (auto& l : p.layers)
                if (tagsFit(t, tagsOf(d, l.material))) l.treated.push_back(t.id);
        } else {
            for (const auto& [k, dv] : t.delta) p.p[k] = clamp01(getOr(p.p, k, 0.0) + dv);
            p.treated.push_back(t.id);
        }
        p.log.push_back(PartEvent{"@" + t.id, 0.0, 0});
        R.fired.push_back(t.id);
        if (roll)
            for (const auto& cf : t.condFlaws)
                if (roll->next() < conditionFlawChance(cf, q)) {
                    p.flaws.push_back(cf.id);
                    R.flaws.push_back(cf.id);
                }
    }
}

double canonicalAt(const CondStepDef& s) { // the level a step written by a craftsman uses
    const Constraint* c = s.hasAt ? &s.at : s.hasRate ? &s.rate : nullptr;
    if (!c) return s.event == "heat" ? 1.0 : 0.0;
    const bool lo = c->lo > -1e299, hi = c->hi < 1e299;
    if (lo && hi) return (c->lo + c->hi) / 2;
    if (lo) return c->lo + 1e-6;
    if (hi) return std::max(0.0, c->hi * 0.6);
    return 0.0;
}

// --- convert / divide --------------------------------------------------------------------

// The param along which a part grows to hold a given volume (length; loose: volume).
std::string freeParam(const PartKindDef& k) {
    for (const char* n : {"length", "height", "volume", "radius"})
        if (k.size.count(n)) return n;
    return "";
}

// Size part p so that one instance x count holds volume V (m3); grows count past the max.
// Returns false when even the minimum of the free param holds more than V.
bool fitVolume(const CraftData& d, Part& p, double V) {
    const PartKindDef* k = d.parts.kind(p.kind);
    if (!k) return false;
    const std::string fp = freeParam(*k);
    if (fp.empty()) return false;
    const SizeParam sp = k->size.at(fp);
    p.size[fp] = 1.0;
    const double per = partVolume(d, p); // volume at free param 1 (linear in it, except radius)
    if (per <= 0) return false;
    double x = V / per;
    if (fp == "radius") x = std::cbrt(x); // a lump of radius r: volume ~ r^3
    int count = 1;
    if (x > sp.hi && fp != "radius") {
        count = static_cast<int>(std::ceil(x / sp.hi));
        x /= count;
    }
    p.size[fp] = x;
    p.count = count;
    return x >= sp.lo * 0.999;
}

Part pieceLike(const Part& src, const std::string& kind, const std::string& role) {
    Part p;
    p.kind = kind;
    p.role = role;
    p.material = src.material;
    p.p = src.p;
    p.tags = src.tags;
    p.q = src.q;
    p.flaws = src.flaws;
    p.log = src.log;
    p.treated = src.treated;
    p.origin = src.origin;
    p.owner = src.owner;
    p.story = src.story;
    p.cond = src.cond; // LR-278 wear goes with the material
    return p;
}

Assembly bare(const CraftData& d, Part p, const Assembly& from) {
    Assembly a;
    p.id = 1;
    p.parent = -1;
    p.onSurface.clear();
    p.onPoint.clear();
    p.pattern.clear();
    a.parts.push_back(std::move(p));
    a.nextId = 2;
    a.q = a.parts.front().q;
    a.maker = from.maker;
    a.origin = from.origin;
    a.owner = from.owner;
    a.history = from.history;
    return a;
}

void setDefaults(const PartKindDef& k, Part& p) {
    p.size.clear();
    for (const auto& [n, sp] : k.size) p.size[n] = sp.dflt;
}

std::string roleFor(const PartKindDef& k, const std::string& want) {
    if (k.allowsRole(want)) return want;
    return k.roles.empty() ? want : k.roles.front();
}

const CutPatternDef* cutOf(const CraftData& d, const OpInput& in) {
    auto it = d.parts.cutPatterns.find(in.pattern);
    return it == d.parts.cutPatterns.end() ? nullptr : &it->second;
}

double zoneArea(const CraftData& d, const std::string& zone) {
    auto it = d.parts.zoneSize.find(zone);
    if (it == d.parts.zoneSize.end()) return 0.0;
    return getOr(it->second, "girth", 0.0) * getOr(it->second, "height", 0.0);
}

double wasteOf(const TransformDef& t, double q) {
    if (t.waste.empty()) return 0.0;
    VarCtx c;
    c.v["skill"] = q;
    c.v["q"] = q;
    return clampd(t.waste.eval(c), 0.0, 0.9);
}

// Areas each piece of a cut pattern needs (m2), by the zone measure; 0 = a share of the rest.
std::vector<double> cutNeeds(const CraftData& d, const CutPatternDef& cp) {
    std::map<std::string, double> zoneShare;
    for (const auto& pc : cp.pieces)
        if (!pc.zone.empty()) zoneShare[pc.zone] += pc.share;
    std::vector<double> need;
    const double seam = d.parts.param("seam_allowance", 0.1);
    for (const auto& pc : cp.pieces)
        need.push_back(pc.zone.empty() ? 0.0
                                       : zoneArea(d, pc.zone) * pc.share / std::max(1e-9, zoneShare[pc.zone]) * (1 + seam));
    return need;
}

struct CutPlan {
    std::vector<double> area; // per piece
    double usable = 0, waste = 0, offcut = 0;
    bool fits = false;
};

CutPlan planCut(const CraftData& d, const TransformDef& t, const Part& src, const CutPatternDef& cp, double q) {
    CutPlan pl;
    const double A = partArea(d, src, "front") * src.count;
    pl.waste = wasteOf(t, q);
    pl.usable = A * (1 - pl.waste);
    pl.area = cutNeeds(d, cp);
    double zoned = 0, freeShare = 0;
    for (size_t i = 0; i < cp.pieces.size(); ++i) {
        zoned += pl.area[i];
        if (cp.pieces[i].zone.empty()) freeShare += cp.pieces[i].share;
    }
    // pieces without a zone (straps, fasteners) take their share of the whole cloth
    double freeArea = 0;
    for (size_t i = 0; i < cp.pieces.size(); ++i)
        if (cp.pieces[i].zone.empty()) {
            pl.area[i] = cp.pieces[i].share * (zoned > 0 ? zoned / std::max(1e-9, 1 - freeShare) : pl.usable);
            freeArea += pl.area[i];
        }
    pl.offcut = pl.usable - zoned - freeArea;
    pl.fits = pl.offcut >= -1e-9;
    return pl;
}

// --- join (sew) ---------------------------------------------------------------------------

const std::vector<Piece>* slotOf(const OpInput& in, const std::string& s) {
    auto it = in.slots.find(s);
    return it == in.slots.end() || it->second.empty() ? nullptr : &it->second;
}

} // namespace

double conditionFlawChance(const CondFlawDef& f, double q) {
    VarCtx c;
    c.v["q"] = q;
    return clamp01(f.p.eval(c));
}

std::string checkTransform(const CraftData& d, const Assembly& a, const OpInput& in, const Workplace& wp,
                           std::string* arg) {
    auto fail = [&](const char* code, const std::string& what) {
        if (arg) *arg = what;
        return std::string(code);
    };
    const TransformDef* t = d.parts.transform(in.op);
    if (!t) return fail("wrong_kind", in.op);
    if (!toolAt(wp, t->op.tools)) return fail("no_tool", t->op.tools.front());
    if (!t->stations.empty()) {
        bool ok = false;
        for (const auto& s : wp.stations)
            if (contains(t->stations, s)) ok = true;
        if (!ok) return fail("no_tool", t->stations.front());
    }
    if (t->cls == "join") { // sew pieces of one zone into a shell with a binder
        const auto* v = slotOf(in, "pieces");
        if (!v) return fail("wrong_kind", "pieces");
        std::string zone;
        double area = 0;
        for (const auto& pc : *v) {
            if (!t->fromKinds.empty() && !contains(t->fromKinds, pc.kind)) return fail("wrong_kind", pc.kind);
            if (!d.material(pc.material)) return fail("wrong_tag", pc.material);
            if (pc.zone.empty() || (!zone.empty() && pc.zone != zone)) return fail("no_pattern_match", pc.zone);
            zone = pc.zone;
            area += partArea(d, partFrom(d, pc, "body"), "front") * std::max(1, pc.count);
        }
        const auto* b = slotOf(in, "binder");
        if (!b) return fail("no_binder", "");
        if (!materialTagged(d, b->front().material, t->binderTags)) return fail("wrong_tag", b->front().material);
        if (area < d.parts.param("cover_area_need", 0.8) * zoneArea(d, zone)) return fail("too_small", zone);
        return "";
    }
    if (a.parts.empty()) return fail("no_surface", "");
    const Part* p = a.part(targetId(a, in));
    if (!p) return fail("no_surface", std::to_string(in.part));
    const PartKindDef* k = d.parts.kind(p->kind);
    if (!k) return fail("wrong_kind", p->kind);
    const std::string shape = k->shape;

    if (t->cls == "reshape") {
        const std::string surf = reshapeSurface(d, *t, *p, in);
        if (surf.empty() || !k->hasSurface(surf) || (!t->on.empty() && !contains(t->on, surf)))
            return fail("no_surface", surf);
        if (!tagsFit(*t, p->tags)) return fail("wrong_tag", p->material);
        if (!axisFits(t->axis, shape)) return fail("wrong_kind", p->kind);
        if (t->axis == "extent") {
            const std::string prm = extentParam(shape, surf);
            auto it = k->size.find(prm);
            if (prm.empty() || it == k->size.end()) return fail("no_surface", surf);
            if (getOr(p->size, prm, it->second.dflt) <= it->second.lo * 1.0001) return fail("too_small", prm);
        }
        if (t->axis == "hollow" && getOr(p->size, "hollow", 0.0) >= t->hi - 1e-9) return fail("too_small", "hollow");
        return "";
    }
    if (t->cls == "condition") {
        bool onLayer = false;
        if (!t->after.empty() && !contains(p->treated, t->after)) return fail("no_pattern_match", t->after);
        if (!conditionApplies(d, *t, *p, &onLayer)) {
            if (!t->on.empty()) {
                bool ok = false;
                for (const auto& s : t->on)
                    if (k->hasSurface(s)) ok = true;
                if (!ok) return fail("no_surface", t->on.front());
            }
            return fail("wrong_tag", p->material);
        }
        return "";
    }
    if (t->cls == "convert" || t->cls == "divide") {
        if (!t->fromKinds.empty() && !contains(t->fromKinds, p->kind)) return fail("wrong_kind", p->kind);
        if (!tagsFit(*t, p->tags)) return fail("wrong_tag", p->material);
        if (hasChildren(a, p->id) || !p->layers.empty()) return fail("too_many_parts", p->kind);
    }
    if (t->cls == "convert") {
        Assembly probe = applyTransform(d, a, in, 0.5, nullptr);
        const Part* np = probe.part(p->id);
        const PartKindDef* nk = np ? d.parts.kind(np->kind) : nullptr;
        if (!nk) return fail("wrong_kind", t->toKind);
        const std::string fp = freeParam(*nk);
        if (!fp.empty() && getOr(np->size, fp, 0.0) < nk->size.at(fp).lo * 0.999) return fail("too_small", fp);
        return "";
    }
    if (t->cls == "divide") {
        if (!t->yields.empty()) return fail("no_pattern_match", t->yields); // butchering: by the creature's body (F7)
        if (!t->patternFrom.empty()) {
            const CutPatternDef* cp = cutOf(d, in);
            if (!cp) return fail("no_pattern_match", in.pattern);
            if (!planCut(d, *t, *p, *cp, 0.5).fits) return fail("too_small", in.pattern);
            return "";
        }
        const int n = in.count > 0 ? in.count : std::max(2, t->piecesLo);
        if (t->piecesHi > 0 && (n < t->piecesLo || n > t->piecesHi)) return fail("pattern_count", std::to_string(n));
        if (!k->size.count("length")) return fail("wrong_kind", p->kind);
        return "";
    }
    return fail("wrong_kind", t->cls);
}

Assembly applyTransform(const CraftData& d, const Assembly& a, const OpInput& in, double q,
                        std::vector<Assembly>* pieces) {
    const TransformDef& t = *d.parts.transform(in.op);
    q = clamp01(q);
    if (t.cls == "join") {
        const auto& v = in.slots.at("pieces");
        double area = 0, thick = 0;
        for (const auto& pc : v) {
            const Part pp = partFrom(d, pc, "body");
            area += partArea(d, pp, "front") * pp.count;
            thick = std::max(thick, getOr(pp.size, "thick", 0.0));
        }
        Part shell = partFrom(d, v.front(), "body");
        const PartKindDef* sk = d.parts.kind("shell");
        if (sk) setDefaults(*sk, shell);
        shell.kind = "shell";
        shell.zone = v.front().zone;
        shell.count = 1;
        auto zs = d.parts.zoneSize.find(shell.zone);
        const double girth = zs == d.parts.zoneSize.end() ? 0.9 : getOr(zs->second, "girth", 0.9);
        shell.size["girth"] = girth;
        shell.size["thick"] = thick;
        shell.size["height"] = area / std::max(1e-6, girth); // all the cloth stays in it, seams overlap
        if (sk) {
            const auto& h = sk->size.at("height");
            shell.size["height"] = clampd(shell.size["height"], h.lo, h.hi);
        }
        const auto& b = in.slots.at("binder").front();
        shell.binder = b.material;
        const MaterialDef* bm = d.material(b.material);
        const double bs = bm ? std::max(getOr(bm->p, "fiber", 0.0), getOr(bm->p, "toughness", 0.0)) : 0.3;
        shell.joint = clamp01((0.4 + 0.6 * bs) * (0.5 + 0.5 * q));
        shell.q = (shell.q + q) / 2;
        shell.treated.push_back(t.id);
        Assembly out = bare(d, shell, a);
        out.history.push_back(t.id);
        recognizeAssembly(d, out);
        return out;
    }
    Assembly out = a;
    Part* p = out.part(targetId(out, in));
    if (!p) return out;
    const PartKindDef* k = d.parts.kind(p->kind);

    if (t.cls == "reshape") {
        const std::string surf = reshapeSurface(d, t, *p, in);
        const double amount = t.step * (0.5 + q);
        if (t.axis == "extent") {
            const std::string prm = extentParam(k ? k->shape : "", surf);
            if (k && k->size.count(prm)) {
                const auto& sp = k->size.at(prm);
                p->size[prm] = std::max(sp.lo, getOr(p->size, prm, sp.dflt) * (1.0 - amount));
            }
        } else {
            const double cur = getOr(p->size, t.axis, axisRest(t));
            p->size[t.axis] = clampd(cur + t.dir * amount, t.lo, t.hi);
        }
        p->q = (p->q * 3 + q) / 4;
        p->treated.push_back(t.id);
    } else if (t.cls == "condition") { // a craftsman writes the canonical pattern into the log
        ExposeResult R;
        for (const auto& s : t.pattern) {
            logEvent(*p, PartEvent{s.event, canonicalAt(s), std::max(1, s.hold)});
            if (&s != &t.pattern.back()) continue;
            settle(d, *p, q, nullptr, R);
        }
    } else if (t.cls == "convert") {
        const double V = partVolume(d, *p) * p->count;
        const PartKindDef* nk = d.parts.kind(t.toKind);
        if (!nk) return out;
        VarCtx c;
        for (const auto& [n, v] : p->p) c.v[n] = v;
        for (const auto& [n, r] : t.params) c.v[n] = clampd(getOr(in.params, n, r[2]), r[0], r[1]);
        c.v["q"] = q;
        c.v["skill"] = q;
        Part np = pieceLike(*p, t.toKind, roleFor(*nk, p->role));
        np.id = p->id;
        np.parent = p->parent;
        np.onSurface = p->onSurface;
        np.onPoint = p->onPoint;
        np.zone = p->zone;
        setDefaults(*nk, np);
        for (const auto& [key, e] : t.derive) {
            const double v = e.eval(c);
            if (key == "thick") { // relative thickness of the result
                const char* tp = nk->size.count("thick") ? "thick" : "radius";
                if (nk->size.count(tp)) {
                    const auto& sp = nk->size.at(tp);
                    np.size[tp] = clampd(sp.dflt * std::max(0.05, v), sp.lo, sp.hi);
                }
            } else {
                np.p[key] = clamp01(v);
            }
        }
        np.q = (p->q + q) / 2;
        fitVolume(d, np, V);
        np.treated.push_back(t.id);
        *p = np;
    } else if (t.cls == "divide") {
        std::vector<Part> made;
        const double qq = (p->q + q) / 2;
        if (!t.patternFrom.empty()) {
            const CutPatternDef* cp = cutOf(d, in);
            if (!cp) return out;
            const CutPlan pl = planCut(d, t, *p, *cp, q);
            const double thick = getOr(p->size, "thick", 0.003);
            for (size_t i = 0; i < cp->pieces.size(); ++i) {
                const auto& cpc = cp->pieces[i];
                const bool strip = cpc.zone.empty() && d.parts.kind("band") && d.parts.kind("band")->allowsRole(cpc.role);
                const std::string kind = strip ? "band" : "sheet";
                const PartKindDef* pk = d.parts.kind(kind);
                Part np = pieceLike(*p, kind, pk ? roleFor(*pk, cpc.role) : cpc.role);
                if (pk) setDefaults(*pk, np);
                np.zone = cpc.zone;
                np.q = qq;
                np.size["thick"] = thick;
                if (!strip && !cpc.zone.empty()) { // cut to the measure: as tall as the zone
                    auto zs = d.parts.zoneSize.find(cpc.zone);
                    const double h = zs == d.parts.zoneSize.end() ? 0.5 : getOr(zs->second, "height", 0.5);
                    np.size["length"] = h;
                    np.size["width"] = pl.area[i] / std::max(1e-6, h);
                } else {
                    np.size["width"] = pk ? pk->size.at("width").dflt : 0.03;
                    np.size["length"] = pl.area[i] / std::max(1e-6, np.size["width"]);
                }
                if (pk) { // past the kind's max: several strips of the same area
                    const double hi = pk->size.at("length").hi;
                    if (np.size["length"] > hi) {
                        np.count = static_cast<int>(std::ceil(np.size["length"] / hi));
                        np.size["length"] /= np.count;
                    }
                }
                np.treated.push_back(t.id);
                made.push_back(np);
            }
            if (pl.offcut > 1e-6) { // what is left of the cloth, a square-ish scrap
                Part off = pieceLike(*p, "sheet", "covering");
                if (const PartKindDef* sk = d.parts.kind("sheet")) setDefaults(*sk, off);
                off.size["thick"] = thick;
                off.size["width"] = std::min(getOr(p->size, "width", 0.5), std::sqrt(pl.offcut));
                off.size["length"] = pl.offcut / std::max(1e-6, off.size["width"]);
                off.q = qq;
                made.push_back(off);
            }
        } else {
            const int n = in.count > 0 ? in.count : std::max(2, t.piecesLo);
            const double w = wasteOf(t, q);
            const double L = getOr(p->size, "length", 0.0) * p->count;
            for (int i = 0; i < n; ++i) {
                Part np = *p;
                np.count = 1;
                np.size["length"] = L * (1 - w) / n;
                np.q = qq;
                np.treated.push_back(t.id);
                made.push_back(np);
            }
        }
        std::vector<Assembly> all;
        for (auto& m : made) {
            Assembly pa = bare(d, m, a);
            pa.history.push_back(t.id);
            recognizeAssembly(d, pa);
            all.push_back(std::move(pa));
        }
        if (pieces) *pieces = all;
        return all.empty() ? out : all.front();
    }
    out.history.push_back(t.id);
    recognizeAssembly(d, out);
    return out;
}

std::string guessReshape(const CraftData& d, const Assembly& a, int part, const std::string& surface,
                         const Workplace& wp) {
    for (const auto& t : d.parts.transforms) {
        if (t.cls != "reshape") continue;
        OpInput in;
        in.op = t.id;
        in.part = part;
        in.surfaces = {surface};
        if (checkTransform(d, a, in, wp).empty()) return t.id;
    }
    return "";
}

ExposeResult exposePart(const CraftData& d, Assembly& a, int part, const PartEvent& ev, double q,
                        std::uint64_t seed, std::uint64_t tick) {
    ExposeResult R;
    if (a.parts.empty()) return R;
    Part* p = a.part(part == 0 ? a.parts.front().id : part);
    if (!p || ev.event.empty() || ev.event[0] == '@') return R;
    logEvent(*p, ev);
    Roll roll(seed, static_cast<std::uint64_t>(p->id), tick, p->log.size());
    settle(d, *p, q, &roll, R);
    if (!R.fired.empty()) {
        for (const auto& f : R.fired) a.history.push_back(f);
        recognizeAssembly(d, a);
    }
    return R;
}

ExposeResult exposeAll(const CraftData& d, Assembly& a, const PartEvent& ev, double q, std::uint64_t seed,
                       std::uint64_t tick) {
    ExposeResult R;
    std::vector<int> ids;
    for (const auto& p : a.parts) ids.push_back(p.id);
    for (int id : ids) {
        ExposeResult r = exposePart(d, a, id, ev, q, seed, tick);
        R.fired.insert(R.fired.end(), r.fired.begin(), r.fired.end());
        R.flaws.insert(R.flaws.end(), r.flaws.begin(), r.flaws.end());
    }
    return R;
}

} // namespace lr::sim::craft
