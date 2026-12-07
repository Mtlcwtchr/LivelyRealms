// LR-242: procedural 3D houses, a port of the approved mock-up (gdd/procedural_houses_3d/prototype/index.html)
#include "client2d/build3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <set>
#include <tuple>

namespace lr::build3d {
namespace {

using Json = nlohmann::json;

// ---------------------------------------------------------------- noise (the mock-up's, JS Math.imul semantics)
std::uint32_t imul(std::uint32_t a, std::uint32_t b) { return a * b; }

struct Mulberry {
    std::uint32_t a;
    explicit Mulberry(std::uint32_t s) : a(s) {}
    double operator()() {
        a += 0x6D2B79F5u;
        std::uint32_t t = imul(a ^ (a >> 15), 1u | a);
        t = (t + imul(t ^ (t >> 7), 61u | t)) ^ t;
        return double(t ^ (t >> 14)) / 4294967296.0;
    }
};

Rgb hexRgb(const std::string& s) {
    std::string c = s;
    if (!c.empty() && c[0] == '#') c = c.substr(1);
    if (c.size() < 6) return {128, 128, 128};
    auto h = [&](int i) { return float(std::stoi(c.substr(std::size_t(i), 2), nullptr, 16)); };
    return {h(0), h(2), h(4)};
}
Rgb mixc(const Rgb& a, const Rgb& b, double t) {
    return {float(a.r + (b.r - a.r) * t), float(a.g + (b.g - a.g) * t), float(a.b + (b.b - a.b) * t)};
}
Rgb shc(const Rgb& c, double f) { return {float(c.r * f), float(c.g * f), float(c.b * f)}; }
double clampd(double x, double a, double b) { return std::max(a, std::min(b, x)); }

// ---------------------------------------------------------------- an image to paint (the mock-up's Img)
struct Canvas {
    int w = 0, h = 0;
    std::vector<float> d;   // rgba 0..255
    Canvas(int W, int H) : w(W), h(H), d(std::size_t(W) * std::size_t(H) * 4, 0.0f) {}
    void set(double fx, double fy, const Rgb& c, double a = 1.0) {
        const int x = int(std::floor(fx)), y = int(std::floor(fy));
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        float* p = &d[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4];
        auto cl = [](double v) { return float(std::clamp(std::round(v), 0.0, 255.0)); };
        if (a >= 1) {
            p[0] = cl(c.r), p[1] = cl(c.g), p[2] = cl(c.b), p[3] = 255;
            return;
        }
        if (p[3] < 255) {
            p[0] = cl(c.r), p[1] = cl(c.g), p[2] = cl(c.b), p[3] = std::max(p[3], cl(a * 255));
        } else {
            p[0] = cl(p[0] + (c.r - p[0]) * a), p[1] = cl(p[1] + (c.g - p[1]) * a), p[2] = cl(p[2] + (c.b - p[2]) * a);
        }
    }
    void rect(int x, int y, int W, int H, const Rgb& c, double a = 1.0) {
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) set(x + i, y + j, c, a);
    }
    void fill(const Rgb& c) { rect(0, 0, w, h, c); }
};

// ---------------------------------------------------------------- the walls' paint
void paintStone(Canvas& img, int x0, int y0, int w, int h, const Rgb& c, int s, int rowH) {
    int y = 0, r = 0;
    while (y < h) {
        const int rh = rowH + int(std::floor(hash2(r, 5, s) * 6));
        int x = -int(std::floor(hash2(r, 6, s) * 14));
        while (x < w) {
            const int bw = 12 + int(std::floor(hash2(r, x + 99, s) * 18));
            const double tone = 0.78 + hash2(x, r, s + 9) * 0.4;
            for (int yy = 0; yy < rh; ++yy)
                for (int xx = 0; xx < bw; ++xx) {
                    const int X = x + xx, Y = y + yy;
                    if (X < 0 || X >= w || Y >= h) continue;
                    double f = tone * (0.92 + 0.16 * vnoise(X * 0.3, Y * 0.3, s));
                    if (xx == 0 || yy == rh - 1) f *= 0.45;
                    else if (yy == 0 || xx == 1) f *= 1.18;
                    img.set(x0 + X, y0 + Y, shc(c, f));
                }
            x += bw;
        }
        y += rh;
        ++r;
    }
}

void paintWallBase(Canvas& img, const std::string& type, const Rgb& c, int s) {
    const int w = img.w, h = img.h;
    if (type == "plank") {
        const int bw = 6;
        for (int x = 0; x < w; ++x) {
            const int b = x / bw;
            const double tone = 0.8 + hash2(b, 0, s) * 0.4;
            const int cut = int(std::floor(hash2(b, 1, s) * h * 0.7 + h * 0.1));
            for (int y = 0; y < h; ++y) {
                double f = tone * (0.9 + 0.2 * vnoise(x * 0.4, y * 0.06, s + b));
                const int m = x % bw;
                if (m == 0) f *= 0.5;
                else if (m == 1) f *= 1.1;
                if (std::abs(y - cut) < 1) f *= 0.6;
                f *= 0.94 + vnoise(x * 1.2, y * 0.12, s + b * 3) * 0.1;
                img.set(x, y, shc(c, f));
            }
        }
    } else if (type == "log") {
        const int rh = 9;
        static const double prof[9] = {1.18, 1.08, 1, 0.95, 0.9, 0.86, 0.8, 0.66, 0.45};
        for (int y = 0; y < h; ++y) {
            const int r = y / rh, yy = y % rh;
            const double rt = 0.9 + hash2(r, 3, s) * 0.2;
            for (int x = 0; x < w; ++x) {
                double f = prof[yy] * rt * (0.88 + 0.24 * vnoise(x * 0.13 + r * 9, r * 2.3, s));
                const int e = std::min(x, w - 1 - x);
                if (e < 6) f = (1.1 + std::sin((e + (yy - 4) * 0.5) * 1.6) * 0.12) * (std::abs(yy - 4) < 4 ? 1 : 0.65);
                img.set(x, y, shc(c, f));
            }
        }
    } else if (type == "stone") {
        paintStone(img, 0, 0, w, h, c, s, 9);
    } else if (type == "mud") {
        const int rh = 7;
        for (int y = 0; y < h; ++y) {
            const int r = y / rh;
            for (int x = 0; x < w; ++x) {
                const int bx = (x + (r % 2) * 8) / 16;
                double f = 0.9 + hash2(bx, r, s) * 0.18 + (fbm(x * 0.05, y * 0.05, s) - 0.5) * 0.25;
                if (y % rh == 0 || (x + (r % 2) * 8) % 16 == 0) f *= 0.9;
                img.set(x, y, shc(c, f));
            }
        }
    } else if (type == "plaster") {   // the inside of a wall: a plain wash
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) img.set(x, y, shc(c, 0.95 + fbm(x * 0.04, y * 0.04, s) * 0.1));
    } else {   // daub
        const Rgb c2 = hexRgb("#a89a7e");
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double n = fbm(x * 0.05, y * 0.05, s);
                const double f = 0.92 + n * 0.16 + (hash2(x, y, s) - 0.5) * 0.07;
                img.set(x, y, shc(mixc(c, c2, clampd((n - 0.55) * 3, 0, 1) * 0.45), f));
            }
        Mulberry R(std::uint32_t(s + 5));
        for (int i = 0; i < 7; ++i) {
            double x = R() * w, y = R() * h * 0.8;
            const double a = R() * 6.28;
            const double dx = std::cos(a), dy = std::abs(std::sin(a)) + 0.2;
            const double n = 20 + R() * 40;
            for (int k = 0; k < n; ++k) {
                img.set(x, y, {70, 60, 48}, 0.55);
                x += dx + (R() - 0.5) * 0.8;
                y += dy + (R() - 0.5) * 0.5;
            }
        }
    }
}

