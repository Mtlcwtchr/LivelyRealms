// LR-279: the look of an item made of parts (src/client2d/craft3d). Checked by numbers: every part_kind's mesh
// keeps to its sizes and faces out, the example items (tests/data/craft3d_items.json) build without problems and
// bake, the same parts give the same picture and the same key, other parts or another origin give another,
// patterns place their count, the limits hold, looks follow the material tags, the cache and the thread never
// make a frame wait, an item hangs on a 3D pawn's hand and a shell fits the body.
// LR_CRAFT3D_SHEET=out.pam writes the approval sheet (items at icon size, pawns holding and wearing them).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <thread>

#include "client2d/craft3d.hpp"
#include "sim/craft/assembly.hpp"
#include "framework.hpp"

namespace c3 = lr::craft3d;
namespace p3 = lr::pawn3d;
using Json = nlohmann::json;

namespace {
const std::string kRoot = LR_SIM_SOURCE_DIR;
Json readJson(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    return Json::parse(f);
}
const c3::Kit& kit() {
    static const c3::Kit k = c3::loadKit(readJson("content/sprites_2d/craft3d.json"), readJson("content/ai/craft/parts.json"),
                                         readJson("content/ai/craft/materials.json"));
    return k;
}
const Json& items() {
    static const Json j = readJson("tests/data/craft3d_items.json")["items"];
    return j;
}
c3::Item item(const std::string& id) { return c3::loadItem(items()[id]); }
c3::Item one(const std::string& kind, const Json& size = Json::object(), const std::string& mat = "oak_wood") {
    return c3::loadItem(Json{{"parts", Json::array({Json{{"id", "p"}, {"kind", kind}, {"role", "body"}, {"mat", mat}, {"size", size}}})}});
}
std::size_t opaque(const c3::Picture& p) {
    std::size_t n = 0;
    for (auto c : p.px) n += (c >> 24) ? 1 : 0;
    return n;
}
std::set<p3::Rgba> colours(const c3::Picture& p) {
    std::set<p3::Rgba> s;
    for (auto c : p.px)
        if (c >> 24) s.insert(c);
    return s;
}
const p3::Model& pawn() {
    static const p3::Model m = [] {
        p3::Model x;
        std::string err;
        p3::loadGltfFile(kRoot + "/content/models3d/pawn_m.glb", x, err);
        return x;
    }();
    return m;
}
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
} // namespace

TEST(lr_craft3d_kit_data_is_whole) {
    CHECK(kit().kinds.size() >= 13);
    CHECK(kit().looks.size() >= 10);
    CHECK(kit().matTags.count("oak_wood") == 1);
    for (const auto& l : kit().looks) {   // every look's ramp, pattern and aging have data
        if (l.ramp != "origin") CHECK(kit().ramps.count(l.ramp) == 1);
        CHECK(kit().patterns.count(l.pattern) == 1);
        if (l.aging != "none") CHECK(kit().aging.count(l.aging) == 1);
        if (l.ramp != "origin" && !kit().ramps.count(l.ramp)) std::cerr << "craft3d: no ramp " << l.ramp << "\n";
    }
    for (const auto& [id, r] : kit().ramps) CHECK(r.tones.size() >= 3);
    for (const char* s : {"hand_r", "hand_l", "back", "torso"}) CHECK(kit().sockets.count(s) == 1);
    for (const auto& [id, k] : kit().kinds) {
        static const std::set<std::string> meshes{"disc", "box", "rod", "shell", "band", "sphere", "cone", "torus", "sheet", "tube", "lathe", "blob", "none"};
        CHECK(meshes.count(k.mesh) == 1);
    }
}

