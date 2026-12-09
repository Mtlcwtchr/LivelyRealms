// LR-281 (F5 of epic LR-275): recipes as assembly templates. A hand build becomes a
// template with slots by tags (not materials); it opens by fragments, whole after the
// player's hand repeats or the sim's mastery; repeated with other stuff it makes "the
// same" thing; the abstract starter patterns work for the sim's people from raw
// material; quality over a month of work is spread, not degenerate; pot recipes replay
// a dish; everything survives a save.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/craft/part_recipe.hpp"
#include "sim/craft_parts_sim.hpp"
#include "sim/craft_sim.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;

namespace {

const Content& prContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}
const CraftData& D() { return prContent().craft; }
const PartRecipeCfg& CFG() {
    static const PartRecipeCfg* c = partRecipeCfg(prContent());
    return *c;
}

Piece pc(const std::string& kind, const std::string& mat, std::map<std::string, double> size = {}, int count = 1,
         const std::string& role = "") {
    Piece p;
    p.kind = kind;
    p.material = mat;
    p.size = std::move(size);
    p.count = count;
    p.role = role;
    p.q = 0.6;
    return p;
}

Workplace shop() {
    Workplace wp;
    wp.tools.push_back(Tool{{"striking"}, 0.6, 0.6});
    wp.tools.push_back(Tool{{"cutting"}, 0.6, 0.6});
    return wp;
}

Actor smith(double skill = 0.6) {
    Actor a;
    a.id = 42;
    for (const char* s : {"toolmaking", "tanning", "carpentry", "smithing", "weaving", "sewing", "fiber_working"})
        a.skills[s] = skill;
    return a;
}

void step(PartWork& w, const OpInput& in) {
    std::string arg;
    const std::string why = checkOp(D(), w.a, in, shop(), &arg);
    if (!why.empty()) std::cerr << "  step " << in.op << " refused: " << why << " (" << arg << ")\n";
    CHECK(why.empty());
    if (!why.empty()) return;
    recordStep(w, in, applyOp(D(), w.a, in, 0.65));
}

OpInput cover(std::vector<std::string> surfaces, Piece sheet) {
    OpInput in;
    in.op = "cover";
    in.surfaces = std::move(surfaces);
    in.slots["sheet"] = {std::move(sheet)};
    return in;
}

OpInput attach(const std::string& surface, const std::string& pattern, Piece piece, const std::string& role = "") {
    OpInput in;
    in.op = "attach";
    in.surfaces = {surface};
    in.pattern = pattern;
    in.role = role;
    in.count = piece.count;
    in.slots["pieces"] = {std::move(piece)};
    return in;
}

