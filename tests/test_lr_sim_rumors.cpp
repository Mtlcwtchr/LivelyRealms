// Rumours as objects (LR-262): the chronicle of retellings by short id (no text), heat that
// warms with talk and cools by days, the counted spread beyond the map (reach by settlement,
// crossing by distance, certainty by hops), word given to people who come onto the map,
// refutation that makes it die out, saves, determinism.

#include <algorithm>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/consequences.hpp"
#include "sim/rumors.hpp"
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

std::vector<Character*> adults(World& w) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") out.push_back(&c);
    return out;
}

WorldObject* storeOf(World& w, EntityId notFamily) {
    for (auto& [id, o] : w.objects())
        if (o.type == "storage" && o.ownerFamily != kNone && o.ownerFamily != notFamily) return &o;
    return nullptr;
}

struct Scene {
    EntityId fact = kNone;
    Character* doer = nullptr;
    Character* teller = nullptr;
};

// A theft seen by one villager.
Scene theft(World& w) {
    Scene s;
    auto people = adults(w);
    if (people.size() < 8) return s;
    s.doer = people[0];
    s.teller = people[1];
    WorldObject* store = storeOf(w, s.doer->status.family);
    if (!store) return s;
    Fact f;
    f.pred = "theft";
    f.roles = {{"doer", s.doer->id}, {"object", store->id}, {"victim_family", store->ownerFamily}};
    f.witnesses = {s.teller->id};
    s.fact = w.addFact(f).id;
    MemoryEntry m;
    m.type = "saw_crime";
    m.who = {s.doer->id};
    m.object = store->id;
    m.fact = s.fact;
    m.source = "seen";
    m.confidence = 1.0;
    m.valence = -0.4;
    w.remember(*s.teller, m);
    return s;
}

// The map's settlement (made when the test world has none) and two counted ones east of it.
struct Region {
    EntityId local = kNone, near = kNone, far = kNone;
};

Region region(World& w) {
    Region r;
    for (auto& [id, s] : w.settlements())
        if (s.mode != "stat") {
            r.local = id;
            break;
        }
    if (r.local == kNone) {
        Settlement s;
        s.id = w.newId();
        s.mode = "full";
        r.local = s.id;
        w.settlements()[s.id] = s;
    }
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.status.settlement == kNone) c.status.settlement = r.local;
    auto add = [&](double km) {
        Settlement s;
        s.id = w.newId();
        s.mode = "stat";
        s.km = {km, 0.0};
        s.pop = 80;
        w.settlements()[s.id] = s;
        return s.id;
    };
    r.near = add(6.0);
    r.far = add(60.0);
    return r;
}

const Rumor* rumorOf(const World& w, EntityId fact) {
    static RumorBook b;
    b = loadRumors(w);
    return b.byFact(fact);
}

int memoriesOf(const World& w, EntityId fact) {
    int n = 0;
    for (const auto& [id, c] : w.characters())
        for (const auto& m : c.memory) n += m.fact == fact;
    return n;
}

} // namespace

TEST(lr_rumors_retellings_logged_without_text) {
    World w = realWorld();
    Scene s = theft(w);
    CHECK(s.fact != kNone);
    if (s.fact == kNone) return;
    const ConsequenceRules& R = consequenceRules(w.content());
    auto people = adults(w);
    int told = 0;
    for (size_t i = 2; i < people.size(); ++i) {
        passRumor(w, *s.teller, *people[i], R);
        ++told;
    }
    const RumorBook b = loadRumors(w);
    const Rumor* r = b.byFact(s.fact);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK_EQ(r->pred, std::string("theft"));
    CHECK(r->retellings >= 3);
    CHECK(r->retellings <= told);
    CHECK(r->heat > rumorRules(w.content()).heatOf("theft")); // talk warms it
    CHECK(!r->carriers.empty() && r->carriers.front() == s.teller->id);
    int logged = 0;
    for (const auto& t : b.log) {
        if (t.rumor != r->id) continue;
        ++logged;
        CHECK_EQ(t.kind, 't');
        CHECK_EQ(t.from, s.teller->id);
        CHECK(!t.voiced);                     // nothing said aloud yet
        CHECK(t.conf > 0.0 && t.conf < 1.0);
        CHECK(t.prop.is_null() || t.prop.is_object()); // a meaning, never a string
        CHECK(t.id > 0);
    }
    CHECK_EQ(logged, r->retellings);
    // the first time it is said aloud to a listener, that retelling is voiced; once
    const EntityId listener = b.log.back().to;
    CHECK(rumorVoiced(w, s.fact, listener));
    CHECK(!rumorVoiced(w, s.fact, listener));
    CHECK_EQ(rumorBookReport(w)["voiced"].get<int>(), 1);
}

