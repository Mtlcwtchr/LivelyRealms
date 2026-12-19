// LR-378: every tree, bush, rock and log where the ground would grow or keep it, and nothing that
// hangs in the air. Groups go in order (canopy before understory before stones); within a group
// one Poisson-disc set of candidates (one a cell of `spacing`, the higher priority of two too close
// wins), thinned by how well the place suits the group's layers, and each kept candidate becomes
// the layer that suits it best by a weighted draw. Layers carry a clump field, so a kind forms
// stands and thickets instead of being salted evenly. The candidates hash from world cells, so a
// rect scattered alone gives what the whole region has there.
//
// Grounding: an object's base is the lowest ground under its footprint minus its sink: nothing
// stands with part of its foot in the air.

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "landscape/internal.hpp"
#include "landscape/landscape.hpp"

namespace lr::landscape {
namespace {

// set a little into the ground beyond the sink, for the ground between the footprint's samples
constexpr float kEmbedM = 0.03f;

struct Candidate {
    P2 p;
    float prio = 0;
    bool kept = false;   // passed the thinning
    int layer = -1;
    float fit = 0;
};

// Objects placed so far, by bucket, for the overlap test.
class Placed {
public:
    explicit Placed(float cell) : cell_(cell) {}
    void add(const Object& o) { map_[key(o.p)].push_back(o); }
    bool overlaps(P2 p, float r) const {
        const int i = int(std::floor(p.x / cell_)), j = int(std::floor(p.y / cell_));
        for (int dj = -2; dj <= 2; ++dj)
            for (int di = -2; di <= 2; ++di) {
                const auto it = map_.find(pack(i + di, j + dj));
                if (it == map_.end()) continue;
                for (const Object& o : it->second)
                    if (detail::dist(o.p, p) < o.radius + r) return true;
            }
        return false;
    }

private:
    static std::int64_t pack(int i, int j) { return (std::int64_t(i) << 32) ^ std::int64_t(std::uint32_t(j)); }
    std::int64_t key(P2 p) const { return pack(int(std::floor(p.x / cell_)), int(std::floor(p.y / cell_))); }
    float cell_;
    std::unordered_map<std::int64_t, std::vector<Object>> map_;
};

} // namespace

// LR-394: where a world point lies in its group's hard beds: 0 a bed's foot .. 1 its top; -1 off any (no beds,
// or in a gap between the runs)
float strataAt(const Group& G, double wx, double wy, float z, std::uint32_t seed) {
    const Group::Strata& t = G.strata;
    if (t.intervalM <= 0) return -1.f;
    const std::uint32_t gs = seed ^ detail::hashStr(G.id) ^ 0x57A7u;
    const float a = detail::unit(detail::mix32(gs)) * 6.2831853f;
    const P2 p{float(wx), float(wy)};
    const double zb = z + t.dip * (wx * std::cos(a) + wy * std::sin(a)) + t.waveAmpM * (detail::fbm01(p, t.waveM, 3, gs ^ 0x3u) - 0.5f) * 2;
    if (detail::fbm01(p, t.runM, 3, gs ^ 0x9u) < t.gap) return -1.f;
    const double q = zb / t.intervalM;
    // not every bed is hard (the soft ones weather into the slope): the walls irregular, not ploughed rows
    const double bed = std::floor(q);
    if (detail::unit(detail::hash(gs, int(bed), 0, 11)) >= t.hard) return -1.f;
    return float(q - bed);
}

namespace {

// LR-394 (owner: more sizes): where in its height range a thing falls: a smooth field (neighbours alike), a little
// of its own, the big ones rarer; or its own hash alone
float sizeAt(const Layer& L, double wx, double wy, std::uint32_t h, std::uint32_t seed) {
    const float own = detail::unit(h);
    if (L.sizeFieldM <= 0) return own;
    const float f = detail::smoothstep(0.32f, 0.68f, detail::fbm01(P2{float(wx), float(wy)}, L.sizeFieldM, 2, seed ^ detail::hashStr(L.id) ^ 0x512Eu));
    const float t = std::clamp(0.8f * f + 0.2f * own, 0.f, 1.f);
    return t * t;
}

float strataFit(const Layer& L, float at) {
    if (!L.hasStrata) return 1.f;
    if (at < 0) return 0.f;
    // a wall's layer takes a wider band: what it takes is drawn onto the middle line (bedLine)
    if (L.strataLine > 0) return (at >= L.strata.lo - L.strataLine && at <= L.strata.hi + L.strataLine) ? 1.f : 0.f;
    return L.strata.eval(at);
}

// LR-394: a wall's point moved up or down the slope onto its band's middle line (the walls run along the beds):
// false if the line is not near (over `reach` metres) or the ground there is no bed
template <class Ground>
bool bedLine(const Group& G, const Layer& L, double& wx, double& wy, float reach, std::uint32_t seed, const Ground& ground) {
    const float mid = 0.5f * (L.strata.lo + L.strata.hi);
    const double x0 = wx, y0 = wy;
    for (int it = 0; it < 3; ++it) {
        const float at = strataAt(G, wx, wy, ground(wx, wy), seed);
        if (at < 0) return false;
        const float dz = (mid - at) * G.strata.intervalM;
        if (std::abs(dz) < 0.05f) break;
        const float gx = (ground(wx + 1, wy) - ground(wx - 1, wy)) * 0.5f, gy = (ground(wx, wy + 1) - ground(wx, wy - 1)) * 0.5f;
        const float g2 = gx * gx + gy * gy;
        if (g2 < 0.25f) return false;   // under ~27 degrees: no wall
        wx += dz * gx / g2, wy += dz * gy / g2;
    }
    if (std::hypot(wx - x0, wy - y0) > reach) return false;
    const float at = strataAt(G, wx, wy, ground(wx, wy), seed);
    return at >= L.strata.lo && at <= L.strata.hi;
}

float clumpAt(const Layer& L, P2 p, std::uint32_t seed) {
    float v = 1.f;
    if (L.clump > 0 && L.clumpScaleM > 0) {
        const float f = detail::fbm01(p, L.clumpScaleM, 3, seed ^ detail::hashStr(L.id));
        v *= 1 - L.clump + L.clump * detail::smoothstep(0.42f, 0.62f, f);
    }
    // LR-381: Thomas cluster process. Parents sit one a cell of `parent_m` (with chance parent_p),
    // hashed in world metres; the intensity is the nearest parents' Gaussian bumps, so a kind forms
    // round stands and drifts with a dense heart and a thinning rim.
    if (L.cluster > 0 && L.clusterParentM > 0 && L.clusterSigmaM > 0) {
        const float P = L.clusterParentM, sg = L.clusterSigmaM;
        const std::uint32_t ls = seed ^ detail::hashStr(L.id) ^ 0xC1u;
        const int ci = int(std::floor(p.x / P)), cj = int(std::floor(p.y / P));
        const int reach = std::max(1, int(std::ceil(3 * sg / P)));
        float bump = 0;
        for (int dj = -reach; dj <= reach; ++dj)
            for (int di = -reach; di <= reach; ++di) {
                const std::uint32_t h = detail::hash(ls, ci + di, cj + dj, 7);
                if (detail::unit(h) >= L.clusterParentP) continue;
                const P2 c{(float(ci + di) + detail::unit(detail::mix32(h ^ 1u))) * P,
                           (float(cj + dj) + detail::unit(detail::mix32(h ^ 2u))) * P};
                const float d = detail::dist(c, p);
                bump += std::exp(-0.5f * d * d / (sg * sg));
            }
        v *= 1 - L.cluster + L.cluster * std::min(1.f, bump);
    }
    return v;
}

// LR-381: crowns placed so far, for the light under them and for neighbour affinities.
class Crowns {
public:
    explicit Crowns(float cell) : cell_(std::max(2.f, cell)) {}
    void add(const Object& o) { map_[key(o.p)].push_back(o); }
    // share of light the crowns over p take (1 = full shade), each by its layer's shade, the crown
    // denser at its heart
    template <class ShadeOf> float shadeAt(P2 p, ShadeOf&& shadeOf) const {
        float keep = 1;
        visit(p, [&](const Object& o) {
            const float sh = shadeOf(o.layer);
            if (sh <= 0 || o.draw <= 0) return;
            const float d = detail::dist(o.p, p) / o.draw;
            if (d < 1) keep *= 1 - sh * (1 - d * d);
        });
        return 1 - keep;
    }
    bool anyWithin(P2 p, int layer, float r) const {
        bool hit = false;
        visit(p, [&](const Object& o) {
            if (!hit && o.layer == layer && detail::dist(o.p, p) < r) hit = true;
        });
        return hit;
    }

private:
    template <class Fn> void visit(P2 p, Fn&& fn) const {
        const int i = int(std::floor(p.x / cell_)), j = int(std::floor(p.y / cell_));
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                const auto it = map_.find(pack(i + di, j + dj));
                if (it == map_.end()) continue;
                for (const Object& o : it->second) fn(o);
            }
    }
    static std::int64_t pack(int i, int j) { return (std::int64_t(i) << 32) ^ std::int64_t(std::uint32_t(j)); }
    std::int64_t key(P2 p) const { return pack(int(std::floor(p.x / cell_)), int(std::floor(p.y / cell_))); }
    float cell_;
    std::unordered_map<std::int64_t, std::vector<Object>> map_;
};

} // namespace

