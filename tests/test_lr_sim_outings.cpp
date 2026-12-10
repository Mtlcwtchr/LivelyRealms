// LR-322: work one is known for, going out, hospitality (sim/outings.hpp). Headless scenes:
// the player's person opens the house for trade with nothing given, sells, earns the name and
// the occupation by deeds; buyers know of a seller only by what they saw, heard or were told;
// villagers go out in the evening to a known seller and sit down together; a host serves a
// guest or breaks the custom (a fact, a rumour, offence); the player's person as a host answers
// its guest itself.

#include <algorithm>
#include <cstdio>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/impressions.hpp"
#include "sim/outings.hpp"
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
        c.worn.clear();
        c.relations.clear();
        c.impressions.clear();
        c.occupation.clear();
        c.traits.clear();
        c.deal = Json::object();
        c.ai.fsm = FsmState{};
        c.ai.goal = GoalInstance{};
        c.ai.plan = Plan{};
        c.ai.queue.clear();
        for (auto& [k, v] : c.needs) v = 0.9;
        c.pos = {100.0 + 1.5 * static_cast<double>(i), 100.0};
        c.status.settlement = out[0]->status.settlement;
    }
    return out;
}

bool traced(const Character& c, const std::string& code) {
    return std::any_of(c.ai.trace.begin(), c.ai.trace.end(), [&](const TraceEntry& e) { return e.code == code; });
}

double affinity(const Character& a, EntityId b) {
    auto it = a.relations.find(b);
    return it == a.relations.end() ? 0.0 : it->second.affinity;
}

} // namespace

// No switch for a trade: the house shows it (a counter, a sign) and the deeds make the name.
TEST(lr_sim_outings_work_from_deeds) {
    World w = realWorld();
    auto p = adults(w, 3);
    Character& me = *p[0];
    Character& buyer = *p[1];
    Character& far = *p[2];
    far.pos = {me.pos.x + 400.0, me.pos.y};
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    // the raw command is not a player's way in (and never gives wares)
    CHECK_EQ(w.applyNow(cmdOf("set_occupation", {{"id", me.id}, {"role", "tavernkeeper"}})).result, std::string("rejected:by_deeds"));
    CHECK(me.occupation.empty());
    CHECK(sellingWork(w, me).empty());
    // a counter in the house: the household sells food and drink by it
    WorldObject ctr;
    ctr.type = "counter";
    ctr.pos = me.pos;
    ctr.ownerFamily = me.status.family;
    w.addObject(ctr);
    // the others of the household must not take the counter over: me is the only adult left there
    if (auto f = w.families().find(me.status.family); f != w.families().end())
        for (EntityId id : f->second.members)
            if (Character* m = w.character(id); m && m->id != me.id) m->body.alive = false;
    me.inventory["bread"] = 6;
    for (int i = 0; i < 7; ++i) w.step();
    CHECK_EQ(sellingWork(w, me), std::string("tavernkeeper"));
    CHECK(roleOf(w, me) != nullptr);
    CHECK_EQ(me.has("bread"), 6); // nothing given: no wares from the air
    CHECK_EQ(me.has("ale"), 0);
    CHECK(me.occupation.empty()); // not yet a tavernkeeper: one is known for deeds
    // nobody knows yet (unless one passed the counter just now)
    buyer.pos = {me.pos.x + 300.0, me.pos.y};
    buyer.impressions.clear();
    CHECK(!knowsWork(w, buyer, me, "tavernkeeper"));
    // a sale: the name grows, the buyer knows
    buyer.pos = {me.pos.x + 1.0, me.pos.y};
    buyer.inventory["coin"] = 20;
    buyer.needs["hunger"] = 0.3;
    makeOffer(w, buyer, me, {"buy", {{"coin", 4}}, {{"bread", 1}}});
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}})).result, std::string("ok"));
    CHECK(me.has("bread") <= 5);
    CHECK(workFame(me, "tavernkeeper") > 0.0);
    CHECK(traced(me, "work.sale"));
    CHECK(knowsWork(w, buyer, me, "tavernkeeper"));
    CHECK(!knowsWork(w, far, me, "tavernkeeper"));
    // told in a talk: the hearer knows of it from the seller's own word
    workInTalk(w, me, far);
    CHECK(knowsWork(w, far, me, "tavernkeeper"));
    // enough deeds: the occupation follows on the day's pass, and fades without them and a sign
    setWorkFame(me, "tavernkeeper", 0.4);
    workDaily(w);
    CHECK_EQ(me.occupation, std::string("tavernkeeper"));
    CHECK(traced(me, "work.known"));
    me.deal.erase("sign");
    setWorkFame(me, "tavernkeeper", 0.05);
    workDaily(w);
    CHECK(me.occupation.empty());
    CHECK(traced(me, "work.left"));
}

// A buyer goes only to a seller it knows of; a secret trade is told only to the trusted.
TEST(lr_sim_outings_buyers_go_to_whom_they_know) {
    World w = realWorld();
    auto p = adults(w, 3);
    Character& keeper = *p[0];
    Character& local = *p[1];
    Character& newcomer = *p[2];
    keeper.deal["sign"] = "tavernkeeper";
    CHECK(!knowsWork(w, local, keeper, "tavernkeeper"));
    setOccupation(w, keeper, "tavernkeeper", false); // the village's old tavernkeeper
    CHECK(workFame(keeper, "tavernkeeper") >= 0.5);
    CHECK(knowsWork(w, local, keeper, "tavernkeeper"));
    // a newcomer with no house here knows only what it saw or heard
    newcomer.home = kNone;
    CHECK(!knowsWork(w, newcomer, keeper, "tavernkeeper"));
    learnAspect(w, newcomer, keeper, "work.tavernkeeper", 0.6, 'g');
    CHECK(knowsWork(w, newcomer, keeper, "tavernkeeper"));
    // a fence is never known to all, and word of it goes only to the trusted
    CHECK(workIsSecret(w.content(), "fence"));
    setWorkFame(keeper, "fence", 0.9);
    CHECK(!knowsWork(w, local, keeper, "fence"));
    CHECK(!mayTellWork(w, newcomer, local, "work.fence"));
    newcomer.relations[local.id].trust = 0.8;
    CHECK(mayTellWork(w, newcomer, local, "work.fence"));
}

