// LR-337: taming and training beasts (sim/taming.hpp) and messengers (sim/messengers.hpp):
// a wolf pup caught and fed grows tame and becomes a dog of the house; a dog learns
// commands by lessons and works only at what it knows; a guard dog barks at a stranger at
// night; a neglected beast runs off; a hawk is taken from its land, not from a group. A
// letter or a spoken word goes to its addressee as a retelling of a fact (a rumour object),
// takes days by the carrier's speed, may be intercepted and read on the way; kin elsewhere
// are sent the news of a death.
#include <algorithm>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/loc.hpp"
#include "sim/messengers.hpp"
#include "sim/rumors.hpp"
#include "sim/taming.hpp"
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

void quiet(Character& c) {
    c.ai.queue.clear();
    c.ai.goal = GoalInstance{};
    c.ai.plan = Plan{};
    c.ai.fsm = FsmState{};
}

Character* adultOf(World& w, EntityId notFamily = kNone, EntityId notId = kNone) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && id != notId &&
            (notFamily == kNone || c.status.family != notFamily))
            return &c;
    return nullptr;
}

Character& addBeast(World& w, const std::string& species, int group, Vec2 at, EntityId family = kNone) {
    Character a;
    a.species = species;
    a.name = species;
    a.group = group;
    a.pos = at;
    a.den = at;
    a.needs["hunger"] = 0.8;
    a.body.ageDays = 2 * kDaysPerYear;
    a.status.family = family;
    return w.addCharacter(std::move(a));
}

int memCount(const Character& c, const std::string& type) {
    return static_cast<int>(std::count_if(c.memory.begin(), c.memory.end(), [&](const MemoryEntry& m) { return m.type == type; }));
}

} // namespace

TEST(lr_sim_taming_content_valid) {
    const Content& c = realContent();
    for (const auto& e : checkTaming(c)) std::fprintf(stderr, "  %s\n", e.c_str());
    for (const auto& e : checkMessages(c)) std::fprintf(stderr, "  %s\n", e.c_str());
    CHECK(checkTaming(c).empty());
    CHECK(checkMessages(c).empty());
    const TamingRules& r = tamingRules(c);
    CHECK(r.on);
    CHECK(r.beast("wolf") && r.beast("wolf")->into == "dog");
    CHECK(c.speciesOf("dog") && c.speciesOf("dog")->domestic);
    CHECK(c.speciesOf("hunting_hawk") && c.speciesOf("hunting_hawk")->perFamilyHi == 0); // never spawned at the start
    CHECK(messageRules(c).on);
    const auto keys = tamingLocKeys(c);
    CHECK(std::find(keys.begin(), keys.end(), "taming.command.guard") != keys.end());
}

TEST(lr_sim_taming_wolf_pup_caught_and_fed_becomes_dog) {
    World w = realWorld();
    Character* p = adultOf(w);
    CHECK(p);
    quiet(*p);
    p->skills["husbandry"] = 0.9;
    p->inventory["meat"] = 60;
    Character& pack = addBeast(w, "wolf", 4, {p->pos.x + 3.0, p->pos.y});
    const EntityId packId = pack.id;
    CHECK(catchChance(w, *p, "wolf") > 0.0);
    // the young of a pack, not of a lone wolf or a household's beast
    EntityId pup = kNone;
    for (int i = 0; i < 60 && pup == kNone; ++i) {
        Character* pk = w.character(packId);
        pk->pos = {p->pos.x + 3.0, p->pos.y};
        if (beastCatch(w, *p, pk, "wolf", &pup) != "") pup = kNone;
        w.step();
    }
    CHECK(pup != kNone);
    CHECK_EQ(w.character(packId)->group, 3);
    const BeastBond* b0 = bondOf(w, pup);
    CHECK(b0 && b0->master == p->id && !b0->tamed);
    // fed by hand, a few times a day, it grows tame and becomes a dog of the house
    bool tame = false;
    for (int day = 0; day < 10 && !tame; ++day) {
        for (int k = 0; k < 3; ++k) {
            Character* a = w.character(pup);
            a->pos = {p->pos.x + 1.0, p->pos.y};
            a->moodlets.clear();
            beastFeed(w, *p, *a);
        }
        CHECK_EQ(beastFeed(w, *p, *w.character(pup)), std::string("sated")); // feeds_per_day
        tame = bondOf(w, pup)->tamed;
        if (!tame) w.run(kTicksPerDay);
        quiet(*p);
    }
    CHECK(tame);
    const Character* dog = w.character(pup);
    CHECK_EQ(dog->species, std::string("dog"));
    CHECK_EQ(dog->status.family, p->status.family);
    CHECK(memCount(*p, "tamed_beast") == 1);
}

