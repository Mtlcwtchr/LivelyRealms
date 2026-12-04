// LR-177: the culture themes of the 2D client (src/client2d/theme2d): the colour forms, a theme
// file over the defaults, a theme on a base, the shipped themes complete, and the theme of a
// culture by the culture, by its belt, else the fallback.
#include <filesystem>
#include <fstream>
#include <string>

#include "client2d/theme2d.hpp"
#include "framework.hpp"

namespace c2 = lr::client2d;
using Json = nlohmann::json;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

Json readFile(const std::filesystem::path& p) {
    std::ifstream f(p);
    return Json::parse(f, nullptr, false);
}

std::vector<Json> shippedThemes() {
    std::vector<Json> out;
    for (const auto& e : std::filesystem::directory_iterator(kRoot + "/content/ui/themes"))
        if (e.path().extension() == ".json") out.push_back(readFile(e.path()));
    return out;
}

} // namespace

TEST(lr_client2d_theme_colours) {
    c2::Rgba32 c = 0;
    CHECK(c2::parseColour(Json("#1f1813"), c));
    CHECK_EQ(c, c2::Rgba32(0x1f1813ff));
    CHECK(c2::parseColour(Json("#fff"), c));
    CHECK_EQ(c, c2::Rgba32(0xffffffff));
    CHECK(c2::parseColour(Json("#10203080"), c));
    CHECK_EQ(c, c2::Rgba32(0x10203080));
    CHECK(c2::parseColour(Json("rgba(0,0,0,.22)"), c));
    CHECK_EQ(c, c2::Rgba32(0x00000038));
    CHECK(c2::parseColour(Json("rgba(120, 80, 30, 0.5)"), c));
    CHECK_EQ(c, c2::Rgba32(0x78501e80));
    CHECK(c2::parseColour(Json::array({255, 0, 0, 0.5}), c));
    CHECK_EQ(c, c2::Rgba32(0xff000080));
    CHECK(!c2::parseColour(Json("#12"), c));
    CHECK(!c2::parseColour(Json("blue"), c));
    CHECK(!c2::parseColour(Json(5), c));
}

TEST(lr_client2d_theme_file_and_base) {
    const Json a = {{"kind", "culture_theme"},
                    {"id", "a"},
                    {"belts", {"mediterranean"}},
                    {"colours", {{"panel", "#102030"}, {"acc", "nonsense"}}},
                    {"ornament", {{"scale", 2}, {"rows", {"#.#.", "##"}}, {"colours", {{"#", "#000"}}}}},
                    {"texture", {{"w", 4}, {"h", 4}, {"rects", {{0, 0, 4, 1, "rgba(0,0,0,.5)"}, {0, 0, 0, 1, "#000"}}}}},
                    {"words", {{"house", "ui2d.word.a.house"}}}};
    const c2::Theme2d t = c2::themeFromJson(a);
    CHECK_EQ(t.colour("panel"), c2::Rgba32(0x102030ff));
    CHECK_EQ(t.colour("acc"), c2::Rgba32(0xe8c060ff));   // a bad value keeps the default's
    CHECK_EQ(t.colour("nope", 7u), c2::Rgba32(7));
    CHECK_EQ(t.ornamentW(), 2);                           // ragged rows cut to the shortest
    CHECK_EQ(t.ornamentH(), 2);
    CHECK_EQ(t.ornamentScale, 2);
    CHECK_EQ(t.texture.size(), std::size_t(1));          // an empty rect dropped
    CHECK_EQ(t.words.at("house"), std::string("ui2d.word.a.house"));
    // b on a: a's look, its own colour, its own belts only
    const Json b = {{"kind", "culture_theme"}, {"id", "b"}, {"base", "a"}, {"belts", {"forest"}}, {"colours", {{"bad", "#ff0000"}}}};
    const Json other = {{"id", "edge"}, {"colours", {{"ink", "#fff"}}}};   // not a culture theme
    const c2::ThemeBook book = c2::ThemeBook::make({b, other, a}, Json(), "a");
    CHECK_EQ(book.ids().size(), std::size_t(2));
    const c2::Theme2d* tb = book.find("b");
    CHECK(tb != nullptr);
    CHECK_EQ(tb->colour("panel"), c2::Rgba32(0x102030ff));
    CHECK_EQ(tb->colour("bad"), c2::Rgba32(0xff0000ff));
    CHECK_EQ(tb->ornamentW(), 2);
    CHECK_EQ(tb->belts.size(), std::size_t(1));
    CHECK(book.find("edge") == nullptr);
}

