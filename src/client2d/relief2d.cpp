#include "client2d/relief2d.hpp"

#include <algorithm>
#include <cmath>

#include "sim/relief.hpp"

namespace lr::client2d {

using namespace lr::sim;

int ReliefRules::styleOf(const std::string& name) const {
    for (std::size_t i = 0; i < styles.size(); ++i)
        if (styles[i] == name) return int(i);
    return -1;
}

ReliefRules ReliefRules::fromJson(const Json& j) {
    ReliefRules r;
    if (!j.is_object()) return r;
    if (j.contains("styles") && j["styles"].is_array() && !j["styles"].empty()) {
        r.styles.clear();
        for (const auto& s : j["styles"])
            if (s.is_string()) r.styles.push_back(s.get<std::string>());
        if (r.styles.empty()) r.styles.push_back("stone");
    }
    if (j.contains("by_biome") && j["by_biome"].is_object())
        for (const auto& [b, s] : j["by_biome"].items())
            if (s.is_string())
                if (const int k = r.styleOf(s.get<std::string>()); k >= 0) r.byBiome[b] = k;
    if (j.contains("high") && j["high"].is_array())
        for (const auto& h : j["high"]) {
            const int k = r.styleOf(h.value("style", std::string()));
            if (k >= 0) r.high.push_back({h.value("from_level", 0), k});
        }
    std::sort(r.high.begin(), r.high.end(), [](const High& a, const High& b) { return a.fromLevel < b.fromLevel; });
    r.rampOnRoads = j.value("ramp_on_roads", true);
    r.gentleStyle = r.styleOf(j.value("gentle_style", std::string()));
    r.cliffSlope = j.value("cliff_slope", r.cliffSlope);
    r.slopeSpanM = std::max(1.0, j.value("slope_span_m", r.slopeSpanM));
    r.steepGround = groundFromName(j.value("steep_ground", std::string()), Ground::count);
    r.snowGround = groundFromName(j.value("snow_ground", std::string()), Ground::count);
    r.steepSlope = j.value("steep_slope", r.steepSlope);
    r.snowFromM = j.value("snow_from_m", r.snowFromM);
    r.earthGround = groundFromName(j.value("earth_ground", std::string()), Ground::count);
    r.earthBelowM = j.value("earth_below_m", r.earthBelowM);
    r.steepSpanM = std::max(1.0, j.value("steep_span_m", r.steepSpanM));
    r.steepNoise = j.value("steep_noise", r.steepNoise);
    r.snowNoiseM = j.value("snow_noise_m", r.snowNoiseM);
    r.snowSteepMax = j.value("snow_steep_max", r.snowSteepMax);
    r.noiseScaleM = std::max(1.0, j.value("noise_scale_m", r.noiseScaleM));
    if (j.contains("steep_over") && j["steep_over"].is_array())
        for (const auto& g : j["steep_over"])
            if (g.is_string())
                if (const Ground k = groundFromName(g.get<std::string>(), Ground::count); k != Ground::count) r.steepOver.push_back(k);
    return r;
}

void paintRelief(const World& w, const ReliefRules& rules, Grid2d& g) {
    g.level.clear();
    g.cliff.clear();
    g.cliffStyle.clear();
    g.cliffStyles.clear();
    g.height.clear();
    const Relief* rel = relief(w);
    if (!rel || g.w <= 0 || g.h <= 0) return;
    // LR-178: the corners' heights for the 3D view
    g.height.resize(std::size_t(g.w + 1) * std::size_t(g.h + 1));
    for (int y = 0; y <= g.h; ++y)
        for (int x = 0; x <= g.w; ++x)
            g.height[std::size_t(y) * std::size_t(g.w + 1) + std::size_t(x)] = float(rel->heightAt({double(g.x0 + x), double(g.y0 + y)}));
    // LR-178: rock on the steep slopes, snow on the heights. LR-179: the slope over a span
    // (not one cell) with a noisy threshold, earth on the low steeps, a ragged snow line
    if (rules.steepGround != Ground::count || rules.snowGround != Ground::count) {
        auto hash = [](int x, int y) {
            std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + 0x9e3779b9u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return double((h ^ (h >> 16)) & 0xffff) / 65535.0;
        };
        auto noise = [&](double x, double y, double scale) {   // 0..1, smooth, two octaves
            double sum = 0, amp = 1, tot = 0;
            for (int o = 0; o < 2; ++o) {
                const double fx = x / scale, fy = y / scale;
                const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
                double tx = fx - ix, ty = fy - iy;
                tx = tx * tx * (3 - 2 * tx), ty = ty * ty * (3 - 2 * ty);
                const double a = hash(ix + o * 57, iy), b = hash(ix + 1 + o * 57, iy), c = hash(ix + o * 57, iy + 1), d = hash(ix + 1 + o * 57, iy + 1);
                sum += amp * ((a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty);
                tot += amp, amp *= 0.5, scale *= 0.37;
            }
            return sum / tot;
        };
        const double sp = rules.steepSpanM / 2;
        for (int y = 0; y < g.h; ++y)
            for (int x = 0; x < g.w; ++x) {
                const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
                const Ground gi = Ground(g.ground[i]);
                const bool over = std::find(rules.steepOver.begin(), rules.steepOver.end(), gi) != rules.steepOver.end();
                if (!over) continue;
                const double wx = g.x0 + x + 0.5, wy = g.y0 + y + 0.5;
                const double h = rel->heightAt({wx, wy});
                const double gx = (rel->heightAt({wx + sp, wy}) - rel->heightAt({wx - sp, wy})) / (2 * sp);
                const double gy = (rel->heightAt({wx, wy + sp}) - rel->heightAt({wx, wy - sp})) / (2 * sp);
                const double slope = std::sqrt(gx * gx + gy * gy);
                const double n = noise(wx, wy, rules.noiseScaleM) - 0.5;   // -0.5..0.5
                if (rules.steepGround != Ground::count && slope > rules.steepSlope * (1.0 + 2.0 * rules.steepNoise * n))
                    g.ground[i] = std::uint8_t(rules.earthGround != Ground::count && h < rules.earthBelowM ? rules.earthGround : rules.steepGround);
                if (rules.snowGround != Ground::count && h + 2.0 * rules.snowNoiseM * n >= rules.snowFromM && slope * (1.0 + n) <= rules.snowSteepMax)
                    g.ground[i] = std::uint8_t(rules.snowGround);
            }
    }
    // the window's levels with a ring of neighbours round it
    const int W = g.w + 2, H = g.h + 2;
    std::vector<int> lv(std::size_t(W) * std::size_t(H), 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            lv[std::size_t(y) * std::size_t(W) + std::size_t(x)] = rel->levelAt({g.x0 + x - 1 + 0.5, g.y0 + y - 1 + 0.5});
    auto L = [&](int x, int y) { return lv[std::size_t(y + 1) * std::size_t(W) + std::size_t(x + 1)]; };
    const std::size_t n = std::size_t(g.w) * std::size_t(g.h);
    g.level.assign(n, 0);
    g.cliff.assign(n, 0);
    g.cliffStyle.assign(n, 0);
    g.cliffStyles = rules.styles;
    static const int dx[8] = {0, 1, 0, -1, 1, 1, -1, -1}, dy[8] = {-1, 0, 1, 0, -1, 1, 1, -1};
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(g.w) + std::size_t(x);
            const int own = L(x, y);
            g.level[i] = std::uint8_t(std::clamp(own, 0, 255));
            if (Ground(g.ground[i]) == Ground::water) continue;   // the bank is the land's, not a cliff in the river
            std::uint8_t mask = 0;
            int top = own, tx = x, ty = y;
            for (int d = 0; d < 8; ++d) {
                const int nl = L(x + dx[d], y + dy[d]);
                if (nl > own) {
                    mask |= std::uint8_t(1u << d);
                    if (nl > top) top = nl, tx = x + dx[d], ty = y + dy[d];
                }
            }
            if (!mask) continue;
            g.cliff[i] = mask;
            // the rock is the higher ground's
            const Vec2 hp{g.x0 + tx + 0.5, g.y0 + ty + 0.5};
            int style = 0;
            if (auto it = rules.byBiome.find(w.map().biomeAt(hp)); it != rules.byBiome.end()) style = it->second;
            for (const auto& h : rules.high)
                if (top >= h.fromLevel) style = h.style;
            if (rules.gentleStyle >= 0) {
                // the lie of the land round the step: a gentle rise is a bank
                const Vec2 c{g.x0 + x + 0.5, g.y0 + y + 0.5};
                const double s = rules.slopeSpanM;
                const double gx = rel->coarseAt({c.x + s, c.y}) - rel->coarseAt({c.x - s, c.y});
                const double gy = rel->coarseAt({c.x, c.y + s}) - rel->coarseAt({c.x, c.y - s});
                if (std::hypot(gx, gy) / (2.0 * s) < rules.cliffSlope) {
                    g.cliffStyle[i] = std::uint8_t(rules.gentleStyle);
                    continue;
                }
            }
            const Ground gi = Ground(g.ground[i]);
            const bool ramp = rules.rampOnRoads && (gi == Ground::road || roadAt(w, g.x0 + x + 0.5, g.y0 + y + 0.5) ||
                                                    roadAt(w, hp.x, hp.y));
            g.cliffStyle[i] = std::uint8_t(std::min(style, 0x7f) | (ramp ? 0x80 : 0));
        }
}

} // namespace lr::client2d
