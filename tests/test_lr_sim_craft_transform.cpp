// LR-290 (F1b of epic LR-275): transforms of parts, checked by numbers. Sharpening
// raises the edge, a stake tapers to a point and fire hardens it, steel hardens on a
// heat-then-quench in the journal and wood does not, temper only after harden, clay
// fires after drying, a wet hide on a shield cures; fibre -> cord -> cloth -> cut ->
// sewn shirt keeps its mass less the waste; sawing, hollowing, trimming; the gesture
// (tool + surface) tells which reshape it is; runs are deterministic.

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/craft/assembly.hpp"
#include "sim/craft/transform.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;

namespace {

const CraftData& data() {
    static const CraftData d = CraftData::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai/craft");
    return d;
}

Piece pc(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {}, int count = 1) {
    Piece p;
    p.kind = kind;
    p.material = mat;
    p.size = std::move(size);
    p.count = count;
    p.q = 0.6;
    return p;
}

Assembly base(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {},
              const std::string& role = "body") {
    return singlePart(data(), pc(kind, mat, std::move(size)), role);
}

Workplace with(std::vector<std::string> tools, std::vector<std::string> stations = {}) {
    Workplace wp;
    for (auto& t : tools) wp.tools.push_back(Tool{{t}, 0.6, 0.6});
    wp.stations = std::move(stations);
    return wp;
}

Workplace shop() { return with({"cutting", "saw", "whetstone", "grit", "needle", "striking"}, {"loom"}); }

OpInput tr(const std::string& op, const std::string& surface = "", int part = 0) {
    OpInput in;
    in.op = op;
    in.part = part;
    if (!surface.empty()) in.surfaces = {surface};
    return in;
}

Assembly step(const Assembly& a, const OpInput& in, double q = 0.65, std::vector<Assembly>* pieces = nullptr) {
    std::string arg;
    const std::string why = checkOp(data(), a, in, shop(), &arg);
    if (!why.empty()) std::cerr << "  step " << in.op << " refused: " << why << " (" << arg << ")\n";
    CHECK(why.empty());
    if (!why.empty()) return a;
    return pieces ? applyTransform(data(), a, in, q, pieces) : applyOp(data(), a, in, q);
}

std::string refuse(const Assembly& a, const OpInput& in, const Workplace& wp = shop()) {
    return checkOp(data(), a, in, wp, nullptr);
}

bool near(double a, double b, double rel = 1e-9) { return std::fabs(a - b) <= rel * std::max(1.0, std::fabs(b)); }

double massOf(const Assembly& a) { return assemblyMass(data(), a); }
double massOf(const std::vector<Assembly>& v) {
    double m = 0;
    for (const auto& a : v) m += massOf(a);
    return m;
}

PartEvent ev(const std::string& e, double at, int minutes) { return PartEvent{e, at, minutes}; }

bool treated(const Part& p, const std::string& id) {
    for (const auto& t : p.treated)
        if (t == id) return true;
    return false;
}

Assembly steelBlade() { return base("plate", "steel", {{"length", 0.25}, {"width", 0.04}, {"thick", 0.004}}, "blade"); }

} // namespace

TEST(lr_transform_data_parsed) {
    const PartsData& p = data().parts;
    CHECK(p.errors.empty());
    for (const auto& e : p.errors) std::cerr << "  " << e << "\n";
    const TransformDef* h = p.transform("harden");
    CHECK(h && h->pattern.size() == 2 && h->pattern[0].hasAt && h->pattern[1].hasRate && h->pattern[1].within == 4);
    CHECK(h && h->delta.at("hardness") > 0 && h->condFlaws.size() == 1 && h->op.time >= 20);
    CHECK(p.transform("spin") && p.transform("spin")->params.count("twist"));
    CHECK(p.transform("sharpen") && p.transform("sharpen")->step > 0);
    CHECK(p.transform("sew") && p.transform("sew")->cls == "join");
}

