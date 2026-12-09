// LR-283 (F7 of epic LR-275): taking things apart, "someone else's" and trophies.
// Salvage gives back parts and layers with losses by what held them and never more
// mass than went in (a take-apart and build-again cycle does not duplicate material);
// a grafted thing comes off whole; parts keep their owner until reworked; trophy marks
// weigh by piece, creature and visibility, and cultures/faiths read them by data; in the
// life-sim a carcass's story passes to its hide and its tusks.

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/content.hpp"
#include "sim/craft/salvage.hpp"
#include "sim/craft_parts_sim.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;

namespace {

const CraftData& sd() {
    static const CraftData d = CraftData::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai/craft");
    return d;
}

Piece pc(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {}, int count = 1,
         const std::string& origin = "") {
    Piece p;
    p.kind = kind;
    p.material = mat;
    p.size = std::move(size);
    p.count = count;
    p.origin = origin;
    p.q = 0.6;
    return p;
}

Workplace shopS() {
    Workplace wp;
    wp.tools.push_back(Tool{{"striking"}, 0.6, 0.6});
    wp.tools.push_back(Tool{{"cutting"}, 0.6, 0.6});
    return wp;
}

Assembly stepS(const Assembly& a, const OpInput& in) {
    std::string arg;
    const std::string why = checkOp(sd(), a, in, shopS(), &arg);
    if (!why.empty()) std::cerr << "  step " << in.op << " refused: " << why << " (" << arg << ")\n";
    CHECK(why.empty());
    if (!why.empty()) return a;
    return applyOp(sd(), a, in, 0.65);
}

OpInput coverIn(std::vector<std::string> surfaces, Piece sheet) {
    OpInput in;
    in.op = "cover";
    in.surfaces = std::move(surfaces);
    in.slots["sheet"] = {std::move(sheet)};
    return in;
}

OpInput attachIn(const std::string& surface, const std::string& pattern, Piece p, const std::string& role = "") {
    OpInput in;
    in.op = "attach";
    in.surfaces = {surface};
    in.pattern = pattern;
    in.role = role;
    in.slots["pieces"] = {std::move(p)};
    return in;
}

double pieceMass(const Piece& p) { return assemblyMass(sd(), singlePart(sd(), p)); }

struct Built {
    Assembly a;
    double piecesMass = 0.0;
};

// A shield: oak disc, boar hide over both faces, boar tusks in a ring, a strap behind.
Built shield(const std::string& tuskSurface = "front") {
    Built b;
    const Piece disc = pc("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}});
    const Piece hide = pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}}, 1, "boar");
    const Piece tusks = pc("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8, "boar");
    const Piece strap = pc("band", "leather", {{"length", 0.5}, {"width", 0.04}});
    for (const Piece* p : {&disc, &hide, &tusks, &strap}) b.piecesMass += pieceMass(*p);
    b.a = singlePart(sd(), disc, "body");
    b.a = stepS(b.a, coverIn({"front", "back"}, hide));
    b.a = stepS(b.a, attachIn(tuskSurface, "ring", tusks, "trim"));
    b.a = stepS(b.a, attachIn("back", "center", strap));
    return b;
}

int partWith(const Assembly& a, const std::string& kind) {
    for (const auto& p : a.parts)
        if (p.kind == kind) return p.id;
    return 0;
}

double massOf(const SalvageResult& r) {
    double m = r.rest.parts.empty() ? 0.0 : assemblyMass(sd(), r.rest);
    for (const auto& f : r.freed) m += assemblyMass(sd(), f);
    return m;
}

} // namespace

TEST(lr_salvage_data_loaded) {
    const CraftData& d = sd();
    CHECK(d.salvage.loaded);
    for (const auto& e : d.salvage.errors) std::cerr << "  " << e << "\n";
    CHECK(d.salvage.errors.empty());
    const CreatureDef* boar = d.salvage.creature("boar");
    CHECK(boar != nullptr);
    if (boar) CHECK(!boar->features.empty());
    // every layer kind of parts.json has a salvage rule, every rule's piece kind exists
    for (const auto& [id, lk] : d.parts.layers) CHECK(d.salvage.salvage.layers.count(id) == 1);
    for (const auto& [id, l] : d.salvage.salvage.layers) CHECK(l.kind.empty() || d.parts.kind(l.kind) != nullptr);
    for (const auto& [id, c] : d.salvage.creatures)
        for (const auto& f : c.features) {
            CHECK(d.parts.kind(f.kind) != nullptr);
            CHECK(d.material(f.material) != nullptr);
        }
    for (const auto& [m, piece] : d.salvage.trophy.materials) CHECK(d.material(m) != nullptr);
    for (const auto& t : d.salvage.foreign.erasedBy)
        CHECK(t == "convert" || t == "divide" || t == "join" || t == "reshape" || t == "condition");
    CHECK(d.parts.isReason("is_root"));
    CHECK(d.parts.isReason("no_layer"));
}

