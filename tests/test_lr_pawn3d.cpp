// LR-250: 3D pawns as pixel art (src/client2d/pawn3d). Checked by numbers, no pictures: the models load with
// their rig, the picture has the pawn's size for the camera and ppm, every pixel is a step of a material's ramp
// or a face colour (no blended colours), the silhouette is closed by the outline, the face shows from the front
// and not from the back, clothes hide, the walk moves the hands, the same input gives the same picture.
// LR_PAWN3D_SHEET=out.pam writes a sheet (dirs x frames) for a look by hand; LR-320: LR_PAWN3D_ANIM_SHEET=out.pam
// a sheet of the procedural anims (a row each).
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>

#include "client2d/pawn3d.hpp"
#include "framework.hpp"

namespace p3 = lr::pawn3d;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;
constexpr double kPi = 3.14159265358979323846;

const nlohmann::json& cfg() {
    static const nlohmann::json j = [] {
        std::ifstream f(kRoot + "/content/sprites_2d/pawns3d.json");
        return nlohmann::json::parse(f);
    }();
    return j;
}
const p3::Model& model(const char* id) {
    static std::map<std::string, p3::Model> cache;
    auto it = cache.find(id);
    if (it != cache.end()) return it->second;
    p3::Model m;
    std::string err;
    const bool ok = p3::loadGltfFile(kRoot + "/" + cfg()["models"][id]["file"].get<std::string>(), m, err);
    if (!ok) std::cerr << "pawn3d: " << err << "\n";
    return cache[id] = m;
}
p3::Style style() { return p3::loadStyle(cfg()["style"]); }
p3::FaceKit faces() { return p3::loadFaces(cfg()["faces"]); }
p3::Pose stand() { return p3::walkPose(p3::loadWalk(cfg()["walk"]), 0, false); }

int opaque(const p3::Image& im) {
    int n = 0;
    for (auto p : im.px) n += (p >> 24) ? 1 : 0;
    return n;
}
// rows of opaque pixels: the top and the bottom
void rows(const p3::Image& im, int& top, int& bottom) {
    top = im.h, bottom = -1;
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x)
            if (im.px[std::size_t(y * im.w + x)] >> 24) top = std::min(top, y), bottom = std::max(bottom, y);
}

} // namespace

TEST(lr_pawn3d_models_load_with_their_rig) {
    for (const auto& [id, m] : cfg()["models"].items()) {
        const p3::Model& md = model(id.c_str());
        CHECK(md.triangles() > 1000);
        for (const char* n : {"root", "body", "head", "hand_l", "hand_r", "face_eye_l", "face_eye_r", "face_mouth", "face_head"}) CHECK(md.find(n) >= 0);
        CHECK(md.height > 1.4f && md.height < 2.2f);   // a person in metres
        bool skin = false;
        for (const auto& s : md.materials) skin |= s == m.value("skin", std::string("skin"));
        CHECK(skin);
        CHECK(md.nodes[std::size_t(md.find("head"))].parent == md.find("body"));
        CHECK(md.nodes[std::size_t(md.find("body"))].parent == md.find("root"));
    }
    for (const auto& [sex, id] : cfg()["pick"].items()) CHECK(cfg()["models"].contains(id.get<std::string>()));
}

TEST(lr_pawn3d_gltf_text_and_bad_files) {
    // one triangle, the buffer as a data: URI (3 floats x 3 vertices + 3 u16 indices)
    const std::string g = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
      "nodes":[{"name":"root","children":[1]},{"name":"body","mesh":0,"translation":[0,1,0]}],
      "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
      "materials":[{"name":"skin","pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}}],
      "buffers":[{"byteLength":44,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA="}],
      "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],
      "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    p3::Model m;
    std::string err;
    CHECK(p3::loadGltf(std::vector<std::uint8_t>(g.begin(), g.end()), ".", m, err));
    CHECK(m.triangles() == 1);
    CHECK(std::abs(m.height - 2.0f) < 1e-5f);   // the top vertex at y 1 under a node lifted by 1
    CHECK(m.nodes[1].parent == 0);
    CHECK(((m.meshes[0][0].col[0] << 16) | (m.meshes[0][0].col[1] << 8) | m.meshes[0][0].col[2]) == 0xff0000u);   // baseColorFactor, sRGB
    const std::string bad = "{\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":5}}]}]}";
    CHECK(!p3::loadGltf(std::vector<std::uint8_t>(bad.begin(), bad.end()), ".", m, err));
    CHECK(!err.empty());
    const std::string cut = "glTF\x02\0\0\0";
    CHECK(!p3::loadGltf(std::vector<std::uint8_t>(cut.begin(), cut.end()), ".", m, err));
}