TEST(lr_transform_sharpen_and_gesture) {
    const CraftData& d = data();
    Assembly a = steelBlade();
    const double e0 = a.m.at("edge_sharp");
    Assembly s1 = step(a, tr("sharpen", "edge"));
    Assembly s2 = step(s1, tr("sharpen", "edge"));
    CHECK(s1.m.at("edge_sharp") > e0);
    CHECK(s2.m.at("edge_sharp") >= s1.m.at("edge_sharp"));
    CHECK(s1.parts[0].size.at("edge_angle") < 1.0);
    CHECK(treated(s1.parts[0], "sharpen"));
    CHECK(s1.history.back() == "sharpen");
    // a better hand takes more off per pass
    CHECK(step(a, tr("sharpen", "edge"), 0.95).parts[0].size.at("edge_angle") <
          step(a, tr("sharpen", "edge"), 0.2).parts[0].size.at("edge_angle"));
    // polishing smooths and helps the edge a little
    Assembly p = step(a, tr("polish", "front"));
    CHECK(p.m.at("smoothness") > a.m.at("smoothness"));
    CHECK(p.m.at("edge_sharp") >= e0);
    // no whetstone, no sharpening; a rod has no edge to sharpen
    CHECK_EQ(refuse(a, tr("sharpen", "edge"), with({"cutting"})), std::string("no_tool"));
    CHECK_EQ(refuse(base("rod", "ash_wood"), tr("sharpen", "tip")), std::string("wrong_kind"));
    CHECK_EQ(refuse(a, tr("sharpen", "front")), std::string("no_surface"));
    // the gesture: the tool at hand and the surface tell the operation
    Assembly rod = base("rod", "ash_wood", {{"length", 1.6}, {"radius", 0.02}}, "shaft");
    CHECK_EQ(guessReshape(d, a, 0, "edge", with({"whetstone"})), std::string("sharpen"));
    CHECK_EQ(guessReshape(d, a, 0, "front", with({"whetstone"})), std::string("polish"));
    CHECK_EQ(guessReshape(d, rod, 0, "tip", with({"cutting"})), std::string("taper"));
    CHECK_EQ(guessReshape(d, rod, 0, "side", with({"cutting"})), std::string("trim_down"));
    CHECK_EQ(guessReshape(d, rod, 0, "tip", with({"striking"})), std::string(""));
}

TEST(lr_transform_stake_taper_fire_harden) {
    const CraftData& d = data();
    Assembly a = base("rod", "ash_wood", {{"length", 1.6}, {"radius", 0.02}}, "shaft");
    CHECK(a.m.at("tip_point") == 0.0);
    Assembly t = a;
    for (int i = 0; i < 3; ++i) t = step(t, tr("taper", "tip"));
    CHECK(t.parts[0].size.at("taper") >= 0.99);
    const double pt = t.m.at("tip_point");
    CHECK(pt > 0.3);
    const double h0 = t.parts[0].p.at("hardness");
    // in the coals at a low heat for a quarter hour, then dried: the point hardens
    ExposeResult r1 = exposePart(d, t, 0, ev("heat", 1, 15), 0.9, 1, 1);
    CHECK(r1.fired.empty());
    ExposeResult r2 = exposePart(d, t, 0, ev("dry", 0, 5), 0.9, 1, 2);
    CHECK(r2.fired.size() == 1 && r2.fired[0] == "fire_harden");
    CHECK(t.parts[0].p.at("hardness") > h0);
    CHECK(t.m.at("tip_point") > pt);
    // too short in the fire: nothing
    Assembly u = base("rod", "ash_wood");
    exposePart(d, u, 0, ev("heat", 1, 5), 0.9, 1, 1);
    CHECK(exposePart(d, u, 0, ev("dry", 0, 5), 0.9, 1, 2).fired.empty());
}