TEST(lr_salvage_refusals) {
    Built b = shield();
    std::string arg;
    CHECK_EQ(checkSalvage(sd(), b.a, SalvageInput{}), std::string("is_root"));
    SalvageInput bad;
    bad.part = 999;
    CHECK_EQ(checkSalvage(sd(), b.a, bad, &arg), std::string("no_part"));
    SalvageInput nl;
    nl.layer = 7;
    CHECK_EQ(checkSalvage(sd(), b.a, nl), std::string("no_layer"));
    Assembly bare = singlePart(sd(), pc("rod", "ash_wood"));
    SalvageInput all;
    all.all = true;
    CHECK_EQ(checkSalvage(sd(), bare, all), std::string("nothing_left"));
}

TEST(lr_salvage_strip_cover) {
    Built b = shield();
    const double before = assemblyMass(sd(), b.a);
    SalvageInput in;
    in.layer = 0; // the hide on the front
    SalvageResult r = applySalvage(sd(), b.a, in, 0.8);
    CHECK(r.reason.empty());
    CHECK_EQ(r.freed.size(), size_t(1));
    if (r.freed.empty()) return;
    const Part& h = r.freed.front().parts.front();
    CHECK_EQ(h.kind, std::string("sheet"));
    CHECK_EQ(h.material, std::string("hide_raw"));
    CHECK_EQ(h.origin, std::string("boar")); // the boar's hide stays the boar's
    CHECK_EQ(r.rest.parts.front().layers.size(), b.a.parts.front().layers.size() - 1);
    CHECK(massOf(r) <= before + 1e-9);
    CHECK(std::fabs(r.massOut - massOf(r)) < 1e-9);
    // a worse hand gets less of it back
    SalvageResult poor = applySalvage(sd(), b.a, in, 0.0);
    CHECK(assemblyMass(sd(), poor.freed.front()) < assemblyMass(sd(), r.freed.front()));
    CHECK(r.time > 0);
}

TEST(lr_salvage_detach_counts_and_chips) {
    Built b = shield();
    SalvageInput in;
    in.part = partWith(b.a, "spike");
    CHECK(in.part > 0);
    SalvageResult good = applySalvage(sd(), b.a, in, 1.0);
    SalvageResult poor = applySalvage(sd(), b.a, in, 0.0);
    CHECK(good.reason.empty() && poor.reason.empty());
    CHECK_EQ(good.freed.front().parts.front().count, 8);
    CHECK(poor.freed.front().parts.front().count < 8); // some tusks broke prising them off
    CHECK(poor.freed.front().parts.front().count >= 1);
    CHECK_EQ(partWith(good.rest, "spike"), 0);
    // the spikes gave the shield its point: without them it is less fearsome
    CHECK(good.rest.fn.at("intimidate") < b.a.fn.at("intimidate"));
    // deterministic with the same rolls
    Actor ac;
    ac.id = 5;
    ac.skills["toolmaking"] = 0.4;
    SalvageResult r1 = runSalvage(sd(), b.a, in, ac, 11, 100, 1);
    SalvageResult r2 = runSalvage(sd(), b.a, in, ac, 11, 100, 1);
    CHECK_EQ(r1.freed.front().parts.front().count, r2.freed.front().parts.front().count);
    CHECK_EQ(assemblyHash(r1.rest), assemblyHash(r2.rest));
    CHECK(r1.skillXp.count("toolmaking") == 1);
}