TEST(lr_sim_taming_dog_learns_by_lessons_and_works_by_command) {
    World w = realWorld();
    Character* p = adultOf(w);
    CHECK(p);
    quiet(*p);
    p->skills["husbandry"] = 0.5;
    p->inventory["meat"] = 10;
    Character& dog = addBeast(w, "dog", 1, {p->pos.x + 1.0, p->pos.y}, p->status.family);
    const EntityId id = dog.id;
    // a beast of another household is not ours to train
    Character* other = adultOf(w, p->status.family);
    CHECK(other);
    CHECK_EQ(beastFeed(w, *other, dog), std::string("not_yours"));
    CHECK_EQ(beastFeed(w, *p, dog), std::string(""));
    const BeastBond* b = bondOf(w, id);
    CHECK(b && b->tamed && b->trust >= tamingRules(realContent()).domesticTrust); // a dog is born tame
    CHECK_EQ(beastOrder(w, *p, dog, "guard"), std::string("not_trained"));
    CHECK_EQ(beastTrain(w, *p, dog, "carry_message"), std::string("cannot_learn")); // not a dog's
    // guard: 4 lessons at 1.2 x (0.5 + 0.5) / 4 = 0.3 a lesson, two a day
    int days = 0;
    while (!knowsCommand(w, id, "guard") && days < 6) {
        Character* d = w.character(id);
        d->pos = {p->pos.x + 1.0, p->pos.y};
        const std::string r1 = beastTrain(w, *p, *d, "guard");
        const std::string r2 = beastTrain(w, *p, *d, "guard");
        if (!knowsCommand(w, id, "guard")) CHECK_EQ(beastTrain(w, *p, *d, "guard"), std::string("tired"));
        (void)r1, (void)r2;
        w.run(kTicksPerDay);
        quiet(*p);
        ++days;
    }
    CHECK(knowsCommand(w, id, "guard"));
    CHECK(days >= 2);
    CHECK_EQ(beastOrder(w, *p, *w.character(id), "guard"), std::string(""));
    CHECK_EQ(bondOf(w, id)->work, std::string("guard"));
    CHECK(bondOf(w, id)->target != kNone); // the household's store
}

TEST(lr_sim_taming_guard_dog_barks_at_stranger_at_night) {
    World w = realWorld();
    Character* p = adultOf(w);
    CHECK(p);
    const Family* fam = w.familyOf(*p);
    CHECK(fam);
    const Vec2 home = w.object(fam->storage)->pos;
    Character& dog = addBeast(w, "dog", 1, home, p->status.family);
    const EntityId id = dog.id;
    p->pos = home;
    CHECK_EQ(beastFeed(w, *p, dog), std::string("no_food")); // no meat yet: a bond needs food
    p->inventory["meat"] = 4;
    CHECK_EQ(beastFeed(w, *p, dog), std::string(""));
    // teach it (lessons over days)
    for (int day = 0; day < 4 && !knowsCommand(w, id, "guard"); ++day) {
        p->skills["husbandry"] = 1.0;
        Character* d = w.character(id);
        p->pos = d->pos;
        beastTrain(w, *p, *d, "guard");
        beastTrain(w, *p, *d, "guard");
        if (!knowsCommand(w, id, "guard")) w.run(kTicksPerDay);
    }
    CHECK(knowsCommand(w, id, "guard"));
    CHECK_EQ(beastOrder(w, *p, *w.character(id), "guard"), std::string(""));
    Character* stranger = adultOf(w, p->status.family);
    CHECK(stranger);
    const EntityId sid = stranger->id;
    bool barked = false;
    for (int t = 0; t < kTicksPerDay && !barked; ++t) {
        Character* s = w.character(sid);
        s->pos = {home.x + 5.0, home.y};
        w.step();
        barked = w.character(sid)->hasMoodlet("barked_at", w.now());
    }
    CHECK(barked);
    CHECK(w.isNight() || w.now() % kTicksPerDay < kTicksPerDay * 6 / 24 + 1);
}

