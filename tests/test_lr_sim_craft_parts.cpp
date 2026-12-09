// LR-277 (F1 of epic LR-275): the assembly core of crafting from parts. Twenty
// reference assemblies built by operations from the real content give the expected
// archetypes; refusals give parts.json reasons; steps are deterministic; random
// attempts never break; every old shape lifts into a tree of parts.

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/craft/assembly.hpp"
#include "sim/craft_parts_name.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;

namespace {

const CraftData& data() {
    static const CraftData d = CraftData::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai/craft");
    return d;
}

Piece pc(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {}, int count = 1,
         const std::string& role = "", const std::string& origin = "") {
    Piece p;
    p.kind = kind;
    p.material = mat;
    p.size = std::move(size);
    p.count = count;
    p.role = role;
    p.origin = origin;
    p.q = 0.6;
    return p;
}

Workplace shop() {
    Workplace wp;
    wp.tools.push_back(Tool{{"striking"}, 0.6, 0.6});
    wp.tools.push_back(Tool{{"cutting"}, 0.6, 0.6});
    return wp;
}

// One step at a fixed good quality (the deterministic part); the check must pass.
Assembly step(const Assembly& a, const OpInput& in) {
    std::string arg;
    const std::string why = checkOp(data(), a, in, shop(), &arg);
    if (!why.empty()) std::cerr << "  step " << in.op << " refused: " << why << " (" << arg << ")\n";
    CHECK(why.empty());
    if (!why.empty()) return a;
    return applyOp(data(), a, in, 0.65);
}

OpInput cover(std::vector<std::string> surfaces, Piece sheet, int part = 0) {
    OpInput in;
    in.op = "cover";
    in.part = part;
    in.surfaces = std::move(surfaces);
    in.slots["sheet"] = {std::move(sheet)};
    return in;
}

OpInput attach(const std::string& surface, const std::string& pattern, Piece piece, int part = 0,
               const std::string& role = "", const std::string& point = "") {
    OpInput in;
    in.op = "attach";
    in.part = part;
    if (!surface.empty()) in.surfaces = {surface};
    in.pattern = pattern;
    in.point = point;
    in.role = role;
    in.count = piece.count;
    in.slots["pieces"] = {std::move(piece)};
    return in;
}

OpInput bind(const std::string& point, Piece b, const std::string& binder = "", int part = 0,
             const std::string& role = "") {
    OpInput in;
    in.op = "bind";
    in.part = part;
    in.point = point;
    in.role = role;
    in.slots["b"] = {std::move(b)};
    if (!binder.empty()) in.slots["binder"] = {pc("cord", binder)};
    return in;
}

OpInput wrap(Piece strand, int part = 0) {
    OpInput in;
    in.op = "wrap";
    in.part = part;
    in.slots["strand"] = {std::move(strand)};
    return in;
}

OpInput plate(const std::string& surface, Piece plates, int part = 0) {
    OpInput in;
    in.op = "plate";
    in.part = part;
    in.surfaces = {surface};
    in.slots["plates"] = {std::move(plates)};
    return in;
}

OpInput paint(const std::string& surface, Piece paint, int part = 0) {
    OpInput in;
    in.op = "paint";
    in.part = part;
    in.surfaces = {surface};
    in.slots["paint"] = {std::move(paint)};
    return in;
}

Assembly base(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {},
              const std::string& role = "body") {
    return singlePart(data(), pc(kind, mat, std::move(size)), role);
}

bool hasMod(const Assembly& a, const std::string& id, const std::string& mat = "") {
    for (const auto& m : a.nameMods)
        if (m.id == id && (mat.empty() || m.material == mat)) return true;
    return false;
}

void expectForm(const Assembly& a, const std::string& form) {
    if (a.form != form) {
        std::cerr << "  expected " << form << ", got '" << a.form << "' score " << a.formScore << "\n   metrics:";
        for (const auto& [k, v] : a.m)
            if (k.find('.') == std::string::npos) std::cerr << " " << k << "=" << v;
        std::cerr << "\n   fn:";
        for (const auto& [k, v] : a.fn) std::cerr << " " << k << "=" << v;
        std::cerr << "\n   secondary:";
        for (const auto& [k, v] : a.secondary) std::cerr << " " << k << "=" << v;
        std::cerr << "\n";
    }
    CHECK_EQ(a.form, form);
}

// --- the references ------------------------------------------------------------------

Assembly roundShield(bool strap = true, bool tusks = false) {
    Assembly a = base("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    a = step(a, cover({"front", "back"}, pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}},
                                             1, "", "boar")));
    if (tusks) a = step(a, attach("front", "ring", pc("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8, "trim", "boar")));
    if (strap) a = step(a, attach("back", "center", pc("band", "leather", {{"length", 0.5}, {"width", 0.04}})));
    return a;
}

Assembly leatherArmour(bool fastener = true) {
    Piece sh = pc("shell", "leather", {{"girth", 1.0}, {"height", 0.55}, {"thick", 0.004}});
    sh.zone = "torso";
    Assembly a = singlePart(data(), sh, "body");
    if (fastener) a = step(a, attach("outer", "line", pc("cord", "leather", {{"length", 0.3}}, 6, "fastener")));
    return a;
}

Assembly spear(const std::string& tipMat) {
    Assembly a = base("rod", "ash_wood", {{"length", 2.0}, {"radius", 0.015}}, "shaft");
    return step(a, bind("tip", pc("spike", tipMat, {{"length", 0.14}, {"base", 0.02}}), "sinew"));
}

Assembly club(const std::string& headMat) {
    Assembly a = base("rod", "ash_wood", {{"length", 0.7}, {"radius", 0.018}}, "shaft");
    return step(a, bind("tip", pc("lump", headMat, {{"radius", 0.07}}), "sinew"));
}

} // namespace

TEST(lr_parts_data_loaded) {
    const CraftData& d = data();
    for (const auto& e : d.errors) std::cerr << "  " << e << "\n";
    CHECK(d.errors.empty());
    CHECK(d.parts.loaded);
    CHECK_EQ(d.parts.limits.maxParts, 24);
    CHECK_EQ(d.parts.limits.maxDepth, 3);
    CHECK(d.parts.kinds.size() >= 14);
    CHECK(d.parts.ops.count("cover") && d.parts.ops.count("bind"));
    CHECK(!d.parts.forms.empty());
    // every old shape has a bridge to a part kind
    for (const auto& [id, s] : d.shapes) {
        auto it = d.parts.legacy.find(id);
        CHECK(it != d.parts.legacy.end());
        if (it != d.parts.legacy.end()) CHECK(d.parts.kind(it->second) != nullptr);
    }
}

TEST(lr_parts_ref_shields) {
    // 1. a lid of planks covered in hide with a strap behind: a shield nobody named so
    Assembly s = roundShield();
    expectForm(s, "shield");
    CHECK(hasMod(s, "covered", "hide_raw"));
    CHECK(s.m.at("strap_fit") == 1.0);
    CHECK(s.m.at("mass") > 4.0 && s.m.at("mass") < 12.0);
    // 2. boar tusks in a ring on the face: still a shield, spiked and a trophy
    Assembly t = roundShield(true, true);
    expectForm(t, "shield");
    CHECK(hasMod(t, "spiked"));
    CHECK(hasMod(t, "trophy"));
    CHECK(t.fn.at("intimidate") > s.fn.at("intimidate"));
    // 3. no strap: a flat thing with spikes, not a shield
    Assembly u = roundShield(false, true);
    CHECK(u.form != "shield");
    CHECK(u.improvised);
    // 4. a plank board with a strap is a shield as well
    Assembly b = base("plate", "pine_wood", {{"length", 0.7}, {"width", 0.45}, {"thick", 0.025}});
    b = step(b, attach("back", "center", pc("band", "leather", {{"length", 0.5}})));
    expectForm(b, "shield");
}

TEST(lr_parts_ref_armour) {
    // 5. a leather shell around the torso with lacing
    Assembly a = leatherArmour();
    expectForm(a, "body_armor");
    CHECK(a.m.at("coverage.torso") >= 0.6);
    CHECK(a.m.at("gap.torso") == 1.0); // no plates: nothing stops a point between them
    // 6. bronze strips over it: plated, gaps between the strips
    Assembly p = step(a, plate("outer", pc("plate", "bronze", {{"length", 0.15}, {"width", 0.06}, {"thick", 0.002}}, 32)));
    expectForm(p, "body_armor");
    CHECK(hasMod(p, "plated", "bronze"));
    CHECK(p.m.at("gap.torso") > 0.3 && p.m.at("gap.torso") < 0.7);
    CHECK(p.m.at("mass") > a.m.at("mass"));
    // 7. no fastening: it falls open, makeshift at most
    Assembly o = leatherArmour(false);
    o.history.push_back("shape"); // shaped by hand, not a bare piece
    recognizeAssembly(data(), o);
    CHECK(o.form != "body_armor");
    // 8. a small shell for the head with a chin strap
    Piece cap = pc("shell", "leather", {{"girth", 0.6}, {"height", 0.24}, {"thick", 0.004}});
    cap.zone = "head";
    Assembly h = singlePart(data(), cap, "body");
    h = step(h, attach("", "center", pc("band", "leather", {{"length", 0.4}}), 0, "strap", "rim"));
    expectForm(h, "helm");
}

TEST(lr_parts_ref_weapons) {
    // 9-10. a point on a long shaft
    expectForm(spear("flint"), "spear");
    Assembly bs = spear("bronze");
    expectForm(bs, "spear");
    CHECK(bs.m.at("tip_point") > 0.5);
    // 11. a bare long stick with a wrapped grip: a staff
    Assembly st = base("rod", "ash_wood", {{"length", 1.8}, {"radius", 0.017}}, "shaft");
    st = step(st, wrap(pc("band", "leather", {{"length", 1.2}, {"width", 0.02}})));
    expectForm(st, "staff");
    // 12. a heavy knob on a short shaft
    Assembly c = club("oak_wood");
    expectForm(c, "club");
    CHECK(c.m.at("head_ratio") > 0.5);
    // 13. boar tusks driven into the knob: a spiked club
    int head = 0;
    for (const auto& p : c.parts)
        if (p.role == "head") head = p.id;
    Assembly ct = step(c, attach("outer", "scatter", pc("spike", "bone", {{"length", 0.08}, {"base", 0.015}}, 6, "trim", "boar"), head));
    expectForm(ct, "club");
    CHECK(hasMod(ct, "spiked"));
    // 14. a stone knob: a heavier club
    Assembly sc = club("granite");
    expectForm(sc, "club");
    CHECK(sc.fn.at("blunt") > c.fn.at("blunt"));
    // 15. a thin bronze blade on a short shaft
    Assembly ax = base("rod", "ash_wood", {{"length", 0.7}, {"radius", 0.018}}, "shaft");
    ax = step(ax, bind("tip", pc("plate", "bronze", {{"length", 0.16}, {"width", 0.09}, {"thick", 0.004}}), "sinew"));
    expectForm(ax, "axe");
    // 16. a flint blade with a handle at its butt
    Assembly kn = base("plate", "flint", {{"length", 0.12}, {"width", 0.03}, {"thick", 0.004}}, "blade");
    kn = step(kn, bind("butt", pc("rod", "oak_wood", {{"length", 0.1}, {"radius", 0.012}}), "sinew", 0, "handle"));
    expectForm(kn, "knife");
}

TEST(lr_parts_ref_household) {
    // 17. an oak vessel, pitched inside, with a strap to carry it
    Assembly b = base("vessel", "oak_wood", {{"radius", 0.15}, {"height", 0.3}, {"thick", 0.01}});
    b = step(b, paint("inner", pc("loose", "resin", {{"volume", 0.0005}})));
    b = step(b, attach("", "center", pc("band", "leather", {{"length", 0.6}}), 0, "strap", "rim"));
    expectForm(b, "pail");
    CHECK(b.m.at("hollow_volume") > 2.0);
    // 18. a small clay bowl waxed inside
    Assembly w = base("vessel", "clay", {{"radius", 0.08}, {"height", 0.06}, {"thick", 0.008}});
    w = step(w, paint("inner", pc("loose", "beeswax", {{"volume", 0.0001}})));
    expectForm(w, "vessel");
    // 19. bone beads strung on a cord
    Assembly n = base("cord", "flax_fiber", {{"length", 0.5}, {"radius", 0.0015}}, "string");
    n = step(n, attach("side", "line", pc("bead", "bone", {{"radius", 0.008}}, 12)));
    expectForm(n, "ornament");
    // 20. a thing as a part: a whole bound spearhead (a point with a wrapped socket) on a shaft
    Assembly headThing = base("spike", "bronze", {{"length", 0.16}, {"base", 0.02}}, "head");
    headThing = step(headThing, wrap(pc("cord", "sinew", {{"length", 0.5}})));
    Assembly sp = base("rod", "ash_wood", {{"length", 2.0}, {"radius", 0.015}}, "shaft");
    OpInput in;
    in.op = "bind";
    in.point = "tip";
    in.role = "head";
    in.things.push_back(headThing);
    in.slots["binder"] = {pc("cord", "sinew")};
    sp = step(sp, in);
    expectForm(sp, "spear");
    bool grafted = false;
    for (const auto& p : sp.parts)
        if (p.thing > 0 && p.depth == 1) grafted = true;
    CHECK(grafted);
}

TEST(lr_parts_refusals) {
    const CraftData& d = data();
    Assembly disc = base("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    std::string arg;
    // a hide too small for both faces
    CHECK_EQ(checkOp(d, disc, cover({"front", "back"}, pc("sheet", "hide_raw", {{"length", 0.3}, {"width", 0.3}})), shop(), &arg),
             std::string("too_small"));
    // metal is no cover
    CHECK_EQ(checkOp(d, disc, cover({"front"}, pc("sheet", "bronze")), shop(), &arg), std::string("wrong_tag"));
    // a surface the kind has not
    CHECK_EQ(checkOp(d, disc, cover({"inner"}, pc("sheet", "hide_raw")), shop(), &arg), std::string("no_surface"));
    // plating needs something to strike with
    CHECK_EQ(checkOp(d, disc, plate("front", pc("plate", "bronze", {}, 4)), Workplace{}, &arg), std::string("no_tool"));
    // a ring of 40 is beyond the pattern
    CHECK_EQ(checkOp(d, disc, attach("front", "ring", pc("spike", "bone", {}, 40)), shop(), &arg), std::string("pattern_count"));
    // beads do not hold on bare wood without glue or cord
    CHECK_EQ(checkOp(d, disc, attach("front", "scatter", pc("bead", "bone", {}, 5)), shop(), &arg), std::string("no_binder"));
    // a soft pin cannot be driven into hard wood
    CHECK_EQ(checkOp(d, disc, attach("front", "ring", pc("spike", "pine_wood", {}, 6)), shop(), &arg), std::string("too_soft"));
    // a disc is not hollow
    OpInput f;
    f.op = "fill";
    f.slots["stuffing"] = {pc("loose", "feather")};
    CHECK_EQ(checkOp(d, disc, f, shop(), &arg), std::string("no_hollow"));
    // 24 parts at most
    Assembly many = base("rod", "ash_wood", {{"length", 2.0}}, "shaft");
    for (int i = 0; i < 23; ++i) many = step(many, attach("side", "center", pc("ring", "bronze", {{"radius", 0.02}})));
    CHECK_EQ(static_cast<int>(many.parts.size()), 24);
    CHECK_EQ(checkOp(d, many, attach("side", "center", pc("ring", "bronze")), shop(), &arg), std::string("too_many_parts"));
    // nesting deeper than 3
    Assembly t = base("spike", "bronze", {}, "head");
    for (int lvl = 0; lvl < 3; ++lvl) {
        Assembly host = base("rod", "ash_wood", {{"length", 0.5}}, "shaft");
        OpInput in;
        in.op = "bind";
        in.point = "tip";
        in.things.push_back(t);
        t = step(host, in);
    }
    Assembly host = base("rod", "ash_wood", {{"length", 0.5}}, "shaft");
    OpInput deep;
    deep.op = "bind";
    deep.point = "tip";
    deep.things.push_back(t);
    CHECK_EQ(checkOp(d, host, deep, shop(), &arg), std::string("too_deep"));
    // every refusal code is declared in parts.json
    for (const char* r : {"too_small", "wrong_tag", "no_surface", "no_tool", "pattern_count", "no_binder", "too_soft",
                          "no_hollow", "too_many_parts", "too_deep"})
        CHECK(d.parts.isReason(r));
}

TEST(lr_parts_deterministic) {
    const CraftData& d = data();
    Assembly s = base("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    OpInput in = cover({"front", "back"}, pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}}));
    Actor a;
    a.id = 7;
    a.skills["tanning"] = 0.4;
    OpResult r1 = runOp(d, s, in, a, shop(), 42, 100, 1);
    OpResult r2 = runOp(d, s, in, a, shop(), 42, 100, 1);
    CHECK(r1.outcome == r2.outcome);
    CHECK(r1.qStep == r2.qStep);
    CHECK(assemblyHash(r1.out) == assemblyHash(r2.out));
    CHECK(assemblyHash(roundShield(true, true)) == assemblyHash(roundShield(true, true)));
    CHECK(assemblyHash(roundShield(true, true)) != assemblyHash(roundShield(true, false)));
    // over many seeds a middling hand gets a spread of outcomes, and a master is rarely ruined
    std::set<int> outcomes;
    int ruinNovice = 0, ruinMaster = 0;
    Actor m = a;
    m.skills["tanning"] = 0.95;
    for (int i = 0; i < 300; ++i) {
        outcomes.insert(static_cast<int>(runOp(d, s, in, a, shop(), 1000 + i, 5, 1).outcome));
        Actor nv = a;
        nv.skills["tanning"] = 0.0;
        if (runOp(d, s, in, nv, shop(), 1000 + i, 5, 1).outcome == Outcome::Ruined) ++ruinNovice;
        if (runOp(d, s, in, m, shop(), 1000 + i, 5, 1).outcome == Outcome::Ruined) ++ruinMaster;
    }
    CHECK(outcomes.size() >= 2);
    CHECK(ruinMaster <= ruinNovice);
    OpPreview pv = previewOp(d, s, cover({"front", "back"}, pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}})), a, shop());
    CHECK(pv.canStart);
    CHECK(pv.time > 0);
    CHECK(pv.pRuin >= 0 && pv.pRuin <= 1);
}

