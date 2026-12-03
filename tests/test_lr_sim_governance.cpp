// LR-186: the settlement's government (sim/governance) - the ladder of will by culture and
// office, offices in a living village, proposals and votes, zones - and the settlement
// window's JSON (src/client2d/settle2d).
#include <set>
#include <string>

#include "client2d/settle2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/building.hpp"
#include "sim/governance.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World& village() {
    static World w = [] {
        Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
        cfg["village_plan"] = true;   // as the game lays it out: roads, lots, houses of pieces, zones
        World v = makeTestWorld(content(), cfg, 13);
        installAi(v);
        v.run(4);
        return v;
    }();
    return w;
}

const Loc& loc() {
    static const Loc l = Loc::load(kRoot + "/content/loc");
    return l;
}

const Settlement& home(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.full() && !s.families.empty()) return s;
    return w.settlements().begin()->second;
}

// a grown member of the settlement holding `office` (kNone: none)
EntityId holder(const World& w, int office) {
    const Settlement& s = home(w);
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.status.settlement == s.id && c.body.lifeYears() >= 18 && govOffice(w, s.id, id) == office)
            return id;
    return kNone;
}

bool noKeys(const Json& j) {   // no untranslated ui2d./gov. keys left in the texts
    if (j.is_string()) {
        const std::string s = j.get<std::string>();
        return s.rfind("ui2d.", 0) != 0 && s.rfind("gov.", 0) != 0 && s.rfind("bp.", 0) != 0;
    }
    if (j.is_array() || j.is_object())
        for (const auto& x : j)
            if (!noKeys(x)) return false;
    return true;
}

} // namespace

TEST(lr_sim_governance_rules) {
    const GovRules& r = govRules(content());
    CHECK_EQ(r.actions.size(), std::size_t(12));
    CHECK_EQ(r.zoneTypes.size(), std::size_t(6));
    for (const char* id : {"hellenic", "assyrian", "egyptian", "steppe", "northern", "forest"}) CHECK(r.cultures.count(id) == 1);
    CHECK_EQ(r.defaultCulture, std::string("hellenic"));
    CHECK(r.cultures.at("egyptian").assembly.empty());   // no assembly by the Nile: only petitions
    CHECK(!r.cultures.at("hellenic").assembly.empty());
    for (const auto& [id, g] : r.cultures) {
        CHECK_EQ(g.offices.size(), std::size_t(4));
        for (const auto& o : g.offices) CHECK(loc().has("ru", o) && loc().has("en", o));
        for (const auto& k : {g.ruler, g.council, g.govType, g.about, g.water}) CHECK(loc().has("ru", k) && loc().has("en", k));
    }
    for (const auto& a : r.actions) CHECK(loc().has("ru", a.name) && loc().has("en", a.name));
}

TEST(lr_sim_governance_ladder) {
    const World& w = village();
    const Settlement& s = home(w);
    const GovRules& r = govRules(w.content());
    const GovCulture& he = govCulture(w, s, "hellenic");
    const GovCulture& eg = govCulture(w, s, "egyptian");
    const GovCulture& as = govCulture(w, s, "assyrian");
    // one's own is free for anyone
    CHECK_EQ(govLevel(w, s, he, 0, "home").k, std::string("free"));
    CHECK_EQ(govLevel(w, s, eg, 3, "plot").k, std::string("free"));
    // a member proposes to the assembly; with no assembly, to the council
    GovLevel l = govLevel(w, s, he, 0, "fields");
    CHECK_EQ(l.k, std::string("prop"));
    CHECK_EQ(l.to, std::string("assembly"));
    CHECK_EQ(govLevel(w, s, eg, 0, "fields").to, std::string("council"));
    CHECK_EQ(govLevel(w, s, he, 2, "store").to, std::string("council"));
    CHECK_EQ(govLevel(w, s, he, 2, "fields").k, std::string("order"));   // the sphere stays with higher offices
    // custom: war only from the council up; accusing before the community needs an office
    CHECK_EQ(govLevel(w, s, he, 1, "militia").k, std::string("lock"));
    CHECK_EQ(govLevel(w, s, he, 2, "militia").k, std::string("prop"));
    CHECK_EQ(govLevel(w, s, he, 0, "exile").k, std::string("lock"));
    CHECK_EQ(govLevel(w, s, as, 2, "tax").k, std::string("lock"));   // the temple's levies
    CHECK_EQ(govLevel(w, s, he, 2, "tax").k, std::string("prop"));
    // office 1 orders in its sphere at the action's price
    l = govLevel(w, s, he, 1, "fields");
    CHECK_EQ(l.k, std::string("order"));
    CHECK_EQ(l.cost, r.action("fields")->cost);
    CHECK_EQ(govLevel(w, s, as, 1, "water").k, std::string("order"));
    CHECK_EQ(govLevel(w, s, he, 1, "water").k, std::string("prop"));
    // the ruler decrees within custom; the rest goes to the assembly even for him
    CHECK_EQ(govLevel(w, s, he, 3, "store").k, std::string("decree"));
    l = govLevel(w, s, he, 3, "fields");
    CHECK_EQ(l.k, std::string("prop"));
    CHECK_EQ(l.to, std::string("assembly"));
    CHECK_EQ(govLevel(w, s, eg, 3, "fields").k, std::string("decree"));
    // the settlement's own culture finds a file (by id, else belt, else the default)
    CHECK(!govCulture(w, s).id.empty());
}