TEST(lr_pawn3d_size_follows_the_camera_and_ppm) {
    const p3::Model& m = model("pawn_f");
    for (double ppm : {24.0, 48.0, 96.0}) {
        const p3::Camera cam = p3::Camera::pitch(56, ppm);
        const p3::Image im = p3::bake(m, stand(), cam, style(), nullptr);
        int top = 0, bottom = 0;
        rows(im, top, bottom);
        // the standing figure: its height on screen is about height * pH * ppm (plus its depth * pR and the outline)
        const double want = m.height * cam.pH * ppm;
        CHECK(bottom - top + 1 >= int(want * 0.85));
        CHECK(bottom - top + 1 <= int(want * 1.35 + 4));
        CHECK(im.footX >= 0 && im.footX < im.w && im.footY >= 0 && im.footY < im.h);
        CHECK(std::abs(bottom - im.footY) <= int(0.25 * ppm) + 3);   // the feet (the hem, the ground) near the foot point
    }
    // a camera more from above: the figure shorter on screen
    const p3::Image low = p3::bake(m, stand(), p3::Camera::pitch(35, 48), style(), nullptr);
    const p3::Image high = p3::bake(m, stand(), p3::Camera::pitch(80, 48), style(), nullptr);
    int t1, b1, t2, b2;
    rows(low, t1, b1), rows(high, t2, b2);
    CHECK(b2 - t2 < b1 - t1);
}

TEST(lr_pawn3d_pixels_are_ramp_steps_and_outlined) {
    const p3::Style st = style();
    const p3::FaceKit fk = faces();
    for (const auto& [id, mj] : cfg()["models"].items()) {
        const p3::Model& m = model(id.c_str());
        for (double turn : {0.0, kPi / 2, kPi, -kPi / 4}) {
            const p3::Camera cam = p3::Camera::pitch(56, 64, turn);
            const p3::GBuffer g = p3::rasterise(m, stand(), cam, st);
            const p3::Image im = p3::bake(m, stand(), cam, st, &fk);
            std::set<p3::Rgba> allowed, lines;
            for (auto a : g.albedo)
                if (a) {
                    const auto r = p3::rampOf(a, st);
                    allowed.insert(r.begin(), r.end());
                    lines.insert(r[4]);
                }
            for (const auto& [ch, c] : fk.palette) allowed.insert(c);
            int bad = 0, open = 0;
            for (int y = 0; y < im.h; ++y)
                for (int x = 0; x < im.w; ++x) {
                    const p3::Rgba p = im.px[std::size_t(y * im.w + x)];
                    if (!(p >> 24)) continue;
                    if (!allowed.count(p)) ++bad;
                    // the outline: a pixel on the silhouette's edge is a line colour (or a face stamp)
                    const bool edge = x == 0 || y == 0 || x == im.w - 1 || y == im.h - 1 || !(im.px[std::size_t(y * im.w + x - 1)] >> 24) ||
                                      !(im.px[std::size_t(y * im.w + x + 1)] >> 24) || !(im.px[std::size_t((y - 1) * im.w + x)] >> 24) ||
                                      !(im.px[std::size_t((y + 1) * im.w + x)] >> 24);
                    if (edge && !lines.count(p)) ++open;
                }
            CHECK(bad == 0);
            CHECK(open == 0);
            // the picture keeps its pad: nothing touches the border
            for (int x = 0; x < im.w; ++x) CHECK(!(im.px[std::size_t(x)] >> 24) && !(im.px[std::size_t((im.h - 1) * im.w + x)] >> 24));
            // light bands: a figure shows at least 3 steps of its skin ramp
            std::set<p3::Rgba> skinSteps;
            int skinMat = -1;
            for (std::size_t i = 0; i < m.materials.size(); ++i)
                if (m.materials[i] == "skin") skinMat = int(i);
            for (std::size_t i = 0; i < g.albedo.size(); ++i)
                if (g.mat[i] == skinMat) skinSteps.insert(im.px[i]);
            CHECK(skinSteps.size() >= 3);
        }
    }
}

