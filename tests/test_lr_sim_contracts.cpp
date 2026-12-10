// LR-323: contracts with terms (sim/orders.hpp): a subject (teach, give, keep, silence,
// make, work) + counter-terms (coin, a thing, a service in return, a pledge, an oath) +
// keeping and breaking (a breach is a deed: fact, memory, rumour, debt settled by amends).
// Both ways and between NPCs: the player asks an NPC, an NPC asks the player (with an
// offer), an NPC looks for a teacher by itself.
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/amends.hpp"
#include "sim/culture.hpp"
#include "sim/outings.hpp"
#include "sim/orders.hpp"
#include "sim/pantheon.hpp"
#include "sim/player_asks.hpp"
#include "sim/rumors.hpp"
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

// Runs the world until the contract leaves `status` (at most `ticks`).
void runWhile(World& w, int id, const std::string& status, Tick ticks) {
    for (Tick i = 0; i < ticks && orderById(w, id) && orderById(w, id)->status == status; ++i) w.step();
}

// The player asks until the NPC takes it (its own roll each time).
int placeUntilTaken(World& w, const Json& args) {
    int id = 0;
    for (int i = 0; i < 16; ++i) {
        const Command c = w.applyNow(cmdOf("order_place", args));
        if (c.result.rfind("ok:", 0) != 0) {
            std::printf("  order_place: %s\n", c.result.c_str());
            return 0;
        }
        id = std::stoi(c.result.substr(3));
        if (orderById(w, id)->status == "open") return id;
        w.step();
    }
    return id;
}

} // namespace

TEST(lr_sim_contracts_content_valid) {
    ValidationReport r;
    validateContracts(realContent(), r);
    for (const auto& e : r.errors) std::printf("  %s\n", e.c_str());
    CHECK(r.ok());
    for (const char* k : {"make", "give", "work", "teach", "keep", "silence"}) CHECK(!contractSubject(realContent(), k).empty());
    CHECK(contractSubject(realContent(), "nonsense").empty());
}

// "Teach me for a fee": the teacher queues lessons (the catalog's teach act with the skill),
// the pupil consents more readily, each lesson counts; enough lessons = the rest paid, done.
TEST(lr_sim_contracts_teach_for_pay) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& master = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["coin"] = 200;
    me.skills["smithing"] = 0.05;
    master.skills["smithing"] = 0.8;
    // no teaching what one does not know well
    master.skills["pottery"] = 0.1;
    const Command bad = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", master.id}, {"kind", "teach"}, {"skill", "pottery"}}));
    CHECK(bad.result.rfind("ok:0:", 0) == 0);
    const int id = placeUntilTaken(w, {{"id", me.id}, {"maker", master.id}, {"kind", "teach"}, {"skill", "smithing"}, {"price", 40}});
    CHECK(id > 0 && orderById(w, id)->status == "open");
    if (!id || orderById(w, id)->status != "open") return;
    const std::string act = "teach_skill#skill=smithing";
    CHECK(w.content().interaction(act) != nullptr);
    CHECK(std::any_of(master.ai.queue.begin(), master.ai.queue.end(),
                      [&](const QueuedTask& q) { return q.task == act && q.target == me.id; }));
    CHECK(contractConsentBonus(w, master, me, act) > 0.0);
    CHECK_EQ(contractConsentBonus(w, me, master, act), 0.0);
    const int coin0 = master.has("coin");
    CHECK(coin0 >= 12);   // the advance, 30%
    // lessons given (the act's own hook counts them; another act or pupil does not)
    contractActDone(w, master, "teach_skill#skill=pottery", &me);
    contractActDone(w, master, act, &master);
    CHECK_EQ(orderById(w, id)->acts, 0);
    for (int i = 0; i < 3; ++i) contractActDone(w, master, act, &me);
    CHECK_EQ(orderById(w, id)->acts, 3);
    const int mine0 = me.has("coin");
    runWhile(w, id, "open", 12);
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK_EQ(orderById(w, id)->paid, 40);
    // the rest paid on the last lesson (the live world may move a coin or two besides)
    CHECK(mine0 - me.has("coin") >= 40 - orderById(w, id)->advance - 6);
    CHECK(me.relations[master.id].debt == 0.0);
}