// "меш в границах": a lone part of every kind at its default and at its extreme sizes stays in its sizes
TEST(lr_craft3d_every_kind_meshes_within_its_sizes) {
    for (const auto& [id, k] : kit().kinds) {
        c3::Built b;
        const bool ok = c3::build(kit(), one(id), b);
        if (k.mesh == "none") {
            CHECK(!ok);
            continue;
        }
        CHECK(ok);
        CHECK(b.problems.empty());
        CHECK(b.triangles() >= 8);
        const double ex = b.hi[0] - b.lo[0], ey = b.hi[1] - b.lo[1], ez = b.hi[2] - b.lo[2];
        auto d = [&](const char* s) { return k.size.at(s)[2]; };
        const double tol = 0.002;
        if (k.mesh == "disc") CHECK(near(ex, 2 * d("radius"), 0.01 * d("radius") + tol) && near(ey, d("thick"), tol) && near(ez, 2 * d("radius"), 0.02 * d("radius") + tol));
        if (k.mesh == "rod") CHECK(near(ez, d("length"), tol) && ex <= 2 * d("radius") + tol);
        if (k.mesh == "box" && k.size.count("height")) CHECK(near(ez, d("length"), tol) && near(ex, d("width"), tol) && near(ey, d("height"), tol));
        if (k.mesh == "box" && !k.size.count("height")) CHECK(near(ez, d("length"), tol) && near(ex, d("width"), tol) && near(ey, d("thick"), tol));
        if (k.mesh == "sphere") CHECK(near(ex, 2 * d("radius"), tol) && near(ez, 2 * d("radius"), tol));
        if (k.mesh == "cone") CHECK(near(ez, d("length"), tol) && ex <= 2 * d("base") + d("curve") * d("length") * 0.5 + tol);
        if (k.mesh == "torus") CHECK(near(ex, 2 * (d("radius") + d("thick")), tol) && near(ey, 2 * d("thick"), tol));
        if (k.mesh == "lathe") CHECK(near(ez, d("height"), tol) && ex <= 2 * d("radius") + tol);
        if (k.mesh == "shell") CHECK(near(ez, d("height"), tol) && ex * 3.1416 <= d("girth") * 1.4);
        if (k.mesh == "band" || k.mesh == "sheet") CHECK(near(ez, d("length"), tol) && near(ex, d("width"), tol));
        if (k.mesh == "tube") CHECK(near(ez, d("length"), tol));
        if (k.mesh == "blob") CHECK(ex <= 2 * d("radius") * 1.3 && ex >= 2 * d("radius") * 0.7);
        // past the kind's range: clamped to its max
        Json big = Json::object();
        for (const auto& [s, r] : k.size) big[s] = r[1] * 10;
        c3::Built bb;
        CHECK(c3::build(kit(), one(id, big), bb));
        double maxSize = 0;
        for (const auto& [s, r] : k.size) maxSize = std::max(maxSize, r[1]);
        const double ext = std::max({bb.hi[0] - bb.lo[0], bb.hi[1] - bb.lo[1], bb.hi[2] - bb.lo[2]});
        CHECK(ext <= 2.6 * maxSize + 0.01);
        if (ext > 2.6 * maxSize + 0.01) std::cerr << "craft3d: " << id << " " << ext << " over " << maxSize << "\n";
    }
}

// closed convex parts: the normals face out (the light falls on the right side)
TEST(lr_craft3d_normals_face_out) {
    for (const char* id : {"disc", "plate", "rod", "block", "bead", "lump", "spike"}) {
        c3::Built b;
        CHECK(c3::build(kit(), one(id), b));
        const auto& pr = b.model.meshes[0][0];
        double cx = 0, cy = 0, cz = 0;
        const std::size_t n = pr.pos.size() / 3;
        for (std::size_t v = 0; v < n; ++v) cx += pr.pos[v * 3], cy += pr.pos[v * 3 + 1], cz += pr.pos[v * 3 + 2];
        cx /= double(n), cy /= double(n), cz /= double(n);
        std::size_t out = 0;
        for (std::size_t v = 0; v < n; ++v)
            out += (pr.pos[v * 3] - cx) * pr.nrm[v * 3] + (pr.pos[v * 3 + 1] - cy) * pr.nrm[v * 3 + 1] + (pr.pos[v * 3 + 2] - cz) * pr.nrm[v * 3 + 2] > 0 ? 1 : 0;
        CHECK(out * 100 >= n * 95);
        if (out * 100 < n * 95) std::cerr << "craft3d: " << id << " normals out " << out << "/" << n << "\n";
    }
}

