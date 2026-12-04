#pragma once
// LR-177: the culture themes of the 2D client (design "Game v2", gdd/ui/client_2d/design_v2).
//
// A theme is data: content/ui/themes/<id>.json with "kind": "culture_theme" (the folder also
// holds other kinds, e.g. the 3D HUD's "edge", which are skipped). It names its colour tokens
// (panel, panel2, ink, dim, fd, fl, acc, acc2, on_acc, good, bad, warn, magic), the frame's
// thicknesses, the ornament strip as a pixel bitmap (rows of letters and a letter -> colour
// map), the panel's texture (small rects over the panel colour), the heading font, the words
// of the culture as loc keys (house, settlement, ruler, council, glory...) and which cultures
// and belts wear it. "base": <id> starts a theme from another one (the forest stub is the
// hellenic theme until its own design).
//
// The window picks the theme of the led person's culture: the culture named in a theme's
// "cultures", else its belt (content/ai/regional/regions.json cultures.<id>.belt) named in
// a theme's "belts", else the fallback. Headless: only nlohmann/json, tested in lr_sim_tests.

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::client2d {

// 0xRRGGBBAA
using Rgba32 = std::uint32_t;

// "#rgb", "#rrggbb", "#rrggbbaa", "rgba(r, g, b, a)", "rgb(r, g, b)", [r, g, b(, a)] (a 0..1 or 0..255
// in the array when > 1). false when it is none of them.
bool parseColour(const nlohmann::json& v, Rgba32& out);

struct Theme2d {
    std::string id, name;   // name: a loc key
    std::vector<std::string> belts, cultures;
    std::map<std::string, Rgba32> colours;   // the tokens
    // the frame (design px at 1920x1080): outer border, the lit inner line, the dark seam, the drop
    int border = 4, inner = 3, seam = 3, shadow = 8;
    float shadowAlpha = 0.45f;
    // the heading face (a file in assets/fonts) and its letter spacing in em; the label face
    std::string headFont, labelFont = "Tiny5-Regular.ttf";
    float headSpacing = 0.0f;
    // the ornament strip: rows of letters, a colour per letter ('.' too when given), its scale
    std::vector<std::string> ornament;
    std::map<char, Rgba32> ornamentColours;
    int ornamentScale = 3;
    // the panel's texture: a w x h tile of rects, drawn at `scale`
    struct TexRect {
        int x = 0, y = 0, w = 0, h = 0;
        Rgba32 c = 0;
    };
    int texW = 0, texH = 0, texScale = 2;
    std::vector<TexRect> texture;
    std::map<std::string, std::string> words;   // word -> loc key
    // LR-193: the theme's drawn art (content/ui/art/<art>.json + .png; "": none, the frame is drawn
    // from the colours and thicknesses above)
    std::string art;

    // a token, or `fallback` when the theme has none
    Rgba32 colour(const std::string& token, Rgba32 fallback = 0x000000ff) const;
    int ornamentW() const { return ornament.empty() ? 0 : int(ornament.front().size()); }
    int ornamentH() const { return int(ornament.size()); }
};

// LR-193: the drawn UI art of a theme (content/ui/art/<id>.json, made by tools/content_gen/ui_art):
// where each part lies in the atlas image, the 9-slice of the window frame (corner side, band of each
// side), how wide each end of a stretchy plate (button, banner, bar, divider) stays, the panel colour
// under the fill and the art's scale (screen px an art px at the 1920x1080 design).
struct ThemeArt {
    struct Box {
        int x = 0, y = 0, w = 0, h = 0;
    };
    std::string image;
    int scale = 1;
    int corner = 0, top = 0, bottom = 0, left = 0, right = 0;
    Rgba32 panel = 0x000000ff;
    std::map<std::string, Box> parts;
    std::map<std::string, int> ends;
    std::map<std::string, int> mids;      // a middle kept whole (a divider's medallion)
    std::map<std::string, Rgba32> inks;   // the writing's colour on a plate

    bool has(const std::string& part) const { return parts.count(part) != 0; }
    // a full frame: the nine parts and a corner
    bool hasFrame() const;
    int band() const { return std::max(std::max(top, bottom), std::max(left, right)); }
    int end(const std::string& part) const;   // the kept end of a plate (30% of it when not given)
};
ThemeArt themeArtFromJson(const nlohmann::json& j);

// One theme file over `base` (null: the built-in defaults, the "Резной рубеж" wood).
Theme2d themeFromJson(const nlohmann::json& j, const Theme2d* base = nullptr);

class ThemeBook {
public:
    // the theme files (any kind; only "culture_theme" ones are kept), the regions data for the
    // belts of cultures (may be null), the fallback theme id
    static ThemeBook make(const std::vector<nlohmann::json>& files, const nlohmann::json& regions, const std::string& fallback = "hellenic");
    const Theme2d* find(const std::string& id) const;
    // the theme a person of `culture` wears (never null when the book has any theme)
    const Theme2d* forCulture(const std::string& culture) const;
    std::string beltOf(const std::string& culture) const;
    std::vector<std::string> ids() const;   // in the files' order
    bool empty() const { return themes_.empty(); }

private:
    std::vector<Theme2d> themes_;
    std::map<std::string, std::string> beltOfCulture_;
    std::string fallback_;
};

} // namespace lr::client2d