// "Teach me, I'll work it off": a service in return opens as a contract the other way
// when the first is kept: the teacher is served (the pupil hired for its household).
TEST(lr_sim_contracts_service_in_return) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& pupil = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.skills["smithing"] = 0.8;
    pupil.skills["smithing"] = 0.05;
    Order o;
    o.kind = "teach";
    o.skill = "smithing";
    o.price = 0;
    o.due = w.now() + 3 * kTicksPerDay;
    o.terms = Json::array({{{"t", "service"}, {"kind", "work"}, {"task", "tend_fields_task"}, {"days", 1}}});
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, pupil, me, o, why, &id));
    const Json* a = pendingAsk(w, me, pupil.id);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK_EQ(a->value("order_kind", std::string()), std::string("teach"));
    CHECK(a->contains("terms"));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", pupil.id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("open"));
    for (int i = 0; i < 3; ++i) contractActDone(w, me, "teach_skill#skill=smithing", &pupil);
    runWhile(w, id, "open", 12);
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    bool served = false;
    for (const Order& x : ordersOf(w, me.id))
        if (x.parent == id && x.kind == "work" && x.client == me.id && x.maker == pupil.id && x.status == "open") served = true;
    CHECK(served);
    CHECK_EQ(hiredFamily(pupil), me.status.family);
}

// A promise sworn by a Power and backed by a pledge, broken: the pledge stays with the
// client, the world law of oaths is broken, the breach is a deed (fact, memory, rumour)
// that the client holds against the maker as any wrong, the advance owed back.
TEST(lr_sim_contracts_pledge_oath_breach) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["coin"] = 200;
    npc.inventory["axe"] = 1;
    npc.inventory["meal"] = 3;
    npc.pos = {me.pos.x + 60.0, me.pos.y};   // too far to hand it over at once
    const Json terms = Json::array({{{"t", "pledge"}, {"item", "meal"}, {"n", 2}}, {{"t", "oath"}}});
    // terms move the chance: an oath and a pledge make the promise likelier
    const Command q0 = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", npc.id}, {"kind", "give"}, {"item", "axe"}, {"price", 10}}));
    const Command q1 = w.applyNow(
        cmdOf("order_quote", {{"id", me.id}, {"maker", npc.id}, {"kind", "give"}, {"item", "axe"}, {"price", 10}, {"terms", terms}}));
    auto pct = [](const std::string& r) { return std::stoi(r.substr(3, r.find(':', 3) - 3)); };
    CHECK(pct(q1.result) > pct(q0.result));
    const int id = placeUntilTaken(w, {{"id", me.id}, {"maker", npc.id}, {"kind", "give"}, {"item", "axe"}, {"price", 60},
                                       {"days", 1}, {"terms", terms}});
    CHECK(id > 0 && orderById(w, id)->status == "open");
    if (!id || orderById(w, id)->status != "open") return;
    CHECK_EQ(me.has("meal"), 2);   // the pledge, held until done
    const int advance = orderById(w, id)->advance;
    CHECK(advance > 0);
    npc.inventory.erase("axe");   // sold it elsewhere
    const size_t facts0 = w.facts().size();
    const size_t breaches0 = breachLog(w).size();
    runWhile(w, id, "open", 2 * kTicksPerDay);
    CHECK_EQ(orderById(w, id)->status, std::string("broken"));
    CHECK_EQ(me.has("meal"), 2);   // the pledge is the client's now
    CHECK(npc.relations[me.id].debt >= advance);
    CHECK(breachLog(w).size() > breaches0);
    CHECK_EQ(breachLog(w).back().value("law", std::string()), std::string("oath"));
    const Fact* f = nullptr;
    for (size_t i = facts0; i < w.facts().size(); ++i)
        if (w.facts()[i].pred == "breach") f = &w.facts()[i];
    CHECK(f != nullptr);
    if (f) {
        CHECK_EQ(f->role("doer"), npc.id);
        CHECK_EQ(f->role("victim"), me.id);
    }
    CHECK(std::any_of(me.memory.begin(), me.memory.end(), [&](const MemoryEntry& m) {
        return m.type == "contract_broken" && !m.who.empty() && m.who[0] == npc.id && f && m.fact == f->id;
    }));
    const Grievance g = grievanceOf(w, me, npc.id);
    CHECK(g.any());
    CHECK(g.debt >= advance);   // amends: the loss to make good
    CHECK(f && rumorOfFact(w, f->id, me.id) != kNone);
}

// keep: the client's thing held for some days and given back; lost = broken.
TEST(lr_sim_contracts_keep_and_give_back) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["coin"] = 100;
    me.inventory["brooch"] = 1;
    const int id = placeUntilTaken(w, {{"id", me.id}, {"maker", npc.id}, {"kind", "keep"}, {"item", "brooch"}, {"price", 20}, {"days", 1}});
    CHECK(id > 0 && orderById(w, id)->status == "open");
    if (!id || orderById(w, id)->status != "open") return;
    CHECK_EQ(me.has("brooch"), 0);
    CHECK_EQ(npc.has("brooch"), 1);
    runWhile(w, id, "open", 2 * kTicksPerDay);
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK_EQ(me.has("brooch"), 1);
    // again, and the keeper loses it
    me.inventory["coin"] = 100;
    const int id2 = placeUntilTaken(w, {{"id", me.id}, {"maker", npc.id}, {"kind", "keep"}, {"item", "brooch"}, {"price", 20}, {"days", 1}});
    CHECK(id2 > 0 && orderById(w, id2)->status == "open");
    if (!id2) return;
    npc.inventory.erase("brooch");
    runWhile(w, id2, "open", 2 * kTicksPerDay);
    CHECK_EQ(orderById(w, id2)->status, std::string("broken"));
    bool lost = false;
    for (const Fact& f : w.facts())
        if (f.pred == "breach" && f.role("doer") == npc.id && f.goods.count("brooch")) lost = true;
    CHECK(lost);
}

