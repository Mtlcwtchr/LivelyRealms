// LR-362: the ASCII client's map and "why" panel (src/client2d/ascii2d): the frame's text grid is
// exactly w x h glyphs, its colours are palette letters, people win their square, walls block the
// walk, every ground / beast of the content has a glyph, and the mind panel tells the plan and trace.
#include <iostream>
#include <string>

#include "client2d/ascii2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

// a check that names what failed
#define CHECK_MSG(cond, msg)                                 \
    do {                                                     \
        if (!(cond)) std::cerr << "  " << (msg) << "\n";      \
        CHECK(cond);                                         \
    } while (0)

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

const Content& contentA() {
    static const Content c = Content::load(kRoot + "/content/ai");
    return c;
}

World& villageA() {
    static World w = [] {
        Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
        cfg["village_plan"] = true;
        World v = makeTestWorld(contentA(), cfg, 7);
        installAi(v);
        for (int i = 0; i < int(kTicksPerDay / 4); ++i) v.step();   // six hours: goals, plans and traces
        return v;
    }();
    return w;
}

const Json& map2d() {
    static const Json j = loadJsonFile(kRoot + "/content/sprites_2d/map2d.json");
    return j;
}

// Glyphs (UTF-8 code points) in a string.
std::size_t glyphs(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

// The glyph at column `col` of a row.
std::string glyphAt(const std::string& row, int col) {
    int n = -1;
    for (std::size_t i = 0; i < row.size(); ++i) {
        if ((static_cast<unsigned char>(row[i]) & 0xC0) == 0x80) continue;
        if (++n == col) {
            std::size_t e = i + 1;
            while (e < row.size() && (static_cast<unsigned char>(row[e]) & 0xC0) == 0x80) ++e;
            return row.substr(i, e - i);
        }
    }
    return "";
}

const Character* someVillager(const World& w) {
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && !c.under) return &c;
    return nullptr;
}

} // namespace

TEST(lr_client2d_ascii_rules_cover_the_content) {
    const c2::AsciiRules r = c2::AsciiRules::fromJson(map2d());
    for (const std::string& g : c2::groundNames()) {
        CHECK_MSG(r.ground.count(g) == 1, "a ground without a glyph: " + g);
        if (r.ground.count(g)) CHECK(glyphs(r.ground.at(g).glyph) == 1);
    }
    for (const char* e : {"wall", "door", "window"}) CHECK_MSG(r.edges.count(e) == 1, std::string("an edge without a glyph: ") + e);
    // every beast species of the sim has its own letter (no two beasts guessed from one first letter)
    const Json species = loadJsonFile(kRoot + "/content/ai/species.json").value("species", Json::array());
    CHECK(!species.empty());
    for (const Json& sp : species) {
        const std::string id = sp.value("id", std::string());
        CHECK_MSG(r.beasts.count(id) == 1, "a beast without a glyph: " + id);
    }
    // the colours are letters of the palette
    const Json pal = loadJsonFile(kRoot + "/content/sprites_2d/sprites.json").value("pal", Json::object());
    auto inPal = [&](const c2::AsciiGlyph& g) { return pal.contains(std::string(1, g.colour)); };
    for (const auto& [id, g] : r.ground) CHECK_MSG(inPal(g), "ground colour: " + id);
    for (const auto& [id, g] : r.objects) CHECK_MSG(inPal(g), "object colour: " + id);
    for (const auto& [id, g] : r.beasts) CHECK_MSG(inPal(g), "beast colour: " + id);
    for (const auto& [id, g] : r.edges) CHECK_MSG(inPal(g), "edge colour: " + id);
    for (const c2::AsciiGlyph* g : {&r.person, &r.player, &r.dead, &r.beast}) CHECK(inPal(*g) && glyphs(g->glyph) == 1);
    CHECK(r.priPerson > r.priBeast && r.priBeast > r.priThing && r.priThing > r.priEdge && r.priEdge > r.priGround);
}

