// LR-316/317/318/321: the fixes after the innkeeper playtest (a vagrant in a Hellenic village).
// Checked by numbers: talking makes people known ("Inspect" names them), beasts do not stand in a
// tavern hall, a crypt has a way down and up, a Hellenic village bears Hellenic names, a cause and
// a refusal read as words, prayers go to gods who hold them, thirst wears the body down, the
// small hours keep crowds from forming; LR-326: every refusal reads as words.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>

#include "client2d/acts2d.hpp"
#include "client2d/culture2d.hpp"
#include "client2d/talk2d.hpp"
#include "client2d/view2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/building.hpp"
#include "sim/impressions.hpp"
#include "sim/loc.hpp"
#include "sim/pantheon.hpp"
#include "sim/rites.hpp"
#include "sim/rooms.hpp"
#include "sim/social_chain.hpp"
#include "sim/species.hpp"
#include "sim/talk_circle.hpp"
#include "sim/under_works.hpp"
#include "sim/underground_dig.hpp"
#include "sim/world.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& realContent() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 11, bool ai = true) {
    static const Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    if (ai) installAi(w);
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

// as the build tools lay a room: footings, walls (a door in front), a roof
void layRoom(World& w, int x0, int y0, int x1, int y1) {
    auto add = [&](const std::string& kind, int x, int y, int z, int rot) {
        BuildPiece p;
        p.id = w.newId();
        p.kind = kind;
        p.x = x, p.y = y, p.z = z, p.rot = rot;
        p.built = true;
        w.pieces()[p.id] = p;
    };
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            add("foundation_stone", x, y, 0, 0);
            add("roof_thatch", x, y, 1, y < (y0 + y1) / 2 ? 0 : 2);
        }
    for (int x = x0; x < x1; ++x) {
        add(x == x0 + 1 ? "wall_door_log" : "wall_log", x, y0, 0, 0);
        add("wall_log", x, y1 - 1, 0, 2);
    }
    for (int y = y0; y < y1; ++y) {
        add("wall_log", x0, y, 0, 3);
        add("wall_log", x1 - 1, y, 0, 1);
    }
    w.piecesDirty = true;
}

EntityId put(World& w, const std::string& type, double x, double y) {
    WorldObject o;
    o.type = type;
    o.pos = {x, y};
    return w.addObject(o).id;
}

EntityId beastAt(World& w, const std::string& species, Vec2 at) {
    Character a;
    a.id = w.newId();
    a.species = species;
    a.pos = at;
    a.den = at;
    return w.addCharacter(std::move(a)).id;
}

std::string given(const std::string& name) { return name.substr(0, name.find(' ')); }

}  // namespace

// --- LR-321: talking makes known ---------------------------------------------------------------
TEST(lr321_talk_makes_people_known_to_inspect) {
    World w = realWorld();
    auto ps = adults(w);
    Character* a = nullptr;
    Character* b = nullptr;
    for (Character* x : ps)
        for (Character* y : ps)
            if (!a && x != y && x->status.family != y->status.family) a = x, b = y;
    CHECK(a && b);
    if (!a || !b) return;
    // a newcomer the village looks at askance: the relation of a vagrant (familiarity had gone -0.25)
    a->relations[b->id].familiarity = 0.0;
    b->relations[a->id].familiarity = 0.0;
    a->status.settlement = kNone;   // a vagrant: no household, not one of the village
    a->status.family = kNone;
    a->standing.at = kNone;
    const c2::ViewText t{&loc(), "ru"};
    Json d = c2::inspectJson(w, t, a->id, b->id);
    CHECK(!d.value("known", true));
    // a few lines in the talk window, face to face
    b->pos = {a->pos.x + 1.0, a->pos.y};
    for (int i = 0; i < 3; ++i) CHECK(c2::sayTopic(w, a->id, b->id, 0).empty());
    const double fa = a->relations[b->id].familiarity, fb = b->relations[a->id].familiarity;
    std::printf("  after 3 lines: familiarity %.2f / %.2f\n", fa, fb);
    CHECK(fa >= 0.1 && fb >= 0.1);
    d = c2::inspectJson(w, t, a->id, b->id);
    CHECK(d.value("known", false));
    CHECK(d.value("know", 0.0) >= 0.1);
    // more talk: "known" ("знакомы", 0.3) after some ten lines
    for (int i = 0; i < 8; ++i) acquaintByTalk(w, *a, *b);
    CHECK(c2::inspectJson(w, t, a->id, b->id).value("know", 0.0) >= 0.3);
}