struct WallPaint {
    std::string type;
    Rgb col, base, trim, door, shut;
    bool shutters = false, outer = true;
    double age = 0.3, moss = 0.2;
    int seed = 1;
};
// an opening at (u, v) of the face: x = (u - minU) * ppm, y = (maxV - v) * ppm
void paintOpening(Canvas& img, double minU, double maxV, int ppm, const Opening& o, const WallPaint& sp) {
    auto X = [&](double u) { return int(std::lround((u - minU) * ppm)); };
    auto Y = [&](double v) { return int(std::lround((maxV - v) * ppm)); };
    const Rgb trim = sp.trim;
    const int x0 = X(o.u - o.w / 2), x1 = X(o.u + o.w / 2), y0 = Y(o.v + o.h), y1 = Y(o.v), W = x1 - x0, H = y1 - y0;
    if (W <= 0 || H <= 0) return;
    if (o.kind == 1) {
        if (sp.shutters && sp.outer) {
            const int sw = std::max(3, int(std::lround(W * 0.5)));
            for (const int sx : {x0 - sw - 1, x1 + 1})
                for (int j = 0; j < H; ++j)
                    for (int i = 0; i < sw; ++i) img.set(sx + i, y0 + j, shc(sp.shut, (i % 3 == 0 ? 0.8 : 1) * (0.9 + 0.2 * hash2(i, j, 3))));
        }
        img.rect(x0 - 2, y0 - 2, W + 4, H + 4, trim);
        const Rgb g0 = hexRgb("#3a4a5a"), g1 = hexRgb("#161c26"), gl = hexRgb("#7f98ae");
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) img.set(x0 + i, y0 + j, (i + j == int(W * 0.6)) ? gl : mixc(g0, g1, double(j) / H));
        img.rect(x0 + W / 2, y0, 1, H, trim);
        img.rect(x0, y0 + H / 2, W, 1, trim);
        img.rect(x0 - 3, y1 + 2, W + 6, 2, shc(trim, 1.5));
        img.rect(x0 - 3, y0 - 4, W + 6, 2, shc(trim, 0.7));
        if (sp.outer)
            for (int j = 0; j < int(std::lround(0.8 * ppm)); ++j) img.set(x0 + W * 0.3 + ((j * 7) % 5), y1 + 4 + j, {40, 34, 26}, 0.14 * (1 - j / 26.0));
    } else {
        img.rect(x0 - 3, y0 - 3, W + 6, H + 3, trim);
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) img.set(x0 + i, y0 + j, shc(sp.door, (i % 4 == 0 ? 0.72 : 1) * (0.88 + 0.24 * hash2(i >> 2, j >> 3, 11))));
        img.rect(x0, y0 + int(H * 0.35), W, 1, shc(sp.door, 0.55));
        img.rect(x0, y0 + int(H * 0.72), W, 1, shc(sp.door, 0.55));
        if (sp.outer) img.rect(x1 - 4, y0 + H / 2, 2, 3, {200, 170, 90});
        img.rect(x0 - 4, y1 - 2, W + 8, 3, {120, 116, 104});
    }
}
// the wall's face: v = 0 at the ground (the base), the image's bottom row at v = maxV - h / ppm
void paintWall(Canvas& img, double minU, double maxV, int ppm, double band, const WallPaint& sp, const std::vector<Opening>& openings) {
    const int s = sp.seed, w = img.w, h = img.h;
    paintWallBase(img, sp.type, sp.col, s);
    auto vAt = [&](int y) { return maxV - (y + 0.5) / ppm; };   // height above the ground of a row
    if (sp.outer && sp.type != "stone" && sp.type != "mud") {   // the plinth's stones up to `band`
        const int yb = std::clamp(int(std::lround((maxV - band) * ppm)), 0, h);
        if (yb < h) paintStone(img, 0, yb, w, h - yb, sp.base, s + 3, 8);
    }
    if (sp.outer)
        for (int y = 0; y < h; ++y) {
            const double vh = std::max(0.0, vAt(y));
            for (int x = 0; x < w; ++x) {
                if (vh < 0.8) {
                    const double a = std::pow(1 - vh / 0.8, 1.4) * 0.6 * sp.age * (0.6 + 0.8 * vnoise(x * 0.08, y * 0.2, s + 4));
                    if (a > 0.02) img.set(x, y, {58, 44, 30}, std::min(1.0, a));
                }
                if (sp.moss > 0) {
                    const double mn = fbm(x * 0.07, y * 0.09, s + 21), thr = 1 - sp.moss * (0.62 * std::exp(-vh * 0.8) + 0.1);
                    if (mn > thr) {
                        const double k = hash2(x, y, s);
                        img.set(x, y, {float(62 + k * 34), float(104 + k * 44), float(40 + k * 14)}, 0.88);
                    }
                }
                if (sp.type == "daub" && sp.age > 0.15) {
                    const double cn = fbm(x * 0.045, y * 0.05, s + 40);
                    if (cn > 1 - sp.age * 0.2) {
                        const double k = hash2(x, y, s + 2);
                        img.set(x, y, {float(150 + k * 30), float(128 + k * 20), 100});
                    }
                }
            }
        }
    for (const Opening& o : openings) paintOpening(img, minU, maxV, ppm, o, sp);
}

// ---------------------------------------------------------------- the roofs' paint (eaves at the bottom row)
void paintRoof(Canvas& img, const std::string& type, const Rgb& c, double moss, double age, int s, int ppm) {
    const int w = img.w, h = img.h;
    if (type == "tile") {
        const int rh = 7, tw = 9;
        for (int y = 0; y < h; ++y) {
            const int row = (h - 1 - y) / rh, yy = (h - 1 - y) % rh, off = (row % 2) * 4;
            for (int x = 0; x < w; ++x) {
                const int xx = (x + off) % tw, ti = (x + off) / tw;
                double f = (0.85 + hash2(ti, row, s) * 0.3) * (0.94 + 0.12 * fbm(x * 0.05, y * 0.05, s));
                if (yy == 0) f *= 0.5;
                else if (yy == 1) f *= 0.75;
                else if (yy >= rh - 2) f *= 1.12;
                if (xx == 0 && yy > 0) f *= 0.72;
                img.set(x, y, shc(c, f));
            }
        }
        for (int y = 0; y < 6 && y < h; ++y)
            for (int x = 0; x < w; ++x) img.set(x, y, shc(c, 0.82 * ((x % 10 == 0) ? 0.55 : (y > 3 ? 0.7 : 1.05))));
    } else if (type == "shingle") {
        const int rh = 5;
        for (int row = 0; row * rh < h; ++row) {
            int x = -int(std::floor(hash2(row, 1, s) * 6));
            while (x < w) {
                const int sw = 5 + int(std::floor(hash2(row, x + 77, s) * 4));
                const double tone = 0.78 + hash2(x, row, s + 5) * 0.4;
                for (int yy = 0; yy < rh; ++yy)
                    for (int xx = 0; xx < sw; ++xx) {
                        const int X = x + xx, Y = h - 1 - (row * rh + yy);
                        if (X < 0 || X >= w || Y < 0) continue;
                        double f = tone * (0.94 + 0.1 * vnoise(X * 0.3, Y * 0.3, s));
                        if (yy == 0) f *= 0.5;
                        else if (yy == 1) f *= 0.75;
                        if (xx == 0) f *= 0.72;
                        img.set(X, Y, shc(c, f));
                    }
                x += sw;
            }
        }
        for (int y = 0; y < 5 && y < h; ++y)
            for (int x = 0; x < w; ++x) img.set(x, y, shc(c, 0.6 + 0.1 * hash2(x >> 2, y, s)));
    } else if (type == "thatch") {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                double f = 0.88 + 0.3 * vnoise(x * 0.85, y * 0.1, s) + (hash2(x, y, s) - 0.5) * 0.1;
                if ((h - 1 - y) % 24 < 2) f *= 0.72;
                const int eave = h - 1 - y;
                if (eave < 5) f *= 0.62 + eave * 0.07;
                img.set(x, y, shc(c, f));
            }
        for (int y = 0; y < 7 && y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double j = 3 + 3 * vnoise(x * 0.4, 0, s + 2);
                if (y < j) img.set(x, y, shc(c, 0.62 + 0.2 * hash2(x, y, s)));
            }
    } else if (type == "turf") {
        const Rgb green = hexRgb("#7f9340");
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double n = fbm(x * 0.07, y * 0.07, s);
                double f = 0.8 + n * 0.5;
                const Rgb col = mixc(c, green, clampd((n - 0.5) * 2.4, 0, 1) * 0.6);
                const int eave = h - 1 - y;
                if (eave < 4) f *= 0.55 + eave * 0.1;
                img.set(x, y, shc(col, f));
                const double k = hash2(x, y, s + 8);
                if (k > 0.992) img.set(x, y, {236, 232, 200});
                else if (k < 0.004) img.set(x, y, {226, 190, 70});
            }
        for (int y = 0; y < 4 && y < h; ++y)
            for (int x = 0; x < w; ++x) img.set(x, y, shc(c, 0.6 + 0.2 * hash2(x, y, s)));
    } else {   // flat: beaten clay
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) img.set(x, y, shc(c, 0.86 + fbm(x * 0.06, y * 0.06, s) * 0.3 + (hash2(x, y, s) - 0.5) * 0.06));
    }
    if (moss > 0)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double mn = fbm(x * 0.06, y * 0.07, s + 33), eave = double(h - 1 - y) / ppm, thr = 1 - moss * (0.5 * std::exp(-eave * 0.5) + 0.06);
                if (mn > thr) {
                    const double k = hash2(x, y, s);
                    img.set(x, y, {float(66 + k * 30), float(108 + k * 40), 42}, 0.82);
                }
            }
    if (age > 0)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (vnoise(x * 0.03, y * 0.25, s + 50) > 0.8) img.set(x, y, {30, 24, 18}, 0.12 * age);
}