TEST(lr_transform_harden_by_journal) {
    const CraftData& d = data();
    // steel: heat to 3 for 20 min (in two goes, merged), quench at once
    Assembly s = steelBlade();
    const double h0 = s.parts[0].p.at("hardness"), t0 = s.parts[0].p.at("toughness");
    exposePart(d, s, 0, ev("heat", 3, 10), 0.9, 7, 1);
    exposePart(d, s, 0, ev("heat", 3, 10), 0.9, 7, 2);
    CHECK(s.parts[0].log.size() == 1 && s.parts[0].log[0].minutes == 20);
    ExposeResult r = exposePart(d, s, 0, ev("cool", 0.9, 1), 0.9, 7, 3);
    CHECK(r.fired.size() == 1 && r.fired[0] == "harden");
    CHECK(near(s.parts[0].p.at("hardness"), std::min(1.0, h0 + 0.25)));
    CHECK(near(s.parts[0].p.at("toughness"), t0 - 0.2));
    CHECK(treated(s.parts[0], "harden"));
    // the same journal does not harden twice
    CHECK(exposePart(d, s, 0, ev("cool", 0.9, 1), 0.9, 7, 4).fired.empty());
    // temper: a gentle heat for half an hour, slow cooling - only after harden
    exposePart(d, s, 0, ev("heat", 1.5, 30), 0.9, 7, 5);
    ExposeResult tp = exposePart(d, s, 0, ev("cool", 0.3, 10), 0.9, 7, 6);
    CHECK(tp.fired.size() == 1 && tp.fired[0] == "temper");
    CHECK(s.parts[0].p.at("toughness") > t0 - 0.2);
    Assembly s2 = steelBlade();
    exposePart(d, s2, 0, ev("heat", 1.5, 30), 0.9, 7, 1);
    CHECK(exposePart(d, s2, 0, ev("cool", 0.3, 10), 0.9, 7, 2).fired.empty());
    // wood does not harden, nor does copper; slow cooling or a delay is not a quench
    for (const char* mat : {"oak_wood", "copper"}) {
        Assembly w = base("plate", mat);
        const double hw = w.parts[0].p.count("hardness") ? w.parts[0].p.at("hardness") : 0.0;
        exposePart(d, w, 0, ev("heat", 3, 20), 0.9, 7, 1);
        CHECK(exposePart(d, w, 0, ev("cool", 0.9, 1), 0.9, 7, 2).fired.empty());
        CHECK(near(w.parts[0].p.count("hardness") ? w.parts[0].p.at("hardness") : 0.0, hw));
    }
    Assembly slow = steelBlade();
    exposePart(d, slow, 0, ev("heat", 3, 20), 0.9, 7, 1);
    CHECK(exposePart(d, slow, 0, ev("cool", 0.3, 5), 0.9, 7, 2).fired.empty());
    Assembly late = steelBlade();
    exposePart(d, late, 0, ev("heat", 3, 20), 0.9, 7, 1);
    exposePart(d, late, 0, ev("time", 0, 10), 0.9, 7, 2);
    CHECK(exposePart(d, late, 0, ev("cool", 0.9, 1), 0.9, 7, 3).fired.empty());
    // the crack chance falls with care: 0.3 * (1 - q)
    int crackSloppy = 0, crackCareful = 0;
    for (int i = 0; i < 400; ++i) {
        Assembly x = steelBlade(), y = steelBlade();
        exposePart(d, x, 0, ev("heat", 3, 20), 0.0, 100 + i, 1);
        crackSloppy += static_cast<int>(exposePart(d, x, 0, ev("cool", 0.9, 1), 0.0, 100 + i, 2).flaws.size());
        exposePart(d, y, 0, ev("heat", 3, 20), 1.0, 100 + i, 1);
        crackCareful += static_cast<int>(exposePart(d, y, 0, ev("cool", 0.9, 1), 1.0, 100 + i, 2).flaws.size());
    }
    CHECK(crackSloppy > 80 && crackSloppy < 160); // ~120 of 400
    CHECK(crackCareful == 0);
}