// --- LR-321: beasts out of the tavern hall -----------------------------------------------------
TEST(lr321_beasts_do_not_stand_in_a_hall) {
    World w = realWorld(3, false);
    w.pieces().clear();
    const double c = realContent().build.cellM;
    layRoom(w, 10, 10, 14, 14);   // a tavern hall: two tables, a counter
    put(w, "table_bench", 11.5 * c, 12.5 * c);
    put(w, "table_bench", 12.5 * c, 12.5 * c);
    put(w, "counter", 12.5 * c, 11.5 * c);
    layRoom(w, 20, 10, 23, 13);   // a byre: a pen
    put(w, "livestock_pen", 21.5 * c, 11.5 * c);
    roomsTick(w);
    const Room* hall = roomAt(w, {12.0 * c, 12.0 * c}, 0);
    const Room* byre = roomAt(w, {21.5 * c, 11.5 * c}, 0);
    CHECK(hall && hall->enclosed && hall->type == "tavern_hall");
    CHECK(byre && byre->type == "byre");
    if (!hall || !byre) return;
    const Vec2 in{12.0 * c, 12.0 * c};
    const EntityId horse = beastAt(w, "horse", in);
    CHECK(keepOutOfRooms(w, *w.character(horse)));
    const Character& h = *w.character(horse);
    const Room* now = roomAt(w, h.pos, 0);
    CHECK(!now || !now->enclosed);
    CHECK(dist(h.pos, in) < 4.0 * c);   // just outside, not across the map
    CHECK(dist(h.den, h.pos) < 1e-6);   // its stall went out with it
    // a byre keeps its beasts
    const Vec2 stall{21.5 * c, 11.0 * c};
    const EntityId ox = beastAt(w, "donkey", stall);
    CHECK(!keepOutOfRooms(w, *w.character(ox)));
    CHECK(dist(w.character(ox)->pos, stall) < 1e-6);
}

// --- LR-321: a way down and up -----------------------------------------------------------------
TEST(lr321_a_crypt_has_a_way_down_and_up) {
    World w = realWorld(11, false);
    const EntityId sid = w.settlements().begin()->first;
    CHECK(underCutCrypt(w, sid, "hypogeum"));
    const UnderWork* cr = nullptr;
    for (const UnderWork* x : underWorksOf(w, sid))
        if (x->kind == "crypt") cr = x;
    CHECK(cr != nullptr);
    if (!cr) return;
    underMouths(w);
    underMouths(w);   // once
    const WorldObject* mouth = nullptr;
    int mouths = 0;
    for (const auto& [id, o] : w.objects())
        if (o.type == "under_mouth" && dist(o.pos, cr->mouthAt) < 3.0) mouth = &o, ++mouths;
    CHECK(mouths == 1);
    if (!mouth) return;
    // the acts are there for the window's menus
    CHECK(w.content().interaction("go_down") != nullptr);
    CHECK(w.content().interaction("go_up") != nullptr);
    Character* p = adults(w).front();
    p->pos = mouth->pos;
    CHECK(digValue(w, *p, "under") == 0.0);
    CHECK(underGoDown(w, *p, mouth->pos));
    CHECK(p->under);
    CHECK(digValue(w, *p, "under") == 1.0);
    std::printf("  down: %.1f m under the surface, %.1f m from the mouth\n", underSurfaceZ(w, p->pos) - p->floorZ,
                dist(p->pos, mouth->pos));
    CHECK(underSurfaceZ(w, p->pos) - p->floorZ >= 0.49);   // at least the first step of the dromos
    CHECK(!underGoDown(w, *p, mouth->pos));   // already under
    CHECK(underGoUp(w, *p));
    CHECK(!p->under);
    CHECK(p->floorZ == 0.0);
    CHECK(dist(p->pos, mouth->pos) < 8.0);
}

