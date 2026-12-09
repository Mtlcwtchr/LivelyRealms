// LR-313: what one person knows of another (sim/impressions.hpp, content/ai/impressions.json).
// Checked by numbers: a sharp eye reads closer than a dull one, a dull one misreads traits more,
// kin are known whole, word passes in talk with who told it, the knowledge is saved, the mind
// reads it (kn: factor, dialogue facts, the live-dialogue context, "Inspect").

#include <algorithm>
#include <cmath>
#include <set>

#include "client2d/culture2d.hpp"
#include "client2d/llm2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/dialogue_rules.hpp"
#include "sim/factors.hpp"
#include "sim/impressions.hpp"
#include "sim/llm_dialogue.hpp"
#include "sim/loc.hpp"
#include "sim/stats.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& realContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 11) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    installAi(w);
    return w;
}

const Loc& loc() {
    static const Loc l = Loc::load(kRoot + "/content/loc");
    return l;
}

std::vector<Character*> adults(World& w) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") out.push_back(&c);
    return out;
}

// Two adults that are not kin of each other.
std::pair<Character*, Character*> strangers(World& w) {
    auto ps = adults(w);
    for (Character* a : ps)
        for (Character* b : ps)
            if (a != b && !knowsWhole(*a, *b)) return {a, b};
    return {nullptr, nullptr};
}

void setStat(Character& c, const std::string& id, double v) {
    c.attrs[id] = v;
    c.attrsNow[id] = v;
}

} // namespace

TEST(lr_sim_impressions_rules_validate) {
    const Content& ct = realContent();
    const ImpressionRules& R = impressionRules(ct);
    CHECK(R.sources.count("glance") && R.sources.count("work") && R.sources.count("fight") && R.sources.count("talk"));
    CHECK(R.levels.size() == 4);
    ValidationReport rep;
    validateImpressions(ct, rep);
    for (const auto& e : rep.errors) std::printf("  impressions: %s\n", e.c_str());
    CHECK(rep.errors.empty());
}

TEST(lr_sim_impressions_sharp_eye_reads_closer) {
    World w = realWorld();
    auto ps = adults(w);
    CHECK(ps.size() >= 6);
    // one sharp and one dull observer, both outside every target's kin
    Character* sharp = nullptr;
    Character* dull = nullptr;
    for (Character* a : ps)
        for (Character* b : ps)
            if (a != b && !knowsWhole(*a, *b) && !sharp) sharp = a, dull = b;
    CHECK(sharp && dull);
    if (!sharp || !dull) return;
    setStat(*sharp, "perception", 1.0);
    sharp->skills["insight"] = 1.0;
    setStat(*dull, "perception", 0.0);
    dull->skills.erase("insight");
    CHECK(impressionAcuity(impressionRules(w.content()), "eye", *sharp) > 0.9);
    CHECK(impressionAcuity(impressionRules(w.content()), "eye", *dull) < 0.2);
    double errS = 0, errD = 0;
    int nS = 0, nD = 0;
    for (Character* t : ps) {
        for (int i = 0; i < 12; ++i) {
            if (t != sharp && !knowsWhole(*sharp, *t)) observePerson(w, *sharp, *t, "glance", {}, true);
            if (t != dull && !knowsWhole(*dull, *t)) observePerson(w, *dull, *t, "glance", {}, true);
        }
        for (auto [obs, err, n] : {std::tuple{sharp, &errS, &nS}, std::tuple{dull, &errD, &nD}}) {
            const auto it = obs->impressions.find(t->id);
            if (it == obs->impressions.end()) continue;
            for (const auto& [k, m] : it->second.of)
                if (k.rfind("attr.", 0) == 0) *err += std::abs(m.v - aspectTruth(*t, k)), ++*n;
        }
    }
    CHECK(nS > 10 && nD > 0);
    std::printf("  glance attr error: sharp %.3f (%d), dull %.3f (%d)\n", nS ? errS / nS : 0.0, nS, nD ? errD / nD : 0.0, nD);
    CHECK(nS >= nD);                      // the sharp one also sees more
    CHECK(errS / std::max(1, nS) < errD / std::max(1, nD));
    // never sure of a stranger
    for (const auto& [id, p] : sharp->impressions)
        for (const auto& [k, m] : p.of) CHECK(m.conf <= impressionRules(w.content()).confCap + 1e-9);
}

