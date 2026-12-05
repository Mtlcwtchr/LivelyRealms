// LR-195: the 2D client's camera mode and the led person's pace (src/client2d/control2d):
// only the player's own camera acts change the mode; the hero keeps pace with the speed of time.
#include <cmath>

#include "client2d/control2d.hpp"
#include "framework.hpp"
#include "sim/stamina.hpp"
#include "sim/content.hpp"
#include "sim/worldgen.hpp"

namespace c2 = lr::client2d;
using c2::CamEvent;

TEST(lr_client2d_camera_mode_by_the_player_only) {
    for (const bool on : {false, true}) {
        // an order, the hero's walk, a new led person: the mode stays as the player set it
        CHECK(c2::cameraFollowAfter(on, CamEvent::Order, true) == on);
        CHECK(c2::cameraFollowAfter(on, CamEvent::HeroWalk, true) == on);
        CHECK(c2::cameraFollowAfter(on, CamEvent::NewLed, true) == on);
    }
    // the button / F toggle it both ways, also while the hero walks
    bool f = true;
    f = c2::cameraFollowAfter(f, CamEvent::HeroWalk, true);
    f = c2::cameraFollowAfter(f, CamEvent::Toggle, true);
    CHECK(!f);
    f = c2::cameraFollowAfter(f, CamEvent::HeroWalk, true);
    CHECK(!f);
    f = c2::cameraFollowAfter(f, CamEvent::Toggle, true);
    CHECK(f);
    // nobody to follow: it cannot be locked
    CHECK(!c2::cameraFollowAfter(false, CamEvent::Toggle, false));
    // the game's first led person: the camera starts on them
    CHECK(c2::cameraFollowAfter(false, CamEvent::FirstLed, true));
    // "show and follow" locks it; panning by hand lets it go
    CHECK(c2::cameraFollowAfter(false, CamEvent::ShowAndFollow, true));
    CHECK(!c2::cameraFollowAfter(true, CamEvent::PanByHand, true));
}

TEST(lr_client2d_hero_keeps_the_worlds_pace) {
    const double normal = 2.0;
    // the walk of N real seconds at speeds 1x / 2x / 3x: the distance in proportion
    const double base = c2::heroWalkMps(false, 1.0, normal, normal) * 10;
    CHECK(std::abs(base - 42.0) < 1e-9);   // the normal speed walks as before (4.2 m/s)
    for (const int k : {1, 2, 3}) {
        const double d = c2::heroWalkMps(false, 1.0, normal * k, normal) * 10;
        CHECK(std::abs(d - base * k) < 1e-9);
        CHECK(std::abs(c2::heroWalkMps(true, 1.0, normal * k, normal) / c2::heroWalkMps(true, 1.0, normal, normal) - k) < 1e-9);
    }
    CHECK(c2::heroWalkMps(false, 1.0, 0.0, normal) == 0.0);   // paused: no walk
    CHECK(std::abs(c2::paceScale(4.0, 2.0) - 2.0) < 1e-12);
}

// the led body's stamina counts the same seconds a tick at any speed: per real second it then
// goes as fast as the world (ticks a second x player_tick_s)
TEST(lr_client2d_hero_stamina_tick_from_data) {
    const lr::sim::Content ct = lr::sim::Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    const lr::sim::StaminaRules* r = lr::sim::staminaRules(ct);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->playerTickS > 0);
    // = 1 / hud_v2.json normal_tps (LR-209: 0.15, x1 as RimWorld)
    const lr::sim::Json hud = lr::sim::loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/ui/hud_v2.json");
    CHECK(std::abs(r->playerTickS * hud.value("normal_tps", 0.0) - 1.0) < 1e-3);
}
