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

