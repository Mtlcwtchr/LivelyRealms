// LR-325: the duties journal (sim/duties.hpp): one read-only overview of what is between
// the player's person and others: asks to answer, orders and hired work both ways, debts,
// amends, apprenticeship, help promised. Each with its term; no goals, no hints.
#include <algorithm>
#include <cstdio>

#include "client2d/duties2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/apprentice.hpp"
#include "sim/duties.hpp"
#include "sim/loc.hpp"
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
        c.ai.fsm = FsmState{};
        c.ai.goal = GoalInstance{};
        c.ai.plan = Plan{};
        c.ai.queue.clear();
        c.pos = {100.0 + 1.5 * static_cast<double>(i), 100.0};
    }
    return out;
}

const Duty* find(const std::vector<Duty>& ds, const std::string& source, const std::string& side, EntityId other) {
    for (const Duty& d : ds)
        if (d.source == source && d.side == side && d.other == other) return &d;
    return nullptr;
}

} // namespace

// Every open order, hired work and ask shows in the journal with its term.
TEST(lr_sim_duties_orders_hire_asks_with_terms) {
    World w = realWorld();
    auto p = adults(w, 3);
    CHECK_EQ(p.size(), size_t(3));
    if (p.size() < 3) return;
    Character& me = *p[0];
    Character& buyer = *p[1];
    Character& boss = *p[2];
    Character* asker = nullptr; // any other adult (households may be few in the test world)
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && id != me.id && id != buyer.id && id != boss.id &&
            c.status.family != me.status.family) {
            asker = &c;
            break;
        }
    CHECK(asker != nullptr);
    if (!asker) return;
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    CHECK(dutiesOf(w, me.id).empty()); // nothing yet: an empty journal, nothing to chase
    buyer.inventory["coin"] = 50;
    boss.inventory["coin"] = 50;
    // an NPC orders an axe from the player's person: an ask first, then an open order
    Order o;
    o.item = "axe";
    o.price = 20;
    o.due = w.now() + 2 * kTicksPerDay;
    std::string why;
    int makeId = 0;
    CHECK(placeOrder(w, buyer, me, o, why, &makeId));
    {
        const auto ds = dutiesOf(w, me.id);
        const Duty* a = find(ds, "ask", "answer", buyer.id);
        CHECK(a != nullptr);
        if (a) CHECK_EQ(a->key(), std::string("duties.ask.order"));
        CHECK(find(ds, "order", "mine", buyer.id) == nullptr); // asked of me: an ask, not yet an order
    }
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", buyer.id}})).result, std::string("ok"));
    // another hires the player's person
    Order h;
    h.kind = "work";
    h.task = "tend_fields_task";
    h.price = 12;
    h.due = w.now() + kTicksPerDay;
    int workId = 0;
    CHECK(placeOrder(w, boss, me, h, why, &workId));
    CHECK_EQ(w.applyNow(cmdOf("answer_ask", {{"id", me.id}, {"accept", true}, {"from", boss.id}})).result, std::string("ok"));
    // a third asks a favour and waits
    postAsk(w, me, *asker, "favor", {{"want", "bread"}, {"act", "give_food"}});
    const auto ds = dutiesOf(w, me.id);
    const Duty* make = find(ds, "order", "mine", buyer.id);
    const Duty* work = find(ds, "order", "mine", boss.id);
    const Duty* ask = find(ds, "ask", "answer", asker->id);
    CHECK(make && work && ask);
    if (!make || !work || !ask) return;
    CHECK_EQ(make->kind, std::string("make"));
    CHECK_EQ(make->item, std::string("axe"));
    CHECK_EQ(make->ref.get<int>(), makeId);
    CHECK_EQ(make->due, o.due);
    CHECK_EQ(make->coins, 20 - 6); // the advance was paid
    CHECK_EQ(make->key(), std::string("duties.order.make.mine"));
    CHECK_EQ(work->kind, std::string("work"));
    CHECK_EQ(work->task, std::string("tend_fields_task"));
    CHECK_EQ(work->due, h.due);
    CHECK_EQ(ask->kind, std::string("favor"));
    CHECK_EQ(ask->item, std::string("bread"));
    CHECK(ask->due > w.now());
    // the nearest term first
    for (size_t i = 1; i < ds.size(); ++i)
        if (ds[i].due > 0) CHECK(ds[i - 1].due > 0 && ds[i - 1].due <= ds[i].due);
    // the client sees the same order from its side
    const Duty* theirs = find(dutiesOf(w, buyer.id), "order", "theirs", me.id);
    CHECK(theirs != nullptr);
    // the API: days left for each term
    const Json j = dutiesJson(w, me.id);
    CHECK_EQ(j["duties"].size(), ds.size());
    for (const Json& d : j["duties"])
        if (d.value("due", Tick{0}) > 0) CHECK(d.contains("days_left"));
    // delivered: the order leaves the journal
    me.inventory["axe"] = 1;
    buyer.pos = me.pos;
    CHECK_EQ(w.applyNow(cmdOf("order_deliver", {{"id", me.id}, {"order", makeId}})).result, std::string("ok"));
    CHECK(find(dutiesOf(w, me.id), "order", "mine", buyer.id) == nullptr);
}