TEST(lr_rumors_cool_and_fade) {
    World w = realWorld();
    Scene s = theft(w);
    if (s.fact == kNone) return;
    passRumor(w, *s.teller, *adults(w)[3], consequenceRules(w.content()));
    const double h0 = rumorOf(w, s.fact)->heat;
    rumorsDaily(w);
    const double h1 = rumorOf(w, s.fact)->heat;
    CHECK(h1 < h0);
    // a week's half-life: one day takes about a tenth
    CHECK(h1 > h0 * 0.85 && h1 < h0 * 0.95);
    // long quiet and cold: it fades, and once the log forgets it, it leaves the book
    RumorBook b = loadRumors(w);
    b.byFact(s.fact)->lastTold = -100 * kTicksPerDay;
    b.byFact(s.fact)->heat = 0.01;
    b.log.clear();
    saveRumors(w, b);
    rumorsDaily(w);
    CHECK(rumorOf(w, s.fact) == nullptr);
}

TEST(lr_rumors_counted_spread_beyond_the_map) {
    World w = realWorld();
    Scene s = theft(w);
    if (s.fact == kNone) return;
    const Region g = region(w);
    // most of the village hears it
    auto people = adults(w);
    for (size_t i = 2; i < people.size(); ++i) passRumor(w, *s.teller, *people[i], consequenceRules(w.content()));
    // the map's reach is measured from what people hold
    rumorsDaily(w);
    const Rumor* r = rumorOf(w, s.fact);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->reach.count(g.local) == 1);
    if (!r->reach.count(g.local)) return;
    CHECK(r->reach.at(g.local).reach > 0.3);
    // the near settlement hears of it, the far one hardly; certainty falls by hops
    for (int d = 0; d < 6; ++d) rumorsDaily(w);
    r = rumorOf(w, s.fact);
    CHECK(r->reach.count(g.near) == 1);
    if (!r->reach.count(g.near)) return;
    const RumorReach& nr = r->reach.at(g.near);
    CHECK(nr.reach > 0.05);
    CHECK(nr.hops >= r->reach.at(g.local).hops + 1);
    CHECK(nr.conf < r->reach.at(g.local).conf);
    const double farReach = r->reach.count(g.far) ? r->reach.at(g.far).reach : 0.0;
    CHECK(farReach < nr.reach);
    int crossed = 0;
    for (const auto& t : loadRumors(w).log) crossed += t.kind == 's' && t.to == g.near;
    CHECK_EQ(crossed, 1);
    // nobody beyond the map got a memory: it is only counted there
    for (const auto& [id, c] : w.offstage())
        for (const auto& m : c.memory) CHECK(m.fact != s.fact);

    // people of the near settlement who come onto the map get the word (as a memory, no text)
    int got = 0, rolled = 0;
    std::vector<Character*> fresh;
    for (Character* c : adults(w))
        if (c != s.doer && c != s.teller) {
            bool knows = false;
            for (const auto& m : c->memory) knows |= m.fact == s.fact;
            if (!knows) fresh.push_back(c);
        }
    // a high share, so most of them have heard
    RumorBook b = loadRumors(w);
    b.byFact(s.fact)->reach[g.near].reach = 0.95;
    saveRumors(w, b);
    for (Character* c : fresh) c->status.settlement = g.near;
    // with nobody fresh on the map, borrow the ones who know and make them forget
    if (fresh.empty())
        for (Character* c : adults(w))
            if (c != s.doer && c != s.teller && fresh.size() < 4) {
                c->memory.erase(std::remove_if(c->memory.begin(), c->memory.end(),
                                               [&](const MemoryEntry& m) { return m.fact == s.fact; }),
                                c->memory.end());
                c->status.settlement = g.near;
                fresh.push_back(c);
            }
    rumorsDaily(w);
    for (Character* c : fresh) {
        ++rolled;
        for (const auto& m : c->memory)
            if (m.fact == s.fact) {
                ++got;
                CHECK_EQ(m.source, std::string("rumor"));
                CHECK_EQ(m.type, std::string("rumor_crime"));
                CHECK(m.confidence < 1.0);
            }
    }
    CHECK(rolled > 0);
    CHECK(got >= 1);
    int materialized = 0;
    for (const auto& t : loadRumors(w).log) materialized += t.kind == 'm';
    CHECK_EQ(materialized, got);
    // each is rolled once: another day gives nobody a second memory
    const int before = memoriesOf(w, s.fact);
    rumorsDaily(w);
    CHECK_EQ(memoriesOf(w, s.fact), before);
}