TEST(lr_transform_condition_as_step) {
    const CraftData& d = data();
    // a smith runs "harden" as one step: the canonical pattern goes into the journal
    Assembly s = step(steelBlade(), tr("harden"));
    CHECK(treated(s.parts[0], "harden"));
    CHECK(s.parts[0].log.size() >= 3); // heat, cool, @harden
    CHECK_EQ(refuse(base("plate", "oak_wood"), tr("harden")), std::string("wrong_tag"));
    CHECK_EQ(refuse(steelBlade(), tr("temper")), std::string("no_pattern_match"));
    CHECK(refuse(s, tr("temper")).empty());
    // runOp: deterministic, and a hardened blade hashes differently
    Actor a;
    a.id = 3;
    a.skills["smithing"] = 0.5;
    OpResult r1 = runOp(d, steelBlade(), tr("harden"), a, shop(), 9, 10, 1);
    OpResult r2 = runOp(d, steelBlade(), tr("harden"), a, shop(), 9, 10, 1);
    CHECK(r1.outcome == r2.outcome && r1.qStep == r2.qStep);
    CHECK(assemblyHash(r1.out) == assemblyHash(r2.out));
    if (r1.hasOut) CHECK(assemblyHash(r1.out) != assemblyHash(steelBlade()));
    CHECK(r1.time >= 20);
    // clay fires only after drying
    Assembly pot = base("vessel", "clay");
    exposePart(d, pot, 0, ev("dry", 0, 120), 0.8, 1, 1);
    ExposeResult fc = exposePart(d, pot, 0, ev("heat", 2, 60), 0.8, 1, 2);
    CHECK(fc.fired.size() == 1 && fc.fired[0] == "fire_clay");
    Assembly wet = base("vessel", "clay");
    CHECK(exposePart(d, wet, 0, ev("heat", 2, 60), 0.8, 1, 1).fired.empty());
    // a wet hide over a wooden board shrinks on as it dries: the layer is cured, the wood untouched
    Assembly sh = base("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    OpInput cv;
    cv.op = "cover";
    cv.surfaces = {"front", "back"};
    cv.slots["sheet"] = {pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}})};
    sh = applyOp(d, sh, cv, 0.6);
    const double oakH = sh.parts[0].p.at("hardness");
    exposePart(d, sh, 0, ev("wet", 0, 10), 0.8, 1, 1);
    ExposeResult ch = exposePart(d, sh, 0, ev("dry", 0, 240), 0.8, 1, 2);
    CHECK(ch.fired.size() == 1 && ch.fired[0] == "cure_hide");
    CHECK(!sh.parts[0].layers.empty() && sh.parts[0].layers[0].treated.size() == 1);
    CHECK(near(sh.parts[0].p.at("hardness"), oakH));
}

TEST(lr_transform_fibre_to_shirt_keeps_mass) {
    const CraftData& d = data();
    // fibre -> cord: mass kept, a long thread is wound as several hanks
    Assembly f = base("loose", "flax_fiber", {{"volume", 0.004}}, "body");
    const double m0 = massOf(f);
    OpInput sp = tr("spin");
    sp.params["twist"] = 0.8;
    Assembly c = step(f, sp);
    CHECK_EQ(c.parts[0].kind, std::string("cord"));
    CHECK(near(massOf(c), m0, 1e-9));
    CHECK(c.parts[0].count > 1);
    CHECK(c.parts[0].p.at("strength") > 0.6); // 0.8 * (0.4 + 0.6*0.8)
    OpInput loose = sp;
    loose.params["twist"] = 0.1;
    CHECK(step(f, loose).parts[0].p.at("strength") < c.parts[0].p.at("strength"));
    // cord -> cloth on a loom: mass kept
    CHECK_EQ(checkOp(d, c, tr("weave_cloth"), with({}), nullptr), std::string("no_tool"));
    Assembly cloth = step(c, tr("weave_cloth"));
    CHECK_EQ(cloth.parts[0].kind, std::string("sheet"));
    CHECK(near(massOf(cloth), m0, 1e-9));
    CHECK(cloth.parts[0].p.count("warmth"));
    // felt takes wool, not flax
    CHECK_EQ(refuse(f, tr("felt"), with({}, {"tub"})), std::string("wrong_tag"));
    CHECK(refuse(base("loose", "wool_raw", {{"volume", 0.002}}), tr("felt"), with({}, {"tub"})).empty());
    // cut to the torso measure: pieces + waste = the cloth
    OpInput cut = tr("cut_pattern");
    cut.pattern = "torso_wrap";
    std::vector<Assembly> pieces;
    const double q = 0.65;
    step(cloth, cut, q, &pieces);
    const double waste = 0.35 - 0.25 * q;
    CHECK(pieces.size() >= 3);
    CHECK(near(massOf(pieces), massOf(cloth) * (1 - waste), 1e-6));
    int torso = 0;
    for (const auto& p : pieces)
        if (p.parts[0].zone == "torso") ++torso;
    CHECK(torso == 2);
    // a scrap of cloth too small for the pattern
    Assembly rag = base("sheet", "flax_fiber", {{"length", 0.3}, {"width", 0.3}});
    CHECK_EQ(refuse(rag, cut), std::string("too_small"));
    OpInput bad = cut;
    bad.pattern = "no_such";
    CHECK_EQ(refuse(cloth, bad), std::string("no_pattern_match"));
    // sew the two torso pieces with a linen thread: a shell around the torso, the cloth all in it
    OpInput sew = tr("sew");
    double sewnMass = 0;
    for (const auto& p : pieces)
        if (p.parts[0].zone == "torso") {
            Piece x = pc("sheet", "flax_fiber", p.parts[0].size);
            x.zone = "torso";
            sew.slots["pieces"].push_back(x);
            sewnMass += massOf(p);
        }
    CHECK_EQ(refuse(Assembly{}, sew), std::string("no_binder"));
    sew.slots["binder"] = {pc("cord", "flax_fiber", {{"length", 3.0}})};
    Assembly shirt = step(Assembly{}, sew);
    CHECK_EQ(shirt.parts[0].kind, std::string("shell"));
    CHECK(shirt.m.at("coverage.torso") >= 0.6);
    CHECK(near(massOf(shirt), sewnMass, 1e-6));
    CHECK(shirt.parts[0].joint > 0.3);
}