std::vector<Object> scatter(const Landscape& l, const Rect& r) {
    const Settings& s = l.settings;
    std::vector<Object> out;
    // How far outside `r` a decision can still reach into it (Poisson neighbours, overlaps).
    std::vector<float> maxR(s.groups.size(), 0.f);
    float maxRadius = 0.5f;
    for (const Layer& L : s.layers)
        if (L.group >= 0 && L.group < int(s.groups.size())) {
            maxR[std::size_t(L.group)] = std::max(maxR[std::size_t(L.group)], L.radiusM);
            maxRadius = std::max(maxRadius, L.radiusM);
        }
    float margin = 0;
    float reach = 0;
    for (const Layer& L : s.layers) {
        reach = std::max(reach, L.shade > 0 ? L.drawM : 0.f);
        for (const Layer::Near& nr : L.near) reach = std::max(reach, nr.radiusM);
    }
    for (std::size_t g = 0; g < s.groups.size(); ++g) margin += s.groups[g].spacingM + 2 * maxRadius + reach;
    const Rect ext{std::max(0.f, r.x0 - margin), std::max(0.f, r.y0 - margin), std::min(l.extentM(), r.x1 + margin),
                   std::min(l.extentM(), r.y1 + margin)};
    Placed placed(std::max(2.f, maxRadius * 2));
    // crowns and neighbour reach: the widest of crowns and near-radii
    float crownCell = 4;
    for (const Layer& L : s.layers) {
        crownCell = std::max(crownCell, L.shade > 0 ? L.drawM : 0.f);
        for (const Layer::Near& nr : L.near) crownCell = std::max(crownCell, nr.radiusM);
    }
    Crowns crowns(crownCell);
    auto shadeOf = [&](std::uint16_t layer) { return s.layers[layer].shade; };
    bool anyShade = false;
    // only crowns that shade and layers someone is drawn to go into the index
    std::vector<char> indexed(s.layers.size(), 0);
    for (std::size_t q = 0; q < s.layers.size(); ++q) {
        anyShade = anyShade || s.layers[q].shade > 0;
        if (s.layers[q].shade > 0) indexed[q] = 1;
        for (const Layer::Near& nr : s.layers[q].near) indexed[std::size_t(nr.layer)] = 1;
    }
    std::vector<Object> all;
    const std::uint32_t seed = l.seed;

    for (std::size_t gi = 0; gi < s.groups.size(); ++gi) {
        const Group& G = s.groups[gi];
        const float sp = std::max(0.25f, G.spacingM);
        std::vector<int> layers;
        for (std::size_t li = 0; li < s.layers.size(); ++li)
            if (s.layers[li].group == int(gi)) layers.push_back(int(li));
        if (layers.empty()) continue;
        // candidate cells in world metres (origin: a tile's corner), so neighbouring tiles agree
        const double ox = l.origin.x, oy = l.origin.y;
        const int i0 = int(std::floor((ext.x0 + ox) / sp)) - 1, i1 = int(std::floor((ext.x1 + ox) / sp)) + 1;
        const int j0 = int(std::floor((ext.y0 + oy) / sp)) - 1, j1 = int(std::floor((ext.y1 + oy) / sp)) + 1;
        const int w = i1 - i0 + 1, hgt = j1 - j0 + 1;
        std::vector<Candidate> cand(std::size_t(w) * std::size_t(hgt));
        const std::uint32_t gs = seed ^ detail::hashStr(G.id);
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                Candidate& cd = cand[std::size_t(j - j0) * std::size_t(w) + std::size_t(i - i0)];
                const std::uint32_t h0 = detail::hash(gs, i, j, 1);
                const P2 wp{float((double(i) + detail::unit(h0)) * sp),
                            float((double(j) + detail::unit(detail::mix32(h0 ^ 0xA5A5u))) * sp)};
                cd.p = {float(wp.x - ox), float(wp.y - oy)};
                cd.prio = detail::unit(detail::hash(gs, i, j, 2));
                if (!l.inside(cd.p)) continue;
                bool kept = false;
                for (const KeepOut& k : l.keepOut)
                    if (detail::dist(k.c, cd.p) < k.r) kept = true;
                if (kept) continue;
                auto f = l.fieldsAt(cd.p);
                // LR-381: the light under the crowns placed so far (earlier groups), not the averaged canopy
                if (anyShade && gi > 0) f[int(Field::Light)] = f[int(Field::Sun)] * (1 - crowns.shadeAt(cd.p, shadeOf));
                // LR-390: the tier's ground first (a tree needs soil for its roots: none on bare rock)
                const float tier = G.niche.terms.empty() ? 1.f : G.niche.eval(f);
                if (tier <= 0.f) continue;
                const float bed = strataAt(G, wp.x, wp.y, l.groundAt(cd.p), seed);
                float sum = 0;
                std::array<float, 64> fit{};
                for (std::size_t q = 0; q < layers.size() && q < fit.size(); ++q) {
                    const Layer& L = s.layers[std::size_t(layers[q])];
                    float v = L.weight * tier * L.niche.eval(f) * strataFit(L, bed);
                    if (v > 0) v *= clumpAt(L, wp, seed);   // the costly parts only where the niche allows
                    if (v > 0)
                    for (const Layer::Near& nr : L.near) {
                        const bool by = crowns.anyWithin(cd.p, nr.layer, nr.radiusM);
                        v *= nr.gain >= 0 ? (by ? 1 + nr.gain : 1.f) : (by ? std::max(0.f, 1 + nr.gain) : 1.f);
                    }
                    fit[q] = v;
                    sum += fit[q];
                }
                const float accept = std::clamp(sum, 0.f, 1.f) * G.density;
                if (detail::unit(detail::hash(gs, i, j, 3)) >= accept) continue;
                cd.kept = true;
                float pick = detail::unit(detail::hash(gs, i, j, 4)) * sum;
                for (std::size_t q = 0; q < layers.size() && q < fit.size(); ++q) {
                    if (pick < fit[q] || q + 1 == layers.size()) {
                        cd.layer = layers[q];
                        cd.fit = fit[q] / std::max(1e-6f, s.layers[std::size_t(layers[q])].weight);
                        break;
                    }
                    pick -= fit[q];
                }
            }
        for (int j = j0 + 1; j < j1; ++j)
            for (int i = i0 + 1; i < i1; ++i) {
                const Candidate& cd = cand[std::size_t(j - j0) * std::size_t(w) + std::size_t(i - i0)];
                if (!cd.kept || cd.layer < 0) continue;
                if (cd.p.x < ext.x0 || cd.p.y < ext.y0 || cd.p.x >= ext.x1 || cd.p.y >= ext.y1) continue;
                bool beaten = false;
                for (int dj = -1; dj <= 1 && !beaten; ++dj)
                    for (int di = -1; di <= 1 && !beaten; ++di) {
                        if (!di && !dj) continue;
                        const Candidate& o = cand[std::size_t(j + dj - j0) * std::size_t(w) + std::size_t(i + di - i0)];
                        if (o.kept && o.layer >= 0 && detail::dist(o.p, cd.p) < sp && o.prio > cd.prio) beaten = true;
                    }
                if (beaten) continue;
                const Layer& L = s.layers[std::size_t(cd.layer)];
                P2 at = cd.p;
                if (L.strataLine > 0) {
                    double wx = double(at.x) + ox, wy = double(at.y) + oy;
                    auto ground = [&](double x, double y) { return l.groundAt(P2{float(x - ox), float(y - oy)}); };
                    if (!bedLine(G, L, wx, wy, sp, seed, ground)) continue;
                    at = P2{float(wx - ox), float(wy - oy)};
                    if (!l.inside(at) || L.niche.eval(l.fieldsAt(at)) <= 0.f) continue;
                }
                const std::uint32_t hs = detail::hash(gs, i, j, 5);
                const float t = sizeAt(L, double(at.x) + ox, double(at.y) + oy, hs, seed);
                // better ground grows bigger
                const float height = detail::lerp(L.heightMin, L.heightMax, t) * (0.7f + 0.3f * std::clamp(cd.fit, 0.f, 1.f));
                const float scale = height / std::max(1e-3f, L.heightMax);
                Object o;
                o.layer = std::uint16_t(cd.layer);
                o.p = at;
                o.radius = L.radiusM * scale;
                o.draw = L.drawM * scale;
                o.height = height;
                o.yaw = detail::unit(detail::mix32(hs)) * 6.2831853f;
                // footprint: centre and two rings (rim and half-way), so no part of the foot is in the air
                const bool wetCentre = l.waterAt(o.p);
                float lowest = l.groundAt(o.p);
                int wetCount = wetCentre ? 1 : 0;
                for (int q = 0; q < 16; ++q) {
                    const float a = float(q) * 0.3926991f;
                    for (const float k : {1.f, 0.5f}) {
                        const P2 rim{o.p.x + std::cos(a) * o.radius * k, o.p.y + std::sin(a) * o.radius * k};
                        lowest = std::min(lowest, l.groundAt(rim));
                        if (k == 1.f) wetCount += l.waterAt(rim) ? 1 : 0;
                    }
                }
                if (L.water == WaterMode::No && wetCount > 0) continue;
                if (L.water == WaterMode::Only && !wetCentre) continue;
                if (l.trailEdgeDistance(o.p) < o.radius + 0.3f) continue;
                if (placed.overlaps(o.p, o.radius)) continue;
                o.z = lowest - L.sink * height - kEmbedM;
                placed.add(o);
                if (indexed[o.layer]) crowns.add(o);
                all.push_back(o);
            }
    }
    for (const Object& o : all)
        if (r.contains(o.p)) out.push_back(o);
    return out;
}

} // namespace lr::landscape

