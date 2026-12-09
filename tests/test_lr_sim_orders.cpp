// LR-274: orders and hired work, one template both ways (sim/orders.hpp): the
// player orders from an NPC maker (it answers by its weights, the chance is
// shown first); an NPC orders from the player's person (the player answers,
// hands the thing over); an order not kept breaks with trust and a debt.
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/orders.hpp"
#include "sim/player_asks.hpp"
#include "sim/trade.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    installAi(w);
    return w;
}

Command cmdOf(const std::string& type, Json args, int player = 1) {
    Command c;
    c.source = "player:" + std::to_string(player);
    c.type = type;
    c.args = std::move(args);
    c.args["player"] = player;
    return c;
}

std::vector<Character*> adults(World& w, size_t n) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult") continue;
        bool ok = true;
        for (const Character* o : out) ok = ok && o->status.family != c.status.family;
        if (!ok) continue;
        out.push_back(&c);
        if (out.size() == n) break;
    }
    for (size_t i = 0; i < out.size(); ++i) {
        Character& c = *out[i];
        c.inventory.clear();
        c.relations.clear();
        c.occupation.clear();
        c.deal = Json::object();
        c.ai.fsm = FsmState{};
        c.ai.goal = GoalInstance{};
        c.ai.plan = Plan{};
        c.ai.queue.clear();
        for (auto& [k, v] : c.needs) v = 0.9;
        c.pos = {100.0 + 1.5 * static_cast<double>(i), 100.0};
    }
    return out;
}

} // namespace

TEST(lr_sim_orders_player_orders_from_npc_maker) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& smith = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["coin"] = 200;
    // one who cannot make it and has none: no chance at all
    const Command q0 = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", smith.id}, {"item", "moonstone"}}));
    CHECK(q0.result.rfind("ok:0:", 0) == 0);
    // one who has it: the chance grows with the price
    smith.inventory["axe"] = 1;
    const Command lo = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", smith.id}, {"item", "axe"}, {"price", 1}}));
    const Command hi = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", smith.id}, {"item", "axe"}, {"price", 90}}));
    auto pct = [](const std::string& r) { return std::stoi(r.substr(3, r.find(':', 3) - 3)); };
    CHECK(pct(hi.result) > pct(lo.result));
    // asked at a good price until taken (the maker's own roll)
    int id = 0;
    for (int i = 0; i < 12; ++i) {
        const Command c = w.applyNow(cmdOf("order_place", {{"id", me.id}, {"maker", smith.id}, {"item", "axe"}, {"price", 90}}));
        CHECK(c.result.rfind("ok:", 0) == 0);
        id = std::stoi(c.result.substr(3));
        if (orderById(w, id)->status == "open") break;
        w.step();
    }
    CHECK(orderById(w, id) && orderById(w, id)->status == "open");
    CHECK(smith.has("coin") > 0);   // the advance
    // made (it has it): handed over within reach, the rest paid (or offered for the rest,
    // when it has to walk over: the player pays by a yes)
    for (int i = 0; i < 60 && orderById(w, id)->status == "open"; ++i) {
        me.pos = smith.pos;
        w.step();
        if (pendingAsk(w, me, smith.id))
            w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", smith.id}}));
    }
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK_EQ(me.has("axe"), 1);
    CHECK_EQ(orderById(w, id)->paid, 90);
}