TEST(lr_parts_fuzz_never_breaks) {
    const CraftData& d = data();
    std::vector<std::string> kinds, mats, ops;
    for (const auto& [id, k] : d.parts.kinds) kinds.push_back(id);
    for (const auto& [id, m] : d.materials) mats.push_back(id);
    for (const auto& [id, o] : d.parts.ops) ops.push_back(id);
    const std::vector<std::string> surfs{"front", "back", "rim", "inner", "outer", "side", "tip", "butt", "edge", "top"};
    const std::vector<std::string> pats{"center", "ring", "line", "grid", "edge", "scatter", "bogus"};
    const std::vector<std::string> pts{"", "tip", "butt", "mid", "center", "rim"};
    std::uint64_t st = 12345;
    auto rnd = [&](size_t n) {
        st = st * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<size_t>((st >> 33) % n);
    };
    Actor actor;
    actor.id = 3;
    int started = 0;
    for (int run = 0; run < 60; ++run) {
        Assembly a = singlePart(d, pc(kinds[rnd(kinds.size())], mats[rnd(mats.size())]), "body");
        for (int s = 0; s < 40; ++s) {
            OpInput in;
            in.op = ops[rnd(ops.size())];
            in.part = a.parts[rnd(a.parts.size())].id;
            // mostly plausible choices (the target's own surfaces and points, inputs that fit the
            // slot), sometimes anything at all
            const PartKindDef* tk = d.parts.kind(a.part(in.part)->kind);
            const bool wild = rnd(5) == 0;
            auto pickSurf = [&]() {
                return !wild && tk && !tk->surfaces.empty() ? tk->surfaces[rnd(tk->surfaces.size())] : surfs[rnd(surfs.size())];
            };
            in.surfaces = {pickSurf()};
            if (rnd(3) == 0) in.surfaces.push_back(pickSurf());
            in.pattern = pats[rnd(pats.size())];
            in.point = !wild && tk && !tk->points.empty() && rnd(2) ? tk->points[rnd(tk->points.size())] : pts[rnd(pts.size())];
            in.count = static_cast<int>(rnd(10));
            const PartsOpDef* od = d.parts.op(in.op);
            for (const auto& idef : od->inputs) {
                if (idef.optional && rnd(2)) continue;
                std::string k = kinds[rnd(kinds.size())], m = mats[rnd(mats.size())];
                if (!wild && !idef.kinds.empty() && idef.kinds.front() != "any") k = idef.kinds[rnd(idef.kinds.size())];
                if (!wild && !idef.tags.empty()) {
                    std::vector<std::string> fit;
                    for (const auto& [id, md] : d.materials)
                        for (const auto& t : idef.tags)
                            if (std::find(md.tags.begin(), md.tags.end(), t) != md.tags.end()) {
                                fit.push_back(id);
                                break;
                            }
                    if (!fit.empty()) m = fit[rnd(fit.size())];
                }
                in.slots[idef.slot] = {pc(k, m, {}, std::max(idef.countLo, 1 + static_cast<int>(rnd(8))))};
            }
            if (rnd(8) == 0) in.things.push_back(a);
            OpResult r = runOp(d, a, in, actor, shop(), 99, static_cast<std::uint64_t>(run), s);
            if (!r.reason.empty()) {
                CHECK(d.parts.isReason(r.reason));
                continue;
            }
            ++started;
            if (r.hasOut) a = r.out;
            CHECK(static_cast<int>(a.parts.size()) <= d.parts.limits.maxParts);
            for (const auto& [k, v] : a.m) CHECK(std::isfinite(v));
            for (const auto& [k, v] : a.fn) CHECK(std::isfinite(v));
        }
    }
    std::cerr << "  fuzz: " << started << " steps started\n";
    CHECK(started > 100);
}

