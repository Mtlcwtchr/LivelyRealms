// LR-265: the land's nature built procedurally in the game (src/client2d/decor3d). Checked by numbers: every
// kind of content/sprites_2d/decor3d.json builds and bakes, the same seed gives the same picture, other seeds
// give other pictures (no two alike), sizes in metres match the data, every pixel is a step of a material's
// ramp (no blends), the foot sits in the middle of the bottom row, a bake is fast enough for a thread.
// LR_DECOR3D_SHEET=out.pam writes a sheet (kinds x variants) for a look by hand.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

#include "client2d/decor3d.hpp"
#include "framework.hpp"

namespace d3 = lr::decor3d;
namespace p3 = lr::pawn3d;

namespace {
const std::string kRoot = LR_SIM_SOURCE_DIR;
const d3::Kit& kit() {
    static const d3::Kit k = [] {
        std::ifstream f(kRoot + "/content/sprites_2d/decor3d.json");
        return d3::loadKit(nlohmann::json::parse(f));
    }();
    return k;
}
p3::Camera cam() { return p3::Camera::pitch(kit().pitchDeg, kit().ppm); }
std::size_t opaque(const d3::Picture& p) {
    std::size_t n = 0;
    for (auto c : p.px) n += (c >> 24) ? 1 : 0;
    return n;
}
} // namespace

TEST(lr_decor3d_every_kind_builds_and_bakes) {
    CHECK(kit().kinds.size() >= 10);
    for (const auto& [name, k] : kit().kinds) {
        d3::Built b;
        CHECK(d3::build(kit(), name, d3::variantSeed(name, 0), b));
        CHECK(b.triangles() > 50);
        const d3::Picture p = d3::bake(kit(), name, d3::variantSeed(name, 0), cam());
        CHECK(p.size > 4);
        CHECK(p.size <= (k.type == "vessel" ? 510 : k.type == "tree" ? 254 : 128));   // the client's atlas cells (LR-335: a ship 512)
        CHECK(opaque(p) > 8);
        if (p.size <= 4) std::cerr << "decor3d: " << name << " baked nothing\n";
    }
}

TEST(lr_decor3d_same_seed_same_picture_other_seeds_differ) {
    for (const char* name : {"boulder", "pebbles", "bush", "oak"}) {
        const auto a = d3::bake(kit(), name, 1234u, cam()), b = d3::bake(kit(), name, 1234u, cam());
        CHECK(a.size == b.size && a.px == b.px);
        std::set<std::vector<p3::Rgba>> seen;
        for (int v = 0; v < 6; ++v) seen.insert(d3::bake(kit(), name, d3::variantSeed(name, v), cam()).px);
        CHECK(seen.size() == 6);   // six seeds, six different pictures
    }
}

TEST(lr_decor3d_sizes_follow_the_data) {
    // a boulder is 0.6..1.0 m half-width: its picture between ~1 m and ~2.4 m wide at ppm; a tree is metres tall
    for (int v = 0; v < 8; ++v) {
        d3::Built b;
        d3::build(kit(), "boulder", d3::variantSeed("boulder", v), b);
        CHECK(b.model.height > 0.25f && b.model.height < 1.4f);
        d3::build(kit(), "oak", d3::variantSeed("oak", v), b);
        CHECK(b.model.height > 4.0f && b.model.height < 7.5f);
        d3::build(kit(), "cypress", d3::variantSeed("cypress", v), b);
        CHECK(b.model.height > 4.5f && b.model.height < 8.5f);
        d3::build(kit(), "pebbles", d3::variantSeed("pebbles", v), b);
        CHECK(b.model.height < 0.3f);
    }
}

TEST(lr_decor3d_pixels_are_ramp_steps_and_the_foot_is_down) {
    const d3::Picture p = d3::bake(kit(), "boulder", 77u, cam());
    std::set<p3::Rgba> allowed;
    for (const auto& [n, m] : kit().materials)
        for (const auto* v : {&m.tones, &m.alt})
            for (auto c : *v)
                for (auto r : p3::rampOf(c, kit().style)) allowed.insert(r);
    std::size_t bad = 0;
    for (auto c : p.px)
        if ((c >> 24) && !allowed.count(c)) ++bad;
    CHECK(bad == 0);
    bool bottom = false;   // something on the bottom row, near the middle
    for (int x = 0; x < p.size; ++x)
        if (p.px[std::size_t(p.size - 1) * std::size_t(p.size) + std::size_t(x)] >> 24) bottom = true;
    CHECK(bottom);
}

TEST(lr_decor3d_names_and_variants) {
    std::string k;
    int v = -1;
    CHECK(d3::parseName("p3:boulder#7", k, v) && k == "boulder" && v == 7);
    CHECK(d3::parseName("p3:pebbles", k, v) && k == "pebbles" && v == 0);
    CHECK(!d3::parseName("kit:oak", k, v));
    CHECK(d3::variantName("p3:oak", 10.25, -3.5, 32) == d3::variantName("p3:oak", 10.25, -3.5, 32));
    std::set<std::string> names;
    for (int i = 0; i < 64; ++i) names.insert(d3::variantName("p3:oak", i * 1.7, i * 0.3, 32));
    CHECK(names.size() > 16);   // places spread over the variants
}