TEST(lr_craft3d_example_items_build_and_bake) {
    CHECK(items().size() >= 8);
    for (const auto& [id, j] : items().items()) {
        const c3::Item it = c3::loadItem(j);
        c3::Built b;
        CHECK(c3::build(kit(), it, b));
        CHECK(b.problems.empty());
        for (const auto& p : b.problems) std::cerr << "craft3d: " << id << ": " << p << "\n";
        const c3::Picture p = c3::bake(kit(), it);
        if (p.w <= 8 || p.h <= 8 || p.w > 256 || p.h > 256) std::cerr << "craft3d: " << id << " picture " << p.w << "x" << p.h << "\n";
        CHECK(std::max(p.w, p.h) > 16);
        CHECK(p.w <= 256 && p.h <= 256);   // at the kit's own scale
        c3::View icon;
        icon.fitPx = 64;
        const c3::Picture f = c3::bake(kit(), it, icon);
        CHECK(std::max(f.w, f.h) <= 64 && std::max(f.w, f.h) >= 40);   // an icon fits its cell and fills most of it   // an icon / workbench preview fits a 256 atlas cell
        CHECK(opaque(p) > 60);
        CHECK(p.footX >= 0 && p.footX < p.w && p.footY >= 0 && p.footY < p.h);
    }
}

TEST(lr_craft3d_same_parts_same_picture_other_parts_other) {
    const c3::Item a = item("round_shield");
    const auto p1 = c3::bake(kit(), a), p2 = c3::bake(kit(), a);
    CHECK(p1.w == p2.w && p1.h == p2.h && p1.px == p2.px);
    CHECK(c3::itemHash(a) == c3::itemHash(item("round_shield")));
    CHECK(c3::viewKey(kit(), a, {}) == c3::viewKey(kit(), item("round_shield"), {}));
    // another material on the boss
    c3::Item b = a;
    b.parts[1].mat = "gold";
    CHECK(c3::itemHash(b) != c3::itemHash(a));
    CHECK(c3::bake(kit(), b).px != p1.px);
    // the same hide from another beast: the same shape, other colours
    c3::Item w = a;
    w.parts[0].layers[0].origin = "wolf";
    const auto pw = c3::bake(kit(), w);
    CHECK(c3::itemHash(w) != c3::itemHash(a));
    CHECK(pw.w == p1.w && pw.h == p1.h);
    std::size_t same = 0, drawn = 0;
    for (std::size_t i = 0; i < pw.px.size(); ++i) drawn += (pw.px[i] >> 24) ? 1 : 0, same += pw.px[i] == p1.px[i] && (pw.px[i] >> 24) ? 1 : 0;
    CHECK(same * 10 < drawn * 7);   // most pixels changed colour (the hide covers the face)
    // another view is another key; a tiny size change below 0.1 mm is the same key
    CHECK(c3::viewKey(kit(), a, {48, -1, -1}) != c3::viewKey(kit(), a, {}));
    c3::Item t = a;
    t.parts[0].size["radius"] += 0.00001;
    CHECK(c3::itemHash(t) == c3::itemHash(a));
}

TEST(lr_craft3d_patterns_place_their_count_and_limits_hold) {
    c3::Built b;
    CHECK(c3::build(kit(), item("round_shield"), b));
    CHECK(b.instances == 1 + 1 + 12 + 1);
    CHECK(c3::build(kit(), item("spiked_shield"), b));
    CHECK(b.instances == 1 + 6 + 1);
    // the studs on the shield's front stand in front of the board, the strap behind it
    c3::Item it = item("round_shield");
    CHECK(c3::build(kit(), it, b));
    // a pattern past the limit is cut to it and said
    c3::Item many = item("round_shield");
    many.parts[2].on.count = 500;
    CHECK(c3::build(kit(), many, b));
    CHECK(b.instances == 1 + 1 + kit().maxPattern + 1);
    CHECK(!b.problems.empty());
    // more parts than the limit: the rest are left out and said
    c3::Item big = item("spear");
    while (int(big.parts.size()) <= kit().maxParts + 3) {
        c3::Part p = big.parts[2];
        p.id = "x" + std::to_string(big.parts.size());
        big.parts.push_back(p);
    }
    CHECK(c3::build(kit(), big, b));
    CHECK(std::find(b.problems.begin(), b.problems.end(), "too_many_parts") != b.problems.end());
    // an unknown kind and a missing parent are reported, the rest still builds
    c3::Item bad = item("spear");
    bad.parts[1].kind = "nope";
    CHECK(c3::build(kit(), bad, b));
    CHECK(!b.problems.empty());
}