TEST(lr_pawn3d_face_from_the_front_not_from_the_back) {
    const p3::Model& m = model("pawn_f");
    const p3::FaceKit fk = faces();
    const p3::Image front = p3::bake(m, stand(), p3::Camera::pitch(56, 64, 0), style(), &fk);
    const p3::Image side = p3::bake(m, stand(), p3::Camera::pitch(56, 64, kPi / 2), style(), &fk);
    const p3::Image back = p3::bake(m, stand(), p3::Camera::pitch(56, 64, kPi), style(), &fk);
    const p3::Image tiny = p3::bake(m, stand(), p3::Camera::pitch(56, fk.minPpm - 1, 0), style(), &fk);
    CHECK(front.faces == 5);   // two brows, two eyes, the mouth
    CHECK(side.faces >= 2 && side.faces <= 4);   // the near eye, brow and the mouth in profile
    CHECK(back.faces == 0);
    CHECK(tiny.faces == 0);
    // the eyes in the upper part of the picture, side by side
    int eyes = 0, top = 0, bottom = 0;
    rows(front, top, bottom);
    for (int y = 0; y < front.h; ++y)
        for (int x = 0; x < front.w; ++x)
            if (front.px[std::size_t(y * front.w + x)] == fk.palette.at('w')) {
                ++eyes;
                CHECK(y < front.footY - (front.footY - top) / 2);   // the upper half of the figure
            }
    CHECK(eyes == 2);   // a catch light in each eye
}

TEST(lr_pawn3d_clothes_hide_and_walk_moves) {
    const p3::Model& m = model("pawn_f");
    const p3::Style st = style();
    const p3::Camera cam = p3::Camera::pitch(56, 48, 0);
    p3::Pose bare = stand();
    for (const auto& h : cfg()["models"]["pawn_f"]["hide_bare"]) bare.hide.insert(h.get<std::string>());
    const p3::GBuffer gd = p3::rasterise(m, stand(), cam, st), gb = p3::rasterise(m, bare, cam, st);
    int linen = -1;
    for (std::size_t i = 0; i < m.materials.size(); ++i)
        if (m.materials[i].rfind("chiton", 0) == 0) linen = int(i);
    CHECK(linen >= 0);
    int dressed = 0, nude = 0;
    for (auto v : gd.mat) dressed += v == linen;
    for (auto v : gb.mat) nude += v == linen;
    CHECK(dressed > 100);
    CHECK(nude == 0);
    // the walk: frames differ, the standing pose never changes, the same input -> the same picture
    const p3::WalkCfg w = p3::loadWalk(cfg()["walk"]);
    const p3::Image a = p3::bake(m, p3::walkPose(w, 0.25, true), cam, st, nullptr);
    const p3::Image b = p3::bake(m, p3::walkPose(w, 0.75, true), cam, st, nullptr);
    const p3::Image c = p3::bake(m, p3::walkPose(w, 0.25, true), cam, st, nullptr);
    CHECK(a.px != b.px);
    CHECK(a.px == c.px && a.w == c.w && a.footX == c.footX);
    const p3::Image s1 = p3::bake(m, p3::walkPose(w, 0.1, false), cam, st, nullptr), s2 = p3::bake(m, p3::walkPose(w, 0.6, false), cam, st, nullptr);
    CHECK(s1.px == s2.px);
    CHECK(opaque(a) > 200);
}