TEST(lr_sim_governance_offices_and_votes) {
    World& w = village();
    const Settlement& s = home(w);
    const auto council = govCouncil(w, s.id);
    CHECK(!council.empty());
    CHECK(int(council.size()) <= govRules(w.content()).councilSize);
    if (mandateHolder(w, s.id) != kNone) CHECK_EQ(govOffice(w, s.id, council.front()), 3);
    governanceDaily(w);   // names an office 1 when none holds it
    const EntityId one = holder(w, 1);
    CHECK(one != kNone);
    CHECK(govInfluence(w, one) > 0);
    // a member proposes; the proposal waits for the vote
    EntityId m = holder(w, 0);
    if (m == kNone) m = one;
    Command c;
    c.type = "gov_propose";
    c.args = {{"id", m}, {"action", "fields"}};
    c = w.applyNow(c);
    CHECK_EQ(c.result, std::string("ok"));
    GovState st = govState(w);
    CHECK(!st.proposals.empty());
    GovProposal p = st.proposals.back();
    CHECK_EQ(p.state, std::string("open"));
    CHECK(p.voteDay > w.day());
    // agitation spends influence and raises the chance
    const double before = govChance(w, p), inflBefore = govInfluence(w, m);
    c = Command{};
    c.type = "gov_agitate";
    c.args = {{"id", m}, {"proposal", p.id}};
    c = w.applyNow(c);
    if (inflBefore >= govRules(w.content()).vote.agitateCost) {
        CHECK_EQ(c.result, std::string("ok"));
        CHECK(govInfluence(w, m) < inflBefore);
        CHECK(govChance(w, govState(w).proposals.back()) >= before);
    }
    // a councillor votes; an outsider of the body may not
    const auto voters = govVoters(w, govState(w).proposals.back());
    CHECK(!voters.empty());
    c = Command{};
    c.type = "gov_vote";
    c.args = {{"id", voters.front().id}, {"proposal", p.id}, {"yes", true}};
    c = w.applyNow(c);
    CHECK_EQ(c.result, std::string("ok"));
    // the vote day: it is decided, and a passed one stands as an order
    st = govState(w);
    st.proposals.back().voteDay = w.day();
    saveGovState(w, st);
    governanceDaily(w);
    st = govState(w);
    const GovProposal& done = st.proposals.back();
    CHECK(done.state == "passed" || done.state == "failed");
    if (done.state == "passed") {
        bool order = false;
        for (const auto& o : st.orders) order = order || o.proposal == done.id;
        CHECK(order);
    }
    // a locked action is refused
    c = Command{};
    c.type = "gov_propose";
    c.args = {{"id", m}, {"action", "militia"}};
    c = w.applyNow(c);
    if (govOffice(w, s.id, m) < 2) CHECK_EQ(c.result, std::string("rejected:locked"));
}