TEST(lr_sim_taming_neglected_wild_beast_runs_off_and_hawk_from_land) {
    World w = realWorld();
    Character* p = adultOf(w);
    CHECK(p);
    quiet(*p);
    p->skills["husbandry"] = 0.5;
    p->inventory["meat"] = 5;
    // a hawk: no group to take it from; only where its land is
    const std::string here = w.map().biomeAt(p->pos);
    EntityId hawk = kNone;
    const auto* hb = tamingRules(realContent()).beast("hunting_hawk");
    CHECK(hb && !hb->catchYoung);
    if (std::find(hb->sourceBiomes.begin(), hb->sourceBiomes.end(), here) == hb->sourceBiomes.end())
        CHECK_EQ(beastCatch(w, *p, nullptr, "hunting_hawk"), std::string("none_here"));
    // a wolf fed once, then left: it goes back to the wild
    Character& wolf = addBeast(w, "wolf", 1, {p->pos.x + 1.0, p->pos.y});
    const EntityId wid = wolf.id;
    CHECK_EQ(beastFeed(w, *p, wolf), std::string(""));
    CHECK(bondOf(w, wid) != nullptr);
    CHECK_EQ(beastCatch(w, *p, &wolf, "wolf"), std::string("too_few")); // a lone wolf has no young to take
    const TamingRules& r = tamingRules(realContent());
    const int days = r.neglectDays + static_cast<int>(1.0 / r.trustDecayDaily) + 2;
    for (int d = 0; d < days && bondOf(w, wid); ++d) w.run(kTicksPerDay);
    CHECK(bondOf(w, wid) == nullptr);
    CHECK(w.character(wid)->status.family == kNone);
    (void)hawk;
}

namespace {

// Puts `who`'s household in a settlement `km` away (a stand-in for kin who moved off).
EntityId farSettlement(World& w, Character& who, double km) {
    Settlement s;
    s.id = 900001;
    s.name = "far";
    s.center = {w.settlements().begin()->second.center.x + km * 1000.0, w.settlements().begin()->second.center.y};
    w.settlements()[s.id] = s;
    if (auto f = w.families().find(who.status.family); f != w.families().end()) f->second.settlement = s.id;
    who.status.settlement = s.id;
    return s.id;
}

} // namespace

TEST(lr_sim_messengers_letter_delivered_as_retelling_by_carrier_speed) {
    World w = realWorld();
    Character* from = adultOf(w);
    CHECK(from);
    Character* to = adultOf(w, from->status.family);
    CHECK(to);
    farSettlement(w, *to, 120.0);
    CHECK(std::abs(messageKm(w, *from, *to) - 120.0) < 1.0);
    from->knowledge.erase("literacy");
    SendSpec s;
    s.to = to->id;
    s.kind = "letter";
    s.carrier = "courier";
    CHECK_EQ(sendMessage(w, *from, s), std::string("cannot_write"));
    from->knowledge.insert("literacy");
    EntityId id = kNone;
    CHECK_EQ(sendMessage(w, *from, s, &id), std::string(""));
    const Message* m = messageById(w, id);
    CHECK(m && m->sealed && m->fact != kNone);
    // 120 km at 60 a day: two days on the way
    CHECK_EQ(m->due - m->sent, Tick{2 * kTicksPerDay});
    const EntityId fact = m->fact;
    CHECK_EQ(w.facts()[fact - 1].pred, std::string("errand"));
    const EntityId toId = to->id;
    for (int d = 0; d < 4; ++d) w.run(kTicksPerDay);
    m = messageById(w, id);
    CHECK(m);
    if (m->status == "delivered") {
        const Character* t = w.character(toId);
        const bool got = std::any_of(t->memory.begin(), t->memory.end(),
                                     [&](const MemoryEntry& e) { return e.type == "message_received" && e.fact == fact; });
        CHECK(got);
    } else {
        CHECK(m->status == "lost" || m->status == "intercepted"); // the road's chances
    }
    // the message is a rumour object of its fact
    const Json rep = rumorBookReport(w);
    CHECK(rep.value("log", 0) >= 1);
}

