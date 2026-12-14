// LR-378: trails. People walk between the places worth going to (settlements, or the sites the land
// itself offers: flat, dry, near water, sunny), along the easy ground: least-cost paths over the
// grid where a climb costs by the square of its grade, deep water cannot be crossed and shallow
// water is waded at a ford. A later path prefers an existing one, so the trails grow into a
// network instead of parallel lines.

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

#include "landscape/internal.hpp"
#include "landscape/landscape.hpp"

namespace lr::landscape {
namespace {

constexpr int Dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int Dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float Dd[8] = {1, 1, 1, 1, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

std::vector<P2> smooth(const std::vector<P2>& in) {
    if (in.size() < 3) return in;
    std::vector<P2> out{in.front()};
    for (std::size_t k = 0; k + 1 < in.size(); ++k) {
        const P2 a = in[k], b = in[k + 1];
        out.push_back({a.x * 0.75f + b.x * 0.25f, a.y * 0.75f + b.y * 0.25f});
        out.push_back({a.x * 0.25f + b.x * 0.75f, a.y * 0.25f + b.y * 0.75f});
    }
    out.push_back(in.back());
    return out;
}

} // namespace

void buildTrails(Landscape& l, const std::vector<P2>& pois) {
    const TrailSettings& ts = l.settings.trails;
    const int n = l.n();
    const float c = l.cellM();
    const std::size_t cells = std::size_t(n) * std::size_t(n);
    const auto& F = l.fields;
    auto cellOf = [&](P2 p) {
        const int i = std::clamp(int(std::lround(p.x / c)), 0, n - 1), j = std::clamp(int(std::lround(p.y / c)), 0, n - 1);
        return j * n + i;
    };

    // Sites: the given places, or the best natural ones far enough apart.
    for (const P2& p : pois) l.sites.push_back({p, 1.f, true});
    if (pois.empty() && ts.autoSites > 0) {
        std::vector<std::pair<float, int>> scored;
        std::array<float, kFieldCount> at{};
        for (std::size_t k = 0; k < cells; ++k) {
            const int i = int(k) % n, j = int(k) / n;
            // not at the region's edge: the land beyond it is not known here
            const int margin = std::max(4, int(ts.siteMarginShare * float(n)));
            if (i < margin || j < margin || i >= n - margin || j >= n - margin) continue;
            for (int f = 0; f < kFieldCount; ++f) at[std::size_t(f)] = F[f][k];
            float s = ts.site.eval(at);
            if (s <= 0.05f) continue;
            // among equally good places: the inner land first, then the seed's choice
            const float off = std::hypot(float(i) / float(n) - 0.5f, float(j) / float(n) - 0.5f) * 2;
            s *= (1 - 0.4f * off) * (0.8f + 0.2f * detail::unit(detail::hash(l.seed, i, j, 0x517Eu)));
            scored.push_back({s, int(k)});
        }
        std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [s, k] : scored) {
            if (int(l.sites.size()) >= ts.autoSites) break;
            const P2 p{float(k % n) * c, float(k / n) * c};
            bool apart = true;
            for (const Site& o : l.sites)
                if (detail::dist(o.p, p) < ts.siteMinApartM) apart = false;
            if (apart) l.sites.push_back({p, s, false});
        }
    }

