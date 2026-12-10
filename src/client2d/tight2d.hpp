#pragma once
// LR-358: a picture's tight outline instead of its whole square (tight-fit, the "cut-out" card of big games).
//
// The baked pictures of the land (decor3d) sit in a square S x S with the foot at the bottom middle; only ~30%
// of that square is solid (a cypress 20%). The GPU still runs the fragment shader over the whole square twice
// (colour, then the depth pass). Here the solid part is described by `kRows` horizontal bands under the first
// solid row: each band keeps the left/right of its solid texels. tree.vert draws each band of its strip that
// wide, so only ~41% of the square is filled and nothing solid is cut.
//
// The numbers go to the GPU as bytes (fractions of S over 255), rounded outwards; the bands' edges in v are
// computed the same way here and in tree.vert (bandEdge), so the cover test below checks exactly what is drawn.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lr::tight2d {

constexpr int kRows = 10;   // the strip of tree.vert has up to 10 rows
constexpr int kPad = 0;     // texels of margin round each band (0: the outward rounding is enough, lr_decor3d_tight_*)

struct Rows {
    bool ok = false;
    std::uint8_t top = 0;                        // the first band's top, a fraction of S (x 255, rounded down)
    std::array<std::uint8_t, 2 * kRows> lr{};    // per band: left (down), right (up), fractions of S (x 255)
    // packed for the vertex attributes: 8 uints (two bands a uint), the last: top | 1 << 8
    std::array<std::uint32_t, 8> pack() const {
        std::array<std::uint32_t, 8> p{};
        if (!ok) return p;
        for (int i = 0; i < 2 * kRows; ++i) p[std::size_t(i / 4)] |= std::uint32_t(lr[std::size_t(i)]) << (8 * (i % 4));
        p[5] = std::uint32_t(top) | 1u << 8;
        return p;
    }
    // the share of the square the bands cover
    double area() const {
        if (!ok) return 1.0;
        const double t = top / 255.0;
        double a = 0;
        for (int r = 0; r < kRows; ++r) a += std::max(0, int(lr[std::size_t(2 * r + 1)]) - int(lr[std::size_t(2 * r)])) / 255.0;
        return a * (1.0 - t) / kRows;
    }
};

// the v of band edge r (0..kRows), as tree.vert computes it
inline double bandEdge(std::uint8_t top, int r) {
    const double t = top / 255.0;
    return t + (1.0 - t) * double(r) / kRows;
}

// `alphaOf(i)` true where texel i (row-major, S x S) is solid
template <class Solid>
Rows rowsOf(int S, Solid&& solid) {
    Rows out;
    if (S <= 0) return out;
    int y0 = S;
    std::vector<int> L(std::size_t(S), S), R(std::size_t(S), -1);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (solid(std::size_t(y) * std::size_t(S) + std::size_t(x))) {
                y0 = std::min(y0, y);
                L[std::size_t(y)] = std::min(L[std::size_t(y)], x), R[std::size_t(y)] = std::max(R[std::size_t(y)], x);
            }
    if (y0 >= S) return out;   // nothing solid: the whole square, as before
    out.top = std::uint8_t(std::max(0, int(std::floor(double(std::max(0, y0 - kPad)) * 255.0 / S))));
    for (int r = 0; r < kRows; ++r) {
        // the texel rows a band touches (its edges in texels, widened by the pad)
        const int ya = std::max(0, int(std::floor(bandEdge(out.top, r) * S)) - kPad);
        const int yb = std::min(S - 1, int(std::ceil(bandEdge(out.top, r + 1) * S)) + kPad);
        int l = S, rr = -1;
        for (int y = ya; y <= yb; ++y) l = std::min(l, L[std::size_t(y)]), rr = std::max(rr, R[std::size_t(y)]);
        if (rr < l) continue;   // an empty band: zero width
        l = std::max(0, l - kPad), rr = std::min(S - 1, rr + kPad);
        out.lr[std::size_t(2 * r)] = std::uint8_t(std::floor(double(l) * 255.0 / S));
        out.lr[std::size_t(2 * r + 1)] = std::uint8_t(std::min(255.0, std::ceil(double(rr + 1) * 255.0 / S)));
    }
    out.ok = true;
    return out;
}

template <class Px>
Rows rowsOfPixels(int S, const std::vector<Px>& px) {
    return rowsOf(S, [&](std::size_t i) { return (px[i] >> 24) != 0; });
}

// --- tree.vert's geometry on the CPU (for the tests): the screen rectangle of band q of a picture drawn at
// (x0, y0) w x h pixels, with the bands' rounding of the shader (no wind). Mirrored: the bands flip in x.
struct Quad {
    double xl = 0, xr = 0, ya = 0, yb = 0;
};
inline Quad bandQuad(const Rows& t, int q, double x0, double y0, double w, double h, bool mirrored) {
    double l = t.lr[std::size_t(2 * q)] / 255.0, r = t.lr[std::size_t(2 * q + 1)] / 255.0;
    if (mirrored) {
        const double m = l;
        l = 1.0 - r, r = 1.0 - m;
    }
    Quad o;
    if (r <= l) return o;
    o.xl = std::floor(x0 + w * l), o.xr = std::ceil(x0 + w * r);
    o.ya = std::round(y0 + h * bandEdge(t.top, q)), o.yb = std::round(y0 + h * bandEdge(t.top, q + 1));
    return o;
}

} // namespace lr::tight2d