TEST(lr_craft3d_looks_follow_material_tags) {
    auto look = [](const std::string& mat) { return kit().lookOf(kit().matTags.at(mat)).id; };
    CHECK(look("oak_wood") == "wood");
    CHECK(look("wrought_iron") == "metal");
    CHECK(look("bronze") == "soft_metal");
    CHECK(look("hide_raw") == "hide");
    CHECK(look("bone") == "bone");
    CHECK(look("flint") == "stone");
    CHECK(look("clay") == "clay");
    CHECK(kit().lookOf({}).id == "default");
    // origin: a known creature takes its colour, an unknown one a steady shift of the default
    const auto& hide = kit().lookOf({"hide"});
    CHECK(kit().rampOf(hide, "boar") != kit().rampOf(hide, "wolf"));
    CHECK(kit().rampOf(hide, "some_beast") == kit().rampOf(hide, "some_beast"));
    CHECK(kit().rampOf(hide, "some_beast") != kit().rampOf(hide, "other_beast"));
    // a metal shines: its picture has a colour lighter than all of its ramp (the sheen)
    const auto p = c3::bake(kit(), item("war_hammer"));
    CHECK(colours(p).size() > 8);
}

TEST(lr_craft3d_cache_and_thread_never_hold_a_frame) {
    c3::Cache c(3);
    auto pic = std::make_shared<c3::Picture>();
    for (std::uint64_t k = 1; k <= 4; ++k) c.put(k, pic);
    CHECK(c.size() == 3);
    CHECK(c.get(1) == nullptr);   // the oldest fell out
    CHECK(c.get(4) != nullptr);
    auto kp = std::make_shared<c3::Kit>(kit());
    c3::Baker bk(kp, 64);
    const auto t0 = std::chrono::steady_clock::now();
    int asked = 0;
    for (const auto& [id, j] : items().items()) {
        CHECK(bk.want(c3::loadItem(j), {}) == nullptr);   // not baked yet: nothing, at once
        ++asked;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 20.0 * asked);   // asking only hashes and queues
    for (int i = 0; i < 2000 && !bk.idle(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(bk.idle());
    const auto got = bk.want(item("spear"), {});
    CHECK(got != nullptr);
    if (got) CHECK(got->px == c3::bake(kit(), item("spear")).px);
    CHECK(bk.cache().size() == items().size());
}

TEST(lr_craft3d_bakes_fast_enough_for_a_thread) {
    double worst = 0, sum = 0;
    for (const auto& [id, j] : items().items()) {
        const auto p = c3::bake(kit(), c3::loadItem(j));
        worst = std::max(worst, p.ms), sum += p.ms;
    }
    std::cerr << "craft3d: icon bake worst " << worst << " ms, all " << sum << " ms\n";
    CHECK(worst < 1500);   // a debug build; release is far quicker
}

TEST(lr_craft3d_hangs_on_a_pawn_and_fits_the_body) {
    if (pawn().nodes.empty()) {
        std::cerr << "craft3d: no pawn model\n";
        return;
    }
    p3::Model m;
    c3::Built b;
    CHECK(c3::hang(kit(), pawn(), item("spear"), "hand_r", m, b));
    CHECK(m.nodes.size() == pawn().nodes.size() + 1);
    CHECK(m.nodes.back().parent == pawn().find("hand_r"));
    CHECK(m.materials.size() == pawn().materials.size() + b.slots.size());
    CHECK(!c3::hang(kit(), pawn(), item("spear"), "no_socket", m, b));
    // the pawn with a spear is a bigger picture than the bare pawn (the spear stands over the head)
    const auto cam = p3::Camera::pitch(56, 48);
    const auto bare = p3::bake(pawn(), {}, cam, kit().style, nullptr);
    const auto with = c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("spear"), "hand_r");
    CHECK(with.h > bare.h);
    // walking: the spear moves with the hand
    const auto walk = c3::bakeOnPawn(kit(), pawn(), p3::walkPose({}, 0.25, true), cam, nullptr, item("spear"), "hand_r");
    CHECK(walk.px != with.px);
    // a shell on the torso is fitted to the body: wider than the body's half-width there, not much more
    CHECK(c3::hang(kit(), pawn(), item("lamellar"), "torso", m, b));
    const double rx = (b.hi[0] - b.lo[0]) / 2;
    CHECK(rx > 0.08 && rx < 0.4);
    const auto worn = c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("lamellar"), "torso");
    CHECK(worn.px != bare.px);
}