    // Links: a spanning tree over the sites by distance, plus a few to the next nearest.
    const int ns = int(l.sites.size());
    std::vector<std::pair<int, int>> links;
    if (ns > 1) {
        std::vector<std::uint8_t> in(std::size_t(ns), 0);
        in[0] = 1;
        for (int added = 1; added < ns; ++added) {
            float best = std::numeric_limits<float>::infinity();
            int ba = -1, bb = -1;
            for (int a = 0; a < ns; ++a)
                for (int b = 0; b < ns; ++b)
                    if (in[std::size_t(a)] && !in[std::size_t(b)]) {
                        const float dd = detail::dist(l.sites[std::size_t(a)].p, l.sites[std::size_t(b)].p);
                        if (dd < best) {
                            best = dd;
                            ba = a;
                            bb = b;
                        }
                    }
            in[std::size_t(bb)] = 1;
            links.push_back({ba, bb});
        }
        for (int a = 0; a < ns; ++a) {
            std::vector<std::pair<float, int>> near;
            for (int b = 0; b < ns; ++b)
                if (b != a) near.push_back({detail::dist(l.sites[std::size_t(a)].p, l.sites[std::size_t(b)].p), b});
            std::sort(near.begin(), near.end());
            int extra = 0;
            for (const auto& [dd, b] : near) {
                if (extra >= ts.extraLinks) break;
                const bool have = std::any_of(links.begin(), links.end(), [&](const auto& e) {
                    return (e.first == a && e.second == b) || (e.first == b && e.second == a);
                });
                if (have) continue;
                links.push_back({std::min(a, b), std::max(a, b)});
                ++extra;
            }
        }
        std::stable_sort(links.begin(), links.end(), [&](const auto& x, const auto& y) {
            return detail::dist(l.sites[std::size_t(x.first)].p, l.sites[std::size_t(x.second)].p) <
                   detail::dist(l.sites[std::size_t(y.first)].p, l.sites[std::size_t(y.second)].p);
        });
    }

    // Cells near a river channel: a move from or to one may cross the water.
    std::vector<std::uint8_t> nearRiver(cells, 0);
    for (std::size_t k = 0; k < cells; ++k) {
        if (F[int(Field::Shore)][k] < 0.5f) continue;
        const P2 p{float(int(k) % n) * c, float(int(k) / n) * c};
        l.riverIndex.near(p, [&](const Segment& sg) {
            float t = 0;
            const RiverPoint& a = l.rivers[std::size_t(sg.owner)].pts[std::size_t(sg.index)];
            if (detail::segmentDistance(p, sg.a, sg.b, t) - 0.5f * a.width < c) nearRiver[k] = 1;
        });
    }
    // The deepest water the move from a to b wades through (-1: it crosses none).
    auto crossing = [&](P2 a, P2 b, int* river) {
        float deepest = -1;
        const P2 mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        l.riverIndex.near(mid, [&](const Segment& sg) {
            const River& rv = l.rivers[std::size_t(sg.owner)];
            const RiverPoint& p = rv.pts[std::size_t(sg.index)];
            const RiverPoint& q = rv.pts[std::size_t(sg.index + 1)];
            // the move and the river's centre line cross, or the move ends in the channel
            const float d1 = (b.x - a.x) * (sg.a.y - a.y) - (b.y - a.y) * (sg.a.x - a.x);
            const float d2 = (b.x - a.x) * (sg.b.y - a.y) - (b.y - a.y) * (sg.b.x - a.x);
            const float d3 = (sg.b.x - sg.a.x) * (a.y - sg.a.y) - (sg.b.y - sg.a.y) * (a.x - sg.a.x);
            const float d4 = (sg.b.x - sg.a.x) * (b.y - sg.a.y) - (sg.b.y - sg.a.y) * (b.x - sg.a.x);
            float t = 0;
            const bool cross = (d1 > 0) != (d2 > 0) && (d3 > 0) != (d4 > 0);
            const bool inside = detail::segmentDistance(b, sg.a, sg.b, t) < 0.5f * detail::lerp(p.width, q.width, t);
            if (cross || inside) {
                const float depth = std::max(p.depth, q.depth);
                if (depth > deepest) {
                    deepest = depth;
                    if (river) *river = sg.owner;
                }
            }
        });
        return deepest;
    };

