// LR-303: entering an enclosed space (src/client2d/interior2d): which space the person is in, what is lit, the
// zoom and the camera inside, the fade in and out.
#include <cmath>
#include <fstream>

#include "client2d/interior2d.hpp"
#include "framework.hpp"

namespace c2 = lr::client2d;

namespace {
// a house of two rooms (building 7) and an open porch south of it, a second house (building 9) further east
std::vector<c2::RoomBox> village() {
    return {{1, 7, 0, true, {10, 10, 16, 15}}, {2, 7, 0, true, {16, 10, 19, 15}}, {3, 7, 0, false, {10, 15, 19, 17}},
            {2, 7, 0, true, {16, 10, 19, 15}},   // the same room again, from a neighbouring chunk
            {4, 7, 1, true, {10, 10, 19, 15}},   // the upper storey
            {5, 9, 0, true, {40, 10, 44, 13}}};
}
}   // namespace

TEST(lr_client2d_interior_space_at) {
    const auto v = village();
    const c2::Interior a = c2::interiorAt(v, 12.5, 12.5);
    CHECK_EQ(a.building, 7LL);
    CHECK_EQ(a.rooms.size(), std::size_t(2));   // both ground rooms, the duplicate and the storey left out
    CHECK(a.bound.x0 == 10 && a.bound.y0 == 10 && a.bound.x1 == 19 && a.bound.y1 == 15);
    CHECK_EQ(c2::interiorAt(v, 17.5, 11.5).building, 7LL);   // the other room: the same space
    CHECK(!c2::interiorAt(v, 12.5, 16.0).valid());            // the porch is not enclosed
    CHECK(!c2::interiorAt(v, 30, 12).valid());                // the street
    CHECK(!c2::interiorAt(v, 19.0, 12).valid());              // [x0, x1): the east wall's line is outside
    CHECK_EQ(c2::interiorAt(v, 41, 11).building, 9LL);
}

TEST(lr_client2d_interior_lit_and_dark) {
    const auto v = village();
    c2::InteriorCfg cfg;
    const c2::Interior a = c2::interiorAt(v, 12.5, 12.5);
    CHECK(c2::interiorLit(a, cfg, 12.5, 12.5) == 1.0);
    CHECK(c2::interiorLit(a, cfg, 18.9, 14.9) == 1.0);
    CHECK(c2::interiorLit(a, cfg, 19.2, 12.0) == 1.0);                  // the east wall, under the pad
    CHECK(c2::interiorLit(a, cfg, 19.0 + cfg.padM + 0.01, 12.0) == 0);  // past it
    CHECK(c2::interiorLit(a, cfg, 12.0, 15.0 + cfg.padM + 0.01) == 0);  // the porch is dark
    CHECK(c2::interiorLit(a, cfg, 12.0, 10.0 - cfg.wallFaceM) == 1.0);  // the north wall's face stays lit
    CHECK(c2::interiorLit(a, cfg, 12.0, 10.0 - cfg.padM - cfg.wallFaceM - 0.01) == 0);
    CHECK(c2::interiorLit(a, cfg, 30, 12) == 0);
    CHECK(std::abs(c2::interiorDark(a, cfg, 30, 12) - cfg.dark) < 1e-12);
    CHECK(c2::interiorDark(a, cfg, 12.5, 12.5) == 0);
    // the other house is outside this space
    CHECK(c2::interiorLit(a, cfg, 41, 11) == 0);
}