// ---------------------------------------------------------------- geometry
struct V3 {
    double x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double norm(V3 a) { return std::sqrt(dot(a, a)); }
V3 unit(V3 a) {
    const double n = norm(a);
    return n > 1e-12 ? a * (1.0 / n) : V3{};
}

struct PV {   // a vertex while building: the world point, the face's (u, v) in 0..1 of its own image
    V3 p;
    double u = 0, v = 0;
};

using Painter = std::function<void(Canvas&, double minU, double maxV)>;
using WarpFn = std::function<void(V3&)>;

struct Builder {
    const Config& cfg;
    House& out;
    std::vector<Canvas> images;   // one per face, packed into the atlas at the end

    // a flat polygon (convex, in order) with the axes of its picture: u along uAx, v along vAx from origin o
    void face(Part part, int wall, int block, const std::vector<V3>& poly, V3 o, V3 uAx, V3 vAx, V3 n, const Painter& paint,
              const WarpFn& warp) {
        if (poly.size() < 3) return;
        double minU = 1e18, maxU = -1e18, minV = 1e18, maxV = -1e18;
        std::vector<PV> P;
        for (const V3& p : poly) {
            const double u = dot(p - o, uAx), v = dot(p - o, vAx);
            minU = std::min(minU, u), maxU = std::max(maxU, u), minV = std::min(minV, v), maxV = std::max(maxV, v);
            P.push_back({p, u, v});
        }
        const double eu = std::max(1e-6, maxU - minU), ev = std::max(1e-6, maxV - minV);
        const int W = std::max(4, int(std::lround(eu * cfg.ppm))), H = std::max(4, int(std::lround(ev * cfg.ppm)));
        Canvas img(W, H);
        paint(img, minU, maxV);
        for (PV& q : P) q.u = (q.u - minU) / eu, q.v = (maxV - q.v) / ev;
        Face f;
        f.part = part, f.wall = wall, f.block = block;
        const V3 nn = unit(n);
        f.nx = float(nn.x), f.ny = float(nn.y), f.nz = float(nn.z);
        std::vector<std::array<PV, 3>> tris;
        for (std::size_t i = 1; i + 1 < P.size(); ++i) {
            std::array<PV, 3> t{P[0], P[i], P[i + 1]};
            const V3 cr = cross(t[1].p - t[0].p, t[2].p - t[0].p);
            if (norm(cr) < 1e-9) continue;
            if (dot(cr, n) < 0) std::swap(t[1], t[2]);
            tris.push_back(t);
        }
        std::vector<std::array<PV, 3>> fine;
        std::function<void(const std::array<PV, 3>&)> sub = [&](const std::array<PV, 3>& t) {
            const double e = std::max({norm(t[1].p - t[0].p), norm(t[2].p - t[1].p), norm(t[0].p - t[2].p)});
            if (e <= cfg.subdiv || fine.size() > 4096) {
                fine.push_back(t);
                return;
            }
            auto mid = [](const PV& a, const PV& b) { return PV{(a.p + b.p) * 0.5, (a.u + b.u) / 2, (a.v + b.v) / 2}; };
            const PV ab = mid(t[0], t[1]), bc = mid(t[1], t[2]), ca = mid(t[2], t[0]);
            sub({t[0], ab, ca}), sub({ab, t[1], bc}), sub({ca, bc, t[2]}), sub({ab, bc, ca});
        };
        for (const auto& t : tris) sub(t);
        if (fine.empty()) return;
        for (const auto& t : fine)
            for (const PV& q : t) {
                V3 p = q.p;
                if (warp) warp(p);
                f.tris.push_back({float(p.x), float(p.y), float(p.z), float(q.u), float(q.v)});
            }
        out.faces.push_back(std::move(f));
        images.push_back(std::move(img));
    }

    // the atlas: shelves of the faces' pictures, each with a 1 px border of its own edge
    void pack() {
        const std::size_t n = images.size();
        long long area = 0;
        int widest = 0;
        for (const Canvas& c : images) area += (long long)(c.w + 2) * (c.h + 2), widest = std::max(widest, c.w + 2);
        int AW = 256;
        while ((long long)AW * AW < area * 5 / 4 && AW < 4096) AW *= 2;
        AW = std::max(AW, widest);
        std::vector<std::size_t> order(n);
        for (std::size_t i = 0; i < n; ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return images[a].h > images[b].h; });
        std::vector<std::pair<int, int>> at(n);
        int x = 0, y = 0, row = 0;
        for (const std::size_t i : order) {
            const int w = images[i].w + 2, h = images[i].h + 2;
            if (x + w > AW) x = 0, y += row, row = 0;
            at[i] = {x, y};
            x += w, row = std::max(row, h);
        }
        int AH = 1;
        while (AH < y + row) AH *= 2;
        Image& A = out.atlas;
        A.w = AW, A.h = AH;
        A.rgba.assign(std::size_t(AW) * std::size_t(AH) * 4, 0);
        for (std::size_t i = 0; i < n; ++i) {
            const Canvas& c = images[i];
            const auto [ax, ay] = at[i];
            for (int yy = -1; yy <= c.h; ++yy)
                for (int xx = -1; xx <= c.w; ++xx) {
                    const int sx = std::clamp(xx, 0, c.w - 1), sy = std::clamp(yy, 0, c.h - 1);
                    const float* s = &c.d[(std::size_t(sy) * std::size_t(c.w) + std::size_t(sx)) * 4];
                    std::uint8_t* d = &A.rgba[(std::size_t(ay + 1 + yy) * std::size_t(AW) + std::size_t(ax + 1 + xx)) * 4];
                    for (int k = 0; k < 4; ++k) d[k] = std::uint8_t(s[k]);
                }
            for (Vtx& v : out.faces[i].tris) {
                v.u = float((ax + 1 + v.u * c.w) / AW);
                v.v = float((ay + 1 + v.v * c.h) / AH);
            }
        }
    }
};

std::string paintTypeOf(const Config& cfg, const Style& st, const std::string& material) {
    if (material.empty()) return st.wall;
    if (cfg.wallCol.count(material)) return material;
    if (const auto it = st.materials.find(material); it != st.materials.end()) return it->second;
    return st.wall;
}
Rgb wallColour(const Config& cfg, const std::string& type) {
    const auto it = cfg.wallCol.find(type);
    return it == cfg.wallCol.end() ? Rgb{200, 190, 170} : it->second;
}
Rgb roofColour(const Config& cfg, const std::string& type) {
    const auto it = cfg.roofCol.find(type);
    return it == cfg.roofCol.end() ? Rgb{150, 90, 60} : it->second;
}