TEST(lr_pawn3d_bake_fits_the_atlas_cell) {
    double used = 0;
    const p3::Image im = p3::bakeFit(model("pawn_f"), stand(), p3::Camera::pitch(56, 200), style(), nullptr, 128, used);
    CHECK(im.w > 0 && im.w <= 128 && im.h <= 128);
    CHECK(used < 200);
    const p3::Image same = p3::bakeFit(model("pawn_f"), stand(), p3::Camera::pitch(56, 32), style(), nullptr, 128, used);
    CHECK(used == 32);
}

TEST(lr_pawn3d_bake_is_cheap_enough_and_sheet) {
    const p3::Model& m = model("pawn_m");
    const p3::FaceKit fk = faces();
    const p3::WalkCfg w = p3::loadWalk(cfg()["walk"]);
    const auto t0 = std::chrono::steady_clock::now();
    const int n = 8;
    for (int i = 0; i < n; ++i) (void)p3::bake(m, p3::walkPose(w, i / 8.0, true), p3::Camera::pitch(56, 48, i * 0.4), style(), &fk);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;
    std::cout << "  pawn3d bake 48 ppm: " << ms << " ms, " << m.triangles() << " triangles\n";
    CHECK(ms < 250);   // debug builds too; the client bakes a few a frame and keeps them
    if (const char* out = std::getenv("LR_PAWN3D_SHEET")) {
        // a sheet: rows = models x (dressed, bare), columns = 8 turns, at LR_PAWN3D_PPM (64)
        const double ppm = std::getenv("LR_PAWN3D_PPM") ? std::atof(std::getenv("LR_PAWN3D_PPM")) : 64;
        std::vector<p3::Image> cells;
        int cw = 0, ch = 0;
        for (const auto& [id, mj] : cfg()["models"].items())
            for (int bare = 0; bare < 2; ++bare)
                for (int d = 0; d < 8; ++d) {
                    p3::Pose ps = p3::walkPose(w, d / 8.0, true);
                    if (bare)
                        for (const auto& h : mj["hide_bare"]) ps.hide.insert(h.get<std::string>());
                    cells.push_back(p3::bake(model(id.c_str()), ps, p3::Camera::pitch(56, ppm, d * kPi / 4), style(), &fk));
                    cw = std::max(cw, cells.back().w), ch = std::max(ch, cells.back().h);
                }
        const int cols = 8, rws = int(cells.size()) / cols, W = cols * cw, H = rws * ch;
        std::ofstream f(out, std::ios::binary);
        f << "P7\nWIDTH " << W << "\nHEIGHT " << H << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
        std::vector<unsigned char> buf(std::size_t(W) * std::size_t(H) * 4, 0);
        for (std::size_t k = 0; k < cells.size(); ++k) {
            const p3::Image& im = cells[k];
            const int ox = int(k % cols) * cw + cw / 2 - im.footX, oy = int(k / cols) * ch + ch - 2 - im.footY;
            for (int y = 0; y < im.h; ++y)
                for (int x = 0; x < im.w; ++x) {
                    const p3::Rgba p = im.px[std::size_t(y * im.w + x)];
                    const int X = ox + x, Y = oy + y;
                    if (!(p >> 24) || X < 0 || Y < 0 || X >= W || Y >= H) continue;
                    unsigned char* q = &buf[(std::size_t(Y) * std::size_t(W) + std::size_t(X)) * 4];
                    q[0] = (p >> 16) & 255, q[1] = (p >> 8) & 255, q[2] = p & 255, q[3] = 255;
                }
        }
        f.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
    }
}