TEST(lr_salvage_cycle_no_dupe) {
    // build -> take apart -> build again from what came off, three times: the mass only goes down
    Built b = shield();
    CHECK(assemblyMass(sd(), b.a) <= b.piecesMass * 1.3); // cover lays its hide with an allowance
    Assembly cur = b.a;
    double prev = b.piecesMass;
    for (int cycle = 0; cycle < 3; ++cycle) {
        SalvageInput all;
        all.all = true;
        SalvageResult r = applySalvage(sd(), cur, all, 0.7);
        CHECK(r.reason.empty());
        CHECK(r.rest.parts.empty());
        double freedMass = 0.0;
        for (const auto& f : r.freed) {
            CHECK(isBarePiece(f)); // all the way down to pieces
            freedMass += assemblyMass(sd(), f);
        }
        CHECK(freedMass <= assemblyMass(sd(), cur) + 1e-9);
        CHECK(freedMass <= prev + 1e-9);
        prev = freedMass;
        // build again: the disc, the hide sheets over the front (while they still cover it),
        // what spikes there are, the strap
        const Part* disc = nullptr;
        const Part* spikes = nullptr;
        const Part* band = nullptr;
        std::vector<Piece> sheets;
        for (const auto& f : r.freed) {
            const Part& p = f.parts.front();
            if (p.kind == "disc") disc = &p;
            if (p.kind == "sheet") sheets.push_back(pieceOfPart(sd(), p));
            if (p.kind == "spike") spikes = &p;
            if (p.kind == "band") band = &p;
        }
        CHECK(disc && band);
        if (!disc || !band) return;
        if (cycle == 0) CHECK_EQ(sheets.size(), size_t(2));
        cur = singlePart(sd(), pieceOfPart(sd(), *disc), "body");
        if (!sheets.empty()) {
            OpInput cv = coverIn({"front"}, sheets.front());
            cv.slots["sheet"] = sheets;
            if (checkOp(sd(), cur, cv, shopS()).empty()) {
                cur = stepS(cur, cv);
                CHECK_EQ(cur.parts.front().layers.front().origin, std::string("boar"));
            }
            // the front hide alone no longer covers the shield, but a smaller buckler it does
            Assembly buckler = singlePart(sd(), pc("disc", "oak_wood", {{"radius", 0.2}, {"thick", 0.02}}), "body");
            OpInput small = coverIn({"front"}, sheets.front());
            if (cycle == 0) {
                buckler = stepS(buckler, small);
                CHECK(!buckler.parts.front().layers.empty());
                if (!buckler.parts.front().layers.empty())
                    CHECK_EQ(buckler.parts.front().layers.front().origin, std::string("boar"));
            }
        }
        if (spikes) cur = stepS(cur, attachIn("front", "ring", pieceOfPart(sd(), *spikes), "trim"));
        cur = stepS(cur, attachIn("back", "center", pieceOfPart(sd(), *band)));
        CHECK(assemblyMass(sd(), cur) <= freedMass * 1.3);
    }
}

TEST(lr_salvage_grafted_thing_whole) {
    // a spear lashed to a shield's back comes off as the spear it was
    Assembly spear = singlePart(sd(), pc("rod", "ash_wood", {{"length", 1.8}, {"radius", 0.015}}), "shaft");
    OpInput bind;
    bind.op = "bind";
    bind.point = "tip";
    bind.slots["b"] = {pc("spike", "flint", {{"length", 0.14}, {"base", 0.02}})};
    bind.slots["binder"] = {pc("cord", "sinew")};
    spear = stepS(spear, bind);
    const size_t spearParts = spear.parts.size();
    Built b = shield();
    OpInput graft;
    graft.op = "attach";
    graft.surfaces = {"back"};
    graft.pattern = "center";
    graft.things = {spear};
    graft.slots["binder"] = {pc("cord", "sinew")};
    Assembly withSpear = stepS(b.a, graft);
    CHECK_EQ(withSpear.parts.size(), b.a.parts.size() + spearParts);
    int graftRootId = 0;
    for (const auto& p : withSpear.parts)
        if (p.thing > 0 && p.kind == "rod") graftRootId = p.id;
    CHECK(graftRootId > 0);
    SalvageInput in;
    in.part = graftRootId;
    SalvageResult r = applySalvage(sd(), withSpear, in, 0.6);
    CHECK(r.reason.empty());
    CHECK_EQ(r.freed.size(), size_t(1));
    const Assembly& s2 = r.freed.front();
    CHECK_EQ(s2.parts.size(), spearParts);
    for (const auto& p : s2.parts) {
        CHECK_EQ(p.thing, 0);
        CHECK_EQ(p.depth, 0);
    }
    CHECK_EQ(s2.form, spear.form);
    CHECK_EQ(r.rest.parts.size(), b.a.parts.size());
    CHECK(!r.lost.empty()); // the sinew lashing was cut
    // "all" takes the shield apart but leaves the spear whole
    SalvageInput all;
    all.all = true;
    SalvageResult ra = applySalvage(sd(), withSpear, all, 0.6);
    bool wholeSpear = false;
    for (const auto& f : ra.freed) wholeSpear = wholeSpear || (f.parts.size() == spearParts && f.form == spear.form);
    CHECK(wholeSpear);
}

