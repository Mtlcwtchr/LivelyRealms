// LR-378: the water of the landscape. Hollows deep and wide enough hold lakes at their spill
// level; shallow ones fill to marsh. The rest drains (D8 over the depression-free surface, Barnes'
// priority-flood) and gathers rain by catchment; where enough has gathered a stream starts.
// Streams are traced from their mouths up the main stem (the biggest donor) so every river is
// one line and its tributaries join it. Width and depth follow the discharge (hydraulic
// geometry), the water surface never rises downstream, flat reaches swing into meanders, steep
// ones become riffles and rapids. The channels are cut into the ground by Landscape::groundAt.

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <deque>
#include <queue>

#include "landscape/internal.hpp"
#include "landscape/landscape.hpp"

namespace lr::landscape {
namespace {

constexpr int Dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int Dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float Dd[8] = {1, 1, 1, 1, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

struct Drainage {
    std::vector<int> recv;
    std::vector<int> order;   // receivers before donors
};

// Steepest descent over a depression-free surface; the border drains out of the region. `wander`
// varies the choice a little so channels do not run in the grid's eight straight directions.
Drainage drain(const std::vector<float>& f, int n, std::uint32_t wander) {
    Drainage d;
    d.recv.resize(f.size());
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int k = j * n + i;
            d.recv[std::size_t(k)] = k;
            if (i == 0 || j == 0 || i == n - 1 || j == n - 1) continue;
            float best = 0;
            for (int q = 0; q < 8; ++q) {
                const int nk = (j + Dy[q]) * n + (i + Dx[q]);
                float slope = (f[std::size_t(k)] - f[std::size_t(nk)]) / Dd[q];
                if (slope > 0) slope *= 0.7f + 0.6f * detail::unit(detail::hash(wander, k, q));
                if (slope > best) {
                    best = slope;
                    d.recv[std::size_t(k)] = nk;
                }
            }
        }
    d.order.resize(f.size());
    std::iota(d.order.begin(), d.order.end(), 0);
    std::stable_sort(d.order.begin(), d.order.end(), [&](int a, int b) { return f[std::size_t(a)] < f[std::size_t(b)]; });
    return d;
}

// Chamfer distance (metres) from the cells where `src` is set.
std::vector<float> distanceFrom(const std::vector<std::uint8_t>& src, int n, float c) {
    const float inf = 1e9f;
    std::vector<float> d(src.size(), inf);
    for (std::size_t k = 0; k < src.size(); ++k)
        if (src[k]) d[k] = 0;
    const float a = c, b = c * 1.41421356f;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            float& v = d[std::size_t(j * n + i)];
            if (i > 0) v = std::min(v, d[std::size_t(j * n + i - 1)] + a);
            if (j > 0) {
                v = std::min(v, d[std::size_t((j - 1) * n + i)] + a);
                if (i > 0) v = std::min(v, d[std::size_t((j - 1) * n + i - 1)] + b);
                if (i < n - 1) v = std::min(v, d[std::size_t((j - 1) * n + i + 1)] + b);
            }
        }
    for (int j = n - 1; j >= 0; --j)
        for (int i = n - 1; i >= 0; --i) {
            float& v = d[std::size_t(j * n + i)];
            if (i < n - 1) v = std::min(v, d[std::size_t(j * n + i + 1)] + a);
            if (j < n - 1) {
                v = std::min(v, d[std::size_t((j + 1) * n + i)] + a);
                if (i < n - 1) v = std::min(v, d[std::size_t((j + 1) * n + i + 1)] + b);
                if (i > 0) v = std::min(v, d[std::size_t((j + 1) * n + i - 1)] + b);
            }
        }
    return d;
}

// Open Chaikin corner cutting that keeps both ends; every attribute is a convex blend of its
// neighbours, so a surface that never rises downstream still never does.
std::vector<RiverPoint> chaikin(const std::vector<RiverPoint>& in) {
    if (in.size() < 3) return in;
    auto mix = [](const RiverPoint& a, const RiverPoint& b, float t) {
        RiverPoint r = a;
        r.p = {detail::lerp(a.p.x, b.p.x, t), detail::lerp(a.p.y, b.p.y, t)};
        r.surface = detail::lerp(a.surface, b.surface, t);
        r.width = detail::lerp(a.width, b.width, t);
        r.depth = detail::lerp(a.depth, b.depth, t);
        r.discharge = detail::lerp(a.discharge, b.discharge, t);
        return r;
    };
    std::vector<RiverPoint> out;
    out.reserve(in.size() * 2);
    out.push_back(in.front());
    for (std::size_t k = 0; k + 1 < in.size(); ++k) {
        out.push_back(mix(in[k], in[k + 1], 0.25f));
        out.push_back(mix(in[k], in[k + 1], 0.75f));
    }
    out.push_back(in.back());
    return out;
}

// LR-382: the line sampled every `sampleM` and its surface cut into the land under it: never over the
// lowest ground across the water (less the freeboard), never rising downstream; steep reaches step
// down by whole fallStepM (absolute levels, so the network's tiles agree): a pool, then a fall.
void cutIntoGround(River& rv, const HydrologySettings& hs, const GroundFn& ground, float sampleM) {
    std::vector<RiverPoint> pts;
    pts.reserve(rv.pts.size() * 2);
    for (std::size_t k = 0; k + 1 < rv.pts.size(); ++k) {
        const RiverPoint& a = rv.pts[k];
        const RiverPoint& b = rv.pts[k + 1];
        const int steps = std::max(1, int(std::ceil(detail::dist(a.p, b.p) / std::max(0.5f, sampleM))));
        for (int q = 0; q < steps; ++q) {
            const float t = float(q) / float(steps);
            RiverPoint p = a;
            p.p = {detail::lerp(a.p.x, b.p.x, t), detail::lerp(a.p.y, b.p.y, t)};
            p.surface = detail::lerp(a.surface, b.surface, t);
            p.width = detail::lerp(a.width, b.width, t);
            p.depth = detail::lerp(a.depth, b.depth, t);
            p.discharge = detail::lerp(a.discharge, b.discharge, t);
            pts.push_back(p);
        }
    }
    pts.push_back(rv.pts.back());
    const std::size_t m = pts.size();
    // the water line: the lowest ground across the water, less the freeboard; the mouth keeps the
    // level of what it runs into when that is lower (a lake, the sea)
    std::vector<float> top(m);
    for (std::size_t k = 0; k < m; ++k) {
        const P2 a = pts[k > 0 ? k - 1 : k].p, b = pts[k + 1 < m ? k + 1 : k].p;
        float nx = -(b.y - a.y), ny = b.x - a.x;
        const float len = std::hypot(nx, ny);
        float g = ground(pts[k].p.x, pts[k].p.y);
        if (len > 1e-6f) {
            const float half = 0.5f * pts[k].width;
            nx /= len, ny /= len;
            g = std::min({g, ground(pts[k].p.x + nx * half, pts[k].p.y + ny * half), ground(pts[k].p.x - nx * half, pts[k].p.y - ny * half)});
        }
        // and halfway to the neighbours: a steep slope bends between the samples
        if (k > 0) g = std::min(g, ground(0.5f * (pts[k].p.x + pts[k - 1].p.x), 0.5f * (pts[k].p.y + pts[k - 1].p.y)));
        if (k + 1 < m) g = std::min(g, ground(0.5f * (pts[k].p.x + pts[k + 1].p.x), 0.5f * (pts[k].p.y + pts[k + 1].p.y)));
        top[k] = g - hs.freeboardM;
    }
    top[m - 1] = std::min(top[m - 1], rv.pts.back().surface);
    for (std::size_t k = 1; k < m; ++k) top[k] = std::min(top[k], top[k - 1]);
    // the steep reaches: the bed's fall over a few widths
    std::vector<float> s(m, 0.f);
    for (std::size_t k = 1; k < m; ++k) s[k] = s[k - 1] + detail::dist(pts[k - 1].p, pts[k].p);
    const float step = std::max(0.1f, hs.fallStepM);
    for (std::size_t k = 0; k < m; ++k) {
        const float span = std::max(3 * pts[k].width, 2 * sampleM);
        std::size_t a = k, b = k;
        while (a > 0 && s[k] - s[a] < span) --a;
        while (b + 1 < m && s[b] - s[k] < span) ++b;
        const float slope = (top[a] - top[b]) / std::max(1e-3f, s[b] - s[a]);
        pts[k].surface = slope >= hs.fallSlope ? std::floor(top[k] / step) * step : top[k];
        if (k > 0) pts[k].surface = std::min(pts[k].surface, pts[k - 1].surface);
    }
    rv.pts = std::move(pts);
}

void shapeRiverIn(River& rv, const HydrologySettings& hs, float c, std::uint32_t salt, float extentM, bool reshape = true,
                  const GroundFn& ground = {}, float sampleM = 4.f) {
    if (rv.pts.size() < 2) return;
    if (reshape) rv.pts = chaikin(chaikin(rv.pts));
    std::size_t m = rv.pts.size();
    std::vector<float> s(m, 0.f);
    for (std::size_t k = 1; k < m; ++k) s[k] = s[k - 1] + detail::dist(rv.pts[k - 1].p, rv.pts[k].p);
    const float total = s.back();
    std::vector<P2> moved(m);
    const std::uint32_t rs = salt;
    for (std::size_t k = 0; k < m; ++k) {
        moved[k] = rv.pts[k].p;
        if (!reshape || k == 0 || k + 1 == m) continue;
        const P2 a = rv.pts[k - 1].p, b = rv.pts[k + 1].p;
        float nx = -(b.y - a.y), ny = b.x - a.x;
        const float len = std::hypot(nx, ny);
        if (len < 1e-6f) continue;
        nx /= len;
        ny /= len;
        const RiverPoint& p = rv.pts[k];
        // slope of the cell path here, from the surface over a few cells
        const std::size_t k0 = k >= 6 ? k - 6 : 0, k1 = std::min(m - 1, k + 6);
        const float slope = (rv.pts[k0].surface - rv.pts[k1].surface) / std::max(1e-3f, s[k1] - s[k0]);
        const float flat = 1 - detail::smoothstep(0.002f, 0.02f, slope);
        const float taper = detail::smoothstep(0, 3 * c, s[k]) * detail::smoothstep(0, 3 * c, total - s[k]);
        const float amp = std::min(hs.meander * p.width, hs.meanderMaxCells * c) * flat * taper;
        const float wave = std::max(hs.meanderWavelength * p.width, 6 * c);
        const float sw = std::clamp(terrain_gen::fbm(s[k] / wave, 0.37, 3, false, rs) * 2.2f, -1.f, 1.f);
        moved[k] = {p.p.x + nx * amp * sw, p.p.y + ny * amp * sw};
    }
    for (std::size_t k = 0; k < m; ++k) {
        rv.pts[k].p = moved[k];
        if (extentM > 0) {
            rv.pts[k].p.x = std::clamp(rv.pts[k].p.x, 0.f, extentM);
            rv.pts[k].p.y = std::clamp(rv.pts[k].p.y, 0.f, extentM);
        }
        if (k > 0) rv.pts[k].surface = std::min(rv.pts[k].surface, rv.pts[k - 1].surface);
    }
    if (ground) {
        cutIntoGround(rv, hs, ground, sampleM);
        m = rv.pts.size();
        s.assign(m, 0.f);
    }
    for (std::size_t k = 1; k < m; ++k) s[k] = s[k - 1] + detail::dist(rv.pts[k - 1].p, rv.pts[k].p);
    for (std::size_t k = 0; k < m; ++k) {
        RiverPoint& p = rv.pts[k];
        p.bed = p.surface - p.depth;
        const float span = std::max(2 * p.width, 2 * c);
        std::size_t a = k, b = k;
        while (a > 0 && s[k] - s[a] < span) --a;
        while (b + 1 < m && s[b] - s[k] < span) ++b;
        p.slope = (rv.pts[a].surface - rv.pts[b].surface) / std::max(1e-3f, s[b] - s[a]);
        // riffles and pools alternate every ~6 widths on moderate reaches (Leopold)
        const float cycle = std::sin(s[k] / std::max(1.f, 6 * p.width) * 6.2831853f);
        if (p.slope >= hs.rapidSlope) p.reach = Reach::Rapid;
        else if (p.slope >= hs.riffleSlope || (p.slope >= hs.riffleSlope * 0.3f && cycle > 0.55f)) p.reach = Reach::Riffle;
        else p.reach = Reach::Run;
    }
    if (rv.fromLake >= 0)
        for (std::size_t k = 0; k < m && s[k] < 3 * c; ++k) rv.pts[k].reach = Reach::Riffle;
    // a riffle runs shallower and wider than the pool above it (that is where fords are),
    // eased in and out along the river
    std::vector<float> shallow(m), tmp(m);
    for (std::size_t k = 0; k < m; ++k) shallow[k] = rv.pts[k].reach == Reach::Run ? 0.f : 1.f;
    for (int pass = 0; pass < 3; ++pass) {
        for (std::size_t k = 0; k < m; ++k) {
            float sum = 0;
            int cnt = 0;
            for (std::size_t q = k >= 3 ? k - 3 : 0; q <= std::min(m - 1, k + 3); ++q) {
                sum += shallow[q];
                ++cnt;
            }
            tmp[k] = sum / float(cnt);
        }
        shallow.swap(tmp);
    }
    for (std::size_t k = 0; k < m; ++k) {
        RiverPoint& p = rv.pts[k];
        p.depth *= 1 - hs.riffleShallowing * shallow[k];
        p.width *= 1 + 0.5f * hs.riffleShallowing * shallow[k];
        p.bed = p.surface - p.depth;
    }
}

// The rivers' segment index and the fields the water gives (channel, riffle, shore, water depth).
void riverIndexAndFields(Landscape& l) {
    const HydrologySettings& hs = l.settings.hydrology;
    const int n = l.n();
    const float c = l.cellM();
    auto& h = l.ground.heights;
    const std::size_t cells = h.size();
    auto& F = l.fields;
    // The segment index the ground and water queries use.
    std::vector<Segment> segs;
    auto Hg = [&](float x, float y) { return detail::sampleField(h, n, c, {x, y}); };
    for (std::size_t ri = 0; ri < l.rivers.size(); ++ri) {
        const River& rv = l.rivers[ri];
        for (std::size_t k = 0; k + 1 < rv.pts.size(); ++k) {
            const RiverPoint& a = rv.pts[k];
            const float half = 0.5f * std::max(a.width, rv.pts[k + 1].width);
            float rise = 0;
            for (int q = 0; q < 8; ++q)
                rise = std::max(rise, Hg(a.p.x + Dx[q] * 2 * c, a.p.y + Dy[q] * 2 * c) - a.surface);
            const float reach = half + std::max(hs.bankWidthMin, half) + std::min(rise / std::max(0.05f, hs.bankSlope), 40.f) + 1;
            segs.push_back({a.p, rv.pts[k + 1].p, int(ri), int(k), reach});
        }
    }
    l.riverIndex.build(segs, 16.f, l.extentM());

    // Fields: channel, riffle, shore, water depth.
    std::vector<std::uint8_t> lakeCell(cells, 0);
    for (std::size_t k = 0; k < cells; ++k) lakeCell[k] = l.lakeId[k] >= 0;
    const std::vector<float> toLake = distanceFrom(lakeCell, n, c);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = std::size_t(j * n + i);
            const P2 p{float(i) * c, float(j) * c};
            float edge = 1e9f, surf = 0, half = 0;
            Reach reach = Reach::Run;
            l.riverIndex.near(p, [&](const Segment& sg) {
                float t = 0;
                const float dd = detail::segmentDistance(p, sg.a, sg.b, t);
                const RiverPoint& a = l.rivers[std::size_t(sg.owner)].pts[std::size_t(sg.index)];
                const RiverPoint& b = l.rivers[std::size_t(sg.owner)].pts[std::size_t(sg.index + 1)];
                const float hw = 0.5f * detail::lerp(a.width, b.width, t);
                if (dd - hw < edge) {
                    edge = dd - hw;
                    surf = detail::lerp(a.surface, b.surface, t);
                    half = hw;
                    reach = t < 0.5f ? a.reach : b.reach;
                }
            });
            const float inChannel = std::clamp(0.5f - edge / c, 0.f, 1.f);
            F[int(Field::Channel)][k] = inChannel;
            F[int(Field::Riffle)][k] = reach == Reach::Run ? 0.f : (reach == Reach::Rapid ? 1.f : 0.7f) *
                                                                    (1 - detail::smoothstep(0, std::max(half, c), edge));
            const float riverShore = 1 - detail::smoothstep(0, hs.shoreBandM, std::max(0.f, edge));
            const float lakeShore = lakeCell[k] ? 1.f : 1 - detail::smoothstep(0, hs.shoreBandM, toLake[k]);
            F[int(Field::Shore)][k] = std::max(riverShore, lakeShore);
            float depth = 0;
            if (lakeCell[k]) depth = std::max(0.f, l.lakes[std::size_t(l.lakeId[k])].level - h[k]);
            if (edge < 0) depth = std::max(depth, surf - l.groundAt(p));
            F[int(Field::WaterDepth)][k] = depth;
        }
}

} // namespace