TEST(lr_sim_messengers_spoken_word_known_to_carrier_and_bird_needs_training) {
    World w = realWorld();
    Character* from = adultOf(w);
    Character* to = adultOf(w, from->status.family);
    Character* carrier = adultOf(w, from->status.family, to->id);
    CHECK(from && to && carrier);
    SendSpec s;
    s.to = to->id;
    s.kind = "word";
    s.carrier = "person";
    CHECK_EQ(sendMessage(w, *from, s), std::string("no_carrier"));
    s.carrierId = carrier->id;
    EntityId id = kNone;
    CHECK_EQ(sendMessage(w, *from, s, &id), std::string(""));
    const Message* m = messageById(w, id);
    CHECK(m && std::find(m->readBy.begin(), m->readBy.end(), carrier->id) != m->readBy.end());
    CHECK(memCount(*carrier, "carried_message") == 1);
    CHECK(m->conf < 1.0); // a spoken word arrives less sure
    // a bird carries only letters, and only one trained to it
    from->knowledge.insert("literacy");
    Character& hawk = addBeast(w, "hunting_hawk", 1, from->pos, from->status.family);
    SendSpec b;
    b.to = to->id;
    b.kind = "word";
    b.carrier = "bird";
    b.carrierId = hawk.id;
    CHECK_EQ(sendMessage(w, *from, b), std::string("letter_only"));
    b.kind = "letter";
    CHECK_EQ(sendMessage(w, *from, b), std::string("no_carrier"));
}

TEST(lr_sim_messengers_intercepted_by_enemy_who_reads_it) {
    World w = realWorld();
    Character* from = adultOf(w);
    Character* to = adultOf(w, from->status.family);
    CHECK(from && to);
    Character* enemy = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && id != from->id && id != to->id && c.body.stage() == "adult") enemy = &c;
    CHECK(enemy);
    enemy->relations[from->id].enmity = 0.9;
    farSettlement(w, *to, 300.0);
    from->knowledge.insert("literacy");
    std::vector<EntityId> ids;
    for (int i = 0; i < 120; ++i) {
        SendSpec s;
        s.to = to->id;
        s.kind = "letter";
        s.carrier = "courier";
        EntityId id = kNone;
        CHECK_EQ(sendMessage(w, *from, s, &id), std::string(""));
        ids.push_back(id);
    }
    const EntityId eid = enemy->id;
    for (int d = 0; d < 7; ++d) w.run(kTicksPerDay);
    int delivered = 0, intercepted = 0, readByEnemy = 0;
    for (EntityId id : ids) {
        const Message* m = messageById(w, id);
        CHECK(m);
        if (m->status == "delivered") ++delivered;
        if (m->interceptor != kNone) {
            ++intercepted;
            CHECK_EQ(m->interceptor, eid);
            if (std::find(m->readBy.begin(), m->readBy.end(), eid) != m->readBy.end()) ++readByEnemy;
        }
    }
    CHECK(delivered > 60);
    CHECK(intercepted >= 1);
    CHECK_EQ(readByEnemy, intercepted);
    CHECK(memCount(*w.character(eid), "read_message") >= 1);
}

TEST(lr_sim_messengers_kin_elsewhere_sent_news_of_death) {
    World w = realWorld();
    Character* subj = adultOf(w);
    CHECK(subj);
    Character* kin = adultOf(w, subj->status.family);
    CHECK(kin);
    kin->status.dynasty = subj->status.dynasty;
    CHECK(subj->status.dynasty != kNone);
    farSettlement(w, *kin, 40.0);
    const EntityId kid = kin->id, sid = subj->id;
    size_t sent = 0;
    for (int i = 0; i < 12 && sent == 0; ++i) {
        w.chronicle("death", {sid}, "chronicle.death");
        sent = messagesOf(w, kid).size();
        w.step();
    }
    CHECK(sent >= 1);
    const auto ms = messagesOf(w, kid);
    CHECK_EQ(w.facts()[ms.front().fact - 1].pred, std::string("death"));
}