// ---- LR-320: procedural animations (pawns3d.json anims, acts, states, held_props, props) ----------------------
namespace {
const p3::AnimSet& anims() {
    static const p3::AnimSet s = p3::loadAnims(cfg());
    return s;
}
struct Box {
    float lo[3], hi[3];
    float c(int k) const { return (lo[k] + hi[k]) / 2; }
};
Box boxOf(const p3::Model& m, const p3::Pose& p, const std::string& node = "") {
    Box b{};
    CHECK(p3::posedBounds(m, p, node, b.lo, b.hi));
    return b;
}
// the model as the client draws it for an anim: with the anim's own prop in hand
p3::Model armed(const p3::Model& m, const p3::Anim& a) {
    const auto it = anims().props.find(a.prop);
    return it == anims().props.end() ? m : p3::withProp(m, it->second);
}
} // namespace

TEST(lr_pawn3d_anims_cover_every_pose_the_lpc_played) {
    const p3::AnimSet& s = anims();
    CHECK(cfg().value("enabled", false));   // LR-320: the 3D pawns are on by default
    for (const char* a : {"idle", "guard", "lie", "sleep", "fall", "kneel", "sit", "chop", "mine", "dig", "gather", "work", "hammer", "stir",
                          "eat", "drink", "talk", "pray", "cast", "carry", "fish", "dance", "music", "slash", "thrust", "shoot", "hurt"})
        CHECK(s.find(a) != nullptr);
    // every named move of the LPC figures (a fight's blows, a cast, a fall...) and its work moves has a 3D anim
    std::ifstream lf(kRoot + "/content/sprites_2d/lpc2d.json");
    const nlohmann::json lpc = nlohmann::json::parse(lf);
    for (const auto& [mv, v] : lpc["poses"].items())
        if (mv != "stand" && mv != "walk") CHECK(s.find(mv == "work" ? "work" : mv) != nullptr);
    for (const auto& wm : lpc["work_moves"]) CHECK(s.find(wm[1].get<std::string>()) != nullptr);
    for (const auto& [id, a] : s.anims) {
        CHECK(!a.keys.empty());
        CHECK(a.frames >= 1 && a.ms >= 50);
        CHECK(a.prop.empty() || a.prop == "-" || s.props.count(a.prop));
        for (const auto& k : a.keys)
            for (const auto& [n, d] : k.d) CHECK(model("pawn_m").find(n) >= 0);   // keys name real nodes
    }
    for (const auto& [w, an] : s.acts) CHECK(s.find(an) != nullptr);
    for (const auto& [st, an] : s.states) CHECK(s.find(an) != nullptr);
    for (const auto& [w, pr] : s.held) CHECK(s.props.count(pr) == 1);
    for (const auto& [id, pr] : s.props) {
        CHECK(!pr.boxes.empty());
        CHECK(model("pawn_f").find(pr.hand) >= 0);
    }
}

TEST(lr_pawn3d_acts_and_held_things_pick_their_anim_and_prop) {
    const p3::AnimSet& s = anims();
    const std::map<std::string, std::string> want = {
        {"chop_tree", "chop"}, {"fell_oak_tree", "chop"}, {"quarry_stone", "mine"}, {"dig_clay", "dig"}, {"eat_bread", "eat"},
        {"eat_fish_pie", "eat"}, {"grill_and_eat_fish", "eat"}, {"cook_fish", "stir"}, {"catch_fish", "fish"}, {"fish_with_line", "fish"},
        {"drink_from_well", "drink"}, {"pray_at_shrine", "pray"}, {"cast_rain", "cast"}, {"hunt_boar", "shoot"}, {"chat", "talk"},
        {"gather_berries", "gather"}, {"make_spear", "work"}, {"make_fishing_line", "work"}, {"knap_flint_flake", "hammer"},
        {"build_hut", "hammer"}, {"fetch_water", "carry"}, {"dance_together", "dance"}, {"play_flute", "music"}, {"sleep", "sleep"}};
    for (const auto& [act, an] : want) {
        const std::string got = s.actAnim(act, "?");
        if (got != an) std::cerr << "  " << act << " -> " << got << " (want " << an << ")\n";
        CHECK(got == an);
    }
    // whole words only: sit is not in visit, eat not in treat, rest not in arrest
    CHECK(s.actAnim("visit_friend", "?") == "?");
    CHECK(s.actAnim("treat_wound", "?") == "?");
    CHECK(s.actAnim("arrest", "?") == "?");
    CHECK(s.actAnim("", "idle") == "idle");
    CHECK(s.stateAnim("Sleep", "?") == "sleep" && s.stateAnim("Eat", "?") == "eat" && s.stateAnim("Nope", "?") == "?");
    CHECK(s.heldProp("stone_axe") == "axe");
    CHECK(s.heldProp("flint_knife") == "knife");
    CHECK(s.heldProp("composite_bow") == "bow");
    CHECK(s.heldProp("xiphos") == "sword");
    CHECK(s.heldProp("bowl").empty());   // not a bow
    CHECK(s.heldProp("").empty());
}

