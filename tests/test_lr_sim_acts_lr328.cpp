// LR-328: no dummy acts - every act of the catalogue does something (validate), and the acts
// that were only a memory now reach the real mechanics: vote (gov:back), seize_power
// (gov:seize), declare_war (realm:declare_war), raid (loot), migrate (leave:settlement).
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/building.hpp"
#include "sim/governance.hpp"
#include "sim/realm.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& content() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World village(std::uint64_t seed = 13) {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    cfg["village_plan"] = true;
    World v = makeTestWorld(content(), cfg, seed);
    installAi(v);
    v.run(4);
    return v;
}

const Settlement& home(const World& w) {
    for (const auto& [id, s] : w.settlements())
        if (s.full() && !s.families.empty()) return s;
    return w.settlements().begin()->second;
}

// a grown member of the home settlement, not `but`
Character* adult(World& w, EntityId but, EntityId family = kNone) {
    const EntityId sid = home(w).id;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.status.settlement == sid && c.body.lifeYears() >= 18 && id != but &&
            (family == kNone || c.status.family != family))
            return &c;
    return nullptr;
}

const InteractionDef& act(const char* id) {
    const InteractionDef* d = content().interaction(id);
    CHECK(d != nullptr);
    return *d;
}

} // namespace

TEST(lr_sim_acts_no_dummies) {
    const ValidationReport r = validate(content());
    for (const auto& e : r.errors) CHECK(e.find("does nothing") == std::string::npos);
    for (const char* gone : {"pay_tax", "claim_object", "call_council", "propose_law", "use_artifact"})
        CHECK(content().interaction(gone) == nullptr);
    CHECK_EQ(act("trade_buy").handler, std::string("trade"));
    CHECK_EQ(act("judge_case").handler, std::string("justice"));
}

TEST(lr_sim_acts_vote_backs_proposal) {
    World w = village();
    const Settlement& s = home(w);
    const auto council = govCouncil(w, s.id);
    CHECK(council.size() >= 2);
    if (council.size() < 2) return;
    Character* by = w.character(council[1]);
    Command c;
    c.type = "gov_propose";
    c.args = {{"id", by->id}, {"action", "fields"}};
    CHECK_EQ(w.applyNow(c).result, std::string("ok"));
    GovProposal p = govState(w).proposals.back();
    EntityId voterId = kNone;
    for (const auto& v : govVoters(w, p))
        if (v.id != by->id) voterId = v.id;
    CHECK(voterId != kNone);
    Character* voter = w.character(voterId);
    applyEffects(w, *voter, act("vote"), nullptr, by);
    p = govState(w).proposals.back();
    CHECK(p.votes.count(voterId) == 1 && p.votes.at(voterId) == 1);
    // no open proposal of the target: nothing changes
    std::string why;
    CHECK(!govBack(w, *by, *voter, &why));
    CHECK_EQ(why, std::string("no_proposal"));
}

TEST(lr_sim_acts_seize_power) {
    World w = village();
    const EntityId sid = home(w).id;
    Character* chief = w.character(mandateHolder(w, sid));
    CHECK(chief != nullptr);
    if (!chief) return;
    Character* doer = adult(w, chief->id);
    CHECK(doer != nullptr);
    // the council's lean moves the chance
    const auto council = govCouncil(w, sid);
    const double before = govCoupChance(w, *doer, *chief);
    for (EntityId id : council)
        if (Character* m = w.character(id); m && id != doer->id && id != chief->id) {
            m->relations[doer->id].affinity = 1.0;
            m->relations[chief->id].affinity = -1.0;
        }
    const double after = govCoupChance(w, *doer, *chief);
    if (council.size() > 2) CHECK(after > before);
    CHECK(after <= govRules(content()).coup.max / 100.0 + 1e-9);
    // not the chief: refused
    std::string why;
    CHECK(!govSeize(w, *chief, *doer, &why));
    CHECK_EQ(why, std::string("not_chief"));
    // the act: the roll is the world's; tried on until it takes, the mandate and rights pass
    const std::string right = content().config.rights.front();
    bool took = false;
    for (int i = 0; i < 60 && !took; ++i) {
        applyEffects(w, *doer, act("seize_power"), nullptr, chief);
        took = home(w).chief == doer->id;
        w.run(1);
    }
    CHECK(took);
    CHECK(doer->status.rights.count(right) == 1);
    CHECK(chief->status.rights.count(right) == 0);
}

TEST(lr_sim_acts_raid_and_migrate) {
    World w = village();
    Character* doer = adult(w, kNone);
    CHECK(doer != nullptr);
    WorldObject* store = nullptr;
    for (auto& [id, o] : w.objects())
        if (o.type == "storage" && o.ownerFamily != kNone && o.ownerFamily != doer->status.family) store = &o;
    CHECK(store != nullptr);
    if (!store) return;
    store->stock["grain"] += 20;
    int before = 0, carried = 0;
    for (const auto& [k, n] : store->stock)
        if (content().items.count(k)) before += n;
    for (const auto& [k, n] : doer->inventory) carried += n;
    applyEffects(w, *doer, act("raid"), store, nullptr);
    int after = 0, carriedAfter = 0;
    for (const auto& [k, n] : store->stock)
        if (content().items.count(k)) after += n;
    for (const auto& [k, n] : doer->inventory) carriedAfter += n;
    CHECK_EQ(before - after, 6);
    CHECK_EQ(carriedAfter - carried, 6);
    // migrate: of their own will away from the village, the household stays
    const EntityId fam = doer->status.family;
    applyEffects(w, *doer, act("migrate"), nullptr, nullptr);
    CHECK(doer->status.settlement == kNone);
    CHECK(doer->status.family == fam);
}

TEST(lr_sim_acts_declare_war) {
    const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(content(), cfg, 7);
    installRealm(w);
    for (int i = 0; i < kTicksPerDay; ++i) w.run(1);
    realmDaily(w);
    Settlement* local = realmLocal(w);
    CHECK(local != nullptr);
    if (!local) return;
    Character* chief = w.person(local->chief);
    Settlement* other = nullptr;
    for (auto& [id, p] : w.settlements())
        if (!p.full() && p.size == "village" && !p.tagged("outlaw") && !p.tagged("cult") && w.person(p.chief)) other = &p;
    CHECK(chief != nullptr && other != nullptr);
    if (!chief || !other) return;
    Character* them = w.person(other->chief);
    // one without the mandate may not
    std::string why;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && id != chief->id && c.status.settlement == local->id) {
            CHECK(!realmDeclareWar(w, c, *them, &why));
            CHECK_EQ(why, std::string("no_mandate"));
            break;
        }
    // the chief's act opens the war on the target's polity
    applyEffects(w, *chief, act("declare_war"), nullptr, them);
    bool war = false;
    for (const auto& wr : loadRealm(w).wars) war |= !wr.over && (wr.attacker == local->id || wr.defender == local->id) &&
                                                     (wr.attacker == other->id || wr.defender == other->id);
    CHECK(war);
}