TEST(lr_client2d_theme_shipped) {
    const Json regions = readFile(kRoot + "/content/ai/regional/regions.json");
    const c2::ThemeBook book = c2::ThemeBook::make(shippedThemes(), regions);
    for (const char* id : {"hellenic", "assyrian", "egyptian", "steppe", "northern", "forest"}) {
        const c2::Theme2d* t = book.find(id);
        CHECK(t != nullptr);
        if (!t) continue;
        for (const char* tok : {"panel", "panel2", "ink", "dim", "fd", "fl", "acc", "acc2", "on_acc", "good", "bad", "warn", "magic"})
            CHECK(t->colours.count(tok) == 1);
        CHECK(t->ornamentW() > 0);
        CHECK(!t->headFont.empty());
        CHECK(std::filesystem::exists(kRoot + "/assets/fonts/" + t->labelFont));
        for (const char* w : {"house", "settlement", "ruler", "council", "glory"}) CHECK(t->words.count(w) == 1);
        for (const auto& row : t->ornament)
            for (char ch : row) CHECK(t->ornamentColours.count(ch) == 1 || ch == '.');
    }
    // the Egyptian panel is light, its ink dark: the tokens are the theme's, not the wood's
    CHECK(book.find("egyptian")->colour("panel") == 0xebdfbdffu);
    // by culture's belt; an unknown culture: the fallback (hellenic)
    CHECK_EQ(book.forCulture("polis_hellene")->id, std::string("hellenic"));
    CHECK_EQ(book.forCulture("nile_priest")->id, std::string("egyptian"));
    CHECK_EQ(book.forCulture("steppe_clan")->id, std::string("steppe"));
    CHECK_EQ(book.forCulture("north_folk")->id, std::string("northern"));
    CHECK_EQ(book.forCulture("slav_village")->id, std::string("forest"));
    CHECK_EQ(book.forCulture("no_such_people")->id, std::string("hellenic"));
    CHECK_EQ(book.forCulture("")->id, std::string("hellenic"));
}

// LR-193: a theme's drawn art: the parser, and every shipped theme that names art has a whole
// frame, its parts inside the atlas image, and the widgets the window draws
namespace {
bool pngSize(const std::filesystem::path& p, int& w, int& h) {
    std::ifstream f(p, std::ios::binary);
    unsigned char b[24] = {};
    if (!f.read(reinterpret_cast<char*>(b), 24) || b[1] != 'P' || b[2] != 'N' || b[3] != 'G') return false;
    w = b[16] << 24 | b[17] << 16 | b[18] << 8 | b[19];
    h = b[20] << 24 | b[21] << 16 | b[22] << 8 | b[23];
    return true;
}
} // namespace

TEST(lr_client2d_theme_art) {
    const Json j = {{"image", "x.png"},
                    {"scale", 0},
                    {"frame", {{"corner", 40}, {"top", 30}, {"bottom", 31}, {"left", 29}, {"right", 30}, {"panel", "#102030"}}},
                    {"parts", {{"button", {0, 0, 80, 20}}, {"bad", {0, 0, -1, 4}}, {"short", {1, 2}}}},
                    {"ends", {{"button", 20}, {"neg", -3}}}};
    const c2::ThemeArt a = c2::themeArtFromJson(j);
    CHECK_EQ(a.scale, 1);
    CHECK_EQ(a.band(), 31);
    CHECK(a.panel == 0x102030ffu);
    CHECK(a.has("button") && !a.has("bad") && !a.has("short"));
    CHECK_EQ(a.end("button"), 20);
    CHECK(!a.hasFrame());
    CHECK(a.ends.count("neg") == 0);
    CHECK_EQ(c2::themeArtFromJson(Json::array()).parts.size(), std::size_t(0));

    const Json regions = readFile(kRoot + "/content/ai/regional/regions.json");
    const c2::ThemeBook book = c2::ThemeBook::make(shippedThemes(), regions);
    int withArt = 0;
    for (const std::string& id : book.ids()) {
        const c2::Theme2d* t = book.find(id);
        if (!t || t->art.empty()) continue;
        ++withArt;
        const auto dir = std::filesystem::path(kRoot) / "content/ui/art";
        const c2::ThemeArt art = c2::themeArtFromJson(readFile(dir / (t->art + ".json")));
        CHECK(art.hasFrame());
        int w = 0, h = 0;
        CHECK(pngSize(dir / art.image, w, h));
        for (const auto& [name, b] : art.parts) CHECK(b.x + b.w <= w && b.y + b.h <= h);
        for (const char* n : {"button", "button_lit", "banner", "close", "band"}) CHECK(art.has(n));
        CHECK(art.corner * 2 < 200);   // a window of 200 px still fits its corners
    }
    CHECK(withArt >= 2);
}