void buildHydrology(Landscape& l) {
    const HydrologySettings& hs = l.settings.hydrology;
    const int n = l.n();
    const float c = l.cellM();
    auto& h = l.ground.heights;
    const std::size_t cells = h.size();
    auto& F = l.fields;

    // 1. Hollows: lakes where deep and wide enough, marsh where not.
    std::vector<float> spill = h;
    terrain_gen::fillDepressions(spill, n, n, 0.f);
    l.lakeId.assign(cells, -1);
    std::vector<int> comp(cells, -1);
    for (std::size_t s = 0; s < cells; ++s) {
        if (comp[s] >= 0 || spill[s] - h[s] < 1e-3f) continue;
        std::vector<int> members;
        std::vector<int> stack{int(s)};
        comp[s] = int(s);
        float maxDepth = 0, level = spill[s];
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            members.push_back(k);
            maxDepth = std::max(maxDepth, spill[std::size_t(k)] - h[std::size_t(k)]);
            level = std::max(level, spill[std::size_t(k)]);
            const int i = k % n, j = k / n;
            for (int q = 0; q < 8; ++q) {
                const int a = i + Dx[q], b = j + Dy[q];
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                const std::size_t nk = std::size_t(b * n + a);
                if (comp[nk] >= 0 || spill[nk] - h[nk] < 1e-3f) continue;
                comp[nk] = int(s);
                stack.push_back(int(nk));
            }
        }
        std::sort(members.begin(), members.end());
        const float area = float(members.size()) * c * c;
        if (maxDepth >= hs.lakeMinDepthM && area >= hs.lakeMinAreaM2) {
            Lake lake;
            lake.level = level;
            lake.areaM2 = area;
            lake.maxDepthM = maxDepth;
            double cx = 0, cy = 0;
            for (const int k : members) {
                l.lakeId[std::size_t(k)] = int(l.lakes.size());
                cx += (k % n) * c;
                cy += (k / n) * c;
            }
            lake.centre = {float(cx / double(members.size())), float(cy / double(members.size()))};
            l.lakes.push_back(lake);
        } else {
            for (const int k : members) {
                const std::size_t kk = std::size_t(k);
                if (spill[kk] - h[kk] > 0.05f) F[int(Field::Marsh)][kk] = 1;
                h[kk] = std::max(h[kk], spill[kk] - hs.marshDepthM);
            }
        }
    }

    // 2. Drainage over the depression-free surface; rain grows with height.
    std::vector<float> filled = h;
    terrain_gen::fillDepressions(filled, n, n, 1e-3f);
    const Drainage d = drain(filled, n, l.seed ^ 0xD8D8u);
    float hmin = std::numeric_limits<float>::infinity(), hmax = -hmin;
    for (const float v : h) {
        hmin = std::min(hmin, v);
        hmax = std::max(hmax, v);
    }
    std::vector<float> area(cells);
    for (std::size_t k = 0; k < cells; ++k)
        area[k] = c * c * (1 + hs.orographic * (h[k] - hmin) / std::max(1.f, hmax - hmin));

    // Rivers from beyond the border: they come in where a valley meets the border and has the
    // longest way across the region.
    if (!hs.inflowKm2.empty()) {
        std::vector<int> len(cells, 0);
        for (const int k : d.order) {
            const int r = d.recv[std::size_t(k)];
            len[std::size_t(k)] = r == k ? 0 : len[std::size_t(r)] + 1;
        }
        std::vector<int> ring;
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i)
                if (i == 1 || j == 1 || i == n - 2 || j == n - 2) ring.push_back(j * n + i);
        std::stable_sort(ring.begin(), ring.end(), [&](int a, int b) { return len[std::size_t(a)] > len[std::size_t(b)]; });
        std::vector<int> chosen;
        for (const int k : ring) {
            if (chosen.size() >= hs.inflowKm2.size()) break;
            const P2 p{float(k % n) * c, float(k / n) * c};
            bool apart = true;
            for (const int o : chosen)
                if (detail::dist(p, {float(o % n) * c, float(o / n) * c}) < l.extentM() * 0.35f) apart = false;
            if (!apart) continue;
            area[std::size_t(k)] += hs.inflowKm2[chosen.size()] * 1e6f;
            chosen.push_back(k);
        }
    }
    for (auto it = d.order.rbegin(); it != d.order.rend(); ++it) {
        const int r = d.recv[std::size_t(*it)];
        if (r != *it) area[std::size_t(r)] += area[std::size_t(*it)];
    }
    l.catchmentM2 = area;

    // 3. Channels and the rivers in them, traced from each mouth up the main stem.
    std::vector<std::uint8_t> channel(cells, 0);
    for (std::size_t k = 0; k < cells; ++k) channel[k] = area[k] >= hs.channelMinKm2 * 1e6f && l.lakeId[k] < 0;
    std::vector<std::vector<int>> donors(cells);
    for (std::size_t k = 0; k < cells; ++k) {
        const int r = d.recv[k];
        if (r != int(k) && channel[k]) donors[std::size_t(r)].push_back(int(k));
    }
    for (auto& v : donors)
        std::sort(v.begin(), v.end(), [&](int a, int b) {
            return area[std::size_t(a)] != area[std::size_t(b)] ? area[std::size_t(a)] > area[std::size_t(b)] : a < b;
        });
    struct Start {
        int cell, intoRiver, intoLake;
    };
    std::vector<Start> starts;
    for (std::size_t k = 0; k < cells; ++k) {
        if (!channel[k]) continue;
        const int r = d.recv[k];
        if (r == int(k)) starts.push_back({int(k), -1, -1});
        else if (l.lakeId[std::size_t(r)] >= 0) starts.push_back({int(k), -1, l.lakeId[std::size_t(r)]});
    }
    std::stable_sort(starts.begin(), starts.end(), [&](const Start& a, const Start& b) {
        return area[std::size_t(a.cell)] > area[std::size_t(b.cell)];
    });
    std::vector<int> riverOfCell(cells, -1);
    auto surfaceOf = [&](int k, float depth) { return filled[std::size_t(k)] - hs.freeboardM - 0.3f * depth; };
    auto geometry = [&](float q, float& w, float& dep) {
        w = std::max(hs.minWidthM, hs.widthCoef * std::pow(q, hs.widthExp));
        dep = std::max(hs.minDepthM, hs.depthCoef * std::pow(q, hs.depthExp));
    };
    std::deque<Start> work(starts.begin(), starts.end());
    while (!work.empty()) {
        const Start st = work.front();
        work.pop_front();
        if (riverOfCell[std::size_t(st.cell)] >= 0) continue;
        const int id = int(l.rivers.size());
        std::vector<int> path{st.cell};
        std::vector<std::pair<int, int>> branches;   // (donor cell, path position from the mouth)
        int cur = st.cell;
        riverOfCell[std::size_t(cur)] = id;
        while (true) {
            const auto& dn = donors[std::size_t(cur)];
            int next = -1;
            for (const int k : dn) {
                if (riverOfCell[std::size_t(k)] >= 0) continue;
                if (next < 0) next = k;
                else branches.push_back({k, int(path.size()) - 1});
            }
            if (next < 0) break;
            path.push_back(next);
            riverOfCell[std::size_t(next)] = id;
            cur = next;
        }
        std::reverse(path.begin(), path.end());
        River river;
        river.intoRiver = st.intoRiver;
        river.intoLake = st.intoLake;
        river.catchmentKm2 = area[std::size_t(path.back())] * 1e-6f;
        for (const int k : path) {
            RiverPoint rp;
            rp.p = {float(k % n) * c, float(k / n) * c};
            rp.discharge = hs.runoffM3sKm2 * area[std::size_t(k)] * 1e-6f;
            geometry(rp.discharge, rp.width, rp.depth);
            rp.surface = surfaceOf(k, rp.depth);
            river.pts.push_back(rp);
        }
        // a lake upstream of the source: this river is its outflow
        for (int q = 0; q < 8; ++q) {
            const int s = path.front(), a = s % n + Dx[q], b = s / n + Dy[q];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const int lk = l.lakeId[std::size_t(b * n + a)];
            if (lk >= 0 && d.recv[std::size_t(b * n + a)] == s) {
                river.fromLake = lk;
                if (l.lakes[std::size_t(lk)].outflow < 0) l.lakes[std::size_t(lk)].outflow = id;
                break;
            }
        }
        // the mouth reaches into what it joins
        const int mouth = path.back(), r = d.recv[std::size_t(mouth)];
        if (r != mouth) {
            RiverPoint end = river.pts.back();
            end.p = {float(r % n) * c, float(r / n) * c};
            if (st.intoLake >= 0) end.surface = std::min(end.surface, l.lakes[std::size_t(st.intoLake)].level);
            else end.surface = std::min(end.surface, surfaceOf(r, end.depth));
            river.pts.push_back(end);
        }
        l.rivers.push_back(std::move(river));
        // tributaries join at the cell they drain into
        for (const auto& branch : branches) work.push_back({branch.first, id, -1});
    }

    // 4. Shape: smooth the cell path, swing it on flat reaches, keep the surface falling.
    const GroundFn land = [&](float x, float y) { return detail::sampleField(h, n, c, {x, y}); };
    for (std::size_t ri = 0; ri < l.rivers.size(); ++ri)
        shapeRiverIn(l.rivers[ri], hs, c, detail::hash(l.seed, int(ri), 0x3EA0), l.extentM(), true, land, c);

    riverIndexAndFields(l);
    std::vector<float> drainH(cells, 0.f);
    for (const int k : d.order) {
        const std::size_t kk = std::size_t(k);
        const int r = d.recv[kk];
        if (l.lakeId[kk] >= 0) drainH[kk] = l.lakes[std::size_t(l.lakeId[kk])].level;
        else if (channel[kk]) drainH[kk] = surfaceOf(k, 0);
        else if (r == k) drainH[kk] = h[kk];
        else drainH[kk] = drainH[std::size_t(r)];
        F[int(Field::Hand)][kk] = std::max(0.f, h[kk] - drainH[kk]);
    }
}

} // namespace lr::landscape