namespace lr::landscape {

void farObjects(const Settings& s, std::uint32_t seed, const std::string& group, double x0, double y0, double x1,
                double y1, float keep, float cellM, const std::function<std::array<float, kFieldCount>(double, double)>& fields,
                std::vector<FarObject>& out) {
    if (keep <= 0) return;
    for (std::size_t gi = 0; gi < s.groups.size(); ++gi) {
        const Group& G = s.groups[gi];
        if (G.id != group) continue;
        const float sp = std::max(0.25f, G.spacingM);
        std::vector<int> layers;
        for (std::size_t li = 0; li < s.layers.size(); ++li)
            if (s.layers[li].group == int(gi)) layers.push_back(int(li));
        if (layers.empty()) return;
        const std::size_t nl = std::min<std::size_t>(layers.size(), 64);
        const std::uint32_t gs = seed ^ detail::hashStr(G.id);
        // what depends on the place (the fields, the tier's and the layers' niches, their clumps): on a grid of cellM,
        // bilinear between (a far chunk's candidates are hundreds of thousands); per candidate only its hashes
        const double cell = std::max(1.0, double(cellM));
        const int nx = int(std::ceil((x1 - x0) / cell)) + 1, ny = int(std::ceil((y1 - y0) / cell)) + 1;
        std::vector<float> fitGrid(std::size_t(nx) * std::size_t(ny) * nl, 0.f);
        std::vector<float> elevGrid(std::size_t(nx) * std::size_t(ny), 0.f);   // LR-394: the beds by the height
        bool beds = false;
        for (std::size_t q = 0; q < nl; ++q) beds = beds || s.layers[std::size_t(layers[q])].hasStrata;
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const double wx = x0 + i * cell, wy = y0 + j * cell;
                std::array<float, kFieldCount> f = fields(wx, wy);
                f[int(Field::Light)] = f[int(Field::Sun)];
                elevGrid[std::size_t(j) * std::size_t(nx) + std::size_t(i)] = f[int(Field::Elevation)];
                const float tier = G.niche.terms.empty() ? 1.f : G.niche.eval(f);
                float* fit = &fitGrid[(std::size_t(j) * std::size_t(nx) + std::size_t(i)) * nl];
                if (tier <= 0.f) continue;
                for (std::size_t q = 0; q < nl; ++q) {
                    const Layer& L = s.layers[std::size_t(layers[q])];
                    float v = L.weight * tier * L.niche.eval(f);
                    if (v > 0) v *= clumpAt(L, P2{float(wx), float(wy)}, seed);
                    fit[q] = std::max(0.f, v);
                }
            }
        std::array<float, 64> fit{};
        auto fitAt = [&](double x, double y) {
            const double fx = std::clamp((x - x0) / cell, 0.0, double(nx - 1)), fy = std::clamp((y - y0) / cell, 0.0, double(ny - 1));
            const int i = std::min(int(fx), std::max(0, nx - 2)), j = std::min(int(fy), std::max(0, ny - 2));
            const int i1 = std::min(i + 1, nx - 1), j1 = std::min(j + 1, ny - 1);
            const float tx = float(fx - i), ty = float(fy - j);
            const float* a = &fitGrid[(std::size_t(j) * std::size_t(nx) + std::size_t(i)) * nl];
            const float* b = &fitGrid[(std::size_t(j) * std::size_t(nx) + std::size_t(i1)) * nl];
            const float* c = &fitGrid[(std::size_t(j1) * std::size_t(nx) + std::size_t(i)) * nl];
            const float* d = &fitGrid[(std::size_t(j1) * std::size_t(nx) + std::size_t(i1)) * nl];
            float sum = 0;
            for (std::size_t q = 0; q < nl; ++q) {
                fit[q] = (a[q] * (1 - tx) + b[q] * tx) * (1 - ty) + (c[q] * (1 - tx) + d[q] * tx) * ty;
                sum += fit[q];
            }
            return sum;
        };
        auto posOf = [&](int i, int j) {
            const std::uint32_t h0 = detail::hash(gs, i, j, 1);
            return std::make_pair((double(i) + detail::unit(h0)) * sp, (double(j) + detail::unit(detail::mix32(h0 ^ 0xA5A5u))) * sp);
        };
        auto elevAt = [&](double x, double y) {
            const double fx = std::clamp((x - x0) / cell, 0.0, double(nx - 1)), fy = std::clamp((y - y0) / cell, 0.0, double(ny - 1));
            const int ei = std::min(int(fx), std::max(0, nx - 2)), ej = std::min(int(fy), std::max(0, ny - 2));
            const int ei1 = std::min(ei + 1, nx - 1), ej1 = std::min(ej + 1, ny - 1);
            const float tx = float(fx - ei), ty = float(fy - ej);
            auto E = [&](int a, int b) { return elevGrid[std::size_t(b) * std::size_t(nx) + std::size_t(a)]; };
            return (E(ei, ej) * (1 - tx) + E(ei1, ej) * tx) * (1 - ty) + (E(ei, ej1) * (1 - tx) + E(ei1, ej1) * tx) * ty;
        };
        const int i0 = int(std::floor(x0 / sp)) - 1, i1 = int(std::floor(x1 / sp)) + 1;
        const int j0 = int(std::floor(y0 / sp)) - 1, j1 = int(std::floor(y1 / sp)) + 1;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                // the rank first (a hash): the far view looks at the kept share only
                const float rank = detail::unit(detail::hash(gs, i, j, 6));
                if (rank >= keep) continue;
                const auto [wx, wy] = posOf(i, j);
                if (wx < x0 || wy < y0 || wx >= x1 || wy >= y1) continue;
                float sum = fitAt(wx, wy);
                if (beds) {
                    const float bed = strataAt(G, wx, wy, elevAt(wx, wy), seed);
                    sum = 0;
                    for (std::size_t q = 0; q < nl; ++q) sum += (fit[q] *= strataFit(s.layers[std::size_t(layers[q])], bed));
                }
                const float accept = std::clamp(sum, 0.f, 1.f) * G.density;
                if (accept <= 0.f || detail::unit(detail::hash(gs, i, j, 3)) >= accept) continue;
                // the Poisson thinning: a neighbour closer than the spacing with a higher priority, taken as kept
                // as likely as this one (its own ground is about the same)
                const float prio = detail::unit(detail::hash(gs, i, j, 2));
                bool beaten = false;
                for (int dj = -1; dj <= 1 && !beaten; ++dj)
                    for (int di = -1; di <= 1 && !beaten; ++di) {
                        if (!di && !dj) continue;
                        if (detail::unit(detail::hash(gs, i + di, j + dj, 2)) <= prio) continue;
                        if (detail::unit(detail::hash(gs, i + di, j + dj, 3)) >= accept) continue;
                        const auto [nx2, ny2] = posOf(i + di, j + dj);
                        if (std::hypot(nx2 - wx, ny2 - wy) < sp) beaten = true;
                    }
                if (beaten) continue;
                int layer = layers[nl - 1];
                float lfit = 0;
                float pick = detail::unit(detail::hash(gs, i, j, 4)) * sum;
                for (std::size_t q = 0; q < nl; ++q) {
                    if (pick < fit[q] || q + 1 == nl) {
                        layer = layers[q];
                        lfit = fit[q] / std::max(1e-6f, s.layers[std::size_t(layers[q])].weight);
                        break;
                    }
                    pick -= fit[q];
                }
                const Layer& L = s.layers[std::size_t(layer)];
                double ox = wx, oy = wy;
                if (L.strataLine > 0 && !bedLine(G, L, ox, oy, sp, seed, elevAt)) continue;
                const std::uint32_t hs = detail::hash(gs, i, j, 5);
                FarObject o;
                o.layer = std::uint16_t(layer);
                o.x = ox, o.y = oy;
                o.height = detail::lerp(L.heightMin, L.heightMax, sizeAt(L, ox, oy, hs, seed)) * (0.7f + 0.3f * std::clamp(lfit, 0.f, 1.f));
                o.yaw = detail::unit(detail::mix32(hs)) * 6.2831853f;
                o.rank = rank;
                out.push_back(o);
            }
        return;
    }
}

} // namespace lr::landscape