// Debts both ways, apprenticeship, promised help.
TEST(lr_sim_duties_debts_bonds_help) {
    World w = realWorld();
    auto p = adults(w, 3);
    CHECK_EQ(p.size(), size_t(3));
    if (p.size() < 3) return;
    Character& me = *p[0];
    Character& lender = *p[1];
    Character& pupil = *p[2];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.relations[lender.id].debt = 6.2;   // I owe the lender
    pupil.relations[me.id].debt = 3.0;    // the pupil owes me
    me.relations[pupil.id].debt = 0.2;    // less than a coin: not shown
    me.knowledge.insert({"knapping", "fiber_working", "toolmaking"});
    me.skills["toolmaking"] = 0.7;
    pupil.knowledge.erase("toolmaking");
    pupil.skills.erase("toolmaking");
    CHECK(startApprenticeship(w, me, pupil));
    me.ai.queue.push_back(QueuedTask{"tend_fields_task", lender.id, 0.75, w.now(), kTicksPerDay, "asked_help", "player"});
    const auto ds = dutiesOf(w, me.id);
    const Duty* owe = find(ds, "debt", "mine", lender.id);
    CHECK(owe != nullptr);
    if (owe) CHECK_EQ(owe->coins, 6);
    const Duty* owed = find(ds, "debt", "theirs", pupil.id);
    CHECK(owed != nullptr);
    if (owed) CHECK_EQ(owed->coins, 3);
    CHECK(find(ds, "debt", "mine", pupil.id) == nullptr);
    const Duty* bond = find(ds, "apprentice", "bond", pupil.id);
    CHECK(bond != nullptr);
    if (bond) {
        CHECK_EQ(bond->kind, std::string("master"));
        CHECK(bond->due > w.now());
    }
    const Duty* help = find(ds, "help", "mine", lender.id);
    CHECK(help != nullptr);
    if (help) CHECK_EQ(help->due, w.now() + kTicksPerDay);
    const Duty* pb = find(dutiesOf(w, pupil.id), "apprentice", "bond", me.id);
    CHECK(pb != nullptr);
    if (pb) CHECK_EQ(pb->kind, std::string("pupil"));
}