TEST(lr_pawn3d_anim_keys_blend_and_loop) {
    p3::Anim a;
    a.frames = 4;
    a.hold["head"].drot[0] = -0.1f;
    p3::AnimKey k0, k1;
    k0.t = 0, k0.d["body"].dloc[1] = 0;
    k1.t = 0.5f, k1.d["body"].dloc[1] = 0.1f;
    a.keys = {k0, k1};
    auto y = [&](double u) { return p3::animPose(a, u).d["body"].dloc[1]; };
    CHECK(std::abs(y(0)) < 1e-6f && std::abs(y(0.5) - 0.1f) < 1e-6f);
    CHECK(std::abs(y(0.25) - 0.05f) < 1e-4f);              // cosine: the middle is half way
    CHECK(y(0.1) < 0.05f && y(0.1) > 0);                     // slow out of a key
    CHECK(std::abs(y(0.75) - 0.05f) < 1e-4f);               // a loop goes back to the first key
    CHECK(std::abs(y(1.0) - y(0.0)) < 1e-6f && std::abs(y(1.25) - y(0.25)) < 1e-6f);
    CHECK(std::abs(p3::animPose(a, 0.3).d["head"].drot[0] + 0.1f) < 1e-6f);   // hold on every key
    CHECK(p3::animFrame(a, 0) == 0 && p3::animFrame(a, 0.99) == 3 && p3::animFrame(a, 1.1) == 0);
    a.loop = false;
    CHECK(std::abs(y(0.9) - 0.1f) < 1e-6f && std::abs(y(2) - 0.1f) < 1e-6f);   // once: the last key held
    CHECK(p3::animFrame(a, 5) == 3 && p3::animFrame(a, -1) == 0);
}

TEST(lr_pawn3d_props_hang_on_the_hand) {
    const p3::Model& m = model("pawn_m");
    const p3::Prop& axe = anims().props.at("axe");
    const p3::Model a = p3::withProp(m, axe);
    CHECK(a.nodes.size() == m.nodes.size() + 1);
    CHECK(a.triangles() == m.triangles() + 12 * axe.boxes.size());
    CHECK(std::abs(a.height - m.height) < 1e-6f);   // the size of a person is not the size of a person with an axe
    const int pr = a.find("prop");
    CHECK(pr >= 0 && a.nodes[std::size_t(pr)].parent == a.find("hand_r"));
    CHECK(a.materials.back() == "prop");
    // it moves with the hand
    p3::Pose up;
    up.d["hand_r"].dloc[1] = 0.5f;
    CHECK(boxOf(a, up, "prop").c(1) - boxOf(a, p3::Pose{}, "prop").c(1) > 0.49f);
    p3::Prop none;
    none.hand = "no_such_hand";
    none.boxes.push_back({});
    CHECK(p3::withProp(m, none).nodes.size() == m.nodes.size());
}