// --- LR-318: names of the village's culture ----------------------------------------------------
TEST(lr318_village_names_by_its_culture) {
    World w = realWorld(2026, false);
    const Settlement& st = w.settlements().begin()->second;
    const auto cu = realContent().peoples.cultures.find(st.culture);
    CHECK(cu != realContent().peoples.cultures.end());
    if (cu == realContent().peoples.cultures.end()) return;
    std::printf("  %s (%s)\n", st.name.c_str(), st.culture.c_str());
    if (!cu->second.placeNames.empty())
        CHECK(std::find(cu->second.placeNames.begin(), cu->second.placeNames.end(), st.name) != cu->second.placeNames.end());
    CHECK(st.name != "Emberford" || cu->second.placeNames.empty());
    int fams = 0;
    for (const auto& [fid, f] : w.families()) {
        if (f.settlement != st.id) continue;
        ++fams;
        if (!cu->second.family.empty())
            CHECK(std::find(cu->second.family.begin(), cu->second.family.end(), f.name) != cu->second.family.end());
    }
    CHECK(fams > 0);
    // given names: no two alike while the culture's list goes round
    std::map<char, std::map<std::string, int>> bySex;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.status.settlement == st.id) ++bySex[c.body.sex][given(c.name)];
    for (const auto& [sex, names] : bySex) {
        int people = 0, twice = 0;
        for (const auto& [n, k] : names) people += k, twice += k > 1 ? k - 1 : 0;
        const std::size_t pool = (sex == 'f' ? cu->second.namesF : cu->second.namesM).size();
        std::printf("  %c: %d people, %zu names, %d repeats\n", sex, people, names.size(), twice);
        if (pool > 0 && std::size_t(people) <= pool) CHECK(twice == 0);
    }
}

TEST(lr318_newborns_named_apart) {
    World w = realWorld(2026, false);
    const Settlement& st = w.settlements().begin()->second;
    const auto cu = realContent().peoples.cultures.find(st.culture);
    if (cu == realContent().peoples.cultures.end() || cu->second.namesF.empty()) return;
    // the same race, the same mother: three daughters' names by the stream of each
    std::set<std::string> seen;
    Rng a = w.rng(EntityId(900001), "race:name"), b = w.rng(EntityId(900002), "race:name");
    const std::string race = w.characters().begin()->second.race;
    const std::string n1 = cultureName(realContent(), race, a, true, false), n2 = cultureName(realContent(), race, b, true, false);
    // a taken name is drawn again
    Rng c = w.rng(EntityId(900003), "race:name");
    const std::string first = cultureName(realContent(), race, c, true, false);
    Rng d = w.rng(EntityId(900003), "race:name");
    const std::string again = cultureName(realContent(), race, d, true, false, [&](const std::string& n) { return n == first; });
    CHECK(first.empty() || again != first);
    (void)n1, (void)n2;
}

// --- LR-318: texts -----------------------------------------------------------------------------
TEST(lr318_causes_and_refusals_read_as_words) {
    World w = realWorld(11, false);
    Character* f = nullptr;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.sex == 'f') f = &c;
    CHECK(f != nullptr);
    if (!f) return;
    const Json args = locArgs(loc(), "ru", w, {{"who", f->id}, {"cause", "old_age"}});
    const std::string death = loc().text("ru", "chronicle.death", args);
    std::printf("  %s\n", death.c_str());
    CHECK(death.find("от старости") != std::string::npos);
    CHECK(locArgs(loc(), "ru", w, {{"cause", "illness"}})["cause"].value("gen", "") == "болезни");
    const std::string why = reasonText(loc(), "ru", "pantheon.refuse.outside_domain");
    std::printf("  %s\n", why.c_str());
    CHECK(why.find("pantheon.") == std::string::npos);
    CHECK(why.find(" его ") == std::string::npos);   // a goddess too
    CHECK(reasonText(loc(), "ru", "rites.refuse.kin").find("rites.") == std::string::npos);
    CHECK(loc().has("ru", "trace.act.result"));
    for (const char* c : {"thirst", "cold"}) CHECK(loc().has("ru", std::string("cause.") + c + ".name"));
    // the window's refusal of an act: words, not pre:knows:toolmaking
    const c2::ViewText t{&loc(), "ru"};
    const std::string r = c2::resultText(t, "rejected:pre:knows:toolmaking");
    std::printf("  %s\n", r.c_str());
    CHECK(r.find("pre:") == std::string::npos && r.find("knows") == std::string::npos);
    CHECK(r.find("Изготовление орудий") != std::string::npos);
}

