// LR-234: ranged fights in the sim. One who carries a bow with arrows (a sling) and stands farther than
// melee reach opens with shots while the other closes in (combat Engine::rangedDuel), then they meet;
// the round events say so for the 2D client (shoot / projectile_hit / projectile_miss).

#include <string>
#include <vector>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& real() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

std::vector<Character*> folk(World& w) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) out.push_back(&c);
    return out;
}

int count(const std::vector<std::string>& lines, const std::string& k) {
    int n = 0;
    for (const auto& l : lines)
        if (l.find("\"k\":\"" + k + "\"") != std::string::npos) ++n;
    return n;
}

void bare(Character& c, const CombatBridge& b) {
    for (const auto& [item, rw] : b.rangedOfItem) c.inventory.erase(item);
    c.inventory.erase("arrows");
    c.worn.erase("hand:weapon");
}

} // namespace

TEST(lr_ranged_weapon_needs_its_ammo) {
    World w = makeTestWorld(real(), loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json"));
    Character& a = *folk(w)[0];
    const CombatBridge& b = *combatBridge(real());
    bare(a, b);
    CHECK_EQ(rangedWeaponOf(b, a), -1);
    a.inventory["short_bow"] = 1;
    CHECK_EQ(rangedWeaponOf(b, a), -1);   // a bow without arrows
    a.inventory["arrows"] = 5;
    CHECK_EQ(rangedWeaponOf(b, a), b.data->rangedWeapon("shortbow"));
    bare(a, b);
    a.inventory["sling"] = 1;   // a sling shoots stones picked up anywhere
    CHECK_EQ(rangedWeaponOf(b, a), b.data->rangedWeapon("sling"));
    const InteractionDef* d = real().interaction("shoot_at");
    CHECK(d && d->combat.set && d->fsm == "Fight");
    CHECK(d && isRanged(w, *d));   // the shooter keeps its distance
}

TEST(lr_ranged_fight_opens_with_shots_at_a_distance) {
    World w = makeTestWorld(real(), loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json"));
    w.client.recordFights = true;
    auto ps = folk(w);
    CHECK(ps.size() >= 2);
    Character& a = *ps[0];
    Character& t = *ps[1];
    const CombatBridge& b = *combatBridge(real());
    bare(a, b);
    bare(t, b);
    a.inventory["short_bow"] = 1;
    a.inventory["arrows"] = 10;
    const InteractionDef& shoot = *real().interaction("shoot_at");
    t.pos = Vec2{a.pos.x + 18.0, a.pos.y};
    const CombatResolution r = resolveCombat(w, a, shoot, t, nullptr, "full");
    CHECK(r.ran);
    CHECK_EQ(r.ranged, std::string("shortbow"));
    CHECK(count(r.eventLines, "shoot") >= 1);
    CHECK_EQ(count(r.eventLines, "shoot"), count(r.eventLines, "projectile_hit") + count(r.eventLines, "projectile_miss"));
    const CombatResolution again = resolveCombat(w, a, shoot, t, nullptr, "full");
    CHECK_EQ(again.rounds, r.rounds);
    CHECK(again.eventLines == r.eventLines);
    // up close the bow is not drawn: the same fight is melee only
    t.pos = Vec2{a.pos.x + 1.0, a.pos.y};
    const CombatResolution close = resolveCombat(w, a, shoot, t, nullptr, "full");
    CHECK(close.ranged.empty());
    CHECK_EQ(count(close.eventLines, "shoot"), 0);
}