TEST(lr_pawn3d_anim_poses_by_numbers) {
    const p3::AnimSet& s = anims();
    for (const char* id : {"pawn_m", "pawn_f"}) {
        const p3::Model& m = model(id);
        // every frame of every anim: the body never under the ground, the hands within reach of the body, a prop
        // no deeper than a spade's bite
        for (const auto& [name, a] : s.anims) {
            const p3::Model am = armed(m, a);
            std::set<std::string> seen;
            for (int f = 0; f < a.frames; ++f) {
                const p3::Pose ps = p3::animPose(a, a.loop ? (f + 0.5) / a.frames : a.frames > 1 ? double(f) / (a.frames - 1) : 0.0);
                const Box body = boxOf(m, ps, "body"), all = boxOf(m, ps);
                if (all.lo[1] < -0.05f) std::cerr << "  " << id << " " << name << " frame " << f << ": under the ground " << all.lo[1] << "\n";
                CHECK(all.lo[1] >= -0.05f);
                for (const char* h : {"hand_l", "hand_r"}) {
                    const Box hb = boxOf(m, ps, h);
                    const double d = std::hypot(hb.c(0) - body.c(0), hb.c(1) - body.c(1), hb.c(2) - body.c(2));
                    if (d > 0.95) std::cerr << "  " << id << " " << name << " frame " << f << ": " << h << " " << d << " m off\n";
                    CHECK(d <= 0.95);
                }
                if (am.find("prop") >= 0) {
                    const float lo = boxOf(am, ps, "prop").lo[1];
                    if (lo < -0.2f) std::cerr << "  " << id << " " << name << " frame " << f << ": the prop under the ground " << lo << "\n";
                    CHECK(lo >= -0.2f);
                }
                char key[64];
                const Box hr = boxOf(m, ps, "hand_r"), hl = boxOf(m, ps, "hand_l"), hd = boxOf(m, ps, "head");
                std::snprintf(key, sizeof key, "%.3f %.3f %.3f %.3f %.3f %.3f %.3f", hr.c(1), hr.c(2), hl.c(1), hl.c(2), body.c(1), body.c(2), hd.c(0));
                seen.insert(key);
            }
            if (a.frames > 1 && name != "sleep") CHECK(seen.size() >= 2);   // an anim of several frames moves
        }
        const Box rest = boxOf(m, p3::animPose(*s.find("idle"), 0));
        const float head = boxOf(m, p3::animPose(*s.find("idle"), 0), "head").hi[1];
        // lying: on the ground, low, long, over the foot point; the fall ends there
        for (const char* l : {"lie", "sleep"}) {
            const Box b = boxOf(m, p3::animPose(*s.find(l), 0.25));
            CHECK(b.lo[1] >= -0.05f && b.lo[1] <= 0.08f);
            CHECK(b.hi[1] < 0.6f);
            CHECK(std::max(b.hi[0] - b.lo[0], b.hi[2] - b.lo[2]) > 0.8f * (rest.hi[1] - rest.lo[1]));   // as long as it stands tall
            CHECK(std::abs(b.c(2)) < 0.35f && std::abs(b.c(0)) < 0.35f);
        }
        const Box fallen = boxOf(m, p3::animPose(*s.find("fall"), 1)), lie = boxOf(m, p3::animPose(*s.find("lie"), 0));
        CHECK(std::abs(fallen.hi[1] - lie.hi[1]) < 0.12f);
        // chop: the axe up over the head, then down in front
        const p3::Anim& chop = *s.find("chop");
        const Box upH = boxOf(m, p3::animPose(chop, 0.2), "hand_r"), hitH = boxOf(m, p3::animPose(chop, 0.7), "hand_r");
        CHECK(upH.c(1) > head - 0.15f);
        CHECK(hitH.c(1) < upH.c(1) - 0.4f && hitH.c(2) > 0.25f);
        // eat: the hand at the mouth; shoot: the bow arm forward; sit and kneel: lower than standing
        const p3::Pose eat = p3::animPose(*s.find("eat"), 0.5);
        const Box mouth = boxOf(m, eat, "nose"), spoon = boxOf(m, eat, "hand_r");
        CHECK(std::hypot(mouth.c(0) - spoon.c(0), mouth.c(1) - spoon.c(1), mouth.c(2) - spoon.c(2)) < 0.3);
        CHECK(boxOf(m, p3::animPose(*s.find("shoot"), 0.5), "hand_l").c(2) > 0.3f);
        for (const char* low : {"sit", "kneel"}) CHECK(boxOf(m, p3::animPose(*s.find(low), 0)).hi[1] < rest.hi[1] - 0.08f);
        // a thrust reaches further forward than the guard
        CHECK(boxOf(m, p3::animPose(*s.find("thrust"), 0.55), "hand_r").c(2) > boxOf(m, p3::animPose(*s.find("guard"), 0), "hand_r").c(2) + 0.2f);
    }
}