TEST(lr_parts_lift_legacy) {
    const CraftData& d = data();
    // every old shape becomes a tree of parts with a known root kind
    for (const auto& [id, s] : d.shapes) {
        Item it = rawItem(d, "oak_wood");
        it.shape = id;
        it.len = s.lenDefault;
        Assembly a = liftItem(d, it);
        CHECK(!a.parts.empty());
        CHECK_EQ(a.parts.front().kind, d.parts.legacy.at(id));
        for (const auto& [k, v] : a.m) CHECK(std::isfinite(v));
    }
    // an old head-on-shaft assembly keeps its parts and its fixing
    Item head = rawItem(d, "bronze");
    head.shape = "blank_head";
    Item shaft = rawItem(d, "ash_wood");
    shaft.shape = "shaft";
    shaft.len = 2;
    Item axe;
    axe.material = "bronze";
    axe.parts.push_back({"head", {head}});
    axe.parts.push_back({"shaft", {shaft}});
    axe.joint = 0.8;
    Assembly a = liftItem(d, axe);
    CHECK_EQ(a.parts.size(), static_cast<size_t>(2));
    CHECK_EQ(a.parts.front().role, std::string("shaft"));
    CHECK_EQ(a.parts.back().onPoint, std::string("tip"));
    CHECK(std::fabs(a.m.at("joint") - 0.8) < 1e-9);
    CHECK(a.m.at("head_ratio") > 0.3);
}