// The reference shield of the design doc: a board disc, hide over both faces, a strap at the back.
PartWork shieldWork(const std::string& wood, const std::string& hide, bool tusks) {
    PartWork w = beginWork(D(), pc("disc", wood, {{"radius", 0.3}, {"thick", 0.03}}), "body");
    step(w, cover({"front", "back"}, pc("sheet", hide, {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}})));
    if (tusks) step(w, attach("front", "ring", pc("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8), "trim"));
    step(w, attach("back", "center", pc("band", "leather", {{"length", 0.5}, {"width", 0.04}})));
    return w;
}

std::vector<PoolPiece> poolOf(std::vector<Piece> ps) {
    std::vector<PoolPiece> out;
    for (auto& p : ps) out.push_back({p, "test", false});
    return out;
}

const PartRecipe* starter(const std::string& id, PartRecipe& keep) {
    for (const auto& p : D().parts.assemblyPatterns)
        if (p.id == id) {
            keep = recipeFromPattern(D(), p, 0.9, true);
            return &keep;
        }
    return nullptr;
}

} // namespace

TEST(lr_part_recipe_config_loaded) {
    CHECK(partRecipeCfg(prContent()) != nullptr);
    CHECK(CFG().errors.empty());
    CHECK(!CFG().kindTags.empty());
    CHECK(!CFG().skillPatterns.empty());
    // every starter pattern named by a skill exists, every skill is a skill
    for (const auto& [skill, pats] : CFG().skillPatterns) {
        CHECK(prContent().knowledge.count(skill) > 0);
        for (const auto& id : pats) {
            bool found = false;
            for (const auto& p : D().parts.assemblyPatterns) found = found || p.id == id;
            CHECK(found);
        }
    }
    for (const auto& [kind, tags] : CFG().kindTags) CHECK(D().parts.kind(kind) != nullptr);
    // the generated acts: an item archetype gets craftp:<form>, function goals craftp_fn:<fn>
    CHECK(prContent().interactions.count("craftp:spear") == 1);
    CHECK(prContent().interactions.count("craftp_fn:block") == 1);
    // every outcome code the bench and fast craft give has its text in ru and en
    for (const char* lang : {"ru", "en"}) {
        const Json loc = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/loc/" + lang + "/part_recipes.json");
        for (const char* code : {"begun", "done", "missing", "not_master", "unknown", "no_work", "ruined", "cannot_start",
                                 "no_crafting"})
            CHECK(loc.contains(std::string("craft.parts.recipe.stop.") + code));
    }
}

TEST(lr_part_recipe_generalize_shield) {
    PartWork w = shieldWork("oak_wood", "hide_raw", true);
    CHECK_EQ(w.a.form, std::string("shield"));
    const PartRecipe r = generalize(D(), CFG(), w);
    CHECK_EQ(static_cast<int>(r.slots.size()), 4);
    CHECK_EQ(r.form, std::string("shield"));
    CHECK_EQ(r.pattern, std::string("plate_with_grip"));
    // slots keep kinds and tags, not materials: oak -> wood
    CHECK(std::find(r.slots[0].tags.begin(), r.slots[0].tags.end(), "wood") != r.slots[0].tags.end());
    CHECK(std::find(r.slots[0].tags.begin(), r.slots[0].tags.end(), "oak_wood") == r.slots[0].tags.end());
    CHECK_EQ(r.slots[1].op, std::string("cover"));
    CHECK_EQ(r.slots[1].on, std::string("s1"));
    CHECK_EQ(r.slots[2].count, 8);
    CHECK_EQ(r.slots[2].pattern, std::string("ring"));
    // the same structure from other wood is the same recipe; without the tusks another one
    CHECK_EQ(generalize(D(), CFG(), shieldWork("pine_wood", "hide_raw", true)).id, r.id);
    CHECK(generalize(D(), CFG(), shieldWork("oak_wood", "hide_raw", false)).id != r.id);
}

TEST(lr_part_recipe_same_shield_from_other_stuff) {
    PartWork w = shieldWork("oak_wood", "hide_raw", false);
    PartRecipe r = generalize(D(), CFG(), w);
    for (auto& s : r.slots) s.known = true;
    r.mastery = 0.9;
    // other wood, leather for the hide: still fits the slots and makes a shield
    std::vector<PoolPiece> pool = poolOf({pc("disc", "pine_wood", {{"radius", 0.32}, {"thick", 0.03}}),
                                          pc("sheet", "leather", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}}),
                                          pc("band", "leather", {{"length", 0.5}, {"width", 0.04}})});
    RecipePlan plan = planPartRecipe(D(), CFG(), r, pool, smith(), shop());
    CHECK(plan.ok);
    CHECK_EQ(plan.likelyForm, std::string("shield"));
    RecipeRun run = runPartRecipe(D(), CFG(), r, pool, smith(0.8), shop(), 7, 100);
    CHECK(run.done);
    CHECK_EQ(run.out.form, std::string("shield"));
    CHECK_EQ(run.out.parts.front().material, std::string("pine_wood"));
    for (const auto& p : pool) CHECK(p.used); // every piece went in
    // stone is not a slot's wood: missing, nothing used
    std::vector<PoolPiece> bad = poolOf({pc("disc", "granite", {{"radius", 0.3}, {"thick", 0.03}})});
    RecipeRun no = runPartRecipe(D(), CFG(), r, bad, smith(), shop(), 7, 100);
    CHECK(!no.done);
    CHECK_EQ(no.stop, std::string("missing"));
    CHECK(!bad.front().used);
}

// F1b: a treatment by hand (a stake tapered at the tip) goes into its slot and is redone
TEST(lr_part_recipe_keeps_treatments) {
    PartWork w = beginWork(D(), pc("rod", "ash_wood", {{"length", 1.6}, {"radius", 0.02}}), "shaft");
    OpInput t;
    t.op = "taper";
    t.surfaces = {"tip"};
    step(w, t);
    PartRecipe r = generalize(D(), CFG(), w);
    CHECK_EQ(static_cast<int>(r.slots.size()), 1);
    CHECK_EQ(static_cast<int>(r.slots[0].treats.size()), 1);
    CHECK(r.id != generalize(D(), CFG(), beginWork(D(), pc("rod", "ash_wood"), "shaft")).id);
    // learnt once from a treated rod (a bare piece with a treatment is a recipe)
    PartBook book;
    CHECK(learnPartRecipe(D(), CFG(), book, w, 1, 1, true) != nullptr);
    for (auto& s : r.slots) s.known = true;
    std::vector<PoolPiece> pool = poolOf({pc("rod", "oak_wood", {{"length", 1.5}, {"radius", 0.02}})});
    RecipeRun run = runPartRecipe(D(), CFG(), r, pool, smith(0.7), shop(), 5, 9);
    CHECK(run.done);
    const auto& tr = run.out.parts.front().treated;
    CHECK(std::find(tr.begin(), tr.end(), "taper") != tr.end());
    Json j = r;
    CHECK_EQ(j.get<PartRecipe>().slots[0].treats.size(), static_cast<size_t>(1));
}

