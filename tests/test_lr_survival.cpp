// LR-212..217: survival from nothing. Stones picked up by hand at a boulder; simple
// handcraft without a bench or knowledge (a stick from a branch, sharpened on a stone,
// a stone flake, a grass cord, a stone hammer, axe, spear); a camp (campfire, lean-to,
// straw bed, log seat); what one takes in hand to fight with (a branch is a cudgel);
// eating and clothes on the thing itself, not on the menu of oneself; whose a thing is.

#include <cmath>
#include <cstdio>
#include <string>

#include "client2d/acts2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/act_info.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/gear.hpp"
#include "sim/nature.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& real() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World survivalWorld() {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(real(), cfg, 7);
    installAi(w);
    return w;
}

Command playerCmd(const std::string& type, Json args) {
    Command c;
    c.source = "player:1";
    c.type = type;
    c.args = std::move(args);
    c.args["player"] = 1;
    return c;
}

// An adult led by player 1, in the morning, with empty hands.
Character* leadOne(World& w) {
    w.run(8 * kTicksPerDay / 24);
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") {
            if (w.applyNow(playerCmd("take_control", {{"id", id}})).result != "ok") continue;
            return &c;
        }
    return nullptr;
}

int has(const Character& c, const std::string& item) {
    const auto it = c.inventory.find(item);
    return it == c.inventory.end() ? 0 : it->second;
}

// Orders an act and lets the world run until `done` holds (or a game hour passes).
template <class F>
bool performUntil(World& w, Character& me, const std::string& act, EntityId target, F done) {
    Json args = {{"id", me.id}, {"interaction", act}};
    if (target != kNone) args["target"] = target;
    const Command r = w.applyNow(playerCmd("perform", args));
    if (r.result != "ok") {
        std::printf("  %s: %s\n", act.c_str(), r.result.c_str());
        return false;
    }
    for (int i = 0; i < kTicksPerDay / 4 && !done(); ++i) w.step();
    return done();
}

} // namespace

// LR-212: small stones are picked up at any boulder by hand; the boulder stays, they come back.
TEST(lr_survival_pebbles_by_hand) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    const EntityId b = natureClaim(w, me->pos.x + 2.4, me->pos.y + 0.3, "rk_foot_forest_2");
    CHECK(b != kNone && w.object(b)->type == "boulder");
    if (b == kNone) return;
    CHECK(!has(*me, "hammer"));
    CHECK_EQ(w.object(b)->stock.at("pebble"), 3);
    const int s0 = has(*me, "stone");
    CHECK(performUntil(w, *me, "gather_pebbles", b, [&] { return has(*me, "stone") > s0; }));
    CHECK(w.object(b) != nullptr);
    CHECK_EQ(w.object(b)->stock.at("stone"), 8);   // the boulder itself is untouched
    const int left = w.object(b)->stock.at("pebble");
    CHECK(left < 3);
    w.run(2 * kTicksPerDay);
    CHECK(w.object(b) && w.object(b)->stock.at("pebble") > left);
}

// LR-214: from branches, stones and grass to a stone hammer, an axe and a spear, by hand.
TEST(lr_survival_handcraft_from_nothing) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    me->inventory["branch"] = 3;
    me->inventory["stone"] = 6;
    me->inventory["fiber_raw"] = 9;
    for (const char* k : {"knapping", "toolmaking", "fiber_working"}) me->knowledge.erase(k);
    auto step = [&](const char* act, const char* item) {
        const int n0 = has(*me, item);
        const bool ok = performUntil(w, *me, act, kNone, [&] { return has(*me, item) > n0; });
        std::printf("  %s -> %s x%d\n", act, item, has(*me, item));
        CHECK(ok);
    };
    step("break_branch_stick", "stick");
    step("break_branch_stick", "stick");
    step("break_branch_stick", "stick");
    step("sharpen_stick", "sharp_stick");
    step("twist_grass_cord", "cord");
    step("twist_grass_cord", "cord");
    step("twist_grass_cord", "cord");
    step("make_stone_hammer", "stone_hammer");
    step("knap_stone_flake", "stone_blade");
    step("make_stone_axe", "axe");
    CHECK_EQ(has(*me, "branch"), 0);
    // nobody else does these by plan: they are the player's hands (goap: false)
    for (const char* id : {"break_branch_stick", "sharpen_stick", "knap_stone_flake", "make_stone_hammer", "lay_campfire"}) {
        const InteractionDef* d = w.content().interaction(id);
        CHECK(d && !d->goap && d->primitive);
    }
}

