// AL-100: the character sheet of the 2D client (src/client2d/sheet2d): the five
// pages of one person read from a living village, with the names of the language.
#include <set>
#include <string>

#include "client2d/sheet2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

World& sheetVillage() {
    static const Content content = Content::load(kRoot + "/content/ai");
    static World w = [] {
        Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
        cfg["village_plan"] = true;
        World v = makeTestWorld(content, cfg, 11);
        installAi(v);
        for (int i = 0; i < int(kTicksPerDay); ++i) v.step();   // a day: memories, moodlets, relations
        return v;
    }();
    return w;
}

const Loc& sheetLoc() {
    static const Loc l = Loc::load(kRoot + "/content/loc");
    return l;
}

} // namespace

TEST(lr_client2d_sheet_pages) {
    World& w = sheetVillage();
    c2::ViewText t;
    t.loc = &sheetLoc();
    int people = 0, withRel = 0, withKin = 0, withMem = 0;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal()) continue;
        ++people;
        const Json d = c2::sheetJson(w, t, id);
        CHECK(d.is_object());
        for (const char* page : {"overview", "relations", "things", "skills", "chronicle"}) CHECK(d.contains(page));
        CHECK(!d["name"].get<std::string>().empty());
        CHECK(d["overview"]["needs"].is_array() && !d["overview"]["needs"].empty());
        for (const auto& n : d["overview"]["needs"]) CHECK(n["name"].get<std::string>().rfind("need.", 0) != 0);
        const std::set<std::string> groups{"family", "friends", "foes", "known"};
        if (!d["relations"].empty()) ++withRel;
        for (const auto& r : d["relations"]) {
            CHECK(groups.count(r["group"].get<std::string>()) == 1);
            CHECK(r["axes"].contains("affinity") && r["axes"].contains("trust"));
            if (!r["kin"].empty()) {
                ++withKin;
                // kin words are the language's, not the ids
                for (const auto& k : r["kin"]) CHECK(k.get<std::string>().find('.') == std::string::npos);
            }
        }
        for (const auto& s : d["skills"]["skills"]) CHECK(s["v"].get<double>() >= 0.0);
        for (const auto& wn : d["things"]["worn"]) CHECK(!wn["slotName"].get<std::string>().empty());
        if (!d["chronicle"]["mem"].empty()) ++withMem;
        for (const auto& m : d["chronicle"]["mem"]) {
            const std::string s = m["text"].get<std::string>();
            CHECK(!s.empty());
            CHECK(s.find("{self") == std::string::npos && s.find("{who") == std::string::npos);
        }
    }
    CHECK(people > 0);
    CHECK(withRel > 0);
    CHECK(withKin > 0);
    CHECK(withMem > 0);
    CHECK(c2::sheetJson(w, t, 999999999).is_null());
}

// Every ui2d.sheet.* key the page uses is in both languages.
TEST(lr_client2d_sheet_loc) {
    const Loc& l = sheetLoc();
    std::set<std::string> ru, en;
    for (const auto& k : l.keys("ru"))
        if (k.rfind("ui2d.sheet.", 0) == 0) ru.insert(k);
    for (const auto& k : l.keys("en"))
        if (k.rfind("ui2d.sheet.", 0) == 0) en.insert(k);
    CHECK(ru.size() > 40);
    CHECK(ru == en);
}