TEST(lr_transform_saw_hollow_trim) {
    const CraftData& d = data();
    // saw a two-metre log into four: 10% lost in the kerf
    Assembly log = base("rod", "oak_wood", {{"length", 2.0}, {"radius", 0.05}});
    OpInput saw = tr("saw_up");
    saw.count = 4;
    std::vector<Assembly> logs;
    step(log, saw, 0.6, &logs);
    CHECK(logs.size() == 4);
    CHECK(near(logs[0].parts[0].size.at("length"), 2.0 * 0.9 / 4));
    CHECK(near(massOf(logs), massOf(log) * 0.9, 1e-9));
    saw.count = 9;
    CHECK_EQ(refuse(log, saw), std::string("pattern_count"));
    // hollow a block of oak: it holds something, weighs less, and can be stuffed
    Assembly blk = base("block", "oak_wood", {{"length", 0.4}, {"width", 0.3}, {"height", 0.25}});
    OpInput fill;
    fill.op = "fill";
    fill.slots["stuffing"] = {pc("loose", "wool_raw", {{"volume", 0.002}})};
    CHECK_EQ(refuse(blk, fill), std::string("no_hollow"));
    Assembly h = step(step(blk, tr("hollow_out", "top")), tr("hollow_out", "top"));
    CHECK(h.m.at("hollow_volume") > 5.0); // litres
    CHECK(massOf(h) < massOf(blk));
    CHECK(refuse(h, fill) != "no_hollow");
    CHECK_EQ(refuse(base("disc", "oak_wood"), tr("hollow_out", "front")), std::string("wrong_kind"));
    // trim a rod thinner, down to the kind's minimum and no further
    Assembly r = base("rod", "ash_wood", {{"length", 1.0}, {"radius", 0.02}});
    Assembly r1 = step(r, tr("trim_down", "side"));
    CHECK(r1.parts[0].size.at("radius") < 0.02);
    Assembly thin = base("rod", "ash_wood", {{"length", 1.0}, {"radius", 0.003}});
    CHECK_EQ(refuse(thin, tr("trim_down", "side")), std::string("too_small"));
    // butchering waits for the creature bodies (F7)
    CHECK_EQ(refuse(base("lump", "oak_wood"), tr("butcher")), std::string("wrong_tag"));
    (void)d;
}