double wallTop(const Plan& p, const Style& st) { return st.wallH * p.floors + (p.floors > 1 ? 0.3 : 0.0); }

bool inRect(const Block& b, double x, double y, double m = 0.0) { return x > b.x0 + m && x < b.x1 - m && y > b.y0 + m && y < b.y1 - m; }

}   // namespace

// ---------------------------------------------------------------- noise
double hash2(int x, int y, int s) {
    std::uint32_t h = imul(std::uint32_t(x), 374761393u) + imul(std::uint32_t(y), 668265263u) + imul(std::uint32_t(s), 1103515245u);
    h = imul(h ^ (h >> 13), 1274126177u);
    return double(h ^ (h >> 16)) / 4294967296.0;
}
double vnoise(double x, double y, int s) {
    const double xi = std::floor(x), yi = std::floor(y), xf = x - xi, yf = y - yi;
    const double u = xf * xf * (3 - 2 * xf), v = yf * yf * (3 - 2 * yf);
    const int X = int(xi), Y = int(yi);
    const double a = hash2(X, Y, s), b = hash2(X + 1, Y, s), c = hash2(X, Y + 1, s), d = hash2(X + 1, Y + 1, s);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}
double fbm(double x, double y, int s) { return vnoise(x, y, s) * 0.55 + vnoise(x * 2.1, y * 2.1, s + 7) * 0.3 + vnoise(x * 4.3, y * 4.3, s + 13) * 0.15; }

// ---------------------------------------------------------------- data
Config loadConfig(const Json& j) {
    Config c;
    if (!j.is_object()) return c;
    c.ppm = std::clamp(j.value("px_per_m", c.ppm), 4, 128);
    c.thick = j.value("wall_thick_m", c.thick);
    c.plinthDown = j.value("plinth_down_m", c.plinthDown);
    c.plinthBand = j.value("plinth_band_m", c.plinthBand);
    c.parapet = j.value("parapet_m", c.parapet);
    c.openWallM = j.value("open_wall_m", c.openWallM);
    c.warp = j.value("warp_m", c.warp);
    c.sag = j.value("ridge_sag_m", c.sag);
    c.subdiv = std::max(0.25, j.value("subdiv_m", c.subdiv));
    c.age = j.value("age", c.age);
    c.postW = j.value("post_m", c.postW);
    c.postSpacing = std::max(1.0, j.value("post_spacing_m", c.postSpacing));
    c.winSpacing = std::max(1.0, j.value("window_spacing_m", c.winSpacing));
    const Json wp = j.value("wall_paint", Json::object()), rp = j.value("roof_paint", Json::object()), sts = j.value("styles", Json::object());
    for (const auto& [k, v] : wp.items())
        if (v.is_string()) c.wallCol[k] = hexRgb(v.get<std::string>());
    for (const auto& [k, v] : rp.items())
        if (v.is_string()) c.roofCol[k] = hexRgb(v.get<std::string>());
    for (const auto& [k, v] : sts.items()) {
        if (!v.is_object()) continue;
        Style s;
        s.id = k;
        s.wall = v.value("wall", s.wall), s.roof = v.value("roof", s.roof);
        s.pitch = v.value("pitch", s.pitch), s.eave = v.value("eave_m", s.eave), s.gableOver = v.value("gable_over_m", s.gableOver);
        s.wallH = v.value("wall_m", s.wallH);
        auto col = [&](const char* key, Rgb& dst) {
            if (v.contains(key) && v[key].is_string()) dst = hexRgb(v[key].get<std::string>());
        };
        col("trim", s.trim), col("door", s.door), col("plinth", s.plinth), col("interior", s.interior);
        if (v.contains("shutters") && v["shutters"].is_string()) s.shutters = true, s.shut = hexRgb(v["shutters"].get<std::string>());
        if (v.contains("shapes") && v["shapes"].is_array() && !v["shapes"].empty()) {
            s.shapes.clear();
            for (const auto& x : v["shapes"])
                if (x.is_string()) s.shapes.push_back(x.get<std::string>());
        }
        s.moss = v.value("moss", s.moss), s.chimney = v.value("chimney", s.chimney), s.porch = v.value("porch", s.porch);
        const Json mats = v.value("materials", Json::object());
        for (const auto& [mk, mv] : mats.items())
            if (mv.is_string()) s.materials[mk] = mv.get<std::string>();
        c.styles[k] = s;
    }
    return c;
}
const Style& styleOf(const Config& c, const std::string& id) {
    static const Style fallback;
    if (const auto it = c.styles.find(id); it != c.styles.end()) return it->second;
    if (const auto it = c.styles.find("default"); it != c.styles.end()) return it->second;
    return c.styles.empty() ? fallback : c.styles.begin()->second;
}

std::uint64_t wallKey(const Wall& w) {
    auto q = [](double v) { return std::uint64_t(std::uint32_t(std::int32_t(std::lround(v * 20.0)))); };
    std::uint64_t k = 1469598103934665603ull;
    for (const std::uint64_t v : {q(w.ax), q(w.ay), q(w.bx), q(w.by)}) k = (k ^ v) * 1099511628211ull;
    return k;
}

std::size_t House::triangles() const {
    std::size_t n = 0;
    for (const Face& f : faces) n += f.tris.size() / 3;
    return n;
}

// ---------------------------------------------------------------- the sim's data
std::vector<Wall> wallsFromEdges(const std::vector<EdgeIn>& edges, const std::vector<std::pair<int, int>>& cells) {
    const std::set<std::pair<int, int>> in(cells.begin(), cells.end());
    struct Piece {
        double a0, a1;
        int kind;
    };
    // (horizontal, the line, the outside, the material) -> its pieces along the line
    std::map<std::tuple<bool, long long, int, std::string>, std::vector<Piece>> lines;
    for (const EdgeIn& e : edges) {
        const double mid = (e.hz ? e.x : e.y) + e.len / 2;
        int sPos, sNeg;   // in the house on n's side / the other
        if (e.hz) {      // runs east: n = south (row y), the other row y - 1
            const int cx = int(std::floor(mid)), ry = int(std::lround(e.y));
            sPos = in.count({cx, ry}) ? 1 : 0, sNeg = in.count({cx, ry - 1}) ? 1 : 0;
        } else {          // runs south: n = (-1, 0), west (column x - 1)
            const int cy = int(std::floor(mid)), cx = int(std::lround(e.x));
            sPos = in.count({cx - 1, cy}) ? 1 : 0, sNeg = in.count({cx, cy}) ? 1 : 0;
        }
        const int outer = sPos && sNeg ? 0 : !sPos && !sNeg ? 2 : !sPos ? 1 : -1;
        const double line = e.hz ? e.y : e.x, a0 = e.hz ? e.x : e.y;
        lines[{e.hz, std::lround(line * 100), outer, e.material}].push_back({a0, a0 + e.len, e.kind});
    }
    std::vector<Wall> out;
    for (auto& [key, ps] : lines) {
        const auto& [hz, lineQ, outer, mat] = key;
        const double line = double(lineQ) / 100.0;
        std::sort(ps.begin(), ps.end(), [](const Piece& a, const Piece& b) { return a.a0 < b.a0; });
        std::size_t i = 0;
        while (i < ps.size()) {
            std::size_t j = i;
            double end = ps[i].a1;
            while (j + 1 < ps.size() && ps[j + 1].a0 <= end + 1e-3) end = std::max(end, ps[++j].a1);
            Wall w;
            w.ax = hz ? ps[i].a0 : line, w.ay = hz ? line : ps[i].a0;
            w.bx = hz ? end : line, w.by = hz ? line : end;
            w.outer = outer, w.material = mat;
            for (std::size_t k = i; k <= j; ++k) {
                if (ps[k].kind == 0) continue;
                Opening o;
                o.fromData = true;
                o.u = (ps[k].a0 + ps[k].a1) / 2 - ps[i].a0;
                if (ps[k].kind == 1) o.kind = 0, o.v = 0, o.w = 0.95, o.h = 1.95;
                else o.kind = 1, o.v = 1.0, o.w = 0.7, o.h = 0.9;
                w.openings.push_back(o);
            }
            out.push_back(std::move(w));
            i = j + 1;
        }
    }
    return out;
}