TEST(lr_client2d_ascii_frame_is_a_grid) {
    World& w = villageA();
    const c2::AsciiRules r = c2::AsciiRules::fromJson(map2d());
    const c2::GroundRules g = c2::GroundRules::fromJson(map2d().value("ground", Json::object()));
    const c2::ViewText t;
    const Character* c = someVillager(w);
    CHECK(c != nullptr);
    if (!c) return;
    for (int s : {1, 2, 4, 8}) {
        const int W = 90, H = 40;
        const Json f = c2::asciiJson(w, t, r, g, int(c->pos.x) - W * s / 2, int(c->pos.y) - H * s / 2, W, H, s);
        const int fw = f["w"], fh = f["h"], x0 = f["x0"], y0 = f["y0"], size = f["size"];
        CHECK(fw >= 1 && fw <= W && fh >= 1 && fh <= H);
        CHECK(x0 >= 0 && y0 >= 0 && x0 + fw * s <= size + s && y0 + fh * s <= size + s);   // never off the map
        CHECK(f["rows"].size() == std::size_t(fh) && f["cols"].size() == std::size_t(fh) && f["pass"].size() == std::size_t(fh));
        for (int i = 0; i < fh; ++i) {
            CHECK(glyphs(f["rows"][i].get<std::string>()) == std::size_t(fw));   // one glyph per square
            CHECK(f["cols"][i].get<std::string>().size() == std::size_t(fw));
            CHECK(f["pass"][i].get<std::string>().size() == std::size_t(fw));
        }
        // every mark lies in the frame; a person's square shows a person (they win their square)
        int people = 0;
        for (const Json& m : f["marks"]) {
            const int mc = m["c"], mr = m["r"];
            CHECK(mc >= 0 && mc < fw && mr >= 0 && mr < fh);
            if (m["k"] == "person") {
                ++people;
                const Character* p = w.character(m["id"].get<EntityId>());
                const std::string gl = glyphAt(f["rows"][mr].get<std::string>(), mc);
                CHECK_MSG(gl == (p && p->body.alive ? r.person.glyph : r.dead.glyph) || gl == r.player.glyph || gl == r.person.glyph,
                          "a person's square shows '" + gl + "'");
            }
        }
        CHECK(people >= 1);   // the villager it is centred on
        for (const Json& l : f["legend"]) CHECK(glyphs(l["g"].get<std::string>()) == 1);
    }
}

TEST(lr_client2d_ascii_walls_block_the_walk) {
    World& w = villageA();
    const c2::AsciiRules r = c2::AsciiRules::fromJson(map2d());
    const c2::GroundRules g = c2::GroundRules::fromJson(map2d().value("ground", Json::object()));
    const c2::ViewText t;
    // the village's built pieces: a window round them at 1 m per character
    const double cm = w.content().build.cellM;
    double x0 = 1e9, y0 = 1e9;
    for (const auto& [id, p] : w.pieces()) x0 = std::min(x0, p.x * cm), y0 = std::min(y0, p.y * cm);
    CHECK(x0 < 1e9);
    const Json f = c2::asciiJson(w, t, r, g, int(x0) - 4, int(y0) - 4, 120, 80, 1);
    const c2::Grid2d grid = c2::buildGrid(w, g, f["x0"], f["y0"], f["w"], f["h"]);
    int walls = 0, blocked = 0;
    for (const c2::Edge2d& e : grid.edges) {
        if (e.z != 0 || e.kind != "wall" || !e.built) continue;
        for (int i = 0; i < e.len; ++i) {
            const int c = (e.axis == 'h' ? e.x + i : e.x) - f["x0"].get<int>(), rr = (e.axis == 'h' ? e.y : e.y + i) - f["y0"].get<int>();
            if (c < 0 || rr < 0 || c >= f["w"].get<int>() || rr >= f["h"].get<int>()) continue;
            ++walls;
            if (f["pass"][rr].get<std::string>()[std::size_t(c)] == '0') ++blocked;
        }
    }
    CHECK(walls > 0);
    CHECK(blocked == walls);
}

TEST(lr_client2d_ascii_mind_tells_why) {
    World& w = villageA();
    const Loc loc = Loc::load(kRoot + "/content/loc");
    c2::ViewText t;
    t.loc = &loc;
    CHECK(c2::mindJson(w, t, EntityId(987654321)).is_null());
    int withTrace = 0, withGoal = 0;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal()) continue;
        const Json m = c2::mindJson(w, t, id, 10);
        CHECK(m.is_object() && m["trace"].is_array() && m["plan"].is_array() && m["queue"].is_array());
        CHECK(m["trace"].size() <= 10);
        int now = 0;
        for (const Json& a : m["plan"]) now += a["now"].get<bool>() ? 1 : 0;
        CHECK(now <= 1);
        for (const Json& e : m["trace"]) CHECK(!e["text"].get<std::string>().empty());
        if (!m["trace"].empty()) ++withTrace;
        if (m.contains("goal")) {
            ++withGoal;
            CHECK(!m["goal"]["name"].get<std::string>().empty());
        }
    }
    CHECK(withTrace > 0);
    CHECK(withGoal > 0);
}