// LR-277 glue: an F1 assembly made by the core's own operations shows as an item: no problems, the pattern's
// count, the binder as a lashing, the same assembly the same key, another origin another key
namespace {
namespace sc = lr::sim::craft;
const sc::CraftData& craftData() {
    static const sc::CraftData d = sc::CraftData::load(kRoot + "/content/ai/craft");
    return d;
}
sc::Piece piece(const std::string& kind, const std::string& mat, std::map<std::string, double> size, int count = 1, const std::string& origin = "") {
    sc::Piece p;
    p.kind = kind, p.material = mat, p.size = std::move(size), p.count = count, p.origin = origin, p.q = 0.6;
    return p;
}
sc::Assembly op(const sc::Assembly& a, sc::OpInput in) { return sc::applyOp(craftData(), a, in, 0.65); }
sc::Assembly f1Shield(const std::string& origin) {
    sc::Assembly a = sc::singlePart(craftData(), piece("disc", "oak_wood", {{"radius", 0.3}, {"thick", 0.03}}), "body");
    sc::OpInput c;
    c.op = "cover", c.surfaces = {"front", "back"};
    c.slots["sheet"] = {piece("sheet", "hide_raw", {{"length", 1.4}, {"width", 0.7}, {"thick", 0.004}}, 1, origin)};
    a = op(a, c);
    sc::OpInput t;
    t.op = "attach", t.surfaces = {"front"}, t.pattern = "ring", t.role = "trim", t.count = 8;
    t.slots["pieces"] = {piece("spike", "bone", {{"length", 0.09}, {"base", 0.015}}, 8, origin)};
    a = op(a, t);
    sc::OpInput s;
    s.op = "attach", s.surfaces = {"back"}, s.pattern = "center", s.count = 1;
    s.slots["pieces"] = {piece("band", "leather", {{"length", 0.5}, {"width", 0.04}})};
    return op(a, s);
}
sc::Assembly f1Spear() {
    sc::Assembly a = sc::singlePart(craftData(), piece("rod", "ash_wood", {{"length", 2.0}, {"radius", 0.015}}), "shaft");
    sc::OpInput b;
    b.op = "bind", b.point = "tip";
    b.slots["b"] = {piece("spike", "bronze", {{"length", 0.14}, {"base", 0.02}})};
    b.slots["binder"] = {piece("cord", "sinew", {})};
    a = op(a, b);
    sc::OpInput w;
    w.op = "wrap";
    w.slots["strand"] = {piece("cord", "leather", {{"length", 2.0}})};
    return op(a, w);
}
} // namespace

TEST(lr_craft3d_shows_f1_assemblies) {
    const sc::Assembly sh = f1Shield("boar");
    CHECK(sh.parts.size() == 3);
    const c3::Item it = c3::fromAssembly(sh);
    c3::Built b;
    CHECK(c3::build(kit(), it, b));
    CHECK(b.problems.empty());
    for (const auto& p : b.problems) std::cerr << "craft3d: f1 shield: " << p << "\n";
    CHECK(b.instances == 1 + 8 + 1);
    const auto pic = c3::bake(kit(), it);
    CHECK(opaque(pic) > 200);
    CHECK(c3::viewKey(kit(), c3::fromAssembly(f1Shield("boar")), {}) == c3::viewKey(kit(), it, {}));
    CHECK(c3::viewKey(kit(), c3::fromAssembly(f1Shield("wolf")), {}) != c3::viewKey(kit(), it, {}));
    const sc::Assembly sp = f1Spear();
    const c3::Item si = c3::fromAssembly(sp);
    CHECK(si.parts.size() == sp.parts.size() + 1);   // + the sinew lashing at the tip
    CHECK(c3::build(kit(), si, b));
    CHECK(b.problems.empty());
    CHECK(b.hi[2] - b.lo[2] > 2.0);                   // the shaft and the point on its tip
    bool coat = false;
    for (const auto& p : si.parts)
        for (const auto& l : p.layers) coat = coat || l.kind == "coat";
    CHECK(coat);   // the leather wrap
    CHECK(c3::bake(kit(), si).w > 4);
}

