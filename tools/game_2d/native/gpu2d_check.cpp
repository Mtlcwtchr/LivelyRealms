// LR-194: headless check of the GPU layer (gpu2d) against SDL's own renderer: the same scene of every
// call the client uses is drawn by both back ends and read back; the pixels must agree.
//   lr_gpu2d_check            (needs a Vulkan device; in the cloud lavapipe:
//                              VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json SDL_VIDEODRIVER=offscreen)
// Exit code 0: agree; 1: differ; 2: no device.
#include "gpu2d_redirect.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

SDL_Texture* checker(SDL_Renderer* r, int n) {
    std::vector<std::uint32_t> px(std::size_t(n * n));
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const bool c = ((x / 4) + (y / 4)) % 2 == 0;
            const std::uint32_t a = std::uint32_t(64 + (x * 191) / std::max(1, n - 1));
            px[std::size_t(y * n + x)] = a << 24 | (c ? 0xe03020u : 0x2040c0u);
        }
    SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n, n);
    SDL_UpdateTexture(t, nullptr, px.data(), n * 4);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
    return t;
}

// Everything the client draws with, on a 256x192 frame.
SDL_Surface* scene(SDL_Renderer* r) {
    SDL_Texture* tex = checker(r, 32);
    SDL_Texture* tex2 = checker(r, 16);
    SDL_SetTextureColorModFloat(tex2, 0.4f, 1.0f, 0.6f);
    SDL_Texture* lm = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 64, 48);
    SDL_SetTextureBlendMode(lm, SDL_BLENDMODE_MOD);
    SDL_SetTextureScaleMode(lm, SDL_SCALEMODE_NEAREST);
    SDL_Texture* rgba = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 32, 32);
    SDL_SetTextureBlendMode(rgba, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(rgba, SDL_SCALEMODE_NEAREST);
    SDL_Surface* out = nullptr;
    G2Rec* rec = nullptr;
    for (int frame = 0; frame < 2; ++frame) {   // twice: the second frame reuses everything
        SDL_SetRenderDrawColor(r, 30, 60, 90, 255);
        SDL_RenderClear(r);
        // texture, mods, flips, sub-rects
        SDL_FRect src{8, 8, 16, 16}, d{4, 4, 48, 48};
        SDL_RenderTexture(r, tex, &src, &d);
        SDL_SetTextureAlphaModFloat(tex, 0.5f);
        d = {56, 4, 48, 48};
        SDL_RenderTextureRotated(r, tex, nullptr, &d, 0.0, nullptr, SDL_FLIP_HORIZONTAL);
        SDL_SetTextureAlphaModFloat(tex, 1.0f);
        d = {108, 4, 48, 48};
        SDL_RenderTextureRotated(r, tex2, nullptr, &d, 90.0, nullptr, SDL_FLIP_NONE);
        // geometry: coloured, textured, wrapping
        // uv start off a texel edge: a pixel centre right on one picks either texel, driver by driver
        const SDL_Vertex v[4] = {{{160, 4}, {1, 0, 0, 1}, {0.01f, 0.01f}}, {{252, 4}, {0, 1, 0, 0.5f}, {2.01f, 0.01f}},
                                 {{252, 60}, {0, 0, 1, 1}, {2.01f, 2.01f}}, {{160, 60}, {1, 1, 1, 1}, {0.01f, 2.01f}}};
        const int idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(r, tex, v, 4, idx, 6);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        const SDL_Vertex c[3] = {{{8, 64}, {1, 1, 0, 0.7f}, {0, 0}}, {{80, 64}, {0, 1, 1, 0.7f}, {0, 0}}, {{8, 120}, {1, 0, 1, 0.7f}, {0, 0}}};
        SDL_RenderGeometry(r, nullptr, c, 3, nullptr, 0);
        // tiled
        d = {88, 64, 72, 56};
        SDL_RenderTextureTiled(r, tex2, nullptr, 1.5f, &d);
        // fills, rects, additive, clip
        SDL_SetRenderDrawColor(r, 250, 200, 40, 160);
        d = {168, 64, 40, 40};
        SDL_RenderFillRect(r, &d);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_ADD);
        SDL_SetRenderDrawColor(r, 60, 60, 200, 200);
        d = {188, 84, 40, 40};
        SDL_RenderFillRect(r, &d);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
        d = {232, 64, 20, 50};
        SDL_RenderRect(r, &d);
        const SDL_Rect clip{0, 128, 60, 30};
        SDL_SetRenderClipRect(r, &clip);
        SDL_SetRenderDrawColor(r, 200, 30, 30, 255);
        d = {20, 124, 80, 60};
        SDL_RenderFillRect(r, &d);
        SDL_SetRenderClipRect(r, nullptr);
        // render to texture, then MOD over the frame (the light map) and BLEND (an RGBA32 target)
        SDL_SetRenderTarget(r, lm);
        SDL_SetRenderDrawColorFloat(r, 0.6f, 0.5f, 0.9f, 1);
        SDL_RenderClear(r);
        SDL_SetTextureBlendMode(tex2, SDL_BLENDMODE_ADD);
        d = {8, 8, 24, 24};
        SDL_RenderTexture(r, tex2, nullptr, &d);
        SDL_SetTextureBlendMode(tex2, SDL_BLENDMODE_BLEND);
        SDL_SetRenderTarget(r, rgba);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
        SDL_SetRenderDrawColor(r, 40, 220, 90, 200);
        d = {4, 4, 20, 12};
        SDL_RenderFillRect(r, &d);
        SDL_SetRenderTarget(r, nullptr);
        d = {120, 128, 128, 60};
        SDL_RenderTexture(r, lm, nullptr, &d);
        d = {64, 132, 48, 48};
        SDL_RenderTexture(r, rgba, nullptr, &d);
        // an update between draws keeps its place
        const std::uint32_t red[4] = {0xffff0000u, 0xffff0000u, 0xffff0000u, 0xffff0000u};
        const SDL_Rect up{0, 0, 2, 2};
        SDL_UpdateTexture(tex2, &up, red, 8);
        SDL_SetTextureColorModFloat(tex2, 1, 1, 1);
        d = {4, 160, 28, 28};
        SDL_RenderTexture(r, tex2, nullptr, &d);
        // a recording (the GPU back end keeps it in frame 0, draws it again shifted in frame 1; SDL draws it anew)
        auto still = [&](float ox, float oy) {
            SDL_SetRenderDrawColor(r, 90, 200, 230, 255);
            d = {ox + 130, oy + 96, 20, 10};
            SDL_RenderFillRect(r, &d);
            d = {ox + 136, oy + 100, 16, 16};
            SDL_RenderTexture(r, tex, nullptr, &d);
        };
        if (frame == 0) {
            if (g2_BeginRecord(r)) {
                still(0, 0);
                rec = g2_EndRecord(r);
            } else still(0, 0);
        } else if (!rec || !g2_DrawRecord(r, rec, 10, 6)) still(10, 6);
        if (frame == 1) out = SDL_RenderReadPixels(r, nullptr);
        SDL_RenderPresent(r);
        SDL_SetTextureColorModFloat(tex2, 0.4f, 1.0f, 0.6f);
    }
    g2_DestroyRecord(rec);
    SDL_DestroyTexture(tex);
    SDL_DestroyTexture(tex2);
    SDL_DestroyTexture(lm);
    SDL_DestroyTexture(rgba);
    return out;
}

