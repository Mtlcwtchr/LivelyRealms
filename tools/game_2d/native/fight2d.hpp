#pragma once
// LR-152: the combat state of the 2D window. The sim plays a fight round by round
// (src/sim/combat) and the state route hands over its events (/api/state "fights",
// sim/combat_show.hpp); this plays them back over the map: the fighters face off,
// each exchange is a wind-up, a swing along its direction (overhead, left, right,
// under, thrust), the defender's answer (block, parry with sparks, dodge, a hit with
// blood and a red flash), ripostes, clinches, winded breaths, falls. Every number,
// colour and text key is in content/sprites_2d/combat2d.json (hot reload).
// Drawing goes through the window's Ctx: pixel squares in art pixels, no textures.
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "native/ctx2d.hpp"

namespace game2d {

struct FightPose {
    double x = 0, y = 0;
    char face = 'S';
    double lie = 0;        // 0 standing .. 1 lying (a fall)
    double kneel = 0;      // yield
    double flash = 0;      // 0..1 of the hit flash
    ui::Colour flashColour{1, 0.2f, 0.1f, 1};
    // LR-233: the LPC move being played (lpc2d.json poses: slash, thrust, shoot, hurt, fall; "" = the guard stance),
    // how far it is (0..1) and where in it the blow lands (lpcMoveFrame)
    std::string act;
    double actU = 0, actHit = 0.5;
};

class Fight2d {
public:
    void configure(const Json& data);   // content/sprites_2d/combat2d.json
    // A fight from the state route; `me` the led person. Returns the ms the world should
    // wait (the led person's fight, hold_world_for_me), else 0.
    double add(const Json& fight, double nowMs, long long me, const std::string& nameA, const std::string& nameB);
    void tick(double nowMs, double dt);
    // The fighter's pose while its fight plays (false: not in a fight now).
    bool pose(long long id, double nowMs, FightPose& out) const;
    bool active(double nowMs) const;
    bool mineActive(double nowMs) const;
    // Over the pawns: weapons, sparks, blood, the floating words, the bars above the fighters.
    void drawWorld(Ctx& c, double nowMs, float sc);
    // The banner of the led person's fight (top centre of the map).
    void drawBanner(Ctx& c, double nowMs);
    // LR-205: the led person's fight now, for the strip over the quick bar: who against whom,
    // the round "n / of", how far the fight is (0..1), the led one's stamina (0..100, -1 unknown)
    struct Status {
        std::string title, round;
        double progress = 0, stamina = -1;
        int wounds = 0;
    };
    bool status(Ctx& c, double nowMs, long long me, Status& out) const;
    void clear();

private:
    struct Exchange {
        double t0 = 0, t1 = 0;      // ms from the show's start
        long long att = -1, def = -1;
        std::string kind = "attack"; // attack | clinch | shoot | other
        std::string dir, zone, out, weapon, sev, move;
        bool riposte = false, clinchOk = false, fired = false;
        double stamina = -1;
        std::vector<Json> after;    // exhausted, wavering, state, weapon_break, wound, ... (at the hit frame)
    };
    struct Fighter {
        double x = 0, y = 0;   // stance spot
        double fx = 1, fy = 0; // toward the other
        std::string weapon;
        std::string state = "fight";
        double stateAt = -1;   // ms of the show when the state changed
        double stamina = 100;  // last seen
        int wounds = 0;
        double flashAt = -1e9;
        ui::Colour flashColour{1, 0.2f, 0.1f, 1};
    };
    struct Show {
        long long id = 0, a = -1, b = -1;
        // LR-234: a fight opened with shots: the shooter stands, the other closes in from gap0 (m) to the
        // spacing by rangedEnd (ms of the show)
        long long shooter = -1;
        double gap0 = 0, rangedEnd = 0;
        double start = 0, length = 0;
        double roundMs = 1500;
        int rounds = 0;
        bool mine = false;
        std::string nameA, nameB;
        std::vector<Exchange> ex;
        std::map<long long, Fighter> f;
        std::uint32_t seed = 1;
    };
    struct Particle {
        double x, y, z, vx, vy, vz, born, life, size;
        ui::Colour c;
        bool glow;
        double stainUntil;
    };
    struct Stuck {   // LR-234: a missed arrow (javelin...) in the ground for a while
        double x, y, born, dx, dy;
        std::string weapon;
    };
    struct Floater {
        double x, y, born;
        std::string text;
        ui::Colour c;
    };

    void fire(Show& s, Exchange& e, double nowMs);
    void burst(Show& s, const std::string& effect, double x, double y, double nowMs, double mult = 1.0);
    void say(const std::string& effect, double x, double y, double nowMs, const std::string& text = "");
    const Exchange* current(const Show& s, double t) const;
    void drawWeapon(Ctx& c, const Show& s, const Exchange* e, long long who, double t, float sc);
    void line(Ctx& c, double x0, double y0, double x1, double y1, float w, const ui::Colour& col);
    // LR-234: ranged: where the other stands off at t, the flight of a shot, the missile, the bow in the hand
    double gapExtra(const Show& s, double t) const;
    bool flight(const Show& s, const Exchange& e, double t, double& x, double& y, double& z, double& vx, double& vy, double& vz) const;
    void drawMissile(Ctx& c, const std::string& weapon, double x, double y, double z, double vx, double vy, double vz, double age, float sc);
    void drawBow(Ctx& c, const Show& s, const Exchange* e, long long who, double t, float sc);
    const Json& projectile(const std::string& weapon) const;
    std::string moveOf(const Exchange& e) const;
    double rnd(std::uint32_t& s) const;
    double phase(const char* k, double d) const;

    Json D_ = Json::object();
    Ctx* textCtx_ = nullptr;
    std::deque<Show> shows_;
    std::vector<Particle> parts_;
    std::vector<Floater> floats_;
    std::vector<Stuck> stuck_;
    std::uint32_t rng_ = 12345;
};

} // namespace game2d
