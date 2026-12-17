#pragma once
// LR-378: helpers the landscape's stages share (hashes, field sampling, polylines). Not public.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "landscape/landscape.hpp"

namespace lr::landscape::detail {

inline std::uint32_t mix32(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}
inline std::uint32_t hash(std::uint32_t seed, std::int32_t a, std::int32_t b, std::uint32_t c = 0) {
    return mix32(mix32(mix32(mix32(seed ^ 0x9e3779b9u) ^ std::uint32_t(a)) ^ std::uint32_t(b) * 0x85ebca6bu) ^ c);
}
inline float unit(std::uint32_t h) { return float(h & 0xFFFFFF) / float(0x1000000); }   // [0, 1)
inline std::uint32_t hashStr(const std::string& s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}

inline float smoothstep(float a, float b, float v) {
    if (b <= a) return v >= b ? 1.f : 0.f;
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float dist(P2 a, P2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Distance from p to segment ab and the share t along it.
inline float segmentDistance(P2 p, P2 a, P2 b, float& t) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    t = len2 > 1e-12f ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.f, 1.f) : 0.f;
    return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

// Bilinear over a per-cell field of an n x n grid with `cell` metres spacing (clamped).
inline float sampleField(const std::vector<float>& f, int n, float cell, P2 p) {
    const float gx = std::clamp(p.x / cell, 0.f, float(n - 1)), gy = std::clamp(p.y / cell, 0.f, float(n - 1));
    const int i = std::min(int(gx), n - 2), j = std::min(int(gy), n - 2);
    const float tx = gx - float(i), ty = gy - float(j);
    auto at = [&](int a, int b) { return f[std::size_t(b) * std::size_t(n) + std::size_t(a)]; };
    return lerp(lerp(at(i, j), at(i + 1, j), tx), lerp(at(i, j + 1), at(i + 1, j + 1), tx), ty);
}

// LR-385: Catmull-Rom over an n x n grid (clamped): smooth across the cells, where bilinear lays a facet on
// each (the ground's shading showed the 4 m grid as angular ridges)
inline float sampleFieldCubic(const std::vector<float>& f, int n, float cell, P2 p) {
    const float gx = std::clamp(p.x / cell, 0.f, float(n - 1)), gy = std::clamp(p.y / cell, 0.f, float(n - 1));
    const int i = std::min(int(gx), n - 2), j = std::min(int(gy), n - 2);
    const float tx = gx - float(i), ty = gy - float(j);
    auto at = [&](int a, int b) {
        a = std::clamp(a, 0, n - 1), b = std::clamp(b, 0, n - 1);
        return f[std::size_t(b) * std::size_t(n) + std::size_t(a)];
    };
    auto cr = [](float p0, float p1, float p2, float p3, float t) {
        return p1 + 0.5f * t * (p2 - p0 + t * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + t * (3.f * (p1 - p2) + p3 - p0)));
    };
    float row[4];
    for (int q = 0; q < 4; ++q) row[q] = cr(at(i - 1, j - 1 + q), at(i, j - 1 + q), at(i + 1, j - 1 + q), at(i + 2, j - 1 + q), tx);
    return cr(row[0], row[1], row[2], row[3], ty);
}

// Box blur of an n x n field, `passes` times (radius 1).
inline void blur(std::vector<float>& f, int n, int passes) {
    std::vector<float> t(f.size());
    for (int p = 0; p < passes; ++p) {
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                float s = 0;
                int c = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        const int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= n || b >= n) continue;
                        s += f[std::size_t(b) * std::size_t(n) + std::size_t(a)];
                        ++c;
                    }
                t[std::size_t(j) * std::size_t(n) + std::size_t(i)] = s / float(c);
            }
        f.swap(t);
    }
}

// fBm 0..1 at a metre position over `scaleM` features.
inline float fbm01(P2 p, float scaleM, int octaves, std::uint32_t seed) {
    return 0.5f + 0.5f * terrain_gen::fbm(double(p.x) / scaleM, double(p.y) / scaleM, octaves, false, seed);
}

// LR-390: a box blur of radius r (cells) over an n x n grid, edges clamped (a running sum: O(n^2) whatever r)
inline void boxBlur(std::vector<float>& f, int n, int r) {
    std::vector<float> tmp(f.size());
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<float>& src = pass == 0 ? f : tmp;
        std::vector<float>& dst = pass == 0 ? tmp : f;
        for (int line = 0; line < n; ++line) {
            auto at = [&](int t) {
                t = std::clamp(t, 0, n - 1);
                return pass == 0 ? std::size_t(line) * std::size_t(n) + std::size_t(t) : std::size_t(t) * std::size_t(n) + std::size_t(line);
            };
            double sum = 0;
            for (int t = -r; t <= r; ++t) sum += src[at(t)];
            for (int t = 0; t < n; ++t) {
                dst[at(t)] = float(sum / double(2 * r + 1));
                sum += src[at(t + r + 1)] - src[at(t - r)];
            }
        }
    }
}

// LR-390: the stands' potential on open land (wood < 1): kept in full where wood is 1, else only in groves
// (where the grove noise is high). World metres `w`.
inline float woodFactor(float groveScaleM, float groveLo, float groveHi, float wood, P2 w, std::uint32_t seed) {
    wood = std::clamp(wood, 0.f, 1.f);
    if (wood >= 1.f) return 1.f;
    const float grove = smoothstep(groveLo, groveHi, fbm01(w, groveScaleM, 3, seed ^ 0x6A0Fu));
    return 1.f - (1.f - wood) * (1.f - grove);
}

} // namespace lr::landscape::detail