SDL_Surface* draw(bool gpu) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "LR_2D_RENDER", gpu ? "gpu" : "sdl", true);
    SDL_Window* w = SDL_CreateWindow("gpu2d_check", 256, 192, SDL_WINDOW_HIDDEN);
    if (!w) return nullptr;
    SDL_Renderer* r = SDL_CreateRenderer(w, nullptr);
    if (!r || (gpu && !g2_IsGpu(r))) {
        std::printf("%s: no renderer (%s)\n", gpu ? "gpu" : "sdl", SDL_GetError());
        if (r) SDL_DestroyRenderer(r);
        SDL_DestroyWindow(w);
        return nullptr;
    }
    std::printf("%s back end: %s\n", gpu ? "gpu" : "sdl", SDL_GetRendererName(r));
    SDL_Surface* s = scene(r);
    SDL_Surface* c = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888) : nullptr;
    if (s) SDL_DestroySurface(s);
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
    return c;
}

}  // namespace

int main(int argc, char** argv) {
    if (!SDL_Init(SDL_INIT_VIDEO)) return std::printf("SDL: %s\n", SDL_GetError()), 2;
    SDL_Surface* a = draw(false);
    SDL_Surface* b = draw(true);
    if (!a || !b) return 2;
    if (argc > 1) {   // lr_gpu2d_check out: both frames as BMP for a look
        SDL_SaveBMP(a, (std::string(argv[1]) + "_sdl.bmp").c_str());
        SDL_SaveBMP(b, (std::string(argv[1]) + "_gpu.bmp").c_str());
    }
    int bad = 0, worst = 0;
    for (int y = 0; y < a->h; ++y)
        for (int x = 0; x < a->w; ++x) {
            const auto pa = static_cast<const std::uint8_t*>(a->pixels) + y * a->pitch + x * 4;
            const auto pb = static_cast<const std::uint8_t*>(b->pixels) + y * b->pitch + x * 4;
            int d = 0;
            for (int k = 0; k < 3; ++k) d = std::max(d, std::abs(int(pa[k]) - int(pb[k])));
            worst = std::max(worst, d);
            if (d > 24) ++bad;   // rasterisation of edges differs by a pixel between drivers
        }
    const double share = double(bad) / double(a->w * a->h);
    std::printf("pixels differing: %d (%.2f%%), worst %d\n", bad, share * 100, worst);
    SDL_DestroySurface(a);
    SDL_DestroySurface(b);
    SDL_Quit();
    return share < 0.01 ? 0 : 1;
}