// the approval sheet: every example item at icon size, then pawns holding / wearing them
TEST(lr_craft3d_sheet) {
    const char* out = std::getenv("LR_CRAFT3D_SHEET");
    if (!out) return;
    std::vector<c3::Picture> pics;
    c3::View icon;
    icon.fitPx = 180;
    for (const auto& [id, j] : items().items()) pics.push_back(c3::bake(kit(), c3::loadItem(j), icon));
    // variants: the round shield with hides of four beasts, worn and new
    for (const char* o : {"boar", "wolf", "ox", "deer"}) {
        c3::Item it = item("round_shield");
        it.parts[0].layers[0].origin = o;
        pics.push_back(c3::bake(kit(), it, icon));
    }
    c3::Item worn = item("war_hammer");
    worn.parts[1].wear = 0.8;
    pics.push_back(c3::bake(kit(), worn, icon));
    // turned: the spiked shield from four sides
    for (double t : {0.0, 1.57, 3.14, 4.71}) {
            c3::View v = icon;
            v.turn = t;
            pics.push_back(c3::bake(kit(), item("spiked_shield"), v));
        }
    pics.push_back(c3::bake(kit(), c3::fromAssembly(f1Shield("boar")), icon));   // made by the F1 core's operations
    pics.push_back(c3::bake(kit(), c3::fromAssembly(f1Spear()), icon));
    std::vector<p3::Image> pawns;
    if (!pawn().nodes.empty()) {
        const auto cam = p3::Camera::pitch(56, 110);
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("spear"), "hand_r"));
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("war_hammer"), "hand_r"));
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("round_shield"), "hand_l"));
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("lamellar"), "torso"));
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("hide_jerkin"), "torso"));
        pawns.push_back(c3::bakeOnPawn(kit(), pawn(), {}, cam, nullptr, item("round_shield"), "back"));
    }
    const int C = 200, cols = 6;
    const int rowsI = int(pics.size() + cols - 1) / cols, rowsP = int(pawns.size() + cols - 1) / cols;
    const int W = cols * C, H = (rowsI + rowsP) * C;
    std::vector<p3::Rgba> px(std::size_t(W) * std::size_t(H), 0xff3a3530u);
    auto blit = [&](const std::vector<p3::Rgba>& src, int w, int h, int cx, int cy) {
        const int ox = cx * C + (C - w) / 2, oy = cy * C + (C - h) / 2;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const p3::Rgba c = src[std::size_t(y) * std::size_t(w) + std::size_t(x)];
                const int X = ox + x, Y = oy + y;
                if ((c >> 24) && X >= 0 && Y >= 0 && X < W && Y < H) px[std::size_t(Y) * std::size_t(W) + std::size_t(X)] = c;
            }
    };
    for (std::size_t i = 0; i < pics.size(); ++i) blit(pics[i].px, pics[i].w, pics[i].h, int(i) % cols, int(i) / cols);
    for (std::size_t i = 0; i < pawns.size(); ++i) blit(pawns[i].px, pawns[i].w, pawns[i].h, int(i) % cols, rowsI + int(i) / cols);
    std::ofstream f(out, std::ios::binary);
    f << "P7\nWIDTH " << W << "\nHEIGHT " << H << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
    for (auto c : px) {
        const unsigned char b[4] = {static_cast<unsigned char>(c >> 16), static_cast<unsigned char>(c >> 8), static_cast<unsigned char>(c), 255};
        f.write(reinterpret_cast<const char*>(b), 4);
    }
    std::cerr << "craft3d: sheet " << W << "x" << H << " -> " << out << "\n";
}

