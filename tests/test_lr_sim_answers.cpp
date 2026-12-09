// LR-286: the player's answers beyond yes/no (sim/ask_answers.hpp): a variant opens by the
// person's skills and traits against a hidden roll, shows its chance, is tried once and
// changes the ask; and hired work both ways (sim/orders.hpp): the hand works the client's
// household as its own, is paid for acts done, the NPC hires the player's person too.
#include <algorithm>
#include <cmath>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/ask_answers.hpp"
#include "sim/orders.hpp"
#include "sim/player_asks.hpp"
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
        c.deal = Json::object();
        c.ai.queue.clear();
        c.pos = {100.0 + 1.5 * static_cast<double>(i), 100.0};
    }
    return out;
}

bool has(const std::vector<AnswerVariant>& v, const std::string& id) {
    return std::any_of(v.begin(), v.end(), [&](const AnswerVariant& a) { return a.id == id; });
}

} // namespace

TEST(lr_sim_answers_content_valid) {
    ValidationReport r;
    validateAskAnswers(realContent(), r);
    for (const auto& e : r.errors) std::printf("  %s\n", e.c_str());
    CHECK(r.ok());
}

// A haggle opens to a silver-tongued skilled trader always; to one without the skill only by the hidden
// roll (fewer asks); the same ask shows the same variants every time (no re-rolling).
TEST(lr_sim_answers_reveal_by_skill_and_hidden_roll) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    npc.inventory["coin"] = 40;
    npc.inventory["axe"] = 1;
    int skilled = 0, plain = 0;
    const int n = 40;
    for (int i = 0; i < n; ++i) {
        Json ask = {{"from", npc.id}, {"kind", "trade"}, {"tick", static_cast<Tick>(i)}, {"mode", "sell"},
                    {"give", {{"axe", 1}}}, {"take", {{"coin", 10}}}};
        me.skills["trade"] = 1.0;
        me.traits.push_back("silver_tongue");
        skilled += has(answerVariants(w, me, ask), "haggle");
        me.traits.pop_back();
        me.skills["trade"] = 0.0;
        const bool a = has(answerVariants(w, me, ask), "haggle");
        plain += a;
        CHECK_EQ(has(answerVariants(w, me, ask), "haggle"), a); // one hidden roll per ask
    }
    CHECK_EQ(skilled, n);
    CHECK(plain < n);
    // a variant shows its chance, within the file's bounds
    me.skills["trade"] = 1.0;
    Json ask = {{"from", npc.id}, {"kind", "trade"}, {"tick", Tick{0}}, {"mode", "sell"}, {"give", {{"axe", 1}}}, {"take", {{"coin", 10}}}};
    for (const auto& v : answerVariants(w, me, ask)) CHECK(v.chance >= 0.03 && v.chance <= 0.95);
}

// Picking a haggle on a deal: a success lowers what the player pays, a failure cools the
// asker; either way it is tried once, and the player still says yes or no after.
TEST(lr_sim_answers_haggle_once_then_answer) {
    int wins = 0, fails = 0;
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
        World w = realWorld(seed);
        auto p = adults(w, 2);
        Character& me = *p[0];
        Character& npc = *p[1];
        CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
        me.skills["trade"] = 1.0;
        me.skills["persuasion"] = 0.6;
        me.traits.push_back("silver_tongue");
        me.inventory["coin"] = 30;
        npc.inventory["axe"] = 1;
        postAsk(w, me, npc, "trade", {{"mode", "sell"}, {"give", {{"axe", 1}}}, {"take", {{"coin", 10}}}});
        const double aff0 = npc.relations[me.id].affinity;
        const Command c = w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"variant", "haggle"}, {"from", npc.id}}));
        const Json* a = pendingAsk(w, me, npc.id);
        CHECK(a != nullptr);
        if (!a) continue;
        if (c.result == "ok") {
            ++wins;
            CHECK(a->value("take", Json::object()).value("coin", 0) < 10);
        } else {
            ++fails;
            CHECK_EQ(c.result, std::string("answer_failed:haggle"));
            CHECK(npc.relations[me.id].affinity < aff0);
        }
        CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"variant", "haggle"}, {"from", npc.id}})).result,
                 std::string("rejected:answer_tried"));
        CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
        CHECK(me.has("axe") == 1);
    }
    CHECK(wins > 0);
    CHECK(fails > 0);
}