TEST(lr_sim_impressions_dull_misreads_traits) {
    World w = realWorld(12);
    auto ps = adults(w);
    auto [a, b] = strangers(w);
    CHECK(a && b);
    if (!a || !b) return;
    Character* sharp = a;
    Character* dull = b;
    setStat(*sharp, "perception", 1.0), setStat(*sharp, "wisdom", 1.0);
    sharp->skills["insight"] = 1.0, sharp->skills["empathy"] = 1.0;
    setStat(*dull, "perception", 0.0), setStat(*dull, "wisdom", 0.0);
    dull->skills.erase("insight"), dull->skills.erase("empathy");
    int falseS = 0, falseD = 0;
    for (Character* t : ps)
        for (int i = 0; i < 10; ++i) {
            if (t != sharp && !knowsWhole(*sharp, *t)) observePerson(w, *sharp, *t, "talk", {}, true);
            if (t != dull && !knowsWhole(*dull, *t)) observePerson(w, *dull, *t, "talk", {}, true);
        }
    for (Character* t : ps) {
        for (auto [obs, cnt] : {std::pair{sharp, &falseS}, std::pair{dull, &falseD}}) {
            const auto it = obs->impressions.find(t->id);
            if (it == obs->impressions.end()) continue;
            for (const auto& [k, m] : it->second.of)
                if (k.rfind("trait.", 0) == 0 && m.v >= 0.5 && !t->hasTrait(k.substr(6))) ++*cnt;
        }
    }
    std::printf("  false traits believed: sharp %d, dull %d\n", falseS, falseD);
    CHECK(falseD > falseS);
}

TEST(lr_sim_impressions_kin_whole_and_obvious) {
    World w = realWorld();
    const Content& ct = w.content();
    for (Character* a : adults(w))
        for (Character* b : adults(w))
            if (a != b && a->status.family != kNone && a->status.family == b->status.family) {
                for (const auto& tr : b->traits) {
                    const Belief bl = beliefOf(ct, *a, *b, "trait." + tr);
                    CHECK(bl.known && bl.exact && bl.v == 1.0);
                }
                CHECK(believedTraits(ct, *a, *b).size() == b->traits.size());
                return;
            }
}

TEST(lr_sim_impressions_hearsay_and_save) {
    World w = realWorld(13);
    auto [teller, subject] = strangers(w);
    CHECK(teller && subject);
    if (!teller || !subject) return;
    const std::string tr = subject->traits.empty() ? "brave" : subject->traits.front();
    Impression m;
    m.v = 1.0, m.conf = 0.9, m.src = 't', m.day = w.day();
    teller->impressions[subject->id].of["trait." + tr] = m;
    int passed = 0;
    EntityId heard = kNone;
    for (Character* l : adults(w)) {
        if (l == teller || l == subject || knowsWhole(*l, *subject)) continue;
        if (passImpression(w, *teller, *l)) {
            ++passed;
            const Belief b = beliefOf(w.content(), *l, *subject, "trait." + tr);
            CHECK(b.src == 'h' && b.by == teller->id);
            CHECK(b.conf < 0.9);   // weaker than the teller's own
            heard = l->id;
        }
    }
    std::printf("  hearsay passed to %d listeners\n", passed);
    CHECK(passed > 0);
    // saved and loaded with the character
    const Character& l = *w.character(heard == kNone ? teller->id : heard);
    Json j = l;
    Character back = j.get<Character>();
    CHECK(back.impressions.size() == l.impressions.size());
    const auto& a = l.impressions.at(subject->id).of.at("trait." + tr);
    const auto& b = back.impressions.at(subject->id).of.at("trait." + tr);
    CHECK(std::abs(a.v - b.v) < 1e-9 && std::abs(a.conf - b.conf) < 1e-9 && a.src == b.src && a.by == b.by);
}