TEST(lr_sim_orders_npc_orders_from_player_who_answers_and_delivers) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    npc.inventory["coin"] = 50;
    Order o;
    o.item = "axe";
    o.price = 20;
    o.due = w.now() + 2 * kTicksPerDay;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    const Json* a = pendingAsk(w, me, npc.id);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK_EQ(a->value("kind", std::string()), std::string("order"));
    CHECK_EQ(orderById(w, id)->status, std::string("asked"));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("open"));
    CHECK_EQ(me.has("coin"), 6);   // the advance, 30%
    // nothing made yet: cannot hand over
    CHECK_EQ(w.applyNow(cmdOf("order_deliver", {{"id", me.id}, {"order", id}})).result, std::string("rejected:no_axe"));
    me.inventory["axe"] = 1;
    npc.pos = me.pos;
    CHECK_EQ(w.applyNow(cmdOf("order_deliver", {{"id", me.id}, {"order", id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK_EQ(npc.has("axe"), 1);
    CHECK_EQ(me.has("coin"), 20);
    CHECK(npc.relations[me.id].trust > 0.0);
}

TEST(lr_sim_orders_not_kept_breaks) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    npc.inventory["coin"] = 50;
    Order o;
    o.item = "axe";
    o.price = 20;
    o.due = w.now() + kTicksPerDay / 2;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    const double trust0 = npc.relations[me.id].trust;
    for (Tick i = 0; i < kTicksPerDay && orderById(w, id)->status == "open"; ++i) w.step();
    CHECK_EQ(orderById(w, id)->status, std::string("broken"));
    CHECK(npc.relations[me.id].trust < trust0);
    CHECK(me.relations[npc.id].debt >= 6.0);   // the advance is owed back
    // orders survive a save
    World w2(realContent());
    w2.loadJson(w.toJson());
    CHECK(orderById(w2, id).has_value());
}

// When nobody sells what its work lacks, an NPC orders it from one whose craft makes it.
TEST(lr_sim_orders_npc_orders_what_nobody_sells) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    npc.status.settlement = me.status.settlement;
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    CHECK_EQ(w.applyNow(cmdOf("set_occupation", {{"id", me.id}, {"role", "smith"}})).result, std::string("ok"));
    me.inventory.erase("axe");
    npc.inventory["coin"] = 60;
    const Json* a = nullptr;
    for (int i = 0; i < 40 && !a; ++i) {
        npc.inventory.erase("axe");
        npc.ai.lastFailReason = "goap.no_chain:has:axe>=1";
        w.step();
        a = pendingAsk(w, me, npc.id);
    }
    CHECK(a != nullptr);
    if (a) CHECK_EQ(a->value("kind", std::string()), std::string("order"));
}

// Stage 3: a hand in someone's pack. pickpocket (target carried) is done to anyone
// carrying the thing, the player's person too; no asking, the witnesses decide.
TEST(lr_sim_pickpocket_from_anyone_the_player_too) {
    World w = realWorld();
    auto p = adults(w, 3);
    Character& me = *p[0];
    Character& thief = *p[1];
    Character& other = *p[2];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["meal"] = 2;
    thief.relations[me.id].familiarity = 0.3;
    thief.pos = me.pos;
    thief.ai.queue.push_back(QueuedTask{"pickpocket#item=meal", me.id, 0.95, w.now(), 48, "test", "test"});
    for (int i = 0; i < 30 && me.has("meal") == 2; ++i) {
        thief.pos = me.pos;
        for (auto& [k, v] : thief.needs) v = 0.9;
        w.step();
    }
    CHECK_EQ(me.has("meal"), 1);
    CHECK(thief.has("meal") >= 1 || std::any_of(thief.memory.begin(), thief.memory.end(),
                                                [](const MemoryEntry& m) { return m.type == "stole"; }));
    // the player's person does it too, by order, to an NPC
    other.inventory["herbs"] = 1;
    other.pos = me.pos;
    me.relations[other.id].familiarity = 0.3;
    const Command c = w.applyNow(cmdOf("perform", {{"id", me.id}, {"interaction", "pickpocket"}, {"target", other.id},
                                                   {"params", {{"item", "herbs"}}}}));
    CHECK_EQ(c.result, std::string("ok"));
    for (int i = 0; i < 20 && me.has("herbs") == 0; ++i) {
        other.pos = me.pos;
        w.step();
    }
    CHECK_EQ(me.has("herbs"), 1);
    CHECK_EQ(other.has("herbs"), 0);
}