// silence: paid to keep a fact quiet; telling it breaks the promise at once.
TEST(lr_sim_contracts_silence_broken_by_telling) {
    World w = realWorld();
    auto p = adults(w, 3);
    Character& me = *p[0];
    Character& npc = *p[1];
    Character& other = *p[2];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    Fact f;
    f.pred = "theft";
    f.roles["doer"] = npc.id;
    f.tags = {"deed", "theft"};
    const EntityId fact = w.addFact(f).id;
    npc.inventory["coin"] = 50;
    Order o;
    o.kind = "silence";
    o.about = fact;
    o.due = w.now() + 5 * kTicksPerDay;
    o.price = 12;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("open"));
    CHECK_EQ(me.has("coin"), 12);   // hush money is paid up front (advance_share 1)
    recordRetelling(w, fact, other.id, npc.id, 1.0, 1, Json(), {});   // someone else telling it: no matter
    CHECK_EQ(orderById(w, id)->status, std::string("open"));
    recordRetelling(w, fact, me.id, other.id, 1.0, 1, Json(), {});
    CHECK_EQ(orderById(w, id)->status, std::string("broken"));
    CHECK(me.relations[npc.id].debt >= 12.0);
}

// An NPC asking a favour or help offers something for it; a yes pays it (help: when done).
TEST(lr_sim_contracts_asks_with_offer) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    // the offer: coin when it has some to spare, else a thing it has plenty of, else a service
    npc.inventory["coin"] = 30;
    const Json of = offerFor(w, npc, me, 6.0);
    CHECK(of.contains("coin") && of.value("coin", 0) > 0);
    npc.inventory.erase("coin");
    npc.inventory["meal"] = 8;
    const Json of2 = offerFor(w, npc, me, 6.0);
    CHECK(of2.contains("item") || of2.contains("service"));
    npc.inventory.clear();
    const Json of3 = offerFor(w, npc, me, 6.0);
    CHECK(of3.contains("service"));
    // a favour with coin offered: the meal goes, the coin comes
    npc.inventory["coin"] = 30;
    me.inventory["meal"] = 1;
    postAsk(w, me, npc, "favor", {{"want", "meal"}, {"act", "give_food"}, {"offer", {{"coin", 4}}}});
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}})).result, std::string("ok"));
    CHECK_EQ(me.has("coin"), 4);
    CHECK_EQ(npc.has("meal"), 1);
    bool rec = false;
    for (const Order& o : ordersOf(w, me.id)) rec = rec || (o.kind == "give" && o.status == "done" && o.price == 4);
    CHECK(rec);
    // help with an offer: a work contract on the asker's household, paid when done
    const std::string task = w.content().task("help_neighbours_task") ? "help_neighbours_task" : "";
    if (!task.empty()) {
        postAsk(w, me, npc, "help", {{"task", task}, {"at", npc.id}, {"offer", {{"coin", 5}}}});
        CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}})).result, std::string("ok"));
        CHECK_EQ(hiredFamily(me), npc.status.family);
        bool work = false;
        for (const Order& o : ordersOf(w, me.id)) work = work || (o.kind == "work" && o.status == "open" && o.price == 5);
        CHECK(work);
    }
}

// Between NPCs: a grown person looks for a teacher of what it works at by itself.
TEST(lr_sim_contracts_npc_seeks_teacher) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& learner = *p[0];
    Character& master = *p[1];
    learner.skills["smithing"] = 0.1;
    master.skills["smithing"] = 0.9;
    learner.inventory["coin"] = 200;
    master.relations[learner.id].affinity = 0.6;
    bool sought = false;
    for (int day = 0; day < 40 && !sought; ++day) {
        for (Tick i = 0; i < kTicksPerDay; ++i) w.step();
        for (const auto& [id, c] : w.characters())
            for (const Order& o : ordersOf(w, id))
                if (o.kind == "teach" && o.client == id) sought = true;
    }
    CHECK(sought);
}

