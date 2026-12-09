#pragma once
// LR-303: entering an enclosed space (a house now; cellars, mines and caves of LR-304 later). When the led person
// steps inside, the camera moves closer and stays on the space, the roof comes off (the building counts as open)
// and everything outside the space is darkened. The rules are kept out of the window so the tests can hold them;
// the numbers are data (content/sprites_2d/interior_focus.json).
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::client2d {

struct InteriorCfg {
    bool enabled = true;
    double dark = 0.8;              // how dark the outside gets (0..1, the alpha of the dark)
    float r = 0.03f, g = 0.03f, b = 0.05f;   // the dark's colour
    double fadeS = 0.35;            // the fade in / out, seconds
    int zoom = 3;                   // the zoom inside (the client's integer zoom 1..3), lowered if the space would not fit
    double marginM = 1.5;           // room round the space that must fit the view
    double padM = 0.35;             // the lit area spreads this far past the room's cells (over the walls)
    double wallFaceM = 2.6;         // the north wall's face stands up over this many metres of ground north of it
    double gridM = 0.5;             // the dark's mesh step (its soft edge is one step wide)
};
InteriorCfg loadInteriorCfg(const nlohmann::json& j);

struct Box {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // [x0, x1) x [y0, y1), metres
};
// a ground-floor room as the chunks give it
struct RoomBox {
    long long id = -1, building = -1;
    int z = 0;
    bool enclosed = false;
    Box box;
};
// the space the camera frames: every enclosed ground-floor room of one building
struct Interior {
    long long building = -1;
    std::vector<Box> rooms;
    Box bound;
    bool valid() const { return building >= 0; }
};

// the space at (x, y): the building of the enclosed ground-floor room holding it, all its rooms; none outside
Interior interiorAt(const std::vector<RoomBox>& rooms, double x, double y);

// 1 where the space is seen (its rooms, a pad over the walls, the face of its north wall), else 0
double interiorLit(const Interior& in, const InteriorCfg& cfg, double x, double y);
// the dark's alpha at (x, y) once the focus is full
inline double interiorDark(const Interior& in, const InteriorCfg& cfg, double x, double y) {
    return (1.0 - interiorLit(in, cfg, x, y)) * cfg.dark;
}

// the zoom inside: cfg.zoom, or less while the space plus the margin and the north wall would not fit the view
// (viewW/H in pixels, pxPerM1 = screen pixels a metre at zoom 1); never less than the zoom outside
int interiorZoom(const Interior& in, const InteriorCfg& cfg, int outsideZoom, double viewW, double viewH, double pxPerM1);
// where the camera stands: the space's middle (lifted by half the north wall) when it fits the view (viewWm x viewHm
// metres), else the person, held so the view does not run past the space
void interiorCamera(const Interior& in, const InteriorCfg& cfg, double px, double py, double viewWm, double viewHm, double& cx,
                    double& cy);

// the focus over time: which space is shown and how far it has faded in (0..1)
enum class FocusEvent { None, Enter, Leave };
struct FocusState {
    Interior shown;      // kept while it fades out
    double t = 0;
    bool inside = false;
};
// one step: `here` is the space the person is in (or none); Enter when they step into a space (or another one),
// Leave when they step out
FocusEvent stepFocus(FocusState& s, const Interior& here, double dt, const InteriorCfg& cfg);
inline double focusEase(double t) { return t * t * (3 - 2 * t); }

}   // namespace lr::client2d