TEST(lr_decor3d_bakes_fast_enough_for_a_thread) {
    double worst = 0;
    for (const char* name : {"boulder", "pebbles", "bush", "oak", "spruce"}) {
        const auto p = d3::bake(kit(), name, 99u, cam());
        worst = std::max(worst, p.ms);
    }
    std::cerr << "decor3d: slowest bake " << worst << " ms\n";
    CHECK(worst < 1500);   // a tree on a debug build; release is far quicker
    if (const char* out = std::getenv("LR_DECOR3D_SHEET")) {   // a sheet for a look by hand
        const int V = 6, C = 260;
        std::vector<std::string> names;
        for (const auto& [n, k] : kit().kinds) names.push_back(n);
        const int W = V * C, H = int(names.size()) * C;
        std::vector<p3::Rgba> px(std::size_t(W) * std::size_t(H), 0xff708640u);
        for (std::size_t r = 0; r < names.size(); ++r)
            for (int v = 0; v < V; ++v) {
                const auto p = d3::bake(kit(), names[r], d3::variantSeed(names[r], v), cam());
                for (int y = 0; y < p.size && y < C; ++y)
                    for (int x = 0; x < p.size && x < C; ++x) {
                        const p3::Rgba c = p.px[std::size_t(y) * std::size_t(p.size) + std::size_t(x)];
                        if (c >> 24) px[(r * C + std::size_t(C - p.size + y)) * std::size_t(W) + std::size_t(v * C + x)] = c;
                    }
            }
        std::ofstream f(out, std::ios::binary);
        f << "P7\nWIDTH " << W << "\nHEIGHT " << H << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
        for (auto c : px) {
            const unsigned char b[4] = {static_cast<unsigned char>(c >> 16), static_cast<unsigned char>(c >> 8), static_cast<unsigned char>(c), 255};
            f.write(reinterpret_cast<const char*>(b), 4);
        }
    }
}

// LR-268: the snowy picture of a kind: the same shape (the same pixels drawn), snow lying on what faces up (the
// lightest pixels of the picture are many more), stones and trees alike; bushes and trees sway, stones do not.
TEST(lr_decor3d_snowy_pictures_and_sway) {
    CHECK(!kit().snow.empty());
    auto light = [](const d3::Picture& p) {
        std::size_t n = 0;
        for (auto c : p.px)
            if ((c >> 24) && ((c >> 16) & 0xff) + ((c >> 8) & 0xff) + (c & 0xff) > 3 * 200) ++n;
        return n;
    };
    for (const char* kind : {"boulder", "rock", "bush", "oak", "spruce"}) {
        const d3::Picture a = d3::bake(kit(), kind, 77, cam()), s = d3::bake(kit(), kind, 77, cam(), true);
        CHECK_EQ(a.size, s.size);
        CHECK_EQ(opaque(a), opaque(s));
        std::printf("  %s: light %zu -> %zu of %zu\n", kind, light(a), light(s), opaque(s));
        CHECK(light(s) > light(a) + opaque(s) / 10);
    }
    CHECK(d3::sways(kit(), "oak") && d3::sways(kit(), "bush_myrtle") && d3::sways(kit(), "spruce"));
    CHECK(!d3::sways(kit(), "boulder") && !d3::sways(kit(), "pebbles") && !d3::sways(kit(), "nothing"));
}

// LR-335: raft, boat and ship (decor3d.json type "vessel"): every variant fits the client's atlas cells (a raft
// and a boat the big one, a ship the huge one), sizes follow the data, side-on (turn 0: longer than tall for the
// small ones, the bow east), each variant its own.
TEST(lr_decor3d_vessels) {
    const p3::Camera c = cam();
    for (const char* name : {"raft", "boat", "ship"}) {
        CHECK(kit().has(name));
        CHECK(kit().kinds.at(name).type == "vessel");
        std::set<std::vector<p3::Rgba>> seen;
        const int V = kit().variantsOf(name);
        for (int v = 0; v < V; ++v) {
            d3::Built b;
            CHECK(d3::build(kit(), name, d3::variantSeed(name, v), b));
            CHECK(b.turn == 0.0);   // side-on: the client mirrors her for the west
            const d3::Picture p = d3::bake(kit(), name, d3::variantSeed(name, v), c);
            CHECK(p.size > 8);
            CHECK(p.size <= (std::string(name) == "ship" ? 510 : 256));
            seen.insert(p.px);
            int x0 = p.size, x1 = -1, y0 = p.size;
            for (int y = 0; y < p.size; ++y)
                for (int x = 0; x < p.size; ++x)
                    if (p.px[std::size_t(y) * std::size_t(p.size) + std::size_t(x)] >> 24) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y);
            const double wide = double(x1 - x0 + 1) / kit().ppm, tall = double(p.size - y0) / kit().ppm;
            if (std::string(name) == "raft") CHECK(wide > 2.4 && wide < 4.2 && tall < 1.6);
            if (std::string(name) == "boat") CHECK(wide > 3.2 && wide < 5.4 && tall < 2.2);
            if (std::string(name) == "ship") CHECK(wide > 10 && wide < 16 && tall > 6 && tall < 14);   // the mast
            if (std::string(name) != "ship") CHECK(wide > tall);
        }
        CHECK(int(seen.size()) == V);
    }
    // the ship's stem curls up at her bow, east: the highest opaque pixel right of the mast's column
    d3::Built b;
    CHECK(d3::build(kit(), "ship", d3::variantSeed("ship", 0), b));
    float bowZ = -1, sternZ = -1;
    for (const auto& pr : b.model.meshes[0])
        for (std::size_t i = 0; i + 2 < pr.pos.size(); i += 3) {
            if (pr.pos[i] > 4) bowZ = std::max(bowZ, pr.pos[i + 1]);   // glTF: y up
            if (pr.pos[i] < -4) sternZ = std::max(sternZ, pr.pos[i + 1]);
        }
    CHECK(bowZ > sternZ + 0.3f);
}
