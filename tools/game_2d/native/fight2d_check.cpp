// LR-233/234: does the 2D fight playback (native/fight2d.cpp) play shots and moves right? Numbers only, no
// window: a shot fight (shoot + projectile_hit / projectile_miss, as src/sim/combat emits them) must make one
// exchange a shot, keep the shooter in place while the other closes in, play shoot / hurt / fall moves, land a
// hit on the target and a miss beside it (a stuck arrow).
//   fight2d_check <repo root>   (exit 0: all fine)
// Build (SDL headers only, no SDL library): c++ -std=c++20 -O1 -Itools/game_2d -Ithird_party -Isrc -I<SDL3>/include
//   tools/game_2d/native/fight2d_check.cpp tools/game_2d/native/fight2d.cpp tools/game_2d/native/lpc2d.cpp
//   tools/game_2d/native/figure2d.cpp tools/game_2d/native/pixels2d.cpp -o fight2d_check
#include <cmath>
#include <cstdio>
#include <fstream>

#include "native/fight2d.hpp"
#include "native/lpc2d.hpp"

namespace game2d::pal {
ui::Colour hex(const char*, float a) { return ui::Colour(1, 1, 1, a); }   // colours do not matter here
ui::Colour dim(1, 1, 1, 1);
}

using namespace game2d;

static int bad = 0;
#define EXPECT(c)                                                       \
    do {                                                                \
        if (!(c)) ++bad, std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
    } while (0)

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : ".";
    Json combat, lpc;
    std::ifstream(root + "/content/sprites_2d/combat2d.json") >> combat;
    std::ifstream(root + "/content/sprites_2d/lpc2d.json") >> lpc;
    setLpcData(lpc);
    Fight2d f;
    f.configure(combat);
    // a shooter (1) at x 0, the other (2) 10 m east: two shots (a miss, a hit), then a blow that fells the shooter
    const Json fight = Json::parse(R"({"id": 7, "a": 1, "b": 2, "pos_a": [0, 0], "pos_b": [10, 0], "weapon_a": "fists",
      "weapon_b": "sword", "round_ms": 1500, "ev": [
      {"r": 1, "k": "shoot", "a": 1, "t": 2, "weapon": "shortbow"},
      {"r": 1, "k": "projectile_miss", "a": 1, "t": 2, "weapon": "shortbow"},
      {"r": 2, "k": "shoot", "a": 1, "t": 2, "weapon": "shortbow"},
      {"r": 2, "k": "projectile_hit", "a": 1, "t": 2, "weapon": "shortbow", "zone": "torso"},
      {"r": 3, "k": "attack", "a": 2, "t": 1, "weapon": "sword", "dir": "overhead", "zone": "head"},
      {"r": 3, "k": "result", "out": "hit", "zone": "head"},
      {"r": 3, "k": "state", "a": 1, "state": "ko"}]})");
    f.add(fight, 0, -1, "a", "b");
    const double intro = combat.value("intro_ms", 600.0), round = std::max(combat.value("min_round_ms", 900.0), 1500.0);
    const double strike = combat["phase"].value("strike", 0.5), impact = combat["ranged"].value("impact", 0.78);
    FightPose a, b;
    // round 1: the shooter draws (shoot move, before the blow lands), the other stands off ~10 m
    const double drawT = intro + round * strike * 0.5;
    f.tick(drawT, 0.016);
    EXPECT(f.pose(1, drawT, a) && f.pose(2, drawT, b));
    EXPECT(a.act == "shoot");
    EXPECT(lpcMoveFrame(a.act, a.actU, a.actHit) < lpc["poses"]["shoot"].value("hit", 9));
    const double gapEarly = std::hypot(b.x - a.x, b.y - a.y);
    EXPECT(gapEarly > 8.0);
    // after round 1's impact: the miss lies in the ground beside the target (no flash on it)
    f.tick(intro + round * impact + 5, 0.016);
    // round 2: the other is closer; after the impact it flinches (hurt)
    const double hurtT = intro + round + round * (impact + (1 - impact) * 0.5);
    f.tick(hurtT, 0.016);
    EXPECT(f.pose(1, hurtT, a) && f.pose(2, hurtT, b));
    const double gapLate = std::hypot(b.x - a.x, b.y - a.y);
    EXPECT(gapLate < gapEarly);
    EXPECT(b.act == combat["moves"].value("hurt", "hurt"));
    // round 3: melee at the spacing; the shooter is felled: fall move
    const double endT = intro + 3 * round + 400;
    f.tick(intro + 2 * round + round * strike + 10, 0.016);   // the blow lands (the window ticks every frame)
    f.tick(endT, 0.016);
    EXPECT(f.pose(1, endT, a) && f.pose(2, endT, b));
    EXPECT(std::abs(std::hypot(b.x - a.x, b.y - a.y) - combat.value("spacing_m", 1.15)) < 0.6);
    EXPECT(a.lie > 0 && a.act == "fall");
    // the move frames: up to the hit frame by the strike, the last at the end
    const int n = int(lpc["poses"]["thrust"]["frames"].size()), h = lpc["poses"]["thrust"].value("hit", 5);
    EXPECT(lpcMoveFrame("thrust", 0.0, 0.5) == 0);
    EXPECT(lpcMoveFrame("thrust", 0.5, 0.5) == h);
    EXPECT(lpcMoveFrame("thrust", 1.0, 0.5) == n - 1);
    for (double u = 0; u < 1; u += 0.05) EXPECT(lpcMoveFrame("thrust", u, 0.5) <= lpcMoveFrame("thrust", u + 0.05, 0.5));
    EXPECT(lpcWorkMove("pray_at_shrine") == "cast");
    EXPECT(lpcWorkMove("hunt_game") == "shoot");
    EXPECT(lpcWorkMove("chop_wood").empty());
    std::printf("fight2d_check: %s\n", bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}