TEST(lr_sim_impressions_mind_reads_belief) {
    World w = realWorld(14);
    auto [a, b] = strangers(w);
    CHECK(a && b);
    if (!a || !b) return;
    const Content& ct = w.content();
    const EvalCtx x{w, *a, nullptr, b};
    // nothing known: a trait reads 0, a stat the prior
    a->impressions.erase(b->id);
    CHECK(factorValue(x, "kn", "trait.cruel") == 0.0);
    CHECK(std::abs(factorValue(x, "kn", "attr.strength") - impressionRules(ct).attrPrior) < 1e-9);
    // a belief, even a wrong one, is what the mind reads
    Impression m;
    m.v = 1.0, m.conf = 0.8, m.src = 'h';
    a->impressions[b->id].of["trait.cruel"] = m;
    CHECK(factorValue(x, "kn", "trait.cruel") == 1.0);
    CHECK(std::abs(factorValue(x, "kn", "conf.trait.cruel") - 0.8) < 1e-9);
    CHECK(factorDef(ct, "kn") != nullptr);
    // the dialogue sees the listener with the speaker's eyes
    const DialogueGenData& dg = DialogueGenData::load(kRoot + "/content/ai");
    Utterance u;
    u.speaker = a->id, u.listener = b->id, u.act = "inform";
    const ContextFacts f = dialogueFacts(dg, &w, nullptr, u);
    const auto lt = f.list.find("listener.trait");
    CHECK(lt != f.list.end() && std::find(lt->second.begin(), lt->second.end(), "cruel") != lt->second.end());
    if (lt != f.list.end())
        for (const auto& t : lt->second) CHECK(t == "cruel" || beliefOf(ct, *a, *b, "trait." + t).known);
    CHECK(knownDialogueFact("listener.skill.hunting") && knownDialogueFact("listener.attr.strength"));
    // the live dialogue: the model is told only what the speaker knows of the listener
    c2::ViewText t{&loc(), "ru"};
    const llm::Rules& R = llm::rules(ct);
    const Json ctx = c2::llmContext(w, t, R, *a, *b, {}, "");
    const Json& li = ctx["listener"];
    CHECK(!li.contains("lacks"));
    int traits = 0;
    if (li.contains("traits"))
        for (const auto& e : li["traits"]) traits += e.is_object();
    CHECK(traits == static_cast<int>(believedTraits(ct, *a, *b).size()));
    CHECK(ctx["speaker"].contains("traits") == !a->traits.empty()); // oneself: the truth
    // courtship weighs the belief
    a->impressions[b->id].of.clear();
    const double before = believedInterest(ct, *a, *b);
    a->impressions[b->id].of["attr.appearance"] = Impression{0.95, 0.9, 'g', kNone, 0};
    CHECK(believedInterest(ct, *a, *b) > before);
}

TEST(lr_sim_impressions_grow_in_the_world) {
    World w = realWorld(15);
    w.run(kTicksPerDay * 3 + 4);
    int people = 0, aspects = 0;
    std::map<std::string, int> src;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal()) continue;
        const Json r = impressionsReport(w, c);
        people += r["people"].get<int>();
        aspects += r["aspects"].get<int>();
        for (auto it = r["src"].begin(); it != r["src"].end(); ++it) src[it.key()] += it->get<int>();
    }
    std::printf("  after 3 days: %d known people, %d aspects; by source:", people, aspects);
    for (const auto& [k, n] : src) std::printf(" %s=%d", k.c_str(), n);
    std::printf("\n");
    CHECK(aspects > 0);
    CHECK(src.size() >= 2); // more than one way of learning works in the live sim
}

TEST(lr_sim_impressions_inspect_shows_only_known) {
    World w = realWorld(16);
    auto [me, o] = strangers(w);
    CHECK(me && o);
    if (!me || !o) return;
    c2::ViewText t{&loc(), "ru"};
    me->impressions.erase(o->id);
    me->relations.erase(o->id);
    Json d = c2::inspectJson(w, t, me->id, o->id);
    const Json& f = d["fields"];
    CHECK(f["traits"].empty() && f["skills"].empty());
    const StatRules* sr = statRules(w.content());
    CHECK(sr && f["attrs"].size() == sr->stats.size());
    for (const auto& a : f["attrs"]) CHECK(!a["known"].get<bool>());
    // what was seen opens, as a word band, and a guess is marked
    me->impressions[o->id].of["attr.strength"] = Impression{0.9, 0.3, 'g', kNone, 0};
    me->impressions[o->id].of["skill.hunting"] = Impression{0.7, 0.8, 'h', o->id == me->id ? kNone : o->id, 0};
    d = c2::inspectJson(w, t, me->id, o->id);
    int known = 0;
    for (const auto& a : d["fields"]["attrs"])
        if (a["known"].get<bool>()) {
            ++known;
            CHECK(a["id"] == "strength" && a["lvl"].get<int>() == 4 && !a["sure"].get<bool>());
        }
    CHECK(known == 1);
    CHECK(d["fields"]["skills"].size() == 1 && d["fields"]["skills"][0]["sure"].get<bool>());
    // the words exist for every band
    for (int i = 0; i < 5; ++i) CHECK(loc().has("ru", "ui2d.insp.lvl." + std::to_string(i)));
    // looking seeds a long acquaintance's past
    me->impressions.erase(o->id);
    me->relations[o->id].familiarity = 0.9;
    CHECK(impressionsLook(w, me->id, o->id) > 0);
    CHECK(me->impressions[o->id].seeded);
}