std::vector<Block> blocksFromCells(const std::vector<std::pair<int, int>>& cells) {
    std::set<std::pair<int, int>> left(cells.begin(), cells.end());
    std::vector<Block> out;
    while (!left.empty() && out.size() < 64) {
        int bx = 0, by = 0, bw = 0, bh = 0;
        long long best = 0;
        for (const auto& [x, y] : left) {
            int wmax = 0;
            while (left.count({x + wmax, y}) && wmax < 256) ++wmax;
            for (int h = 1; h < 256; ++h) {
                int w = 0;
                while (w < wmax && left.count({x + w, y + h - 1})) ++w;
                if (w == 0) break;
                wmax = w;
                if ((long long)w * h > best) best = (long long)w * h, bx = x, by = y, bw = w, bh = h;
            }
        }
        if (best == 0) break;
        for (int y = by; y < by + bh; ++y)
            for (int x = bx; x < bx + bw; ++x) left.erase({x, y});
        Block b;
        b.x0 = bx, b.y0 = by, b.x1 = bx + bw, b.y1 = by + bh;
        out.push_back(b);
    }
    return out;
}

// ---------------------------------------------------------------- the plan as built
Plan resolve(const Plan& plan, const Config& cfg) {
    Plan p = plan;
    const Style& st = styleOf(cfg, p.style);
    Mulberry R(p.seed * 7919u + 13u);
    // the roofs' shapes: the main (first) block by the belt and the seed, the others follow it
    if (!p.blocks.empty()) {
        std::string main = p.blocks[0].shape;
        if (main.empty()) main = st.pitch <= 0 || st.shapes.empty() ? "flat" : st.shapes[std::size_t(R() * double(st.shapes.size())) % st.shapes.size()];
        for (std::size_t i = 0; i < p.blocks.size(); ++i)
            if (p.blocks[i].shape.empty()) p.blocks[i].shape = i == 0 ? main : (main == "flat" ? "flat" : "gable");
    }
    for (const Edit& e : p.edits)
        if (e.block >= 0 && e.block < int(p.blocks.size())) {
            if (e.op == Edit::Op::RoofShape) p.blocks[std::size_t(e.block)].shape = e.value;
            if (e.op == Edit::Op::RoofMaterial) p.blocks[std::size_t(e.block)].cover = e.value;
        }
    bool anyFlat = false;
    for (const Block& b : p.blocks) anyFlat = anyFlat || b.shape == "flat";
    const double H = wallTop(p, st) + (anyFlat ? cfg.parapet : 0.0);
    // auto windows on the outer walls the data left blank (the mock-up's planOpenings)
    for (std::size_t wi = 0; wi < p.walls.size(); ++wi) {
        Wall& w = p.walls[wi];
        const double L = std::hypot(w.bx - w.ax, w.by - w.ay);
        Mulberry Rw(p.seed * 131u + std::uint32_t(wi) * 17u + 5u);
        if (w.outer == 0 || !w.autoWindows || L < 1.6) continue;
        bool dataWin = false;
        for (const Opening& o : w.openings) dataWin = dataWin || o.kind == 1;
        if (dataWin) continue;
        const bool flat = anyFlat;
        const double ww = flat ? 0.5 : 0.65 + Rw() * 0.25, wh = flat ? 0.6 : 0.85 + Rw() * 0.25;
        const int n = std::max(L > 3.4 ? 1 : 0, int(std::floor((L - 1.1) / cfg.winSpacing)));
        std::vector<Opening> add;
        for (int fl = 0; fl < p.floors; ++fl) {
            const double v = fl * st.wallH + (flat ? 1.7 : (fl ? 0.8 : 1.0)) + (fl ? 0.3 : 0.0);
            if (v + wh > H - 0.25) continue;
            for (int i = 0; i < n; ++i) {
                const double u = n == 1 ? L / 2 : (i + 0.5) * L / n + (Rw() - 0.5) * 0.25;
                if (u - ww / 2 < 0.45 || u + ww / 2 > L - 0.45) continue;
                bool clash = false;
                for (const Opening& o : w.openings)
                    if (std::abs(o.u - u) < (o.kind == 0 ? 1.15 : 1.0) && (o.kind == 0 ? fl == 0 : std::abs(o.v - v) < 0.5)) clash = true;
                if (!clash) add.push_back({1, u, v, ww, wh, false});
            }
        }
        w.openings.insert(w.openings.end(), add.begin(), add.end());
    }
    for (const Edit& e : p.edits) {
        for (Wall& w : p.walls) {
            if (wallKey(w) != e.wall) continue;
            if (e.op == Edit::Op::AddOpening) w.openings.push_back(e.opening), w.openings.back().fromData = true;
            else if (e.op == Edit::Op::RemoveOpening) {
                auto it = std::min_element(w.openings.begin(), w.openings.end(), [&](const Opening& a, const Opening& b) {
                    return std::abs(a.u - e.opening.u) + std::abs(a.v - e.opening.v) < std::abs(b.u - e.opening.u) + std::abs(b.v - e.opening.v);
                });
                if (it != w.openings.end() && std::abs(it->u - e.opening.u) < 0.3 && std::abs(it->v - e.opening.v) < 0.3) w.openings.erase(it);
            } else if (e.op == Edit::Op::WallMaterial) w.material = e.value;
        }
    }
    // an opening never leaves its wall
    for (Wall& w : p.walls) {
        const double L = std::hypot(w.bx - w.ax, w.by - w.ay);
        for (Opening& o : w.openings) {
            o.w = std::min(o.w, std::max(0.2, L - 0.1));
            o.u = std::clamp(o.u, o.w / 2, std::max(o.w / 2, L - o.w / 2));
            o.h = std::min(o.h, std::max(0.2, H - 0.15 - o.v));
        }
    }
    return p;
}