// In the evening villagers go out to the seller they know, buy, and sit down together.
TEST(lr_sim_outings_evening_at_the_tavern) {
    World w = realWorld();
    auto p = adults(w, 4);
    Character& keeper = *p[0];
    setOccupation(w, keeper, "tavernkeeper");
    keeper.inventory["ale"] = 20;
    keeper.inventory["bread"] = 20;
    for (size_t i = 1; i < p.size(); ++i) {
        p[i]->inventory["coin"] = 30;
        p[i]->pos = {keeper.pos.x + 8.0 + 2.0 * static_cast<double>(i), keeper.pos.y};
    }
    bool went = false, sold = false;
    for (int t = 0; t < kTicksPerDay * 3 && !(went && sold); ++t) {
        for (size_t i = 1; i < p.size(); ++i) {
            p[i]->needs["social"] = 0.1; // lonely and bored: they want company
            p[i]->needs["fun"] = 0.1;
            p[i]->needs["hunger"] = std::max(p[i]->need("hunger"), 0.6);
            went = went || traced(*p[i], "outing.seller");
        }
        sold = traced(keeper, "work.sale");
        w.step();
    }
    CHECK(went);
    CHECK(sold);
    CHECK(workFame(keeper, "tavernkeeper") > 0.6 - 0.02);
}

// A host serves a guest by custom and heart; one who refuses with food in the house breaks it.
TEST(lr_sim_outings_hospitality_served_and_breached) {
    World w = realWorld();
    auto p = adults(w, 3);
    Character& host = *p[0];
    Character& guest = *p[1];
    Character& seen = *p[2];
    auto visit = [&](Character& h, Character& g) {
        g.deal["outing"] = {{"venue", "visit"}, {"kind", "guest"}, {"at", h.id}, {"since", w.now()},
                            {"until", w.now() + kTicksPerDay}, {"served", false}};
        for (int i = 0; i < 7; ++i) {
            g.pos = {h.pos.x + 1.0, h.pos.y};
            w.step();
        }
    };
    // a generous friend sets food out
    host.traits = {"generous"};
    host.relations[guest.id].affinity = 0.8;
    host.inventory["bread"] = 3;
    guest.needs["hunger"] = 0.4;
    visit(host, guest);
    CHECK(traced(host, "hospitality.served") || traced(host, "hospitality.refused"));
    CHECK(guest.deal["outing"].value("served", false) || !guest.deal.contains("outing"));
    if (traced(host, "hospitality.served")) CHECK(guest.need("hunger") > 0.4);
    // a greedy host who loathes the guest turns him away with food in the house
    Character& miser = seen;
    miser.traits = {"greedy", "hoarder", "paranoid"};
    miser.relations[guest.id].affinity = -1.0;
    miser.inventory["bread"] = 5;
    const double aff0 = affinity(guest, miser.id);
    // where the custom is held high even a miser mostly gives in: a few visits
    for (int k = 0; k < 8 && !traced(miser, "hospitality.refused"); ++k) {
        miser.inventory["bread"] = 5;
        visit(miser, guest);
    }
    CHECK(traced(miser, "hospitality.refused"));
    CHECK(affinity(guest, miser.id) < aff0);
    if (traced(miser, "hospitality.breach")) {
        bool fact = false;
        for (const auto& f : w.facts())
            if (f.pred == "inhospitality" && f.role("doer") == miser.id && f.role("victim") == guest.id) fact = true;
        CHECK(fact);
    }
}

// The player's person as host: the guest asks, the player answers; a no breaks the custom.
TEST(lr_sim_outings_player_host_answers_guest) {
    World w = realWorld();
    auto p = adults(w, 2);
    Character& me = *p[0];
    Character& guest = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.inventory["bread"] = 2;
    guest.deal["outing"] = {{"venue", "visit"}, {"kind", "guest"}, {"at", me.id}, {"since", w.now()},
                            {"until", w.now() + kTicksPerDay}, {"served", false}};
    for (int i = 0; i < 12 && !pendingAsk(w, me, guest.id); ++i) {
        guest.pos = {me.pos.x + 1.0, me.pos.y};
        w.step();
    }
    const Json* a = pendingAsk(w, me, guest.id);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK_EQ(a->value("kind", std::string()), std::string("favor"));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", guest.id}})).result, std::string("ok"));
    CHECK_EQ(me.has("bread"), 1);
    CHECK(traced(me, "hospitality.served"));
    // again, and the player says no
    guest.deal["outing"] = {{"venue", "visit"}, {"kind", "guest"}, {"at", me.id}, {"since", w.now()},
                            {"until", w.now() + kTicksPerDay}, {"served", false}};
    for (int i = 0; i < 12 && !pendingAsk(w, me, guest.id); ++i) {
        guest.pos = {me.pos.x + 1.0, me.pos.y};
        w.step();
    }
    CHECK(pendingAsk(w, me, guest.id) != nullptr);
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", false}, {"from", guest.id}})).result, std::string("ok"));
    for (int i = 0; i < 12 && !traced(me, "hospitality.refused"); ++i) w.step();
    CHECK(traced(me, "hospitality.refused"));
}