TEST(lr_client2d_interior_zoom_and_camera) {
    const auto v = village();
    c2::InteriorCfg cfg;
    const c2::Interior a = c2::interiorAt(v, 12.5, 12.5);
    // 1920x1080 view, 32 px a metre at zoom 1: the house (9 x 5 m + margins + wall face) fits at 3
    const int z = c2::interiorZoom(a, cfg, 1, 1920, 1080, 32);
    CHECK_EQ(z, 3);
    const double w = a.bound.x1 - a.bound.x0 + 2 * cfg.marginM, h = a.bound.y1 - a.bound.y0 + 2 * cfg.marginM + cfg.wallFaceM;
    CHECK(w * 32 * z <= 1920 && h * 32 * z <= 1080);
    CHECK_EQ(c2::interiorZoom(a, cfg, 1, 1600, 900, 32), 2);   // 900 px: the house's height does not fit at 3
    // a small view: lowered until it fits, never below the zoom outside
    const int zs = c2::interiorZoom(a, cfg, 1, 800, 450, 32);
    CHECK(zs >= 1 && zs < 3);
    CHECK(w * 32 * zs <= 800 && h * 32 * zs <= 450);
    CHECK_EQ(c2::interiorZoom(a, cfg, 2, 100, 100, 32), 2);
    CHECK_EQ(c2::interiorZoom(a, cfg, 3, 1600, 900, 32), 3);   // never below the zoom outside
    // the camera: the house's middle, lifted by half the wall face, wherever the person is in it
    double cx = 0, cy = 0, cx2 = 0, cy2 = 0;
    c2::interiorCamera(a, cfg, 11, 11, 20, 12, cx, cy);
    c2::interiorCamera(a, cfg, 18, 14, 20, 12, cx2, cy2);
    CHECK(cx == 14.5 && cx2 == cx && cy == cy2);
    CHECK(std::abs(cy - (10 - cfg.wallFaceM + 15) / 2) < 1e-9);
    // a hall bigger than the view: the camera follows the person but never shows past the hall's margin
    c2::Interior hall;
    hall.building = 1, hall.rooms = {{0, 0, 60, 40}}, hall.bound = {0, 0, 60, 40};
    for (double px : {0.5, 30.0, 59.5})
        for (double py : {0.5, 20.0, 39.5}) {
            const double vw = 16, vh = 9;
            c2::interiorCamera(hall, cfg, px, py, vw, vh, cx, cy);
            CHECK(cx - vw / 2 >= -cfg.marginM - 1e-9 && cx + vw / 2 <= 60 + cfg.marginM + 1e-9);
            CHECK(cy - vh / 2 >= -cfg.wallFaceM - cfg.marginM - 1e-9 && cy + vh / 2 <= 40 + cfg.marginM + 1e-9);
            CHECK(std::abs(px - cx) <= vw / 2 && std::abs(py - cy) <= vh / 2);   // the person stays in view
        }
}

TEST(lr_client2d_interior_fade) {
    const auto v = village();
    c2::InteriorCfg cfg;
    cfg.fadeS = 0.4;
    c2::FocusState s;
    const c2::Interior in = c2::interiorAt(v, 12.5, 12.5), out;
    CHECK(c2::stepFocus(s, out, 0.1, cfg) == c2::FocusEvent::None);
    CHECK(s.t == 0 && !s.shown.valid());
    CHECK(c2::stepFocus(s, in, 0.1, cfg) == c2::FocusEvent::Enter);
    CHECK(std::abs(s.t - 0.25) < 1e-9);
    CHECK(c2::stepFocus(s, in, 0.1, cfg) == c2::FocusEvent::None);   // walking between its rooms: no new event
    for (int i = 0; i < 10; ++i) c2::stepFocus(s, in, 0.1, cfg);
    CHECK(s.t == 1.0);
    CHECK(c2::stepFocus(s, out, 0.1, cfg) == c2::FocusEvent::Leave);
    CHECK(s.shown.valid() && s.t < 1.0);   // the space stays shown while it fades
    for (int i = 0; i < 5; ++i) c2::stepFocus(s, out, 0.1, cfg);
    CHECK(s.t == 0 && !s.shown.valid());
    // straight from one house into another: Enter again
    c2::stepFocus(s, in, 0.1, cfg);
    CHECK(c2::stepFocus(s, c2::interiorAt(v, 41, 11), 0.1, cfg) == c2::FocusEvent::Enter);
    CHECK_EQ(s.shown.building, 9LL);
    // fade 0: at once
    cfg.fadeS = 0;
    c2::FocusState q;
    c2::stepFocus(q, in, 0.016, cfg);
    CHECK(q.t == 1.0);
    CHECK(c2::focusEase(0) == 0 && c2::focusEase(1) == 1 && std::abs(c2::focusEase(0.5) - 0.5) < 1e-12);
}

TEST(lr_client2d_interior_config) {
    std::ifstream f(std::string(LR_SIM_SOURCE_DIR) + "/content/sprites_2d/interior_focus.json");
    CHECK(f.good());
    const c2::InteriorCfg c = c2::loadInteriorCfg(nlohmann::json::parse(f));
    CHECK(c.enabled);
    CHECK(c.dark > 0.3 && c.dark <= 1.0);
    CHECK(c.zoom >= 1 && c.zoom <= 3);
    CHECK(c.gridM > 0 && c.gridM <= c.padM * 2 + 1e-9);   // the soft edge is not wider than the pad over the walls
    const c2::InteriorCfg d = c2::loadInteriorCfg(nlohmann::json{{"dark", 5}, {"zoom", 9}, {"grid_m", 0}});
    CHECK(d.dark == 1.0 && d.zoom == 3 && d.gridM == 0.125);
}
