// LR-303: entering an enclosed space - see interior2d.hpp.
#include "client2d/interior2d.hpp"

#include <algorithm>
#include <cmath>

namespace lr::client2d {

InteriorCfg loadInteriorCfg(const nlohmann::json& j) {
    InteriorCfg c;
    if (!j.is_object()) return c;
    c.enabled = j.value("enabled", c.enabled);
    c.dark = std::clamp(j.value("dark", c.dark), 0.0, 1.0);
    if (const auto it = j.find("color"); it != j.end() && it->is_array() && it->size() >= 3) {
        c.r = float((*it)[0].get<double>() / 255.0), c.g = float((*it)[1].get<double>() / 255.0), c.b = float((*it)[2].get<double>() / 255.0);
    }
    c.fadeS = std::max(0.0, j.value("fade_s", c.fadeS));
    c.zoom = std::clamp(j.value("zoom", c.zoom), 1, 3);
    c.marginM = std::max(0.0, j.value("margin_m", c.marginM));
    c.padM = std::max(0.0, j.value("pad_m", c.padM));
    c.wallFaceM = std::max(0.0, j.value("wall_face_m", c.wallFaceM));
    c.gridM = std::clamp(j.value("grid_m", c.gridM), 0.125, 2.0);
    return c;
}

namespace {
bool inBox(const Box& b, double x, double y) { return x >= b.x0 && x < b.x1 && y >= b.y0 && y < b.y1; }
}

Interior interiorAt(const std::vector<RoomBox>& rooms, double x, double y) {
    Interior in;
    for (const auto& r : rooms)
        if (r.z == 0 && r.enclosed && r.building >= 0 && inBox(r.box, x, y)) {
            in.building = r.building;
            break;
        }
    if (!in.valid()) return in;
    std::vector<long long> seen;
    in.bound = {1e300, 1e300, -1e300, -1e300};
    for (const auto& r : rooms) {
        if (r.z != 0 || !r.enclosed || r.building != in.building) continue;
        if (r.id >= 0 && std::find(seen.begin(), seen.end(), r.id) != seen.end()) continue;   // a room is in several chunks
        seen.push_back(r.id);
        in.rooms.push_back(r.box);
        in.bound.x0 = std::min(in.bound.x0, r.box.x0), in.bound.y0 = std::min(in.bound.y0, r.box.y0);
        in.bound.x1 = std::max(in.bound.x1, r.box.x1), in.bound.y1 = std::max(in.bound.y1, r.box.y1);
    }
    return in;
}

double interiorLit(const Interior& in, const InteriorCfg& cfg, double x, double y) {
    const double p = cfg.padM;
    for (const Box& b : in.rooms) {
        if (x < b.x0 - p || x >= b.x1 + p) continue;
        if (y >= b.y0 - p && y < b.y1 + p) return 1.0;
        if (y < b.y0 && y >= b.y0 - p - cfg.wallFaceM) return 1.0;   // the north wall's face, standing up over the ground
    }
    return 0.0;
}

int interiorZoom(const Interior& in, const InteriorCfg& cfg, int outsideZoom, double viewW, double viewH, double pxPerM1) {
    const double w = in.bound.x1 - in.bound.x0 + 2 * cfg.marginM, h = in.bound.y1 - in.bound.y0 + 2 * cfg.marginM + cfg.wallFaceM;
    int z = std::max(cfg.zoom, outsideZoom);
    while (z > outsideZoom && (w * pxPerM1 * z > viewW || h * pxPerM1 * z > viewH)) --z;
    return std::clamp(z, 1, 3);
}

void interiorCamera(const Interior& in, const InteriorCfg& cfg, double px, double py, double viewWm, double viewHm, double& cx,
                    double& cy) {
    const Box& b = in.bound;
    const double top = b.y0 - cfg.wallFaceM;   // the space's top on the screen: its north wall's face
    auto axis = [](double lo, double hi, double pos, double view, double margin) {
        if (hi - lo + 2 * margin <= view) return (lo + hi) / 2;
        return std::clamp(pos, lo - margin + view / 2, hi + margin - view / 2);
    };
    cx = axis(b.x0, b.x1, px, viewWm, cfg.marginM);
    cy = axis(top, b.y1, py, viewHm, cfg.marginM);
}

FocusEvent stepFocus(FocusState& s, const Interior& here, double dt, const InteriorCfg& cfg) {
    const double rate = cfg.fadeS > 1e-6 ? dt / cfg.fadeS : 1.0;
    FocusEvent ev = FocusEvent::None;
    if (here.valid()) {
        if (!s.inside || s.shown.building != here.building) ev = FocusEvent::Enter;
        s.inside = true;
        s.shown = here;   // the rooms may change while one is inside (a wall built): keep the newest
        s.t = std::min(1.0, s.t + rate);
    } else {
        if (s.inside) ev = FocusEvent::Leave;
        s.inside = false;
        s.t = std::max(0.0, s.t - rate);
        if (s.t <= 0) s.shown = Interior{};
    }
    return ev;
}

}   // namespace lr::client2d