TEST(lr_rumors_refuted_dies_out) {
    World w = realWorld();
    Scene s = theft(w);
    if (s.fact == kNone) return;
    const Region g = region(w);
    RumorBook b;
    const EntityId id = rumorOfFact(w, s.fact, s.teller->id);
    CHECK(id != kNone);
    b = loadRumors(w);
    RumorReach x;
    x.reach = 0.6;
    x.conf = 0.6;
    x.hops = 2;
    b.byFact(s.fact)->reach[g.near] = x;
    saveRumors(w, b);
    rumorRefuted(w, s.fact);
    for (int d = 0; d < 5; ++d) rumorsDaily(w);
    const Rumor* r = rumorOf(w, s.fact);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->refuted >= 0);
    CHECK(r->reach.at(g.near).reach < 0.1);
    CHECK(r->reach.at(g.near).clear > 0.2); // the refutation spreads slower than the rumour did
    // refuted word does not cross on
    CHECK(r->reach.count(g.far) == 0 || r->reach.at(g.far).reach == 0.0);
}

TEST(lr_rumors_event_fact_is_a_rumour_too) {
    // not only misdeeds: an observation of the world (here a flood) is a fact like any other
    World w = realWorld();
    const Region g = region(w);
    Fact f;
    f.pred = "flood";
    f.tags = {"weather"};
    const EntityId fact = w.addFact(f).id;
    auto people = adults(w);
    const EntityId id = rumorOfFact(w, fact, people[0]->id);
    CHECK(id != kNone);
    recordRetelling(w, fact, people[0]->id, people[1]->id, 0.7, 1);
    RumorBook b = loadRumors(w);
    CHECK(b.byFact(fact) != nullptr);
    CHECK_EQ(b.byFact(fact)->heat > 0.0, true);
    RumorReach x;
    x.reach = 0.99;
    x.conf = 0.7;
    x.hops = 1;
    b.byFact(fact)->reach[g.near] = x;
    saveRumors(w, b);
    people[2]->status.settlement = g.near;
    people[3]->status.settlement = g.near;
    rumorsDaily(w);
    int got = 0;
    for (int i : {2, 3})
        for (const auto& m : people[i]->memory)
            if (m.fact == fact) {
                ++got;
                CHECK_EQ(m.type, std::string("heard_rumor"));
            }
    CHECK(got >= 1);
}

TEST(lr_rumors_saved_and_deterministic) {
    auto run = [](World& w) {
        Scene s = theft(w);
        region(w);
        if (s.fact == kNone) return s.fact;
        auto people = adults(w);
        for (size_t i = 2; i < people.size(); ++i) passRumor(w, *s.teller, *people[i], consequenceRules(w.content()));
        for (int d = 0; d < 4; ++d) rumorsDaily(w);
        return s.fact;
    };
    World a = realWorld(7), b = realWorld(7);
    const EntityId fa = run(a);
    run(b);
    CHECK(fa != kNone);
    CHECK_EQ(rumorBookReport(a).dump(), rumorBookReport(b).dump());
    CHECK_EQ(a.moduleState("rumors").dump(), b.moduleState("rumors").dump());
    // the book survives a save: to_json/from_json round trip
    const RumorBook x = loadRumors(a);
    Json j = x;
    RumorBook y;
    from_json(j, y);
    CHECK_EQ(Json(y).dump(), j.dump());
    CHECK_EQ(y.log.size(), x.log.size());
}

TEST(lr_rumors_cause_ref) {
    World w = realWorld();
    Scene s = theft(w);
    if (s.fact == kNone) return;
    rumorOfFact(w, s.fact, s.teller->id);
    const Ref c = rumorRef(s.fact);
    CHECK_EQ(c.kind, std::string("prop"));
    const RumorBook b = loadRumors(w);
    const Rumor* r = rumorOfCause(b, c);
    CHECK(r != nullptr && r->fact == s.fact);
}