// LR-215: a camp: a campfire laid without firewood or knowledge, a lean-to to sleep in, a straw bed.
TEST(lr_survival_camp) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    me->inventory["branch"] = 14;
    me->inventory["stone"] = 3;
    me->inventory["hay"] = 8;
    me->knowledge.erase("firemaking");
    auto count = [&](const char* type) {
        int n = 0;
        for (const auto& [id, o] : w.objects()) n += o.type == type && o.ownerFamily == me->status.family;
        return n;
    };
    CHECK(performUntil(w, *me, "lay_campfire", kNone, [&] { return count("campfire") > 0; }));
    const bool lean_ok = performUntil(w, *me, "build_lean_to", kNone, [&] { return count("lean_to") > 0; });
    if (!lean_ok)
        for (const auto& e : me->ai.trace) std::printf("    %s %s\n", e.code.c_str(), e.params.dump().c_str());
    CHECK(lean_ok);
    CHECK(performUntil(w, *me, "lay_straw_bed", kNone, [&] { return count("straw_bed") > 0; }));
    EntityId lean = kNone;
    for (const auto& [id, o] : w.objects())
        if (o.type == "lean_to" && o.ownerFamily == me->status.family) lean = id;
    CHECK(me->knownObjects.count(lean) == 1);
    CHECK(!actsOnObject(w.content(), "lean_to").empty());
    CHECK(!actsOnObject(w.content(), "log_seat").empty());
}

// LR-213: what one takes in hand fights: a branch is a cudgel, a stone a fist-stone; put away, fists.
TEST(lr_survival_wield_a_branch) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    const CombatBridge* b = combatBridge(w.content());
    CHECK(b);
    if (!b) return;
    me->inventory["branch"] = 1;
    me->inventory["bread"] = 1;
    CHECK_EQ(w.applyNow(playerCmd("wield", {{"id", me->id}, {"item", "bread"}})).result, std::string("rejected:not_a_weapon"));
    CHECK_EQ(w.applyNow(playerCmd("wield", {{"id", me->id}, {"item", "stone_club"}})).result, std::string("rejected:not_carried"));
    CHECK_EQ(w.applyNow(playerCmd("wield", {{"id", me->id}, {"item", "branch"}})).result, std::string("ok"));
    CHECK_EQ(wielded(*me), std::string("branch"));
    CHECK_EQ(fighterOf(*b, *me, "fighting").weapon, std::string("cudgel"));
    // in hand even when a better thing is carried
    me->inventory["spear"] = 1;
    CHECK_EQ(fighterOf(*b, *me, "fighting").weapon, std::string("cudgel"));
    me->inventory["stone"] = 2;
    CHECK_EQ(w.applyNow(playerCmd("wield", {{"id", me->id}, {"item", "stone"}})).result, std::string("ok"));
    CHECK_EQ(fighterOf(*b, *me, "fighting").weapon, std::string("hand_stone"));
    CHECK_EQ(w.applyNow(playerCmd("unwield", {{"id", me->id}})).result, std::string("ok"));
    CHECK_EQ(wielded(*me), std::string());
    CHECK_EQ(fighterOf(*b, *me, "fighting").weapon, std::string("spear"));   // back to the carried order
    // used up, it leaves the hand
    CHECK_EQ(w.applyNow(playerCmd("wield", {{"id", me->id}, {"item", "branch"}})).result, std::string("ok"));
    me->inventory.erase("branch");
    pruneGear(*me);
    CHECK_EQ(wielded(*me), std::string());
    // the stick weapons know their fight
    for (const char* it : {"branch", "stick", "sharp_stick", "stone", "stone_club"}) CHECK(b->weaponOfItem.count(it) == 1);
}

// LR-216: food, drink and clothes act from the thing itself; the menu on oneself is free of them
// and lists the simple handcraft (with what is missing). Whose a thing is: the window (LR-205).
TEST(lr_survival_uses_on_the_thing) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    me->inventory["bread"] = 2;
    me->inventory["branch"] = 1;
    c2::ViewText t;
    c2::ActCatalog cat = c2::ActCatalog::make(w, loadJsonFile(kRoot + "/content/ui/wheel.json"));
    const Json self = c2::actsJson(w, t, cat, me->id, kNone);
    bool primitive = false, campfire = false;
    for (const auto& a : self) {
        const std::string id = a["id"].get<std::string>();
        CHECK(id.rfind("eat_", 0) != 0);
        CHECK(id.rfind("wear:", 0) != 0 && id.rfind("take_off:", 0) != 0);
        if (a.value("group", std::string()) == "primitive") primitive = true;
        if (id == "lay_campfire") campfire = !a["can"].get<bool>() && !a["why"].get<std::string>().empty();
    }
    CHECK(primitive);
    CHECK(campfire);   // shown though it cannot be done yet, with the reason
    CHECK_EQ(c2::itemUsedBy(*w.content().interaction("eat_bread")), std::string("bread"));
    CHECK_EQ(c2::itemUsedBy(*w.content().interaction("knap_stone_flake")), std::string());
    const Json bread = c2::itemUsesJson(w, t, me->id, "bread");
    bool eat = false;
    for (const auto& u : bread)
        if (u["cmd"] == "perform" && u["args"]["interaction"] == "eat_bread") eat = true;
    CHECK(eat);
    const Json branch = c2::itemUsesJson(w, t, me->id, "branch");
    CHECK(!branch.empty() && branch.back()["cmd"] == "wield" && branch.back()["can"].get<bool>());
    std::string wornItem;
    for (const auto& [slot, it] : me->worn) wornItem = it;
    CHECK(!wornItem.empty());   // the base clothes
    bool off = false;
    for (const auto& u : c2::itemUsesJson(w, t, me->id, wornItem)) off |= u["cmd"] == "take_off";
    CHECK(off);
}