TEST(lr_part_recipe_fragments_and_hand_repeats) {
    const int need = D().cfg.handRepeats;
    PartBook book;
    PartRecipe* r = nullptr;
    for (int i = 0; i < need; ++i) {
        PartWork w = shieldWork(i % 2 ? "pine_wood" : "oak_wood", "hide_raw", true);
        r = learnPartRecipe(D(), CFG(), book, w, 11, 5, true);
        CHECK(r != nullptr);
        if (!r) return;
        CHECK_EQ(static_cast<int>(book.recipes.size()), 1);
        CHECK_EQ(r->byHand, i + 1);
        if (i == 0) {
            CHECK(r->slots.back().known);  // the last step is always remembered
            CHECK(!r->allKnown());         // the first success is fragmentary
        }
        CHECK(r->canFast(D().cfg, true) == (i + 1 >= need));
    }
    CHECK(r->allKnown());
    // sizes widened to both woods' builds; the player's opened, a villager by mastery only
    CHECK(r->master(D().cfg) == (r->mastery >= D().cfg.masterThreshold && r->successes >= D().cfg.masterSuccesses));
    // a bare piece teaches nothing
    PartWork bare = beginWork(D(), pc("disc", "oak_wood"), "body");
    CHECK(learnPartRecipe(D(), CFG(), book, bare, 11, 5, true) == nullptr);
    // a pupil gets a copy with fewer fragments and no more mastery than the teacher's share
    PartRecipe p = teachPartRecipe(D(), *r, 0.5, 0.1, 3, 9);
    CHECK(p.mastery <= 0.5 * D().cfg.teachShare + 1e-9);
    CHECK_EQ(p.byHand, 0);
}

TEST(lr_part_recipe_starter_from_raw) {
    PartRecipe keep;
    const PartRecipe* r = starter("head_on_shaft", keep);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->allKnown());
    // raw stuff as the sim carries it: a stave, flint, sinew
    std::vector<PoolPiece> pool;
    for (const char* m : {"ash_wood", "flint", "sinew"})
        pool.push_back({pieceOf(D(), rawItem(D(), m, 0.5)), std::string("inv:") + m, false});
    RecipePlan plan = planPartRecipe(D(), CFG(), *r, pool, smith(), shop());
    if (!plan.ok) std::cerr << "  plan: " << plan.stop << " " << plan.stopArg << "\n";
    CHECK(plan.ok);
    CHECK(!plan.likelyForm.empty());
    RecipeRun run = runPartRecipe(D(), CFG(), *r, pool, smith(0.7), shop(), 3, 50);
    CHECK(run.done || run.stop == "ruined");
    CHECK(run.time > 0);
    if (run.done) {
        CHECK_EQ(run.out.parts.front().role, std::string("shaft"));
        CHECK(run.out.parts.size() >= 2);
    }
    // nothing to make a shaft from: missing s1
    std::vector<PoolPiece> none = poolOf({pc("lump", "flint")});
    RecipeFill f = fillRecipe(D(), CFG(), *r, none);
    CHECK(!f.ok);
    CHECK(!f.missing.empty() && f.missing.front() == "s1");
}