TEST(lr_parts_loc_keys) {
    // every key the parts content needs is in ru and en
    for (const char* lang : {"ru", "en"}) {
        std::set<std::string> keys;
        for (const char* f : {"craft_parts.json"}) {
            std::ifstream in(std::string(LR_SIM_SOURCE_DIR) + "/content/loc/" + lang + "/" + f);
            CHECK(in.good());
            if (!in) continue;
            Json j;
            in >> j;
            for (auto it = j.begin(); it != j.end(); ++it) keys.insert(it.key());
        }
        for (const auto& k : partsLocKeys(data().parts)) {
            if (!keys.count(k)) std::cerr << "  missing " << lang << " " << k << "\n";
            CHECK(keys.count(k) == 1);
        }
    }
}

TEST(lr_parts_names) {
    static const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    const std::string ru = assemblyName(loc, "ru", data(), roundShield(true, true));
    std::cerr << "  name ru: " << ru << "\n";
    CHECK(ru.find("щит") != std::string::npos);
    CHECK(ru.find("шипаст") != std::string::npos);
    CHECK(ru.find("сырой шкурой") != std::string::npos); // instrumental case of the material
    const std::string en = assemblyName(loc, "en", data(), roundShield(true, true));
    std::cerr << "  name en: " << en << "\n";
    CHECK(en.find("shield") != std::string::npos);
    Assembly u = roundShield(false, true);
    CHECK(!assemblyName(loc, "ru", data(), u).empty());
}