// A loan at interest: the lender gives the coin, the borrower gives back more by the due day
// (the player's person by its own hand); every loan is a deed of the lender's work.
TEST(lr_sim_contracts_loan_player_borrows_and_pays_back) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& lender = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    lender.inventory["coin"] = 200;
    // one who has not the sum cannot lend it
    const Command q0 = w.applyNow(cmdOf("order_quote", {{"id", me.id}, {"maker", lender.id}, {"kind", "loan"}, {"price", 500}}));
    CHECK(q0.result.rfind("ok:0:", 0) == 0);
    const int id = placeUntilTaken(w, {{"id", me.id}, {"maker", lender.id}, {"kind", "loan"}, {"price", 25}});
    CHECK(id > 0 && orderById(w, id)->status == "open");
    if (!id || orderById(w, id)->status != "open") return;
    const Order o = *orderById(w, id);
    CHECK_EQ(me.has("coin"), 25);
    CHECK(o.n > 25);   // given back with interest
    CHECK(workFame(lender, "lender") > 0.0 || workFame(lender, "usurer") > 0.0);
    // given back in two goes (all it has, then the rest)
    CHECK_EQ(w.applyNow(cmdOf("order_deliver", {{"id", me.id}, {"order", id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("open"));
    me.inventory["coin"] = 40;
    CHECK_EQ(w.applyNow(cmdOf("order_deliver", {{"id", me.id}, {"order", id}})).result, std::string("ok"));
    CHECK_EQ(orderById(w, id)->status, std::string("done"));
    CHECK_EQ(me.has("coin"), 40 - (o.n - 25));
}

// An NPC borrower that cannot give it back breaks the loan: its debt, its deed.
TEST(lr_sim_contracts_loan_npc_defaults) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["coin"] = 50;
    Order o;
    o.kind = "loan";
    o.price = 10;
    o.due = w.now() + kTicksPerDay;
    std::string why;
    int id = 0;
    CHECK(placeOrder(w, npc, me, o, why, &id));
    const Json* a = pendingAsk(w, me, npc.id);
    CHECK(a && a->value("order_kind", std::string()) == "loan");
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", npc.id}})).result, std::string("ok"));
    CHECK_EQ(me.has("coin"), 40);
    npc.inventory.erase("coin");   // spent it all
    const int owed = orderById(w, id)->n;
    for (Tick i = 0; i < 2 * kTicksPerDay && orderById(w, id)->status == "open"; ++i) {
        npc.inventory.erase("coin");
        w.step();
    }
    CHECK_EQ(orderById(w, id)->status, std::string("broken"));
    CHECK(npc.relations[me.id].debt >= owed);
    bool deed = false;
    for (const Fact& f : w.facts()) deed = deed || (f.pred == "breach" && f.role("doer") == npc.id && f.role("victim") == me.id);
    CHECK(deed);
}

// Where the lender's faith frowns on usury the loan is a deed of a secret work.
TEST(lr_sim_contracts_loan_secret_where_usury_is_a_sin) {
    World w = realWorld();
    Character* frowned = nullptr;
    Character* free = nullptr;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult") continue;
        const double m = faithLegalMult(w, c, "usury");
        if (m >= 1.05 && !frowned) frowned = &c;
        if (m < 1.05 && !free) free = &c;
    }
    if (!frowned)   // a faith that shares its bread (doctrines wealth.shared_bread) frowns on usury
        for (auto& [id, c] : w.characters()) {
            if (c.isAnimal() || !c.body.alive || c.body.stage() != "adult" || &c == free) continue;
            c.faith = "hearth_faith";
            if (faithLegalMult(w, c, "usury") >= 1.05) frowned = &c;
            break;
        }
    std::printf("  frowned %s, free %s\n", frowned ? "found" : "none", free ? "found" : "none");
    CHECK(frowned != nullptr && free != nullptr);
    Character* borrower = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && &c != frowned && &c != free) borrower = &c;
    CHECK(borrower != nullptr);
    if (!borrower) return;
    for (Character* lender : {frowned, free}) {
        if (!lender) continue;
        lender->inventory["coin"] = 500;
        lender->deal = Json::object();
        Order o;
        o.kind = "loan";
        o.price = 10;
        o.due = w.now() + 3 * kTicksPerDay;
        // asked until it lends (its own roll each day)
        for (int i = 0; i < 30 && workFame(*lender, "lender") == 0.0 && workFame(*lender, "usurer") == 0.0; ++i) {
            std::string why;
            placeOrder(w, *borrower, *lender, o, why);
            w.step();
        }
        if (lender == frowned) {
            CHECK(workFame(*lender, "usurer") > 0.0);
            CHECK_EQ(workFame(*lender, "lender"), 0.0);
        } else {
            CHECK(workFame(*lender, "lender") > 0.0);
            CHECK_EQ(workFame(*lender, "usurer"), 0.0);
        }
    }
}