// LR-217: «почесать свинью» (pet_pig) is done to a pig of the village, by the player's order.
TEST(lr_survival_pet_a_pig) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    EntityId pig = kNone;
    double best = 1e18;
    for (const auto& [id, c] : w.characters())
        if (c.isAnimal() && c.species == "pig" && c.body.alive && c.status.family != me->status.family) {
            const double d = (c.pos.x - me->pos.x) * (c.pos.x - me->pos.x) + (c.pos.y - me->pos.y) * (c.pos.y - me->pos.y);
            if (d < best) best = d, pig = id;
        }
    if (pig == kNone) {   // a world without pigs: one of the village's
        Character p;
        p.species = "pig";
        p.pos = {me->pos.x + 2.0, me->pos.y};
        pig = w.addCharacter(p).id;
    }
    const double fun0 = me->needs.count("fun") ? me->needs.at("fun") : 0.0;
    {   // the menu on the pig offers it, and it can be done
        c2::ViewText t;
        c2::ActCatalog cat = c2::ActCatalog::make(w, loadJsonFile(kRoot + "/content/ui/wheel.json"));
        bool offered = false;
        for (const auto& a : c2::actsJson(w, t, cat, me->id, pig)) {
            std::printf("    menu: %s can=%d %s\n", a["id"].get<std::string>().c_str(), int(a["can"].get<bool>()), a["why"].get<std::string>().c_str());
            if (a["id"] == "pet_pig") offered = a["can"].get<bool>();
        }
        CHECK(offered);
    }
    const Command r = w.applyNow(playerCmd("perform", {{"id", me->id}, {"interaction", "pet_pig"}, {"target", pig}}));
    std::printf("  pet_pig: %s (pig %lld at %.0f m)\n", r.result.c_str(), (long long)pig, std::sqrt(best));
    CHECK_EQ(r.result, std::string("ok"));
    bool done = false;
    for (int i = 0; i < kTicksPerDay / 12 && !done; ++i) {
        w.step();
        for (const auto& e : me->ai.trace)
            if (e.code == "act.result" && e.params.value("action", std::string()).rfind("pet_pig", 0) == 0) done = true;
    }
    if (!done)
        for (const auto& e : me->ai.trace) std::printf("    %s %s\n", e.code.c_str(), e.params.dump().c_str());
    CHECK(done);
    (void)fun0;
}

// LR-221: what is taken from the land goes at once: a tree felled once falls (a stump is
// left), a bush broken for branches once is gone, a handful of scree picked up is gone.
TEST(lr_survival_taken_from_the_land_goes) {
    World w = survivalWorld();
    Character* me = leadOne(w);
    CHECK(me);
    if (!me) return;
    me->inventory["axe"] = 1;
    me->knowledge.insert("woodcutting");
    struct Case { const char* art; const char* act; const char* item; const char* left; };
    const Case cases[] = {
        {"kit:oak", "fell_oak_tree", "log", "stump"},
        {"kit:birch", "fell_birch_tree", "log", "stump"},
        {"kit:bush_clump1", "break_branches", "branch", ""},
        {"na_mountain_scree", "pick_up_stone", "stone", ""},
        {"na_north_moss_stones", "pick_up_stone", "stone", ""},
    };
    double dx = 2.0;
    for (const auto& k : cases) {
        const double x = me->pos.x + dx, y = me->pos.y + 0.4;
        dx += 3.0;
        const EntityId id = natureClaim(w, x, y, k.art);
        CHECK(id != kNone);
        if (id == kNone) continue;
        const int n0 = has(*me, k.item);
        const bool got = performUntil(w, *me, k.act, id, [&] { return has(*me, k.item) > n0; });
        if (!got) std::printf("  %s: %s gave no %s\n", k.art, k.act, k.item);
        CHECK(got);
        for (int i = 0; i < 12; ++i) w.step();
        if (w.object(id)) std::printf("  %s still stands after %s\n", k.art, k.act);
        CHECK(w.object(id) == nullptr);
        const auto gone = natureGoneIn(w, x - 0.5, y - 0.5, x + 0.5, y + 0.5);
        CHECK(gone.size() == 1 && gone[0].left == k.left);
        me->inventory.erase(k.item);   // put down: logs are heavy
    }
}