// --- LR-318: prayers to the gods who hold them -------------------------------------------------
TEST(lr318_prayers_go_to_gods_who_hold_them) {
    World w = realWorld(2026);
    int asked = 0;
    for (Character* c : adults(w)) {
        const auto gods = godsOf(w, *c);
        if (gods.empty()) continue;
        for (int i = 0; i < 6; ++i) {
            const std::string aim = prayerAimOf(w, *c);
            ++asked;
            const bool held = std::any_of(gods.begin(), gods.end(), [&](const std::string& l) { return likServesAim(w.content(), l, aim); });
            if (!held) std::printf("  %s prays for %s: none of the gods holds it\n", c->name.c_str(), aim.c_str());
            CHECK(held);
            w.step();
        }
    }
    CHECK(asked > 0);
    CHECK(likServesAim(w.content(), "hestia", "thanks"));
    CHECK(!likServesAim(w.content(), "hestia", "love"));
}

// --- LR-317: thirst and cold wear the body down --------------------------------------------------
TEST(lr317_thirst_wears_the_body_down) {
    World w = realWorld(11);
    Character* p = adults(w).front();
    p->body.health = 1.0;
    for (Tick t = 0; t < kTicksPerDay; ++t) {
        p->needs["thirst"] = 0.0;
        p->needs["hunger"] = 1.0;
        w.step();
        p = w.character(p->id);
    }
    std::printf("  a day without water: health %.2f\n", p->body.health);
    CHECK(p->body.health < 0.9);
    CHECK(p->body.alive);
    const NeedDef* th = realContent().need("thirst");
    CHECK(th && th->depriveCause == "thirst" && th->depriveHealthPerDay > 0.0);
}

// --- LR-316: the small hours ---------------------------------------------------------------------
TEST(lr316_small_hours_keep_crowds_off) {
    World w = realWorld(11, false);
    const CircleRules* R = circleRules(w);
    CHECK(R != nullptr);
    if (!R) return;
    CHECK(R->lateFrom == 23 && R->lateTo == 5);
    CHECK(R->lateJoin < 0.5 && R->latePatience < 1.0);
}

// --- LR-326: every refusal reads as words ------------------------------------------------------
namespace {
// a raw code: a run of latin id letters with _ . or : in it (dig:under, trace.act.result)
bool rawCode(const std::string& s) {
    std::string run;
    for (const char ch : s + " ") {
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == ':') run += ch;
        else {
            if (run.size() > 2 && run.find_first_of("_.:") != std::string::npos && run.find_first_not_of("0123456789.") != std::string::npos)
                return true;
            run.clear();
        }
    }
    return false;
}
}  // namespace

TEST(lr326_every_condition_refusal_reads_as_words) {
    const c2::ViewText t{&loc(), "ru"};
    int n = 0, bad = 0;
    for (const auto& [id, d] : realContent().interactions)
        for (const Condition& k : d.pre) {
            ++n;
            const std::string s = c2::resultText(t, "rejected:pre:" + k.text);
            if (s.empty() || rawCode(s) || s.find('[') != std::string::npos) {
                if (++bad <= 5) std::printf("  %s: %s -> %s\n", id.c_str(), k.text.c_str(), s.c_str());
            }
        }
    std::printf("  %d conditions, %d raw\n", n, bad);
    CHECK(n > 100);
    CHECK(bad == 0);
    std::printf("  %s\n", c2::resultText(t, "rejected:pre:dig:under>=1").c_str());
    // a code nobody wrote words for reads as "can't", not as the code
    const std::string odd = c2::resultText(t, "rejected:frobnicate:x_y");
    std::printf("  %s\n", odd.c_str());
    CHECK(!odd.empty() && odd.find("frobnicate") == std::string::npos);
    // a refusal reason the sim gives reads as the person's words
    const std::string why = c2::resultText(t, "rejected:low_trust");
    std::printf("  %s\n", why.c_str());
    CHECK(why.find("low_trust") == std::string::npos && !rawCode(why));
    for (const char* r : {"busy", "enmity", "fear_of_law", "low_trust", "misdeed", "no_authority"})
        CHECK(!rawCode(reasonText(loc(), "ru", r)) && reasonText(loc(), "ru", r) != r);
}