    // Least-cost paths (A*).
    std::vector<std::uint8_t> worn(cells, 0);
    const auto& h = l.ground.heights;
    auto pos = [&](int k) { return P2{float(k % n) * c, float(k / n) * c}; };
    auto stepCost = [&](int k, int nk, int q) -> float {
        const std::size_t kk = std::size_t(nk);
        if (l.lakeId[kk] >= 0) return -1;
        float extra = 0;
        if (nearRiver[kk] || nearRiver[std::size_t(k)]) {
            const float depth = crossing(pos(k), pos(nk), nullptr);
            if (depth > ts.fordMaxDepthM) return -1;
            if (depth >= 0) extra = ts.fordCost * c;
        }
        const float run = Dd[q] * c;
        const float grade = (h[kk] - h[std::size_t(k)]) / run;
        float cost = run * (1 + ts.gradeCost * grade * grade) * (1 + ts.forestCost * F[int(Field::Forest)][kk]);
        if (worn[kk]) cost *= ts.reuse;
        return cost + extra;
    };
    const float minStep = c * ts.reuse;
    for (const auto& [a, b] : links) {
        const int s = cellOf(l.sites[std::size_t(a)].p), g = cellOf(l.sites[std::size_t(b)].p);
        std::vector<float> cost(cells, std::numeric_limits<float>::infinity());
        std::vector<int> from(cells, -1);
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
        const float gx = float(g % n), gy = float(g / n);
        auto heur = [&](int k) { return std::hypot(float(k % n) - gx, float(k / n) - gy) * minStep; };
        cost[std::size_t(s)] = 0;
        open.push({heur(s), s});
        while (!open.empty()) {
            const auto [f, k] = open.top();
            open.pop();
            if (k == g) break;
            if (f - heur(k) > cost[std::size_t(k)] + 1e-3f) continue;
            const int i = k % n, j = k / n;
            for (int q = 0; q < 8; ++q) {
                const int ai = i + Dx[q], aj = j + Dy[q];
                if (ai < 0 || aj < 0 || ai >= n || aj >= n) continue;
                const int nk = aj * n + ai;
                const float sc = stepCost(k, nk, q);
                if (sc < 0) continue;
                const float nc = cost[std::size_t(k)] + sc;
                if (nc < cost[std::size_t(nk)]) {
                    cost[std::size_t(nk)] = nc;
                    from[std::size_t(nk)] = k;
                    open.push({nc + heur(nk), nk});
                }
            }
        }
        if (from[std::size_t(g)] < 0) continue;   // no way across without a ford
        std::vector<P2> pts;
        for (int k = g; k >= 0; k = from[std::size_t(k)]) {
            pts.push_back(pos(k));
            worn[std::size_t(k)] = 1;
            const int prev = from[std::size_t(k)];
            if (prev >= 0 && (nearRiver[std::size_t(k)] || nearRiver[std::size_t(prev)])) {
                int river = -1;
                const float depth = crossing(pos(prev), pos(k), &river);
                const P2 a = pos(prev), b = pos(k), mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
                const bool known = std::any_of(l.fords.begin(), l.fords.end(), [&](const Ford& f) { return detail::dist(f.p, mid) < 2 * c; });
                if (depth >= 0 && !known) l.fords.push_back({mid, river, depth});
            }
            if (k == s) break;
        }
        std::reverse(pts.begin(), pts.end());
        Trail t;
        t.pts = smooth(smooth(pts));
        t.width = ts.widthM;
        t.from = a;
        t.to = b;
        l.trails.push_back(std::move(t));
    }

    std::vector<Segment> segs;
    for (std::size_t ti = 0; ti < l.trails.size(); ++ti)
        for (std::size_t k = 0; k + 1 < l.trails[ti].pts.size(); ++k)
            segs.push_back({l.trails[ti].pts[k], l.trails[ti].pts[k + 1], int(ti), int(k), l.trails[ti].width * 2 + 4});
    l.trailIndex.build(segs, 16.f, l.extentM());
    auto& trail = l.fields[int(Field::Trail)];
    for (std::size_t k = 0; k < cells; ++k) {
        const P2 p{float(int(k) % n) * c, float(int(k) / n) * c};
        trail[k] = 1 - detail::smoothstep(0, ts.widthM * 1.5f, std::max(0.f, l.trailEdgeDistance(p)));
    }
}

} // namespace lr::landscape