// LR-187: the hero sheet block (content/ui/hero.json): the body by zones, the stamina cap
// and its causes (the cap with every cause taken away is not below it), the costs, the ten
// gear places, the gods; hurt one zone and only that zone falls.
TEST(lr_client2d_sheet_hero) {
    World& w = sheetVillage();
    c2::ViewText t;
    t.loc = &sheetLoc();
    EntityId who = kNone;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && who == kNone) who = id;
    CHECK(who != kNone);
    Json d = c2::sheetJson(w, t, who);
    CHECK(d.contains("hero"));
    const Json& h = d["hero"];
    CHECK(h["doll"].size() == 6);
    for (const auto& z : h["doll"]) {
        CHECK(z["hp"].get<double>() >= 0.0 && z["hp"].get<double>() <= 1.0);
        CHECK(z["name"].get<std::string>().find('.') == std::string::npos);
    }
    CHECK(h["stamina"]["full"].get<double>() >= h["stamina"]["max"].get<double>());
    CHECK(h["stamina"]["cur"].get<double>() <= h["stamina"]["max"].get<double>());
    CHECK(!h["costs"].empty());
    for (const auto& k : h["costs"]) CHECK(k["name"].get<std::string>().rfind("ui2d.", 0) != 0);
    CHECK(h["equip_left"].size() == 5 && h["equip_right"].size() == 5);
    for (const char* side : {"equip_left", "equip_right"})
        for (const auto& e : h[side]) CHECK(e["slot"].get<std::string>().rfind("ui2d.", 0) != 0);
    // a deep cut on the left arm: that zone falls, the head stays whole, the cap gets a cause
    Character& c = *w.character(who);
    Wound wd;
    wd.zone = "arm_l";
    wd.severity = "deep";
    wd.dmg = 20;
    wd.daysTotal = wd.daysLeft = 4;
    const double health0 = c.body.health;
    c.wounds.push_back(wd);
    c.body.health = 0.6;
    d = c2::sheetJson(w, t, who);
    double arm = 1, head = 0;
    for (const auto& z : d["hero"]["doll"]) {
        if (z["zone"] == "arm_l") arm = z["hp"].get<double>();
        if (z["zone"] == "head") head = z["hp"].get<double>();
    }
    CHECK(arm < 0.7);
    CHECK(head > 0.99);
    CHECK(!d["hero"]["ills"].empty());
    bool wounds = false;
    for (const auto& r : d["hero"]["stamina"]["reasons"]) wounds = wounds || r["id"] == "wounds";
    CHECK(wounds);
    c.wounds.pop_back();   // the village is shared by the tests of this file
    c.body.health = health0;
}

// LR-145: the sheet's carry slots (the hands, the worn containers) and the dynasty window.
TEST(lr_client2d_sheet_carry_dynasty) {
    World& w = sheetVillage();
    c2::ViewText t;
    t.loc = &sheetLoc();
    int withHands = 0, withLayers = 0, dyn = 0;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive) continue;
        const Json d = c2::sheetJson(w, t, id);
        for (const auto& s : d["things"]["slots"])
            if (!s["layers"].empty()) ++withLayers;
        for (const auto& k : d["things"]["carry"]) {
            CHECK(!k["name"].get<std::string>().empty());
            CHECK(k["used"].get<int>() <= k["cells"].get<int>() || k["cells"].get<int>() == 0);
            if (k["id"] == "hands") ++withHands;
        }
        const Json y = c2::dynastyJson(w, t, id);
        if (!y.is_object()) continue;
        ++dyn;
        CHECK(!y["name"].get<std::string>().empty());
        bool self = false;
        for (const auto& m : y["members"]) self = self || m["id"].get<EntityId>() == id;
        CHECK(self);
        CHECK(y["alive"].get<int>() >= 1);
        // LR-188: the law in words, the candidates with a standing, the legacy
        CHECK(!y["law"]["text"].get<std::string>().empty());
        CHECK(y["law"]["text"].get<std::string>().rfind("gov.", 0) != 0);
        for (const auto& h : y["candidates"]) {
            const std::string st = h["standing"].get<std::string>();
            CHECK(st == "law" || st == "council" || st == "custom");
            CHECK(h["standingName"].get<std::string>().rfind("ui2d.", 0) != 0);
            for (const auto& pt : h["points"]) CHECK(pt["text"].get<std::string>().rfind("ui2d.", 0) != 0);
        }
        CHECK(y.contains("legacy"));
        CHECK(c2::deathJson(w, t, id).is_null());   // the living have no death screen
    }
    CHECK(withHands > 0);
    CHECK(withLayers > 0);
    CHECK(dyn > 0);
}
