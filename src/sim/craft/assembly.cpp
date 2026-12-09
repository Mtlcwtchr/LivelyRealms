#include "sim/craft/assembly.hpp"
#include "sim/craft/salvage.hpp"
#include "sim/craft/transform.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace lr::sim::craft {

namespace {

constexpr double kPi = 3.14159265358979323846;

double clamp01(double v) { return std::min(1.0, std::max(0.0, v)); }
double clampd(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

double getOr(const std::map<std::string, double>& m, const std::string& k, double dflt) {
    auto it = m.find(k);
    return it == m.end() ? dflt : it->second;
}

std::uint64_t mix64(std::uint64_t z) {
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

std::uint64_t hashStr(std::uint64_t h, const std::string& s) {
    for (unsigned char c : s) h = mix64(h ^ c);
    return mix64(h ^ s.size());
}

std::uint64_t hashNum(std::uint64_t h, double v) {
    return mix64(h ^ static_cast<std::uint64_t>(std::llround(v * 1e6)));
}

const PartsData& P(const CraftData& d) { return d.parts; }

std::string shapeOf(const CraftData& d, const Part& p) {
    const PartKindDef* k = P(d).kind(p.kind);
    return k ? k->shape : p.kind;
}

double sz(const Part& p, const char* k) { return getOr(p.size, k, 0.0); }

bool axialShape(const std::string& s) { return s == "rod" || s == "spike" || s == "cord"; }

// Dimensions of one instance: L along its main axis, W across, T the thinnest.
struct Dims {
    double L = 0, W = 0, T = 0;
};

Dims dimsOf(const CraftData& d, const Part& p) {
    const std::string s = shapeOf(d, p);
    Dims r;
    if (s == "disc") r = {2 * sz(p, "radius"), 2 * sz(p, "radius"), sz(p, "thick")};
    else if (s == "plate" || s == "sheet" || s == "band") r = {sz(p, "length"), sz(p, "width"), sz(p, "thick")};
    else if (s == "rod" || s == "cord") r = {sz(p, "length"), 2 * sz(p, "radius"), 2 * sz(p, "radius")};
    else if (s == "shell") r = {sz(p, "height"), sz(p, "girth") / kPi, sz(p, "girth") / kPi};
    else if (s == "block") r = {sz(p, "length"), sz(p, "width"), sz(p, "height")};
    else if (s == "bead" || s == "lump") r = {2 * sz(p, "radius"), 2 * sz(p, "radius"), 2 * sz(p, "radius")};
    else if (s == "spike") r = {sz(p, "length"), 2 * sz(p, "base"), 2 * sz(p, "base")};
    else if (s == "ring") r = {2 * sz(p, "radius"), 2 * sz(p, "radius"), 2 * sz(p, "thick")};
    else if (s == "vessel") r = {sz(p, "height"), 2 * sz(p, "radius"), 2 * sz(p, "radius")};
    else if (s == "loose") {
        double c = std::cbrt(std::max(0.0, sz(p, "volume")));
        r = {c, c, c};
    }
    if (r.W > r.L && s != "disc") std::swap(r.L, r.W);
    return r;
}

double hollowShare(const Part& p) { return clampd(getOr(p.size, "hollow", 0.0), 0.0, 0.95); } // reshape hollow_out

double volumeOf(const CraftData& d, const Part& p) { // one instance, m3 of material
    const std::string s = shapeOf(d, p);
    if (s == "block") return sz(p, "length") * sz(p, "width") * sz(p, "height") * (1.0 - hollowShare(p));
    if (s == "rod") return kPi * sz(p, "radius") * sz(p, "radius") * sz(p, "length") * (1.0 - hollowShare(p));
    if (s == "disc") return kPi * sz(p, "radius") * sz(p, "radius") * sz(p, "thick");
    if (s == "plate" || s == "sheet" || s == "band") return sz(p, "length") * sz(p, "width") * sz(p, "thick");
    if (s == "rod" || s == "cord") return kPi * sz(p, "radius") * sz(p, "radius") * sz(p, "length");
    if (s == "shell") return sz(p, "girth") * sz(p, "height") * sz(p, "thick");
    if (s == "block") return sz(p, "length") * sz(p, "width") * sz(p, "height");
    if (s == "bead" || s == "lump") return 4.0 / 3.0 * kPi * std::pow(sz(p, "radius"), 3);
    if (s == "spike") return kPi * sz(p, "base") * sz(p, "base") * sz(p, "length") / 3.0;
    if (s == "ring") return 2 * kPi * sz(p, "radius") * kPi * sz(p, "thick") * sz(p, "thick");
    if (s == "vessel") {
        double r = sz(p, "radius"), h = sz(p, "height");
        return (2 * kPi * r * h + kPi * r * r) * sz(p, "thick");
    }
    if (s == "loose") return sz(p, "volume");
    return 0.0;
}

double hollowOf(const CraftData& d, const Part& p) { // m3 inside
    const PartKindDef* k = P(d).kind(p.kind);
    if (k && !k->hollow && hollowShare(p) > 0) { // a hollowed block or log (reshape hollow_out)
        const std::string s = shapeOf(d, p);
        if (s == "block") return sz(p, "length") * sz(p, "width") * sz(p, "height") * hollowShare(p);
        if (s == "rod") return kPi * sz(p, "radius") * sz(p, "radius") * sz(p, "length") * hollowShare(p);
    }
    if (!k || !k->hollow) return 0.0;
    double r = std::max(0.0, sz(p, "radius") - sz(p, "thick")), h = std::max(0.0, sz(p, "height") - sz(p, "thick"));
    return kPi * r * r * h;
}

double surfaceArea(const CraftData& d, const Part& p, const std::string& surf) {
    const std::string s = shapeOf(d, p);
    const double r = sz(p, "radius"), t = sz(p, "thick"), l = sz(p, "length"), w = sz(p, "width");
    if (s == "disc") return surf == "rim" ? 2 * kPi * r * t : kPi * r * r;
    if (s == "plate" || s == "sheet") return surf == "edge" ? 2 * (l + w) * t : l * w;
    if (s == "band") return l * w;
    if (s == "rod" || s == "cord") return (surf == "tip" || surf == "butt") ? kPi * r * r : 2 * kPi * r * l;
    if (s == "shell") return surf == "rim" ? 2 * sz(p, "girth") * t : sz(p, "girth") * sz(p, "height");
    if (s == "block") {
        double h = sz(p, "height");
        return surf == "side" ? 2 * (l + w) * h : l * w;
    }
    if (s == "bead" || s == "lump") return 4 * kPi * r * r;
    if (s == "spike") {
        double b = sz(p, "base");
        if (surf == "butt") return kPi * b * b;
        if (surf == "tip") return 0.0;
        return kPi * b * std::sqrt(b * b + l * l);
    }
    if (s == "ring") return 2 * kPi * r * kPi * t;
    if (s == "vessel") {
        double h = sz(p, "height");
        if (surf == "rim") return 2 * kPi * r * t;
        if (surf == "bottom") return kPi * r * r;
        return 2 * kPi * r * h + kPi * r * r;
    }
    return 0.0;
}

std::string facingOf(const CraftData& d, const std::string& surf) {
    const SurfaceDef* s = P(d).surface(surf);
    return s ? s->facing : "";
}

// The first out-facing surface of a part kind (the face of a shield, the outside of a shell).
std::string faceOf(const CraftData& d, const Part& p) {
    const PartKindDef* k = P(d).kind(p.kind);
    if (!k) return "";
    for (const auto& s : k->surfaces)
        if (facingOf(d, s) == "out") return s;
    return k->surfaces.empty() ? "" : k->surfaces.front();
}

double prop(const Part& p, const char* k, double dflt = 0.0) { return getOr(p.p, k, dflt); }

const MaterialDef* matOf(const CraftData& d, const std::string& id) { return d.material(id); }

double matProp(const CraftData& d, const std::string& mat, const char* k) {
    const MaterialDef* m = matOf(d, mat);
    return m ? getOr(m->p, k, 0.0) : 0.0;
}

bool matTagged(const CraftData& d, const std::string& mat, const std::vector<std::string>& tags) {
    if (tags.empty()) return true;
    const MaterialDef* m = matOf(d, mat);
    if (!m) return false;
    for (const auto& t : tags)
        if (contains(m->tags, t)) return true;
    return false;
}

double layerMass(const CraftData& d, const Part& p, const PartLayer& l) {
    if (l.kind == "fill") return hollowOf(d, p) * l.coverage * densityKg(d, l.material) * P(d).param("fill_packing", 0.3);
    return surfaceArea(d, p, l.surface) * l.coverage * l.thick * densityKg(d, l.material);
}

double partMass(const CraftData& d, const Part& p) { // all instances, with layers
    double m = volumeOf(d, p) * densityKg(d, p.material);
    for (const auto& l : p.layers) m += layerMass(d, p, l);
    return m * std::max(1, p.count);
}

bool hasFlawId(const Assembly& a, const std::string& id) {
    for (const auto& p : a.parts) {
        if (contains(p.flaws, id)) return true;
        for (const auto& l : p.layers)
            if (contains(l.flaws, id)) return true;
    }
    return false;
}

// --- metrics --------------------------------------------------------------------------

struct Layout {
    std::map<int, double> lo, hi; // axial extent of each part
    double minX = 0, maxX = 0;
};

std::vector<int> childrenOf(const Assembly& a, int id) {
    std::vector<int> c;
    for (const auto& p : a.parts)
        if (p.parent == id) c.push_back(p.id);
    return c;
}

Layout layoutOf(const CraftData& d, const Assembly& a) {
    Layout L;
    if (a.parts.empty()) return L;
    const double overlap = P(d).param("socket_overlap", 0.15);
    std::function<void(int)> place = [&](int id) {
        const Part* p = a.part(id);
        for (int cid : childrenOf(a, id)) {
            const Part* c = a.part(cid);
            Dims dc = dimsOf(d, *c);
            double ext = axialShape(shapeOf(d, *c)) ? dc.L : dc.W;
            double plo = L.lo[id], phi = L.hi[id];
            if (c->onPoint == "tip") {
                L.lo[cid] = phi - overlap * ext;
                L.hi[cid] = L.lo[cid] + ext;
            } else if (c->onPoint == "butt") {
                L.hi[cid] = plo + overlap * ext;
                L.lo[cid] = L.hi[cid] - ext;
            } else {
                double mid = (plo + phi) / 2;
                const std::string role = c->role;
                if (role == "grip" || role == "handle") mid = plo + std::min(phi - plo, 0.3) / 2;
                L.lo[cid] = mid - std::min(ext, phi - plo) / 2;
                L.hi[cid] = mid + std::min(ext, phi - plo) / 2;
            }
            (void)p;
            place(cid);
        }
    };
    const Part& r = a.parts.front();
    L.lo[r.id] = 0;
    L.hi[r.id] = dimsOf(d, r).L;
    place(r.id);
    L.minX = 1e300;
    L.maxX = -1e300;
    for (const auto& [id, v] : L.lo) L.minX = std::min(L.minX, v);
    for (const auto& [id, v] : L.hi) L.maxX = std::max(L.maxX, v);
    return L;
}

bool isUnder(const Assembly& a, int id, int ancestor) {
    for (const Part* p = a.part(id); p && p->parent >= 0; p = a.part(p->parent))
        if (p->parent == ancestor) return true;
    return false;
}

double strengthOf(const CraftData& d, double thick, double h, double t) {
    const double ref = P(d).param("strength_ref_thick", 0.02);
    return thick / ref * (P(d).param("strength_hard", 0.6) * h + P(d).param("strength_tough", 0.4) * t);
}

void computeMetrics(const CraftData& d, Assembly& a) {
    auto& M = a.m;
    M.clear();
    if (a.parts.empty()) return;
    const PartsData& pd = P(d);
    const Part& root = a.parts.front();
    const Dims rd = dimsOf(d, root);
    Layout L = layoutOf(d, a);

    // mass, centre of mass
    double mass = 0, mx = 0;
    std::map<int, double> pm;
    for (const auto& p : a.parts) {
        double m = partMass(d, p);
        pm[p.id] = m;
        mass += m;
        mx += m * (L.lo[p.id] + L.hi[p.id]) / 2;
    }
    M["mass"] = mass;
    const double length = std::max(1e-6, L.maxX - L.minX);
    M["length"] = length;
    double width = rd.W;
    for (const auto& p : a.parts)
        if (p.onSurface.empty()) width = std::max(width, dimsOf(d, p).W);
    M["width"] = width;
    double thick = rd.T, protrude = 0;
    for (const auto& l : root.layers)
        if (l.kind != "fill") thick += l.thick;
    for (const auto& p : a.parts)
        if (p.parent == root.id && !p.onSurface.empty() && facingOf(d, p.onSurface) == "out")
            protrude = std::max(protrude, dimsOf(d, p).L);
    M["thick"] = thick + protrude;
    M["com"] = mass > 0 ? clamp01((mx / mass - L.minX) / length) : 0.5;

    // head: whatever hangs on the tip of the root (with its own children)
    double head = 0;
    for (const auto& p : a.parts)
        if (p.id != root.id) {
            int top = p.id;
            while (a.part(top) && a.part(top)->parent != root.id && a.part(top)->parent >= 0) top = a.part(top)->parent;
            const Part* t = a.part(top);
            if (t && t->parent == root.id && t->onPoint == "tip" && t->onSurface.empty()) head += pm[p.id];
        }
    M["head_mass"] = head;
    M["head_ratio"] = mass > 0 ? head / mass : 0.0;

    // grip position along the axis (0 = butt end)
    double grip = 0;
    for (const auto& p : a.parts)
        if (p.role == "grip" || p.role == "handle") {
            grip = ((L.lo[p.id] + L.hi[p.id]) / 2 - L.minX) / length;
            break;
        }
    M["grip_pos"] = clamp01(grip);

    // surfaces of the root
    const PartKindDef* rk = pd.kind(root.kind);
    double area = 0;
    if (rk)
        for (const auto& s : rk->surfaces) {
            double ar = surfaceArea(d, root, s);
            M["area." + s] = ar;
            if (facingOf(d, s) == "out") area = std::max(area, ar);
        }
    M["area"] = area;
    const std::string rs = shapeOf(d, root);
    const bool rounded = rs == "shell" || rs == "vessel" || rs == "ring" || rs == "bead" || rs == "lump";
    double flat = 0;
    if (!rounded) {
        double mn = std::min(rd.L, rd.W);
        flat = mn > 0 ? clamp01(1.0 - pd.param("flat_k", 4.0) * rd.T / mn) : 0.0;
        if (rk && rk->flexible) flat *= pd.param("flexible_flat", 0.5);
    }
    M["flatness"] = flat;
    M["curvature"] = rounded ? 1.0 : clamp01(getOr(root.size, "curve", 0.0));

    // edges and points
    double edge = 0, studs = 0, tipPt = 0;
    const double eref = pd.param("edge_thick_ref", 0.006);
    // reshape axes (F1b): edge_angle 1 = as made, lower = keener; roughness 0.5 = as made
    auto keen = [&](const Part& p) {
        const double ea = getOr(p.size, "edge_angle", 1.0), rough = getOr(p.size, "roughness", 0.5);
        return std::max(0.1, 1.0 + pd.param("edge_keen_k", 0.8) * (1.0 - ea)) * (1.1 - 0.2 * clamp01(rough));
    };
    for (const auto& p : a.parts) {
        const std::string s = shapeOf(d, p);
        const Dims dp = dimsOf(d, p);
        const double h = prop(p, "hardness");
        if ((s == "plate" || s == "disc" || s == "spike") &&
            (p.id == root.id || p.role == "blade" || p.role == "edge" || p.role == "head")) {
            double thin = dp.T > 0 ? clamp01(eref / dp.T) : 0.0;
            if (s == "spike") thin = clamp01(dp.L / std::max(1e-6, dp.W) / 4.0);
            edge = std::max(edge, prop(p, "edge") * (0.6 + 0.4 * h) * thin * keen(p));
        }
        if (s == "spike") {
            const double slender = dp.L / std::max(1e-6, dp.W / 2); // length over base radius
            const bool sharp = slender >= pd.param("point_slender", 1.5);
            const bool atTip = p.id == root.id || (p.onPoint == "tip" && p.onSurface.empty() &&
                                                   (p.parent == root.id || isUnder(a, p.parent, root.id)));
            if (atTip) tipPt = std::max(tipPt, (sharp ? 1.0 : 0.6) * (0.5 + 0.5 * h) * std::min(1.0, keen(p)));
            else if (sharp) studs += p.count * (0.5 + 0.5 * h) * pd.param("stud_point", 0.06);
        }
    }
    if (rs == "rod" && getOr(root.size, "taper", 0.0) > 0) // a stake: the point is the wood itself, harder when fire-hardened
        tipPt = std::max(tipPt, clamp01(getOr(root.size, "taper", 0.0)) * (0.3 + 0.5 * prop(root, "hardness")) *
                                    std::min(1.2, keen(root)));
    M["edge_sharp"] = clamp01(edge);
    M["point"] = clamp01(studs);
    M["tip_point"] = clamp01(tipPt);
    M["smoothness"] = 1.0 - clamp01(getOr(root.size, "roughness", 0.5)); // polish (F1b)

    // hollow volume, litres, less what fills it
    double hollow = 0;
    for (const auto& p : a.parts) {
        double v = hollowOf(d, p) * 1000.0 * p.count;
        for (const auto& l : p.layers)
            if (l.kind == "fill") v *= (1.0 - clamp01(l.coverage));
        hollow += v;
    }
    M["hollow_volume"] = hollow;

    // shells around zones of the body
    for (const auto& z : pd.zones) {
        M["coverage." + z.id] = 0.0;
        M["gap." + z.id] = 1.0;
    }
    double wrapBest = 0;
    for (const auto& p : a.parts) {
        if (shapeOf(d, p) != "shell") continue;
        const double girth = sz(p, "girth"), height = sz(p, "height");
        std::string zone = p.zone;
        if (zone.empty()) zone = girth <= pd.param("head_girth_max", 0.75) ? "head" : "torso";
        auto zs = pd.zoneSize.find(zone);
        const double zg = zs == pd.zoneSize.end() ? 0.95 : getOr(zs->second, "girth", 0.95);
        const double zh = zs == pd.zoneSize.end() ? 0.55 : getOr(zs->second, "height", 0.55);
        double wrap = girth >= zg ? std::min(1.0, zg * pd.param("loose_fit", 1.3) / girth) : girth / zg;
        bool fastened = false;
        for (const auto& c : a.parts)
            if ((c.role == "fastener" || c.role == "binder" || c.role == "strap") &&
                (c.parent == p.id || isUnder(a, c.id, p.id)))
                fastened = true;
        if (!fastened) wrap *= pd.param("open_wrap", 0.6);
        wrap = clamp01(wrap);
        wrapBest = std::max(wrapBest, wrap);
        const double cov = clamp01(wrap * std::min(1.0, height / zh));
        M["coverage." + zone] = std::max(M["coverage." + zone], cov);
        double plateCov = 0;
        for (const auto& l : p.layers)
            if (l.kind == "plate") plateCov = std::max(plateCov, l.coverage * (contains(l.flaws, "loose_joint") ? 0.85 : 1.0));
        M["gap." + zone] = std::min(M["gap." + zone], 1.0 - plateCov);
    }
    M["wrap"] = wrapBest;

    // hold: something to take it by
    double graspable = 0, strapFit = 0;
    const double rmax = pd.param("grasp_radius_max", 0.03), lmax = pd.param("grasp_length_max", 3.5);
    for (const auto& p : a.parts) {
        const std::string s = shapeOf(d, p);
        const bool handRole = p.role == "grip" || p.role == "handle" || p.role == "shaft" || p.role == "strap";
        if ((s == "rod" && sz(p, "radius") <= rmax && sz(p, "length") <= lmax && (handRole || p.id == root.id)) ||
            ((s == "band" || s == "cord") && handRole))
            graspable = 1;
        for (const auto& l : p.layers)
            if (l.kind == "coat" && s == "rod" && facingOf(d, l.surface) == "side") graspable = 1;
        if (p.parent == root.id && (p.role == "strap" || p.role == "grip" || p.role == "handle") &&
            facingOf(d, p.onSurface) == "in")
            strapFit = 1;
    }
    M["graspable"] = std::max(graspable, strapFit);
    M["strap_fit"] = strapFit;

    // strength of the face: the root itself plus what lies on its face (half of the back)
    double ls = strengthOf(d, rd.T, prop(root, "hardness"), prop(root, "toughness"));
    const std::string face = faceOf(d, root);
    double outerHard = -1;
    for (const auto& l : root.layers) {
        if (l.kind == "fill" || l.kind == "inlay") continue;
        const double s = strengthOf(d, l.thick, matProp(d, l.material, "hardness"), matProp(d, l.material, "toughness")) *
                         l.coverage;
        const std::string f = facingOf(d, l.surface);
        if (l.surface == face) {
            ls += s;
            outerHard = std::max(outerHard, matProp(d, l.material, "hardness"));
        } else if (f == "in") {
            ls += 0.5 * s;
        }
    }
    if (outerHard > prop(root, "hardness")) ls += pd.param("hard_outside_bonus", 0.1);
    M["layer_strength"] = clampd(ls, 0.0, 1.5);

    double joint = 1.0;
    for (const auto& p : a.parts)
        if (p.id != root.id) joint = std::min(joint, p.joint * (contains(p.flaws, "loose_joint") ? 0.6 : 1.0));
    M["joint"] = joint;

    M["trophy"] = trophyScore(d, a); // LR-283: piece x creature x visibility (salvage.json trophy)

    double value = 0;
    for (const auto& p : a.parts) {
        const MaterialDef* m = matOf(d, p.material);
        const double w = m ? m->worth : 1.0;
        if (p.role == "trim") value += pd.param("value_trim", 0.04) * p.count * w;
        if (m && contains(m->tags, "precious")) value += pd.param("value_precious", 0.3);
        for (const auto& l : p.layers)
            if (l.kind == "inlay" || (l.kind == "coat" && matTagged(d, l.material, {"dye"})))
                value += pd.param("value_inlay", 0.25);
    }
    M["value"] = clamp01(value);
}

// --- expressions over an assembly ------------------------------------------------------

struct AsmCtx : ExprCtx {
    const CraftData& d;
    const Assembly& a;
    const std::map<std::string, double>* fn = nullptr;
    std::map<std::string, double> extra;
    AsmCtx(const CraftData& dd, const Assembly& aa) : d(dd), a(aa) {}

    double roleVar(const std::string& role, const std::string& k) const {
        double m = 0, s = 0;
        bool any = false;
        for (const auto& p : a.parts) {
            if (p.role != role) continue;
            any = true;
            const double pm = partMass(d, p);
            if (k == "mass") {
                s += pm;
                continue;
            }
            double v = 0;
            if (k == "q") v = p.q;
            else if (k == "count") v = p.count;
            else if (k == "len") v = dimsOf(d, p).L;
            else v = getOr(p.p, k, 0.0);
            s += v * std::max(pm, 1e-9);
            m += std::max(pm, 1e-9);
        }
        if (!any) return 0.0;
        return k == "mass" ? s : (m > 0 ? s / m : 0.0);
    }

    double var(const std::string& n) const override {
        if (auto e = extra.find(n); e != extra.end()) return e->second;
        if (n == "q") return a.q;
        if (n == "form_score") return a.improvised ? 1.0 : a.formScore;
        if (n == "parts") return static_cast<double>(a.parts.size());
        if (auto f = a.m.find(n); f != a.m.end()) return f->second;
        if (fn) {
            if (auto f = fn->find(n); f != fn->end()) return f->second;
        } else if (auto f = a.fn.find(n); f != a.fn.end()) {
            return f->second;
        }
        const size_t dot = n.find('.');
        if (dot == std::string::npos) return 0.0;
        const std::string head = n.substr(0, dot), k = n.substr(dot + 1);
        if (head == "layer") {
            int c = 0;
            for (const auto& p : a.parts)
                for (const auto& l : p.layers)
                    if (l.kind == k) ++c;
            return c;
        }
        if (head == "mat") return a.parts.empty() ? 0.0 : getOr(a.parts.front().p, k, 0.0);
        if (head == "root") {
            if (a.parts.empty()) return 0.0;
            if (k == "count") return a.parts.front().count;
            return getOr(a.parts.front().p, k, 0.0);
        }
        return roleVar(head, k);
    }
    double sym(const std::string& f, const std::string& arg) const override {
        if (f == "has") return a.countRole(arg) > 0 ? 1.0 : 0.0;
        if (f == "count") return a.countRole(arg);
        if (f == "role") return !a.parts.empty() && a.parts.front().role == arg ? 1.0 : 0.0;
        if (f == "mass") {
            if (arg.empty()) return assemblyMass(d, a);
            return roleVar(arg, "mass");
        }
        if (f == "flaw") return hasFlawId(a, arg) ? 1.0 : 0.0;
        if (f == "tag") {
            for (const auto& p : a.parts)
                if (p.tags.count(arg)) return 1.0;
            return 0.0;
        }
        return 0.0;
    }
};

// --- building parts --------------------------------------------------------------------

Part makePart(const CraftData& d, const Piece& pc, const std::string& role) {
    Part p;
    p.kind = pc.kind;
    p.material = pc.material;
    p.role = role;
    p.q = pc.q;
    p.count = std::max(1, pc.count);
    p.zone = pc.zone;
    p.origin = pc.origin;
    p.story = pc.story;
    p.owner = pc.owner;
    p.flaws = pc.flaws;
    if (const PartKindDef* k = P(d).kind(pc.kind))
        for (const auto& [name, sp] : k->size) p.size[name] = clampd(getOr(pc.size, name, sp.dflt), sp.lo, sp.hi);
    for (const auto& [name, v] : pc.size)
        if (!p.size.count(name)) p.size[name] = v; // extra params (curve, taper, edge_angle)
    if (const MaterialDef* m = d.material(pc.material)) {
        p.p = m->p;
        p.tags.insert(m->tags.begin(), m->tags.end());
    }
    return p;
}

std::string defaultRole(const CraftData& d, const PartsOpDef& op, const Piece& pc, const std::string& surface,
                        const std::string& point) {
    if (!pc.role.empty()) return pc.role;
    const PartKindDef* k = P(d).kind(pc.kind);
    auto ok = [&](const std::string& r) { return !k || k->allowsRole(r); };
    if (op.joins) {
        if (point == "butt")
            for (const char* r : {"handle", "grip"})
                if (ok(r)) return r;
        for (const char* r : {"head", "blade", "edge"})
            if (ok(r)) return r;
    }
    if (facingOf(d, surface) == "in")
        for (const char* r : {"strap", "grip", "handle"})
            if (ok(r)) return r;
    if (surface == "side" || surface == "outer")
        for (const char* r : {"grip", "fastener"})
            if (ok(r) && (shapeOf(d, makePart(d, pc, "")) == "cord" || shapeOf(d, makePart(d, pc, "")) == "band"))
                return r;
    for (const char* r : {"trim", "fastener", "strap"})
        if (ok(r)) return r;
    return k && !k->roles.empty() ? k->roles.front() : "trim";
}

double binderStrength(const CraftData& d, const std::vector<Piece>* b) {
    if (!b || b->empty()) return -1.0;
    const Piece& p = b->front();
    const double t = matProp(d, p.material, "toughness"), f = matProp(d, p.material, "fiber"),
                 h = matProp(d, p.material, "hardness");
    return clamp01(0.4 + 0.4 * std::max({t, f, h}) + (matTagged(d, p.material, {"adhesive"}) ? 0.15 : 0.0));
}

const std::vector<Piece>* slot(const OpInput& in, const std::string& s) {
    auto it = in.slots.find(s);
    return it == in.slots.end() || it->second.empty() ? nullptr : &it->second;
}

int pieceCount(const std::vector<Piece>* v) {
    int n = 0;
    if (v)
        for (const auto& p : *v) n += std::max(1, p.count);
    return n;
}

int depthOf(const Assembly& a) {
    int dmax = 0;
    for (const auto& p : a.parts) dmax = std::max(dmax, p.depth);
    return dmax;
}

// Graft a whole thing under `parent` (item as a part).
int graft(Assembly& out, const Assembly& thing, int parent, const std::string& surface, const std::string& point,
          const std::string& pattern, const std::string& role, double joint) {
    std::map<int, int> ids;
    const int tid = out.nextThing++;
    int rootNew = -1;
    for (const auto& p : thing.parts) ids[p.id] = out.nextId++;
    for (const auto& p : thing.parts) {
        Part c = p;
        c.id = ids[p.id];
        c.thing = tid;
        c.depth = p.depth + 1;
        if (p.parent < 0) {
            c.parent = parent;
            c.onSurface = surface;
            c.onPoint = point;
            c.pattern = pattern;
            c.joint = joint;
            if (!role.empty()) c.role = role;
            rootNew = c.id;
        } else {
            c.parent = ids.count(p.parent) ? ids[p.parent] : parent;
        }
        out.parts.push_back(c);
    }
    return rootNew;
}

std::string surfaceFor(const CraftData& d, const Part& p, const std::vector<std::string>& want) {
    const PartKindDef* k = P(d).kind(p.kind);
    if (!k) return "";
    for (const auto& w : want)
        if (k->hasSurface(w)) return w;
    return "";
}

std::string skillOf(const CraftData& d, const PartsOpDef& op, const OpInput& in) {
    for (const auto& [slotName, pieces] : in.slots)
        for (const auto& pc : pieces)
            for (const auto& [tag, sk] : op.skillBy)
                if (matTagged(d, pc.material, {tag})) return sk;
    return op.skill;
}

struct Numbers {
    double diff = 0, comp = 0, margin = 0;
    std::string skill;
};

double traitMod(const CraftData& d, const Actor& a, const char* key) {
    double s = 0.0;
    for (const auto& t : a.traits) {
        auto it = d.cfg.traitMods.find(t);
        if (it == d.cfg.traitMods.end()) continue;
        s += getOr(it->second, key, 0.0);
    }
    return s;
}

int instancesOf(const OpInput& in) {
    int n = 0;
    for (const auto& [s, v] : in.slots) n = std::max(n, pieceCount(&v));
    return std::max(1, in.count > 0 ? in.count : n);
}

Numbers numbersFor(const CraftData& d, const PartsOpDef& op, const OpInput& in, const Actor& a, const Workplace& wp) {
    Numbers n;
    n.skill = skillOf(d, op, in);
    n.diff = op.diff + P(d).param("diff_per_instance", 0.005) * (instancesOf(in) - 1);
    const double skill = getOr(a.skills, n.skill, d.cfg.novice);
    double tool = d.cfg.toolQualityBare;
    if (!op.tools.empty()) {
        tool = 0;
        for (const auto& tl : wp.tools)
            for (const auto& t : op.tools)
                if (contains(tl.tags, t)) tool = std::max(tool, tl.q);
    }
    double know = 0;
    int cnt = 0;
    for (const auto& [s, v] : in.slots)
        for (const auto& pc : v) {
            know += getOr(a.knowsMaterial, pc.material, 0.0);
            ++cnt;
        }
    if (cnt) know /= cnt;
    n.comp = skill + d.cfg.wTool * tool + d.cfg.wKnow * know + 0.05 * a.mood + d.cfg.repeatBonus * a.repeat;
    n.margin = n.comp - n.diff;
    return n;
}

Outcome outcomeOf(const CraftData& d, double z) {
    if (z < d.cfg.tRuin) return Outcome::Ruined;
    if (z < d.cfg.tOk) return Outcome::Flawed;
    if (z < d.cfg.tGood) return Outcome::Ok;
    if (z < d.cfg.tMaster) return Outcome::Good;
    return Outcome::Masterwork;
}

double triCdf(double x, double m, double w) { // u1+u2-1 scaled by w, centred on m
    if (w <= 0) return x < m ? 0.0 : 1.0;
    double t = (x - m) / w;
    if (t <= -1) return 0.0;
    if (t >= 1) return 1.0;
    return t < 0 ? 0.5 * (1 + t) * (1 + t) : 1 - 0.5 * (1 - t) * (1 - t);
}

int opTime(const PartsOpDef& op, const OpInput& in) { return op.time + op.timePer * std::max(0, instancesOf(in) - 1); }

} // namespace

// --- public ------------------------------------------------------------------------------

const Part* Assembly::part(int id) const {
    for (const auto& p : parts)
        if (p.id == id) return &p;
    return nullptr;
}
Part* Assembly::part(int id) {
    for (auto& p : parts)
        if (p.id == id) return &p;
    return nullptr;
}
int Assembly::countRole(const std::string& role) const {
    int c = 0;
    for (const auto& p : parts)
        if (p.role == role) c += std::max(1, p.count);
    return c;
}

double densityKg(const CraftData& d, const std::string& material) {
    const MaterialDef* m = d.material(material);
    double base = P(d).param("density_default", 1000.0);
    if (m)
        for (const auto& [tag, kg] : P(d).densityByTag)
            if (contains(m->tags, tag)) {
                base = kg;
                break;
            }
    const double dens = m ? getOr(m->p, "density", 0.5) : 0.5;
    return base * (0.5 + (dens > 0 ? dens : 0.5));
}

double assemblyMass(const CraftData& d, const Assembly& a) {
    double m = 0;
    for (const auto& p : a.parts) m += partMass(d, p);
    return m;
}

double partVolume(const CraftData& d, const Part& p) { return volumeOf(d, p); }
double partHollow(const CraftData& d, const Part& p) { return hollowOf(d, p); }
double partArea(const CraftData& d, const Part& p, const std::string& surface) { return surfaceArea(d, p, surface); }
Part partFrom(const CraftData& d, const Piece& pc, const std::string& role) { return makePart(d, pc, role); }
bool materialTagged(const CraftData& d, const std::string& material, const std::vector<std::string>& tags) {
    return matTagged(d, material, tags);
}

std::uint64_t assemblyHash(const Assembly& a) {
    std::uint64_t h = 0x51A7E5ull;
    for (const auto& p : a.parts) {
        h = hashStr(h, p.kind);
        h = hashStr(h, p.role);
        h = hashStr(h, p.material);
        h = mix64(h ^ static_cast<std::uint64_t>(p.id * 131 + p.parent * 7 + p.count));
        h = hashStr(h, p.onSurface + "|" + p.onPoint + "|" + p.pattern + "|" + p.zone + "|" + p.origin);
        for (const auto& [k, v] : p.size) h = hashNum(hashStr(h, k), v);
        for (const auto& l : p.layers) {
            h = hashStr(h, l.surface + "|" + l.kind + "|" + l.material + "|" + l.origin);
            h = hashNum(hashNum(h, l.thick), l.coverage);
        }
        for (const auto& f : p.flaws) h = hashStr(h, f);
        for (const auto& t : p.treated) h = hashStr(h, t);
    }
    return h;
}

Piece pieceOf(const CraftData& d, const Item& it) {
    Piece pc;
    auto lg = d.parts.legacy.find(it.shape);
    pc.kind = lg == d.parts.legacy.end() ? "lump" : lg->second;
    if (!d.parts.kind(pc.kind)) pc.kind = "lump";
    pc.material = it.material;
    pc.q = it.q;
    for (const auto& f : it.flaws) pc.flaws.push_back(f.id);
    const ShapeDef* sd = d.shape(it.shape);
    const double lenScale = static_cast<double>(it.len) / std::max(1, sd ? sd->lenDefault : 1);
    const double thickScale = static_cast<double>(it.thick) / std::max(1, sd ? sd->thick : 1);
    if (const PartKindDef* k = d.parts.kind(pc.kind))
        for (const auto& [name, sp] : k->size) {
            double v = sp.dflt;
            if (name == "length" || name == "girth" || name == "height" || name == "volume") v *= lenScale;
            else if (name == "thick" || name == "width") v *= thickScale;
            else if (name == "radius" && (pc.kind == "lump" || pc.kind == "bead")) v *= std::cbrt(std::max(0.05, it.frac));
            pc.size[name] = clampd(v, sp.lo, sp.hi);
        }
    if (const ShapeDef* s = d.shape(it.shape)) pc.role = s->role;
    return pc;
}

Assembly singlePart(const CraftData& d, const Piece& pc, const std::string& role) {
    Assembly a;
    Part p = makePart(d, pc, pc.role.empty() ? role : pc.role);
    p.id = a.nextId++;
    a.parts.push_back(p);
    a.q = pc.q;
    recognizeAssembly(d, a);
    return a;
}

Assembly liftItem(const CraftData& d, const Item& it) {
    if (!it.isAssembly()) {
        Piece pc = pieceOf(d, it);
        const PartKindDef* k = d.parts.kind(pc.kind);
        if (pc.role.empty() || (k && !k->allowsRole(pc.role))) pc.role = k && !k->roles.empty() ? k->roles.front() : "body";
        Assembly a = singlePart(d, pc, pc.role);
        a.q = it.q;
        a.maker = it.maker;
        recognizeAssembly(d, a);
        return a;
    }
    // root: the load-bearing piece
    size_t ri = 0;
    bool found = false;
    for (const char* r : {"shaft", "stave", "body", "blade", "handle"}) {
        for (size_t i = 0; i < it.parts.size() && !found; ++i)
            if (it.parts[i].role == r) {
                ri = i;
                found = true;
            }
        if (found) break;
    }
    Assembly a = liftItem(d, it.parts[ri].item.front());
    if (!it.parts[ri].role.empty() && !a.parts.empty()) a.parts.front().role = it.parts[ri].role;
    const std::string rootRole = it.parts[ri].role;
    for (size_t i = 0; i < it.parts.size(); ++i) {
        if (i == ri) continue;
        const auto& op = it.parts[i];
        const Item& pi = op.item.front();
        if (op.role == "binder") { // a lashing: a coat layer on the root
            PartLayer l;
            l.surface = surfaceFor(d, a.parts.front(), {"side", "outer", "edge", "rim"});
            l.kind = "coat";
            l.material = pi.material;
            l.thick = 0.002;
            l.coverage = 0.2;
            l.q = pi.q;
            if (!l.surface.empty()) a.parts.front().layers.push_back(l);
            continue;
        }
        std::string point = "tip";
        if (op.role == "handle" && (rootRole == "blade" || rootRole == "body")) point = "butt";
        if (op.role == "string") point = "mid";
        Assembly sub = liftItem(d, pi);
        graft(a, sub, a.parts.front().id, "", point, "", op.role, it.joint);
    }
    a.q = it.q;
    a.maker = it.maker;
    a.history.push_back("lift");
    recognizeAssembly(d, a);
    return a;
}

std::string checkOp(const CraftData& d, const Assembly& a, const OpInput& in, const Workplace& wp, std::string* arg) {
    auto fail = [&](const char* code, const std::string& what) {
        if (arg) *arg = what;
        return std::string(code);
    };
    const PartsData& pd = d.parts;
    const PartsOpDef* op = pd.op(in.op);
    if (!op && pd.transform(in.op)) return checkTransform(d, a, in, wp, arg);
    if (!op) return fail("wrong_kind", in.op);
    if (a.parts.empty()) return fail("no_surface", "");
    const int targetId = in.part == 0 ? a.parts.front().id : in.part;
    const Part* tgt = a.part(targetId);
    if (!tgt) return fail("no_surface", std::to_string(in.part));
    const PartKindDef* tk = pd.kind(tgt->kind);
    if (!tk) return fail("wrong_kind", tgt->kind);
    if (!op->tools.empty()) {
        bool ok = false;
        for (const auto& tl : wp.tools)
            for (const auto& t : op->tools)
                if (contains(tl.tags, t)) ok = true;
        if (!ok) return fail("no_tool", op->tools.front());
    }
    // inputs
    for (const auto& idef : op->inputs) {
        if (idef.slot == "a") continue; // the thing itself
        const auto* v = slot(in, idef.slot);
        const bool thingIn = (idef.slot == "b" || idef.slot == "pieces") && !in.things.empty();
        if (!v && !thingIn) {
            if (idef.optional) continue;
            return fail("wrong_kind", idef.slot);
        }
        if (!v) continue;
        const int n = pieceCount(v);
        if (n < idef.countLo || n > std::max(idef.countHi, idef.countLo))
            return fail("pattern_count", idef.slot);
        for (const auto& pc : *v) {
            if (!pd.kind(pc.kind)) return fail("wrong_kind", pc.kind);
            if (!d.material(pc.material)) return fail("wrong_tag", pc.material);
            if (!idef.kinds.empty() && !contains(idef.kinds, "any") && !contains(idef.kinds, pc.kind))
                return fail("wrong_kind", pc.kind);
            if (!matTagged(d, pc.material, idef.tags)) return fail("wrong_tag", pc.material);
        }
    }
    const LayerKindDef* lk = op->layer.empty() ? nullptr : pd.layer(op->layer);
    if (op->target == "surface") {
        if (in.surfaces.empty()) return fail("no_surface", "");
        for (const auto& s : in.surfaces) {
            if (!tk->hasSurface(s)) return fail("no_surface", s);
            int n = 0;
            for (const auto& l : tgt->layers)
                if (l.surface == s) ++n;
            if (n >= pd.limits.maxLayersPerSurface) return fail("no_surface", s);
        }
        const auto& first = op->inputs.front();
        const auto* v = slot(in, first.slot);
        if (v && lk && !matTagged(d, v->front().material, lk->tags)) return fail("wrong_tag", v->front().material);
        if (op->id == "cover" && v) {
            double need = 0, have = 0;
            for (const auto& s : in.surfaces) need += surfaceArea(d, *tgt, s);
            for (const auto& pc : *v) {
                Part pp = makePart(d, pc, "");
                have += surfaceArea(d, pp, "front") * std::max(1, pc.count);
            }
            if (have < pd.param("cover_area_need", 0.8) * need) return fail("too_small", first.slot);
        }
    } else if (op->target == "part") {
        if (op->needsHollow || (lk && lk->needsHollow)) {
            if (hollowOf(d, *tgt) <= 0) return fail("no_hollow", tgt->kind);
        } else if (surfaceFor(d, *tgt, {"side", "outer", "edge", "rim"}).empty()) {
            return fail("no_surface", "side");
        }
    } else if (op->target == "pattern" || op->target == "point") {
        const int adding = in.things.empty() ? 1 : static_cast<int>(in.things.front().parts.size());
        if (static_cast<int>(a.parts.size()) + adding > pd.limits.maxParts) return fail("too_many_parts", "");
        if (!in.things.empty() && depthOf(in.things.front()) + 1 > pd.limits.maxDepth) return fail("too_deep", "");
        if (depthOf(a) > pd.limits.maxDepth) return fail("too_deep", "");
        if (op->target == "point") {
            if (in.point.empty() || !tk->hasPoint(in.point)) return fail("no_surface", in.point);
            if (in.things.empty() && !slot(in, "b")) return fail("wrong_kind", "b");
        } else {
            const std::string surf = in.surfaces.empty() ? "" : in.surfaces.front();
            if (surf.empty() && in.point.empty()) return fail("no_surface", "");
            if (!surf.empty() && !tk->hasSurface(surf)) return fail("no_surface", surf);
            if (!in.point.empty() && !tk->hasPoint(in.point)) return fail("no_surface", in.point);
            const std::string pat = in.pattern.empty() ? "center" : in.pattern;
            const PatternDef* pt = pd.pattern(pat);
            if (!pt) return fail("no_pattern_match", pat);
            if (!surf.empty() && !pt->on.empty() && !contains(pt->on, surf)) return fail("no_surface", surf);
            const int n = in.count > 0 ? in.count : std::max(1, pieceCount(slot(in, "pieces")));
            if (n < pt->countLo || n > pt->countHi || n > pd.limits.maxPatternCount) return fail("pattern_count", pat);
            if (const auto* v = slot(in, "pieces")) {
                if (in.count > 0 && pieceCount(v) < in.count) return fail("pattern_count", pat);
                const Piece& pc = v->front();
                const std::string role = defaultRole(d, *op, pc, surf, in.point);
                const std::string r = in.role.empty() ? role : in.role;
                if (const PartKindDef* pk = pd.kind(pc.kind); pk && !pk->allowsRole(r)) return fail("wrong_kind", r);
                // a hard piece cannot be fixed to a hard body without something to hold it
                const std::string ps = pd.kind(pc.kind) ? pd.kind(pc.kind)->shape : "";
                const bool tied = ps == "band" || ps == "cord" || ps == "ring";
                bool soft = tk->flexible; // strung on a cord, sewn onto a sheet
                for (const auto& l : tgt->layers)
                    if (l.surface == surf && (l.kind == "cover" || l.kind == "coat")) soft = true;
                if (!slot(in, "binder") && !tied && !soft && ps != "spike") return fail("no_binder", "");
                if (!slot(in, "binder") && ps == "spike" && !soft &&
                    matProp(d, pc.material, "hardness") < prop(*tgt, "hardness"))
                    return fail("too_soft", pc.material);
            }
        }
    }
    return "";
}

Assembly applyOp(const CraftData& d, const Assembly& a, const OpInput& in, double q) {
    const PartsData& pd = d.parts;
    if (!pd.op(in.op) && pd.transform(in.op)) return applyTransform(d, a, in, q, nullptr);
    Assembly out = a;
    const PartsOpDef& op = *pd.op(in.op);
    const int targetId = in.part == 0 ? out.parts.front().id : in.part;
    const double bs = binderStrength(d, slot(in, "binder"));
    const auto* first = op.inputs.empty() ? nullptr : slot(in, op.inputs.front().slot);
    auto tgt = [&]() -> Part& { return *out.part(targetId); };

    if (op.target == "surface" && first) {
        const LayerKindDef* lk = pd.layer(op.layer);
        const Piece& pc = first->front();
        Part pp = makePart(d, pc, "");
        const Dims pdim = dimsOf(d, pp);
        double have = 0;
        for (const auto& x : *first) have += surfaceArea(d, makePart(d, x, ""), "front") * std::max(1, x.count);
        if (have <= 0) have = volumeOf(d, pp) / std::max(1e-4, pdim.T) * pieceCount(first);
        double need = 0;
        for (const auto& s : in.surfaces) need += surfaceArea(d, tgt(), s);
        for (const auto& s : in.surfaces) {
            PartLayer l;
            l.surface = s;
            l.kind = op.layer;
            l.material = pc.material;
            l.thick = lk ? clampd(pdim.T, lk->thickLo, lk->thickHi) : pdim.T;
            l.q = q;
            l.origin = pc.origin;
            l.story = pc.story;
            if (op.layer == "plate") {
                const double want = in.coverage >= 0 ? in.coverage : 1.0;
                l.coverage = clamp01(std::min(want, have * pd.param("plate_overlap", 0.9) / std::max(1e-9, need)));
            } else if (op.layer == "inlay") {
                l.coverage = clamp01(have / std::max(1e-9, need));
            } else {
                l.coverage = clamp01(have / std::max(1e-9, need) / pd.param("cover_area_need", 0.8));
            }
            if (op.id == "cover" && !slot(in, "fastener") && q < 0.5) l.flaws.push_back("loose_joint");
            tgt().layers.push_back(l);
        }
    } else if (op.target == "part" && first) {
        const Piece& pc = first->front();
        Part pp = makePart(d, pc, "");
        PartLayer l;
        l.kind = op.layer;
        l.material = pc.material;
        l.q = q;
        l.origin = pc.origin;
        l.story = pc.story;
        if (op.layer == "fill") {
            double vol = 0;
            for (const auto& x : *first) vol += volumeOf(d, makePart(d, x, "")) * std::max(1, x.count);
            l.coverage = clamp01(vol / std::max(1e-9, hollowOf(d, tgt())));
        } else {
            l.surface = surfaceFor(d, tgt(), {"side", "outer", "edge", "rim"});
            const Dims dd = dimsOf(d, pp);
            l.thick = dd.T;
            const double ar = dd.L * std::max(dd.W, dd.T) * pieceCount(first);
            l.coverage = clamp01(ar / std::max(1e-9, surfaceArea(d, tgt(), l.surface)));
        }
        tgt().layers.push_back(l);
    } else if (op.target == "pattern" || op.target == "point") {
        const std::string surf = in.surfaces.empty() ? "" : in.surfaces.front();
        const std::string pat = op.target == "point" ? "" : (in.pattern.empty() ? "center" : in.pattern);
        const auto* pieces = slot(in, op.target == "point" ? "b" : "pieces");
        double joint;
        if (bs >= 0) joint = bs;
        else if (op.joins) joint = pd.param("joint_bare", 0.35);
        else {
            const std::string ps = pieces && pd.kind(pieces->front().kind) ? pd.kind(pieces->front().kind)->shape : "";
            joint = ps == "spike" ? 0.7 : (ps == "band" || ps == "cord" || ps == "ring") ? 0.6 : 0.5;
        }
        joint = clamp01(joint * (0.5 + 0.5 * q));
        if (!in.things.empty()) {
            const int g = graft(out, in.things.front(), targetId, surf, in.point, pat, in.role, joint);
            if (const auto* b = slot(in, "binder"); b && !b->empty()) // LR-283: what holds it (cut on salvage)
                if (Part* gp = out.part(g)) gp->binder = b->front().material;
        } else if (pieces) {
            const Piece& pc = pieces->front();
            const std::string role = in.role.empty() ? defaultRole(d, op, pc, surf, in.point) : in.role;
            Part c = makePart(d, pc, role);
            c.id = out.nextId++;
            c.count = op.target == "point" ? 1 : (in.count > 0 ? in.count : pieceCount(pieces));
            c.parent = targetId;
            c.onSurface = surf;
            c.onPoint = in.point;
            c.pattern = pat;
            c.joint = joint;
            c.q = (pc.q + q) / 2;
            if (const auto* b = slot(in, "binder")) c.binder = b->front().material;
            out.parts.push_back(c);
        }
    }
    const double n = static_cast<double>(out.history.size()) + 1.0;
    out.q = clamp01((out.q * n + q) / (n + 1.0));
    out.history.push_back(op.id);
    recognizeAssembly(d, out);
    return out;
}

OpResult runOp(const CraftData& d, const Assembly& a, const OpInput& in, const Actor& actor, const Workplace& wp,
               std::uint64_t seed, std::uint64_t tick, int stepNo) {
    OpResult R;
    R.reason = checkOp(d, a, in, wp, &R.reasonArg);
    if (!R.reason.empty()) return R;
    const TransformDef* tr = d.parts.op(in.op) ? nullptr : d.parts.transform(in.op);
    const PartsOpDef& op = tr ? tr->op : *d.parts.op(in.op);
    Numbers n = numbersFor(d, op, in, actor, wp);
    Roll roll(seed, actor.id, tick, static_cast<std::uint64_t>(stepNo));
    const double z = n.margin + d.cfg.noise * (roll.next() + roll.next() - 1.0);
    R.outcome = outcomeOf(d, z);
    R.difficulty = n.diff;
    R.competence = n.comp;
    R.margin = n.margin;
    double q = 0.5 + 0.45 * std::tanh(2.0 * d.cfg.k * n.margin) + d.cfg.noise * (roll.next() - 0.5);
    if (R.outcome == Outcome::Masterwork) q += d.cfg.stepQualityMasterBonus;
    if (R.outcome == Outcome::Flawed) q = std::min(q, 0.45);
    q += traitMod(d, actor, "quality");
    R.qStep = clamp01(q);
    R.time = std::max(1, static_cast<int>(std::lround(opTime(op, in) * (1.0 - traitMod(d, actor, "speed")))));
    const double skillNow = getOr(actor.skills, n.skill, d.cfg.novice);
    double xp = d.cfg.xpRate * (1.0 - std::min(1.0, skillNow)) * (std::fabs(n.margin) <= d.cfg.xpWindow ? 1.0 : 0.3);
    if (R.outcome == Outcome::Ruined) xp *= d.cfg.xpFailRatio;
    R.skillXp[n.skill] = xp * (1.0 + traitMod(d, actor, "xp"));
    if (R.outcome == Outcome::Ruined) {
        R.out = a;
        return R;
    }
    R.out = tr ? applyTransform(d, a, in, R.qStep, &R.pieces) : applyOp(d, a, in, R.qStep);
    R.hasOut = true;
    if (tr) { // condition flaws roll by their own chance (crack on quenching), on the treated part
        const int tid = in.part == 0 && !a.parts.empty() ? a.parts.front().id : in.part;
        for (const auto& cf : tr->condFlaws) {
            const double p = conditionFlawChance(cf, R.qStep);
            if (roll.next() < p) {
                if (Part* t = R.out.part(tid)) t->flaws.push_back(cf.id);
                R.newFlaws.push_back(cf.id);
            }
        }
        if (!R.newFlaws.empty()) recognizeAssembly(d, R.out);
    }
    if (R.outcome == Outcome::Flawed && !op.flaws.empty()) {
        const std::string fl = op.flaws[static_cast<size_t>(roll.next() * op.flaws.size()) % op.flaws.size()];
        // the flaw sits where the step worked: the newest layer or part (a transform: its part)
        Part* last = &R.out.parts.back();
        if (tr && tr->cls != "divide" && tr->cls != "join")
            if (Part* t = R.out.part(in.part == 0 ? R.out.parts.front().id : in.part)) last = t;
        bool onLayer = op.target == "surface" || op.target == "part";
        if (onLayer) {
            Part* t = R.out.part(in.part == 0 ? R.out.parts.front().id : in.part);
            if (t && !t->layers.empty()) t->layers.back().flaws.push_back(fl);
            else onLayer = false;
        }
        if (!onLayer) last->flaws.push_back(fl);
        R.newFlaws.push_back(fl);
        recognizeAssembly(d, R.out);
    }
    return R;
}

OpPreview previewOp(const CraftData& d, const Assembly& a, const OpInput& in, const Actor& actor, const Workplace& wp) {
    OpPreview pv;
    pv.reason = checkOp(d, a, in, wp, &pv.reasonArg);
    if (!pv.reason.empty()) return pv;
    pv.canStart = true;
    const TransformDef* tr = d.parts.op(in.op) ? nullptr : d.parts.transform(in.op);
    const PartsOpDef& op = tr ? tr->op : *d.parts.op(in.op);
    Numbers n = numbersFor(d, op, in, actor, wp);
    pv.expectedQ = clamp01(0.5 + 0.45 * std::tanh(2.0 * d.cfg.k * n.margin) + traitMod(d, actor, "quality"));
    pv.pRuin = triCdf(d.cfg.tRuin, n.margin, d.cfg.noise);
    pv.pFlaw = triCdf(d.cfg.tOk, n.margin, d.cfg.noise) - pv.pRuin;
    pv.time = opTime(op, in);
    pv.likelyForm = applyOp(d, a, in, pv.expectedQ).form;
    return pv;
}

void recognizeAssembly(const CraftData& d, Assembly& a) {
    computeMetrics(d, a);
    a.fn.clear();
    a.form.clear();
    a.formScore = 0;
    a.improvised = false;
    a.secondary.clear();
    a.nameMods.clear();
    if (a.parts.empty()) return;
    const PartsData& pd = d.parts;
    AsmCtx ctx(d, a);
    std::map<std::string, double> fn;
    ctx.fn = &fn;
    for (const auto& f : pd.functions) {
        double v = f.f.eval(ctx);
        if (!std::isfinite(v)) v = 0;
        fn[f.id] = v;
    }
    a.fn = fn;
    ctx.fn = nullptr;
    const PartFormDef* best = nullptr;
    double bestScore = 0;
    size_t bestCount = 0;
    std::vector<std::pair<std::string, double>> scores;
    for (const auto& f : pd.forms) {
        double s = 1.0;
        for (const auto& n : f.needs) s *= n.c.closeness(n.expr.eval(ctx), d.cfg.falloff);
        if (!std::isfinite(s)) s = 0;
        scores.emplace_back(f.id, s);
        if (s < d.cfg.tau) continue;
        if (!best || s > bestScore + 1e-9 || (std::fabs(s - bestScore) <= 1e-9 && f.needs.size() > bestCount)) {
            best = &f;
            bestScore = s;
            bestCount = f.needs.size();
        }
    }
    for (const auto& [id, s] : scores)
        if ((!best || id != best->id) && s >= d.cfg.improvisedMin) a.secondary.emplace_back(id, s);
    std::stable_sort(a.secondary.begin(), a.secondary.end(),
                     [](const auto& x, const auto& y) { return x.second > y.second; });
    if (best) {
        a.form = best->id;
        a.formScore = bestScore;
    } else if (!(a.parts.size() == 1 && a.history.empty())) { // a bare piece stays an intermediate
        const PartImprovisedDef* pick = nullptr;
        double pv = d.cfg.improvisedMin;
        for (const auto& im : pd.improvised) {
            if (im.fn == "any") continue;
            const double v = getOr(fn, im.fn, 0.0);
            if (v >= pv) {
                pv = v;
                pick = &im;
            }
        }
        if (!pick)
            for (const auto& im : pd.improvised)
                if (im.fn == "any") pick = &im;
        if (pick) {
            a.form = pick->id;
            a.improvised = true;
            a.formScore = pick->fn == "any" ? 0.0 : pv;
        }
    }
    if (a.form.empty()) return;
    for (const auto& nm : pd.nameMods) {
        if (nm.when.empty() || nm.when.eval(ctx) == 0.0) continue;
        NameMod m{nm.id, ""};
        if (!nm.withLayer.empty()) {
            double bestA = -1;
            for (const auto& p : a.parts)
                for (const auto& l : p.layers)
                    if (l.kind == nm.withLayer) {
                        const double ar = surfaceArea(d, p, l.surface) * l.coverage * p.count;
                        if (ar > bestA) {
                            bestA = ar;
                            m.material = l.material;
                        }
                    }
        }
        a.nameMods.push_back(m);
    }
}

// --- LR-278: exports for the combat profile ---------------------------------------------

double partMassKg(const CraftData& d, const Part& p) { return partMass(d, p); }
double layerMassKg(const CraftData& d, const Part& p, const PartLayer& l) { return layerMass(d, p, l); }

double evalOnAssembly(const CraftData& d, const Assembly& a, const Expr& e, const std::map<std::string, double>& extra,
                      double dflt) {
    AsmCtx c(d, a);
    c.extra = extra;
    return e.eval(c, dflt);
}

} // namespace lr::sim::craft