TEST(lr_foreign_marks) {
    Built b = shield();
    claimParts(b.a, "7");
    CHECK(foreignMarks(sd(), b.a, "7").empty());
    CHECK_EQ(foreignMarks(sd(), b.a, "9").size(), b.a.parts.size());
    // a neighbour (9) adds his own strap: the shield is now partly someone else's for both
    OpInput strap = attachIn("back", "center", pc("band", "leather", {{"length", 0.5}, {"width", 0.04}}));
    Assembly mixed = stepS(b.a, strap);
    claimParts(mixed, "9");
    CHECK_EQ(foreignMarks(sd(), mixed, "7").size(), size_t(1));
    CHECK_EQ(foreignMarks(sd(), mixed, "9").size(), b.a.parts.size());
    // the mark goes with a part salvaged off it ...
    SalvageInput in;
    in.part = partWith(b.a, "spike");
    SalvageResult r = applySalvage(sd(), b.a, in, 0.8);
    CHECK_EQ(r.freed.front().parts.front().owner, std::string("7"));
    CHECK_EQ(pieceOfPart(sd(), r.freed.front().parts.front()).owner, std::string("7"));
    // ... until it is reworked past recognition
    Part p = r.freed.front().parts.front();
    p.treated = {"sharpen"};
    CHECK(!reworked(sd(), p));
    p.treated = {"sharpen", "polish"};
    CHECK(reworked(sd(), p));
    CHECK(pieceOfPart(sd(), p).owner.empty());
    Part q = r.freed.front().parts.front();
    q.treated = {"spin"};
    CHECK(reworked(sd(), q));
}