// ---------------------------------------------------------------- the house
House generate(const Plan& plan0, const Config& cfg) {
    const Plan p = resolve(plan0, cfg);
    const Style& st = styleOf(cfg, p.style);
    House out;
    Builder B{cfg, out, {}};
    Mulberry R(p.seed * 7919u + 29u);
    const int s0 = int(p.seed % 100000u);
    const double base = p.base, t = cfg.thick, ext = t / 2;
    bool anyFlat = false;
    for (const Block& b : p.blocks) anyFlat = anyFlat || b.shape == "flat";
    const double H = wallTop(p, st);   // the roofs sit on it
    const double Hw = p.open ? std::min(cfg.openWallM, H) : H + (anyFlat ? cfg.parapet : 0.0);
    const WarpFn warpWall = [&](V3& q) {
        const double k = clampd((q.z - base) / (H + 1), 0, 1);
        const double ox = q.x, oy = q.y;
        q.x += (vnoise(q.z * 0.6 + 3, oy * 0.5, s0) - 0.5) * cfg.warp * k;
        q.y += (vnoise(ox * 0.5, q.z * 0.6 + 9, s0 + 1) - 0.5) * cfg.warp * k;
    };
    // the dominant paint of the walls (gables, chimney-less ends)
    std::map<std::string, double> votes;
    for (const Wall& w : p.walls)
        if (w.outer != 0) votes[paintTypeOf(cfg, st, w.material)] += std::hypot(w.bx - w.ax, w.by - w.ay);
    std::string mainPaint = st.wall;
    double most = -1;
    for (const auto& [k, v] : votes)
        if (v > most) most = v, mainPaint = k;

    // --- walls: two long faces, the top, the ends
    for (std::size_t wi = 0; wi < p.walls.size(); ++wi) {
        const Wall& w = p.walls[wi];
        const V3 a{w.ax, w.ay, base}, b{w.bx, w.by, base};
        const double L = norm(b - a);
        if (L < 1e-3) continue;
        const V3 d = (b - a) * (1.0 / L), n{-d.y, d.x, 0};
        const std::string type = paintTypeOf(cfg, st, w.material);
        const V3 up{0, 0, 1};
        for (const int s : {1, -1}) {
            const bool outer = w.outer == 2 || w.outer == s;
            const V3 off = n * (s * t / 2);
            const V3 o = s > 0 ? a + off : b + off;   // u from the viewer's left
            const V3 uAx = s > 0 ? d : d * -1.0;
            const std::vector<V3> poly = {a - d * ext + off + V3{0, 0, -cfg.plinthDown}, b + d * ext + off + V3{0, 0, -cfg.plinthDown},
                                          b + d * ext + off + V3{0, 0, Hw}, a - d * ext + off + V3{0, 0, Hw}};
            WallPaint sp;
            sp.type = outer ? type : "plaster";
            sp.col = outer ? wallColour(cfg, type) : st.interior;
            sp.base = st.plinth, sp.trim = st.trim, sp.door = st.door, sp.shut = st.shut, sp.shutters = st.shutters;
            sp.outer = outer, sp.age = cfg.age, sp.moss = st.moss, sp.seed = s0 * 11 + int(wi) * 3 + (s > 0 ? 1 : 2);
            std::vector<Opening> ops;
            for (Opening op : w.openings) {
                if (op.v + 0.2 > Hw) continue;   // cut off with the open house's walls
                op.u = s > 0 ? op.u : L - op.u;
                op.h = std::min(op.h, Hw - op.v);
                ops.push_back(op);
            }
            const double band = cfg.plinthBand;
            B.face(Part::Wall, int(wi), -1, poly, o, uAx, up, n * double(s),
                   [&, sp, ops, band](Canvas& img, double minU, double maxV) { paintWall(img, minU, maxV, cfg.ppm, band, sp, ops); }, warpWall);
        }
        const Rgb topC = shc(wallColour(cfg, type), 0.78);
        const std::vector<V3> top = {a - d * ext + n * (t / 2) + V3{0, 0, Hw}, b + d * ext + n * (t / 2) + V3{0, 0, Hw},
                                     b + d * ext - n * (t / 2) + V3{0, 0, Hw}, a - d * ext - n * (t / 2) + V3{0, 0, Hw}};
        B.face(Part::WallTop, int(wi), -1, top, top[0], d, n, up, [topC](Canvas& img, double, double) { img.fill(topC); }, warpWall);
        for (const int e : {-1, 1}) {   // the ends (in a corner they hide inside the other wall)
            const V3 c = e < 0 ? a - d * ext : b + d * ext;
            const std::vector<V3> end = {c - n * (t / 2) + V3{0, 0, -cfg.plinthDown}, c + n * (t / 2) + V3{0, 0, -cfg.plinthDown},
                                         c + n * (t / 2) + V3{0, 0, Hw}, c - n * (t / 2) + V3{0, 0, Hw}};
            const Rgb ec = wallColour(cfg, type);
            const int seed = s0 + int(wi) * 7 + e;
            B.face(Part::Wall, int(wi), -1, end, end[0], n, up, d * double(e),
                   [ec, type, seed](Canvas& img, double, double) { paintWallBase(img, type, ec, seed); }, warpWall);
        }
    }

    // --- roofs
    double zTop = base + Hw;
    if (!p.open)
        for (std::size_t bi = 0; bi < p.blocks.size(); ++bi) {
            const Block& bk = p.blocks[bi];
            const double bw = bk.x1 - bk.x0, bh = bk.y1 - bk.y0;
            const bool alongX = bk.ridge == 1 || (bk.ridge == 0 && bw >= bh);
            const V3 A = alongX ? V3{1, 0, 0} : V3{0, 1, 0}, D = alongX ? V3{0, 1, 0} : V3{-1, 0, 0}, Z{0, 0, 1};
            const double a = alongX ? bw : bh, dd = alongX ? bh : bw;
            const V3 C{(bk.x0 + bk.x1) / 2, (bk.y0 + bk.y1) / 2, 0};
            auto P = [&](double l, double c, double z) { return C + A * l + D * c + V3{0, 0, z}; };
            const std::string cover = bk.cover.empty() ? st.roof : bk.cover;
            const Rgb rc = roofColour(cfg, cover);
            const bool flat = bk.shape == "flat";
            const double pitch = flat ? 0.0 : std::max(0.05, st.pitch);
            const double e = st.eave, rh = pitch * dd / 2, eaveZ = base + H - e * pitch, ridgeZ = base + H + rh;
            zTop = std::max(zTop, ridgeZ);
            const int rs = s0 * 17 + int(bi) * 5;
            const Painter roofPaint = [&cfg, cover, rc, st, rs](Canvas& img, double, double) { paintRoof(img, cover, rc, st.moss * 0.8, cfg.age, rs, cfg.ppm); };
            const WarpFn warpRoof = [&, C, A, a, ridgeZ](V3& q) {
                if (q.z > ridgeZ - 0.35) {
                    const double l = dot(q - C, A) / (a / 2 + 1);
                    q.z -= std::max(0.0, 1 - l * l) * cfg.sag + (vnoise(q.x * 1.3, q.y * 1.3, s0 + 5) - 0.5) * 0.05;
                }
                warpWall(q);
            };
            if (flat) {
                const double z = base + H + 0.04;
                const std::vector<V3> slab = {P(-a / 2, -dd / 2, z), P(a / 2, -dd / 2, z), P(a / 2, dd / 2, z), P(-a / 2, dd / 2, z)};
                const int fs = s0 + int(bi);
                const Rgb fc = roofColour(cfg, "flat");
                B.face(Part::Roof, -1, int(bi), slab, slab[0], A, D, Z, [&cfg, fc, fs](Canvas& img, double, double) { paintRoof(img, "flat", fc, 0, cfg.age, fs, cfg.ppm); },
                       nullptr);
                continue;
            }
            // an end against another block runs on into its roof (a valley) instead of closing with a gable
            double endOver[2] = {st.gableOver, st.gableOver};
            bool gable[2] = {true, true};
            for (int k = 0; k < 2; ++k) {
                const double sgn = k ? 1.0 : -1.0;
                const V3 q = P(sgn * (a / 2 + 0.5), 0, 0);
                for (std::size_t oi = 0; oi < p.blocks.size(); ++oi) {
                    if (oi == bi || !inRect(p.blocks[oi], q.x, q.y)) continue;
                    if (p.blocks[oi].shape == "flat") continue;
                    endOver[k] = rh / std::max(0.05, st.pitch) + 0.25;
                    gable[k] = false;
                }
            }
            if (bk.shape == "hip") {
                const double rl = std::max(0.0, (a - dd) / 2), X = a / 2 + e, Zc = dd / 2 + e, rise = ridgeZ - eaveZ;
                const double sl = std::hypot(rise, Zc);
                const V3 vF = unit(D * -Zc + Z * rise), vB = unit(D * Zc + Z * rise);
                const V3 nF = unit(D * rise + Z * Zc), nB = unit(D * -rise + Z * Zc);
                (void)sl;
                const std::vector<V3> front = {P(-X, Zc, eaveZ), P(X, Zc, eaveZ), P(rl, 0, ridgeZ), P(-rl, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), front, front[0], A, vF, nF, roofPaint, warpRoof);
                const std::vector<V3> back = {P(X, -Zc, eaveZ), P(-X, -Zc, eaveZ), P(-rl, 0, ridgeZ), P(rl, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), back, back[0], A * -1.0, vB, nB, roofPaint, warpRoof);
                const double dx = X - rl;
                const V3 vE = unit(A * -dx + Z * rise), vW = unit(A * dx + Z * rise);
                const std::vector<V3> east = {P(X, Zc, eaveZ), P(X, -Zc, eaveZ), P(rl, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), east, east[0], D * -1.0, vE, unit(A * rise + Z * dx), roofPaint, warpRoof);
                const std::vector<V3> west = {P(-X, -Zc, eaveZ), P(-X, Zc, eaveZ), P(-rl, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), west, west[0], D, vW, unit(A * -rise + Z * dx), roofPaint, warpRoof);
            } else {   // gable
                const double xl = -a / 2 - endOver[0], xr = a / 2 + endOver[1], Zc = dd / 2 + e, rise = ridgeZ - eaveZ;
                const V3 vF = unit(D * -Zc + Z * rise), vB = unit(D * Zc + Z * rise);
                const V3 nF = unit(D * rise + Z * Zc), nB = unit(D * -rise + Z * Zc);
                const std::vector<V3> front = {P(xl, Zc, eaveZ), P(xr, Zc, eaveZ), P(xr, 0, ridgeZ), P(xl, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), front, front[0], A, vF, nF, roofPaint, warpRoof);
                const std::vector<V3> back = {P(xr, -Zc, eaveZ), P(xl, -Zc, eaveZ), P(xl, 0, ridgeZ), P(xr, 0, ridgeZ)};
                B.face(Part::Roof, -1, int(bi), back, back[0], A * -1.0, vB, nB, roofPaint, warpRoof);
                const Rgb fasc = shc(rc, 0.45);
                for (const double sg : {1.0, -1.0}) {
                    const std::vector<V3> fa = {P(xl, sg * Zc, eaveZ - 0.13), P(xr, sg * Zc, eaveZ - 0.13), P(xr, sg * Zc, eaveZ), P(xl, sg * Zc, eaveZ)};
                    B.face(Part::Fascia, -1, int(bi), fa, fa[0], A, Z, D * sg,
                           [fasc](Canvas& img, double, double) {
                               for (int y = 0; y < img.h; ++y)
                                   for (int x = 0; x < img.w; ++x) img.set(x, y, shc(fasc, 0.85 + 0.3 * hash2(x, y, 4)));
                           },
                           warpRoof);
                }
                const Rgb gc = wallColour(cfg, mainPaint);
                for (int k = 0; k < 2; ++k) {
                    if (!gable[k]) continue;
                    const double sg = k ? 1.0 : -1.0, l = sg * (a / 2 + t / 2), half = dd / 2 + t / 2;
                    const std::vector<V3> tri = {P(l, sg * half, base + H), P(l, -sg * half, base + H), P(l, 0, ridgeZ)};
                    std::vector<Opening> ops;
                    if (bi == 0 && rh > 0.9) ops.push_back({1, half, H + rh * 0.2, 0.45, 0.45, false});   // a little window in the main gable
                    WallPaint sp;
                    sp.type = mainPaint, sp.col = gc, sp.base = st.plinth, sp.trim = st.trim, sp.door = st.door, sp.shut = st.shut;
                    sp.outer = true, sp.age = 0, sp.moss = st.moss * 0.5, sp.seed = s0 * 13 + int(bi) * 2 + k;
                    const V3 o = P(l, sg * half, base);
                    B.face(Part::Gable, -1, int(bi), tri, o, D * -sg, Z, A * sg,
                           [&cfg, sp, ops](Canvas& img, double minU, double maxV) { paintWall(img, minU, maxV, cfg.ppm, -1, sp, ops); }, warpRoof);
                }
            }
            // the chimney (the main block)
            if (bi == 0 && R() < st.chimney && a > 2.5) {
                const double cl = a / 2 - 1.0, cc = (R() - 0.5) * 0.3, cz0 = base + H + rh * 0.3, cz1 = ridgeZ + 1.0, cw = 0.35;
                const V3 m = P(cl, cc, 0);
                const Rgb sc = hexRgb("#8b8579");
                const int ss = s0 + 9;
                for (int f = 0; f < 4; ++f) {
                    static const double dir[4][2] = {{0, 1}, {1, 0}, {0, -1}, {-1, 0}};
                    const V3 nn{dir[f][0], dir[f][1], 0}, tt{-dir[f][1], dir[f][0], 0};
                    const V3 c0 = m + nn * cw - tt * cw, c1 = m + nn * cw + tt * cw;
                    const std::vector<V3> q = {c0 + V3{0, 0, cz0}, c1 + V3{0, 0, cz0}, c1 + V3{0, 0, cz1}, c0 + V3{0, 0, cz1}};
                    B.face(Part::Chimney, -1, int(bi), q, q[0], tt, Z, nn, [sc, ss](Canvas& img, double, double) { paintStone(img, 0, 0, img.w, img.h, sc, ss, 8); }, nullptr);
                }
                const double cap = 0.45;
                const std::vector<V3> top = {m + V3{-cap, -cap, cz1 + 0.06}, m + V3{cap, -cap, cz1 + 0.06}, m + V3{cap, cap, cz1 + 0.06}, m + V3{-cap, cap, cz1 + 0.06}};
                B.face(Part::Chimney, -1, int(bi), top, top[0], {1, 0, 0}, {0, 1, 0}, Z, [](Canvas& img, double, double) { img.fill({74, 70, 62}); }, nullptr);
                out.smoke = true, out.smokeX = m.x, out.smokeY = m.y, out.smokeZ = cz1 + 0.1;
                zTop = std::max(zTop, cz1 + 0.1);
            }
        }

    // --- a small box (posts, the porch's legs)
    auto box = [&](double x, double y, double hw, double z0, double z1, const Rgb& c, Part part) {
        static const double dir[4][2] = {{0, 1}, {1, 0}, {0, -1}, {-1, 0}};
        for (int f = 0; f < 4; ++f) {
            const V3 nn{dir[f][0], dir[f][1], 0}, tt{-dir[f][1], dir[f][0], 0}, m{x, y, 0};
            const V3 c0 = m + nn * hw - tt * hw, c1 = m + nn * hw + tt * hw;
            const std::vector<V3> q = {c0 + V3{0, 0, z0}, c1 + V3{0, 0, z0}, c1 + V3{0, 0, z1}, c0 + V3{0, 0, z1}};
            B.face(part, -1, -1, q, q[0], tt, {0, 0, 1}, nn,
                   [c](Canvas& img, double, double) {
                       for (int yy = 0; yy < img.h; ++yy)
                           for (int xx = 0; xx < img.w; ++xx) img.set(xx, yy, shc(c, (xx % 3 == 0 ? 0.85 : 1.0) * (0.9 + 0.2 * hash2(xx, yy >> 2, 7))));
                   },
                   nullptr);
        }
    };
    // --- posts where a roof has no wall under its edge (a porch, a shed)
    if (!p.open) {
        auto nearWall = [&](double x, double y) {
            for (const Wall& w : p.walls) {
                const double dx = w.bx - w.ax, dy = w.by - w.ay, L2 = dx * dx + dy * dy;
                const double tt = L2 > 0 ? clampd(((x - w.ax) * dx + (y - w.ay) * dy) / L2, 0, 1) : 0;
                if (std::hypot(w.ax + dx * tt - x, w.ay + dy * tt - y) < 0.35) return true;
            }
            return false;
        };
        std::set<std::pair<long long, long long>> placed;
        for (const Block& bk : p.blocks) {
            const double eaveH = H;   // the roof meets the block's line at the walls' top
            const double cs[4][4] = {{bk.x0, bk.y0, bk.x1, bk.y0}, {bk.x1, bk.y0, bk.x1, bk.y1}, {bk.x1, bk.y1, bk.x0, bk.y1}, {bk.x0, bk.y1, bk.x0, bk.y0}};
            for (const auto& s : cs) {
                const double L = std::hypot(s[2] - s[0], s[3] - s[1]);
                const int n = std::max(1, int(std::ceil(L / cfg.postSpacing)));
                for (int i = 0; i <= n; ++i) {
                    const double x = s[0] + (s[2] - s[0]) * i / n, y = s[1] + (s[3] - s[1]) * i / n;
                    if (nearWall(x, y)) continue;
                    bool inside = false;
                    for (const Block& o : p.blocks) inside = inside || inRect(o, x, y, 0.05);
                    if (inside || !placed.insert({std::lround(x * 10), std::lround(y * 10)}).second) continue;
                    // a post stands inside the roof's corner, not on the plan's line
                    const double cx = (bk.x0 + bk.x1) / 2, cy = (bk.y0 + bk.y1) / 2;
                    const double px = x + (cx > x ? 1 : cx < x ? -1 : 0) * 0.15, py = y + (cy > y ? 1 : cy < y ? -1 : 0) * 0.15;
                    box(px, py, cfg.postW / 2, base - cfg.plinthDown, base + eaveH, st.trim, Part::Post);
                }
            }
        }
    }

    // --- a canopy over the first outer door (the belt's chance)
    if (!p.open && !anyFlat && R() < st.porch)
        for (std::size_t wi = 0; wi < p.walls.size(); ++wi) {
            const Wall& w = p.walls[wi];
            if (w.outer != 1 && w.outer != -1) continue;
            const Opening* door = nullptr;
            for (const Opening& o : w.openings)
                if (o.kind == 0) door = &o;
            if (!door) continue;
            const V3 a{w.ax, w.ay, base}, b{w.bx, w.by, base};
            const double L = norm(b - a);
            const V3 d = (b - a) * (1.0 / L), n = V3{-d.y, d.x, 0} * double(w.outer);
            const double pw = 1.05, dz = 1.3, wy = std::min(2.35, H - 0.1), py = wy - 0.35;
            const V3 m = a + d * door->u + n * (t / 2);
            const std::vector<V3> q = {m - d * pw + V3{0, 0, wy}, m + d * pw + V3{0, 0, wy}, m + d * pw + n * dz + V3{0, 0, py}, m - d * pw + n * dz + V3{0, 0, py}};
            const std::string cv = st.roof == "turf" ? "shingle" : st.roof == "flat" ? "shingle" : st.roof;
            const Rgb rc = roofColour(cfg, cv);
            const int ps = s0 + 77;
            const V3 vv = unit(n * -dz + V3{0, 0, wy - py});
            B.face(Part::Porch, int(wi), -1, q, q[3], d, vv, unit(n * (wy - py) + V3{0, 0, dz}),
                   [&cfg, cv, rc, st, ps](Canvas& img, double, double) { paintRoof(img, cv, rc, st.moss * 0.5, cfg.age, ps, cfg.ppm); }, nullptr);
            for (const double sx : {-pw + 0.1, pw - 0.1}) {
                const V3 pp = m + d * sx + n * (dz - 0.1);
                box(pp.x, pp.y, 0.07, base, base + py, st.trim, Part::Porch);
            }
            break;
        }

    // the box
    out.x0 = out.y0 = 1e18, out.x1 = out.y1 = -1e18;
    for (const Face& f : out.faces)
        for (const Vtx& v : f.tris) out.x0 = std::min(out.x0, double(v.x)), out.y0 = std::min(out.y0, double(v.y)), out.x1 = std::max(out.x1, double(v.x)), out.y1 = std::max(out.y1, double(v.y));
    out.zTop = zTop;
    B.pack();
    return out;
}