TEST(lr_sim_governance_zones) {
    World& w = village();
    const Settlement& s0 = home(w);
    const auto zones = govZones(w, s0);
    CHECK(!zones.empty());
    const EntityId m = holder(w, 0) != kNone ? holder(w, 0) : holder(w, 1);
    CHECK(m != kNone);
    const Character* mc = w.character(m);
    // one's own yard: drawn at once
    const std::size_t n0 = s0.zones.size();
    Command c;
    c.type = "gov_zone";
    c.args = {{"id", m}, {"op", "new"}, {"type", "home"}, {"rect", {s0.center.x + 5, s0.center.y + 5, 4, 3}}};
    c = w.applyNow(c);
    CHECK_EQ(c.result, std::string("ok"));
    const Settlement& s = home(w);
    CHECK_EQ(s.zones.size(), n0 + 1);
    CHECK_EQ(s.zones.back().owner, std::string("family"));
    CHECK_EQ(s.zones.back().family, mc->status.family);
    // common land: a member's change becomes a proposal with the zone's draft
    int common = -1;
    for (const auto& z : govZones(w, s))
        if (!z.building && z.owner == "com" && z.type != "home") common = z.index;
    if (common >= 0 && govOffice(w, s.id, m) == 0) {
        const std::size_t np = govState(w).proposals.size();
        c = Command{};
        c.type = "gov_zone";
        c.args = {{"id", m}, {"op", "set"}, {"zone", common}, {"type", "graze"}};
        c = w.applyNow(c);
        CHECK_EQ(c.result, std::string("ok"));
        const GovState st = govState(w);
        CHECK_EQ(st.proposals.size(), np + 1);
        CHECK_EQ(st.proposals.back().zone, common);
        CHECK_EQ(st.proposals.back().zoneType, std::string("graze"));
    }
    // saved and read back
    World copy(content(), 1);
    copy.loadJson(w.toJson());
    const Settlement& sc = home(copy);
    CHECK_EQ(sc.zones.back().owner, std::string("family"));
    CHECK_EQ(sc.zones.back().govType, std::string("home"));
    CHECK_EQ(govState(copy).proposals.size(), govState(w).proposals.size());
}

TEST(lr_client2d_settle_window) {
    World& w = village();
    c2::ViewText t{&loc(), "ru"};
    const EntityId me = holder(w, 0) != kNone ? holder(w, 0) : holder(w, 1);
    std::set<std::string> rulers;
    for (const char* cu : {"hellenic", "assyrian", "egyptian", "steppe", "northern"}) {
        const Json d = c2::settleJson(w, t, me, -1, cu);
        CHECK(d.is_object());
        CHECK_EQ(d["culture"].get<std::string>(), std::string(cu));
        CHECK_EQ(d["ladder"].size(), std::size_t(4));
        CHECK_EQ(d["offices"].size(), std::size_t(4));
        CHECK(!d["zones"].empty());
        CHECK_EQ(d["ztypes"].size(), std::size_t(6));
        CHECK(!d["build"]["bps"].empty() && !d["build"]["furn"].empty());
        CHECK(noKeys(d));
        rulers.insert(d["ruler_t"].get<std::string>());
        for (int o = 0; o < 4; ++o) {   // trying the offices on
            const Json e = c2::settleJson(w, t, me, o, cu);
            CHECK_EQ(e["office"].get<int>(), o);
            CHECK(noKeys(e["ladder"]));
        }
    }
    CHECK_EQ(rulers.size(), std::size_t(5));
    const Json en = c2::settleJson(w, c2::ViewText{&loc(), "en"}, me, -1, "northern");
    CHECK(noKeys(en));
    // the build sketch reads by the room rules
    Json r = c2::settleRoomJson(w, t, {{"bp", "living"}, {"placed", {{"43", "hearth"}, {"46", "table"}, {"26", "bed"}, {"29", "bed"}}}});
    CHECK_EQ(r["type"].get<std::string>(), std::string("home"));
    CHECK(r["match"].get<bool>());
    r = c2::settleRoomJson(w, t, {{"bp", "shrine"}, {"placed", {{"41", "altar"}, {"26", "bed"}}}});
    CHECK_EQ(r["type"].get<std::string>(), std::string("chapel"));
    CHECK(!r["match"].get<bool>());   // a bed beside the altar breaks the blueprint
    r = c2::settleRoomJson(w, t, {{"bp", "store"}, {"placed", Json::object()}});
    CHECK(!r["purpose"].get<bool>());
    CHECK(noKeys(r));
}
