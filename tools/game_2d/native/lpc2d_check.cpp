// LR-175: does native/lpc2d.cpp draw what tools/game_2d/lpc_sheet.py draws? Reads the dump of
// `python tools/game_2d/lpc_sheet.py --dump dump.json` and draws each frame again from the same
// sheets (lpc2d.json root).
//   lpc2d_check <repo root> dump.json   (exit 0: all pixel-equal)
// Build (no SDL): c++ -std=c++20 -O2 -Itools/game_2d -Ithird_party (nlohmann in third_party)
//   tools/game_2d/native/lpc2d_check.cpp tools/game_2d/native/lpc2d.cpp tools/game_2d/native/figure2d.cpp
//   tools/game_2d/native/pixels2d.cpp -o lpc2d_check
#include <cstdio>
#include <fstream>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb/stb_image.h"

#include "native/lpc2d.hpp"

using namespace game2d;

static std::string b64decode(const std::string& in) {
    static const std::string tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int val = 0, bits = -8;
    for (char c : in) {
        const auto p = tbl.find(c);
        if (p == std::string::npos) continue;
        val = (val << 6) + int(p), bits += 6;
        if (bits >= 0) out.push_back(char((val >> bits) & 0xff)), bits -= 8;
    }
    return out;
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: lpc2d_check <repo root> dump.json\n"); return 2; }
    const std::string root = argv[1];
    nlohmann::json lpc, fig, dump;
    std::ifstream(root + "/content/sprites_2d/lpc2d.json") >> lpc;
    std::ifstream(root + "/content/sprites_2d/figures2d.json") >> fig;
    std::ifstream(argv[2]) >> dump;
    setFigureData(fig);
    setLpcData(lpc);
    const std::string dir = root + "/" + lpc.value("root", std::string("assets_local/lpc")) + "/";
    setLpcLoader([dir](const std::string& file, LpcImage& out) {
        int w = 0, h = 0, n = 0;
        unsigned char* d = stbi_load((dir + file).c_str(), &w, &h, &n, 4);
        if (!d) return false;
        out.w = w, out.h = h, out.px.resize(std::size_t(w * h));
        for (int i = 0; i < w * h; ++i)
            out.px[std::size_t(i)] = (Rgba(d[i * 4 + 3]) << 24) | (Rgba(d[i * 4]) << 16) | (Rgba(d[i * 4 + 1]) << 8) | Rgba(d[i * 4 + 2]);
        stbi_image_free(d);
        return true;
    });
    int bad = 0, n = 0;
    for (const auto& d : dump) {
        const auto& s = d["spec"];
        FigureSpec f;
        f.people = s.value("people", ""), f.culture = s.value("culture", ""), f.outfit = s.value("outfit", "");
        f.fem = s.value("fem", false), f.child = s.value("child", false), f.hide = s.value("hide", false), f.v = s.value("v", 0);
        f.tool = s.value("tool", "");
        PawnPose p;
        const auto& ps = d["pose"];
        p.step = ps.value("step", -1), p.work = ps.value("work", 0), p.swing = ps.value("swing", 0);
        p.act = ps.value("act", std::string()), p.frame = ps.value("frame", 0);   // LR-233
        const char side = d["side"].get<std::string>()[0];
        const Pixels g = lpcPixels(f, side, p);
        const std::string want = b64decode(d["rgba"].get<std::string>());
        ++n;
        int diff = 0;
        if (std::size_t(g.size * g.size * 4) != want.size()) diff = 1 << 20;
        else
            for (std::size_t i = 0; i < g.px.size(); ++i) {
                const Rgba c = g.px[i];
                const unsigned char* w = reinterpret_cast<const unsigned char*>(want.data()) + i * 4;
                const bool same = w[3] == 0 ? (c >> 24) == 0
                                            : ((c >> 16) & 255) == w[0] && ((c >> 8) & 255) == w[1] && (c & 255) == w[2] && (c >> 24) == w[3];
                if (!same) ++diff;
            }
        if (diff) {
            ++bad;
            if (bad <= 10) std::printf("DIFF %s/%s/%s fem=%d child=%d side=%c: %d px\n", f.people.c_str(), f.culture.c_str(), f.outfit.c_str(), int(f.fem), int(f.child), side, diff);
        }
    }
    std::printf("%d frames, %d differ\n", n, bad);
    return bad ? 1 : 0;
}