// ---------------------------------------------------------------- the player's tools (LR-243)
Pick pickWall(const Plan& plan, const Config& cfg, double x, double y, double z, double tol) {
    const Plan p = resolve(plan, cfg);
    const Style& st = styleOf(cfg, p.style);
    const double H = wallTop(p, st) + cfg.parapet;
    Pick best;
    double bd = 1e18;
    for (std::size_t i = 0; i < p.walls.size(); ++i) {
        const Wall& w = p.walls[i];
        const double dx = w.bx - w.ax, dy = w.by - w.ay, L = std::hypot(dx, dy);
        if (L < 1e-6) continue;
        const double u = ((x - w.ax) * dx + (y - w.ay) * dy) / L, off = std::abs((x - w.ax) * -dy + (y - w.ay) * dx) / L;
        if (u < -cfg.thick || u > L + cfg.thick || off > cfg.thick / 2 + tol || z < p.base - cfg.plinthDown || z > p.base + H) continue;
        if (off < bd) bd = off, best = {true, int(i), wallKey(w), std::clamp(u, 0.0, L), z - p.base};
    }
    return best;
}

std::vector<std::string> validate(const Plan& plan, const House& h, const Config& cfg) {
    std::vector<std::string> bad;
    const Plan p = resolve(plan, cfg);
    const Style& st = styleOf(cfg, p.style);
    const double floorZ = p.base - cfg.plinthDown - 1e-3;
    for (std::size_t i = 0; i < h.faces.size(); ++i) {
        const Face& f = h.faces[i];
        if (f.tris.empty() || f.tris.size() % 3) bad.push_back("face " + std::to_string(i) + ": no whole triangles");
        for (const Vtx& v : f.tris) {
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) {
                bad.push_back("face " + std::to_string(i) + ": not finite");
                break;
            }
            if (v.z < floorZ) {
                bad.push_back("face " + std::to_string(i) + ": under the foundation");
                break;
            }
            if (v.u < 0 || v.u > 1 || v.v < 0 || v.v > 1) {
                bad.push_back("face " + std::to_string(i) + ": uv outside the atlas");
                break;
            }
        }
    }
    if (h.atlas.w <= 0 || h.atlas.h <= 0 || h.atlas.rgba.size() != std::size_t(h.atlas.w) * std::size_t(h.atlas.h) * 4) bad.push_back("atlas: wrong size");
    bool anyFlat = false;
    for (const Block& b : p.blocks) anyFlat = anyFlat || b.shape == "flat";
    const double Hw = p.open ? std::min(cfg.openWallM, wallTop(p, st)) : wallTop(p, st) + (anyFlat ? cfg.parapet : 0.0);
    for (std::size_t i = 0; i < p.walls.size(); ++i) {
        const Wall& w = p.walls[i];
        const double L = std::hypot(w.bx - w.ax, w.by - w.ay);
        for (const Opening& o : w.openings) {
            if (o.u - o.w / 2 < -1e-6 || o.u + o.w / 2 > L + 1e-6) bad.push_back("wall " + std::to_string(i) + ": an opening past its end");
            if (!p.open && o.v + o.h > Hw + 1e-6) bad.push_back("wall " + std::to_string(i) + ": an opening above its top");
        }
    }
    // a closed house: every block's ground under some roof triangle (seen from above)
    if (!p.open)
        for (const Block& b : p.blocks)
            for (double y0c = b.y0 + 0.25; y0c < b.y1; y0c += 0.5)
                for (double x0c = b.x0 + 0.25; x0c < b.x1; x0c += 0.5) {
                    // the faces' seams are shared lines: a point on one may fall between the warped triangles
                    // by a hair, so a cell counts as covered when a point within 2 cm of it is
                    bool covered = false;
                    for (int q = 0; q < 5 && !covered; ++q) {
                    const double x = x0c + (q == 1 ? 0.02 : q == 2 ? -0.02 : 0), y = y0c + (q == 3 ? 0.02 : q == 4 ? -0.02 : 0);
                    for (const Face& f : h.faces) {
                        if (f.part != Part::Roof || covered) continue;
                        for (std::size_t k = 0; k + 2 < f.tris.size() && !covered; k += 3) {
                            const Vtx &A = f.tris[k], &Bv = f.tris[k + 1], &Cv = f.tris[k + 2];
                            const double d1 = (x - Bv.x) * (A.y - Bv.y) - (A.x - Bv.x) * (y - Bv.y);
                            const double d2 = (x - Cv.x) * (Bv.y - Cv.y) - (Bv.x - Cv.x) * (y - Cv.y);
                            const double d3 = (x - A.x) * (Cv.y - A.y) - (Cv.x - A.x) * (y - A.y);
                            const bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
                            covered = !(neg && pos);
                        }
                    }
                    }
                    if (!covered) {
                        bad.push_back("roof: a hole over (" + std::to_string(x0c) + ", " + std::to_string(y0c) + ")");
                        return bad;
                    }
                }
    return bad;
}

}   // namespace lr::build3d