TEST(lr_part_recipe_deterministic_and_spread) {
    PartWork w = shieldWork("oak_wood", "hide_raw", true);
    PartRecipe r = generalize(D(), CFG(), w);
    for (auto& s : r.slots) s.known = true;
    r.mastery = 0.5;
    auto pool = [] {
        return poolOf({pc("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}}),
                       pc("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}}),
                       pc("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8),
                       pc("band", "leather", {{"length", 0.5}, {"width", 0.04}})});
    };
    auto p1 = pool(), p2 = pool();
    RecipeRun a = runPartRecipe(D(), CFG(), r, p1, smith(), shop(), 77, 1000);
    RecipeRun b = runPartRecipe(D(), CFG(), r, p2, smith(), shop(), 77, 1000);
    CHECK_EQ(a.done, b.done);
    CHECK_EQ(assemblyHash(a.out), assemblyHash(b.out));
    CHECK(std::fabs(a.out.q - b.out.q) < 1e-12);
    // thirty days of work: the quality is spread, not one number; most come out
    std::vector<double> qs;
    int done = 0;
    for (int day = 0; day < 30; ++day) {
        auto p = pool();
        RecipeRun run = runPartRecipe(D(), CFG(), r, p, smith(0.55), shop(), 77, 1000 + 1440ull * day);
        if (run.done) {
            ++done;
            qs.push_back(run.out.q);
        }
    }
    CHECK(done >= 20);
    std::set<long> distinct;
    double mean = 0;
    for (double q : qs) {
        distinct.insert(std::lround(q * 1000));
        mean += q;
    }
    mean /= std::max<size_t>(1, qs.size());
    double var = 0;
    for (double q : qs) var += (q - mean) * (q - mean);
    var /= std::max<size_t>(1, qs.size());
    CHECK(distinct.size() >= 5);
    CHECK(std::sqrt(var) > 0.01);
    CHECK(mean > 0.2 && mean < 0.95);
}

TEST(lr_part_recipe_pot_replays_a_dish) {
    const MixRules* rules = mixRules(prContent());
    CHECK(rules != nullptr);
    if (!rules) return;
    // tea by hand: mint cut, in hot water, poured off (the mixture test's reference)
    MixWork w;
    w.ingredients = {{"water", 2.0}, {"mint", 0.2}};
    w.steps = {{"cut", 1, 0.5, 0.0, false}, {"heat", -1, 0.5, 0.4, false}, {"strain", -1, 0.0, 0.0, false}};
    MixBook book;
    MixRecipe* r = nullptr;
    for (int i = 0; i < D().cfg.handRepeats; ++i) r = learnMixRecipe(D(), CFG(), book, w, "herbal_tea", 1, 2, true);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK_EQ(static_cast<int>(book.recipes.size()), 1);
    CHECK(r->canFast(D().cfg, true));
    // yarrow is a herb too: the slot takes it when there is no mint
    std::map<std::string, double> have{{"water", 5.0}, {"mint", 1.0}};
    MixRun run = runMixRecipe(D(), *rules, *r, have);
    CHECK(run.done);
    CHECK_EQ(profileOf(D(), *rules, run.out).archetype, std::string("herbal_tea"));
    CHECK(std::fabs(have["water"] - 3.0) < 1e-9);
    std::map<std::string, double> other{{"water", 5.0}, {"yarrow", 1.0}};
    MixRun run2 = runMixRecipe(D(), *rules, *r, other);
    CHECK(run2.done);
    CHECK(run2.used.count("yarrow") == 1);
    std::map<std::string, double> dry{{"mint", 1.0}};
    CHECK_EQ(runMixRecipe(D(), *rules, *r, dry).stop, std::string("missing"));
}

TEST(lr_part_recipe_save_roundtrip) {
    PartWork w = shieldWork("oak_wood", "hide_raw", true);
    PartRecipe r = generalize(D(), CFG(), w);
    r.qLog = {0.4, 0.6};
    Json j = r;
    PartRecipe back = j.get<PartRecipe>();
    CHECK_EQ(back.id, r.id);
    CHECK_EQ(structureId(back.slots), r.id);
    CHECK_EQ(back.slots.size(), r.slots.size());
    CHECK_EQ(back.slots[0].size.size(), r.slots[0].size.size());
    Json ja = w.a;
    Assembly a2 = ja.get<Assembly>();
    CHECK_EQ(assemblyHash(a2), assemblyHash(w.a));
    recognizeAssembly(D(), a2);
    CHECK_EQ(a2.form, w.a.form);
    PartRecipe keep;
    const PartRecipe* s = starter("plate_with_grip", keep);
    CHECK(s != nullptr);
    if (s) {
        Json js = *s;
        PartRecipe sb = js.get<PartRecipe>();
        CHECK_EQ(sb.slots.front().metric.size(), s->slots.front().metric.size());
    }
}

// --- in the life-sim -------------------------------------------------------------------

namespace {

Character* anAdultPR(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.ageDays >= 16 * kDaysPerYear) return &c;
    return nullptr;
}

Json ref(const std::string& r, const std::string& kind = "", Json size = Json(), int count = 1) {
    Json j{{"ref", r}};
    if (!kind.empty()) j["kind"] = kind;
    if (!size.is_null()) j["size"] = size;
    if (count != 1) j["count"] = count;
    return j;
}

} // namespace

TEST(lr_part_recipe_bench_opens_fast_craft) {
    const Content& ct = prContent();
    Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(ct, cfg);
    Character* c = anAdultPR(w);
    CHECK(c != nullptr);
    if (!c) return;
    c->controller.kind = Controller::Kind::Player;
    c->controller.playerId = 1;
    for (const char* s : {"toolmaking", "tanning", "carpentry", "hunting"}) c->skills[s] = 0.7;
    c->inventory["ash_stave"] = 20;
    c->inventory["flint"] = 20;
    c->inventory["sinew"] = 20;
    const int need = ct.craft.cfg.handRepeats;
    std::string rid;
    int built = 0;
    for (int i = 0; i < need * 3 && built < need; ++i) {
        PartsOutcome b = partsBegin(w, *c, ref("inv:ash_stave", "rod", Json{{"length", 1.9}, {"radius", 0.015}}), "shaft");
        CHECK(b.started);
        Json op{{"op", "bind"},
                {"point", "tip"},
                {"slots", Json{{"b", Json::array({ref("inv:flint", "spike", Json{{"length", 0.14}, {"base", 0.02}})})},
                               {"binder", Json::array({ref("inv:sinew", "cord")})}}}};
        PartsOutcome s = partsStep(w, *c, op);
        if (!s.started) std::cerr << "  bench step: " << s.reason << " " << s.reasonArg << "\n";
        CHECK(s.started);
        if (s.reason == "ruined") {
            partsCancel(*c);
            continue;
        }
        const int staves = c->inventory["ash_stave"];
        PartsOutcome f = partsFinish(w, *c);
        CHECK(f.started);
        CHECK_EQ(c->inventory["ash_stave"], staves - 1); // the bench uses its pieces at the finish
        CHECK(f.thing >= 0);
        rid = f.recipe;
        ++built;
        const PartRecipe* r = c->craft.parts.find(rid);
        CHECK(r != nullptr);
        if (r) CHECK(r->canFast(ct.craft.cfg, true) == (built >= need));
        if (built < need) CHECK_EQ(partsFast(w, *c, rid).reason, std::string("not_master"));
    }
    CHECK_EQ(built, need);
    const size_t things = c->craft.things.size();
    PartsOutcome fast = partsFast(w, *c, rid, 3);
    CHECK(fast.started);
    CHECK(fast.made >= 1);
    CHECK(c->craft.things.size() >= things + 1);
    const std::string form = c->craft.things.back().form;
    // the thing counts as the sim's item when its archetype is one (spear)
    if (form == "spear") CHECK(c->inventory["spear"] >= 1);
    // the book and the things survive a save
    Json j = *c;
    Character back = j.get<Character>();
    CHECK_EQ(back.craft.parts.recipes.size(), c->craft.parts.recipes.size());
    CHECK_EQ(back.craft.things.size(), c->craft.things.size());
    CHECK_EQ(back.craft.parts.find(rid)->byHand, c->craft.parts.find(rid)->byHand);
}

TEST(lr_part_recipe_npc_trade_month) {
    const Content& ct = prContent();
    Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(ct, cfg);
    Character* c = anAdultPR(w);
    CHECK(c != nullptr);
    if (!c) return;
    c->controller.kind = Controller::Kind::Ai;
    c->skills["hunting"] = 0.55;
    c->skills["toolmaking"] = 0.5;
    c->inventory["ash_stave"] = 40;
    c->inventory["flint"] = 40;
    c->inventory["sinew"] = 40;
    // the trade's starter template is known whole without being in the book yet
    const auto known = knownPartRecipes(w, *c);
    bool shaft = false;
    for (const auto& r : known) shaft = shaft || r.id == "pr_head_on_shaft";
    CHECK(shaft);
    // a goal by function: something that pierces
    const std::string byFn = partRecipeFor(w, *c, "pierce", true);
    // a month, one piece a day by the act the AI runs
    const InteractionDef* act = ct.interaction("craftp_fn:pierce");
    CHECK(act != nullptr);
    int made = 0;
    for (int day = 0; day < 30; ++day) {
        const size_t before = c->craft.things.size();
        if (act) craftAct(w, *c, *act, nullptr, nullptr, Json::object());
        if (c->craft.things.size() > before) ++made;
    }
    if (!byFn.empty()) {
        CHECK(made >= 15);
        const PartRecipe* r = c->craft.parts.find(byFn.substr(0, byFn.find('#')));
        CHECK(byFn.find('#') != std::string::npos); // a raw lump shaped into a point: the spike variant
        CHECK(r != nullptr);
        if (r) {
            std::set<long> distinct;
            for (double q : r->qLog) distinct.insert(std::lround(q * 1000));
            CHECK(distinct.size() >= 4); // not one quality over and over
        }
    } else {
        std::cerr << "  no pierce template from this pool\n";
        CHECK(!byFn.empty());
    }
    CHECK(c->inventory["ash_stave"] < 40);
}