TEST(lr_trophy_weights_and_regard) {
    Built front = shield("front");
    Built back = shield("back");
    const double tf = front.a.m.at("trophy");
    const double tb = back.a.m.at("trophy");
    CHECK(tf > tb); // tusks behind the shield nobody sees
    // the butcher's tusks with their story weigh by piece and creature
    std::map<std::string, std::string> story{{"by", "12"}, {"at", "3000"}};
    auto feats = carcassFeatures(sd(), "boar", story, 0.7);
    CHECK_EQ(feats.size(), size_t(1));
    if (feats.empty()) return;
    const Part& tusk = feats.front().parts.front();
    CHECK_EQ(tusk.story.at("piece"), std::string("tusk"));
    CHECK_EQ(tusk.story.at("kind"), std::string("boar"));
    CHECK_EQ(tusk.story.at("by"), std::string("12"));
    CHECK_EQ(tusk.count, 2);
    Assembly plain = singlePart(sd(), pc("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}}), "body");
    Assembly trophied = stepS(plain, attachIn("front", "line", pieceOfPart(sd(), tusk), "trim"));
    auto marks = trophyMarks(sd(), trophied);
    CHECK_EQ(marks.size(), size_t(1));
    if (!marks.empty()) {
        CHECK_EQ(marks.front().piece, std::string("tusk"));
        CHECK_EQ(marks.front().story.at("by"), std::string("12")); // the history goes into the thing
        CHECK(std::fabs(marks.front().weight - 1.0 * 1.5 * 2) < 1e-9);
    }
    // a wolf's fangs weigh more than a boar's tusks, a hare's less
    auto wolf = carcassFeatures(sd(), "wolf", {}, 0.7);
    CHECK(!wolf.empty());
    CHECK(carcassFeatures(sd(), "hare", {}, 0.7).empty());
    // cultures and faiths read the same trophy differently (data, not code)
    CHECK(trophyRegard(sd(), trophied, "", "sky_blood") > 0.0);
    CHECK(trophyRegard(sd(), trophied, "", "green_covenant") < 0.0);
    CHECK_EQ(trophyRegard(sd(), trophied, "polis_hellene", "hearth_faith"), 0.0);
    CHECK_EQ(trophyRegard(sd(), plain, "", "green_covenant"), 0.0);
}

// --- in the life-sim -------------------------------------------------------------------

namespace {

const Content& slvContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

Character* adultS(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.ageDays >= 16 * kDaysPerYear) return &c;
    return nullptr;
}

} // namespace

TEST(lr_salvage_sim_hunt_to_trophy) {
    const Content& ct = slvContent();
    Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(ct, cfg);
    Character* c = adultS(w);
    CHECK(c != nullptr);
    if (!c) return;
    c->controller.kind = Controller::Kind::Player;
    c->controller.playerId = 1;
    c->skills["hunting"] = 0.6;
    c->skills["toolmaking"] = 0.6;
    // a boar the hunt is on (a creature of the world, or one made for the test)
    Character boar;
    boar.id = 900001;
    boar.species = "boar";
    boar.group = 3;
    boar.body.alive = true;
    CHECK(boar.isAnimal());
    const InteractionDef* hunt = ct.interaction("hunt_boar");
    const InteractionDef* butcher = ct.interaction("butcher_carcass");
    CHECK(hunt != nullptr && butcher != nullptr);
    if (!hunt || !butcher) return;
    c->inventory.erase("carcass");
    c->inventory.erase("hide");
    applyEffectList(w, *c, hunt->eff, nullptr, &boar, nullptr);
    CHECK_EQ(c->has("carcass"), 1);
    CHECK_EQ(c->craft.lots["carcass"].size(), size_t(1));
    CHECK_EQ(c->craft.lots["carcass"].front().story.at("kind"), std::string("boar"));
    CHECK_EQ(c->craft.lots["carcass"].front().story.at("by"), std::to_string(c->id));
    // butchering: the hide keeps the boar's story, the tusks come off whole
    const size_t things = c->craft.things.size();
    c->inventory["stone_blade"] = 1;
    applyEffectList(w, *c, butcher->eff, nullptr, nullptr, nullptr);
    CHECK_EQ(c->has("carcass"), 0);
    CHECK(c->craft.lots.count("carcass") == 0);
    CHECK(c->has("hide") >= 1);
    CHECK(!c->craft.lots["hide"].empty());
    CHECK_EQ(c->craft.lots["hide"].back().story.at("piece"), std::string("hide"));
    CHECK_EQ(c->craft.lots["hide"].back().origin, std::string("boar"));
    CHECK(c->craft.lots.count("meat") == 0); // meat keeps no story
    CHECK_EQ(c->craft.things.size(), things + 1);
    const int tuskThing = static_cast<int>(c->craft.things.size()) - 1;
    CHECK_EQ(c->craft.things.back().parts.front().story.at("piece"), std::string("tusk"));
    CHECK_EQ(c->craft.things.back().owner, std::to_string(c->id));
    // the bench: a board covered with the boar's hide, the tusks on its face
    PartsOutcome b = partsBegin(w, *c, Json{{"ref", "thing:" + std::to_string(tuskThing)}}, "body");
    CHECK(b.started); // a freed piece is a piece again
    partsCancel(*c);
    // salvage through the command: a made thing taken apart, its pieces back as things
    Assembly sh = shield().a;
    claimParts(sh, "424242"); // a neighbour's shield
    c->craft.things.push_back(sh);
    const int idx = static_cast<int>(c->craft.things.size()) - 1;
    const size_t n0 = c->craft.things.size();
    installPartCrafting(w);
    Command cmd;
    cmd.type = "parts_salvage";
    cmd.args = Json{{"id", c->id}, {"thing", idx}, {"part", partWith(sh, "spike")}};
    const Command done = w.applyNow(cmd);
    if (done.result.rfind("ok:salvaged", 0) != 0) std::cerr << "  salvage: " << done.result << "\n";
    CHECK(done.result.rfind("ok:salvaged", 0) == 0);
    CHECK_EQ(c->craft.things.size(), n0 + 1);
    const Assembly& freed = c->craft.things.back();
    CHECK_EQ(freed.parts.front().kind, std::string("spike"));
    CHECK_EQ(thingForeign(w, *c, freed).size(), size_t(1)); // still the neighbour's tusks
    CHECK(thingForeign(w, *c, c->craft.things[static_cast<size_t>(tuskThing)]).empty());
    // the lots and things survive a save
    Json j = *c;
    Character back = j.get<Character>();
    CHECK_EQ(back.craft.lots.size(), c->craft.lots.size());
    CHECK_EQ(back.craft.things.back().parts.front().owner, std::string("424242"));
    CHECK_EQ(back.craft.things[static_cast<size_t>(tuskThing)].parts.front().story.at("piece"), std::string("tusk"));
}
