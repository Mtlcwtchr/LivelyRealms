// LR-359: the free camera (view3d.hpp) and the impostor frames of the baked pictures (src/client2d/impostor2d.hpp).
// Checked by numbers: the hemi-octahedral map goes both ways, a camera inside a cell keeps its frame, the frames
// lie close to any view, the tilt keeps the oblique view's scale, and a frame's picture is the thing turned.
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>

#include "../tools/game_2d/native/view3d.hpp"
#include "client2d/decor3d.hpp"
#include "client2d/impostor2d.hpp"
#include "framework.hpp"

namespace im = lr::impostor;
namespace p3 = lr::pawn3d;
namespace d3 = lr::decor3d;

namespace {
constexpr double kDeg = im::kPi / 180;
}

TEST(lr_impostor_octahedral_map_round_trips) {
    double worst = 0;
    for (double p = 2; p <= 90; p += 4)
        for (double a = -180; a < 180; a += 7) {
            double u, v, a2, p2;
            im::encode(a * kDeg, p * kDeg, u, v);
            CHECK(u >= -1 && u <= 1 && v >= -1 && v <= 1);
            im::decode(u, v, a2, p2);
            worst = std::max(worst, im::angleBetween(a * kDeg, p * kDeg, a2, p2));
        }
    CHECK(worst < 1e-6);   // acos near 1: ~1e-8 of rounding
}

TEST(lr_impostor_frames_are_near_and_stable) {
    const im::Grid g{16};
    double worst = 0;
    std::set<int> used;
    for (double p = 25; p <= 80; p += 0.5)
        for (double a = -180; a < 180; a += 0.5) {
            const int f = im::frameOf(g, a * kDeg, p * kDeg);
            CHECK(f >= 0 && f < g.n * g.n);
            used.insert(f);
            double fa, fp;
            im::frameDir(g, f, fa, fp);
            worst = std::max(worst, im::angleBetween(a * kDeg, p * kDeg, fa, fp));
            CHECK_EQ(im::frameOf(g, fa, fp), f);   // a frame's own direction is inside its cell
        }
    std::cerr << "impostor: grid 16, the camera at most " << worst / kDeg << " deg from its frame, " << used.size() << " frames over 25..80 deg\n";
    CHECK(worst < 9.0 * kDeg);
    CHECK(used.size() < 256);
    // a slow turn at the oblique view's pitch: the frame changes in steps, not every degree
    int changes = 0, last = -1;
    for (double a = 0; a < 360; a += 0.25) {
        const int f = im::frameOf(g, a * kDeg, 45 * kDeg);
        changes += last >= 0 && f != last ? 1 : 0;
        last = f;
    }
    std::cerr << "impostor: a full turn at 45 deg passes " << changes << " frames\n";
    CHECK(changes >= 16 && changes <= 64);
}

TEST(lr_impostor_tilt_keeps_the_scale) {
    game2d::View3d v;
    v.oblGround = v.oblHeight = 0.5;   // view3d.json: 16 / 32 and 16 / 32
    v.setFrame(0, 0, 0, 32, 0, 0);
    const double pR = v.pR, pH = v.pH;
    CHECK(std::abs(v.screenPitchDeg() - 45) < 1e-9);
    // the oblique camera rebuilt at its own pitch is the same camera
    p3::Camera c;
    c.pR = v.pR, c.pH = v.pH, c.dR = v.dR, c.dH = v.dH;
    const p3::Camera same = im::atPitch(c, im::screenPitch(c));
    CHECK(std::abs(same.pR - c.pR) < 1e-12 && std::abs(same.pH - c.pH) < 1e-12 && std::abs(same.dR - c.dR) < 1e-12 && std::abs(same.dH - c.dH) < 1e-12);
    // tilting: the scale stays, the ground grows and the height shrinks looking down, within the bounds
    v.freeMove(0, 15);
    v.setFrame(0, 0, 0, 32, 0, 0);
    CHECK(std::abs(v.screenPitchDeg() - 60) < 1e-9);
    CHECK(std::abs(std::hypot(v.pR, v.pH) - std::hypot(pR, pH)) < 1e-12);
    CHECK(v.pR > pR && v.pH < pH);
    v.freeMove(0, 90);
    CHECK(std::abs(v.screenPitchDeg() - v.pitchMaxDeg) < 1e-9);
    v.freeMove(0, -200);
    CHECK(std::abs(v.screenPitchDeg() - v.pitchMinDeg) < 1e-9);
    // the turn is free (not in steps) and the held keys go at their speeds
    v.freeMove(10, 0);
    CHECK(std::abs(v.yaw - 10 * kDeg) < 1e-12 && v.yawTo == v.yaw);
    v.freeHold(1, 1, 0.5);
    CHECK(std::abs(v.yaw - (10 + v.turnDegS * 0.5) * kDeg) < 1e-9);
    CHECK(std::abs(v.screenPitchDeg() - (v.pitchMinDeg + v.tiltDegS * 0.5)) < 1e-9);
    // off: nothing moves
    v.freeCam = false;
    const double y0 = v.yaw;
    v.freeMove(30, 30);
    CHECK(v.yaw == y0);
}

TEST(lr_impostor_pawn_pitch_snaps_in_steps) {
    p3::Camera c = p3::Camera::pitch(47.3, 32);
    const p3::Camera s = im::snapPitch(c, 5);
    CHECK(std::abs(im::screenPitch(s) / kDeg - 45) < 1e-9);
    CHECK(std::abs(std::hypot(s.pR, s.pH) - std::hypot(c.pR, c.pH)) < 1e-12);
    CHECK_EQ(im::snapPitch(p3::Camera::pitch(46.1, 32), 5).pR, s.pR);   // the same step: the same pictures
}

TEST(lr_impostor_frames_turn_the_baked_picture) {
    std::ifstream f(std::string(LR_SIM_SOURCE_DIR) + "/content/sprites_2d/decor3d.json");
    const d3::Kit kit = d3::loadKit(nlohmann::json::parse(f));
    CHECK(kit.impostorGrid >= 4);
    const im::Grid g{kit.impostorGrid};
    p3::Camera now;
    now.pR = now.pH = now.dR = now.dH = 0.5;
    const int f0 = im::frameOf(g, 0, 45 * kDeg), f1 = im::frameOf(g, 90 * kDeg, 45 * kDeg);
    CHECK(f0 != f1);
    const std::uint32_t seed = d3::variantSeed("boulder", 3);
    const d3::Picture a = d3::bake(kit, "boulder", seed, im::frameCamera(g, f0, now));
    const d3::Picture a2 = d3::bake(kit, "boulder", seed, im::frameCamera(g, f0, now));
    const d3::Picture b = d3::bake(kit, "boulder", seed, im::frameCamera(g, f1, now));
    CHECK(a.size > 4 && b.size > 4);
    CHECK(a.px == a2.px);   // one frame, one picture
    CHECK(a.size != b.size || a.px != b.px);   // another side of the stone
}