// A later module adds a source or takes a built-in one's place (the common contract).
TEST(lr_sim_duties_sources_replaceable) {
    World w = realWorld();
    auto p = adults(w, 1);
    if (p.empty()) return;
    const EntityId me = p[0]->id;
    addDutySource("test_contract", [](const World&, EntityId who, std::vector<Duty>& out) {
        Duty d;
        d.source = "contract";
        d.kind = "x";
        d.side = "mine";
        d.other = who;
        out.push_back(d);
    });
    CHECK_EQ(dutiesOf(w, me).size(), size_t(1));
    addDutySource("test_contract", nullptr);
    CHECK(dutiesOf(w, me).empty());
    const auto names = dutySourceNames();
    for (const char* n : {"ask", "order", "debt", "amends", "apprentice", "help", "quest"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
}

// Texts by loc keys in both languages; the client fills each line, nothing left raw.
TEST(lr_sim_duties_loc_and_texts) {
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    for (const auto& k : dutiesLocKeys()) {
        if (!loc.has("ru", k)) std::printf("missing ru %s\n", k.c_str());
        CHECK(loc.has("ru", k));
        CHECK(loc.has("en", k));
    }
    World w = realWorld();
    auto p = adults(w, 2);
    if (p.size() < 2) return;
    Character& me = *p[0];
    Character& npc = *p[1];
    CHECK_EQ(w.applyNow(cmdOf("take_control", {{"id", me.id}})).result, std::string("ok"));
    me.relations[npc.id].debt = 4.0;
    npc.relations[me.id].debt = 2.0;
    postAsk(w, me, npc, "favor", {{"want", "bread"}, {"act", "give_food"}});
    for (const char* lang : {"ru", "en"}) {
        lr::client2d::ViewText t;
        t.loc = &loc;
        t.lang = lang;
        const Json j = lr::client2d::dutiesJson(w, t, me.id);
        CHECK_EQ(j["duties"].size(), size_t(3));
        for (const Json& d : j["duties"]) {
            const std::string s = d.value("text", std::string());
            CHECK(!s.empty());
            CHECK(s.find('{') == std::string::npos && s.find('[') == std::string::npos);
            CHECK(!d.value("term", std::string()).empty());
        }
        CHECK(!j.value("title", std::string()).empty());
    }
}

// The window opens from the rail by its own key (no other rail entry takes it), named by a loc key.
TEST(lr_sim_duties_rail_entry) {
    const Json hud = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/ui/hud_v2.json");
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    int found = 0;
    std::vector<std::string> keys;
    for (const Json& r : hud["rail"]) {
        keys.push_back(r.value("key", std::string()));
        if (r.value("screen", std::string()) == "duties") {
            ++found;
            CHECK(loc.has("ru", r.value("name", std::string())));
        }
    }
    CHECK_EQ(found, 1);
    std::sort(keys.begin(), keys.end());
    CHECK(std::adjacent_find(keys.begin(), keys.end()) == keys.end());
}

// The "Dynasty" box: the living house's entries, each with whose it is; a debt between two
// of the house once, from the side that owes. The log: the chronicle lines naming them.
TEST(lr_sim_duties_dynasty_and_log) {
    World w = realWorld();
    Character* a = nullptr;
    Character* b = nullptr;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.status.dynasty == kNone) continue;
        if (!a) a = &c;
        else if (c.status.dynasty == a->status.dynasty) {
            b = &c;
            break;
        }
    }
    CHECK(a && b);
    if (!a || !b) return;
    Character* stranger = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.status.dynasty != a->status.dynasty) {
            stranger = &c;
            break;
        }
    CHECK(stranger != nullptr);
    if (!stranger) return;
    for (Character* c : {a, b}) {
        c->relations.clear();
        c->ai.queue.clear();
        c->deal = Json::object();
    }
    stranger->relations.clear();
    a->relations[b->id].debt = 5.0;        // a owes b, inside the house
    b->relations[stranger->id].debt = 3.0; // b owes a stranger
    auto count = [](const std::vector<Duty>& ds, const std::string& src) {
        return std::count_if(ds.begin(), ds.end(), [&](const Duty& d) { return d.source == src; });
    };
    const auto own = dutiesOf(w, a->id);
    CHECK_EQ(count(own, "debt"), 1);
    const auto house = dutiesOf(w, a->id, true);
    CHECK_EQ(count(house, "debt"), 2);   // a->b once (not b's "theirs" again), b->stranger
    bool seenB = false;
    for (const Duty& d : house)
        if (d.source == "debt" && d.other == stranger->id) {
            CHECK_EQ(d.whose, b->id);
            CHECK_EQ(d.side, std::string("mine"));
            seenB = true;
        }
    CHECK(seenB);
    // the log: a chronicle line naming b shows with the box only
    w.chronicle("test", {b->id}, "chronicle.apprentice.left", {{"a", a->id}, {"b", b->id}});
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    lr::client2d::ViewText t;
    t.loc = &loc;
    auto hasLine = [&](const Json& j) {
        for (const Json& e : j["log"])
            if (e.value("whose", kNone) == b->id && !e.value("text", std::string()).empty()) return true;
        return false;
    };
    const Json dj = lr::client2d::dutiesJson(w, t, a->id, true);
    CHECK(hasLine(dj));
    CHECK(dj.value("dynasty", false));
    for (const Json& e : dj["duties"]) CHECK(!e.value("whose_name", std::string()).empty());
}

// What a god promised in answer to a prayer is an entry until its day.
TEST(lr_sim_duties_gods_promise) {
    World w = realWorld();
    auto p = adults(w, 1);
    if (p.empty()) return;
    Json& s = w.moduleState("pantheon");
    if (!s.is_object()) s = Json::object();
    if (!s.contains("pending")) s["pending"] = Json::array();
    s["pending"].push_back({{"who", p[0]->id}, {"lik", "zeus"}, {"aim", "rain"}, {"day", w.day()}, {"due", w.day() + 3}});
    const auto ds = dutiesOf(w, p[0]->id);
    const auto it = std::find_if(ds.begin(), ds.end(), [](const Duty& d) { return d.source == "vow"; });
    CHECK(it != ds.end());
    if (it == ds.end()) return;
    CHECK_EQ(it->key(), std::string("duties.vow.god.theirs"));
    CHECK_EQ(it->due, static_cast<Tick>(w.day() + 3) * kTicksPerDay);
    const Loc loc = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    lr::client2d::ViewText t;
    t.loc = &loc;
    const Json j = lr::client2d::dutiesJson(w, t, p[0]->id);
    bool ok = false;
    for (const Json& e : j["duties"])
        if (e.value("source", std::string()) == "vow") ok = e.value("text", std::string()).find("{") == std::string::npos;
    CHECK(ok);
}