TEST(lr_pawn3d_every_anim_bakes_into_an_atlas_cell) {
    const p3::Model& m = model("pawn_f");
    const p3::FaceKit fk = faces();
    for (const auto& [name, a] : anims().anims) {
        const p3::Model am = armed(m, a);
        for (int d = 0; d < 4; ++d) {
            double used = 0;
            const p3::Image im = p3::bakeFit(am, p3::animPose(a, 0.5), p3::Camera::pitch(56, 64, d * kPi / 2), style(), &fk, 128, used);
            CHECK(im.w <= 128 && im.h <= 128 && opaque(im) > 100);
            CHECK(im.footX >= 0 && im.footX < im.w && im.footY >= 0 && im.footY < im.h);
        }
    }
    // LR_PAWN3D_ANIM_SHEET=out.pam: a sheet for a look by hand, a row an anim (its frames at a 3/4 turn)
    if (const char* out = std::getenv("LR_PAWN3D_ANIM_SHEET")) {
        const double ppm = std::getenv("LR_PAWN3D_PPM") ? std::atof(std::getenv("LR_PAWN3D_PPM")) : 64;
        const p3::Model& mm = model("pawn_m");
        int cols = 0;
        std::vector<std::vector<p3::Image>> grid;
        for (const auto& [name, a] : anims().anims) {
            const p3::Model am = armed(mm, a);
            grid.emplace_back();
            for (int f = 0; f < a.frames; ++f)
                grid.back().push_back(p3::bake(am, p3::animPose(a, a.loop ? (f + 0.5) / a.frames : a.frames > 1 ? double(f) / (a.frames - 1) : 0.0),
                                               p3::Camera::pitch(56, ppm, kPi / 4), style(), &fk));
            cols = std::max(cols, a.frames);
        }
        const int cw = int(ppm * 2.2), ch = int(ppm * 2.0), W = cols * cw, H = int(grid.size()) * ch;
        std::vector<unsigned char> buf(std::size_t(W) * std::size_t(H) * 4, 0);
        for (std::size_t r = 0; r < grid.size(); ++r)
            for (std::size_t c = 0; c < grid[r].size(); ++c) {
                const p3::Image& im = grid[r][c];
                const int ox = int(c) * cw + cw / 2 - im.footX, oy = int(r) * ch + ch * 4 / 5 - im.footY;
                for (int y = 0; y < im.h; ++y)
                    for (int x = 0; x < im.w; ++x) {
                        const p3::Rgba p = im.px[std::size_t(y * im.w + x)];
                        const int X = ox + x, Y = oy + y;
                        if (!(p >> 24) || X < 0 || Y < 0 || X >= W || Y >= H) continue;
                        unsigned char* q = &buf[(std::size_t(Y) * std::size_t(W) + std::size_t(X)) * 4];
                        q[0] = (p >> 16) & 255, q[1] = (p >> 8) & 255, q[2] = p & 255, q[3] = 255;
                    }
            }
        std::ofstream f(out, std::ios::binary);
        f << "P7\nWIDTH " << W << "\nHEIGHT " << H << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
        f.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
    }
    // lying seen from the side: wider than tall
    const p3::Image lie = p3::bake(m, p3::animPose(*anims().find("lie"), 0), p3::Camera::pitch(56, 48, kPi / 2), style(), nullptr);
    int top = 0, bottom = 0;
    rows(lie, top, bottom);
    CHECK(lie.w > bottom - top + 1);
}