namespace lr::landscape {

void shapeRiver(River& r, const HydrologySettings& hs, float cellM, std::uint32_t salt, bool reshape, const GroundFn& ground,
                float sampleM) {
    shapeRiverIn(r, hs, cellM, salt, -1.f, reshape, ground, sampleM);
}

// A tile over a macro world: its lakes and sea where the macro's still water stands over the ground,
// its rivers the macro network's (already shaped), the height above the drainage by the nearest water.
void buildHydrologyTile(Landscape& l, const Macro& m) {
    const int n = l.n();
    const float c = l.cellM();
    const auto& h = l.ground.heights;
    const std::size_t cells = h.size();
    auto world = [&](int i, int j) { return std::pair<double, double>{double(l.origin.x) + i * c, double(l.origin.y) + j * c}; };

    // still water: connected cells under the macro's surface, one lake each
    std::vector<float> still(cells, std::numeric_limits<float>::quiet_NaN());
    if (m.stillWater)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const auto [x, y] = world(i, j);
                const float s = m.stillWater(x, y);
                if (std::isfinite(s) && s > h[std::size_t(j * n + i)] + 0.02f) still[std::size_t(j * n + i)] = s;
            }
    l.lakeId.assign(cells, -1);
    l.lakes.clear();
    for (std::size_t s0 = 0; s0 < cells; ++s0) {
        if (!std::isfinite(still[s0]) || l.lakeId[s0] >= 0) continue;
        Lake lk;
        const int id = int(l.lakes.size());
        std::vector<int> stack{int(s0)};
        l.lakeId[s0] = id;
        double cx = 0, cy = 0;
        int count = 0;
        lk.level = still[s0];
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            const int i = k % n, j = k / n;
            ++count;
            cx += i * c, cy += j * c;
            lk.maxDepthM = std::max(lk.maxDepthM, still[std::size_t(k)] - h[std::size_t(k)]);
            for (int q = 0; q < 4; ++q) {
                const int a = i + Dx[q], b = j + Dy[q];
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                const std::size_t nk = std::size_t(b * n + a);
                if (l.lakeId[nk] >= 0 || !std::isfinite(still[nk]) || std::fabs(still[nk] - lk.level) > 0.5f) continue;
                l.lakeId[nk] = id;
                stack.push_back(int(nk));
            }
        }
        lk.areaM2 = float(count) * c * c;
        lk.centre = {float(cx / count), float(cy / count)};
        l.lakes.push_back(lk);
    }

    // rivers: the macro's, moved into the tile's coordinates
    l.rivers.clear();
    for (const River& r : m.rivers) {
        River t = r;
        for (RiverPoint& p : t.pts) p.p = {p.p.x - l.origin.x, p.p.y - l.origin.y};
        l.rivers.push_back(std::move(t));
    }
    l.catchmentM2.assign(cells, c * c);
    if (m.catchmentM2)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const auto [x, y] = world(i, j);
                l.catchmentM2[std::size_t(j * n + i)] = std::max(c * c, m.catchmentM2(x, y));
            }
    riverIndexAndFields(l);

    // height above the nearest water (Dijkstra from every wet cell, carrying its surface)
    constexpr float kFar = 30.f;
    std::vector<float> dist(cells, std::numeric_limits<float>::infinity()), surf(cells, 0.f);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const std::size_t k = std::size_t(j * n + i);
            float s = 0;
            if (l.lakeId[k] >= 0) s = l.lakes[std::size_t(l.lakeId[k])].level;
            else if (!l.waterAt({float(i) * c, float(j) * c}, &s)) continue;
            dist[k] = 0, surf[k] = s;
            open.push({0.f, int(k)});
        }
    const float maxDist = 400.f;
    while (!open.empty()) {
        const auto [d, k] = open.top();
        open.pop();
        if (d > dist[std::size_t(k)] || d > maxDist) continue;
        const int i = k % n, j = k / n;
        for (int q = 0; q < 8; ++q) {
            const int a = i + Dx[q], b = j + Dy[q];
            if (a < 0 || b < 0 || a >= n || b >= n) continue;
            const std::size_t nk = std::size_t(b * n + a);
            const float nd = d + Dd[q] * c;
            if (nd < dist[nk]) {
                dist[nk] = nd, surf[nk] = surf[std::size_t(k)];
                open.push({nd, int(nk)});
            }
        }
    }
    for (std::size_t k = 0; k < cells; ++k)
        l.fields[int(Field::Hand)][k] = std::isfinite(dist[k]) ? std::max(0.f, h[k] - surf[k]) : kFar;
}

} // namespace lr::landscape