// Asked to pay for help: a won ask_pay is handed over with the yes. Demanded amends:
// a won demand settles the apology and the coin changes hands.
TEST(lr_sim_answers_pay_and_amends) {
    int paid = 0, amended = 0;
    for (std::uint64_t seed = 1; seed <= 16; ++seed) {
        World w = realWorld(seed);
        auto p = adults(w, 2);
        Character& me = *p[0];
        Character& npc = *p[1];
        CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
        me.skills["trade"] = 1.0;
        me.skills["persuasion"] = 1.0;
        me.skills["law"] = 1.0;
        npc.inventory["coin"] = 20;
        postAsk(w, me, npc, "help", {{"task", "tend_fields_task"}, {"at", npc.id}});
        bool won = false;
        std::string why;
        if (answerWith(w, me, "ask_pay", won, why, npc.id) && won) {
            CHECK(pendingAsk(w, me, npc.id)->value("pay", 0) > 0);
            CHECK(answerAsk(w, me, true, why, npc.id));
            CHECK(me.has("coin") > 0);
            ++paid;
        }
        me.inventory.erase("coin");
        me.deal = Json::object();
        postAsk(w, me, npc, "apology", {{"chance", 0.5}});
        if (answerWith(w, me, "demand_amends", won, why, npc.id) && won) {
            CHECK(pendingAsk(w, me, npc.id) == nullptr); // settled
            CHECK(me.has("coin") > 0);
            ++amended;
        }
    }
    CHECK(paid > 0);
    CHECK(amended > 0);
}

// An NPC hires the player's person: the player answers; while hired the client's things
// count as the hand's own; acts done on them earn the pay at the due day.
TEST(lr_sim_hire_npc_hires_player_paid_for_acts) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    npc.inventory["coin"] = 50;
    Order o;
    o.kind = "work";
    o.task = "tend_fields_task";
    o.price = 12;
    o.due = w.now() + kTicksPerDay / 4;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    const Json* a = pendingAsk(w, me, npc.id);
    CHECK(a != nullptr);
    if (a) CHECK_EQ(a->value("order_kind", std::string()), std::string("work"));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    CHECK_EQ(hiredFamily(me), npc.status.family);
    WorldObject field;
    field.ownerFamily = npc.status.family;
    CHECK_EQ(ownerRelation(me, &field), std::string("family"));
    hiredActDone(me, npc.status.family);
    hiredActDone(me, npc.status.family);
    const int coin0 = me.has("coin");
    for (Tick i = 0; i < kTicksPerDay && orderById(w, id)->status == "open"; ++i) w.step();
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK(me.has("coin") > coin0);
    CHECK_EQ(hiredFamily(me), kNone);
    CHECK_EQ(ownerRelation(me, &field), std::string("other"));
}

// Hired and idle: no acts on the client's things, no pay, the order breaks.
TEST(lr_sim_hire_without_work_breaks) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    npc.inventory["coin"] = 50;
    Order o;
    o.kind = "work";
    o.task = "tend_fields_task";
    o.price = 12;
    o.due = w.now() + kTicksPerDay / 4;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    for (Tick i = 0; i < kTicksPerDay && orderById(w, id)->status == "open"; ++i) w.step();
    CHECK_EQ(orderById(w, id)->status, std::string("broken"));
    CHECK_EQ(hiredFamily(me), kNone);
}

// What the player can hire someone for follows the household's need (work_tasks when) and
// the hand's skill; ripe fields of one's own open the harvest hire, with a chance shown.
TEST(lr_sim_hire_offers_follow_need_and_skill) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& hand = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    for (EntityId f : w.objectsOfType("field"))
        if (WorldObject* o = w.object(f); o && o->ownerFamily == me.status.family) o->stock.erase("ripe");
    hand.skills["farming"] = 0.5;
    // give the household a ripe field
    EntityId fid = kNone;
    for (EntityId f : w.objectsOfType("field")) {
        fid = f;
        break;
    }
    CHECK(fid != kNone);
    if (fid == kNone) return;
    WorldObject* field = w.object(fid);
    field->ownerFamily = me.status.family;
    field->stock["ripe"] = 6;
    const auto offers = hireOffers(w, me, hand);
    auto it = std::find_if(offers.begin(), offers.end(), [](const HireOffer& h) { return h.task == "tend_fields_task"; });
    CHECK(it != offers.end());
    if (it != offers.end()) CHECK(it->chance > 0.0 && it->price > 0);
    hand.skills["farming"] = 0.0;
    const auto unskilled = hireOffers(w, me, hand);
    CHECK(std::none_of(unskilled.begin(), unskilled.end(), [](const HireOffer& h) { return h.task == "tend_fields_task"; }));
}
